# Native 3D: the map and the plan (2026-11-27)

The port draws today through a translation layer: the game builds its frames as PS2 DMA chains, the port runs their
VIF codes and VU1 microprograms (recompiled) and turns the GS packets they kick into GPU triangles. BozoEngine's way
(docs/PLAN.md in the engine: "No DMA, VIF, GIF, GS, VU") is the game's draw calls answered by the native renderer from
the game's own data, the packets left unread and in the end not built. This file is the map of how Shinobido draws its
3D, and the plan to get there.

## How a 3D object reaches the screen

**Microcode sets.** Five VU1 microcode sets draw the 3D in play (`SHINO_VU_SURVEY=1`, 500 frames from the frame-5200
state; the pairs run):

| Set (EE address) | Programs | Pairs | Share |
|---|---|---|---|
| `0x539c40` (image 45) | setup at 0, vertices at `0x3968` | 550M | 66% |
| `0x579a10` | setup at 0, vertices at `0x3c38` | 247M | 30% |
| `0x599520` | setup at 0, vertices at `0x3a68` | 35M | 4% |
| `0x59d2a0` | setup at 0, `0x2f88` | 4M | |
| `0x5e7ce0` | one at 0 | 0.7M | |

Each is uploaded with MPG in 256-pair pieces before the objects that use it.

**The camera block.** Each renderer's first transfer is the same block, `UNPACK V4-32` of 10 quadwords to VU1 1008:
1008-1011 the view-projection (lane 0 of each row the x output, lane 3 the w), 1014 lighting constants, 1015 the
screen scale (512, 512, 65548), 1016 a depth offset, 1017 the GS centre (2048, 2048). The setup program maps x and y
through `v - 0.5 w`, then the scale and the centre. The renderers read the camera through `0x672df0`.

**An object.** In a frame's VIF1 chain (`SHINO_TRACE_DMA=<flip>`, `tools/shino_vifwalk.py`), each object is:
- a `CNT` with `DIRECT 6qw`: a GIF packet setting the material's GS registers (TEX0 and the rest, A+D);
- a `CNT` with `UNPACK V4-32` of 1, 1, 1 and 3 quadwords to VU1 1018-1023: the object's constants (its matrix and
  lighting, to be read in the setup program);
- `DIRECT 4qw`: the GIF tag the primitives will carry;
- a `CALL` into the model's own mesh chain in model memory (`0x0118_0000` up), `BASE 0`, `OFFSET 0xd7`;
- `MSCAL`: the vertex program.

**A mesh** is a VIF chain kept in model memory, five quadwords a vertex (`STCYCL 1, 5`), written at TOPS:

| Slot | UNPACK | What |
|---|---|---|
| 0 | V3-32 | position, object space (float) |
| 1 | V2-32 | texture coordinates (float) |
| 2 | V4-8 unsigned | colour |
| 3 | V3-8 signed | normal |
| 4 | V4-32 | not known yet (from a `REF` into model memory) |

`ITOP` gives the vertex count. Meshes are float vertex arrays in RAM: a native renderer can take them as they are,
or a converter can read them from the disc's `VOLUME.DAT`.

**Textures** are in model memory too, ready for the GS: `DIRECT` GIF packets with BITBLTBUF / TRXREG / TRXDIR and an
IMAGE transfer (4 and 8 bits a texel), the palette in an 11-quadword block beside it.

**The vertex program** (`0x3968` in set `0x539c40`) starts `jr vi15`: the setup program picks one of several
software-pipelined variants by the object's flags (`ilw vi2, 1023`: pairs 434 to 1438). Each loads a vertex, transforms
it by the object's rows (vf6-vf11), divides by w, makes fog and the lit colour (vf20-vf22 against the normal), clip
tests, and writes STQ / RGBAQ / XYZF into a GS packet it kicks.

## The main renderer (set `0x539c40`), read so far

**Which variants run** (600 frames of play from the frame-5200 state, 1023.x at each program start): the vertex
program `0x3968` ran 100,512 times with flags `0xb`, 4,648 with `0xa`, 537 with `0xf`; the setup picks the same entry
(pair 1023, `isw.y vi12, 1023`) for `0xa` and `0xb`, so one variant draws 95% of this set. (The second set's
`0x3c38`: 78,191 with flags `0x9`, 3,808 with `0xb`.)

**An object's constants** (VU1 memory at the setup's start):
- 976-979: the object's world matrix (rotation rows, then the translation; w 1);
- 980 on: the light list (below); 980.w 0 is none;
- 1018: the GIF tag the vertices go out with, PRIM `0x5c` (triangle strips, Gouraud, textured, alpha-blended; PRE),
  registers ST, RGBAQ, XYZF2;
- 1019: the material colour (about 1.0, alpha 0.5);
- 1020: 255 (the colour clamp);
- 1021-1022: fog (261, 0.0038, -2.0, 2500 / 261, 0.0038, 1.0, 1);
- 1023.x: the flags (bit 1 lit, bit 3 ...), 1023.y the variant's entry the setup writes.

**The setup program** first unpacks the vertex buffer at TOPS (colours and normals from bytes: `itof0`, x 1/128),
blends two vertex sets where the object morphs (`mulaw / maddx` with vf27's weights), then walks the light list:
`ilwr.w vi3, (vi2)` is a light's type, its next two quadwords a direction or position and a colour. Types 1, 2, 128,
129 and 130 have their own loops (an ambient term added to every vertex; a directional N.L with the vertex normal;
a point light from its position; ...); type 0 ends the list: every vertex colour clamped to 255 and multiplied by the
material colour (1019). The colours are per vertex, made before the vertex program runs: a native renderer can make
them on the CPU the same way.

Without lights (`0x0c30`) each colour is the vertex colour times the material colour, after the morph if any. The
object's world matrix (976-979) only takes the lights into the object's space: the matrix at 1008-1011 is the whole
model-view-projection, sent with each object (the ten copies of that block found in RAM, one an object). The setup
ends `jr vi12` into the variant (`0x0d90` is entry 434's: four quadwords a vertex, position, UV with depth in z,
colour; the camera rows vf28-vf31, the divide by w, `ftoi4` XYZ and `ftoi0` RGBA, the triangle's normal by
`opmula / opmsub` for culling).

So at an object's vertex program everything a native draw needs is in VU1 memory: the positions (morphed), the lit
colours, the UVs, the MVP, the screen mapping (1015, 1017), fog (1021-1022), the vertex GIF tag (1018) and the
material sent before it.

Still to settle: this lighting loop steps four quadwords a vertex, the mesh decoded above five (that one is likely the
second set's, the characters'); the vertex variant at pair 1023 itself (transform by 976-979 and the camera, fog,
clipping, strips and their restarts).

**The screen mapping.** The setup zeroes rows 0-2's z and sets row 3's z to 1, takes 0.5 w off x and y, scales by
1015 and adds 1016 + 1017: with (x, y, w) the MVP (1008-1011, its quadwords the matrix's columns: x row0 + y row1 +
z row2 + row3) applied to the position,
X = 2048 + 512 (x/w - 0.5), Y = 2048 + 512 (y/w - 0.5), Z = -19.67 + 65548 / w. The UVs are slot 1's s and t (STQ =
s/w, t/w, 1/w), the colour slot 2's after the lighting (`ftoi0`).

**Batches.** An object's first batch is `MSCAL 0` (the setup, then its variant); each next one `MSCNT`, which starts
where the variant ended (its E bit's pair is the one before `0x3968`, so TPC is `0x3968`; elsewhere in this file
"MSCAL 0x3968" means that), whose
`jr vi15` goes back to the batch's prelude at pair 51 (`xtop vi1`, `xitop vi9`: the batch's buffer and count; the
lighting; `jr vi12` into the variant). The variant ends `vi15 = 51` and the E bit.

## Stage 1, as built (2026-11-27)

`SHINO_NATIVE_3D=1`: the batches of set `0x539c40` whose variant is the main one (pair 1023) drawn natively
(`runtime/shino_native3d.cpp`). The VU program runs its setup and lighting (compiled) and stops at the variant's entry
(`Unit::stopAt`: the VU recompiler's computed jumps check it); the batch is read from VU1 memory and given to the GS
translator's lists as a native batch (`gs::nativeTriangles`: object-space triangles and their matrix to window pixels,
XYOFFSET folded in, in the frame's order with the other draws, the material and texture of the GS registers and the
vertex GIF tag's PRIM): positions, lit colours, UVs, the MVP times the screen mapping, fog per vertex (the GS path
did not draw fog then: off on both; drawn since stage 2f), each triangle's ADC as the variant computes it, and the clipper's decisions:
- all three corners nearer than the near plane (w < 1) or farther than the far one (w > 2500): rejected;
- all three outside one guard-band plane, every corner in front: rejected (behind the camera a corner's x and y are
  mirrored, so the clipper cuts at the near plane first);
- across the near or the far plane: cut there (Sutherland-Hodgman in clip space, the attributes interpolated; by w since
  2026-12-29: "The near plane's cut" below);
- the guard band's cuts left to the GPU.
Then the variant runs on (compiled) with its GS packets not sent: what it leaves in VU1 memory (the clip positions in
slot 0, the ADC in slot 1's w) and in the registers is read by later programs, the lit objects' passes among them
(without it, the sunlit top of a cliff in the final mission came out dark).

Checks:
- `SHINO_NATIVE_3D=verify`: each batch made natively, then by the VU, the clip positions and ADC flags compared:
  195,109 batches (9.0M vertices) of play from the frame-5200 state and 277,590 of the final fight, none different.
- Frame-exact window captures (`SHINO_REAL_TIME=0 PS2X_FRAME_CAP=25`, so the window presents each game frame;
  without the cap a capture can land a frame late): 0.16 to 1% of the pixels differ by more than 8 of 255, at edges
  (float vertices against the GS's 1/16 of a pixel) and in texture sampling.
- A whole mission day (23,000 frames, 7.1M batches) natively, headless: no fault; the game's RAM at frame 5450 is the
  same as without (nothing the game computes depends on how it is drawn).

Verify also reads the GS packets the variant's fast path sends (`captureKick`: each vertex's ST, RGBAQ, XYZF2) and
compares them with the native batch's, field by field. On the frame-5200 play, 98.75% of 694,461 vertices agree;
the others are at strip restarts: where the batch repeats a vertex twice, the VU's packet has it three times, one of
them mixing vertex 4's position with a later vertex's ST and Q, and the batch's last vertices shifted out. The
first pass over the same buffer matched exactly, so this comes from the output loop's software pipeline (loads,
DIV's 7-cycle Q and stores overlapped across vertices): either the port's VU timing or the console itself does it.
It touches degenerate triangles and a batch's last two; which side is right needs a reference from a console.
(Corrected in stage 2d: those batches were not the fast path's. The first pass goes one vertex past an odd batch, a
stale one, and when that vertex is outside a clip plane the variant takes its clipper, whose packets are laid out
differently. Counting that vertex, the fast path's packets agree in every field but a few fogs.)

`SHINO_NATIVE_3D=skip` leaves the variant out (its first pass's memory results written back): the registers it would
leave are then missing, so lit passes come out wrong; it is there for finding what later programs read.

## Stage 1b: the characters (2026-11-27)

The characters' renderer (set `0x579a00`, image 67, 30% of the 3D) is the same template: the same setup code (the
camera rows, the flags' choice of variant, the batch's prelude at pair 51 and its lighting), its own output buffers
(430 and 565), and a skinning pass: the batch comes in at five quadwords a vertex (position, UV, colour, normal and a
fifth, the bones' weights) and its variant reads four (position, UV, colour) at `vi1`. Its main variant (pair 644,
flags `0x9`: 78,191 of 81,999 runs of `MSCAL 0x3c38`) has no clipping and no first pass written back: each vertex's
clip position by the camera rows (w scaled by kz = 1014.z, Q = kz / that), the same screen mapping and fog as the main
renderer, and a facing test in screen space: P = the clip position times Q, the z of `A.x B.y - B.x A.y` with, on odd
vertices, A = P(k) - P(k-1) and B = P(k-2) - P(k-1), on even ones A = P(k-1) - P(k-2) and B = P(k-1) - P(k), ADC
where its sign differs from the cull mode (1023.z), carried by 2048.5 added to the fog word.

`runtime/shino_native3d.cpp` takes it over the same way (a table of kinds: the microcode, the variant's entry, the next
batches' program, what the variant does with a strip). Verify reads its packets too: on the frame-5200 play 2.57M
packet vertices and on the final fight 9.67M, 99.9% identical in every field (the rest the clipper's, see stage 2d); frame-exact captures with both renderers native differ at about 1.2% of the pixels (edges); a mission day
(12.6M batches) without a fault.

## Stage 1c: the stop set and the remaining variants (2026-11-27)

The programs stop at any of a renderer's native variants (`Unit::stopPairs`, a table of pairs the compiled code's
computed jumps check: the setup chooses the variant only as it runs). The main renderer's variant 554 is the
characters' 644, instruction for instruction: drawn natively the same way (130,000 more batches in the final fight,
the packets' differences unchanged).

What is left, by runs (the final fight and the frame-5200 play, `MSCAL` starts): the main renderer's variant 1438
(about 28,000: another first pass and clipper), the characters' 1113 (10,000), set `0x599510`'s variant 657
(44,000 in the fight), set `0x5e7cd0`'s 1044 (10,000) and set `0x59d290`'s 520 (a few thousand). 657 draws each
strip twice: an A+D packet (FOGCOL, TEX0_1) and the strip, then another (FOGCOL 0, TEX0_2) and the strip with a
second UV set and colour the setup leaves in a buffer (`vi12`, three quadwords a vertex) and the positions the variant
writes there. Natively it needs the variant's kicks replayed in order (the register packets applied, the strips drawn
from the batch's own positions): the native mode now drops every kick of a taken-over variant, register packets too,
so 657 stays on the GS path for now.

## Stage 1d: replayed variants (2026-11-27)

The variants not read yet are replayed: the program stops at the variant as for the others, the batch's positions,
screen points and matrix are kept, the variant runs with its kicks held and each GIF packet it sends is kept whole, in
order (`captureKick`); then (`finish`) the packets go out in that order: a PACKED strip of the batch's length whose
vertices land on the batch's own screen points (within half a pixel) is drawn natively from the batch's positions with
the packet's ST / Q, RGBA, fog and ADC; any other packet (A+D registers, a clipper's output, a strip that does not
line up) goes to the GS translator as it is. A wrong guess about a variant's layout can only send its packets the old
way. Replayed: set `0x599510`'s two-pass 657 (FOGCOL / TEX0_1, then FOGCOL / TEX0_2 with a second UV set), the main
renderer's 1438, the characters' 1113, set `0x59d290`'s 520 and set `0x5e7cd0`'s 1044.

On a mission day (22.3M native batches): 718,714 batches replayed, 1.32M strips, 98.5% drawn natively, the rest the
old way; no fault. Frame-exact captures of the town and the final fight: 0.9 to 1.2% of the pixels differ, at edges.
The replayed strips' attributes still come from the VU's packets: drawing them from the batch too (as for the main
variants) is the next step for each.

## Stage 2a: the main renderer's setup, read (2026-11-27)

What the main renderer's setup leaves in a batch (four quadwords a vertex: position, UV, colour, normal) is now
computed natively from the batch as it arrives (`nativeSetup`, checked in verify mode; the VU still runs it):

- the morph: when 1020.w (the weight a) is not 0, the position and the normal blend `p (1 - a) + target a` towards the
  targets stored after the batch (positions at TOP + 4 count, normals after those);
- the colour is slot 2 converted (`itof0`), the normal slot 3 over 128; unlit (980's type 0) the colour times the
  material colour (1019) and that is all;
- the light list from 980 (the type in .w; 976-979 bring each light's position into the object's space): type 2 a
  constant colour (times 1020.x) added; type 128 a point light (colour times 1020.z, radius rec1.w times 976.w): each
  vertex gains colour x max(n.d, 0) x (1/|d| - 1/radius) where that is positive; type 0 ends the list; then the colours
  clamped to 255 and multiplied by the material colour. Types 1 (directional, 0x598), 129 (a spotlight gated on MAC
  flags, 0x830) and 130 (0xa18) are not read: such a batch reports "a light not read".

On the first mission (play5200 to 5320): 47,121 batches, 2.17M vertices, every position, normal and colour identical.

Reading it found a VU-model bug: a DIV / SQRT / RSQRT issued while another division was still pending replaced the
pending result, while the hardware's divider makes the new one wait for it (Q written first). The point light's
`div Q, 1/radius` is followed six pairs later by an `rsqrt` and then a `subq` that reads 1/radius: the model gave it
a stale Q, so every point-lit surface was lit with the wrong falloff (brighter). Fixed in the recompiler, the
interpreter and `divideV` (`shino_vu.h`).

## Stage 2b: the main renderer's objects whole, no VU code (2026-11-27)

`SHINO_NATIVE_OBJECTS=1` (with `SHINO_NATIVE_3D=1`; on by default with it since stage 2c, `SHINO_NATIVE_OBJECTS=0`
turns it off): at an object's `MSCAL 0` the flags (1023.x) give the variant the
setup would choose (`variantOf`, the setup's branches at `0x28`-`0x188`) and the light list its types; when the variant
is one computed here (1023 or 554) and every light is read (types 0, 2, 128), none of the object's programs run on the
VU: each batch's setup is made here in place, then the batch drawn as in stage 1, then the first pass's results written
back. On the frame-5200 play, 211,850 of 213,848 objects (99%; the rest variant 1438, or a light type not read).

What that needed, found with two tools:
- **`tools/shino_vu1_live.py`**: for a program's entry, the registers whose value from before it can reach a store, a
  kick or a branch (a lane computed and not used does not count). The setup at pair 0 of every renderer takes nothing
  that matters from before (the variants' reads of vf7.w, vf11.w and the like are lanes stored in a GS register's
  unused word).
- **`SHINO_VU_POISON`** (`shino_vu1.cpp`): each VU1 program run twice from the same state, the second time with the
  registers scrambled (1), the VU1 memory other microcode wrote and the VIF did not since (2), or both (3), the GS
  packets compared field by field (what the GS reads) and the memory after. For every renderer's `MSCAL 0`, the GS
  output is the same: an object does not depend on the registers or memory the programs before it left. The one reader
  of another renderer's leftovers is set `0x4f3f60` (about once a frame, the stale vertices just past a main batch).
  So a native object must leave VU1 memory as the VU would; its registers do not matter.

What the VU leaves, and the native object now leaves too:
- the setup's loops go four vertices at a time, to the batch rounded up to four (`vi11 = vi1 + (4 count + 12 &
  0x7ff0)`), over the stale vertices past the batch: their colours and normals converted, the constant lights added,
  clamped and multiplied by the material; the lit morph's loop and the point lights stop at the batch's end (`vi10`);
- the first pass's clip positions and ADC (to the batch rounded up to two), as stage 1's skip mode wrote them;
- the variant's entry in 1023.y (`isw.y vi12`);
- every result clamped as the VU's arithmetic leaves it (no NaN, nothing past the largest finite): stale vertices can
  hold any bits;
- **TPC**: the next batches are `MSCNT`s, which start where the last program ended. A native object leaves TPC at
  `0x3968` as its variant would; without it the next batch started wherever the last VU program had stopped.

`SHINO_NATIVE_OBJECTS=verify` makes each such program here, then by the VU, and compares the VU1 memory after (the
input buffers 0-551 and the constants 1008-1023; 552-1007 are the output packets) and TPC. The frame-5200 play to 6200
(392,607 programs) and the final fight (406,450): no difference. The checksums of what is drawn (`SHINO_CHECKSUM`: the
GS translator's draws and, separately, the native batches') are the same as with stage 1 (the town at flips 250 to
1000, the final fight at 250 and 500), and the game's RAM the same at frame 6200. 1,000 frames of the town headless: about 8.2 s against 9.6 s with stage 1. A whole mission day (the q93
state's busy day): 7.81M objects, 99.9% whole natively, no fault.

## Stage 2c: the characters whole, and the spotlight (2026-11-27)

**The characters' setup** (image 67, set `0x579a00`) is the main renderer's with skinning in front. The batch comes in
at five quadwords a vertex: position, UV, colour, normal, and a fifth whose four lanes are the bone weights (floats)
with the bones' indices in their low 16 bits (`ilw` reads the index, `lq` the weight). For each vertex the four bones'
rows at 696-699 past the index are blended by the weights (699 the translation), the position (morphed first when
1020.w is not 0, the targets after the five-quadword batch, the normal targets after those) and the normal (over 128)
transformed by the blend, and the batch rewritten in place at four quadwords a vertex (the writes stay behind the
reads). Unlit, the colour is times the material and slot 3 left alone; lit, the main renderer's light code follows,
word for word (`0x570` on: the dispatch, types 2, 1, 128, 129, 130 and the end). Details that matter for exact results:
the first vertex's position and UV are loaded as they are, the others copied by `addx ..., vf0x` (clamped, -0 made
+0); the extra vertices past the batch (to four) are not skinned but are lit and clamped like the main renderer's.

**The spotlight** (type 129, three quadwords: colour, position and radius, direction and cutoff): the point light's
falloff (colour x max(n.d, 0) x (1/|d| - 1/radius), not below 0), added only inside the cone: the cosine between the way
to the light and the spot's direction (rec2's xyz turned into the object's space, times 979.w) against the cutoff
(rec2.w times 979.w), by the sign flag of cutoff - cosine (`fmand` of the MAC flags 4 pairs after the `subx.w`). The
characters of the final fight are lit by it.

Checked at the stop point (`SHINO_NATIVE_3D=verify`): on the frame-5200 play 29,869 character batches (1.04M vertices,
the extras past each batch included) and on the final fight 242,303 (8.95M), and the main renderer's 409,973 there,
every position, UV, normal and colour identical.

**Whole character objects** (`SHINO_NATIVE_OBJECTS=1`): variant 644 (flags `0x9`) natively, the next batches by MSCNT
at `0x3c38`, the output buffers 430-695 (`vi13`, `vi14`) left out of the compare. Verify: the frame-5200 play (92,170
programs) and the final fight (234,448), memory and TPC identical; 74,818 of 76,400 objects of the fight whole
natively (the rest the clipped variant 1113).

One reader sees the difference: set `0x601710`'s sprite program (its output buffers at 416 and 677 overlap the
characters') takes the w lane of a quadword it did not write, which was the characters' last GS packet and is now older
data; it lands in the Q of one corner of a few sprites whose S and T are 0. The primitives of flips 2, 100, 300 and 450
of the fight differ in that Q alone and in nothing drawn, the native batches' checksum is the same as stage 1's (the
town and the fight), and the game's RAM is the same at frame 2306600.

Time, headless: 1,000 frames of the town 8.2 s (9.5 s with stage 1), 500 of the final fight 6.4 s (7.2 s). A whole
mission day: 2.16M character objects, 99.2% whole natively (and the main renderer's 7.81M, 99.9%), no fault.

## Stage 2d: the clipped variants (2026-11-27)

**The characters' 1113** (flags `0xb`) is the main renderer's 1023 instruction for instruction but for its clipper's
buffer offsets (its output buffers are smaller) and the absolute branch targets: the clipper kind draws it, the first
pass written back the same way.

**The main renderer's 1438** (flags `0xe` / `0xf`) is 1023 for triangle lists: its first pass goes three vertices at a
time (to the batch's own end), stores each one's clip position, and writes the facing only on each triangle's third
vertex (slot 1's w: `(mode + 0x7fe0 | 0x7fe0) + 32 if cross(v1, v0) . v2 is negative`, bit 15; the first two 0, no
strip parity); a batch all of whose vertices are outside one plane is skipped, otherwise the clip flags choose the fast
output or the clipper. Natively: a `list` kind (triangles 0-1-2, 3-4-5, ...), the same clipping as 1023.

For both kinds the batch-level skip is now native too: when every vertex the first pass went over (the stale one past
an odd strip batch included) is outside the same plane, nothing is drawn, as the variant does.

Verify (`SHINO_NATIVE_3D=verify`, the town and the final fight): clip positions and ADC identical (268,788 and 680,840
batches), and the fast path's GS packets identical in every field but fog on 12 and 37 of 4.27M and 15.5M vertices.
Whole objects (`SHINO_NATIVE_OBJECTS=verify`): all of both renderers' objects of the town (85,386 and 37,517) and of
the fight (219,399 and 76,400) made natively, VU1 memory and TPC identical. What is left on the VU there: the light
types 1 and 130 (none in these runs), the characters' list variant 1528 (none either), and the other renderers.
A whole mission day: all 7.81M main and 2.16M character objects whole natively, no fault; the native batches'
checksum the same with `SHINO_NATIVE_OBJECTS=0` and 1 (the town and the fight), and a town frame against the GS path
0.33% of the pixels apart (edges).

## Stage 2e: the other 3D renderers, and speed (2026-11-27)

`SHINO_VU_JUMPS=1` (`shino_vu1.cpp`) runs each VU1 program with every pair a stop and counts, by microcode image, the
programs' entries and computed jumps (the variants objects chose) and the pairs each ran: what is left on the VU and
what it costs. Disassembling each image and diffing it against the known ones (branch targets ignored) then shows
which code is which.

- **Sets `0x5cc000` and `0x5e7cd0`** are the main renderer's and the characters' code with their buffers elsewhere
  (`vi13` / `vi14` 544 / 750 and 430 / 565), their variants 21 pairs on, and one addition at the end of the setup: a
  texture transform, each UV (the batch rounded up to four) becoming 958 + 956 u + 957 v. Their variants are the known
  kinds (1044, 575, 1459 = 1023, 554, 1438; 665, 1134 = 644, 1113). The kinds table's replay entry "1044 under
  `0x5e7cd0`" was `0x5cc000`'s and had never matched.
- **Set `0x599510`** is the characters' code with its own variant table (657 used: flags `0x9`), its unlit setup
  turning the normals too, three output buffers in turn (360, 473, 586) and a two-pass variant: 657 is 644 rescheduled
  (the same values) and also stores each vertex's XYZF in the third buffer; its subroutine at `0x3bb8` kicks the
  register packet at 959 (FOGCOL, TEX0_1) and the strip, then builds the second strip in the buffer holding those
  XYZF: ST = (the normal through 963-965, less 966.xy) x -966.zw x the first pass's Q (an environment map: S / Q is that
  vector), the colour times 965.w (x y z no more than 255), and kicks the packet at 956 (FOGCOL, TEX0_2) and the
  second strip (its tag at 962). Natively: a two-pass kind draws both strips, the register packets sent as they are.

Verify, the town and the final fight: the setups identical; every field of both strips' GS packets identical but fog on
12 vertices of 5.0M (as before); whole objects' VU1 memory and TPC identical. Every object of the 3D renderers is now
made natively: VU1 runs 0.01M pairs a flip in the fight (3.16M on the GS path), the rest the 2D (`0x4f3f60`), the
sprites (`0x601710`) and VU0's own work. A whole mission day without a fault: every object of the main renderer
(7.81M), the characters (2.16M), `0x5cc000` (27,032) and `0x5e7cd0` (45,678) whole natively, and 71,422 of `0x599510`'s
71,485 (the rest its other variants); still on the VU, set `0x59d290`'s 520 (9,930 batches, replayed: its strips are
not laid out as the batch, so they go to the GS translator).

**Speed.** The profile showed the native path slower than the VU code it replaced (`vu1` 6.8 ms a flip against 6.2 in
the fight's busy stretch): the setup did each lane alone with a branching clamp, and each batch allocated its vectors.
The setup and the clip transform now go four lanes at a time with the VU model's own clamp (the same SSE operations, so
the same bits: verify and the native checksums unchanged), and the buffers are kept: 3.3 ms, 82.5 flips a second
there (54.9 before; the GS path 6.2 + 1.5 ms of GS translation).

## Stage 2f: fog (2026-11-27)

Fog is drawn, on both paths: the GS translator's materials take PRIM.FGE (`Material::fog`) and FOGCOL
(`Material::fogColour`, a key of the material cache when fogged) and its vertices their F (XYZF2's or the FOG
register's, over 255); the native batches already carried each vertex's F as their variants make it. The renderer mixes
the colour toward FOGCOL by 1 - F after the texture function, before blending, as the GS does. The town's frame 5300:
a quarter of the pixels change (the distance hazes into the dark fog colour); the GS path and the native one 0.2% of
the pixels apart. The draws' checksums (`SHINO_CHECKSUM`) change with it, as the vertices' fog is part of them.

## On by default (2026-11-27)

Native 3D is the default: with no `SHINO_NATIVE_3D` the 3D renderers' batches are drawn natively and their objects
made whole (`SHINO_NATIVE_3D=0` translates their GS packets as before; `SHINO_NATIVE_OBJECTS=0` keeps the VU for the
objects). The VU diagnostics that rerun each program (`SHINO_VU_JUMPS`, `SHINO_VU_POISON`, `SHINO_VU_VERIFY`) and the
program trace keep the VU path. The town headless: 133.6 flips a second against 113.5 with it off (VU1 0.01M pairs a
flip against 1.69M).

## 2D: the HUD's triangles and the particles (2026-11-27)

What still went through the GS translator, by path (a count of the primitives each sent, the town and the final
fight): set `0x4f3f60` (a 47-pair VU1 program: about 64 triangles a frame), VIF1 DIRECT (PATH2: about 32 primitives a
frame, packets the EE builds), and set `0x601710`'s sprites (the fight's particles); PATH3 sends none.

Set `0x4f3f60` is a screen-space triangle program: ITOP triangles at TOP, three vertices of four quadwords (the screen
point xy and z, S T Q, the colour); each triangle goes out as a packet of its own (1018's tag, NLOOP 3, a fan of three:
textured, Gouraud, blended), ST = (s q, t q, q), RGBA = ftoi0(colour x 1019), XYZF2 = ftoi4(xy + 1017.xy, z) with F
255, the packets at TOP + 192 (1023.w), kicked at once; the next batches by MSCNT at `0x168`. Natively
(`native3d::screenProgram`): the triangles drawn in GS screen space (the point at 1/16 of a pixel, S / Q, T / Q), no
VU code run; 1023.w and TPC left as the program leaves them. Verify builds the packets here and compares them with the
VU's, every word but ST's unused w: the town (11,571 programs) and the fight (10,197), none different; the HUD (the
health bar, the eye, the compass) the same on the screen.

**The particles** (set `0x601710`, read pair by pair): its setup (MSCAL 0) makes the camera's rows (x and y less half of
w, times the screen scale and 1006.y / 1007.y), the sprites' size factors (1005.xy times those), the depth clamps (1014.w
+ 255 / 1014.z and 1014.w), the depth and fog offsets (1016 + 1017, 1014; +3072.1 in w: the ADC bit), a colour bias
((1 - 1019) x 2^23: the colour's integer in a float's low bits) and the count of chunks (1005.z); each chunk is a
program (the next by MSCNT at `0x2d8`, its output buffer 416 or 677 in turn) of ITOP particles (1005.w the last's), at
TOP the positions, +52 the UVs, +104 the colours, +156 the sizes (strides 1003.xyz). A particle is a sprite: its corners
the transformed centre less and plus the size, w clamped, Q = 1 / w, XY and Z by Q and the scales, F from w; ST (uv.z,
uv.w, 1) then (uv.x, uv.y) by `SQ.xy` (the second corner's Q the word left in the buffer); the second corner ADC when
either corner is outside a clip plane. Natively (`native3d::spriteProgram`): the setup's constants and the chunk count
and buffers kept from program to program, each chunk's packets written to VU1 memory as the VU writes them, the sprites
drawn from them.

Both 2D programs draw through `gs::screenPrimitives`: vertices already the GS's (12.4 XY, Z, F, RGBA, S T Q, ADC)
filed as the GS translator files its own (its sprites, its Q), the GS's registers left as the packets would leave them.
Verify (`SHINO_NATIVE_3D=verify`): the particles' packets (every word the VU writes) identical in the fight (1,253
chunks); the GS translator's checksum the same with the 2D native and on the VU (`SHINO_NATIVE_2D=0`), the town and the
fight, flips 250 and 500. A mission day: 944,541 HUD programs (1.91M triangles) and 25,930 particles natively, no
fault. What is left on the GS translator: the screen clears (VIF1 DIRECT) and set `0x59d290`'s 520 (since made
native: "Stage 2g").

## Stage 2g: set `0x59d290`'s 520, the radar's needle (2026-11-28)

The last 3D variant on the GS translator: what it draws is the radar's needle (the shiny star in its ring, drawn with
the radar's own camera; skipping it leaves only that region of the picture different). Its setup runs on the VU as
before; the variant at pair 520 (byte `0x1040`) is now made natively:

- **No divide by w.** The setup leaves vf28-vf30 the rows 1008-1010 times the screen scale (1015) and vf31 row 1011
  with 0.5 off its x and y before the scale; the variant adds 1016 + 1017 (x, y) or 1016 (z) to row 3 and applies the
  rows to the position as they are: x y z are the GS's, Q 1, ST the input's (slot 1), RGBA its slot 2 by `ftoi0`.
- **Fog in w.** The rows' w times 1014.z, row 3's (1011.w kz) - 1014.w kz: F = the sum, no more than 255, no less than
  0.
- **Facing.** As the characters' variant: the z of each new triangle's edge cross product (the strip's winding taken
  into account) against 1023.z, ADC (2048 added to w before `ftoi4`, bit 15) where they differ.
- **Two passes.** It ends in the subroutine set `0x599510`'s 657 uses (`0x30d8` here, `0x3bb8` there, instruction for
  instruction): the register packet at 959, the strip, the one at 956, the strip again with the environment map from
  the normals (963-966; Q 1). The native module's two-pass kind draws it, with the matrix's w row (0, 0, 0, 1).

Verify (`SHINO_NATIVE_3D=verify`): every packet of both strips identical, field by field: 2,495 batches (140,718
vertices) in the town, 60 in the final fight. A capture of the town: 0.06% of the pixels differ from the GS path's (at
edges); the needle in its ring in 4:3 and 16:9. The replay (Stage 1d) has no variant left to replay. What is left on
the GS translator: the screen clears (since made native: "Stage 2h").

## Stage 2h: the screen clears (2026-11-28)

The last of the game's drawing the GS translator read from packets. `0x447d00` (view, ..., flags) clears a view's
viewport in 32-pixel columns: one GIF A+D packet (VIF1 DIRECT) setting FRAME (bit 0 of the flags: colour, else FBMSK
masks all of it), ZBUF (bit 1: depth, else ZMSK), DTHE, TEST (depth always), XYOFFSET 0 and SCISSOR, then a flat sprite
a column (RGBAQ, two XYZ2, Z 0), then FRAME and ZBUF back. Two a frame in play: colour and depth at the frame's start
(the fog colour, alpha 0x40), depth alone before the radar's view (its needle drawn over the scene).

The port marks the clear's GIF tag where the game makes it (native site `0x447e3c`, the `pcpyld` that pairs it with
A+D: bit 44, unused by the GIF). The GS translator sets the packet's registers as they come and keeps its sprites; at
the clear's next register other than a sprite's (FRAME back) it draws them as one native rectangle with the clear's
own PRIM, colour, Z, FRAME mask, ZBUF and TEST (when they share colour and Z and tile it, else each as it is).
`SHINO_NATIVE_CLEARS=0` reads them as packets again. The renderer's own frame-start colour (`setClearColour`) is not
used: it clears alpha to 0, the game's clear writes 0x40.

Checked: every clear one rectangle (the boot 302, the final fight 5,816, the Hideout 2,596, the town 196); the
pictures identical byte for byte with them native and from the packets (the town 4:3 and 16:9, the Hideout, a mission,
the final fight). In those scenes the packets the GS translator still reads draw nothing themselves: the material
and view registers, and the texture uploads (the menus: Stage 2i).

## Stage 2i: the menus' text, and what is still drawn from packets (2026-11-28)

`SHINO_TRACE_PACKET_DRAWS=<n>` counts, every n flips, the primitives the GS translator drew from the game's packets
rather than for a native path (the 3D's batches, the 2D programs, the clears), by GIF path, with a sample of each kind.
Surveyed: the boot (the memory card check, the logos, the title), the title's Game Data screens with a card holding
saves, the Hideout with its menus opened, the town, the final fight into the ending and the credits.

**Set `0x5c0120`: the menus' text.** Everything drawn from packets in the menus came from one more VU1 microcode set
(MPG from `0x5c0130`, 1,089 pairs): the memory card dialogs' text and frames, the Game Data screens' lines and help
bar, the Hideout's text. Its setup at pair 0 has the 3D sets' layout (the camera block, the variant from 1023.x:
158, 198, 237, 290 or 691) and lays out glyphs: each record at itop becomes six vertices of three quadwords
(position, ST, colour; the font's metrics at 975-980). Two variants draw them, now natively (the setup stays on the VU):
- **198** (flags 2): the rows applied without a divide by w (x y z the GS's, Q 1, ST and colour as given); each vertex's
  CLIP against the guard band and depth range (x 1021.y, y 1022.y, 1021.z + 1022.z w, against 1), ADC when it or one
  of the two before is outside (FCAND of the last three), F 0xff (0 with ADC). One strip with 1018's tag.
- **290** (flags 2 and 8): the same rows, F the fog (1014.z w - 1014.w 1014.z, 0 to 255), no ADC. A batch with a
  vertex outside goes to its clipper; native drawing declines it (`native3d::declined()`: the VU's variant draws it,
  as before).

Verify: every packet field identical, 12,933 batches through the boot and the Game Data screens, 53,614 in the
Hideout's menus (191 declined to 290's clipper); captures alike (0.009% of the pixels differ, at glyph edges); the 3D
scenes byte for byte as before. After it the survey finds nothing drawn from packets in the menus.

**And the final fight's.** The few strips a second still drawn from packets in the final fight were set `0x599510`'s
batches on its clipped variant **1149**: the characters' 1113 (the clipper, already native) whose tail (`0x3a78`) makes
the first strip from the clipper's output and goes on into the subroutine 657 uses (`0x3bb8`): the second strip with
the environment map from the normals. Natively (a clipped two-pass kind): the second strip's corners made with the
first's (Q 1 / w, as a clipper's first strip carries it) and cut at the near and far planes with them, their UVs and
colours interpolated as the first's; 657 and 520 (nothing cut) unchanged. Verify: the fight into the ending, 749,771
fast-path batches, every field of both strips identical but fog on 43 vertices, all of them with ADC set (not drawn;
1149's tail adds its ADC term to w before `ftoi4`); its first pass's memory is its own layout (lane 2, the ADC word),
so the clip-buffer compare leaves it out (the VU's variant still runs and writes it). The strips are slivers the
clipper cut at the screen's left edge: the pictures with them native and on the VU identical. After it the survey finds
nothing drawn from packets in the fight, the ending or the credits.

**The clears a save state brings.** A save state's DMA buffers hold the frame the game had built before it was saved,
its clears unmarked (made before the port marked them, or by the port's older builds). The GS translator now also
takes an unmarked A+D packet of `0x447d00`'s length (11 + 3 a column, EOP) as a candidate and makes it a clear when its
registers come in that function's order before any vertex (FRAME, ZBUF, DTHE, TEST with depth always, XYOFFSET,
SCISSOR, PRIM a flat sprite); anything else ends the candidate and the packet is drawn as it is. After loading the town,
the Hideout or the final fight: the first frame's two clears found so (`[shino:gs] screen clears ... found unmarked`),
nothing drawn from packets; a whole boot finds none unmarked (4,329 clears, all marked); the frames after a load the
same with the clears native or from packets. In every scene surveyed, nothing of the game's drawing is read from
packets now.


## Widescreen (2026-11-27)

The Video tab's Widescreen (BozoEngine's `video::Settings::widescreen`; `PS2X_WIDESCREEN`, or `SHINO_WIDESCREEN=1` for a
hidden run) works for a shown window: the port loads the player's video settings (`video::loadAtStartup`, the command
line's `--fullscreen` over them; a hidden scripted run keeps the window's defaults), offers widescreen, and the window
shows the picture 16:9 (`video::setPictureAspect`) for each frame the game drew so.

**At the game's own source.** A first step squeezed the native 3D's matrices at the draw; the game still culled for
its 4:3 view, so walls and ground were missing at the new sides. The camera code, read since:

- A camera (`0x10ab70`, `0x10ad34` make one; `+0xf4` its view) sets its view's tangents each frame at `0x10b1d0`:
  vertical `+0x110` (0.5), horizontal `+0x10c` times the aspect `gp-0x7ee4` (4/3, from `0x10b150`'s width / height),
  through `0x438520` (view `+0x68` / `+0x6c` the tangents, `+0x70` / `+0x74` their inverses).
- From them the view builds its projection (`0x4377a0`: view `+0x20`, x scale -0.5 / tan, the centre 0.5 plus `+0x78`'s
  shift), its frustum's corners (`+0x110`: near at 1, far at `+0x84`; the guard band's at `+0x190`), and each scene
  pass (`0x446f30`) its culling planes from those corners (cross products, normalized, the signs of their normals kept
  for the box tests) and the clipper's from the guard band; the view-projection the renderers upload (1008-1011) is
  that projection times the camera.
- The main camera is the first a scene makes (`gp-0x6d44`, `0x625a2c`); each scene has one more, the radar's (at the
  origin, its needle placed in its view's top right).

So the port widens every camera's horizontal tangent 4/3 (native site `0x10b1f0`, the `mul.s` of the tangent by the
aspect) when widescreen is wanted: the game projects, culls and clips for 16:9 itself, the GS path's draws and the
particles (`0x601710`) included, nothing squeezed at the draw. The main camera's view is centred (Hor+). Another
camera's (the radar's) is also shifted right through its view's horizontal shift (`+0x78`, which `0x4377a0` reads;
the port writes it only while the value there is its own): its needle stays 3/4 as wide at the right edge, as its 2D
ring does (the HUD's triangles, each anchored to its third of the screen). The shift for that eighth of the screen,
tan / 16, is measured (the needle in its ring), not derived: the shift moves the radar's drawing four times as far as
the projection's formula suggests.

The radar's draws can't be told from the main view's at the GS: the game draws all the views' objects before it
sends the last view's set-up. Each scene pass's GS set-up is still marked (native site `0x44735c`, the `pcpyld` that
pairs DTHE's value with its address: the view's kind in bits 8-15, DTHE drawing nothing), for the frame: it is shown
16:9 when its main view was widened and drew (natively or through the GS packets); the movies and the menus'
pictures stay 4:3. `SHINO_TRACE_FOV` prints each camera's tangent, `SHINO_TRACE_WIDE` the frame's marks.

Checked (`SHINO_WIDESCREEN=1`, captures): the town, a mission, the Hideout and the final fight fill the screen's sides
(the ground at the bottom corners, the walls), the radar's needle centred in its ring (the town, a mission, the final
fight); 4:3 is unchanged (the same picture, byte for byte).

**The game's own 16:9** (2026-11-30). Settings' Aspect Ratio (the pause menu; the byte `0x64fec9`, 0 for 4:3) sets the
cameras up for a 16 x 9 screen instead of 4 x 3 (`0x17df90` / `0x17dfb0` call `0x10b150(a0 the camera, f12 / f13 the
screen)`): the aspect `gp-0x7ee4` 16/9, which widens the view's tangent as the port does, and `gp-0x7edc` (the aspect
over 4/3), which `0x36f9d0` uses to place the radar's needle further right. The game draws that into its 4:3 frame for
a 16:9 TV to stretch: in the port's 4:3 window everything was squeezed, and with the port's widescreen as well the view
was widened twice. Now a native site at `0x10b150` sets every camera up for 4:3, and `0x10b1f0` counts the setting as
the port's widescreen: the game's 16:9 alone gives the same picture as the port's widescreen (the captures identical,
pixel for pixel), both together the same again, the needle in its ring. The setting is the game's, in its memory, so a
save state or a game save keeps it. The radar's shift is also recognised as the port's own after a save state's load (a
state saved widescreen and loaded 4:3 had kept the shift, and lost its needle off the edge).
A stage's first camera is set up (`0x10ab70`) before the game notes it as the main one (`0x10ab80`): on a widened frame it
took the radar's shift, and kept it, the whole picture off centre (issue #50, 2026-12-29). No shift is given now while there
is no main camera, and a main camera holding one (a state saved so) loses it.

**16:10 (2026-12-16, issue #9).** The engine's Widescreen is Off / 16:9 / 16:10 (BozoEngine #356:
`video::offerWidescreen16x10`, `video::widescreenAspect`; `widescreen = 16:10` in video.ini, `SHINO_WIDESCREEN=16:10`
for a hidden run). Everything above follows the shape A chosen: the main camera's tangent is widened by A / (4/3) (4/3
exactly for 16:9, as before), the radar shifted by half the widening at each side (wide / 16 in 16:9, wide / 24 in
16:10; either recognised after a save state's load), and the 2D narrowed by a 4:3 picture's width in A, `kWide` =
(4/3) / A (3/4, 5/6; set by `gs::widenedTo` with the camera), the port's pause pages too. What counts as a band (3/4 of
the screen across) is the game's 4:3 drawing judged, so it stays 3/4 in both. The game's own 16:9 setting stays 16:9.
Checked: 16:9 and 4:3 captures of the regression scenes unchanged on the new engine (Kinu's idle pose aside), the RAM
and sound of a walk and a movie byte for byte the same as 0.1.8's; 16:10 captures of the same scenes, Check Mission
and the radar.

**Ultrawide (2026-12-18, issue #17).** The engine's Widescreen also offers 21:9 (64/27), 32:9 and 48:9 (BozoEngine
#381: `video::offerWidescreenUltrawide`, `Settings::widescreenUltrawide`; `widescreen = 32:9` in video.ini,
`SHINO_WIDESCREEN=32:9`), and a "HUD (ultrawide)" choice, Screen edges or Within 16:9 (`widescreenHud16x9`,
`widescreen_hud = 16:9`, `SHINO_WIDESCREEN_HUD=16:9`). The camera widens to the shape as above; a 4:3 drawing's
pieces still narrow by `kWide`, but with the HUD within 16:9 their anchors are placed by `gs::hudSpan` = (16/9) / A
from the middle (`placedAt`), bands span that 16:9 width, and the radar's shift is the widening times (span - kWide) /
4 (each shape and span recognised after a load). Checked: captures of the play scene in 21:9, 32:9 (both HUD
choices) and 48:9, the radar's needle in its ring in each.

**The 2D in a 16:9 frame.** All of it but the screen clears (VIF1 DIRECT, drawn natively since: Stage 2h) is the HUD's program, `0x4f3f60`:
the HUD, the pause menu, the Hideout's help pages (each one full-screen picture: its text, portrait and menu in one
texture). `gs::screenPrimitives` narrows each primitive by its bounds, which a quad's two triangles share (by its
triangle's centre, a quad could be torn in two: the town's vignette was, and the help pages):
- across the whole screen, at least half as tall as the frame is wide, textured, opaque and not a frame buffer: a
  picture, 3/4 as wide in the middle (in proportion), black sprites at the sides where it no longer reaches (in 4:3 it
  hides the scene);
- across the whole screen otherwise (a tint, the pause menu's dimming, the mission list's rows), or at least half the
  screen's width from a side (the vignette's quarters): a layer over the screen, stretched across it as drawn;
- at least 3/4 of the screen's width (the Hideout's bottom bar's middle): a band, its ends where the pieces drawn
  against them go (each end narrowed towards the nearer edge), stretched between them;
- the others 3/4 as wide towards their third of the screen (the left edge, the centre, the right edge), by element:
  each is recorded (`HudPiece`: its vertices in the frame being built, its 4:3 bounds, its anchor) and at the flip
  `regroupHud` joins the pieces that overlap or touch (a box and its borders, the Equipment screen's panel and its
  slots, a menu and its frame) and moves each piece narrowed towards another anchor than its element's (the element's
  third by its whole bounds) to that one.

Checked: the Hideout's help page (in proportion, black at the sides, the scene no longer showing there), the pause
menu over the town (the dimming across the screen, the menu in proportion), the town's HUD; 4:3 unchanged byte for
byte.

Fixed 2026-12-06 (a player's report on 0.1.5: text and the compass garbled in 16:9). By their own thirds, the pieces of
one element came apart: the Hideout's message boxes lost their borders to the screen's sides, the Equipment screen's
panel tore between its slots, and the mission list's rows (each one textured strip across the screen, taken for a
full-screen picture) were squeezed into the middle with black blocks at their sides. Checked after (captures, 960 x
720 and 1920 x 1080): those three whole, the Hideout's menu and bottom bar, the town's HUD, the pause menu, the help
page and "Mission Start" as before (the last three identical pixel for pixel), 120 frames a second steady, 4:3
identical. `SHINO_DUMP_NARROW=1` logs each HUD primitive of a 16:9 frame with its bounds.

Fixed 2026-12-07 (a player's report on 0.1.6: "letters go out of the intended space"). Not all the 2D is the HUD's
program: the menus' and the message boxes' letters (one batch a letter, 12 vertices) and some pictures (the mission
scroll's portrait) are drawn through a camera, natively (`nativeTriangles`), with a flat 2D matrix (no w, x from the
vertices' x and z, y from their y alone). The widened camera narrows them towards the middle, the HUD's pieces beside
them go towards their own third: on the mission scroll, "Next" ran into "START button", "Help" drifted away from
"SELECT button" and the title from its icon. Such a batch is now a `HudPiece` too (`text`: its 4:3 bounds, unsqueezed
about the middle; its anchor the middle; `unit` turns a pixel's shift into its vertices' units), and `regroupHud`:
- joins a word to what is on its row (overlapping half the lower's height, as tall within half again, at most that
  height apart): a line's words and the button pictures beside them;
- moves text only in a group with a picture of the HUD's (a label goes with its button); text alone stays as the
  camera drew it, with the camera's other 2D (the scroll's page number, its body over the portrait);
- leaves the pieces against a band's ends (outside them: a bar's caps) joined to nothing, so a row of labels on the
  bar cannot carry a cap away from the band's end (`HudBand`).
The radar's needle (a turned 3D model, its camera moved right to the ring: `shino_port.cpp`) is not flat: untouched.
`SHINO_DUMP_NARROW=1` logs the text pieces too.

Fixed 2026-12-16 (a player's report on 0.1.7: "texts bleed out"). The pause menu's Check Mission page is a paper 0.78
of the screen across (x 61-458 of 512) and nearly its whole height: wider than 3/4, so it was a band, stretched across the
16:9 picture with its ends at the edges, while its title, icon, rules, portrait and text were narrowed: they no longer
sat on the paper as drawn. A band is a bar: only a primitive at most a quarter of the screen's width tall (the
Hideout's bottom bar: 460 x 48) is one now; the paper is a piece like the others, and `regroupHud` narrows the page
whole. `SHINO_TRACE_WIDE_CHANGES=1` prints each frame the picture's shape changes (16:9 or 4:3), with the frame's marks.

Fixed 2027-01-01 (issue #81). The title's Game Data page sets up the main view and draws nothing but 2D; that 2D counted
as the view's 3D, so the page alone was shown wide, its left part moving each time the line of help changed (the pieces
grouped anew). The HUD's primitives (`Place::Hud`) no longer count.

Fixed 2026-12-29 (issue #47). Past 16:9 three things came apart:
- **The mission scroll.** Its paper (x -2 to 395 of 512, opaque) starts at a side and covers most of the screen: a layer,
  stretched across, at 48:9 four times as wide as drawn. An opaque textured layer from one side is a page now
  (`g_hudPages`): stretched to its share of `pageSpan` at most (the HUD's area, 16:9 at the widest), and the elements over
  it are placed by the same area (its icon, the money whose coin touches it). A band's ends stay with the band.
- **The hints' box.** Its frame's top, middle and bottom are bands, their ends at the screen's edges. Bands stacked edge to
  edge are a box (`boxed`), kept within `pageSpan` with the pieces at their ends (moved at the flip, `HudBand::first`); a
  bar alone (the Hideout's) still goes across. A box of four lines and more has a middle too tall for a band (141 of 512;
  a quarter of the width at most): its panel stayed stretched while its frame was kept (issue #47, 2026-12-29). A taller
  piece against the top or bottom of a band of the same ends is one now (`besides`).
- **The letters.** They are drawn through the radar's view, which the port shifts sideways for its ring. Their places take
  the shift off at the view's plane, 1 away, and they are 1.1 away: a tenth of it was left (1.6 pixels at 16:9, 2.8 at 21:9,
  4.8 at 48:9), "Okay" leaving its button. `nativeTriangles` puts the shift in at 1 (`m[12] += m[8]`); in 4:3 there is none.

Checked: both screens at 4:3, 16:9, 21:9, 32:9 and 48:9 and with the HUD within 4:3, 16:9 and 21:9; the Hideout's menus, lists
and bar at 32:9 as before.

## The plan

1. **Read what each vertex program computes**, variant by variant, from the recompiled code and the interpreter
   (`SHINO_VU_VERIFY` gives inputs and outputs to check against): the transform, the lighting, fog, slot 4, the
   primitive type and strips, clipping. Start with set `0x539c40` (66% of the 3D).
2. **Draw those objects natively** at the program's start (`MSCAL`): the mesh's vertices from VU1 memory, the
   object's matrix and lights, the material from its GIF packet, given to `Renderer::draw` (object space, a matrix to
   PS2 screen space); the program not run. The GS path stays for everything else, and `SHINO_NATIVE_3D=0` turns it
   back on, so each object can be compared picture by picture (`SHINO_CHECKSUM`, captures).
3. **The other sets**, the same way (`0x579a10` next: 30%).
4. **Up to the game's functions.** Find the EE functions that build an object's unit (the five renderers that send the
   camera block: `0x474e70`, `0x479f10`, `0x47b1f0`, `0x491ca0`, `0x4931d0`) and the model structures they read; draw
   from there and stop building the packets. Meshes and textures read once per model (or converted offline into the
   engine's mesh and texture packs: `bozo/render/mesh_pack.h`, `texture_pack.h`).
5. **2D, particles and effects**: the HUD, menus, text, the afterimage and the screen effects, natively.
6. **What it opens**: resolution and anti-aliasing (the engine's video settings), widescreen from the camera (done: "Widescreen"), 60 frames a second from the game's own timer (RECOMP_NOTES.md), texture packs.

## The fog at a wide picture's sides (2026-12-31, issue #68)

The variants' fog goes by w, the depth straight ahead: `F = 1014.z x (w - 1014.w)`. A wall far off to a side is little
deep and has none. The 4:3 view sees next to nothing of it; at 21:9 and wider the castle's walls and the mountain's cliffs
stood clear at the sides and faded towards the middle. `sideFogOf` (runtime/shino_native3d.cpp): past the 4:3 view's sides
(`consoleShare`) the depth is the distance's across and ahead, over sqrt(1 + side^2): equal to w on that side, so without
a seam. Within the 4:3 view, and in a 4:3 picture, nothing changes. The view's tangent comes from the lengths of the matrix's
x and w rows, so the field of view's setting is in it. `SHINO_SIDE_FOG=0`: as before. Not done: the particles (their fog is
the VU's), 290's and 520's fog.

## The draw distance and the fog's (2027-01-01, issue #79)

A view's far plane is `+0x84` (`0x438330` sets it, and by `0x436db0` its depth's mapping: z = `+0x8c` / w + `+0x90`), where its
fog begins `+0x88`; the near plane is `+0x80`. Measured: 300 and 50 to 120 in the missions (280 in mission 4), 800 and 500 in
the Hideout. Objects past the far plane are left out by the culling planes (`0x437940`), so walls and houses appear whole at
300, in the fog's colour, over a sky that is not. `0x45d870` makes the renderer's constants of a view once it begins; the
fog's are the scale -255 / (end - start) and the end (1014's z and w), the end being the far plane (or `gp-0x66a0`, with
`gp-0x669c` at 0).

- **Draw distance** (`camera.ini`'s `draw_distance`, `SHINO_DRAW_DISTANCE`): the main view's far plane times the setting, 10,000
  at most, and the depth's mapping made again so that both planes keep their depths, from the scene's beginning (`0x10af90`) to
  its end (`0x10b064`) only. The fog's transitions read the view's values back and go on from them (`0x154300`): a longer one
  left there would be made longer again, and save states would hold it. The sky's drawing (`0x136240`) sets its own (2,500)
  and then this one again by the setter, which rounds the mapping otherwise: the far plane alone tells whose it is.
  The moon and two more pieces of the sky hang just inside the far plane (`0x1cc54c`, `0x1cc9e0`, `0x1ccd18`): their corners are
  made larger by as much, or the moon shrank to a dot (the opening cutscene's castle).
- **Fog distance** (`fog`, `SHINO_FOG`): at `0x45daa8`, the fog's beginning and end times the setting, its end the stage's own far
  plane whatever the draw distance. No fog: it begins at 20,000 (the variants' w goes through the fog's scale, so neither a
  huge end nor a scale of 0).

Checked: with both as in the game, memory identical to the build before's 500 frames into missions 2 and 4, the courtyard
and the Hideout (at 25). On a PC 88% busy, all of the stage took the courtyard from 105 frames a second to 55 and mission 2
from 74 to 50-60; twice as far costs nearly as much.

## The near plane's cut (2026-12-29, issue #24)

A player's six save states, the camera close to a wall or the ground, showed the nearest part of both missing, at 4:3 as
at 48:9. `SHINO_NATIVE_3D=0` (the game's own drawing) had them whole, and `verify` found no batch different: the camera
and the clipper's flags were right, the cut made after them was not.
- **By w, not |w|.** The clip flags compare with |w|, and so did the cut's distance to the plane. |w| bends at the
  camera's plane, so for a triangle with a corner behind the camera the new corner was still behind it (w < 0); the
  renderer's depth wraps there and the GPU dropped the part. The distance is now `z + w - 0.002` (near) and `w - z` (far).
- **Frames between the game's.** The newer frame's triangles are cut for the newer camera; drawn with a matrix between
  the two, the part the newer camera has behind it was missing, and a wall flickered while the camera turned. A batch
  keeps its triangles with a corner nearer than the plane (`Batch::behind`, only while such frames are drawn); at the
  flip `leftBehind` cuts out of them what the older matrix (`between::Part::before`) has in front of the plane and the
  newer one behind it, drawn after the batch with its material and key. Not across a camera cut.
- **A widened view's sides.** The console's near plane (w 1) is made for a 4:3 view: at 48:9 a wall beside the camera
  ended before the picture's edge, on the game's own drawing too. Past the 4:3 view's sides, and only there, the cut is at
  w `kSideNear` x the 4:3 view's share of the width (0.8 x 0.25 at 48:9). Those parts are nearer than the depth range:
  their batches are drawn with `depthClamp`.
- **The radar's needle** is drawn last at a depth just past the near plane (65,200 of 65,535), so those parts hid it: in a
  widened frame its depth is moved in front of all.
- **The renderer's part (BozoEngine 0.7.115).** Between two frames a kept triangle can have a corner behind the
  camera; `depthClamp` clamped each corner's depth, so there the near end was cut off, or lay behind what is further: at
  48:9 a wall's end still dropped out in a few in-between pictures while the camera turned. The engine now clamps pixel by
  pixel (`GL_DEPTH_CLAMP`).

Checked with the six states: at 4:3 the picture is the game's own drawing's but for 0.03 to 0.1%
of the pixels (four states captured on the same frame; the two others by eye); at 48:9 the walls reach the edge, the needle
in its ring; at 240 frames a second, 48:9, no gap in 211 presents of the camera turning along a wall (0.1.15: in most of
those where it turned past it). `verify`: 0 positions different of 23,882 batches. The fight from `play5200.state`: the
EE's RAM the same as before at the game's rate and at 240, the CPU's time too; 119 save states load and run.
