# Recompilation notes: Shinobido: Way of the Ninja (PAL, SCES-53931)

How the port is brought up, every fix and how it was found, and what remains open. Built on
[BozoEngine](https://github.com/TheBozos/BozoEngine) (a submodule at first, `fb8eff2` on 2026-11-23; since 2026-11-30 the
release `cmake/bozo_engine.json` pins, 0.7.128 since 2027-01-01, fetched into `BozoEngine/`), modelled on The Third Age's layout (a stripped ELF named by the symbol matcher) and Onimusha's bootstrap.

## The disc (SCES-53931, version 1.00)

- `SYSTEM.CNF`: `BOOT2 = cdrom0:\SCES_539.31;1`, `VER = 1.00`, `VMODE = PAL`. `SCES_539.31` SHA-1
  `dbadec418726d0049c4311ef6fa97204cf6fe3f8`.
- **The ELF is stripped**: two program headers, one LOAD `0x100000` (file `0x525a00` bytes, memory `0x57c280`: BSS
  up to `0x67c280`) and an empty one; no symbols (`.symtab` is empty), sections unnamed. Entry `0x100008`.
  `.comment` and `.reginfo` only. Code and data share the one segment.
- **SDK 3.0** (2004-2005): `PsIIlibkernl 3000`, `libgraph 3000`, `libcdvd 3000`, `libdma 3000`, `libipu 3000`,
  `libvu0 3000`, `libscf 3000`, `libsdr 3000`, `libpad 3020`, `libmc 3030`. Newer than every reference executable
  that keeps its symbols (DC, TMB, Onimusha: 2.0-2.1), so more of the SDK needs naming by hand than TTA's (2.8).
- **IOP modules**, paths in the ELF at `0x504e00` (`iop/modules/*.irx`) and `0x5051e0` (`ioprp300.img`). On the disc
  (`IOP/MODULES`): `IOPRP300.IMG`, `SIO2MAN`, `PADMAN`, `MCMAN`, `MCSERV`, `LIBSD`, `SDRDRV`, `CDVDSTM`, `USBD`,
  `USBPSPCM`, and Acquire's sound driver `TORAST.IRX` / `TORASE.IRX` (CodeWarrior 2.4.1.01 IOP modules, "Ads_driver";
  `ToraSt: Un Known Command %x`). The ELF also names `rtfssiop`, `modmidi`, `modhsyn`, `gzmfs`, `rwa`, `rtfshost`,
  `rtfsdvd` and the network stack (`ent_*`, `netcnf`, `eenetctl`, `dev9`), not on the disc: development or network
  paths, to be checked when the loads are reached.
- **Data**: `VOLUME.DAT` (547 MB, opened as `volume.dat` at `0x505238`; `chara/*.bin`, `weapon/wpdata.bin`,
  `objparam.bin`, `pact/pactfile.bin`, `vib/vibdata.bin` are paths inside it), `ACQ.BIN` (358 MB). Sound: `SOUND/BGM.TRS`,
  `STPACK.TRS`, `VLETTER.TRS`, `CUTIN.TRS` (paths at `0x504a00`; "TrsFile Version Error"). Movies: PSS, `PAL/COMMON`
  (`ACQUIRE.PSS`, `NINJA.PSS`, `STAFF.PSS`) and per voice language `PAL/MVE` (English) / `PAL/MVJ` (Japanese):
  story films `K*`, `S*`, the letters `VL/VL*`, the tutorials `TUTORIAL/TU*`. libipu / libmpeg are linked
  (`sceMpegGetPicture`).

## Build

- `scripts/symbols.sh <reference ELFs>` rebuilds `recomp/shino_symbols.txt` with BozoEngine's
  `tools/symbolmap/bozo_symbolmap.py`. First map (DC's `SCUS_971.11`, TMB's `SCUS_971.01`, Onimusha's `SLUS_200.18`):
  **306 functions** (exact 226, layout 60, calls 18, drift 2); of the 271 names the engine answers natively, 122.
  With the reviewed names: 326, 142 of the 271.
  Named: the kernel calls, much of libgraph (`sceGsSyncV` `0x2c2bb0`, `sceGsSwapDBuffDc` `0x2c3998`, `sceGsResetPath`
  `0x2c1ec8`, `sceGsSyncPath` `0x2c2c48`), libdma, libvu0, `sceSifResetIop` `0x2cef40`. Not yet: `sceSifInitRpc`,
  `sceSifLoadModule` (two same-shape candidates, `0x2cec00`), the IOP reset (`sceSifRebootIop`, `sceSifSyncIop`),
  libpad (`scePadInit`, `scePadPortOpen`; `scePadRead` candidate `0x2d40a0`), the fileio client (`sceOpen`..),
  libmpeg. TTA's way: read from the code into `recomp/shino_symbols_reviewed.txt`, pairing each `sceSifCallRpc`
  caller with its server id and function number.
- The engine pin (2026-12-01, 0.7.0 -> 0.7.3): the first build after it drew play without the ninja, the lantern
  or the compass's star (the game the same: RAM identical). The fetch unpacked the release with the archive's dates
  (02:43 that day), older than the port's objects, so Ninja kept `shino_gs_state.cpp` and `shino_render.cpp`, built
  against 0.7.0's `renderer.h`: the `Material`s they make in the old layout. `cmake/bozo_engine_fetch.cmake` now
  dates every unpacked file now; the same build after a refetch, and a fresh one, identical to 0.7.0's picture (to
  the pixel) and the checks as before. A build that looks wrong after a pin change: a fresh `GAME_BUILD` first.
- `tools/shino_overrides_list.py` lists the `registerFunction(0x...)` overrides and `case 0x...u: // native site`
  lines of `runtime/`; `bozo-externals` adds the library and kernel stubs from the symbol map (159 stubs).
- The runner passes the symbol map to the host (`FreeOptions::symbolMap`, `--symbols FILE`): the host binds the
  stubs to the engine's native functions by name; without it every stub is unknown.
- `tools/shino_rpc_names.py` (TTA's `tta_rpc_names.py`) pairs every `sceSifCallRpc` caller with its server id and
  function number in the target and the references: it named libmc's clients (server `0x80000400`) and libcdvd's
  `sceCdInit` (`0x80000592`) and `sceCdSearchFile` (`0x80000597`) in one pass. libpad's clients (`0x80000100`, all
  function 1) need reading. `tools/shino_disasm.py` disassembles with the map's names (capstone, in the WindowsApps
  Python: `py tools/shino_disasm.py game/SCES_539.31 0xADDR [bytes]`).
- `tools/shino_prepare.py` writes `build/bozo/shino_prep/shino.elf`, the image bozo-recomp translates and the runner
  loads (program headers unchanged; the SHA-1 is checked). The ELF's one section covers code, VU microcode and data
  alike: translated as is, ~1 MB of data became "functions" (one 13.8 MB generated file). The section is cut to the EE
  code, `0x100000-0x4f1500` (the VU microcode starts at `0x4f1500`, right after the last `jr ra`), and a second code
  section is added for the **C++ static constructors** the linker left among the data, `0x614b80-0x617484`: their
  table `0x617490-0x6174e4` is walked by `0x101340` (called from `0x100c30`, from main `0x100ba0`), and each
  constructor registers its object's destructor through `0x101310`. No `jal` from the EE code reaches past
  `0x4f1500`; the other R5900 code in the data, `0x524d18..0x526238`, reads kernel memory (`0x80075300`): the SDK's
  kernel patch, which the engine's native `_InitSys` replaces. The data after the constructors (`0x6174f0`: address
  ranges `0x101000`, `0x101050`, ...) is CodeWarrior's exception table: the game is a CodeWarrior build, like Dark
  Cloud and Onimusha.
- `bozo-recomp` translates `shino.elf` into 32 files (`build/bozo/shino_gen/`, prefix `shino`); the lists live in
  `build/bozo/shino_prep/` (bozo-recomp removes any other `shino_*` file in its output folder).
- `scripts/build_runtime.sh` (cmake + ninja), `scripts/run.sh --frames N [--profile-io]`.

## Boot, step by step

Each was a stop of the headless runner (`scripts/run.sh --frames 300`), 2026-11-23.

1. `syscall 116 at 0x2cfd4c`: SetSyscall, from the SDK's kernel patch `0x2cfc48`, called by `InitSys` `0x2cfd58`
   (crt0 calls it before `FlushCache` and main; it then calls `InitThread` `0x2c67b8`). Named in
   `recomp/shino_symbols_reviewed.txt`, and the runner given the symbol map: `_InitSys` is answered natively.
2. `jump to 0x614b80: no generated code`: the C++ static constructors, outside the code section (Build, above).
   Added as a second code section by tools/shino_prepare.py; all 21 run.
3. `no code at 0xffffff`: the stack. crt0 calls SetupThread with stack `-1` (the SDK's default `_stack`: "the end
   of RAM"), size `0x30000`; the engine returned `-1 + size`, an odd stack pointer inside the program, and the first
   return read garbage. Fixed in BozoEngine (`Kernel::threadSetup`: stack -1 is the `size` bytes below 32 MB).
4. `syscall 120` (`sceSifSetDChain` in `sceSifInitCmd`): `sceSifInitRpc` `0x2c8fa0` named, with the IOP reset
   (`sceSifRebootIop` `0x2cf110`, `sceSifSyncIop` `0x2cf0c0`), the module loads (`sceSifLoadModule` `0x2cebe0`,
   `sceSifLoadStartModule` `0x2cec00`) and `sceCdMmode` `0x2d3220` (S-command 0x22).
5. A bind loop in libcdvd: `sceCdDiskReady` `0x2d3000` (SDK 3.0's server `0x8000059c`, falling back to
   `0x8000059a`).
6. A bind loop on the fileio server `0x80000001`: `sceFsInit` `0x2ca868` and the fileio calls by their RPC function
   number through SDK 3.0's call wrapper `0x2ca1d0` (open 0, close 1, read 2, write 3, lseek 4, ioctl 5, getstat
   0xc). The game checks each file with `sceGetstat`, which BozoEngine did not answer: added to the engine's libcdvd
   (a disc file's size; the image opened first, as sceOpen does).
7. The game opens `cdrom0:\VOLUME.DAT;1` in a retry loop until getstat succeeds (6), then libpad's bind loop:
   `scePadInit` `0x2d37f8` and libpad named in TMB's order (`scePadPortOpen`, `scePadRead`, `scePadGetState`, ...).
8. `mfc0 28` in `_sceSDC`: `SyncDCache` `0x2c62d8` and `InvalidDCache` `0x2c6418`.
9. The game's own path reset `0x4454a0` (VIF0/VIF1/GIF FBRST, the VUs' through VI28): an override returning at once.
10. The first frame: `sceGsResetGraph` `0x2c1d28` and `sceGsSetDefDispEnv` `0x2c1fe0` named; libdma named by what
    each function does (SDK 3.0 shares one wait helper between them): `sceDmaSend` `0x2c3e80`, `SendN`, `SendI`,
    `Recv*`, `sceDmaSync` `0x2c4120`, `sceDmaWatch`, `sceDmaPutStallAddr`.
11. The render scheduler (below, "Drawing") and its VIF error masks in its set-up `0x444e40` (native sites).
12. A `switch` whose table base is loaded far from its `jr` (`0x4b5498`): bozo-recomp cannot find such tables;
    `tools/shino_entries.py` gives the targets of every function with an unresolved jump as entries
    (`recomp/shino_entries.txt`, `scripts/entries.sh`).
13. `sceSdRemoteInit` binds SDRDRV's `0x80000701`: the IOP sound modules compiled natively (below, "Sound").
14. The memory card check waits on `sceMcSync` `0x2d5f20` (with `sceMcEnd`, `sceMcMkdir`).
15. The movies (below), then the game's delays: SDK 3.0's timer library (`TimerUSec2BusClock` `0x2d1580`,
    `SetTimerAlarm` `0x2d1730`, `ReleaseTimerAlarm` `0x2d1950`, `DelayThread` `0x2c6a58`), answered natively by
    BozoEngine; guest code would wait for timer interrupts that never come.

Then the title screen and its menu, at full speed in the window.

## Drawing (bring-up path)

Shinobido builds each frame as a list of 8-byte commands its scheduler `0x4429d0` runs from the DMAC/INTC handlers
(word0's low byte: `0x01` VIF1 transfer, `0x02` GIF, `0x21` both with MSKPATH3 (the VIF1 chain with TTE), `0x40`/`0x41`
wait for the flip, `0x42` a counter's decrement, `0x4f` a call, `0x7f` a jump; chains or normal transfers by word0's
bits 8-9, QWC in 12-27). `runtime/shino_render.cpp` replaces it: the list is drained in one go, each transfer's DMA
chain walked; the vblank handler `0x442fb0` makes the flip (DISPFB1 / DISPLAY1 of the display environment, the field's
GIF chain) and publishes the frame. Nearly everything, the 2D included, is drawn by VU1 programs the game uploads with
MPG and feeds with UNPACK: `runtime/shino_vu1.cpp` reads the VIF1 stream (STCYCL, STMOD, STMASK, STROW/STCOL, the
TOPS double buffer) and runs the programs, recompiled (below, "VU1 microprograms, recompiled") or interpreted (pair
semantics: the lower reads before the upper commits; Q's latency; the MAC flags 4 pairs late; branch delay slots; the
E bit; vf0 the constant (0, 0, 0, 1)). XGKICK's packets (PATH1),
DIRECT's (PATH2) and the GIF channel's (PATH3) go to `runtime/shino_gs.cpp` / `shino_gs_state.cpp`: the GS registers
are kept, primitives become `Renderer::draw` triangles in window pixels (each vertex less its context's XYOFFSET, an
identity matrix), and the textures are decoded from a copy of the GS local memory the image transfers fill (the GS's block and
column arrangements, checked as permutations at start-up). Only the draws into the displayed frame buffer are shown.

This is a bring-up path, not the house style: the other ports answer the game's own draw functions natively with
data converted offline. It gets the menus on screen and gives a reference picture to replace it piece by piece.

Debug switches: `SHINO_TRACE_LIST` (the command list), `SHINO_TRACE_FLIP`, `SHINO_DUMP_PRIMS=<flip>`,
`SHINO_DUMP_KICKS=<flip>`, `SHINO_TRACE_PATH1=<flip>`, `SHINO_TRACE_VIF=<flip>`, `SHINO_TRACE_KICK=<flip>`,
`SHINO_DUMP_MICRO=<flip>` (VU1 memories at each program start, for `tools/shino_vu1_disasm.py`),
`SHINO_TRACE_PROGRAM=<flip>:<n>` (one program stepped pair by pair), `SHINO_TRACE_DRAWS`, `SHINO_TEST_QUAD`,
`SHINO_TRACE_PATH3=<flip>` (the GIF chains held behind MSKPATH3: DMA pieces and GIF tags),
`SHINO_PICK=<flip>,<x>,<y>[,<x>,<y>...]` (every triangle over those window pixels, in drawing order: texture, TEST,
UVQ, Z), `SHINO_DUMP_TEXTURES=<flip>` (each texture decoded from that flip on as `build/tex/<tex0>_<w>x<h>.rgba`).
Hidden runs: `--hidden --mute` (offscreen, no sound).
Screenshots: `PS2X_CAPTURE_SCENE=1 PS2X_SCREENSHOT_AT=<s>,... PS2X_SCREENSHOT_DIR=<dir>` (the offscreen picture: the
back buffer reads black when the window is not visible).

## Sound

LIBSD, SDRDRV, TORAST and TORASE are statically compiled (`tools/shino_bozo_audio.py`, BozoEngine's
`tools/native_irx`) and run by the engine's compiled-library host (`runtime/shino_audio.cpp`); TORAST streams the
music archives through the host's `ioman`. The pad, memory card, CD streaming and USB modules are answered at their EE
APIs.

The title's music first came out as noise (a capture: from 6.5 s a steady level, zero crossings at ~23 kHz, values
with no structure). TORAST allocates its music buffers down from the last byte of sound memory
(`0x1fffff - 0x28000 = 0x1d7fff`) and passes that odd address both to `sceSdVoiceTrans` and to the voice's SSA. The SPU2
takes both in units of 8 halfwords; BozoEngine's mixer aligned the voice's start but `sceSdVoiceTrans` wrote at the
exact byte, so every ADPCM block decoded 15 bytes off. Fixed in BozoEngine (libsd: the transfer address in 16-byte
units, PR TheBozos/BozoEngine#127); the capture now has the level and zero crossings of music.

### In play (2026-11-24)

TORAST owns RPC server `0x12345`, TORASE (the effects) `0x11111`. In play the game streams ADPCM to TORAST: command
`0x80e0`, four 348-byte pieces a frame, which play as one stereo pair of voices (the music, and the cutscene's sound).
It hands TORASE a 308-byte block each frame (command `0x20000000`). Effects key voices on as the ninja acts (sword,
jump: 3 to 5 key ons every 50 frames), few while he stands or walks. In the pause menu the game freezes the stream: its
two voices hold their last sample (a constant level in a capture, as the SPU2's would). Loud effects over the music
clip now and then (up to about 100 samples a second).

Debug switches: `SHINO_TRACE_SOUND=<n>` (every n frames: key ons, voices playing, the peak; each core's input, its volumes, the master volumes and the mix switches), `SHINO_TRACE_RPC=1` (the
drivers' RPC calls by service and command every 250 frames; command | 1 counts the calls whose send buffer is not all
zeros), `SHINO_TRACE_RPC_DUMP=<frame>` with `SHINO_TRACE_RPC_SERVICE=<hex>` (16 calls' send buffers from that frame).
`--wav FILE` records the mix in the game's own time (headless too).

## Movies

libmpeg is named (`sceMpegInit` `0x33d040`, `sceMpegCreate` `0x33c498`, `sceMpegDemuxPssRing` `0x341330`, ...) and
decoded natively (FFmpeg); the pictures come through `bozo::render::setMoviePictureHook`, and the movie's vblank
handler `0x326860` swaps with `sceGsSwapDBuff` (answered by the port: the picture published as the backdrop, the
frame ended).

The sound: the player (`0x327410`, on the main thread) demuxes the PSS from its `0x50000`-byte read ring. Its PCM
callback `0x327f30` copies each audio packet (4073 or 4059 bytes: odd sizes) into a `0xc000`-byte EE ring
(`0x672540`), and returns 0 when that ring has no room; a thread sends it to the IOP's `0x6000`-byte sound buffer
in 1 KiB blocks through `sceSdRemote` block transfers (`0x325ce0` / `0x325f10`), placed by the SPU2's transfer
address (`sceSdBlockTransStatus`). The player starts showing pictures once that buffer has its first `0x6000` bytes.
The port's settings in BozoEngine:
- `picturesAhead = 32`: the first audio packet comes 14 pictures into the stream, so the demux reads that far ahead.
- `sdkDemux`: each packet's callback runs before the demux goes on, and a refused sound packet stops the demux
  before it (the next call gives it again), as the SDK's libmpeg does. Without it a refused packet was lost, and the
  sound after an odd-sized one was read a byte off: noise, from about 28 s into the intro. The video callback's 0
  is not waited for: the native decoder takes the video from the demux, and the game's own IPU input ring
  (`0x6724c8`) is never drained.
- `useBlockTransStatusAhead` (the sound host, `runtime/shino_audio.cpp`): libsd's `sceSdBlockTransStatus` reports the
  transfer address one 1 KiB block ahead of the sample playing, as the SPU2 does: at the play position itself the
  player's ring read as empty once full, and was overwritten.

The demux copied the stream into its pending buffer a byte at a time (a guest translation each, 0x800 a sector); the
ending's and the credits' long movies were decode-bound, about 3 minutes headless. It copies whole runs from the ring
now (BozoEngine `appendStream`, 2026-11-26): 44 s, the same pictures and flips.

The movies still played at about 60% speed in the window, sound or none (80% headless; the 42 "new pictures" a second
the window counted were the vblank handler's backdrops, one a field, not movie pictures; `BOZO_TIMING_LOG=1` prints
the pictures' wall time, vblank and EE time). Each field took 23 ms of the host's time: 65,000 dispatches, 56,000
stops and 9,300 handlers, nearly all the PCM callback `0x327f30`. With `sdkDemux` a sound packet the callback refuses
(the EE ring full) ends the demux call and is offered again by the next, as the SDK does; on the console the player's
turn between two calls takes time, here none, so the player spun until its sound thread made room. A demux call after
a refusal now costs 0.2 ms of EE time (BozoEngine `kRefusedDemuxCycles`, TheBozos/BozoEngine#158): 102 handlers a
field, 1.4 ms of host time, 25 pictures a second in the window, the pictures' EE timing unchanged (30 every 60
vblanks), the intro's sound without a gap. The fight into the ending and the credits: 27 s headless.

**In the window at 60 (2026-11-28).** While a movie plays the kernel runs PAL's fields (50 a second, 20 ms of game
time and 960 samples a frame), but the window's pacer held every one-field frame to 60 a second: the movies ran a fifth
fast and the real-time sound hold (FreeHost `holdToHostTime`) cut a fifth of their sound, about 10 s of the intro's
69. The pacer now counts each frame's fields at the kernel's own field length (`Kernel::field()`) and caps at the rate
that makes (50 in a movie, 60 in play at 60, 25 in play at 25). Checked against the disc's own PCM (the PSS's
private stream 1: `SShd` / `SSbd`, 48 kHz stereo, 512-byte interleave): the intro recorded from the window in real time
correlates 1.000 every second at one lag (77 s); headless, the intro and New Game's `S110` (174 s of it) likewise.
Play at 60 in the window drifts 0.1% against game time (the pacer's integer 60 against the fields' 59.94), which
BozoEngine's hold resamples (TheBozos/BozoEngine#164).

The ending, replayed from `build/final1.state` (the final fight) with `build/cyc/final2`'s inputs (`pad.txt`, `tp.txt`:
the kill loop; `SHINO_CHEAT_KILLS`, `_HEALTH`, `_UNSEEN`, `SHINO_60FPS=0`): the fight won at the same vblank as when it
was played, then `S500` (62 s), the credits `STAFF.PSS` (232 s) and `S510` (58 s). Each correlates 1.000 with the
disc's PCM every second it has sound, at one lag a movie, headless and in the window in real time alike.

The Acquire logo (`ACQUIRE.PSS`) is silent on the disc: its sound track (48 kHz stereo, 512-byte interleave, as
`NINJA.PSS`'s) is 895K samples of zero. The port feeds it to the SPU2's input like the others (core 0's input, its
volume 0x7fff, the master 0x3332); `NINJA.PSS`'s track peaks at 32387 and plays.

`SHINO_SKIP_MOVIES=1` answers `0x327130` as a finished playback (each movie skipped); `SHINO_TRACE_MOVIE=1` prints
the sound feed (`0x672540`: its EE ring bytes, the IOP buffer's write position, the bytes sent) every 25 fields.

## 3D (New Game to gameplay)

"New Game" plays the story movie `S110.PSS`, loads the castle and runs the opening in-engine cutscene, then gameplay.
What it took:
- **VU0 microprograms.** The 3D (collision, culling) calls VU0 programs with VCALLMS at 19 entries (no VCALLMSR;
  `tools/shino_vcallms.py` lists them), from microcode the game sends to VIF0. The VU1 interpreter in
  `runtime/shino_vu1.cpp` serves VU0 too: a second unit with VU0's 4 KB memories, its registers copied from and back to
  the EE's COP2 state around each program, its data memory the runtime's (the EE reads and writes it at 0x11004000).
  Each entry is registered with `Registry::vu0Program` (`runtime/shino_render.cpp`).
- **VIF0.** The microcode loader `0x231ec8` (a VIF0 chain, TTE, skipped when it is the chain loaded last at `0x523228`)
  is overridden: its chain's MPG and UNPACK codes go to the port's VU0. Two other senders (`0x1ec118`, `0x21c8a0`) set
  CHCR's TTE and call `sceDmaSend(VIF0, chain)` inline: native sites drop the CHCR read and write and hand the chain
  (`0x4f1500`, `0x4f1a80`; `tools/shino_vif0_micro.py` extracts their microcode) to the port's VU0 where the call's
  delay slot makes its address. libdma's native send completes the transfer.
- **VU0 code memory.** The collision search `0x1ebb30` indexes the VU0 data arrays with the lane its last round chose
  (`0x1eadb8`), -1 when none, so it reads `0x11003fec`, just below VU0 data memory, inside the code memory's mirror.
  The console allows it; the port gives its VU0 code memory to the host (`Registry::vu0CodeMemory`, BozoEngine #130)
  so those reads reach it.
- **VU branches wrap.** The 3D's VU1 program branches back from `0x18f0` to `0x3978`, past the start of code memory:
  a branch target is taken modulo the code memory's size. Before that the program fell through and ran into the next
  routine for 4M steps (the "did not end" messages), at under a frame a second.

Debug switches: `SHINO_TRACE_VU0=<n>` (the first n VU0 programs: entry, VI registers, the data memory's nonzero
quadwords, VF registers after), `SHINO_DUMP_MICRO=<flip>[:<first>]` (from the flip's first-th program),
`BOZO_FAULT_REGISTERS=1` (the registers with a fault). The "did not end" message names the flip and the program's
index in it, for `SHINO_TRACE_PROGRAM`. Pad scripts drive the runs: `--pad-script FILE`, entries
`<frame>:<BUTTON>/<frames held>` (`1000:CROSS/6` picks "New Game" on the title; START skips a cutscene).

## 3D textures and depth

Three things made the 3D's surfaces wrong (flat colours, green walls, rainbow stripes, streaks):
- **PATH3 order.** The textures go through the GIF channel (PATH3) in the same list op as the VIF1 chain that draws
  with them (`0x21`). The GIF chain holds one EOP packet group per texture (palette, image, TEXFLUSH); the VIF1 chain
  lets each through just before the draws that use it with FLUSHA, MSKPATH3 0, MSKPATH3 1 (143 groups, 144 unmasks a
  frame at the castle). Sent whole before the VIF1 chain, the textures sharing the streaming area (TBP `0x2800`)
  overwrote one another before anything was drawn. `runtime/shino_render.cpp` now holds the GIF chain and sends one
  group at each unmask (`path3::unmasked`, from VIF1's MSKPATH3); what is left goes after the VIF1 chain.
- **Depth.** The 3D tests GEQUAL on a Z buffer (TEST `0x5140b`): up to 256 triangles cover one floor pixel, buildings
  behind it included. The draws now go through `Renderer::draw` in submission order with GS Z per vertex, TEST's
  ZTE / ZTST (ALWAYS no test, NEVER not drawn), ZBUF's ZMSK for the write and its PSMZ for `Screen::depthMax`.
- **The alpha test's failing pixels.** TEST's AFAIL is FB_ONLY: a texel below AREF 0x40 is still drawn, without its Z.
  Such a batch is two passes: the test as given, then the opposite test without the Z write (ZB_ONLY: Z and no colour;
  RGB_ONLY: no alpha, no Z).
- **Perspective.** STQ draws hand the GS's Q to the renderer (`Material::useQ`), S / Q and T / Q interpolated in
  perspective as the GS does.

## Speed

The game runs at 25 frames a second (PAL pacing, below), and play holds it in the window: about 40 frames a second
of headroom headless. A gameplay frame was about 66 ms (2026-11-23); what it took, by `SHINO_PROFILE=1` (each part's
time a flip, exclusive; `SHINO_RATE=1` the rate alone):
- **VU1** (1.9M instruction pairs a frame in play, 3.4M at the castle's load): recompiled since (next section). The
  interpreter, for what the compiled code hands it: each pair decoded once (`Decoded`, checked against the raw words, so
  a new MPG needs no invalidation); the upper's arithmetic on whole vectors (SSE: MAX / MINI as `std::max` /
  `std::min` on ±0, NaN 0, clamped), the common lower instructions from the decoding (`lowerFast`), the rest through
  the scalar `upper()` / `lower()`. `SHINO_VU_SCALAR=1` runs the scalar path, `SHINO_LOWER_SLOW=<mask>` the lower
  kinds in the mask through `lower()`: the checks.
- **VIF**: codes counted in an array (a `std::map` before); a command's data used in place when the chunk holds it all;
  UNPACK's common case (no mask, no fill, STMOD 0, whole-byte elements) without the bit reader.
- **Uploads** (all CT32 or CT16, about 1 MB a frame: the 4- and 8-bit textures go up as 32- and 16-bit pixels):
  gathered and written when complete, by whole GS blocks (a compare and a copy of 256 bytes) when aligned, by rows
  otherwise; a page is marked written only when a value in it changes.
- **Textures**: decoded ones also kept by the hash of the bytes they come from (the game streams its textures through
  a shared area every frame: swapped back in, a texture is not decoded again); the last primitive's texture reused
  while nothing was written. Decodes down about four times.
- **The GS translator**: the materials made again only when their registers change; primitives of the same material
  and texture merge into one batch, a two-pass (AFAIL) run keeping its passes in two (before, two batches a triangle).
- `SHINO_CHECKSUM=1`: a hash of every vertex drawn, every 500 flips (`SHINO_CHECKSUM_EVERY=n`: every n); all the
  changes above keep it, through the boot, New Game, the cutscene and play. The native 3D batches have their own,
  printed after it (`native`).

## VU1 microprograms, recompiled (2026-11-24)

The game keeps all its VU1 code in its executable, as DMA packets ready for VIF1: a tag (cnt or ret) whose data are
only NOP and MPG codes, each MPG's instruction pairs after it. It sends one before the programs that use it, about 25
a frame in play (`SHINO_VU_SURVEY=1`: the MPG uploads by EE address, and the programs run, by start and the code
loaded). The 3D sets fill pairs `0x000` to `0x7ff` from 256-pair MPGs; small 2D sets load over the start of one.

`tools/shino_vu1_recomp.py` finds every such packet in the player's executable by its shape (123 sets, 126,853 pairs)
and writes one C++ function per set into the build (`build/bozo/shino_vu1_gen/`, eight files; nothing from the disc in
the repository). The compiled code runs the interpreter's own operations (`runtime/shino_vu.h`, shared with
`runtime/shino_vu1.cpp`), pair by pair with constant operands: the upper computed before the lower, committed after
it; the branches' delay slot; the E bit; FMAND / FMEQ / FMOR on the MAC flags of 4 pairs earlier. What no instruction
can see is left out, from the control flow of the set:
- Q's countdown, where no DIV / SQRT / RSQRT result can still be pending (forward, the longest countdown at each pair);
- the MAC flags' history, where no FMAND / FMEQ / FMOR reads it within 4 pairs and the program goes on in the set;
- the MAC flags themselves (and STATUS's two bits from them), where the next result replaces them before any read.
The rarer instructions (XGKICK, the EFU, FS*, the R register) go through the interpreter's functions. A branch in a delay slot, or an E bit on a branch, would go to the interpreter (none in this game).

At run time (`runtime/shino_vu1.cpp`): a program runs in the set whose code is the one loaded at its pc, checked by
64-pair segment and checked again only after an MPG changed the segment (`vu::segmentOk`); where the program goes on
in another set's code (the 3D sets' last pairs stay loaded under the next set), it moves to that set. Every pair is an
entry (a program's start, JR's targets), with one condition: Q's countdown no longer than the code there counts down;
otherwise the interpreter runs the pairs until a set can take the program back.

The registers are the compiled function's locals (`f1`-`f31`, `fa` the ACC, `i1`-`i15`, Q's value, its countdown
and pending value, I): loaded from the unit on the way in, stored back on the way out (one exit) and around the
interpreter's functions (`SHINO_LOAD` / `SHINO_STORE`). The data memory's stores can no longer alias them, so the
compiler keeps them in registers or its own stack slots instead of reloading the unit after every store, and a dest
field's lanes are a constant mask. The operations on values (`arithV`, `blend`, `opmulaV`, `itofV`, `clipV`,
`divideResult`...) are the ones the interpreter's forms on the unit call. The VU1's part of the castle's load went
down by about a third (the game thread's CPU time a frame 18.5 to 16 ms, the cutscene 10.3 to 9). The generated code
takes about 4 minutes to compile now (1.5 before).

Checks: `SHINO_VU_VERIFY=1` runs each program compiled and then interpreted from the same state and compares
everything (registers, flags, Q's countdown, the history's last 4, data memory, TPC, kicks): the New Game run's 728k
programs and the play from the frame-5200 save state, none different. The vertex checksums (`SHINO_CHECKSUM=1`) are
the interpreter's. `SHINO_VU_INTERP=1` runs the interpreter alone.

Speed: at the castle's load the VU1 takes 8 to 10 ms a frame (3.4M pairs; about 30 ms interpreted). Headless, the load
and the cutscene's start went from 12 to 17 frames a second to 30 to 36, play from 29 to about 60. In the window, the
load and the cutscene's start hold 24 to 25 frames a second (16 to 17 before), and play near several guards 24 to 25
(down to 19.5 before). The GS translator (10 ms a frame at the load), VIF (6 ms), the texture decodes and uploads were
then the larger parts (next section).

### VU0 compiled too (2026-11-26)

The VU0 microcode (the packet at `0x4f2a70`, 478 pairs) is one of the 123 sets, but ran interpreted. It runs compiled
now: each unit keeps its own segment versions and checks (a VU0 MPG no longer invalidates the VU1 sets, nor back),
the set lookup keeps to the unit's code size (pcMask), and the compiled loads and stores address the unit's own data
memory (`mem1`: `v.data`, `qwMask`; it read VU1's before, which `SHINO_VU_VERIFY=1` showed as zeros loaded in the
programs at `0x520` and `0x4e8`). Verify names the unit and prints the differing registers (compiled, interpreted,
at entry). None different over 600 frames of VU0 code and 500 of play (347k VU1 programs). `SHINO_VU0_INTERP=1`
interprets VU0 again. A small gain: 1 to 2 ms in the heaviest flips.

### A busy fight, measured (2026-11-27)

Where the port falls short: the uncapped window runs of the missions (`build/cyc/*/run.txt`, `[window]` lines). Every
stretch under 22 game frames a second was a movie (the demux, above); gameplay dipped to 21 to 33 only while other runs
loaded the machine. Replayed alone, the busiest (r94: a town at night, guards fought, from `q93.state` with its pad and
teleports) never goes under 52 game frames a second uncapped (the game needs 25). Sampled there (flips 6000 to 8750):
- **VU0's calls.** The game calls about 10,000 VU0 programs a frame, of about 7 pairs (a collision loop, `0x1eadb8`,
  calls `0x4e8` and `0x4b0` each turn). `vu0::run` copied the 31 vf registers in and out around each: 15% of the game
  thread, mostly stalls on the copies. The VU0 unit now uses the EE context's vectors in place (`Unit::vf` a pointer:
  VU1's own `regs`, VU0's `ctx->vu0_vf`); vi, ACC and the rest are still copied. 2%.
- **MMI.** The same loop's pcgtw / pmaxw / paddw were scalar loops through the stack (BozoEngine's `ops_mmi.h`, lane
  loops over the union): 10%. They are SSE2 now (TheBozos/BozoEngine#155, 42 helpers, checked against the loops on
  8.4M random cases); the function no longer shows.
Together the stretch's samples went from 20,921 to 15,534 (26% less CPU), the VU0 and VU1 program and pair counts the
same; `SHINO_VU_VERIFY=1` from `q93.state` into the fight: 52M programs, none different. What is left there: the
compiled VU1 code 35% (images 45, 0 and 67: the clamping, the dest blends, the pair count and Q's countdown each pair,
spills of the 32 vector locals), the EE code 26% (spread), the VU call path 9%, the GS translator 7%, VIF 6%.

Then the VU call path: about 90 times the VU0 code's own time (`shino_vu1_image_2`: 13 samples, the chain to it
1,160). Trimmed: VU0 programs run the image last found at their pc directly (`runVu0Compiled`, without
runProgram's VU1 bookkeeping; SHINO_VU_VERIFY, SHINO_VU0_INTERP and SHINO_TRACE_VU0 take the full path), `vu0::run`'s
vi copies kept scalar (a 16-byte load of halfwords just stored one by one stalls), and BozoEngine finds the port's VU0
programs in a table by pair instead of a search (TheBozos/BozoEngine#157). The chain is about a sixth shorter (other
programs on the machine made the totals vary by a third between runs); the vertex checksums over 8,500 flips are those
of VU0 interpreted. What is left of it is the calls themselves (the EE code to the engine's services, the host, the
port's entry) and the segment check. The compiled VU1 code stays the largest part: over SSE2 its cost is mostly the
VU's float rules (NaN 0, the clamp; the dest blends three logic operations; GCC already drops a blend of all four
fields), so a gain there would need SSE4.1 (one-instruction blends), a requirement the port does not have.

## The GS translator and VIF, faster (2026-11-24)

Measured with `SHINO_SAMPLE=<first flip>:<last flip>` (`runtime/shino_profile.cpp`: the game thread's instruction
pointer every millisecond, written to `build/samples.txt`; for a sample in a DLL, the executable's function that
called it) and `tools/shino_samples.py <executable>` (the samples by function, from the symbol table and the DLLs'
exports); `SHINO_RATE=1` also prints the game thread's CPU time a flip, steadier than the rate while other programs
load the machine. At the castle's load (flips 1600 to 2100 of the New Game run), what was found and done:
- **getenv a VU program.** `SHINO_TRACE_PROGRAM` was read at each program's start, 1,300 a frame: 12% of the game
  thread (Windows' getenv is slow). Read once.
- **Textures decoded again and again** (86 a frame at the load, 37 in the cutscene): the hash that finds a texture
  decoded before covered its buffer-width rows and 8 KB more, and the whole palette area, and was seeded with where
  the texture is. The game streams its textures through shared areas, next to other textures and palettes that
  change, and the same texture into different slots. The hash is now of the GS blocks the texture's pixels are in, the
  palette's colours it uses, and what the picture depends on (format, size, TEXA), not where it is: 0.4 decodes a frame
  at the load, none in the cutscene. The 64 textures used last are kept (a 3D frame alternates between a few between
  uploads), and a texture's pixels are decoded by one loop per format.
- **UNPACK** (200k vectors a frame: V2-32, V3-32, V3-8, V4-8 unsigned, CL above WL): one function per element shape,
  the destination stepped (it was two divisions a vector).
- **Draws**: the frame's vertex vectors kept from frame to frame (they were freed at each flip and grown again); no
  copy of the texture's shared pointer a primitive; the frame buffer's list kept from one primitive to the next; the
  primitive's vertices pushed one by one (a memmove call a primitive before); the vertex queue a fixed array; an
  XGKICK's PACKED data run in the translator's own file (no call a quadword).
- **VU1**: OPMULA / OPMSUB (the 3D's cross products) inline in the compiled code (they went through `upper()`).

Then the uploads and the draws (`SHINO_PROFILE=1` also prints the uploads a flip: about 200 at the castle's load, 1.3
MB, nearly every 256-byte block of them changed: the game streams different textures through the same areas each
frame):
- **The held GIF chain** (PATH3 behind MSKPATH3, `sendHeld`) went to the translator one quadword a call, so an image's
  pixels came to the upload 16 bytes at a time and were always gathered into a copy. A tag's data now goes as one run
  (as far as the DMA piece holds it): an upload whose pixels arrive at once is written from the DMA data, no copy.
- **The whole-upload hash** (to skip an upload of the bytes already there) never skipped one in 3D: gone (each block
  is still compared, and a page is marked written only where something changed).
- **Blocks** (CT32 8 x 8, CT16 16 x 8) put together with SSE2 unpacks of their rows (a CT32 row's pixel pairs are
  8-byte runs, two rows interleaved; a CT16 row's pixels p and p + 8 alternate), each 16 bytes compared as it is
  stored; checked against the column tables at start-up (`writeBlock32` / `writeBlock16`).
- **The textures used last** stay good after an upload elsewhere: the generation over their own pages compared.
- The vertex queue's shift spelled out (GCC made the loop a memmove call).

Then the primitives' assembly (30,000 primitives a frame at the castle's load, nearly all triangles from XGKICK's
PACKED tags):
- **A tag at once.** A PACKED tag whose registers are only ST, RGBAQ, UV, FOG and XYZ (and NOP) cannot change what its
  primitives are drawn with: PRIM, the context, the texture, the materials, the batch are found once, at its first
  triangle drawn (`packedFast`), and each triangle is made into the batch as its vertices come, with no call a
  register, a vertex or a primitive. Other tags, and every tag while a primitive trace is on, go register by register
  (`packedOne`, `vertexKick`, `emit`); both share `makerFor` (the texture, U / V's scale) and `targetFor` (the
  materials and the batch).
- **A vertex's Q is RGBAQ's** (2026-12-21, issue #25). A PACKED ST's third word is Q for the next RGBAQ, not for the
  vertex: both paths took the last ST's. The flames' sprites (the 2D sprite program, `spriteVertices` natively) come as
  ST, RGBAQ, XYZ2, ST, XYZ2: both corners have the first ST's Q (1), and the second ST's third word is whatever the
  game left there (0, denormals, NaN). Divided by it, the second corner's U ran to infinity and the flame's fire drew as
  thin vertical streaks, at 25 as at 60 (picked at a flip with `SHINO_PICK`: `uvq=(inf ...)`). Checked on the courtyard
  brazier, native and VU paths alike; the regression scenes the same but for flames and leaves.
- **U / V by multiplication.** U / 16 / width with the width a power of two is U times the exact 1 / (16 x width): the
  same bits, without the divisions.
- `emit`'s triangles are made into the batch (no copy from a scratch vector).
The vertex checksums are the same through the New Game run and 3,000 frames of play; the castle's load about 10 to 9.5
ms of CPU a frame (the machine less loaded than for the numbers below).

Then the renderer's copy: the batches' vertices were copied into the renderer's frame at the flip (`Renderer::draw`,
3 to 6 MB a frame at the castle's load). BozoEngine's renderer now takes draws assembled in place
(`appendVertices`, `drawRange`, `continueFrame`): the primitives' vertices are made straight into the frame being
built, a batch is a range of them drawn at the flip, a two-pass draw's two batches share one range (no second copy
either), and a batch grows only while its vertices are the last made. A movie's picture, a frame the port starts
itself, drops the game's draws first (`gs::dropDraws`: beginFrame empties the vertices). The copy's 2 to 4.5% of the
game thread is gone (`appendVertices` and `drawRange` about 1.7% together); the vertex checksums and a gameplay capture
are the same.

The game thread's CPU time a frame (headless): at the load 32 ms before (the VU1 recompiled), about 15.5 now; in the
cutscene 18, about 7.5. The GS translator and VIF take about 5 ms of the load's 17 (the VU1 about 6.5); the renderer's
own copy of the vertices (BozoEngine's `Renderer::draw`) about 2.5%. Vertex checksums unchanged.

## The frame-end wait (2026-11-24)

`0x443640` ends the game's frame: after its DMA set-up it waits (`0x443728` to `0x443760`) while the frame counters
`gp-0x6810` and `gp-0x6814` differ or the byte `gp-0x6800` is set (the vblank's handler changes them), calling the idle
callback `gp-0x6854` each pass when there is one. Each pass charges 32 EE cycles at its checkpoint: the wait was 1.07
billion passes over the New Game run (346,000 a frame), up to a third of the game thread's time in the menus. The
callback is never set in this game (the port's count: none in the New Game run or in play).

A native site at `0x443728` (the poll's first load, `runtime/shino_port.cpp`) makes the load, and when the loop will go
round again with no callback, charges the clock to the next scheduled event (`Kernel::nextEvent`: the vblank's start
or end, a native deadline), as the dispatcher does when every thread waits: the next checkpoint takes the vblank,
which the loop would have reached pass by pass. 13,815 passes over the run instead. The vertex checksums are the same
through the New Game run and 3,000 frames of play from the save state (`SHINO_NO_WAIT_SKIP=1` runs the loop as it
was). The game thread's CPU time a frame: the menus 1.0 to 0.3 ms, the castle's load 14 to about 11 (headless); in
the window the load and the cutscene hold 25 frames a second at 14 to 24 ms of the 40.

## Scissor, FBMSK, the frame as a texture (2026-11-24)

`SHINO_SURVEY=1` counts the primitives by what the renderer was not doing, every 250 flips. From the boot through the
cutscene and play:
- **The previous frame, blended over the new one.** Each frame one full-screen triangle fan (TEX0 `0x264020000`: CT32,
  512 x 512, at the other displayed buffer; ALPHA `0x44`, the vertex alpha) draws the frame shown last over the frame
  being drawn: an afterimage (the cutscene's moving figures trail). The port's GS memory has no rendered frames, so the
  fan blended old memory (black) instead, which darkened the sky. A CT32 / CT24 texture at a displayed frame buffer
  other than the one drawn into is now the renderer's previous frame (`Material::fromFrame`, `kPreviousFrame`), u and
  v across it by TEX0's size.
- **FRAME's FBMSK.** About 16 textured primitives a frame in play mask all 32 bits (depth only): a channel whose 8 bits
  are all masked is not written (`Material::colourMask`).
- **Scissor**: never narrower than the frame in these scenes. **Offscreen draws** (into a buffer never displayed): none.

## Play past the first area (2026-11-24)

From a save state at frame 5200 (`--save-state FILE --save-state-at 5200` on a New Game run; the game uploads its
textures again each frame, so the state's missing GS memory is back after one frame), scripted runs (`--load-state`,
the pad script and `--frames` in the state's own frame numbers) went through the castle grounds: running, wall climbs,
jumps, the second tutorial message, guards that spot the ninja and fight him, his health going down. 13,700 frames
headless (about nine minutes of play) and 14,000 in the window: no fault, no unknown device access, no unanswered
call. Play holds 25 frames a second, down to 15 to 18 for a while near several guards.

The pause menu's screens open and draw: Check Mission (three pages: the mission's picture and story, then its type,
destination and requirements), Controls (the pad's diagram), Settings (sound, the BGM / SE / voice volumes, aspect
ratio, brightness, blood, vibration, camera). Settings offers a 16:9 picture ("16:9 (Widescreen)"): the game renders
it anamorphic, so the port's 4:3 window would squeeze it. Since 2026-11-30 it counts as the port's widescreen
(docs/NATIVE_3D.md, "The game's own 16:9").

**The Settings page across the toggle** (2026-12-21, issue #21). With a widescreen on, toggling Aspect Ratio spread
the page's letters and clipped its labels. The game's other readers of the byte 0x64fec9 (camera set-ups, the letters'
spacing at 0x4f0d68 / 0x4f12f4, the menus' layout) now always see 4:3; only the Settings page and 0x10b1f0 read the setting.
The toggle (0x2a4a10) marks the menus' display object (gp-0x6ca0, +0x48) for a rebuild (0x172530), which makes its view
current (0x4c1d80) and copies the view's horizontal tangent into the screen's state (0x67aab4, 2 x tangent). The menus'
letters are drawn through the radar's view (0xebce10, camera 0x1103cd0), widened by 0x10b1f0 every frame. The state was
copied at boot, still 4:3; the toggle copied it widened (0x67aab4 4/3 to 16/9, the half width 384 to 288, found by
dividing two RAM dumps). The site at 0x4c1dd0 gives a port-widened view its 4:3 tangent there. Two 2D fixes go with it.
The selected row's marker (40 to 232 of 512) touches the divider (232 to 248); with its label, that element was anchored
to the left edge, away from the other rows. An element whose letters start in a column of picture-less letters now
follows them to the middle (regroupHud). Anchoring elements that cross into the middle third moved the equipment grid
and the Hideout's menus instead. And a letter wholly off the 4:3 screen (a "/" at 775 of 512, right of the Aspect Ratio
row) is not drawn; 48:9's view reached it.

To look at with a reference: a light disc under a crouching guard (dust, or a shadow blended the wrong way?), and the
strong yellow light on some walls. Looked at again 2026-11-30 against the press shots (Spong's nine PS2 screens): in
`docs/screenshots/2026-11-24-combat.png` the patch is a lighter quad with straight edges on the dirt by the guard; the
references show pale dust on the ground in a courtyard fight and nothing under a crouching guard on gravel. In the
current build guards crouching in the castle grounds' fight (`play5200`, the `a60` pad, Unseen off) have soft
shadows and no patch: not seen again, that spot of the courtyard not reached. The yellow light is the lanterns the
town's people carry (`mission2`: their walls and the ground lit warm about them); no reference shows the town at night.
The disc found again (`play5200` with `build/explore2.txt`, frame 5650: a pale ellipse with a hard edge under the
running ninja, in the mist by the willow). The scene is drawn into a 512 x 512 buffer (its pixel about 261,375 there;
`SHINO_PICK` now prints PRIM.FGE and F too). The one triangle only inside it: a 16 x 32 PSMT4 texture (TEX0
`2007db855140bec0`, CLUT32 at 0x3edc) that holds the path's gravel, opaque, normal blending (ALPHA 0x44), a uniform
pale vertex colour (0x67 0x6c 0x6c), F 255, depth tested GEQUAL: a patch of ground drawn again under the character.
The same with native 3D off (`SHINO_NATIVE_3D=0`, all through the VU programs and the GS translator) and from a fresh
boot through New Game (`ng4.txt` then `explore2.txt`): the game's own draw, nothing in the port found to change it.
Compared with PCSX2 (2026-11-30): the courtyard after the first bridge, the ninja running on the dirt, shows soft dust
at his feet and no disc in PCSX2; the port, the same route from a fresh boot, a hard pale disc there: the port's. The
disc's draws (`SHINO_DUMP_PRIMS` with a temporary upload trace) are a small mesh of the ground's own triangles about
the ninja (512-space 255-280, 368-416), drawn after this frame's upload of the gravel into their texture slot (TBP
0x3ec0, 16 x 16 PSMCT16 read as 16 x 32 PSMT4; CLUT 0x3edc), with vertex colours 0x23 to 0x6c: the game's shadow, a
second pass of the ground under a character in darker colours. In the port those colours come out as light as the lit
ground or lighter. Depth is not it (at the disc's pixel the ground at z 1457, the pass at 1892, GEQUAL). `SHINO_PICK`
now also prints each triangle's three z.

**The disc, fixed** (2026-11-30). Not the colours: the texture caches returned the right decode every time (each hit
checked against a fresh decode), but with the caches off the disc went, and with fresh copies of the same pixels too:
the batching. With batches never merged the shadow came out PCSX2's soft dark one. Both draws there are alpha-tested
with AFAIL FB_ONLY (TEST 0x5140b, the game's usual), which the port draws as a pair of batches: the pixels that pass
(colour and depth), then those that fail (colour only). The GS takes each primitive's passing and failing pixels
together, primitive after primitive; a pair grown over several primitives (merged pairs, or a whole VU packet in one
pair) drew all their passes, then all their fails. Dropping the fails took the disc and the dust away, dropping the
passes left only them: the dust about the ninja (overlapping puffs in one packet) had each puff's opaque middle write
its depth first and hide the soft edges of the puffs drawn after it, a hard pale disc. Now a two-pass primitive whose
source alpha (its vertices' alpha range through TCC / TFX with the texture's alpha range, kept per decode) passes the
test everywhere, or fails it everywhere, is a single-pass draw that merges as before (the opaque ground, most of the
scene); one that can do both gets a pair of its own, the VU packets' triangles placed one by one while their material
is two-pass, a native object as a whole.

And the texels' alpha: the translator stored a decoded texel's alpha scaled to 255 (`toRgba8`, 0x80 -> 255, since
the first boot), while BozoEngine's renderer takes the GS's own (0x80 opaque: its shader multiplies the sampled alpha
by 255 / 128, as `bozo::render::Texture` says). Every half-transparent texel counted twice, in blending and in the
alpha test: the dust's puffs near opaque, passing the test where the GS fails them. Now kept as the GS has it. Along
the PCSX2 route (a fresh boot, `build/scratch/pcsx2/run2_pad.txt`) the port's frames and PCSX2's now look alike: the
message boxes, the lantern carrier's glow, the courtyard's dust (soft, no disc), the shadow on the willow path a soft
dark blob. The town's lanterns light their walls less glaringly than in the captures before (the "strong yellow
light" above may have been this too). Uncapped in the window: `kab_fight` 174, `final1` 175, `mission2` 116 frames a
second (171, 176, 108 before). Checked: at 25 the paired run identical (the RAM: the renderer only); `mission2`,
`kab_fight`, `final1`, `chief`, `hideout7`, `scroll2` 3,500 frames each at 60, no fault.
Further along the route (to frame 6600, every 4 s, each against PCSX2's nearest frame): the routes part (PCSX2 goes
to the torch corner, the port stays along the white wall), but where they show the same things (the wall, the grass,
guards in front, the message boxes) they look alike; the torches too small in the shared frames to compare their fire.
The torch's fire, then: `build/courtyard.state` (frame 5200 of that route, the courtyard's entrance), the ninja
teleported to (-25, 0, 5) (`SHINO_TELEPORT_AT=5205:-25,0,5`, Cross four times for the tutorial's messages) has the
torch in view; PCSX2's route reaches it at 5550-5650. The fire is two PSMT4 textures drawn additively (ALPHA 0x48:
Cs x As + Cd), alpha-tested not equal 0. Side by side the same: a pale yellow flame, translucent against the white
wall, the same warm light on the wall. Its brightest 0.3% over 16 frames of the port and 10 of PCSX2's: 250, 217, 125
against 250, 229, 153 (ranges 240-255 / 192-245 / 108-145 and 237-255 / 209-255 / 124-216): PCSX2's core a little
whiter, its torch nearer the camera in those frames (more of the flame's particles over each other); not pursued.

**Blood at 60** (2026-11-30). Show Blood (Settings; the byte `0x64feca`) is read in play by `0x1d2860`, `0x1d2a00`
and `0x1d2cb0`. Traced through Kabuto's fight (temporary sites on them, the effect spawner `0x1d2e30` and the particle
spawn `0x1ca620`): `0x1d2a00` runs on a hit (called from `0x1c5cb8`, 3 at 25 and 1 at 60 in those runs) and spawns no
particles itself: it leaves the splat on the wall, which stays for the whole 20 s of the capture at 60. The bursts
after the hits come from the effect spawner (`0x1c5748`, `0x1c5938`) and the emitter `0x1cb6e0`, the particles
already stepped by game time (above). Nothing to fix found; the castle grounds' sword fights draw only the sword's
trail (also fixed before), no spray.

**PCSX2 references** (2026-11-30), as VP2S makes them: `tools/pcsx2/pcsx2_vpad_replay.py SCRIPT OUTDIR --until F
--offset 100 --capture-from A --capture-to B --capture-every N` replays a pad script (the port's frames, 1/25 s) in
PCSX2 through a virtual DualShock 4 that HidHide shows to PCSX2 alone (ViGEm; `VPAD_VIGEM_CLIENT` the client DLL) and
captures its window with PrintWindow: no focus taken. Shinobido walks on the left stick, so the pad sends the
directions on it too, and PCSX2's per-game settings for the game (`Documents/PCSX2/gamesettings/
SCES-53931_96CE136B.ini`: its own controller settings, the left stick on the SDL pad) bind it; the shared settings are
untouched. PCSX2's loads run their own times: the menus' presses hold, a route in play drifts (`ng4.txt` then
repeated Cross and Up reached the courtyard). PCSX2's language is German here.

**The port's save in PCSX2** (2026-11-30). To compare later scenes than the first courtyard, the port's game save
(Hideout, Next, Save Game: `mc0/BESCES-53931DT/`, made from `build/hideout2.state`) was put on a card for PCSX2:
- `tools/pcsx2/with_card.sh CARD -- COMMAND` runs a command with PCSX2's slot 1 the card CARD (an 8 MB image or a
  folder card), slot 2 off, PCSX2's memory card folder CARD's own (on D:) and folder cards unfiltered
  (`McdFolderAutoManage` false); those settings' lines alone are put back after, whatever happens (other sessions
  change PCSX2's settings too); refused while a PCSX2 runs. PCSX2 takes a card's name inside its memory card
  folder: an absolute path is joined to it, and a junction there to a folder card reads as an empty card.
- `tools/pcsx2/ps2mc.py add BASE OUT DIR` (from TLOTR_TTA_Recomp) adds a save folder to a copy of a formatted card
  image (a copy of the player's `Mcd001.ps2`, kept in `build/scratch`); its file reads back the same through the
  card's FAT.
- `tools/pcsx2/pcsx2_from_title.py SCRIPT OUT` boots the game and starts a pad script when the title's menu is up
  (the logo, the copyright's lines and the menu's red item in the picture; PCSX2's boot takes 100-130 s and varies by
  seconds, so frames from launch missed the menu). From there Down, Cross reach Game Data each time.
- `vpad.py`'s HidHide calls retry: HidHideCLI sometimes hung for minutes (another program using HidHide then?).
As a folder card PCSX2's game finds no Shinobido data. As a card image it first called the save damaged; the card tool
wrote the save directory's ".." entry with mode 0xa426, where the cards' own saves (another game's, made by a PS2's
MCMAN) have 0x8427. With that the game takes the save ("Option settings ... loaded successfully", in the save's
English), and Game Data loads it into the Hideout. With a save on the card the title's menu starts on Game Data.
Recipe: `ps2mc.py add <copy of a formatted card> <out.ps2> <the port's mc0/BESCES-53931DT>`, then
`with_card.sh <out.ps2> -- python tools/pcsx2/pcsx2_from_title.py <script: 50:CROSS/4,100:CROSS/4,...> <out>`.

**The Hideout's glow, fixed** (2026-11-30). With the save loaded in both, the Hideout's 3D was three quarters as
bright in the port as in PCSX2 (the wall 134 against 185, the floor 0.73, the roof 0.75; the 2D menu the same), and
the ninja red-tinged. The frame ends with two full-screen sprites (TEX0 `2000264021000`: TBP 0x1000, 512 x 512,
32-bit, TCC 0) blended at alpha 0x14 (ALPHA 0x44), shifted by 2 pixels: the scene blended onto itself, a soft glow.
TBP 0x1000 is the frame buffer they draw into (FBP 0x80). The port decoded it from the local memory as a texture,
but draws on the GPU: the local memory there holds no picture (here a stale one), so each pass mixed 16% of it in:
0.84 x 0.84 = 0.71. Such a draw now samples a copy of the frame drawn so far (`Material::sampleTarget`, BozoEngine's,
made for TMB's heat haze), its u, v in GS pixels, one batch per primitive (the copy is made as a batch starts; each
pass reads the one before). The Hideout's wall, floor and menu now within 2% of PCSX2's, the ninja as there; the
darkest parts within a few levels (17 against 20). The 25-fps identity holds (a graphics change only), the
60-fps routes run, speed as before (mission2 110 fps uncapped, both builds alternated).

**Untextured colours, fixed** (2026-11-30). From the save, the Hideout's Mission Scroll, Missions, the first offer
("Get back what I loaned them": Down, Cross, Start, Left, Cross) to its Mission Start, in both (the port from
`build/hideout2.state`, PCSX2 from the title, the same presses from the Hideout's menu at frame 800): the scene alike
(means 52, 45, 37 against 50, 43, 36), the lantern's wisp in both, its lattice thinner at the port's resolution. The
health bar was twice PCSX2's red (153-210 against 76-104 down the bar). It is two untextured Gouraud quads replacing
what is under them (ALPHA 0x44, alpha 0x80), red 0x54-0x8f then 0x45-0x6d: the GS draws an untextured colour as it
is, the renderer as a modulation (0x80 neutral, doubled) unless the material asks for the colour itself
(`Material::directColour`, which the other ports set for untextured draws; this one did not). Now set: the bar 77-105
against 76-104. In play the only other untextured colour is a full-screen tint at half alpha (05,04,02 here; 14,1f,1d
in Kabuto's fight and the final fight), drawn twice as strong before.

**The Hideout's screens and the mission's way in, against PCSX2** (2026-11-30, the port's save in both; the Hideout's
presses from frame 800 after PCSX2's title, from 18350 in `build/hideout2.state`: port frame f is PCSX2's f - 17550).
Alike: Mission Scroll's garden, the Missions list, a mission's scroll, Letters, Results, Advice, Equipment's shed,
Options, To Garden, the loading screen's tips (means 36.5 against 36.1), the cutscene before the mission (PCSX2's frames
1850-2025 each nearest the port's 17270 later, 3-5 levels RMS apart at the two resolutions) and the mission's start.
The port read about 2% brighter throughout (164 where PCSX2 has 160, 12 where it has 10.5; the 2D pages as the 3D):
the GS's colour arithmetic, on since (below). The port loads in under a second where PCSX2 takes about 10 s, so the loading screen's tips flash by.
`pcsx2_from_title.py` restores PCSX2's window (without focus) when it is minimized: a minimized window has no client
area, and the run lost it (twice, from 47 s on).

**The GS's colour arithmetic, on** (2026-12-01). In the mission "Get back what I loaned them" (its start, PCSX2's frame
2050 against the port's 19600, the same offset as the Hideout's) the port's night scene read 3-5 levels brighter than
PCSX2's, evenly: the middle of the picture's levels 37 where PCSX2 has 32, 11 where it has 8, 97 where it has 95, while
the health bar (an untextured colour) matched to a level. Not the display (PMODE 0x66: circuit 2 alone; DISPFB 24-bit,
FRAME 32-bit), not native 3D (`SHINO_NATIVE_3D=0` the same picture), not the vignette's black quads (they reach the
corners only). The scene's triangles are fogged (F 27-120 near the ninja) and blended: the GS truncates texel x colour
/ 128 and the fog's (F x C + (255 - F) x FOG) / 256, the renderer computed them exactly (`Renderer::setGsArithmetic`,
a port's choice, off by default). On now (`runtime/shino_main.cpp`; `SHINO_GS_ARITHMETIC=0` the exact one): the middle
35, and an 8 x 8 grid of the picture's means within 1-2 levels of PCSX2's but the lantern-lit door (it flickers) and the
corners (below: the lanterns' light, not the port). The Hideout (18341 against PCSX2's 793), 2% brighter before:
now the same levels up to the middle (36 against 36) and 3-4 above at the top (214 against 210). No cost seen (alternated
runs, the machine loaded by other sessions: mission2 85 frames a second on against 80 off, Kabuto's fight 164 against
170). The engine's shader blend for every draw
(a test) changed nothing more: these draws blend on the GPU's blender. `pcsx2_from_title.py` presses on a thread of
its own: a capture blocking for seconds (seen: 10 s) pressed and released Start at once (missed) or held Down long
enough to repeat (the cursor three missions on); a press is now held its duration from when it went down, and a late
one delays the rest of the script by as much.

**The pause menu, the Equipment screen and a second mission, against PCSX2** (2026-12-01; the port from
`build/msn_start.state`, PCSX2 from the title with the same presses at f - 17550; its script frames are 25ths of a
second, so a run reaching the mission's 2,500 needs `--seconds` 100 and more). In play Start opens the pause menu, but
not while "Mission Start!" is on screen (pressed there it is lost). The pause list, Check Mission's three pages, Controls
and Settings (each page's opening and closing on the same frames), and Select's Equipment screen: the same pictures, every
frame's means within a level (the frame-by-frame difference 3-4, PCSX2's scaling). The one frame apart was a page's fade
in, caught a frame or two earlier. The second offer ("The barbarians and the town", Down twice in the list: the list
comes up at about 18560, the first Down goes from News to the first offer) the same from its Loading screen to play
(means within 1). Its cutscene before Mission Start runs on a clock that keeps counting while the mission loads: PCSX2
(about 9 s of Loading) shows its last part, the port (under a second) all of it, and both reach Mission Start within the
captures' step (about 19660): the console's load eats the start of the scene, as in PCSX2.

The corners, looked at again: the vignette's quads (TEX0 `...3a20`, TEST 0x5140b, the game's usual: alpha test GEQUAL
0x40, AFAIL FB_ONLY, depth GEQUAL, no DATE, not as written before) are drawn at z 65535, so only over what is farther
than that: left out (`SHINO_SKIP_TBP=3a20`), the frame the same to the bit. The ground at the bottom corners is one
unfogged triangle under a large light decal from the same texture page (colour 0x7f7f7f, alpha 0x16): the light of the
lanterns the townspeople carry, which follows where they are, and they are not on the same frames from one run to the
next (PCSX2's own runs put the doorway's townsman left or right of it). The port's corners 5-13% darker than PCSX2's in
one pair of runs, 1-3% lighter in another: the scene's, not the port's. `SHINO_PICK` reported every strip's degenerate
join (no area: all its sides 0) as over the pixel; such triangles are now left out.
`SHINO_SKIP_TBP=<hex>` leaves out the GS path's draws from the texture at that TBP (with `SHINO_NATIVE_3D=0` for the 3D).

**A state made at 60, loaded at 25** (2026-12-01). The same walk in both (Up 100 frames, Right 40, Up 60 from the
mission's start): PCSX2's ninja crossed the courtyard to the steps in 66 frames, the port's in 125. The input was the
same (the pad in analog and pressure mode, ID 0x79, the stick at 0x00 with Up), and the port moved him 0.56 a frame at
25 and at 60 alike: `SHINO_60FPS=0` did nothing after loading `build/msn_start.state`, made at 60. The state brings the
60's frame timer (gp-0x6cec: 60.0 vblanks a second, 1/60 s each), a frame every vblank (gp-0x6850 = 1, the game's own 2
from boot) and NTSC's fields, and at 25 nothing set them back: the game played at 60 frames a second, a pad script's
frames 60ths of a second in play where PCSX2's are 25ths (the menus are not paced, so they had lined up). Now at 25 the
kernel's fields are PAL's after the load (`shino_main.cpp`) and a timer at 60.0 (which the game at 25 never writes: its
constructor's 50.0) is the console's again in the vblank handler: 50.0, 1/50, 2 vblanks a frame, its last 8 frames'
counts 2 (`shino_render.cpp`; the mirror of the 25 state loaded at 60). From that state at 25: 25 frames a second, 1.32
a frame (2.4 times), and the walk with PCSX2's to the frame (0-5 apart) up to the gate, where the doorway's townsman
(in a place of his own in each run, PCSX2's too) walks into him and the paths part. Earlier comparisons in play from
states made at 60 (the walk on 2026-11-30: "PCSX2 about 50 frames ahead") had this; the screens' did not.

**Play at 25 against PCSX2** (2026-12-01, `SHINO_60FPS=0`: in play a port frame is then PCSX2's frame, f - 17550).
From the first mission's start, in place: three attacks (Square), a jump (Cross), a dash (Circle), Triangle, a crouch
(R1 held), a step left, a lock-on (L1 held) and an attack: frame by frame alike (the difference 7, the scaling's and the
lantern's), the jump's take-off and the step a frame or two apart (PCSX2's presses land by the clock, within a frame or
two). The save's other two offers, from the Hideout to play: "My document" (Down three times: a lane between walls, a
lantern post fading out as the camera nears it) and "Do it in secret" (Down four times: a roof in the rain, the drop
into the yard): from Mission Start on, frame by frame within 2-6 (means within 1-3; the rain's streaks flicker), the
walks and attacks after it too. So: the four missions' starts, the pause and Equipment screens and the Hideout's pages
all as PCSX2 shows them.

**The last day's save in PCSX2: "The final enemy"** (2026-12-01). From `build/final_eve.state` (the Hideout at day 100,
252,397 Mon, "Switch player" in its menu) the port saved the game (Next, Down, Cross on Save Game, then Cross four
times: "Assassin", 24:50:37) into an empty card folder, and `ps2mc.py add` put it on a fresh copy of the player's card
(`build/scratch/late/cardfile/latecard.ps2`; the copy's one page of bad ECC is the player's card's own, the working
card has it too). PCSX2 loads it from the title as before. Its presses from 800 are the port's from the state's frame +
50 (Mission Scroll, Missions, Down twice to "The final enemy", Cross, Start, then Left and Cross for "This looks like a
tough mission... Am I really ready?"). The mission's Loading, its cutscene (the moon, the three at the shrine's gate,
the subtitles: "The moon has risen. We should head for the shrine.", "When this is done...", "For the Asuka!") frame by
frame within 2-3 once aligned (PCSX2 loads about 160 frames longer; this scene starts after its load), PCSX2's second
Loading before Mission Start (none in the port), and the fight: its smoke, fire and explosions alike, the enemies'
icons along the top the same; the fight itself goes its own way in each run. In both, "Abandon the mission?" comes up
in the fight without Start: the game's. The day's other offer, "Barbarian hunting" (Total Destruction; Down once in the
list), a town street in overcast daylight: from Mission Start on, frame by frame within 3.8-6, means within 1-2.

**The sound against PCSX2** (2026-12-01). `tools/pcsx2/with_audio_capture.sh OUTDIR -- COMMAND` records PCSX2's
sound alone: its media capture (audio only, WAV, 16-bit 48 kHz, the SPU2's samples: PCSX2's output stays muted),
started and stopped by the virtual pad's touchpad (`TOUCHPAD` in a pad script, twice: a hotkey bound to it for the
run), the files in OUTDIR on D: (the touchpad is also PCSX2's Screenshot: its pictures land there too). As
`with_card.sh`, only the lines it sets are put back after. Checked against the disc first: New Game's `S110` in PCSX2
is 0.635-0.641 times the PSS's own PCM (correlation 0.9999), in the port 0.638 (1.0000): the two at the same scale.
Then the same scene in both: the Hideout loaded from the same save at the title (the port from a fresh boot with the
save on its card: Cross at 1000 skips the intro, 1450-1700 load the save, the Hideout at about 1800), 45 s with no
input. The music the same to the sample (lag found by correlation): from 200 Hz to 4 kHz within 0.2 dB, coherence
1.000; above that the port brighter, +1 dB at 4-8 kHz, +2.6 at 8-12, +4 at 12-16, +6.4 above. BozoEngine's mixer
resampled the voices by 4-point Catmull-Rom; the SPU2 by its 4-point Gaussian table (as the PS1's SPU, psx-spx "SPU
ADPCM Pitch"), which rolls the highs off. With it (TheBozos/BozoEngine#189, `Mixer::setGaussianInterpolation`, off by
default for the other ports): within 0.17 dB in every band from 200 Hz up. The rest is PCSX2's: below 200 Hz the
port 2.2 dB more, which is PCSX2's DC filter (a first-order high-pass near 37 Hz: |H| 0.56 and 56 degrees at 25 Hz;
the port's recording through y = x - x1 + 0.995 y1 then matches in every band within 0.13 dB, the 5-second drum hits
correlating 0.99 where they had 0.79). Not copied: an emulator's choice, the console's analog output has its own. The
port's output has a DC offset of -14 (of 32768) on the right: inaudible. On since BozoEngine 0.7.4 (made for it: 0.7.3
and #189) in `runtime/shino_main.cpp` (`SHINO_GAUSSIAN=0` the old one): the same Hideout from the release's build
within 0.17 dB of PCSX2's in every band from 200 Hz up, the picture the same to the pixel as 0.7.3's, the checks as
before, and no cost seen (Kabuto's fight in alternated runs 167 / 155 then 147 / 147 frames a second, off / on).
In a mission (2026-12-01): the first mission's actions at 25 (the in-place sequence above), PCSX2 recorded from
2300 to 3100. From `build/msn_start.state` the port's music came out 1.35-1.44 times PCSX2's in every band; from a
fresh boot loading the same save at the title (PCSX2's presses + 1400 frames: `build/scratch/snd/pa2.txt`) it is
0.97-1.01, correlating 0.92-0.94 (the sound effects a frame or two apart, as the presses). The difference is the
game's volume options: the music's voices (a stereo stream on two voices, pitch 0x0eb3) at 0x2c92 after the save's
options load (BGM 7), at 0x3fac in the state's line (a New Game from a fresh boot with no save, BGM shown as 7 but
never applied: 10/7 = 1.43, the ambience's voice likewise). Not the port's: with no Shinobido save on the card,
PCSX2's title music is the port's fresh boot's to 0.996 (gain and correlation). The game sends its volumes to its
sound driver when it loads options from the card (or they are changed); until then the driver plays at full. Sound
comparisons need the same options on both sides: load the save in both. `SHINO_TRACE_VOICES=1` (with
`SHINO_TRACE_SOUND=<n>`) lists each sounding voice's volume, pitch, envelope, ADSR and start.
Pitfall met on the way: a pad script's Cross at 1000 skips the intro movie (its sound then no longer the PSS's), and
the title's menu takes presses from about 1400.
## The release scheme (2026-12-01)

The player's download as TMB_Recomp's and Onimusha_Recomp's (adapted from Onimusha's): `tools/make_release.py` makes
`Shinobido_WOTN_Recomp-<version>-bozo.zip` from a commit (its source, the pinned BozoEngine release, the build kit of
`tools/make_build_kit.py`, `Shinobido Launcher.exe` built offline with the kit, the licences, `CHANGELOG.md` and
`recomplauncher.json`); the launcher (`launcher/`) checks the player's disc and runs `tools/shino_build.py` with the
kit's Python (verify the executable's SHA-1, extract `SCES_539.31`, `SYSTEM.CNF` and `IOP/MODULES/*.IRX`, configure
with `SHINO_GUI_SUBSYSTEM`, recompile, compile, stage `game/`: `shinobido.exe`, `shino.elf`, `shino_symbols.txt`,
`disc.iso` and `shino_build.json`, which makes the runtime take those files from beside the exe). A played game keeps
its memory cards in the user folder (`%APPDATA%\Shinobido_WOTN_Recomp`, or `PS2X_USER_DIR`): they were in memory only
without `--card-dir`. The settings window's Memory cards tab (F2; the engine's, given that folder as
`Game::memoryCards` since 2026-12-27, issue #32) imports a PS2 card file's saves into them and exports them to one;
checked hidden with `PS2X_SETTINGS_OPEN="Memory cards"`, `PS2X_MEMCARD_PICK="import 1 <card.ps2>"` and
`PS2X_MEMCARD_CONFIRM=1`: a day-100 save came in byte for byte and Game Data loaded it. RecompLauncher's disc check is Redump's dump (redump.org/disc/23314: 3,914,039,296 bytes, CRC-32
`baa48aec`). `.github/workflows/release.yml` drafts a release from a `v*` tag; `docs/RELEASE_CHECKLIST.md`.
Checked locally for 0.1.0 (ded235d): a kit from the pins (the installed MSYS2 holds all 51 pinned versions; 441 MB,
114 s); the zip (149.6 MB, 8,460 entries, audited: no game file); extracted under a non-ASCII path ("Jeux é"): the
bundled compiler check, the launcher's `--version` and `--self-check` (a file of zeros refused as not a disc), the
game prepared from the disc with the kit's Python (7 steps, 411 s, through the non-ASCII path's junctions, removed
after) and started with RecompLauncher's arguments: the intro movie, the cards in the user folder. Not checked here:
the launcher's window clicked through by hand, and the workflow on GitHub (it needs the branch pushed).
The published 0.1.0 (the workflow's zip, 149.7 MB) checked the same way on D: (`PS2X_USER_DIR` there): `--version`
0.1.0 / f5693eb, the disc check, then the launcher's own `--selftest <iso>` (every screen in English and French, the
build through its buttons' code: 7:14, configure 58 s, compile 356 s; the game played 40 s and closed, exit 0, no
crash report; the update check "0.1.0, the latest"). The install then holds 4.4 GB (`game/` 3.8 GB, most of it
`disc.iso`; `build/` 0.6 GB): the "about 10 GB" the launcher asks for is a margin. Its Settings showed "Game
default (640 × 448)", Onimusha's size, and wrote it to `video.ini`: the port's window is 960 × 720
(`runtime/shino_main.cpp`); fixed, with a test that ties the two.

## Cheats (2026-11-24)

`runtime/shino_cheats.cpp`, applied at each frame's end on the game thread; the window's Cheats tab (F2,
`runtime/app/shino_cheats_ui.cpp`), or `SHINO_CHEAT_HEALTH=1` and `SHINO_TELEPORT=<x>,<y>,<z>` without one. The
executable is stripped, so the fields were found in the game's memory, from the frame-5200 save state and the scripted
play (`SHINO_DUMP_RAM_AT=<frame>,...` writes the RAM at those frames to `build/ram_<frame>.bin`,
`SHINO_TRACE_PLAYER=<n>` the player's object every n frames to `build/player_trace.bin`, `SHINO_POKE=<frame>:<address>:
<x>,<y>,<z>` writes three floats):
- **The player's object**: the pointer at `gp-0x6a0c` (`0x625d64`; `gp-0x6a08` and `gp-0x6308` hold it too). Its first
  word points at itself.
- **His position**: the translation of his world matrix (+0x10: rows x, y, z, then the translation at +0x40). Written
  there, the game moves him on from it; the copies at +0x140, in the draw list (a 48-byte record a model) and in two
  more places are the last frame's, written from it. Found by the floats that move steadily while the script holds UP,
  then poked one by one: only +0x40 moved him. The z row (+0x30) is the way he faces. The camera is the matrix the
  pointer at `gp-0x6d44` gives (its translation also at `0x679c70`); `0x521ba0`, 100 units ahead of it, is not him.
- **His health**: +0x64c, an int, out of +0x650 (100 in the first mission): the one field of his object that only went
  down, 100 to 5, through the scripted fights (from frame 9350).
- **The characters**: a table the pointer at `gp-0x6d38` (`0x625a38`) gives: 16-byte entries from +0x20, the
  character's object at +4 (the player first, then the guards: 11 in the first mission). Found from the draw list's
  records (the object pointer 16 bytes before each model's position) and the heap block that held them all in order.
  A guard's object has the player's layout (itself at +0, its world matrix at +0x10) and the same status block, which
  starts with the object's address again: at +0x630 for the player, +0x620 for a guard; health at +0x1c in it, out of
  +0x20 (a guard's 24, the player's 100). The guard the script fights went 24 to 19 under one hit.
- **One-hit kills** (`SHINO_CHEAT_KILLS=1`): every other character's health above 1 is set to 1 each frame, so the next
  hit takes it below 0 and the game's own death follows (the dead, at 0 or below, are left alone).
- **Guards never spot the ninja** (`SHINO_CHEAT_UNSEEN=1`). A guard's AI is a "brain" object (its class's table at
  `0x61af90`, the guard at +8; the one the script fights is at `0x1e43790`). It keeps its stimuli in three queues of
  0x30-byte records (+0x394, +0x3a4, +0x3b4; each `{source, state, -, -, position, priority, kind}`). Each frame its
  perception (`0x167540`) takes the first (`0x16b950`) into its record at +0x10, and `0x16d5e0` copies that to +0x40:
  its target, what the fight goes after (`0x34ddb0` reads it, and raises "seen" from it each frame). Every stimulus goes
  in through one push, `0x16b3a0(brain, queue, source, priority, kind, position)`. Its first step, `0x16b8c0`, refreshes
  the queue's record of that source and answers 1 when there was one, and the push then adds nothing. The native site
  at its return (`0x16b93c`) answers 1 for the player when the cheat is on. His "seen" events are dropped too: the
  character event `0x112d60` (type 17, +0x3e0 the source) is overridden. What the guards hear is not his: a no-source
  "go and look" record (state 4) from their noise list (+0x2e0, `0x16ebd0`, `0x169ae0`). They still walk to it and never
  find him. Found by a write watch on the brain's records: they are filled by memcpy, from records on the stack.
  The earlier leads were wrong. `0x12b7a0` / `0x12ba70` is the player's lock-on, not a guard's sight. A guard's +0x580
  holds animation slots. Blocking the "seen" event alone changes nothing. `SHINO_TRACE_STIMULI=1` prints each new
  stimulus and the push's callers. `SHINO_TRACE_SEEN=1` and `SHINO_TRACE_EVENTS=<character>` print the events.
  `SHINO_TRACE_CHARACTERS=<n>` writes every character's object (4 KB each) every n frames to
  `build/characters_trace.bin`.
Checked headless: `SHINO_TELEPORT=60,0,250` from the save state puts him there and he walks on; with
`SHINO_CHEAT_HEALTH=1` his health stays 100 through the fights that took it to 5; with `SHINO_CHEAT_KILLS=1` the
guard the script fights goes from 1 to -4 at the hit that took him to 19, and never moves again. With
`SHINO_CHEAT_UNSEEN=1` (12000 frames from the save state), that guard's brain never holds the player. Every one of his
stimuli (144) is dropped, and his health stays 100, where without the cheat the guard's hits take it to 81 from frame
9350. Unchanged with the cheats off (the boot's checksums, 3100 frames). The tab is drawn only in the window (not looked
at yet).

## Save states and the sound (2026-11-24)

A loaded state left the sound modules' IOP host as it was (the port never gave it to the state): silent from the
load on (no key on, master volume 0), and the RPC servers the modules had registered gone. The EE's calls to them
were answered with nothing, and nothing showed it until a movie played: `S126.PSS` (a story movie a teleport set
off) waits for its sound buffer through `sceSdRemote` (`0x2d5080`, SDRDRV's `0x80000701`). Its block transfer
(`0x80e0`) never reached libsd, so `sceSdBlockTransStatus` (`0x8100`) never moved, the player's EE ring stayed full
and the demux spun (`demuxOn`) with no frame ended for good, 22 pictures in. The port's state section `shino`
(`runtime/shino_audio.cpp`) now holds the IOP host, as Onimusha's does. From a state saved at frame 1500 (the title),
the music plays on after a load (2 voices, master 0x3fff) where it was silent. States saved before this have no
`shino` section and do not load.

Play tests: `SHINO_CAPTURE_FRAMES=<first>:<last>:<step>` (or a list) saves the window's picture at those game frames
into `PS2X_CAPTURE_WINDOW_DIR`; `SHINO_TELEPORT_AT=<frame>:<x>,<y>,<z>;...` teleports at those frames. With
`PS2X_FRAME_CAP=0` the window runs as fast as it can. A fall from 400 units above the grounds kills the ninja whatever
his health (the game's own fall, `Cut_PlayerFall`): infinite health keeps the number, not him.

## Past the first mission (2026-11-24)

With the cheats, from the frame-5200 save state: `SHINO_TELEPORT_AT=5300:250,400,-200` drops the ninja onto the castle
keep (the mission's "Go to the castle keep"). The game completes the mission and plays `S126.PSS` (the meeting with
Lord Ichijo, about 2,400 frames, with its sound), then goes on to the Hideout. Seen there, all drawn and working:
- the Hideout's help (three pages: Triangle closes the last) and its menu over the 3D hut: Mission Scroll (Missions,
  Letters, Results, Advice), Equipment (Equip, Buy Items, Sell), Options (sound, aspect ratio, brightness, blood,
  vibration, camera), To Garden (Enter Garden, Edit), Next (Check Status, Save Game, End Game);
- Save Game: a new save made and overwritten on memory card slot 1. Since BozoEngine #141 (`290e689`) a save made
  after loading a state reaches the card's folder (`mc0/BESCES-53931DT/`); before it, it stayed in memory;
- the mission list (News, "I need your help", "The Amurita Faith is your true home") and the mission scroll (four
  pages: the story, then type, destination, enemy, requirements and reward). Start accepts; "You have nothing
  equipped. Continue anyway?" takes Left, then Cross, for Yes;
- the second mission, a transport mission to Negishi Pavilion: "Mission Start", a new town level, the ninja with the
  letter's box on his back. The pause menu opens there.
The client's portrait on the scroll is drawn at half strength (vertex alpha 0x40) between the page and its text
(the text after it, as the game sends them): where the portrait is dark, dark text is hard to read, by design.
Save states for these tests: `build/hideout.state` (frame 15700, the Hideout's help), `build/scroll.state` and
`build/scroll2.state` (the mission scroll's pages 4 and 2).

The second mission completes too: its goal is not a character but an area. The mission's state (the object at
`gp-0x6b14`, `0x625c5c`) has a carry part at +0x440 (`0x2f7b10`: +4 the carrier, the receivers' list at +0x20) that
lists at +0x88 the goal's markers: objects with a world matrix (translation at +0xc0), here the four corners of a room
at (-71 to -112, 12.3, -450 to -473). Carrying the letter's box into it plays the contact's scene ("Good work, you have
done well."), "Mission Complete!", then the rating (three pages: the mission, the details with its rank, "Invisible"
for an unseen run, and the total with the trust gained); Triangle closes, back to the Hideout with the reward and four
new missions. The first mission's goal is in the same place: its markers are on the keep (147, 107, -322).
Leads that were not it: the script's `SearchSPCharacter` reads the mission's last killed character (+0x16c, set by
0x15e460, a character's death, role 1 of 0x11d410); `SearchFindCharacter` / `GetFindFlag` the characters who have
spotted the ninja (+0x114, from the guards' brains in state 5, `0x17d110`); the HUD compass does not point at the goal
(its star is fixed; an arm glows toward nearby enemies).
The Cheats tab's "To the mission's goal" (and `SHINO_TELEPORT_AT=<frame>:goal`) teleports to the markers' centre.

## The next four missions (2026-11-24)

From the Hideout after the second mission (`build/hideout2.state`), each of the four missions it offers plays to
"Mission Complete!", its rating and the Hideout:
- **Thievery** ("Get back what I loaned them", "My document": steal the documents and escape). The goal markers are
  the level's exits (three, far apart: reached without the documents, "Quit the mission and return to your
  hideout?"). The documents are a carriable item: the list the object at `gp-0x6ca8` gives (+0x3c / +0x40, each
  node's +8 an item, its translation at +0xc0). Beside it, Grab (Triangle) takes it; at an exit, "Mission
  Complete!" and "Send to the recipient right now?".
- **Total Destruction** ("The barbarians and the town", "Do it in secret": kill all enemies). "Remaining: N" counts
  down at each kill; the last plays a slow-motion kill camera. One-hit kills, then a teleport just behind each
  enemy and Square, kill them (unseen, from behind: the game's stealth kills).
What the cheats needed: the player's object at `gp-0x6a08` (the third mission's load leaves `gp-0x6a0c` pointing at
freed memory); a character's status block through the pointer at +0x45c (inside the object for the first guards,
+0x620; before it for others, -0x35d0, -0x7190: a scan of the object missed them, and "Do it in secret" kept three
enemies the cheats could not see).
Cheats tab: "To the goal" (the markers' centre when close together, else the nearest: an exit), "To the item to
take", "To the nearest enemy"; `SHINO_TELEPORT_AT` keywords `goal`, `item`, `enemy`; `SHINO_TRACE_ENEMIES=1`.

Played in one chain from there (each result kept: `build/hideout3.state` at 21450 after "Get back what I loaned
them", `build/hideout4.state` at 26900 after "The barbarian chieftain"): the Hideout then offers "Secretly eliminate
the enemy", "The barbarian chieftain" (an Assassination Mission, Phantom Forest: kill the barbarian chieftain), "Rub
out Itamiya, the merchant" and "Do it in secret"; all three kill missions play to "Mission Complete!" (99% for the
chieftain, 2,945 Mon). After the chieftain the story offers two **Reconnaissance Missions** ("First, observe Akame's
man", Sorgen Town; "Infiltrate Fudo Castle", Fudo Castle: "Get back alive", no failure condition, "Don't kill
anyone" as the special contract). Neither is finished yet: they have no goal markers and no item; the castle's lord
(type 0x15, 310 health, on the top floor at (-218, 368, -470)) and Akame's man (type 0x8f, pacing near (-305, 1020))
were reached unseen and watched for minutes, and the start point revisited, without an event. Seen by the lord's
group, the mission state records them (+0x3c0 their type, +0x3c4 a list, +0x41c the lord) and a fight starts in a
room the ninja cannot leave (a teleport out is pulled back). The scripts' events: `EventSPFind` (Cut_SPCharaStart),
`EventSPPullout`, `EventTimeup` (Cut_PlayerMorning), `Cut_PlayerReturn`. Both played without a fault.
`SHINO_TELEPORT_AT=<frame>:char<n>`: behind the character table's entry n (following one).

### How a mission ends (2026-11-24)

The mission's state (the object at `gp-0x6b14`) holds at +0x2b0 its mission (+0x50 the event byte the script's
`GetEventTiming` reads; `0x373c40` sets it, `0x373fd0` raises it with its rules) and at +0x440 the completion part
(+0 the mission data: +0x86 its type, +0x64 how many of it are needed; +0x16 / +0x17 met, +0x18, +0x19 flags). A
flow object (`0x101b4e0` here, `0x180470` its state machine at +0xc, 23 states) checks it each frame (`0x17ee10`):
+0x16 and +0x17 both set leads to state 12 (the mission over: "Mission Complete!", or "Mission Failed!" when a failure
condition was met) or, for the missions with a delivery prompt, 15 ("Send to the recipient right now?"). Events seen: 24 the item delivered or carried out (from `0x374058` and
`0x31b414`), 19 the ninja found by the target's group (`0x31adb0`, from the guards' brains in state 5: they join the
find list +0x114), 21 the target dead, 14 the end of "Get those Bow Designs". The completion code by type (`0x377650`'s
table at `0x60f560`; the exit markers' `0x3777d0`) has no case for type 16, the reconnaissance missions: what completes
them is still not found. Quitting from the pause menu ("Quit") fails a mission ("Mission Failed!", 0%, -2% trust);
27 game minutes of waiting, being found and fighting, killing the lord and returning to the start do not end it.
`SHINO_TRACE_MISSION_EVENTS=1` prints each event and each change of the flow's state (native sites `0x373c54` and
`0x180484`, the same stores when the trace is off: the boot's checksums are unchanged).

Cheats: `<frame>:done` in `SHINO_TELEPORT_AT` (the tab's "Complete the mission") sets +0x16 and +0x17: the game plays
"Mission Complete!" and its rating (used for "Infiltrate Fudo Castle": 90%, "Invisible"). The item teleport puts the
ninja just short of the item along the way he faces, so Grab takes it.

With these, from the Hideout after "Infiltrate Fudo Castle" (`build/hideout5.state`, frame 29900: "Steal the food and
weaken the enemy", "Steal back the jewel", "Deliver the Bow Designs", "Get those Bow Designs"): "Deliver the Bow
Designs" (the goal teleport) and "Get those Bow Designs" (item, then goal) play to "Mission Complete!". The two
"Steal" missions (type 10) are not done: their item is where the teleport cannot reach it (inside a building), and at
the exit the game asks to quit.

Further along the chain (`build/hideout6.state` at 33750 after "Deliver the Bow Designs": 100%, 3,775 Mon): the
Hideout announces "I feel the presence of enemies in my garden... I must defend my home." To Garden, Defend ("I hear
enemy footsteps in the garden... Shall I have some fun?") starts a garden defense: barbarians come in ("Remaining:
12"), "A barbarian has fled!" when one escapes; killing them all gives "Mission Complete!" and the news pages. From
there (`build/hideout7.state` at 37800) the Hideout offers "Akashiya, the Merchant of Death" (Assassination: 99%),
"Infiltrate Fudo Castle" again (78 Mon), "Honcho Shimoyashiki is in danger" (Total Destruction: 99%) and "I have no
more use for Akashiya, the merchant" (Assassination for another lord): played with the kill loop, which kills every
character, that one ends in "Mission Failed!" (0%, "What are you doing? Are you on the same side as Akame??"), the
game's own failure (event 30), not the port's.

Next in the chain (`build/hideout8.state` at 46100, after "Akashiya, the Merchant of Death": 4,707 Mon): "Defeat
Kagekatsu Nikko, Akame's samurai general" (Assassination, Kongo Pass: 99%), "Protect Kagekatsu Nikko, the samurai
general" (Guard: left alone in a battle on a ship's deck, the general dies, "Mission Failed!", the game's outcome),
"The stone that Akame is hiding" (Thievery, Fudo Castle: the chest taken and carried out, "Mission Complete!", then a
story scene, the flow's state 19: Akame and the stone's light) and "Get the mercenary list" (Thievery: 100%). The
item teleport now turns the ninja toward the item (his world matrix's rows: +0x10 right, +0x20 up, +0x30 forward) a
little short of it, on its floor: one Grab (Triangle) takes it; a second press drops it. "Steal the food and weaken
the enemy" and "Steal back the jewel" (type 10) are still not done: nothing to take where their item's position is.

Then: "The stone that Akame is hiding" carried out, "Send to the recipient right now?", a story scene (Akame, the
stone's light), 100% "Invisible" (`build/hideout9.state` at 56400, 4,942 Mon; the rating's last page waits for
Triangle). Offered: "First, observe Sadama's man" and "Observe Mokuami Fortress" (reconnaissance), "Get the mercenary
list" again (100%, then a story scene introducing the Mosu ninja clan's Usuba), "Kill Kagekatsu Nikko, the samurai
general" (Assassination: "Mission Complete!", the Mosu scene). "First, observe Sadama's man" completed by the cheat
(90%, the Mosu clan's Ageha) leads to `build/hideout10.state` (61120, 5,060 Mon; saved with the Missions submenu
open): "Now kill them in secret" (Total Destruction: "Mission Complete!", then the Kenobi ninja clan's Hebitonbo),
"Deliver the Secret Documents" (Transport: complete), "Get those Secret Documents" (Robbery: take them from a target
who carries them; the teleports do not, "Mission Failed!" and a scene: the game's outcome) and "Collect Grass from
Fudo Castle" (not done: nothing taken where its item is). Every scene, load and rating ran without a port fault.

## Playing the story with the cheats (2026-11-24)

`tools/play/shino_cycle.sh <state> <frame> <k> <out state> [done|kill|garden]` plays one day from a Hideout save
state: back to the Hideout's top menu (Cross, then Triangle three times: a dialog such as the garden raid's
dismissed), Mission Scroll, Missions, the k-th mission accepted (Start, then Left and Cross for "You have nothing
equipped"), completed with the `done` cheat (or the kill loop), then Cross and Triangle in turn through the rating,
the scenes and the prompts ("Send to the recipient right now?") back to the Hideout, where it saves the next state.
`garden` defends the garden instead (To Garden, Defend, the kill loop): when the Hideout says "I feel the presence
of enemies in my garden", the mission list cannot be opened until it is done. `tools/play/shino_chain.sh` repeats it
(k rotating 1 to 4 with k 0), a garden defense after any day that ended nothing; captures in `build/cyc/h<n>/`,
contact sheets with `tools/play/shino_review.py`.
From `build/hideout10.state`, days h11 to h36 played this way: every mission completed ("Set a trap with a secret
document", "Too many barbarians", "Finally, the samurai general's head", "Deliver the Rapid-fire Bow Designs",
"Defeat Yoshizo Iiyama, Sadame's samurai general", "Attack Sadame's starving troops", merchants and bear hunts...),
the Kenobi ninja clan's scenes, three garden defenses; 5,060 to 22,791 Mon; no fault.

Then on to day ~125 (`build/h230.state`, frame 1,650,550, 101,132 Mon): about 200 days of the chain in all, every
level, scene, rating and load without a fault. `tools/play/shino_pick.sh` chooses each day's mission from memory: the
offers are the static table at `0x6271dc` (0xa4 a mission: +0 the reward, -0x14 the client, -0x10 1 or 2 while
offered, 2 for a marked one; the offers first, in the list's order) and the titles are UTF-16 after "News" in the
list's text. It takes a marked mission, else a lord's own death (Kill / Defeat / Assassinate a lord), else the best
paid; the `mixed` mode runs the kill loop before the completion cheat, so a target really dies (a cheat-completed
assassination leaves him alive: Ichijo was "assassinated" twice, the second time for real, "I've done what I had to
do"). Along the way: Sadame dead ("Death" on his status page), Ichijo assassinated, trust at 0% with both lords and
Akame's at -25% ("foolish enough to betray me"), the Mosu and Kenobi clans' scenes, Akame's betrayal scene ("Crow
dared to betray me?! Cut off his head!"), which plays when its letter is opened: the story's scenes are in the
Letters (Mission Scroll, Letters), which the chain never opens. The game's ending was not reached: by day 94 (Check
Status) a Let's Play's story had ended at about day 89, so the path this chain took (random lords served and
betrayed, objectives met by cheats) has left the main story somewhere it does not finish, or its next step is in a
letter or a choice the driver does not make. Still to understand: what the story's last missions need.

### What moves the story: soul fragments (2026-11-25)

The story advances by soul fragments, eight of them (Etc shelf: "Soul Fragment 1".."8"); Check Status's hint is the
stage (the game's Condition0..11 texts: stage 2, "What could have happened in my past...?", holds until the third
fragment). The lords help find them only with respect ("The lords will only help you with information about the soul
fragments if they have respect for you"; Onji: "just pick one and work hard for them"). The ~200-day chain above stayed
at stage 2 for good: it served lords at random.
- Respect: Ichijo's, Akame's, Sadame's percent at `0x6264e8`, `0x6265a8`, `0x626668` (int). The day's offers: +0x1c
  the client, +0x20 the target (0 Ichijo, 1 Akame, 2 Sadame, other: none).
- Replay serving Ichijo from day 9 (`build/i11.state`; `LORD=0 LETTERS=1 PREFIX=i PICK_MODE=auto shino_chain.sh`):
  Ichijo at 100% by day 30, his letters and scenes ("Rumours of a surviving Asuka Ninja", a bow, the first special
  move), Sadame and Akame's men dying; then "The whereabouts of one of the shining stones" letters (the Mosu, the
  Kenobi, barbarians have one).
- Rival ninja: after some missions "I sense danger... This might be the end for me... Continue anyway?" (the flow's
  states 13, then 14 while shown; the cursor on No). `SHINO_ANSWER_DANGER=1` (the runner's pad assist) answers Yes: a
  Mosu scene ("I'm not laughing, Usuba.", "Leave! I have no reason to kill you.", "We know what you are!"). The
  "A chance to dispose of the Mosu ninja" missions kill Mosu (120 health) without giving a fragment.
- The third fragment's mission, "A glowing stone in Dandala Peak" (Ichijo, 73 Mon, type 16): a barbarian chief (320
  health) on a cliff top at (210, 468, 298) guards a chest with a purple glow (`item/Itm_kakera_01`; the scripts'
  `DropKakera`). Beside it, facing it, Triangle lifts it (the mission's carrier, +0x440 +4, is then the ninja). The
  exit is the tunnel at the start (-24, -17, -11): walking in ends the mission ("Return to your hideout?", event 24,
  "Mission Complete!") with or without the chest, and gives no fragment; the mission is offered again. A teleport
  leaves the chest behind (the carry stays set, its model does not move); a walk (`<frame>:walk<x>,<z>[,<step>]` in
  `SHINO_TELEPORT_AT`, the ninja moved a little each frame, his height left to the game) carries it down the first
  slope but drops it at the next ledge. Not found yet: how the chest is meant to reach the exit (or open), and where
  the chest object keeps its position. The Let's Play's "Do we mail the stone to Sadame, or do we grab it right
  away?" suggests a delivery prompt that keeps the fragment.
- Solved (a GameFAQs walkthrough, serenitychan's, "Key Mission Titles To Look For", and the lords' own letters: "The
  stone should be stored in a sturdy wooden box. You won't be able to open it, so just send it on to me"): the chest
  must leave the mission carried. Falls drop it (a teleport, a walk off a ledge, a fly), and the mission's carrier
  (+0x440 +4) stays set after a drop, so it says nothing. The chest's physics keeps its position in 27 places (its
  matrices, 0x1a6ea20 / 0x1a6ea60 in that save, and the body's, 0x1a75xxx-0x1a77xxx): written all together for 30
  frames (`SHINO_POKE_AT`, the offset applied to each), the chest stays where it is put. Put beside the ninja at the
  tunnel (-24, -17, -11), lifted (Triangle) and carried in (Up): "Return to your hideout?", "Mission Complete!", the
  fragment's memory scenes, "第二章 忍びの道 人の道" (chapter 2), Soul Fragment 3 on the Etc shelf, the status hint
  "A traitor.....?! They tricked me!" (day 34, `build/frag3_ok.state`).
- Can it be carried out by hand? (2026-12-01, for a release: the run above moved the chest in memory.) serenitychan's
  guide (GameFAQs, `ps2/925999-shinobido-imashime/faqs/46433`; the game is listed as Shinobido Imashime) has the
  intended way for items up high: "grab all 4 and chuck them down the side, then when you've got the 4th take it to the
  exit" (a collection mission: thrown down, picked up below, carried out); and "Long Grapple Hook helps this mission",
  the stone at "the very TOP of the mountain". So a drop is not a dead end. From `build/stone41g.state` (frame 554880):
  the ninja put at (204.5, 471, 295.5), Right briefly and Triangle, has the chest at his back; Triangle again does
  nothing seen; Up held (the stick's full tilt, a run) and the chest stays behind, knocked over, and can go over the
  far side into a ravine: it stops at (-67, -271, 417), below the ground (the ninja put there falls through the dark),
  for good: lost. Quitting from the pause menu with it at his back: "Mission Failed!" (the guide's quit-and-keep is
  for garden objects after the ending). Not settled by fixed pad scripts: how the carry is meant to go down (a walk
  at part tilt, putting it down, throwing it): nothing here points at the port (the game's physics and its rules), but
  it wants a hand with a controller: `build/stone41g.state` in the window build is the place to try. The same run at
  25 and at 60 a frame (`build/scratch/stone/carry.sh`: Right, Triangle, Up held) goes the same way: his hand on the
  chest, the chest on the ground, then left behind as he runs: the frame rate is not what drops it. Pad scripts push a
  stick only to its end (BozoEngine's `ScriptInput`), so a slow walk with it is not scriptable as they are.

### The ending (2026-11-26)

Played to the ending on the port, serving Ichijo from day 9 (`tools/play`, `LORD=0 LETTERS=1 PICK_MODE=auto`), every
story mission in the walkthrough's order, 110 days in all (days are approximate):

| Day | Mission | What it took |
| --- | --- | --- |
| 34 | A glowing stone in Dandala Peak | the chest moved to the exit by hand (above): fragment 3 |
| 40 | Find the glowing stone (Onji's) | the Kabuto fight (the cheats find the player by his status block there): fragment 4 |
| 59 | The stone that Akame is hiding | the chest carried out (flat ground, the teleport keeps it): fragment 5 |
| 63 | A threatening letter | Kinu rescued from the Kenobi duo (a longer day for the scenes): fragment 6 |
| 86 | The stone that Akame is hiding (again) | the same: fragment 7 |
| 94 | The killer whale's eye | Gamuran's scenes; Goh's soul put in a bear |
| 96 | Find your body | walked through as the bear; Goh human again |
| 109 | (Akame dies) | "The demise of Kagetora Akame"; "Barbarian hunting" and "The final enemy" left |
| 110 | The final enemy | Kabuto, then Gamuran (1,450 health): the ending, Goh and Kinu's epilogue, the credits |

Every scene, movie, boss fight and the credits played without a port fault. What the drivers needed on the way: the
picker reads the list's rows in screen order (each title's widget holds its y; only the rows on screen exist, so a
dump per scroll step), two-line titles, story titles first; the rival ninja's "I sense danger..." answered Yes;
`SHINO_KILL_SPARE` (leaders spared while others live, grabbed where they fall); no Start in the cycle's prompt spam
(in play it opens "Abandon the mission?", and abandoning the final mission is a Game Over: the first try went to the
title screen and a new game).

## The 3D's resolution and widescreen, mapped (2026-11-27)

**Resolution.** The GS translator's triangles are drawn by the GPU into a target of the window's picture size times
BozoEngine's render scale (`present_gl.cpp`): the 3D is already at the window's resolution, not the console's 512 or
640 wide. Since widescreen (2026-11-27) the window takes the engine's video settings (`WindowOptions::videoSettings`:
`video.ini`, the Video tab on F2, `PS2X_*` over them; a hidden run keeps the defaults): render scale, anti-aliasing,
texture smoothing and upscale, texture packs, window mode and size, frame rate, widescreen. Texture upscaling and
packs did nothing until 2026-12-03: the engine applies them to a port's art only (`Texture::asset`), which the GS
translator never set. It now sets it on every texture it decodes except the frame buffers and the FRAMEs the game draws
into (`drawnPicture`); `SHINO_TEXTURE_DUMP` writes the textures as a pack's files ([TEXTURE_PACKS.md](TEXTURE_PACKS.md),
with what was checked).

**Checked (2026-11-29),** window captures of the castle grounds from `build/play5200.state`: anti-aliasing (4x: the edges,
0.3% of the pixels changed) and texture smoothing (8x: the textures' sampling) take effect. The render scale did not
above 1: the engine drew its target to the window bilinear, 2 x 2 texels, so at 3 each window pixel read the middle
texel of its 3 x 3 (the picture of scale 1: 1% of the pixels differed, none by much). BozoEngine #168 averages the
target's pixels under each window pixel (ceil(scale) squared bilinear taps across it); scales 2, 3 and 4 now smooth the
edges without blur (mipmaps and trilinear, tried first, blurred 3), scale 1 is the same picture pixel for pixel, the
2D is unchanged, and the uncapped rate stays about 176 frames a second at every scale (the game thread is the limit).

**The camera.** Every 3D renderer (five functions at `0x474e70`, `0x479f10`, `0x47b1f0`, `0x491ca0`, `0x4931d0`) uploads
the same block with `UNPACK V4-32`, 10 quadwords to VU1 address 1008 (`0x6c0a03f0`), from double-buffered packets
(`0xdb6e00`, `0xe36200` in play): 1008-1011 the view-projection matrix (lane 0 of each row the x output, lane 3 the w),
1014 lighting constants, 1015 the screen scale (512, 512, 65548), 1016 a depth offset, 1017 the GS centre (2048, 2048).
The setup program at pair 0 maps x through `x - 0.5 w` (its `loi 0.5`), then the scale and the centre: the screen's
middle is x = 0.5 w. libvu0's `sceVu0ViewScreenMatrix` (`0x2c5058`) and `sceVu0CameraMatrix` are linked but not
called; the renderers read the current camera through `0x672df0` (cleared by the frame's end).

**Widescreen, tried.** Each row's x output squeezed about the middle, `x' = (x - 0.5 w) * 0.75 + 0.5 w`, at that
UNPACK (a temporary switch), the picture then shown 4:3 wider
([docs/screenshots/2026-11-27-widescreen-test.png](screenshots/2026-11-27-widescreen-test.png): 4:3, then the wider
view stretched to 16:9): more of the scene at both sides, centred, the buildings there drawn. Left to do for a
setting: the HUD (2D programs, stretched with the picture: to be squeezed back where the translator draws them), the
compass needle (drawn with the 3D camera: it leaves its 2D ring), floor pieces missing at the bottom corners (the
game's culling at the 4:3 frustum: its planes or VU0 box tests to widen), and the picture shown at 16:9
(`setPictureAspect`). All done since: the camera's own tangent widened (docs/NATIVE_3D.md, "Widescreen").

## The native renderer, profiled (2026-11-28)

Everything drawn natively (the 3D's renderers, the 2D, the menus' text, the clears). Headless, uncapped, at 25 game
frames a second (the pad scripts' rate), `SHINO_PROFILE=1` (milliseconds of the game thread a flip), the native path
against the GS translator's (`SHINO_NATIVE_3D=0`):

| Scene | Path | Flips a second (lowest) | CPU a flip | EE code | VU1 | VU0 | GS | VIF | Upload |
|---|---|---|---|---|---|---|---|---|---|
| r94, the town at night, a fight (`q93.state`, flips 6,250-8,750) | native | 78.9 (54.5) | 13.2 ms | 7.4 | 1.7 | 2.4 | 0.2 | 1.0 | 0.3 |
| | GS path | 66.3 (48.2) | 15.6 ms | 7.5 | 3.5 | 2.4 | 0.7 | 1.0 | 0.3 |
| the final fight (`final1.state`, flips 500-1,750) | native | 188.1 (152.7) | 5.4 ms | 2.6 | 1.6 | 0.1 | 0.1 | 0.7 | 0.1 |
| | GS path | 134.3 (116.4) | 7.5 ms | 2.6 | 3.3 | 0.1 | 0.6 | 0.7 | 0.1 |

The whole r94 replay: 3 min 16 s natively, 4 min 9 s on the GS path. VU1 runs no pairs natively (0.00M a flip against
1.8M); its bucket is the native renderer's own work, about 1.6 ms a flip in both scenes.

Sampled (`SHINO_SAMPLE`, r94's stretch, 14,730 samples): VU0 is the largest single part, about 19% (its compiled
microcode `shino_vu1_image_0`, the set from `0x4f1500`, 11.2%; `vu0::run` 5.6%; the call path 2.3%: the collision and
culling helpers, some 10,000 calls a frame); the native renderer about 13% (the setup, `nativeSetupCore`: the lights
and skinning, 6.4%; `batch` 5.8%; whole objects' dispatch 0.6%); textures 4.6% (`writeUpload` 2.3%, `lookUpTexture`
2.3%: the game's uploads hashed and compared); VIF 5% (codes, unpacks); the recompiled EE code the rest, spread (the
largest functions 4.2% and 3.3%: `0x2c4878`, `0x1eb528`), and the sound mixer 2.2%.

At 60 frames a second the game's own work a frame is about the same, so the busiest moments of r94 (54.5 flips a second
at the lowest above) would fall under 60 there; the final fight has room to spare (60.0 in the window, 2026-11-27).
What would help most: VU0's microprograms (or the EE code calling them natively), then the setup.

## The game code at -O2 (2026-11-29)

The recompiled game code (`shino_game`, 32 files) was built at -O1 since the bootstrap (no reason recorded). At -O2 it
plays the same: the 25 paired run from `build/play5200.state` identical in RAM outside the render packets (55 dumps)
and in the ninja's trace. Faster, the r94 fight replayed (`build/scratch/prof_r94.sh`, flips 6,250-8,750, the two
builds alternated, -O1 then -O2 twice): the game code's share ("other") 6.97 and 7.04 ms a flip at -O1, 6.55 and 5.85
at -O2; 90.6 and 86.7 flips a second against 94.7 and 102.8 (the machine's own drift between the pairs). The build
takes about 6 minutes from scratch.

## VU0's programs, faster (2026-11-28)

The VU0 programs (about 10,000 calls a frame in r94, of about 7 pairs) ran in their image's function: `0x4f1500`'s 171
pairs, one function from any pair, which loaded and stored every register its code names (31 vectors, ACC, 15
integers) around each call; and `runVu0Compiled` looked up the image, its segment's check and the function each call,
each a cache line apart.
- **A function per program.** `tools/shino_vu1_recomp.py` writes, for each of the 19 VCALLMS entries in the VU0
  microcode's images (the packets `0x4f1500`, `0x4f1a80`, `0x4f2a70`), a function of the code reachable from that entry
  alone (`shino_vu1_image_0_at_09d`...; `vu::kEntries`). Every function, these and the images', now loads only the
  registers its code names and stores back only those it assigns: `0x09d`'s loads 4 vectors, ACC and 3 integers. A
  computed jump leaves a program's function for its image's. `SHINO_VU0_WHOLE=1` runs the images' functions.
- **The call.** Each entry keeps the function it ran last while VU0's code is the same (a count bumped with VU0's
  segment versions, when an MPG writes other code): one small lookup a call.

`SHINO_VU_VERIFY=1` over the whole r94 replay: 105.5M programs (93.9M of VU0), none different from the interpreter;
the VU0 program and pair counts the same. Sampled over r94's stretch (flips 6,250-8,750), against the build before,
back to back: VU0's part (its code, `vu0::run`, the engine's call) from 2,875 samples to 1,818, the stretch from 14,128
to 12,883 (9% less CPU). `SHINO_PROFILE`'s VU0 bucket from 2.25-2.37 ms a flip to 1.58; flips a second at the lowest
from 54.5-56.5 to 62.3-64.1 (this machine's runs vary by 10%). What is left of VU0 is mostly `vu0::run` (4.75%: the
copies of vi, ACC and the rest in and out, spread) and the engine's call (2.4%); a program's function on the EE
context's registers in place would take most of it.

**On the EE's registers in place.** Each program's function is now a template, written twice: on the unit, and on
`vu::Vu0View`, the EE context's VU0 registers where they are (vf, vi as words, ACC, Q, I), with the flags a pair may set
(MAC, STATUS, the MAC history) and TPC the view's own, copied once around the call. `vu0::run` runs the entry's
function found before that way, nothing else copied (`vu0InPlace`); the first call of an entry, after VU0's code
changed, and `SHINO_TRACE_VU0` take the copying path, and so does the rest of a program that leaves its function (a
computed jump, the interpreter: 106,376 of 93.9M in r94), its registers copied from where the function left them.
FSEQ, FSSET, FSAND and FSOR are compiled now (STATUS read and set as the interpreter does), so every one of the 52 VU0
programs' functions has the form in place. `SHINO_VU0_COPY=1` copies as before; `SHINO_VU0_CHECK=1` runs each program in
place and then copied, from the same state, and compares what they leave (the EE context's VU0 registers, the data
memory, TPC, the MAC history): r94 93.9M programs and the final fight 2.8M, none different. Sampled back to back, twice
(r94's stretch): VU0's part from 2,051 and 2,059 samples copied to 1,721 and 1,593 in place, the stretch from 14,084 and
13,915 to 13,424 and 12,854. What is left: the call itself (the engine's dispatch, `vu0InPlace`'s lookup of the entry,
a cache miss most calls) and the programs' own work.

## The native setup, faster (2026-11-28)

`nativeSetupCore` (the lights and the characters' skinning, 7% of r94's stretch) clamped each multiply and add as the
VU's arithmetic does (NaN 0, nothing past the largest finite): four more operations a step, and each bone row's blend a
long chain of them. The skinning (the four bones' rows blended, the position and the normal through them) now runs
unclamped first and keeps the result where the position and the normal come out finite: an infinity or a NaN at any step
of a chain of multiplies and adds leaves the result one or the other, so a finite result means every step was finite
and its clamp changed nothing; the bits are the clamped chain's (the build targets SSE2: no FMA to fuse a multiply and
an add). A vertex whose result is not finite is done again clamped step by step (none in r94). Each row is taken into
the position and the normal as it is made (the same steps, in the same order, fewer registers held), and the outputs are
no longer zero-filled before being written in full.

`SHINO_NATIVE_3D=verify` (each batch's setup natively, compared bit by bit with what the VU's leaves): r94 482M vertices
and the final fight 43M, positions, UVs and normals none different; colours the same as before the change (r94: 17,572
of the main renderer's and 729 of the characters' differ, the native colour 0 where the VU's is lit: there before; see
below). Sampled back to back against the build before (r94's stretch, four pairs): the setup from 835-1,023
samples to 721-813, 14 to 21% less. Left in it: the point lights' exact 1/sqrt (a square root and a divide a vertex)
and the colour passes.

Those colours were the point light's (type 128), the one light written without the VU's clamps (unchanged since it was
first read). On the VU, DIV by 0 and RSQRT of 0 give the largest finite float (shino_vu.h divideResult), and 0 times it
is 0; natively, 1/0 is infinite and 0 times infinite a NaN, which the clamp before the material multiply makes 0: the
vertex black where the VU leaves the colour as the other lights made it. The samples printed fit a light whose radius
is 0 (1/radius infinite: every vertex of the batch, the VU's colour the ambient alone) more than a vertex on the light
(the distance 0), but which it was is not checked; both are covered. The light now runs as the skinning does: unclamped
first, and where the distance squared or a lane's result is not finite, the vertex again with every step as the VU's
(clamped; DIV and RSQRT by divideResult); a finite result is the clamped chain's bits, as above. `SHINO_NATIVE_3D=verify`:
r94 and the final fight, every slot of every vertex the same (colours 0 different), 49,759 of r94's point-lit vertices
done again clamped (the final fight's none).

The point light then took about 410 of the setup's 972 samples in r94's stretch (the loop around its SQRTSS and DIVSS:
an exact 1/sqrt a vertex, and the three channels one after the other). It now goes four vertices at a time: their
positions, normals and colours gathered by _MM_TRANSPOSE4_PS into a register per axis, each step the same IEEE
operation lane by lane (SQRTPS and DIVPS round as SQRTSS and DIVSS; the multiply by 1 left out, exact; std::max(nd, 0)
as MAXPS(0, nd) and std::max(r, c) as MAXPS(c, r), the same operand order for equal and NaN lanes), the colours put
back with w as it was. A lane whose distance or result is not finite is done clamped as before; a light whose own
values are not (its radius 0: 1/radius infinite) has every vertex clamped, the unclamped -1/radius not the VU's; the
batch's last vertices (past a multiple of four) one by one. `SHINO_NATIVE_3D=verify`: r94 and the final fight every
slot the same, r94's clamped vertices the same 49,759. Back to back against the build before (two pairs): the setup
995 and 966 samples to 786 and 771 (20% less), the point light's loop about half what it was; the stretch's flips/s
within the noise.

The characters' skinning then: its loop waits on a chain each vertex (the weights' quadword loaded, the four bones'
indices taken from its low 16 bits, the bones' rows loaded, multiplied: the samples gather on the first multiply waiting
for it; the unused bones' weights, 0 plus an index, are denormal, but Zen 4 multiplies those at full speed, timed). The
four blended rows depend on that quadword alone (the bones' rows do not change in a batch), and a character's vertices
come in runs bound the same way: a vertex whose weights are the previous vertex's (the same 128 bits) takes its rows as
they were, the same bits; only the position and the normal through them are its own. The clamped retry blends its own.
Rows blended for 15,311,760 of r94's 100,050,204 skinned vertices (15%) and 4,759,362 of the final fight's 24,546,540
(19%). `SHINO_NATIVE_3D=verify`: r94 and the final fight every slot of every vertex the same. Back to back against the
build before (two pairs, a noisy pair: one run faster throughout): the setup 4.58% and 4.21% of the samples to 3.50% and
3.56% (775 and 712 to 634 and 496), about a fifth less.

### The batch, faster

`batch` (the transform to the screen, the colours, the fog, the clip flags and the triangles: 5% of r94's samples, the
largest of the native renderer's) by source line (the file compiled again with -g, the same code, the samples mapped
onto it): a fifth on its first pass's end, the fog's chain (the clamped fog truncated, back to a float, DIVSS by 255)
and the store after it; a tenth on the colour's four conversions (each a NaN test and two compares, branches); the clip
flags' six COMISS / SETA after. Now, each the same bits:

- The colour: CVTTPS2DQ for the four channels at once (out of range and NaN 0x80000000, its low byte 0 as INT32_MIN's
  and the NaN's 0), 0xFF where 2147483520 and up (INT32_MAX's low byte), the low bytes packed (PACKSSDW, PACKUSWB).
- The fog: i / 255 from a table of the 256 levels made by the same division (the clamped fog truncates to 0-255; a NaN,
  INT32_MIN, divides as before).
- The clip flags: x y z against |w| and -|w| as two compares and MOVMSKPS (the same compares, NaN false), spread to the
  flags' places by a table of 8; made in the first pass as each clip position is (and the all-outside test with them).

Checked: a check for the change alone (the scalar colour, fog and flags next to the new, under verify, then removed)
found none different in r94 (471M vertices, 184M flags) or the final fight (49M, 19M); `SHINO_NATIVE_3D=verify`'s own
counts (triangles drawn, culled, outside, cut; ADC and positions; the fast path's) the same as the build before's. Back to
back (two pairs): `batch` 5.04% and 4.92% of the samples to 4.37% and 3.91% (849 and 732 to 762 and 671), about 15% less.

### The triangles: tried, no gain (not kept)

`batch`'s triangle loop (each triangle culled by its ADC, rejected by its corners' flags, cut at the near / far plane,
or its three corners pushed) took about 310 of its 1,433 samples by line: the culled test (a third of the triangles,
not predictable), the flags, three push_backs (a capacity test and a 32-byte copy each). Tried: the triangle counted as
culled or rejected without a branch and its corners written before it is known to be kept (into buffers kept from
batch to batch and never shrunk, the count moved on by 3 or 0; the cut ones still a branch), and the buffers' data
held in local pointers (the flags' byte stores may alias anything to the compiler, the vectors' own pointers too: one
such reload had 54 samples). The same triangles: an FNV hash of every corner handed to `gs::nativeTriangles`, in order,
the same as the build before's in r94 (648,021,579 corners) and the final fight (69,239,961), and the counts drawn,
culled, outside and cut the same. The loop's own lines fell to about 230 samples, but `batch` as a whole did not move:
three pairs back to back, 4.50% of the samples before (2,223 of 49,377) and 4.50% after (1,991 of 44,269; the machine
between a fast state and a slow one from run to run, no difference within either). Not kept: what is left in `batch`
is spread over its first pass (the transform, the flags, the fog) and the facing tests, none of it a branch or a store
to take away.

## Frame timers at 60 (2026-11-29)

Played at 60 beyond the castle grounds: `build/scratch/pair60.py` plays one scripted sequence from a save state at 25 and
at 60 at the same game times (the 60 steps after the load read from a first run), RAM dumped every 0.8 s; `rate60.py`
then lists the words that move about 2.4 times as fast at 60, `classify60.py` drops the frame stamps (a halfword equal
to the 16-bit tick at `0x672df8`), and a watch run names their writers. Scenes: the starts of missions 2, 3, 4 and 6,
the final fight, the Hideout (its menus).

What it found: the game times its characters' and enemies' behaviour in frames, written for 25 a second. A character
state's frames (+0xcc8, reset with its neighbours +0xca0 to +0xcd4 at every state change, `0x164b60`) end the state at
900 (`0x167570`: 36 s at 25, 15 s at 60) or at a duration from data times 25 (`0x168164`); a patrol route's points each
wait 25 frames (`0x16d684`, the entries' +0x1c); enemies' and bosses' actions count down their own fields.

To find them all, not only the ones the scenes showed: every field update by +1 or -1 in the game's code
(`build/scratch/incscan.py`: a load of a field, `addiu` +-1, the store back; Sony's libraries left out) is 2,312
sites; a temporary build made them all native sites that count the frames each runs in (`gen_count.py`), played at
60 without Unseen (the guards spot, fight, search) through the castle grounds, missions 2, 3, 4, 6, the final fight
and the Hideout, a minute each. 249 ran, 113 in 60 frames or more; read one by one (`build/scratch/count/contexts.txt`),
with the sites of the same pattern a first scan had found that these scenes did not reach (a counter against a
constant limit), they make 40 frame timers; the rest are list and loop counts, reference counts, ring indices, the
renderer's counters, and the timers handled before (the play time, the sound timers).

The fix: `consoleTicks` counts the whole console frames (0.04 s) the game's frames have made up, the frame timer's
steps added up with the fraction carried, once a frame (when the timer's clock moves: every site reads the same count
for a frame). At 60 it is 0 or 1 (five frames in twelve); at 25 always 1. The 40 timers' `addiu` are native sites
that add that count (times their step) instead of 1, at another rate than the console's only; each keeps the
console's time, its limit in frames as the game wrote it. They are the character states' (`0x167570`, `0x168164`,
`0x168b80`, `0x16cc44`, `0x16f02c`, `0x16fa34`, `0x173b08`, `0x173ed4`, `0x390b00`), their countdowns (`0x16d89c`,
`0x16f428`, `0x16f584`), the patrol routes' waits (`0x16d684`), enemies' and bosses' (`0x34e1a4`, `0x351198`, `0x354bf0`,
`0x35f65c`, `0x35f6f0`, `0x374b98`, `0x37cd30`, `0x37ce20`, `0x37d524`, `0x37d5e0`, `0x37d618`, `0x37d748`, `0x37da20`,
`0x37e684`, `0x3923c8`, `0x3c0f74`, `0x3c3980`, `0x3ec278`), effects' lengths (`0x3f8760`,
`0x3f8784`), the pad's idle count and a button combination held (`0x1221e0`, `0x108a88`), the Hideout's (`0x24eb38`). (A
menu's repeat delay, `0x389304`, was one of them until 2026-11-30: it counts the pad's repeats, not frames; see
"Compared at 25 and 60". So were `0x3b1384` and `0x3b179c` until 2026-12-18, taken for effects' lengths: they count
the entries added to a list (each at its base + count x 0x90, the count against the list's room at +8), so that at 60
the list lost entries, among them what the camera's collision reads: the camera went below the bridge's deck when
tilted up, its height pinned at 0, issue #15.)

A timer is only patched where nothing in its own update moves by a fixed amount a frame: an effect whose length is
counted in frames and whose values step a frame would, with only its length in console time, last the console's time
while moving 2.4 times as far. Three such effects, from the sweeps, are fixed whole:
- **The chieftain's fight's debris** (`0x155ab0`: five emitters of 8 + 16 + 3 pieces, `0x1560a0`, `0x1561f0`,
  `0x156390` each). A piece waits a delay (+0x48, -1 a frame), then moves a frame (position + velocity, velocity +
  acceleration with drags, alpha -0.1) whenever the count goes below 0: the first two set it to 0 again at each move,
  the third leaves it below. Native sites on the three decrements count console frames; on a frame with none the
  count stays, or becomes 0 when below (no move: the next console frame takes it below again): the pieces move on the
  console's frames. The emitter's age (+0x44, +1.0 a frame, `0x155ba8`: its pieces change at 41 and 44, it ends past
  74) by console frames too. Traced at 60: an emitter's age 0 to 75 in 2.97 s of game time (25.2 a second; 60 before).
- **Kabuto's fight's effect** (`0x4125e0`, four parts): each frame two sizes -0.1, a value +0.01 and four halfword
  angles by their rates, for 12 frames (+8), then new values at random. Its counter (`0x4125f0`) and its eight steps
  (`0x412664`, `0x412670`, `0x41268c`, `0x412680`, `0x41269c`, `0x4126ac`, `0x4126bc`) by console frames: it moves on
  the console's frames. Not seen again in a run after the timers (the fight's AI goes another way in that minute).
- **A boss effect** (`0x3edb80`, slots of `0x3edef0`, the final fight): its age (+0xe0, `0x3edba8`; drawn from 3,
  blinking from 81) and its slot's countdown (+0x40, `0x3edf30`) by console frames; its moves by the frame's time
  (smooth): its speed toward its target (+0xc, loaded at `0x3edccc`) and its fall of 20 a frame with no ground under
  it (`0x3edd9c`). Traced at 25: an age 25 a second; at 60 one slot seen, barely updated in that run.
The 8-frame cycle in Kabuto's fight (`0x163ccc`) is left: it picks which eighth of 16 pieces gets a ground probe each
frame; their motion is by the frame timer's step already (`0x163784`).

**A second sweep** with the counting build, 26 more states at 60 (Unseen off, Health on, a minute each:
`build/scratch/count_more.py`): Kabuto's fight and its start, three Mosu encounters, the barbarian chieftain, the end's
and the final evening's states, a reconnaissance, an assassination, Dandala Peak, missions' starts across the story
(m49 to s126), a carry, a body; 464 sites ran, 23 of them newly in 60 frames or more: the menu's repeat delay above, the
effects left as they are, and list and reference counts. Checked again: at 25 the paired run identical; Kabuto's
fight, the chieftain's and the reconnaissance a minute each at 60 without a fault.

Checked: mission 2's character state frames (+0xcc8) by game time, 25 / 60, were 93 / 259, 193 / 499, 288 / 726 and are
93 / 94, 193 / 194, 288 / 291; the pairs ran at 60 through every scene without a fault; at 25 the castle grounds' paired
run is identical in RAM and the ninja's trace.

Not done: the counters these scenes did not run (1,793 of the 2,307 sites counted never ran in the two sweeps) and timers of other shapes (a counter compared with a time computed
elsewhere, a float accumulated a frame); the three per-frame counters once left (`0x183dcc`, `0x2002a4`,
`0x17b77c`) are judged below ("Fades, fog and three counters"); and floats that still differ at 60 (rotations and positions of a few objects, effects' values), many of them
the two runs' paths apart (a guard's perception events differ once the ninja's path does).

## In-engine cutscenes at 60 (2026-11-29)

New Game's opening cutscene in the castle grounds ("Utakata Castle (Under Construction)", "He was here. A ninja. We'd
better find him!", "Show yourself!", the ninja's face), captured at 25 and at 60 by pad from a fresh boot
(`SHINO_SKIP_MOVIES=1`): at 60 its shots came about twice as fast ("He was here" to "Show yourself!" 2.0 s against 4 to
6 s at 25) and play began while the ninja's last lines would still be spoken: its voices play in real time.

Why: a cutscene sets the frame timer to a fixed step (`0x134010`: +0x40 set, the step +0x44, 0.04: a console frame each
frame; in play +0x40 is 0 and +0x44 the cap, 0.06) and counts its time in whole frames: its clocks (+0x38 of the
cutscene objects, vtable `0x61e810`, updated by `0x39e9d0` and `0x39e4e0`) step by int(time + 25 x step), and its shots
cut at frame counts. Made for 25 frames a second; a step of 1/60 there tried first only slowed the actors (the clocks
truncate 0.42 to nothing; the shots kept their frames), so it was not kept.

The fix is the console's pace for those frames: at 60, while the timer's step is fixed, the port's vblank handler
(`shino_render.cpp`) holds each frame for the step's fields, at 0.04 2, 3, 2, 3, 2 (12 in 5 frames: 25 a second at 60
fields a second); when it ends, the timer's history of those frames made 1 (play at 1/60 again). The cutscene shows at
25 frames a second, as on the console. Measured headless at 60: the fixed-step stretch through the opening 1,235 frames
(49.4 s of game time) over 3,041 fields (50.7 s: its loading frames longer); then 1/60. At 25 nothing changes (60 only).

**What fixes the step** (checked 2026-11-29): the setter `0x134300` (a0 the timer, a1 the flag, f12 the step) has two
users. The cutscenes (`0x316890`: 0.04 on, `0x316938` off), and a scene script's property `FrameWorkMode` (its handler
`0x248310`, named beside it in the property table): any value but -1 fixes the step at **1/30**, -1 frees it (cap 0.06).
At first the pacing held every fixed step at 25 a second, which would have played a FrameWorkMode scene at 0.83 of real
time; it is paced by the step now (1/30: 2 fields a frame, 30 a second). Tested with the timer's flag and step poked to
1/30 in the Hideout (`SHINO_POKE_AT`, +0x40 and +0x44 of the timer at 0x1079df0): 300 frames at 2.0 fields a frame,
step 0.0333, then 1/60 after one frame of 0.0188. The opening's trace at 60 is the same as before, frame for frame.
Survey: 30 states at 60 (missions of each kind, the bosses, the Mosu, the Hideout, the ending's eve), a minute each
with their pads, found no stretch of a fixed step at all (1/60 throughout, one 0.04 frame at the load), so play, the
Hideout and the pause menu are never paced. No FrameWorkMode scene was reached.

**And a fresh boot at 60 ran at 50 fields a second.** In the window from a fresh boot the game ran 50 frames a second, the
cutscene 21: the kernel's fields were PAL's. The game asks for PAL itself (`sceGsResetGraph` with video mode 3: at boot,
and the movie player `0x327130`), which set the kernel to 50 fields a second; only a save state loaded at 60 set NTSC's
again (`shino_main.cpp`). The timer counted each field as 1/60 s: everything after a fresh boot or a movie 17% slow.
Now at 60 the port's vblank handler sets NTSC's fields whenever it finds PAL's outside the movie player (native sites at
its start `0x32713c` and its return `0x3272bc` mark it: a movie times its pictures and sound by PAL's fields). In the
window from a fresh boot: 60 frames a second through the boot, 25 in the cutscene, 60 in play. The intro at 60
(headless, its sound against the disc's): every 5-second step at 1.0000, as at 25.

## Fades, fog and three counters (2026-11-29)

**The boot's logo.** The SCEE logo (`0x2bde60`, a step of the boot manager `0x2bd630`) loads, fades in over 0.5 s, holds
4.0 s of the timer's time (+0x20 by the step) and fades out over 0.5 s. Its fades are the 2D sprites' fader (+0x28 of a
sprite, stepped by `0x1ca0d0` from each sprite's update `0x151178`): the alpha (+4) by a rate (+0) a frame, the rate
255 / (25 x the fade's seconds) (`0x1c9f10`, `0x1c9f40`: 25.0 is 0x41c8). At 60 each fade took 0.21 s. A native site at
the add (`0x1ca0f0`) scales the rate by the frame's console frames. Traced (the fader's alpha by the timer's clock):
the logo 4.04 s from its fade-in to its fade-out at 25 and 3.98 s at 60, its fade-out 0.56 s and 0.53 s (30 and 63
steps). The rest of the boot's difference is before the logo: the first task (`0x4f07b0`, state 0, `0x4f0940`) polls a
loader each frame until it is done, 40 frames at either rate (the port's reads take no time); a load, not timed content.
The boot manager also waits 3 frames at each hand-over (+8 to 3 while +0x1d is 4: 0.12 s at 25, 0.05 s at 60), left.

**The stage's fog transitions.** Every load of 25.0 in the game's code (36) was read: most multiply the frame's step by
25 (its console frames: right at any rate) or are distances. One more spent frames: the fog transition (`0x154300`,
stepped from the stage `0x153580` and the night sky `0x1cbd70`; set up by `0x154110` over 25 x its seconds frames, +4):
each frame the fog's colour and distances (+0x10-0x28, written to the stage's fog by `0x4382e0` / `0x438330`) by their
deltas (+0x48-0x60) and the elapsed frames (+8) by 1.0 while under +4, then a hold (+0xc) by 1.0 a frame up to 900
(36 s) before a queued next transition (`0x1545d0`). Native sites on the seven deltas' adds and the elapsed frames'
(`0x15436c`-`0x1543cc`, `0x1543f0`) step them by console frames, the last step cut to the frames left (it ends on its
target, as at 25), and on the hold's (`0x1545b0`). Traced from New Game: the castle's transition (5 console frames)
steps 5 times at 25 and 11 at 60, the same game time.

**A speaking face's channels.** `0x3fcd00` belongs to the Hideout dialogues' face player (the object at gp-0x6bc0 +0x28,
played by `0x3fcb10` from `0x24ad40`): its letter strings (`0x3fc870` parses them: a-z a mouth frame (0x7a - letter) / 25
for `0x1c18a0`, digits a length) run by time, 30 a second (30 x the step). Its up to three channels (+0x34, 16 bytes
each: a character, a value, a delta, a target), set by script commands (`0x30d4d4`, `0x315d30`), ease a value for
`0x1c18d0` by (target - value) / (25 x seconds) a frame (`0x3fce10`, stopped on the target). A native site on the add
(`0x3fce2c`) by console frames. No channel was set in the runs tried (four Hideout states, mission 1's end into the
Hideout): fixed from the code.

**A 2D sprite's puffs.** The 17 hard-coded frame times (0.04, 0.02, 1/60) were read too: scales, but for one effect.
Some 2D sprites carry puffs (+0x44, `0x3e3fc0` from the sprites' constructor; stepped by `0x3e3bf0`): each frame a chance
in three (rand() % 3) to start one of four; each moves by its velocity, grows by 0.04 twice and ages by 1.0 up to 25
(`0x3e3600`), fading with its age. Native sites step them by console frames (`0x3e3d88`, `0x3e3d98`, `0x3e3da4`,
`0x3e3db0`, `0x3e3e18`) and give the chance only on frames that complete a console frame (`0x3e3c14`, the `mfhi`: five
frames in twelve at 60): as many puffs a second as at 25. Not seen running (the boot to the title, the castle grounds,
the Hideout, mission 3): fixed from the code.

**Three counters**, judged:
- `0x183dcc` (+0x2e0, +1): the animation player `0x183be0` counts the loops of a looping animation as its frame (+0x80, a
  float stepped by time) passes the loop's end. A script command (`0x310940`) waits for N loops. By time already.
- `0x2002a4` (+0x30, +1): a collision contact list's used count (capacity +0x34, overflow flag +0x78). Not a timer.
- `0x17b77c` (+0x14 of 24-byte slots, +1): characters in a slot this frame. The slot vector is erased every frame
  (`0x178140` from `0x17bab0`), and `0x17bbd0`'s test of 6 or more is six characters. Not a timer.

Checked at 25: the castle grounds' paired run (55 RAM dumps) identical outside the render packets, its time trace too.

## Float steps at 60 (2026-11-29)

The integer sweep (incscan.py) found the frame timers counted by +1/-1; the float steps were left. `floatscan.py` lists
every float field stepped by a constant in the game's code (a load, an `add.s`/`sub.s` with a constant made by `lui`
and `mtc1`, the store back to the same field; none reading the frame timer nearby): 101 sites. A counting build
(`gen_fcount.py`: each a native site counting the frames it runs in, `build/count`, not committed) played at 60 from 15
states a minute each (`count_more.py`: the castle grounds, missions 2, 3, 4, 6, the final fight, the chieftain's,
Kabuto's fight, Dandala Peak, a reconnaissance, the Hideout, a Mosu encounter, three later missions): 41 ran. Read one by
one; with their functions' other steps (not constants: a step by a rate field), fixed by console frames at another
rate than the console's:
- **An environment effect's particles** (`0x173a50`, on the fog transition's object like the night sky): a ring of 30;
  each frame one starts at the cursor (+0xbe0) if its slot is free, and each live one (`0x174140`) moves by its velocity
  and loses 1.0 of its life. The start only on frames that complete a console frame (`0x173ac0`: the slot seen busy, so
  the cursor waits), the move (`0x174160`, after the `sceVu0AddVector`: + velocity x (k - 1)) and the life (`0x174174`)
  by console frames. Seen in missions 3, 4 and 6.
- **A stage effect's swaying pieces** (`0x1c8db0`, from `0x1c8bd0`; about 14 a frame in the missions): a value by its
  velocity, held to +-0.5, the velocity pushed back by 0.005 a frame past +-0.01 (`0x1c8dc4`, `0x1c8e40`, `0x1c8e6c`).
  Traced in mission 2 over the same 20 s of game time: zero crossings 76, 68, 37, 36, 23 at 25 and 87, 88, 37, 32, 21 at
  60 (2.4 times as many before).
- **A 2D sprite's keyframe animation** (+0x40 of a sprite, `0x1c9270` from the sprites' update; one every frame in the
  missions): its time and its cycle's position by 1.0 a frame against tables of lengths (`0x1c92b8`, `0x1c9354`).
- **A HUD widget's swing** (`0x3fe990`, from `0x3fe3d4`; missions 2 and 3): an angle turned by 1.57 / n a frame (n random,
  3 to 10) and waits of a random count of frames (`0x3feac8`, `0x3feb60`, `0x3febf0`, `0x3fec84`, `0x3feda0`;
  `0x3fea54`, `0x3feb08`, `0x3feba0`, `0x3fecc4`, `0x3fed50`).
- **A thrown piece** (`0x1d9440`, from `0x1d9600`; the castle grounds, mission 2, the reconnaissance): under 128 of life
  (+0x18) it moves by its velocity with a ray test from where it was (an impact through `0x1554d0`); two values by their
  rates, one by -0.024 and its life by -4 or -1 a frame (`0x1d9520` after the move, `0x1d9488`, `0x1d9498`, `0x1d94a4`,
  `0x1d94c8`, `0x1d94e0`).
- **Countdowns by 1.0 a frame**: a camera mode's (`0x137a40`, it calls the camera's easing; +0x380, `0x1381d0`), two
  seen in Kabuto's fight (`0x3c3170` +0x314, `0x3c31a4`; `0x35ff70` +0x20, `0x35fff0`).
  The camera mode's pull-in uses that count too: its eye moved `1/count` of the way to where its line of sight hit
  (+0x390) a frame (`0x138178`), a straight line in 10 frames. Counted by console frames, the count's last values
  fell below 1 and the share went past the hit (the camera under the bridge's deck at 60 fps, issue #15): the
  share is console frames / count, up to 1.
Harmless: offsets added to a scratch vector before a ray test (`0x239138`, `0x10d2fc`), a grid's layout (`0x1c8370`),
angle wraps by pi/2, 2 pi or 256/15 (`0x163c98`, `0x346b50`, the widget's), a sentinel (`0x18f850`), and the fixed
before (the mist, the clouds, the fog, the debris, the boss effect).

The four left at first, read further (2026-11-29):
- `0x163b28` is an offset on a value computed afresh each frame: harmless. Beside it, Kabuto's fight's pieces (`0x163730`,
  moved by time) lose their push (+0x90, their velocity's scale) by its rate (+0x94) a frame: `0x163b88`, by console
  frames.
- `0x1114b0` / `0x11157c` / `0x1115b4`: a character's fade (+0x2e0 of the ninja and the guards, `0x111460`; its magnitude
  scales the models through `0x112a30`), 0.125 a frame towards 0 from 1 or -1 (8 frames), its end changing the
  character's state when asked (`0x114490`). By console frames; traced in mission 2: -0.125 a frame at 25, -0.052 at 60.
- `0x1dcc20`: a direction's y + 0.8 a frame, then normalized (a piece of `0x1dcbf0`'s turning upward). By console frames.
- `0x3429d8` / `0x342a28`: a trail effect's points (five lists of 32-byte points), their +0x10 by -20 or -60 a frame until
  0, when the point goes. By console frames.

Checked: at 25 the castle grounds' paired run identical (55 RAM dumps, the time trace); missions 2 and 3, Kabuto's
fight and the reconnaissance a minute each at 60 with the play sequence, no fault.

### Scales by a constant (2026-11-29)

`mulscan.py` lists every float field scaled by a constant on its way back (a load, a `mul.s` by a constant made by
`lui`/`mtc1` or read from the constant pool, the store to the same field directly or through an `add.s`/`sub.s`: `x *=
c` or `x += (t - x) * c`; none reading the frame timer nearby): 69 sites. The counting build from eight states (missions
2, 3, 4, 6, Kabuto's fight, the chieftain's, the final fight, the castle grounds; `build/scratch/mcount`) ran 19. Most are
not steps: unit changes (x 1e-6 in `0x468b70` / `0x46b470`, x 1/255), arithmetic on locals (`0x183270`, `0x1c4a50`,
`0x4c1730`, `0x1332e0`), a comparison (`0x163b74`), a bounce's sign (`0x1cbd70`'s wobble, whose step is scaled), a
landing's x 0.1 once (`0x10f974`, `0x3a2c24`). `0x3fdf90`'s x 0.3 / 0.6 is of 25 x the timer's step (already by time).
One was a step:
- **A character's height onto a step** (`0x10ec80`, the ninja and the others): each frame the height (+0x44) moves
  towards the ground below by a quarter of what is left (+0x144: the height a frame before), at least 1 unit, and snaps
  within 1 unit. At 60 stepping up or down a ledge took 2.4 times less time. Native sites make the share
  `1 - 0.75^k` (`0x10fc9c`) and the least step and the snap k (`0x10fc80`, `0x10fcd8`). Traced in mission 2: 6.25 down
  to 1.25 in 5 frames at 25 (200 ms); at 60 in 4 before (67 ms), 12 after (200 ms).
Not reached in the eight, fixed from the code: a marker's scale x 1.25 up to 1 or x 0.8 down to 1e-4 a frame by the
ninja's distance (over or under 100; `0x3fafc0`): the factors made c^k (`0x3fb074`, `0x3fb0ac`).

Checked: at 25 the paired run identical (55 RAM dumps outside the render packets, the time trace); missions 2 and 3,
Kabuto's fight and the reconnaissance about a minute each at 60, no fault.

### Steps by a rate (2026-11-29)

Two more sweeps over the game's code, counted the same way from nine states (missions 2, 3, 4, 6, Kabuto's fight, the
chieftain's, the final fight, the castle grounds, the reconnaissance):
- `incscan2.py`: integer fields stepped by a constant other than +-1 (350 sites). The ones that ran are buffer cursors and
  alignments (+4, +8, +0xf masked), the decoders at `0x469000`-`0x46d000`, and an animation's key pointer moved by time
  (`0x17741c`). None a step in frames.
- `ratescan.py`: float fields stepped by another field (`x += rate`; 184 sites, 162 counted). Most that ran are not
  steps: vector sums on locals (`0x344ee0`, `0x3455c0`, `0x219858`, `0x174e80`, `0x1319f0`, `0x4122f0`, `0x3c3170`),
  the sky placed by the camera (`0x1cc018`), the frame timer itself (`0x134010`), the animation frame by its rate (by
  time, `0x183be0`), a countdown by the timer's step (`0x112104`), the shake's matrix (`0x3fb450`), colour differences
  (`0x4bdb90`), the renderer's (`0x4318a0`) and sound's (`0x485f50`). Not judged: a value added to mesh data each call
  (`0x2253b8`, `0x21f958`). Steps, fixed by the frame's time in console frames:
  - **Two fades** (`0x293490`, objects of type 1 in `0x291c90`'s update, every frame in the missions): +0x54 and +0x58 by
    +0x5c / +0x60, 0.2 up or 0.3 down a frame between 0 and 1, a sound as each starts (`0x2935fc`, `0x29360c`).
  - **A flame** (`0x1d79d0`): its flicker (`0x1d6780`: sizes and alpha by |sin| of two phases, each + a random rate a
    frame, wrapped at pi; `0x1d6948`, `0x1d69fc`) and its fades in and out by 1 / its data's frames (`0x1d7a58`,
    `0x1d7a10`). The same flicker in `0x3468a0` (`0x346ac0`, `0x346ae8`) and Kabuto's fight's pieces' wobble
    (`0x163730`: `0x1638c0`, `0x1639b4`). Traced in mission 2: a flame's phase +0.1101 a frame at 25 (0.04 s),
    +0.0459 at 60 (the same a second).
  - **A character's animation blend** (`0x115f10`: the old pose's weight +0x58c from 1 by +0x590 a frame, 1/16 unless
    given, to 0, `0x1811f0` blending the two poses by it; `0x115f98`). At 60 a change of animation had blended in 0.27 s,
    not 0.64.
  - **A particle** (`0x1d8b80`, from `0x1d8ca0`): a delay by -1 a frame (`0x1d8ba4`, by console frames), then a frame's
    move: the position by its velocity (`0x1d8bfc`, after the `sceVu0AddVector`: + velocity x (k - 1)), +0x10 / +0x14 by
    their rates (`0x1d8c20`, `0x1d8c30`), gravity -0.01 (`0x1d8c3c`), its age + 1.0 (`0x1d8c48`), the alpha from a table
    by the age.
  - **The marks blood leaves** (2026-12-31, issue #71; missed by the sweeps until then). The pool made by `0x154cb0` holds
    two sets of four, taken in turn: marks (pointer at `0x625abc`, 0x60 each: alpha +0x58, life +0x5c; added by `0x1d9760`,
    stepped by `0x1d9dd0`, drawn by `0x1d9ac0`) with a life of 96 by 1.0 a frame, then the alpha, 96, by 3; and marks
    running down a wall (`0x625ac0`, 0x70 each: alpha +0x68, run +0x6c, life +0x70; `0x1dbce0`, `0x1dc9e0`): 64 by 1.0, then
    116 by 4, the run + 0.03 a frame. A mark asked for while its slot is still in use is not made. A mark planted with
    `SHINO_POKE_AT` was gone after 128 frames at both rates: 5.1 s at 25, 2.1 s at 60. By console frames now
    (`0x1d9e24`, `0x1d9e3c`, `0x1dca44`, `0x1dca50`, `0x1dca68`).
  - **What an object is taken away by** (2026-12-31, issue #71). `0x194de0(object, delay, fade)` and `0x194e50` give an
    object a delay in frames (+0x64, counted by `0x193c00`) and then a fade (+0x68 frames, +0x6c of alpha a frame,
    `0x194f60`), after which it is destroyed. Its users all pass frames: a dead guard's torch 300 and 10 (`0x1de808`),
    pieces 90 and 30 (`0x35f7e8`), 450 (`0x35fb30`), a blast's chain 7 apart (`0x23aca8`). Traced in mission 1: a torch
    went 12.4 s after the kill at 25, 5.2 s at 60. By console frames now (`0x193c70`, `0x194fa8`, `0x194fc4`): 12.4 s.
    A torch's flame also goes out and comes back by itself: only the two torches nearest to the camera are lit
    (`0x1d7dd0`: +0x254 = 3 fades one out, 1 lights it).
  - **Blood that stays** (issue #71; `runtime/shino_marks.*`; the Camera tab and page, `camera.ini`'s `blood`, `SHINO_BLOOD`).
    The port takes a mark as the game is about to fade it (a still one at its first step, a running one after its run),
    sets its alpha below 0 so that the game frees the slot, and keeps it for a minute or until the pools are made again
    (a mission loaded). It has room for 128 and 64; the oldest fade past seven eighths of that. They are drawn by the
    game's draw functions (`0x1d9a20`, `0x1dbff0`) run on a pool of the port's on the stack, four at a time, before the
    game's own. A running mark can hang from an object (+0): it goes with it (`0x1dbeb0`). Kept in save states, after
    the player's section. A full list cost nothing measurable (3,900 frames: 21.5 s either way).
  - **Torches that stay** (`camera.ini`'s `torches`, `SHINO_TORCHES`): the delay `0x194de0` is given, longer when the object
    holds a torch (function table `0x619338`, three lists down). Only those dropped after the option is set.
  - **A 2D sprite's part** (`0x3e4170`, from the sprites' update `0x1510a0`; not seen running): a delay by -5 a frame
    (`0x3e41d8`, console frames) and a fade by 0.2 a frame (`0x3e41b8`).
- `incscan3.py`: the +-1 updates through a second register (`addiu rB, rA, 1`, which `incscan.py` missed; the particle's
  delay was one): 174 sites, 169 counted. What ran: a renderer's loop count (`0x48c63c`) and a count of requests around
  the IOP interface (`0x49456c`) every frame, and four once or twice in the final fight (`0x42ff54`, `0x40000c`,
  `0x3f9260`, `0x35784c`). None a timer.

Checked: at 25 the paired run identical (55 RAM dumps outside the render packets, the time trace); missions 2 and 3,
Kabuto's fight, the chieftain's and the reconnaissance about a minute each at 60, no fault.

### Integer rates and vector scales: none left (2026-11-29)

`irate_scan.py` lists integer fields stepped by another field (a load of each, `addu`/`subu`, the store back: 120
sites) and in-place `sceVu0ScaleVector` calls (a0 = a1: 19, two by a constant), counted at the instruction after each
call. From the nine states: accumulators in loops (`0x1fa770`, `0x1fc204`, `0x1eb47c`), the collision contact list
(`0x2002d4`), pointer fix-ups (`0x2427d8`), the renderer's and sound's (`0x48xxxx`, `0x432e1c`), a centroid (x 1/3,
`0x2b6390`), distances of query results (`0x133d70`, `0x345b6c`), a negated local (`0x3a6688`), and a particle's
velocity times a random factor at its spawn (`0x1ca6f8`). Kabuto's effect's four angle steps (`0x412680` etc., fixed
before) were found again. Nothing new to fix.

The particles `0x1ca620` spawns (fixed before: "the particles", `0x1cab10`) were traced through: at 60 in mission 2 the
emitter (`0x1cb6e0`, N particles a call from the effect spawner `0x1d2e30`) is called every 19 fields, at 25 every 16
(0.317 s and 0.32 s); its calls are effects at a place and a distance, timed by the game's events, not counted in
frames. More calls later in the minute at 60 follow the two runs' paths apart.

### 32 more states (2026-11-30)

Every sweep's sites not fixed yet (3,190: the +-1 updates, the float steps, the scales, the rate steps, the other
constants, the second-register ones, the integer rates) in one counting build, played at 60 a minute each from 32 states
not counted before, across the story (`h20`-`h225`, `i15`-`i60`, `j30`, `j40`, `k45`, `m51`, `m62`, `n75`, `p80`, `q84`,
`q90`, `r97`-`r112`, `s130`, a Mosu, the scrolls, two flights, a Hideout; four at a time, `build/scratch/acount1-4`,
`newseen.py`): 704 ran, 253 not seen in any earlier count. Most of those ran a frame or three (loads, events) or are
reference counts (`0x1ad6dc` / `0x1ad748`, `0x24b090`, `0x19b63c`: a smart pointer's), a list's scroll by the pad
(`0x2aabb0`), a menu item's place computed afresh (`0x2946a0`). Steps, fixed by the frame's time in console frames:
- **A HUD element of six items** (`0x389400`, a method of the class at `0x61daa0`, whose other method steps the menu on
  the pad's repeats, `0x3892b0`; every frame in the story's states): each item's phase by its rate a frame wrapped at 2 (a
  brightness pulse drawn by `0x389da0`; `0x389808`), its delay in frames by -1 then its alpha by 0.15 a frame to 0 or 1
  (`0x389858`, `0x3898a8` by console frames; `0x389884`, `0x3898d4`, `0x3898f4`), and the whole by 0.15 a frame in or out
  (+0x270: `0x389a84`, `0x389acc`).
- **Two envelopes** (`0x356df0` and its twin `0x357340`: +0x44 and +0x48 counted down by 1.0 a frame, shaped over the
  last 4; the story's states, a Mosu, the scrolls): `0x356e94`, `0x356f38`, `0x3573e4`, `0x357488`.
- **A screen's fade in** (`0x3847d0`'s +0x9178 by 85 a frame to 255, the scrolls): `0x384858`.
- **A timed move** (`0x3fab10`: for a count of frames, -1 a frame, a thing's two vectors by a move's): the count by
  console frames (`0x3fab28`), the moves by the frame's time (`0x3fab60`, after both adds: + the move x (k - 1)).

Checked: at 25 the paired run identical (55 RAM dumps outside the render packets, the time trace; none of these runs
there, each only at another rate); `h20`, `h170`, the scrolls, `poke1`, `k45` and mission 2 a minute each at 60, no
fault.

**40 more** (2026-11-30; `h30`-`h230`, `i20`-`i70`, `j26`-`j45`, `k43`, `k48`, `m55`, `m58`, `n70`, `p79`, `q87`, `q93`,
`r100`, `r108`, `s117`, `s124`, `poke2`, `w2`, `w6`, `br1`, `stoneA`, `t1500`, `yes43`, `frag5_ok`; `build/scratch/bcount1-4`,
`newseen.py bcount`): 760 ran, 8 not seen before, each once or twice (Kabuto's fight's events, a load). The counting
has run dry: the states reach what the earlier ones did. `t1500` (24 Nov, half the others' size, from before VU1's
memory was saved) stalls on a VU1 program that does not end at 25 as at 60: the state's, not the rate's.

### Compared at 25 and 60 (2026-11-30)

The counting had run dry, so a direct comparison instead: `build/scratch/pair60b.py` (`pair60.py`, each run in its own
folder so several run at once) played the same script from 18 states not paired before (`h20`, `h110`, `h225`, `i30`,
`j40`, `k45`, `m62`, `n75`, `p80`, `q90`, `r105`, `s130`, `poke1`, `scroll2`, `fly1`, `hideout7`, `mosuE`, `w4`) at 25 and
at 60, RAM at the same game times; `rate60.py` and `classify60.py` list the words that drift, `series60.py` one word's
values pair by pair, `objtrace.py` an object traced every frame (`SHINO_TRACE_PLAYER=1:<address>`) at both rates by game
time, `rerun60.py` the 60 run again with a new build.

- **The pad's repeat, fixed.** In the Hideout's menu (`h20`) the script held Up, then Up and Left, and pressed Cross: at
  25 it chose Next, at 60 To Garden. The pad's repeat (`0x319d60`, the global one at `gp-0x6c9c`'s +0x1c, read by the
  menus) counts the frames a direction is held (+0x10) and repeats at 8, then every 2 (+0, +4): at 60, 0.13 s and
  0.033 s instead of 0.32 s and 0.08 s. The count's `addiu` is in a branch-likely's delay slot; a native site on the load
  before it (`0x319ddc`) lowers the count by one on a frame that makes up no console frame (the game's +1 then leaves it),
  only at another rate. After it the repeats at 60 come at 25's game times (41 in 4 s at both).
- **A wrong fix, removed.** The menu's `+0x25c` (`0x3892b0`, the site `0x389304`) is not a frame count: it counts the
  pad's repeats down (the menu moves every 5) and runs only on a frame the pad repeats. Counted by console frames it
  missed the first press of each hold at 60 (a press on a frame making up no console frame). Its pace was the pad's
  repeat's; with that fixed at its source the site is gone. The menu now takes the same steps at the same game times at
  both rates (Next, item 7, at both).
- **The camera's swing, fixed.** Running in a circle (Up and Left held: the stick is relative to the camera, the
  camera turns towards his running), the camera swung round the ninja 2.2 times as slowly at 60 (`fly1`: 39 degrees
  against 88 in 1.4 s; `r105`). His velocity is the same at both rates and he holds 45 degrees off the camera as the
  stick says. The camera mode running (`0x137a40`, and seven more of the same shape) turns the direction it wants from
  the camera's own (its matrix's +0x20) towards his running direction (+0x310) by `InterVector`, the share kept
  `pow(c, 60 x step)` (by time already); then the eye eases towards the point behind that direction by its share
  (`0x136834`, 0.1, fixed before by `1 - (1 - share)^k`). The camera turns by the product of the two a frame: 0.1 x
  0.178 = 0.0178 a console frame at 25, 0.043 x 0.079 = 0.0034 a frame at 60 (0.0074 needed). With the eye's share in
  console frames the direction's must be too: native sites after each `pow` (`0x137d14`, `0x139940`, `0x13a22c`,
  `0x13a800`, `0x13abec`, `0x13b568`, `0x13bc84`, `0x13c40c`, the `mov.s f12,f0`) raise the share kept to 1/k (a
  console frame's), only at another rate. All eight take the camera's own direction as the one kept. After it `r105`'s
  circle at 60 follows 25's (the heading -74 and -50 degrees against -78 and -56 at 5.3 s and 6.1 s; -90 and -79 before;
  the ninja 0.3 and 1.0 units from where he is at 25, 3.1 and 6.5 before); `fly1`'s, against a wall, turns 110 degrees
  against 88 (its slide off the wall differs); the camera's trail on a straight run is unchanged (the direction's turn
  does nothing when the two agree). The eye's easing measured in the circle: a step of 0.24 (25) or 0.1-0.15 (60) against
  0.5-2.5 to go, so its snap does not take part.

Checked (both fixes): at 25 the paired run identical (55 RAM dumps, the time trace); `mission2`, `kab_fight`, `fly1`,
`final1`, `hideout7`, `scroll2` 3,500 frames or more each at 60, no fault.

Judged harmless: the integer counters left were a raw frame count nothing reads (`gp-0x6c84`, `0x625aec`, `0x18c8a0`),
the libraries' and the renderer's counts (`0x626038`; `0x167512c`, `0x1676b5c`, `0x16776cc` by `0x478030` and
`0x4b8eb0`), an animation's loop count (+0x2e0, `0x183dcc`: a zero-length loop passes its end every frame; read only as
"looped this frame"), the Hideout's idle wait drawn at random (`0x24f62c`). `r105`'s guard positions and physics values
part after the ninja's own path did. `w4` (137 words) not judged: its 60 run is 1.2 s off in game time after a load.

**The field, paired** (2026-11-30). `w4`'s 60 run was not wrong but out of step: from 6.5 s in, the scripted play makes
the scene heavy enough that the game drops a field every few frames (its step settles at 0.0188), and the pairing had
taken its steps from a run without input. `build/scratch/realign60.py` makes the 60 pad script and dump frames again from
the 60 run's own steps (twice: 1.2 s off, then 0.009 s); after it `w4`'s words are the load's (frames counted while it
loads into the Hideout, then fixed; the screens the same at the same game times). Then 11 states in the field (`mission2`,
`3`, `4`, `6`, `kab_fight`, `kab_start`, `chief`, `final1`, `k48`, `recon`, `carry`; the story's `h`-`s` states are saved
at a mission's end or in the Hideout), paired and realigned (0.008 s); `build/scratch/ninja60.py` traces the ninja (the
characters' table's first) every frame at both rates.
- The ninja's paths stay within about 2 units through the run, the jumps, the attacks and the circle; they part later,
  after small differences, as do the guards' and the physics' values that follow them.
- **The camera's swing, checked from the same start** (`mission2`, standing, then one direction held 2.4 s): Left
  (the camera swings round him) turns him 101 degrees from 2.4 to 4.0 s at 25, 106 at 60, 67 without the direction's
  sites; Up and Left 75 at 25 by 4.4 s, 84 at 60, 38 without; Down (no swing) the same in all.
- **The steering's share** (`0x110a54`, `vel += (target - vel) x share` a frame when the stick turns him past 30 degrees,
  `+0x36c`): 1 in every frame seen (`chief`, `fly1`, `mission2`, `k48`, 1,600 frames), so no site.
- **A long fall's steering (fixed below, "The physics stepped as on the console").** In `chief` the ninja falls from 404 to -81; past +0x58c 1 (`0x1161f0`) his body is
  the physics engine's (his velocity read back by `0x1108c8`, clamped to 200 by `0x1e5dd0`). Its fall is the same at both
  rates, but Up and Left held steer it to 32 units/s across at 60 against 10 at 25. The physics steps once a frame by the
  frame's time (`0x227da0`, the time at the world's +0); its solver (`0x1f6268`) pulls the body towards the animation's
  pose, a correction by step that acts 2.4 times as often at 60. Not found yet: the solver's share.
- Harmless: a sound's strength (10 x its table's +8, `0x23f448`: a different sound played), the physics' contact counts
  and indices (`0x1ea934`, `0x1eaa04`, `0x1ed700`), the renderer's counts (`0x4b10ac`, `0x4b8eb0`), an animation's loops.

**The ragdoll and the guards, at both rates** (2026-11-30).
- **The long fall's ragdoll.** Its drive (`0x1e8000`, from `0x115eec`) sets each driven bone's velocity to (the
  animation's pose - the body's) x gain x frames a second, the gains (`gp-0x7bd8`, `gp-0x7bd4`) 1.0: the whole error
  in a frame, the same at both rates; the caps (100, 120, 100 units/s, 30 rad/s) are by the second. What steers the free
  root harder at 60 is the joint solver's transfer from the driven limbs, a step at a time (the world steps once a frame
  by its time, `0x227da0`); not found further.
- **The guards with Unseen off.** `build/scratch/states60.py` traces every character every frame (`SHINO_TRACE_CHARACTERS=1`)
  at both rates for 30 s from 7 states in the field (`mission2`, `3`, `4`, `6`, `k48`, `recon`, `play5200`) and compares
  how long each motion (+0x2e4; +0x2ec the one asked for, `0x10c900`) lasts: their paths part at once (their random
  draws are a frame's), but the alert, search and patrol motions last the same (`d`, `e`, `72`, `1bd`, `17`, `1be`:
  0.84, 1.04, 1.45-2.08 s at both). Frame-timed but short: motion `1d`, a 2-frame passage (0.08 s at 25, 0.03 s at 60).
- **Open: a guard's jitter at 60.** One guard in `k48` (`0x1b8da30`) turns back and forth by 1.9 degrees and steps
  0.7 units back and forth every frame in motion 9, then asks for side steps left and right in turn every frame (`0x20`,
  `0x21`: chosen at `0x15d544` by the sign of his wanted direction (+0x50) on his facing (+0x30), the target almost
  ahead), and stands: 53 frames in 30 s, three times, each ending by itself. At 25 the same guard never does it. The
  jitter in motion 9 (a probe at `0x10bf88`, a watch of his position): each frame `0x112db0` turns him to face the
  character he watches (+0x3e8, about 20 units off) at once (`0x10bf80` with no speed), and every other frame the
  ground code puts his position back to the frame before's (+0x140, +0x148: the path from `0x10f238`, then `0x1c3230`
  for his body), so his facing swings 1.9 degrees each way. The ledge step's sites are not it (without them, 68 flips).
  A closer look (a probe after the ground test, `0x10f118`): the ground does not stop him (+0x570 is -100000); he moves
  0.95 units sideways each frame, left and right in turn, at a right angle to his facing. Motion 9 is played by time
  (its rate +0x84 = +0x31c x the step x +0x320, `0x177200`: data at 60 frames a second, one frame of it a frame at 60,
  2.4 at 25; its root moves 0.945 a data frame, 57 units/s at both). So nothing here is counted in frames; his random
  draws put him in a place he does not reach at 25, and this back-and-forth may be the game's own there. Left as is.
- **Rotation keys taken raw** (big grey spikes beside the bodies of hooded guards in mission 2, in 0.1.21 too). A motion's
  rotation keys (`0x181cb0`) are 12-bit, and some are up to 0.5% off unit length. Between two keys the game blends
  (`0x1628c0`, `0x162780`) and normalises; exactly on a key it takes it as it is. Motions have 60 data frames a second: at
  25 a frame is 2.4 of them, nearly always between two keys; at 60 every frame is on one. The root's turn of the frame
  (`0x18252c`, the new rotation x the last one's transpose) then is off too, and `0x110e94` multiplies it into the
  character's matrix (+0x10) each frame: 9% too large after a fast turn (motion at `0x9880f0`, keys 12 to 16), until
  something sets the matrix again. The joints up the spine come out larger still, each more than the one under it:
  4 times at the head, 5 to 8 at the hood's flap (not followed; likely `0x174e80`, which inverts the matrix of a joint's
  parent with `sceVu0InversMatrix`, a transpose). `0x181e98`, where all the paths of the key reader meet, gives the
  rotation unit length when not at 25. Every pose node in RAM over a run of kills (missions 2, 3, 4, 6): up to 173 more
  than 1% off before, growing with the kills; after, only the game's own few stretched objects. At 25 the RAM is the same
  to the byte.
- **The bosses.** `states60.py` on Kabuto's fight, the final fight, the chief and Kabuto's start (30 s; the final fight
  90 s): the final boss's attack (`cb`, `cc`, `ce`, `d0`, `d3`) takes 0.56, 0.60, 0.56, 0.60, 1.92 s at 25 and 0.52, 0.55,
  0.52, 0.55, 1.90 s at 60 (longer ones at 25 were cut short by the ninja's hits); Kabuto steps left and right in turn
  every frame (`0x20`, `0x21`) at 25 as at 60 (47 and 324 one-frame runs): the same back-and-forth as the `k48` guard's,
  the game's own. A store watch of the current build helped here (a temporary hook in
  BozoEngine's `bozo::store` / `store128` and its handler in the port, `SHINO_WATCH2=<lo>-<hi>`: each store's game clock,
  function and return address; not kept).

**The physics stepped as on the console** (2026-11-30). The long fall's steering (above: `chief`, 32 units/s across
at 60 against 10) is the physics engine's own. Its manager's update (`0x1e7130`, the one caller of the world's step
`0x227da0`) adds up the frame's step (+0x24) and steps the world by all of it each frame; but the world's island step
(`0x2253b8`) takes the settings' step size (0.04, `0x191e710`'s +0 in that state: the manager's +0x70) for part of its
work (`0x224d30`, `0x1efe38`, the solver's 1/h at `0x22593c`, the velocities' `0x1f6268`) and the frame's for the rest.
At 25 both are 0.04. Tried: the ragdoll's drive gains x k (no change: the drive does not run in a fall); the frame's
step in all four places (the fall 2.4 times too fast). Kept: at another rate the world is stepped as the console steps
it, by 0.04 once that much has added up, the rest kept (at most one more step's): native sites at `0x1e7154` (the test),
`0x1e7178` (the step) and `0x1e7184` (the rest). Bodies shown straight from the physics (a ragdoll's limbs, a dropped
chest) then move 25 times a second, as on the console; the ninja still moves every frame by the velocity he reads back
from his body. After it `chief`'s fall at 60 follows 25's: the ninja within 1.5 units through the fall (22 before), the
stick's push across 3.4 against 3.3 units/s until 4.6 s (8-30 before), the landing 4.7 units apart (22.5 before); the
ragdoll's turn after that differs (chaotic). Running is unchanged (`mission2`'s Left and Up-Left tests the same to the
degree). Checked: at 25 the paired run identical (55 RAM dumps, the time trace); `mission2`, `mission4`, `kab_fight`,
`final1`, `chief`, `fly1`, `hideout7`, `mosuE` 3,500 frames or more each at 60, no fault. The chest carried
(`stone41g`, Up held, seven frames in a row dumped at 60): its body's data (`0x1a79xxx`) moved only on the physics'
steps; every matrix within 12 units of the ninja moved every frame by about his own step. But a dead guard carried
(`stone41`: walked to him, Triangle, Up; motions `0x126`/`0x127`, `0x134`/`0x135`, then `0x138`/`0x139` as a pair)
jumped 0.6 units against the ninja every other frame (his offset +0.41,-0.20 and -0.18,+0.41 in turn, against
+0.03 to +0.13 with the world stepped every frame): a carried body follows its physics body. So the console's steps
are taken only while the ninja's own body is the physics' (+0x58c at 1, his ragdoll; the dead lying about are ragdolls
too, so not any character's): `physicsByConsoleSteps`. After it the carried guard sits as before (+0.03 to +0.13)
and the fall keeps its fix (1.4 units from 25's through it); the fall and the carry look right in the window build
(captures at 60); at 25 the paired run identical; `mission2`, `kab_fight`, `final1`, `chief`, `fly1`, `hideout7`
3,500 frames each at 60, no fault.

**A guard's death, and the Mission Editor** (2026-11-30).
- **A guard killed** (`mission2`, Kills on, `<frame>:char1` then Square): his body is the physics' from about 2 s (+0x58c
  1) at both rates, slides 14.6 units in 1.2 s at 25 and 13.3 in 1.0 s at 60 (about 31 and 25 units/s at first) and rests;
  the direction differs with where the blows landed. No change: the world keeps stepping every frame for it.
- **The Mission Editor's form, fixed.** From a fresh boot (title: Start, Down, Down, Cross: New Game, Game Data, Mission
  Editor; then Cross: Create New Mission; `build/meditor.state` at 1500, `build/meform.state` at 1600 on the form), paired
  with the menu script: at 25 the form's Down moved the cursor one row, at 60 two (the move's sound, event `0x1b8` from
  `0x3cc6c0`, twice: at the press and 6 frames later, the button still held 7). The form reads its own pad recorder
  (`0x152080`, 16 entries of held, pressed, ..., repeat at +0xc), whose repeat (`0x1521a0`) counts the frames held
  (+0x144, +1 at `0x152230`) against a delay (+0x124) and then a period (+0x12c), in frames. The count's step is a frame
  timer now (`{0x152230, v1, 1}`: console frames at another rate). After it the paired run stays together (100-170 words
  apart through it, the counters; 25,000 from 12 s before: the cursor on Mission Name at 60, opening the title's keyboard,
  on a list at 25). Checked: at 25 the paired run identical; `mission2`, `kab_fight`, `final1`, `chief`, `hideout7`,
  `scroll2` 3,500 frames each at 60, no fault.

**The Mission Editor's map** (2026-11-30). The form filled in (Down, Cross, Cross on Mission Type, Target and Map Set:
Assassination, Nobutaru Ichijo, Residence; Start: Start Construction; Cross on the help): the map, a cursor on a grid of
20 units (`build/meedit.state` at 2900). Paired with a script of its own (`pair60b.py`'s `editor`: directions held 1 s
and tapped, the triggers, the command menu, Triangle):
- **Its cursor, fixed.** Up held a second moved it 8 cells at 25 and 17 at 60 (9 and 18 repeats: the recorder's +0x134).
  The recorder's repeat (`0x1521a0`, above) spends a frame on each repeat as well as on each count, so with only the count
  in console frames a cycle was 2.4 + 1 frames, not 2 x 2.4. Now it acts only on frames that make up a console frame: a
  native site on its comparison (`0x152220`) takes the counting path on the others, whose step (`0x152230`) adds
  nothing. After it the cursor ends where it does at 25 at every rest of the script (one cell apart at most while moving).
- **A marker's turn** (+0x15c by 5 degrees a frame up to 180, `0x2611d0`; the counting build on the editor's own sites,
  140 from the sweeps in `0x250000`-`0x270000`, found it the one stepping a frame): by the frame's time (`0x261350`).
- The form at 60 again: together with 25 throughout (100-170 words apart, the counters).
- **A test play** (the map's Start menu: Quick Save, Quick Load, Test, Mission Settings, Save, Show Full Map, Edit
  Finish; Cross on the map: Edit Landscape, Unit, Character): Test plays the mission on the editor's map, the ninja
  beside the target (`build/metest.state` at 3800, "Mission Start"). Paired with the play script: the ninja within 2
  units of 25's path for 7 s, then 7-12 (as elsewhere); the words that part are the frame counters, the mist puffs'
  positions (`0x358200` from `0x343900`: respawned at random) and a sound's voice record written once (`0x2ef3cc`).
  Nothing new.
- **Save states keep the GS local memory now.** A state loaded into the window build drew the editor's menus blank:
  the states held no GS memory (the game sends most textures again each frame, so play came back after a frame), and
  the editor's menus send theirs once. The port's section `shino` (`installState`, `shino_audio.cpp`) now ends with
  the 4 MB of the GS translator's local memory (`gs::serializeMemory`, `shino_gs_state.cpp`, a section `gsmem`; after
  a load every page counts as written, so its decoded textures are decoded again). States saved before have nothing
  after the sound (`sectionLeft` 0) and load as before (`mission2`, `final1`, `hideout7`, `stone41g`, `h20`,
  `play5200` checked). A state saved since is 4 MB larger (`build/meedit2.state`, 42 MB) and its menus are drawn.
- **Placing** (Cross: Unit, Place, House 1: Cross sets, Circle turns, Square erases; `build/meplace.state` at 3140),
  paired with the `place` script: the cursor rests where it does at 25 after every move; within a long hold the repeats
  come a little more often at 60 (15 against 13 in 1.2 s, 10 against 8 in 0.8 s: where the console frames fall against
  the press), one or two cells ahead while moving.
- **The landscape** (Cross: Edit Landscape: Make Pillar, Make Mountain, Flatten, Make Cliff, Make Hill, Make a Trap,
  Ground Texture, Default Landscape; Make Pillar, Square Pillar: Cross lifts, Square lowers, 5 a repeat;
  `build/melift.state` at 3110), paired with the `lift` script (holds of 0.12-3 s, taps, moves): the altitude the same
  at every pair (6 to 101 and back) but the last, a 1.6 s hold lowering 18 steps at 25 and 19 at 60 (the press's
  place against the console frames, as above: at 60 the first console frame after a press can come a frame after
  it, at 25 always a whole frame).
- **The other landscape tools**: Make Mountain (Square, Triangular, Mountain Peak; lift and lower as the pillar):
  `build/memountain.state`, the `lift` script, the altitude as at 25 throughout but the long hold's last step (11 against
  6, as the pillar). Make Cliff (Square, Triangular: All at once, Gradually; `build/mecliff.state`): the script's
  presses change nothing without an area chosen, the pair together (170-275 words apart). Both take their height from
  the ground (L1 the eyedropper, which on a character picks the character): on the flat map nothing changes. Make Hill
  (`build/mehill.state`: Cross, Cross at the first corner, move, Cross at the last), paired with the `hill` script: the
  area's corners rest on the same cells at both rates after every move (a cell or two ahead within a hold, as the
  map's cursor). Make Cliff by a 5.5 m pillar (`build/mecliff2.state` at 3470: the pillar lifted, Make Cliff, R1 marks
  the pillar's cell and the next), paired with the `cliff` script: All at once (Cross) raises the marked cell to the
  pillar at the same game time (Land Memory 6476 to 6464 at both), Gradually (Circle, taps and holds to 3.2 s)
  changes nothing at either rate; the RAM 145-240 words apart throughout, as with nothing pressed.
- **Quick Save and Quick Load** (the Start menu's first two) at 60: each closes back to the map, no fault.
- **Characters** (Cross: Character: Place, Rotate, Patrol Settings; Place lists Player, Ichijo, Akame, Sadame, the
  generals, Swordsman ...): a swordsman put three cells from the ninja and a test play (`build/meguard.state` at 3900),
  Unseen off: his motions last as at 25 (`a` 0.40 / 0.38 s, `d7` 1.32 / 1.33, `ec` 1.04 / 1.04, `72` 1.10 / 1.09).
- **Saving a mission** (Start: Save, the card, New File, Yes): "Construction data saved." at 60, the file on the card
  (`BESCES-53931CT000`). Its Save Date was 2001/06/18 03:00:00 whatever the day: the engine's card library stamps
  files with its fixed date (`mc.date`, 2001-06-18 12:00, Japan time; the game shows GMT) and its `sceCdReadClock`
  answers the fixed date unless `cd.hostClock`, which nothing set. Now a window shown (or `SHINO_HOST_CLOCK=1`) sets
  `cd.hostClock` and each frame `mc.date` to the local time plus 9 hours (the game takes 9 off for its GMT): the save
  shows the player's time (2026/11/30 13:36:29 at 13:36:29). Hidden and headless runs keep the fixed date (the paired
  run at 25 identical).
Checked: at 25 the paired run identical; `mission2`, `kab_fight`, `final1`, `chief`, `hideout7`, `scroll2` 3,500 frames
each at 60, no fault.

**The Mission Settings keyboard** (2026-11-30). Mission Settings (the Start menu) edits the description with an
on-screen keyboard (`build/mesettings.state` at 3110, its keyboard open in `build/mekeys.state` at 3200), paired with
the `keys` script: a 1 s hold of Right put the cursor on D at 25 and on L at 60, and the text differed from then on.
Its repeat is its own (`0x3bfbf0`, a1 one direction of the keyboard's `+0x98`..`+0xe0`: +0 held, +2 fires, +4 frames,
+6 the threshold): each frame held it fires when the count is 0, counts +1, and at the threshold starts over with the
threshold lowered (15, then 7, then one less a time down to 1), all by frames. Its reader (`0x3c0e20`, the cursor)
acts only on frames that make up a console frame: at 60 the press's own fire was lost (a frame between) and the
repeats came 2.4 times as often. Fixed: at another rate, on a frame that makes up no console frame, the repeat
neither fires nor counts (sites at its count's load `0x3bfbf8`, read as not 0, and its `+1` at `0x3bfc0c`), so a press
fires on the next console frame. After it the keyboard pairs: D at both, the cursor and the text's width the same at
every pair once a move ends; what still differs is the frame timer, the field rate and a pool of 0x140-byte records
at `0xf6b000` (the same records in another order: they are taken as frames come).
Checked: at 25 the paired run identical; `mission2`, `kab_fight`, `final1`, `chief`, `hideout7`, `scroll2` 3,500 frames
each at 60, no fault.

**The Settings' other rows, and the vibration** (2026-11-30). Brightness opens a chart of grey bands for the TV's own
brightness ("lower the screen brightness so that everything under the red line can not be seen"): the game keeps no
value and its presses change nothing (the settings' bytes at `0x64fec6`: the three volumes, then the aspect).
Vibration: the game calls `scePadSetActDirect` (BozoEngine sends it to the controller's rumble). Its vibration
(`0x2f0460`, each frame for a pad's player: +0 on, +0x20 a script, +0x28 its step, +0x2c / +0x34 a step's frames
and ramp, +0x60 the motors) steps a small script each frame (`0x2f0a60`: 2 a level, 5 a ramp over frames, 6 a wait,
0xfe a loop, 0xff the end) and sends the motors: at 60 a pattern ran 2.4 times as fast (low health's 16-step thump
every 0.27 s against 0.64 s at 25; traced in BozoEngine's `setActDirect`, not kept). Fixed: at another rate, on a
frame that makes up no console frame, the update stops where it stops for a pad without vibration (a native site on
its `lbu` of +0 at `0x2f0510`, read as 0): the thump every 0.634 s at 60, a hit's swell (255, 233, 161, 88 ...) a
step each console frame, the motors held between.
Checked: at 25 the paired run identical; `mission2`, `kab_fight`, `final1`, `chief`, `hideout7`, `scroll2` 3,500 frames
each at 60, no fault.

**The title left alone at 60** (2026-11-30). A state at the title (`build/title.state`, frame 1000 of a boot with
`SHINO_SKIP_MOVIES=1`) loaded with VU1 empty ("program at 0 did not end"): in play the game sends its VU programs
each frame, the title once. Save states now hold VU1 (registers, data and code), VU0's code and both VIFs' registers
(`vif::serialize`, after the GS memory in the port's section; older states end before it). From it, left alone, the
title starts its attract movie after 43.7 s of game time at 25. At 60 it hung there instead (and so did a fresh boot
left on the title): the movie's sound feed (`0x325ce0`, from the player `0x327130`) polled `sceSdBlockTransStatus`
through SDRDRV millions of times with no vblank coming. BozoEngine's kernel put vblank n at n x the field's length,
from the start: after minutes of NTSC's fields (60), the movie's PAL field put the next one 4.85 billion cycles (16 s)
away. Fixed in BozoEngine (#178): each vblank a field after the one before, a change of length re-spacing the pending
one (a rate that never changes keeps the same vblanks). Now the movie starts at 44.15 s at 60 and plays, and the game
goes on after it. The engine moved to its master for it (its other changes since: GS colour arithmetic, opt-in;
native IOP threads' stacks; ReShade under the 2D; a work-free IOP clock, opt-in).
Checked on it: at 25 the paired run identical; `mission2`, `kab_fight`, `final1`, `chief`, `hideout7`, `scroll2`
3,500 frames each at 60, no fault; a fresh boot at 60 past the title's movie.
The attract loop then matches by game time: the movie 43.7 to 227.7 s at 25, 44.15 to 227.2 s at 60; the title
again, and the next movie at 305.8 s at 25, 305.75 s at 60.

**Letters, and speed at 60** (2026-11-30). The Hideout's letters (`build/hideout2.state`: Next, Letters, a letter)
show their text whole, not letter by letter; only the character's motion moves (by time). Speed at 60, 1,800 frames
from each state with its pad script, the load included: `kab_fight` 168, `final1` 177, `mission2` 104 frames a
second headless; uncapped in the window (`PS2X_FRAME_CAP=0`, an RTX 5070 Ti) 171, 176, 108: 60 holds with room.

## The port's pages in the pause menu (2026-11-29)

`runtime/shino_menu.cpp`: Video, Camera (since 2026-12-27), Cheats and Close Game inside the game, as the other ports have them (Dark Cloud's and
Onimusha's in their Options screens), reached from the pause menu's list (Continue, Check Mission, Controls, Settings,
Quit; Quit fails the mission, it does not close the program).

- **The list.** The pause menu is an object of the game's UI (`0x1e6e360` in the castle grounds' state): its row at
  +0x7a (the five rows linked by their up / down neighbours, 8 entries of 0x1c from +0x1c6b8: `0x2a4bf0` moves up,
  `0x2a4c50` down, `0x2a4cb0` runs the row's action through the table at `0x609dc0`). Its list's input (`0x2a0ef8`)
  loads the pad object's buttons pressed this frame (gp-0x6c9c, +0x18) and tests them against Up, Down, Cross and
  Triangle (the masks at gp-0x7eb8, -0x7eb4, -0x7ea8, -0x7ea4: the PS2's button bits). A native site on that load
  (`0x2a0f00`) hands the game its buttons unchanged while no page of the port's is open; R1 opens Video (L1 Close
  Game), and while a page is open the game gets none (its list does not move, Triangle does not close the pause).
  The site running is what says the list is on screen: at the flip without it, the port's page is closed.
- **The look.** Drawn at the flip over the frame (`renderer.drawOverlay`, in the frame's GS pixels, a 640 x 480 layout
  narrowed towards the centre at 16:9): a dark panel, the pages' names, the rows, the selected one over the game's
  red brush stroke. The font is the game's: TEX0 `0x2007980629443ac0` (1024 x 256, 4-bit), its glyphs in boxes outlined
  in blue (a red dot at each corner), rows 25 texels apart, proportional; box 0 the space, 1-63 ASCII 33-95, 64-93 'a'
  to '~', 95 the backquote. The brush is TEX0 `0x2007578521413a80` (256 x 16, grey, drawn red). Both are read from
  the GS memory as the game uploaded them: the game streams textures through those pages (the font is there while it
  draws text), so the last decode that parses as the font (or looks like the brush) is kept, under the port's own
  keys for the GPU copies. Nothing of the game's is copied into the port, nothing written to its memory, nothing
  added to save states.
- **The pages.** Video edits the window's settings as the Video tab does (`video::shared` / `post`: Apply saves
  `video.ini`); headless it says they are not available. Cheats switches the three cheats and runs the teleports and
  Complete the mission (`shino_cheats.h`). Close Game asks, then stops the host at the frame's end.
- **The title's main menu** (one item at a time under the logo: New Game, Mission Editor, ... Options) has them too,
  Video and Close Game (Cheats needs the ninja in play). Its input, `0x411240`, loads the pad object's buttons four
  times (`lw v1,off(v1)`: Up at `0x4112c4` and Down at `0x4112dc` from the repeating +0x1c, Cross at `0x4112f4` and
  Triangle at `0x41130c` from +0x18), and `0x411190` the pressed ones for Cross, Triangle or Start (`0x41119c`).
  Native sites on the five give the game its buttons unless a page is open; the first steers the pages and says the
  menu is on screen. The title draws no text with the font (its items are pictures) and the font sits elsewhere in GS
  memory there (TEX0 `0x2005480629442840`): the GS state notes the 1024 x 256 and 256 x 16 textures each frame's draws
  used (`gs::drawnTextures`), and the menu tries each new one at every flip, whatever is on screen, keeping the last
  that parses as the font (the boot's memory card screens draw with it before the title). The brush is not drawn
  before the first pause: a dark red bar stands in for it until then.

Checked on the title (a fresh boot, `SHINO_SKIP_MOVIES=1`, START at 1000): the hint under the item, Video and Close
Game, Down taken by the page (the game's item stays), Triangle back, the game's own Down moving its items after;
Close Game's Yes ending the run (frame 1150); the pause menu's pages as before; the 25 paired run identical.

Checked in the window from `build/play5200.state` by pad (25 and 60): the hint on the game's list, every page, a
render scale and widescreen applied and saved (the picture 16:9, the panel kept its shape), Infinite health switched,
Close Game ending the run at the frame its Yes was pressed; the 25 paired run (its pause included) identical in RAM
and the ninja's trace.
- **Pages that closed by themselves** (2026-12-31; seen on Linux without a graphics card). A page closed at the first flip
  without the list's button read since the last. When a picture is late, one or two flips come so (16 times in 1000 frames
  with the PC busy, all the time with 30 to 90 ms added to each picture). An open page now closes after more than 5 such
  flips in a row, the hint after more than one.

## Bodies in pieces: bone 0's leftovers (2026-12-02)

Two player reports on 0.1.1 (RecompLauncher; Ryzen 5000 and RTX 2060 / 3050 PCs): "the bodies break into pieces" up
close, "graphical glitches" on enemies and in executions. Their logs: no fault, but the skinned vertices that took
the clamped path (the unclamped chain not finite) were 1.4-2.0% of all, against 0.13% in our runs. Reproduced from
`build/play5200.state` with `build/scratch/a60/pad60.txt` at 60 (`SHINO_REAL_TIME=0`: the same frames each run): at
frame 6402 a guard's foot drawn as a streak across the floor and his body bent, natively; the VU's run
(`SHINO_NATIVE_OBJECTS=0`) draws him whole. The EE's RAM was the same in both (dumps at 6390 and 6402), so the port's
drawing, not the game. `SHINO_DUMP_VU1_AT=<frame>` (VU1 memory at each program start of a frame, in
`build/scratch/vu1dump/`) in both modes: from program 373, 112 batches whose positions differ, their inputs the same
but for "bone 0" (rows 696-699). Those rows follow the characters' output packets (430-695): the VU's packets run
into them, so on the console they hold the last packet's leftovers, finite, and the batches weight them 0. Natively
no packet is built in VU memory and they keep the VIF's last data, NaN patterns included (`fffffff9`); the blend's
`0 x NaN` made the whole row NaN, clamped to 0, and a vertex weighted 1 to another bone lost that row's lane (z -2.2
for the VU's -1.35). The VU reads exponent 255 as a number (anything times 0 is 0): the clamped path now clamps the
bones' rows as it loads them (`cl(ldq)`; the fast path, all finite, is unchanged). After it frame 6401's 594
programs leave every batch's positions as the VU's (0 of 112 differ) and frame 6403 is the VU's picture; six scenes at
60 (`mission2`, `kab_fight`, `final1`, `chief`, `hideout7`, `fly1`), 4,000-7,700 frames each, no fault.
`SHINO_TRACE_CLAMP=<n>` lists the frames with n clamped vertices or more, `SHINO_TRACE_CLAMP_ROWS=<n>` the first n's
inputs (weights, bones' rows).

## A player's report on 0.1.1: missing HUD, the frame rate (2026-12-02)

A RecompLauncher report ("Plays Great", RTX 5070 Ti) named "enemy health bars / alchemy tabs" missing and the F2 frame
rate locked at 60. Checked against PCSX2:
- **Enemy health bars: the game has none in a fight.** "The final enemy" from the day-100 card
  (`build/scratch/late/cardfile/latecard.ps2`, the `xf` presses plus L1 held from 2750 and Square every 25 frames to
  3060): locked on and fighting, PCSX2 shows the player's bar, the enemies' eye icons along the top and the compass,
  nothing over the enemies; the port's fights the same (at 60 and at 25 from `build/msn_start.state`, the Guard mission
  "Protect Kagekatsu Nikko" from `build/hideout8.state`). The game's data has a `MoldID_HpGauge` among the mission's 2D
  layouts (`Mission_Chip`): not seen drawn by either yet (a boss's or a charge's gauge?).
- **Alchemy: the same as PCSX2.** Equipment, Alchemy (Down, Cross; the help book opens on the first visit, Triangle
  closes it): the jar row, "Seeing Wind", the item list and its tab strip (Item, Med, Ing, Etc; the game's own strip
  draws "Med" and "Ing" clipped) alike, the hint alternating "End" / "R1 Change Window" every 6 s in both. Not checked:
  a jar holding compounds (the A-E values' row; the day-100 save's jars are empty).
- **The frame rate is a real gap.** F2's "Match the monitor, smoothed" needs the port's draws keyed for the renderer's
  in-between frames (`Renderer::setKey` / `setParts`, or `drawTracked` for screen-space triangles). This port keys
  none: the window presents at the monitor's rate one game frame late, every in-between frame the older frame as it was:
  60 a second seen, more input lag. The option should be left out here, or the native 3D path should key its objects.
  Done (below).

## Frames between the game's (2026-12-02)

F2's frame rate above 60 ("Match the monitor", or n a second) now draws frames between the game's: the renderer draws
the newer frame with each keyed object's matrix between its two frames' (`Renderer::setKey`, matched by kind; engine
`present_gl.cpp` `matchFrames`). The port keys its native 3D objects:
- **What an object is.** At each object's setup (a native renderer's program at pc 0: `native3d::objectStart`, called
  from `shino_vu1.cpp` for every program of a renderer drawn natively, made here or on the VU) a hash of its renderer, its
  flags (1023.x), its batch size and its first six vertices as they come in (positions, UVs, normals, a character's
  bone weights; not the colours: lit or fading). A character's come in in the bind pose, so the kind holds frame to
  frame. `gs::nativeObject(kind)`: the key is the kind and how many of it the frame drew before; the GS layer keeps it
  with each native batch (batches of two objects no longer merge) and sets it before `drawRange` at the flip. Other
  renderers (the menus' text, the radar's needle, set `0x59d290`) key nothing: drawn as the newer frame has them, as is
  the 2D (the particles too until 2026-12-30, below).
- **The matrices.** The main renderer's scenery comes in world space with the camera's matrix alone (1008-1011, the same
  for all of it); a character's matrix is the camera's times its own place (its facing and pose in the bones). Whole
  matrices are lerped (no camera / object parts). The renderer tells a teleport and a camera cut by how far each matrix's
  origin moves on the screen: the scenery's origin is the world's, anywhere about (or far off) the screen, and a small
  turn of the camera made every frame of a fight a "cut" (0 of 507 batches drawn between). So while interpolating, each
  object's vertices are drawn from its first batch's centre (all its batches the same offset: the renderer gives an
  object's later batches its first's matrix): its origin then its own place. At the game's rate (frame rate 0) nothing
  is keyed or moved: the batches and the picture are as before.
- **Alike objects' centres** (2026-12-21, issue #23). The centres were kept by key (the kind's n-th): two alike objects
  drawn the other way round the next frame (two guards, the crates) swapped keys and so centres, and the renderer,
  pairing each with itself by place, drew it between two matrices offset by different centres: a guard's arms and
  sleeve swung off his body for one or two presents after each game frame, back in place by the next (captured at 240
  frames a second, `PS2X_CAPTURE_SEQUENCE`, in a fight past the bridge from `play5200.state`). An object now takes the
  nearest centre of its kind within its own size (half its first batch's box diagonal), the older frame's or one
  taken already this frame: alike objects in their own space share one, so a swap moves nothing, and alike scenery
  placed apart in the world keeps its own. Measured with a scratch log in the renderer's matching (the newer object's
  centre under the older frame's matrix against the older object's own): alike pairs off by over 40 pixels 102 to 26
  over the same fight (the rest the guards' own quick moves); its presents in sequence clean.
- **Checked** (hidden window runs, `PS2X_FRAME_RATE=120`, which a hidden run now takes, and
  `PS2X_CAPTURE_SEQUENCE`/`_AT`: consecutive presents with the renderer's report): a fight from `build/msn_start.state`,
  494-620 of 508-620 keyed batches drawn between, the picture whole (camera, characters, blood decals together); the
  last mission's opening cutscene (it plays at 25 game frames a second: 4.8 presents a frame), its cuts drawn as the new
  shot (0 of 91, 0 of 390 between across them) and smooth again the next frame; the Hideout's menus (the 3D and the
  signboards between, the 2D as is). What stays at the game's rate: the characters' poses (their bones; their place and
  facing move between; drawn between too since 2026-12-29, below), the particles (until 2026-12-30, below), and the HUD. F3's large number counts the game's frames (60 in play), its
  second line the presents. A frame between adds a game frame (17 ms) of input lag.
- **Fixed 2026-12-07: twitching.** A player (0.1.6, 120 a second, an RTX 3050 laptop) saw the trees, the buildings and
  the ground twitch, and the ninja's arm: each object's centre was taken anew each frame from its first batch. A
  character's vertices come posed (the bones applied) and the scenery's first batch changes as the camera turns (what
  is drawn of it), so the centre moved, and the frames between drew the object shifted back toward the older frame's
  centre (by 1 - alpha of the move): back and forth at the game's rate. Each key's centre is now kept from frame to
  frame (`g_centres`): the same point of the object in both frames, so its matrix between them is the object's own
  (the pose itself still steps at the game's rate). Checked from `build/play5200.state` at `PS2X_FRAME_RATE=120`, 840
  consecutive presents (`PS2X_CAPTURE_SEQUENCE`), against the 0.1.6 build on the same game frames: standing, the
  ninja went back on itself 11 times in 782 presents, now never; walking and turning, the scenery at the screen's
  left and right 28 and 36 times in about 100 moving presents, the ninja 6, now none. (A reversal: a present closer
  to the one two before than to the one before, by the changed pixels; `build/scratch/fps_rev2.py`.) At the game's
  rate nothing changes (no centre is taken).
- **Whole bodies** (2026-12-28, issue #23 again: "even worse" since 0.1.13). It replaces the objects' centres above
  (`g_centres` is gone). Engine 0.7.97 judges a jump by the batch's corners, no longer by its matrix's origin; the port's
  objects were each paired on their own, by place, against that: of a character's parts, or the scenery's, some were
  drawn between and others at the newer frame's place, or between two different objects. In a fight from
  `build/play5200.state` at 240 a second, 83% of the frames had a part over 2 pixels off its body (831 at worst): wall
  panels gone, bridge rails off their posts. Now `runtime/shino_between.*` pairs **bodies**: all that a frame draws with
  one matrix, bit for bit (a character with its limbs, a crate, the whole scenery). A body is the one of the frame
  before with the most kinds in common (half at least), then the nearest in the world (its origin taken back through the
  scenery's matrix), one to one; over 10 units away it is a new one. All its batches get one key, so one move. A
  camera cut (60% of six parts or more seen in both frames moved by over 7.5% of the width) gives every body a new key.
  Same fight: no part off its body in 1,683 frames, at 4:3 and at 21:9; the opening cutscene's cut to black goes from
  one shot to the other with no picture of both. The processor time at 240 a second is the same (16.5 to 17.7 s of it
  for the same 1,000 frames, before and now), and so are the draws' checksums and the RAM, at the game's rate and at 240.
- **The poses too** (2026-12-29, issue #51). A character's triangles come posed, so a body's matrix moved them all by one
  move and the pose itself stepped at the game's rate: his sword, turning in his hand, floated away from it between two of
  the game's frames. A posed object's triangles are now numbered (the body's key, the object's kind, which of the alike
  ones, the triangle's number in it) and handed to `Renderer::drawTracked`, which draws each corner between its two places.
  The ones not drawn (turned away, cut) are published in a batch that draws nothing (`gs::hiddenTriangles`): one that turns
  into view has a place to come from, else specks appeared beside a fast hand. In a fight at 240 a second every tracked
  triangle finds itself (12,058 of 12,058). It costs about a fifth of a core at 240 a second (25.4 s of processor time
  for 18 s played, 20 to 22 before), and nothing at the game's rate. `SHINO_BETWEEN_POSES=0`: as before. Not found: a
  sword thrown by the ninja turns about 25 times a second in the reporter's clip (a crate or a body thrown moves at every
  frame), and none of the states here has one to throw.

- **Particles between** (2026-12-30, issue #51). A brazier's flame, drawn at the newer frame's place while its basket
  moved between two, jumped aside of it at each game frame when the camera turned. A sprite program's particles
  (`spriteProgram`) in the world are now given to `gs::worldSprites` as centres and half sides in world space, under the
  camera's matrix: one object a frame, each corner with a number its particle keeps. `between::moreSprites` pairs a
  frame's particles with the last one's: they come oldest first, so the pairing keeps the order (the fewest left alone,
  then the least distance from where each one's last move takes it; 12 units at most). One without a pair is drawn at
  the newer frame's place. Colours and textures are the newer frame's. Only when frames are drawn between
  (`gs::drawsBetween`): at the game's rate the particles are drawn as before. `SHINO_BETWEEN_SPRITES=0` turns it off.
- **The camera from the objects** (2027-01-01, issues #13 and #23: "in challenge maps"). Bodies were placed in the world
  through the scenery's matrix, the scenery taken for the body with the most parts. In the challenge maps and the Mission
  Editor's the ground, the hedges and the fences are placed objects, each with its own matrix, and the body with the most
  parts was the ninja (92): everything was placed from him, so a turn of the camera moved the crates far enough to be
  new ones, drawn at the newer frame's place. Each lit object comes with the world to object matrix W that takes the
  lights into its space (VU1 976-979); its own matrix M times W is the camera's, the same for nearly every object of a
  frame (41 of 43, 72 of 73): `between::viewOf` takes the one most agree on. (The RAM's camera at the flip is a frame
  ahead already.) In the Hideout W holds something else for most: no camera is found, the bodies are paired in the
  view's space, and come out as before (its view does not move).
- **What comes into view** has no body before it, and was drawn at the newer frame's place while all about it was
  between: a jump at the picture's edges. Its place in the world is now told from the camera's matrix, and it is drawn
  there under the camera's key (`Part::entered`, `drawEntered`); a batch that draws nothing (`drawNothing`) gives its own
  key a matrix for the next frame to come from.
- **Checked** with a scratch measure: the pieces whose W stays the same from one frame to the next stand still, so half
  way between two frames they belong under half way between the two cameras. Over 130 save states, 330 frames each, the
  camera turning, 240 a second, 21:9: in the reporter's challenge 53 frames of 331 had pieces over a pixel off (71 at
  worst), in the camp 324 of 327; now none in any state (1.1 pixels at most, far corners rounded). The skies follow the
  camera and are left out of the count.

## Falling bodies and the EE's clock (2027-01-02)

Issue #62's other half: the game below 40 updates a second with explosives, scrolls and mines, or when enemies trip over
the dead, "perhaps the dust or the physics". Made to happen in throwaway builds:
- **The explosion's picture** (`0x1d35f0(*(gp-0x6c04), position, kind)`, what the scripts' `SetBomb`, `0x322190`, ends in), four
  every 20 frames beside the ninja in `kab_fight.state`: no cost to the PC's processor, nor to the graphics card (an RTX 5070
  Ti, 720p against 4K with 8 samples and 200% render scale: the same frames a second).
- **The bodies.** Every guard of `courtyard.state` put 12 up beside the ninja, 1 of life left: for as long as they lie
  about, a frame takes the PC 25 to 27 ms instead of 12 (this PC busy with other builds), and the game makes 84, then 67
  updates for 100 fields. It is the physics' joint solver (`0x1ebb30`, `0x1eadb8`, `0x1eb528`, under the world's step
  `0x227da0`): 100,000 to 290,000 VU0 programs a frame, and the EE code between them 1.4 million cycles at the median, 3.9 at
  the most, of the 4.9 of a field at 60. So the emulated clock ran out, on any PC.

The clock now goes back, at each VU0 program, to where the program before left it (`physicsTime`, `runtime/shino_vu1.cpp`),
when only plain code ran between: under 2,000 cycles, and the clock's limit the same (an event, a switch, a service that
plans one moves it). 900 fields after the fall: 100 updates for 100 in the courtyard; `play5200` 89 before, 98; `mission2` and
`mission4` never fell short. `SHINO_PHYSICS_TIME=1`: charged as before.

## A hint box's cost (2027-01-02)

Issue #62: an almost empty scene slow while a hint box is open, and at once faster when it is closed. In the reporter's state
(a roof, the box open) a frame took 12.8 ms uncapped in 16:9 and 17 in 48:9 (a 7800X3D, other programs running). Sampled with
whole call stacks, a fifth of it was under `0x18c970`, a font's height on the screen: the text's layout (`0x18b040`) asks it
twice for each character, every frame, some 1,200 times, and each time the game pushes an identity on its 2D stack
(`0x4c2220`, `0x4c15c0`), works the 2D transform out (`0x4c1730`, `0x4c2400`: matrix products, an inverse) and pops it. In play
too some states ask it over a thousand times a frame.

The height comes from the font's size, the 2D camera (its projection, its window, two matrices) and the identity: with all of
them as they were, `fontHeightKnown` (`runtime/shino_port.cpp`) gives the height found then, by the function's own branch for no
font, and writes the matrices the work leaves (`0x67aad0` to `0x67ab90`). Their fourth columns are not compared: `0x431160`'s
products leave there what VU0's registers held. `SHINO_FONT_HEIGHT=2` works every height out and compares it: over 58 states,
900 frames each with menus opened, the heights were always the same. The box's frame: 18 to 23% less in 16:9 and 21:9, 13% in
48:9. `SHINO_FONT_HEIGHT=0`: always worked out.

(The spikes of 120 to 140 million cycles a frame measured in `kab_fight.state` on 2027-01-01 were the other programs on the
machine: alone, the dearest frame is about 80.)

## The characters' soft edges (2027-01-01)

Issue #69: light lines in the ninja's hair, a dark rim around a fringe that hangs before the blade. The same on the GS path
(`SHINO_NATIVE_3D=0`): it is the game's. The hair, the fringes, the cords (and the leaves, drawn by the same code) have
textures with soft edges, drawn in the order of the model's parts with TEST 0x5140b: alpha 0x40 (half) and over passes and
writes its depth, under it the colour alone (FB_ONLY). A pixel between half and opaque so hides what is behind it and drawn
after it, another lock, the blade, and shows through it what was drawn before, the ground.

`softEdges` (`shino_gs_state.cpp`) changes it for a character's textures with both soft and opaque texels (one that fades
as a whole is left alone): in its turn only its pixels from 0x78 on are drawn; then, the character's other parts drawn
(`softLast`, at the flip), the fainter ones are blended over, and after all of those the depth is written from 0x40 on,
without colour, so that the soft edges don't hide one another.
It waits through the characters' draws and any solid one (the sword, a rigid object, is drawn between the cords and the
coat behind them), and comes before the next that may be seen through (a shadow, mist, the HUD), once the last character
is drawn: a small see-through object of the scene comes between the ninja's own parts, and taken for the next it left the
light lines along his cords.
Two simpler ways were worse: raising the threshold alone let the parts drawn after cover the soft edges (thin cords), and
not writing their depth at the end let the hills drawn after the trees cover their leaves. `SHINO_SOFT_EDGES=0`: as the
game has it.

## Time kept when frames are slow (2026-12-30)

Issue #62: at 48:9 the port drew 43-54 frames a second, and the game ran as slow as it drew: its clock counts the fields
of the EE's clock, a frame ended in one, and the frame was held for that field whatever the PC had needed. The sound,
made on the same clock, ran dry (313 underruns a minute).

- **The PC's time against the game's** (`shino_main.cpp`, `onFrame`). Each frame's time on the PC against the EE cycles it
  spanned goes through the engine's `HostClock`; what the game is behind is charged to the EE's clock in the game's own
  wait for its frame timer (site `0x443728`, any pass of the wait), so the next frame spans two fields and steps the game
  further, as the console's slow frames do. A quarter of a second and more (a load, a pause) is not made up. Time lived
  while a charge is still owed is kept for the next one: dropped, the clock came to 54-57 of 60.
- **A frame ended with the next one.** In a fight the game sometimes ends two frames at the same EE time (one that was
  late, then the one ready behind it). The second spans no field; counted as one, the game's clock stayed at 52-54 of 60
  with nothing seen as behind. The exact cycles are counted now, not whole fields.
- **Measured** (window, 3440x1440, unlimited): 48:9, 48-51 frames a second and the game's clock at 59.8-59.9 fields a
  second (0.1.18: the same as its frames); a fight, 52-59 and 59.7-60.3 (0.1.18: 52-54 and 52-54). 60 frames held: as
  before. A minute's sound at 48:9: 10 underruns against 313. `SHINO_KEEP_TIME=0` turns it off; `SHINO_TRACE_PACE=1`
  logs each frame.
- Also `leftBehind` (the HUD's regrouping), 7 % of the game thread in very wide pictures, tests boxes before pieces: 0.7 %.

## Linux (2026-12-03)

TMB_Recomp's Linux port (its #128, from SoulCaliburIII_Recomp's), taken over piece by piece: the launcher's platform
layer (`launcher/src/platform_linux.cpp`), `shino_build.py`'s prerequisites check and Linux kit, the updater's
`.tar.gz`, `make_release.py --linux`, the workflow's Linux job (Ubuntu 22.04, for an old glibc), RecompLauncher's
`kit/python3` and `game/shinobido`, the tests. The game itself needed no change: the runtime was already guarded
(`_WIN32` in two files only), and the engine builds on Linux (its CI).

Checked in Docker (the `tmb-linux:24.04` image: Ubuntu 24.04, GCC 13, the system's FFmpeg 6.1, Xvfb):
- the game built from the disc by `shino_build.py` in 15 minutes; the movies play (the system's FFmpeg);
- from `build/play5200.state`, 1,000 frames: the draw checksums (`SHINO_CHECKSUM_EVERY=50`, the GS translator's and the
  native batches') equal the Windows build's at every check, and the EE's RAM (`SHINO_DUMP_RAM_AT`) is the same at
  frames 5300, 5700 and 6200;
- the picture on the GPU: Mesa's D3D12 driver on this PC's RTX 5070 Ti, in the container (`--device /dev/dxg`,
  `/usr/lib/wsl` mounted, `GALLIUM_DRIVER=d3d12`), draws frame 5800 as the Windows build does, at about 125 game
  frames a second uncapped.
- Mesa's software rasterizer (llvmpipe, and Zink on lavapipe) leaves a wedge of the floor out at the bottom right of
  that frame: floor triangles that cross behind the camera (w < 0; their depth for those vertices wraps as the GS's
  does), clipped differently there. Not seen on the GPU; a software-only quirk, left as is. (2026-12-29: such triangles
  were cut wrongly at the near plane, fixed for issue #24, `docs/NATIVE_3D.md`; it may have been this. Not tried again.)
- the release archive (`make_release.py --linux`, 23.6 MB): audited, unpacked into a path with spaces and accents, the
  launcher's self-check passes (it needs only libc and libm); its self-test (`--selftest <iso>`, Xvfb, llvmpipe)
  prepared the game from the disc in 14:53, went through every screen (the update check through the system's libcurl
  included), played 40 s and closed it: exit 0, no crash report. The launcher builds on Ubuntu 22.04's GCC 11 too
  (the workflow's Linux job).

Not checked yet: the Update button from one Linux release to the next (there is none before the first; the updater's
`.tar.gz` path is in the tests), RecompLauncher's own run of the Linux archive, and a real Linux desktop (Wayland,
the desktop portal's file dialog, a gamepad, sound).

A native WSL build (Ubuntu 26.04, GCC 15) stopped at `ranlib` reading a large object on `/mnt/d` ("Cannot allocate
memory": WSL's shared folders map large files badly); WSL's own disk is on C:, so it was not retried there.

## Fast code (2026-12-28)

The game's code is made by `bozo-fastcode` (BozoEngine's `docs/fast-code.md`): each statement's piece, compiled once, its
operands filled in. The compiler still makes the 400 functions of `recomp/shino_busy.txt`. Processor time of the build
on Windows (GCC 16, 4 jobs, a busy PC):

| | the game's code | the whole build |
| --- | --- | --- |
| the compiler alone (before, or `-DBOZO_FAST_CODE=OFF`) | 2,420 s | about 4,800 s |
| pieces, and the list by the compiler | 233 s | about 2,600 s |
| pieces alone | 14 s | about 2,400 s |

No statement is refused. What is left is the engine, the port and the VU1 programs.

**The list is needed.** The game's code is 17 to 67% of the game thread's work, by the scene. Processor time a frame (900
frames, median of 5 runs, the builds alternated) against the compiler alone:

| scene (`build/*.state`) | compiler | pieces alone | with the list |
| --- | --- | --- | --- |
| w4 | 2.15 ms | +31% | +2% |
| play5200 | 8.91 ms | +35% | -4% |
| stone41 | 9.13 ms | +33% | +5% |
| r94 (the fight) | 9.24 ms | +25% | -3% |
| w6 | 4.08 ms | +24% | 0% |
| courtyard | 11.42 ms | +31% | -5% |
| final_eve | 10.76 ms | +33% | +6% |

The runs of one build spread by 10 to 30%, so a few percent either way would not show.

**The list** is the 400 most sampled functions over 400 frames of each of 115 states, from the first mission to the last:
95% of the time in the game's code. Made with `PS2X_PROFILE=<from>:<to>:<file>` on a build with `-DBOZO_FAST_CODE=OFF`
(`body_0x...` is a function), each scene weighing the same. They are one file for the compiler: 1.8 GB of memory at most, less
than a VU1 file's 2.1 GB.

**Checked:** the EE's RAM 50 frames after each of 115 states is the compiler's, with the list and without; the same for 8
states on Linux (GCC 15, headless); `shino_build.py` with the release's kit in a folder with a space and an accent (its game
played 6 states, the same RAM).

**Through the launcher** (0.1.14's trial packages, 4 jobs): on Windows 0.1.13 prepared in 19:33 (3,935 s of processor time
for the whole run), then updated by the Update button and built again in 13:38 (2,347 s); on Linux (Ubuntu 24.04, GCC 13,
Xvfb) a new install in 19:25. The game played 40 s and closed with exit code 0 after both installs; after the update it ran
the test's 30 s, then the test ended it, and it gives the same RAM in 6 states.

## The camera's options (2026-12-27)

Issues #27 (a fine field of view), #28 (the camera's turning and tilting switched off), #22 (the HUD's shape) and #42
(the blur). The
options are `runtime/shino_camera.*` (the user folder's `camera.ini`), read by native sites in `shino_port.cpp`.

**Field of view.** Every main camera, whatever its mode, hands its two tangents to its view in one place (`0x10b1d0`:
+0x10c, +0x110; 0.5 in a mission, 0.2879 in the Hideout, a cutscene's by shot), so one site scales them all, before the
widescreen's widening: the game projects and culls for the result itself, and the HUD and the menus, drawn through
another view, do not move. Which option applies: a cutscene fixes the frame timer's step (its +0x40, "In-engine
cutscenes at 60"), the Hideout's scene is at gp-0x6cbc (0 in a mission).

**What turns the camera.** The modes that turn with the ninja (`0x137a40` on the ground, `0x139520` and `0x13a530`
climbing, `0x13b310` locked on to an enemy) count the seconds since the right stick last moved the camera (+0x40). Up to 0.5 s
(2 s climbing) they keep the camera's heading, turned by the stick; past it they turn it towards his velocity (+0x310)
or his facing. Switched off, that time reads 0 where it is tested: the state the game is in while the player steers.
R1 still brings the camera behind him (the flag 0x10000000 of +0xc0).

The game takes the heading it keeps from the camera's matrix, which looks from the eye as it eases after him: run across,
the ninja pulls it round slowly. The port keeps the heading itself then (the one the stick last left, given up when over
45 degrees from where the camera looks: a teleport, a wall). While the stick turns the view, the game sets the eye at
once, else it eases it (`0x1367c0`): the eye trailed him, 12 to 14 degrees off the heading kept as he ran, and a touch
of the stick put the view back in one frame (up to 18.7 degrees; issue #28, 2026-12-28). So the kept heading is given
only when the stick is still, and the eased eye is moved round the point looked at towards that heading
(`camera::steadyEye`, at `0x1382c4` and `0x13ba2c`): the view changes by half a degree at most as he starts, stops, or
the stick moves.

That left the other half (issue #28, 2026-12-29). Running straight away from the camera or towards it, the eye trails in
distance, and as the camera looks down on him, in tilt: a touch of the stick, up or down as well, set it at its place in one
frame (3.7 units and 2 degrees from low down, 6.2 degrees from above). Now the direction is the player's whether the stick
moves or not, and only the distance eases, in both cases from the frame before's (`camera::easedDistance`, by the game's
own rate; at `0x1383c0` and `0x13bac8` while the stick moves it): the same flicks change the pace of the view by the stick's
own 0.4 degrees and 0.1 units. The camera pulled in by a wall is the game's, as before. `SHINO_TRACE_CAMERA=1` logs the eye
and the point it looks at each frame.

**Locked on to an enemy.** `0x13b310` is that mode (its target the character's +0x3e0, with +0x3e4 & 0x10); 0.1.13 took it
for the one along an edge, and the two options switched the enemy's framing off. It has its own option since
(`camera::locks()`, on by default).

**Split further** (issue #28, 2026-12-29). Three more switches, on by default, for what the first ones held together or did
not reach: `close` (the camera moving off again when it stands right against him, `0x137300` / `0x13a4ac`; an old
`camera.ini` with following off has it off too), `ledge` (looking down as he hangs from an edge, `0x139ee0`, `0x13a230`,
`0x13a284`) and `kill` (a killing blow's own camera ends with the slope's pitch it had, eased away over about a second:
seen after a kill from above while locked on; off, `0x13d014` puts the ground's back at once).
`SHINO_CAMERA_CLOSE=0`, `SHINO_CAMERA_LEDGE=0`, `SHINO_CAMERA_KILL=0` for tests.

**Walls** (issue #24, 2026-12-29). The game casts one ray from the ninja to the camera (`0x1388e0`), then sweeps a ball of
1.25 along it. The castle's stone walls have cracks up to 0.7 of a unit wide where two of their pieces meet: a ray through
one hits nothing, and the camera goes into the wall and stays (on the console too). A ray that hits nothing is tried again
beside itself; a hit on both sides, about as far, is the wall (`crackInWall`, `0x1389a8`; `SHINO_CAMERA_CRACKS=0`). And now
and then, at a slant, the ball misses and leaves the eye almost on the stone: it is drawn back to the distance the game
means (`keepOffWall`, `0x138f88`).

**What tilts it.** Two things, both switched off together. The ground's slope (the normal at the character's +0x450
+0x570, against the camera's way forward) becomes a pitch of its own (+0x54, up to 45 degrees), at 45 degrees a second
on the ground and 540 locked on to an enemy (`0x13b310`). And 0.5 s after the stick, while he runs,
the player's pitch (+0x4c) is held within 10 to 20 degrees (`0x13e440`). Off, the ground reads as too steep to follow
(the game's own test) and the slope's pitch is given back at 45 degrees a second.

The modes that look at a target (`0x13aa90`, `0x13bb20`, `0x13c100`) are left as they are.

**The blur** (2026-12-28, issue #42). The game has two, neither by depth, each a fan over the whole screen, blended by
its alpha (ALPHA `0x44`) with the colour neutral: in the Hideout, the frame drawn over itself twice, 2 pixels one way and
2 the other (alpha 0x14 of 0x80); in a cutscene, the frame before over the new one (0x32): a trail. 119 save states run on
for 20 s each show the first in every Hideout scene (its story scenes too) and none in a mission. `wholeScreenBlur`
(`shino_gs_state.cpp`) leaves them out when the option for where the game is (`camera::scene`) is off: the picture is as
bright (means within 0.4) and sharper, and the RAM the same.

**The HUD's shape.** `gs::hudSpan` is the part of the picture's width its edges are at: any shape's aspect over the
picture's. In a 4:3 one the pieces keep their places in the middle, and the radar's shift is 0. For tests:
`SHINO_WIDESCREEN_HUD=4:3` ... `32:9`, `SHINO_FOV`, `SHINO_FOV_HIDEOUT`, `SHINO_FOV_CUTSCENES` (percent),
`SHINO_CAMERA_FOLLOW=0`, `SHINO_CAMERA_TILT=0`, `SHINO_CAMERA_LOCK=0`, `SHINO_BLUR=0`, `SHINO_BLUR_CUTSCENES=0`.

- **The lock-on let go** (2026-12-30, issue #24). Locked on, the game tilts the view by a slope (+0x54) beside the player's
  own pitch (+0x4c); with the tilting off, letting go dropped the slope and left a pitch turned to the ground. The slope
  now goes into the player's pitch at the release (`camera::lockLetGo`) and comes back out at the next lock-on
  (`lockTilts`), so the view stays and nothing builds up over several locks. With the tilting on nothing of it runs.

## Playing as another character (2026-12-30)
Issue #29. The game has it, hidden: "Goh Model Change" (text next to its list of 33 names; the list at `0x532ba0`: 33 rows
of 3 shorts, the character's number, its bit in the save's unlocked ones at `0x64fee3`, its name's), opened in the Hideout by
`0x24e940` with L2 + R2 once the save's byte `0x64fed7` is set, for Goh only. It stores the number at `0x62a006`, the
player's **looks** (-1: his own; 355, 356 his other clothes and 357 Kinu's come from buttons held as well, `0x2524e0`), and
the save keeps it. "Play as" (`runtime/shino_play_as.cpp`) offers the same list, everything unlocked, for Goh and Kinu, in
the window's Cheats tab and the pause menu's page; it is kept in `play_as.ini` and never written to the game's save.

**The way in.** A mission's characters are a list (mission object +0x88: count +8, entries +0xc; an entry: kind +0, type +4,
flags +0xc, 0x10 "the author fixed the character", which the Mission Editor sets). For the player's (kind 0, type 0) the
models and motions (`0x14e110`), the wait for them (`0x14d6b0`, `0x14d830`), the sounds (`0x14e260`) and the object
(`0x14e360`) each work out who he is: type 2 when the save's `0x629ffc` says Kinu, looks from `0x62a006`, then both
replaced by what `0x2f80a0` answers (two missions: 1 the bear, 337). The port's native sites give the choice's looks there,
and to the guards (`0x31adb0`: with another's looks he is not known for Goh, the game's own disguise) and their minds'
data (`0x369850`); the choice is taken when a mission asks for its characters (`0x14dca0`) and held until the next.

**Their own moves.** A character's motions are two rows of `chara/act2mtn.bin` (518 shorts: 518, then one motion an action, -1
none; the pointer at the character manager +0x830, the row in his record of `chara/chdata.bin`, 252 bytes each). Goh and
Kinu have 287 of the 517 actions, the ninja bosses 130 to 170, the lords and the guards 70 to 110, the princess 71, the cat 29.
For Kinu (and the bear, 1) `0x2f80a0` is answered: the game plays them altogether. For the others the motions they have are
laid over the player's two rows in memory, so what they lack is still his; the rows are put back at the next mission. A
save state holds the choice in play and both rows ("playas" at the end of the port's section; older states have none).

**The hang it met.** Goh's motions are in memory since the Hideout; Kinu's 300 fill the 40 places of the file queue, and the
main thread spins for one (`0x1be940`) while the file thread sleeps 5 ms at a time between its looks at the drive
(`0x162e80`, a timer alarm on the host's clock). Two things went wrong: the spin's own clock ran ahead, 600 fields without a
frame in two seconds; and the engine read the host's clock twice for an alarm not yet due, so one that came due in between
was set centuries ahead (BozoEngine PR #446: 3 loads of 8 never ended). In the port that wait now rests half a millisecond a
pass, its clock the real one.
A third thing: the game wakes the file thread when the queue's length was 0 at its look before the file is copied in
(`0x1be974`). The thread ending its last file in between slept over a queue that then filled (3 loads of 35 of Kinu's at 60:
length 40, the thread on its semaphore). On the PS2 the interrupts are off for the copy, and only a few instructions are
open to it; the engine switched threads with them off too. The site at
`0x1bea9c`, where the length grows, decides by the length it finds.

With that, 3 loads of 120 still crashed: the file thread closed its archive (`0x245260`) through an object that held a
motion's data by then. The engine's option `holdInterruptsOff` (BozoEngine 0.7.121, PR #449; `shino_main.cpp` sets
it) keeps the other threads out of the game's di ... ei, as the PS2 does: 0 of 180. Which list was
corrupted was not traced. **With an engine before those two fixes "their own moves" can still stop a load**, about 1 in 4.

All 42 models were played in the editor's test mission (`SHINO_PLAY_AS=<number>[:moves]` for runs): 340, one of Kinu's, stops the
game, 323 is an oxcart; neither is in the game's list.

## The ring of characters (2026-12-30)

The Character page of the port's pages (`runtime/shino_menu.cpp`; the pause menu and the title, or Cross on the Cheats page's
"Play as"): the 32 characters of "Play as" and Goh on a ring that turns, in 3D, each in his idle motion. Nothing of it goes
through the PS2's memory, which could not hold them: `runtime/shino_models.cpp` reads their models, textures and motions from
the player's own disc image (a thread; all 33 in about 25 ms from a warm disk), `runtime/shino_ring.cpp` poses them on the CPU
and draws them into the game's frame after its own draws, over a picture that covers them and their depth. They are let go ten
seconds after the page closes. `SHINO_TRACE_RING=1` prints the loading's time.

- **VOLUME.DAT.** Big-endian: 0xFADEBABE, the files' number (6089) twice, their data's start (0x24000), the size; then 24
  bytes a file in the order of their names' hashes: the hash, the place and the size (from 0x24000), a flag, the name's place
  and length. The hash: `h = h * 19 + c` over the path in capitals with backslashes, from 0.
- **Who.** `chara/chdata.bin`, 252 bytes a character: short 0 the body's model, 1 his row of motions, 2 and 3 his head (the
  second the finer one, Taraba has only the first); numbers in the name lists `model/mdlfile.bin` and `motion/mtnfile.bin` (a
  count, the names' places, the names). A row of `chara/act2mtn.bin` is 518 shorts: action 1 is the idle motion.
- **Models (.rws).** RenderWare 3.7 for the PS2: a texture dictionary, then a clump. A skinned mesh is native data (0x510):
  per material a DMA chain whose REF tags give the weights, then batches of VIF arrays, a strip each: 0 positions, 1 texture
  coordinates, 2 colours (black: they are lit), 3 normals, 4 four weights, floats whose ten low bits are the bone's number + 1
  by 4. A 4- or 8-bit texture is uploaded as a 16- or 32-bit one a quarter of its size: read back as the GS would (its
  swizzle). The head is a clump of its own, modelled where the body's neck (node 10) is: it takes that bone's matrix.
- **Motions (.nmt).** The length in seconds at +4, the table's place at +0x24 (0x30). The table: the bones' number (21) at +6,
  then from +12 the tracks' places from the table: the way he goes, a turn, the hips' place, then one a bone for the skeleton's
  nodes 0 to 20 (the others, skirts and hair, stay as modelled: the game moves them by physics). A track: its keys' number at
  +2, then 16 bytes a key from +8: four shorts, a quaternion by 4096, and the frame it is at (60 a second) at +8; a place's
  three shorts have it at +6, 4096 being the height of the model's hips standing.
- **The brush.** The pages' red stroke had become a plain bar: the texture was recognised by an alpha over 100, and it is 0x58
  at its strongest. Its stroke lies in the left 5/8 of the 256 texels.

Checked hidden: all 33 at the front; Kinu, Akame and the merchant against the same in play (not mirrored, their heads as the
game holds them); 4:3 to 48:9, 25 and 60, the picture at 240; the title from a fresh boot; the game's RAM identical with the
ring turned, with the Video page open instead and with 0.1.17's build.

## Texture packs made for PCSX2 (2026-12-31)

Issue #18. PCSX2 names a texture by hashes of what the GS holds, not of the
picture: the XXH3-64 of its blocks (or of its texels, when it is smaller than a block or its format leaves bits of the memory
to others), the XXH3-64 of the palette's colours, TEX0's PSM, TW, TH and TEXA for 16 and 24 bits. BozoEngine's
`bozo/render/pcsx2_names.h` has the names, `pcsx2Name` (`shino_gs_state.cpp`) fills one at each decode and sets
`Texture::pcsx2`, and the engine finds a pack's file by it. The dump's `index.tsv` has it too.
- **Against PCSX2 2.8.2's own dump** (a portable copy of its own on a hidden desktop, `DumpReplaceableTextures`, the title,
  the menus and the Hideout from a card): 216 textures, all PSMT4 and PSMT8, none a region's or with mip levels. The port
  drew 102 of them in its runs: the same 102 names and the same 102 pictures, alpha included; no picture was there under
  another name.
- **Drawn from a pack**: that dump made 4 times larger with red and blue swapped, in PCSX2's folders, as PNG, BC7 with and
  without mip levels, DXT5 and 32-bit DDS, a third with older versions' names (bit 14 set): the Hideout's 97 all loaded, all
  drawn. At first the decoded ones showed only up close: the engine drew the game's own picture at the texture's own size.
  A PCSX2 pack's levels are now all its own.
- **Without a pack**, on BozoEngine 0.7.126: seven players' states played for 800 frames (a hint box closed first: a state
  opened on one stands still and proves nothing), 56 pictures, each the same pixel for pixel as one of 0.1.19's, at most a
  frame away (0.1.19 against itself does as much); the same speed within the runs' spread.
- A hidden run takes `PS2X_TEXTURE_PACK=<folder>`.

## Next

- Speed: the castle's load takes about 15.5 ms of CPU a frame (40 ms at 25 frames a second). The compiled VU1 code is
  the largest part (about 1.5 ns a pair: the arithmetic and its clamping). Then the primitives' assembly
  (`packedFast`, about 6%). In the busiest play scenes the recompiled EE code ("other" in `SHINO_PROFILE`) is now the
  largest bucket. VU0 is compiled and the movies are no longer decode-bound (2026-11-26). The busiest fight replayed
  holds 52 game frames a second uncapped or more, and takes a quarter less CPU since (VU0's registers in place, MMI in
  SSE2: "A busy fight, measured"). Next there: the compiled VU1 code (35%).
- 3D: native draws at the game's model functions (the bring-up path draws the GS packets).
- Sound: listened to through the boot, the intro, the story's movies, the castle's cutscene and play (2026-11-27, about
  4 minutes in the window, 8,683 frames at 25 a second): nothing heard wrong.

## PAL pacing

The game resets the GS with video mode 0 (`sceGsResetGraph`): the console's own standard. A PAL console's is PAL, so
the port sets BozoEngine's `palConsole` (fields at 50 Hz for mode 0, as for mode 3).

The game flips every second field: its vblank handler `0x442fb0` counts vblanks up to a minimum of 2 (`gp-0x6850`)
before it flips, at the title and in play alike (`SHINO_TRACE_VBLANK=<flip>` prints the count). On the console it runs
at 25 frames a second; a host frame (one flip) spans two fields of the game's time (11.8M EE cycles). The window used to
hold the game to 50 frames a second, which ran it at twice its speed wherever the port kept up (the boot, the menus).
It now holds each frame to the fields it spanned (`runtime/shino_main.cpp`, the cap 50 / fields: 25 in this game);
`PS2X_FRAME_CAP` overrides it.

### 50 and 60 frames a second (2026-11-27)

The game's logic follows its own frame timer, not the frame count: its struct (pointer at `gp-0x6cec`, 0x1079df0 in
play) holds +0 the vblanks a second (50.0, hard-coded by its constructor `0x133df0`), +4 a vblank's seconds (1/+0),
+8 the frame's step in seconds, +0xc the frames a second, +0x1c the vblank clock (`gp-0x6ce8`, a second vblank
handler `0x133dd0` adds 1 a field), +0x20-0x3c the last 8 frames' vblanks and +0x44 the largest step (0.06). Each
frame `0x134010` averages the 8 and multiplies by +4. Measured:
- `SHINO_FRAME_VBLANKS=1` (the frame's minimum forced to 1: a flip every field, 50 a second): the ninja's walk
  1.35 units a frame becomes 0.67, the same distance in the same time; the game keeps up within the field.
- `SHINO_60FPS=1` (then experimental; the default since): fields at NTSC's rate (`palConsole` off; a save state's rate set again), a flip every
  field, the timer's +0 / +4 written as 60 and 1/60 when its constructor has set 50, frames held to 60 a second.
  The walk 0.563 a frame (1.348 x 25/60 expected); after 10 s of game time the ten guards of the frame-5200 state
  within 5 units of where they are at 25 (patrols, AI on the timer); 60.0 frames a second in the window in play.
To check before it is a setting: what may count frames (menus, the HUD, effects, the in-engine cutscenes), the other
hard-coded 0.02s (`0x174910`, ...), the movies (PAL mode 3: 50 Hz while they play), the sound, and the busiest scenes
(the fight's day: 54 to 60 in the window).

**Gravity at 60 (2026-11-27).** `SHINO_TRACE_TIME=1` prints each frame the game's clock (the timer's vblank count, +0x1c)
and step and the ninja's position, so play at 25 and at 60 compares by game time. A standing jump: walking, guards and
the rise matched, but the jump went 15.83 high and stayed up 0.70 s at 60 against 14.14 and 0.60 s at 25. The ninja's
vertical velocity (+0x314) is stepped by `0x110140` (the other characters' by `0x3a25a0`, its law `0x10d970`):
v += g(v) h, g -450, or -100 - 0.4 |v| while |v| is 15 or less (the top of a jump), a fifth of that gliding; his height
by the new v h after it (semi-implicit). Its result depends on the step: at the console's 0.04 his height runs straight
from frame to frame, the slope of each 0.04 s that step's velocity, chosen at its start (overshooting the |v| = 15
boundary by a step). Native sites at the five velocity stores (`0x11032c`, `0x1104fc`, `0x1105b0`, `0x11095c`,
`0x3a2640`; `runtime/shino_port.cpp` `gravityStep`) keep, for each character, a shadow of that velocity stepping at
0.04 s in the frames' own time, and store each frame the velocity that moves him as far as the console would in that
frame's time: his height is the console's path, sampled 60 times a second. A velocity the game's other code wrote since
(the take-off's, a landing's) restarts the shadow from it. Only when the port runs another rate than the console's
(`SHINO_60FPS`, `SHINO_FRAME_VBLANKS=1`). The standing jump at 60 now follows the 25 path within 0.008 (peak 14.13); a
running jump's rise matches too, and its catch on the railing lands a frame of 60 earlier (collision is tested each
frame: at 25 the ninja overshoots before it is seen).

**The rest of the audit (2026-11-27)**, by game time (emulated cycles or the timer's clock), 25 against 60:
- the game's RAM over 8 s of idle play: of 44,399 floats that moved, 25,483 moved exactly alike, the 2.4 times faster
  ones a scratch buffer of transformed vertices rebuilt each frame; the frame counters and buffer pointers that do run
  by frames are bookkeeping;
- an attack: its state (+0x2e4 = 203) lasts 0.88 s at 25, 0.90 s at 60, its other phases alike within a frame;
- the movies: the display goes to PAL's 50 Hz while they play, at either rate; their audio feed sends the same bytes a
  vblank (2,936 against 2,863), and the boot's sound recorded at both rates correlates at 0.999, 0.5 s earlier at 60:
  the logos before the movie are that much shorter (counted partly in frames);
- the final fight in the window at 60: 60.0 frames a second (8-11 ms of CPU a frame); headless 98 to 123.
Left: the logos' half second (fixed 2026-11-29: "Fades, fog and three counters"); a save state made at 25 loaded at 60
moves the timer's clock once (its rate set again).

**60 is the default** (2026-11-27): `shino::fps60()` (`runtime/shino_port.cpp`) is on unless `SHINO_60FPS=0`. Pad
scripts are keyed on frames, so the ones made at 25 (`tools/play`, the save-state play tests) run with
`SHINO_60FPS=0`.

**Play at 60, checked again (2026-11-29).** One scripted sequence from `build/play5200.state` (Unseen and Health on)
played at 25 and at 60 at the same game times: a run, a turn, a standing and a running jump, three attacks, the
shoulder buttons, Triangle, Circle, a walk back, the pause menu (`build/scratch/gen60.py` writes the two pad scripts:
the 60 one's frames by the steps the game took, see below). The game's RAM dumped every 0.4 s of game time at both
rates (55 pairs), and window captures of the idle scene, every frame over 6 s, compared by game time.

- **Loading a state made at 25 at 60:** the frame timer's clock is set again, and its 8-frame average sees the jump: 7
  frames step 0.06 (its largest), about 0.3 s of game time in 10 frames, then 1/60. States saved at 60 do not.
  Fixed (2026-11-29): the timer's history (+0x20-0x3c, the last 8 frames' vblanks) holds 2 a frame from the 25's
  frames, then, two frames after the load, the clock's catch-up (gp-0x6ce8 +1 a field by `0x133dd0`: about 1,900 fields
  at once, the fields the same EE time makes at 60) and a frame of none. The port's vblank handler (`shino_render.cpp`,
  where it already sets the timer to 60 and 1/60) makes the 25's counts 1 when it sets the rate, and any count of 0 or
  over 8 fields 1 (no frame at 60 has either). After the load: 1/60, one frame at the cap (the catch-up's), then 1/60.
- **The camera's shake** (`0x3fb500`): its oscillation and its countdown are stepped by the frame's time (f12, the
  timer's step); `0x3fb450` composes the matrix. Nothing counted in frames there.
- **The wall's stop** (0.73 short at 60): collision tests the step of each frame, and a 25's step (1.35) goes further in
  before the push out. Left: the 60's stop is the finer one.
- **Particles spawned a frame?** Every particle starts in `0x1ca620`; counted (a temporary native site) through 30 s of
  game time idle at 25 and at 60 in eleven scenes (the castle grounds, missions 2, 3, 4, 6, the Hideout, the final
  fight, the chieftain's, Kabuto's, Dandala Peak, a reconnaissance): none spawn any idle but the final fight (18 / 19)
  and Kabuto's fight (280 / 382, all from `0x1cb6e0`, which spawns an emitter's burst when an event asks: his attacks,
  as many as he made). No emitter spawning a frame found.
- **The ninja:** his run 33.7 units a second at both rates; collision, tested each frame, stops him 0.73 short of a
  wall at 60 (a step of 25 carries him 1.35 further in): the runs drift apart after it (the next jump meets the wall
  differently). His idle animation and a guard's patrol in the captures follow the game's clock (the best time scale
  between the two 1.0 to 1.05).
- **Counted in frames, harmless:** libpad's read counter (`scePadRead`), the render list's frame number, and the
  objects' last-updated stamps (`0x4b10c4`: the 16-bit tick at `0x672df8`, +4 a frame, into each object's +0x60).
- **The mist, fixed.** The night mist in the castle grounds is the stage's mist effect (constructed `0x3434a0`,
  updated `0x343590`, drawn `0x343630`, called from the stage's `0x153100`): 10 puffs, each a camera-facing quad.
  `0x343880` steps a puff a frame: its age +1 and its size +0.7; past 40 it respawns near the camera (`0x3436e0`), and
  the draw fades it in and out over its age. At 25 a puff lives 1.6 s; at 60 it lived 0.67 s and grew 2.4 times as
  fast: the mist churned 2.4 times as fast (the captures' best time scale 2.75). A native site at `0x3438a8` (the
  `nop` after both steps are loaded) scales them by the frame's time in console frames (`consoleFrames`: the timer's
  step over 0.04; only at another rate than the console's, `otherRate`). After it the captures' best time scale is
  1.05; at 25 the RAM outside the render packets and the ninja's trace are identical to the build before.
- **The camera, fixed.** It trailed the running ninja closer at 60 (about 32 units against 37 at 25; its look-at point
  0.4 behind him against 3.9). The camera object (in this state at `0xf716c0`: its matrix at +0x10, the eye at +0x40,
  the look-at point at +0x50, their distance at +0x60) is set by two easing functions every camera mode calls (21 and
  6 calls): `0x136690` moves the look-at point and `0x1367c0` the eye towards where the mode wants them. Each frame a
  point moves by a step, `f12 x f13` (the modes pass 60 x the frame timer's step as `f12`: already by time), plus a
  share of the rest of the way: 0.12 for the look-at point, 0.1 for the eye (the `adda.s`/`madd.s` pair after
  `0x136704` and `0x136834`); within the step it snaps. The share is per frame, so at 60 the camera closed in 2.4 times
  as fast. Native sites at `0x136704` and `0x136834` (the share's `mtc1`) make it `1 - (1 - share)^k`, k the frame's
  time in console frames (only at another rate). After it, the paired run at 60 trails as at 25 (34.6, 36.7, 46.2
  units against 34.8, 37.1, 46.8 at the same game times, 31.5, 31.7, 37.1 before); at 25 the RAM outside the render
  packets (55 dumps) and the ninja's trace are identical to the build before. 0.1.11 had `share^k` there (2026-12-21, the share read
  as the part kept, not measured): from `play5200`, left held, the camera had turned 146 degrees after 0.5 s where 25's
  had turned 32; put back on 2026-12-27, 39, then 77 against 65 and 90 against 83, the ninja ending 4 units from 25's
  place 3 s later (34 before). `0x3fb450` is a camera shake on top
  (checked 2026-11-30): the camera's update (`0x31a050`) calls it every frame with the camera's effect (+0x24's
  +0x2e0); it only applies the frame's values (+0x60 up, +0x7c across, +0x98 a roll). Those come from `0x3fb700`, three
  oscillators (+0x48, +0x64, +0x80) stepped by the timer's step: each value moves by its velocity x the step, turns at
  its amplitude, and the amplitude falls by time once its timer runs out. So a shake lasts as long at 60 (a hit in
  `mission2`: 0.57 s) and 60 only samples the same wave more finely (at 25 it turns about every frame). Left as is.
- **The clouds, fixed.** Type 4 in the stage's list (`0x1cbba0`), updated by `0x1cbd70` (in this state at
  `0x1d642a0`), is the night sky's clouds: five sprites about 1000 units away (+0xd0, 0x90 apart), each stepped a frame
  by `0x1cc0e0`: its position by its velocity (1 unit, `sceVu0AddVector`), its fade (+0x80) by 0.1 up to 64 and back
  down, then respawned at random. The effect also steps a fade (+0xa4) by 1 towards 0 or 255, a wobble (+0xb4, +0xb8)
  by +-0.005 between 2.5 and 3, and, with a time of day (+0x74 of +0x78, -1 here), a value (+0x3a4) by 0.005. At 60
  the clouds crossed the sky and faded 2.4 times as fast. Native sites scale each step by the frame's time in console
  frames (only at another rate): `0x1cc110` (after the add: the position + velocity x (k - 1)), `0x1cc128`,
  `0x1cc16c`, `0x1cbddc`, `0x1cbe9c`, `0x1cbecc` (the steps' `mtc1`), `0x1cbef0`, `0x1cbf00` (the wobble's `add.s`).
  After it, at the same game times through the paired run, the first cloud's position and fade at 60 are 25's within
  0.2% (1586.6 and 17.7 against 1583.2 and 18.0 after 22 s; 903.2 and 45.2 before, respawned); at 25 the RAM outside the
  render packets and the ninja's trace are identical to the build before. Left in frames: its countdown from 60
  (+0x3a8), which only sets a matrix again (+0x3b0) from the time of day's angle, fixed here.
- **The rest, fixed (2026-11-29).** `build/scratch/rate60.py` over the paired dumps after the fixes above, each word's
  writers and readers found with a temporary watch (BozoEngine's `bozo::store` and `bozo::load`: the last pc and ra
  of every access to a range; not kept):
  - **The particles** (`0x1cab10` steps an emitter's 64, 0x110 bytes apart; `0x1ca620` spawns one when something calls
    for it): a particle's drawn position is its start plus its velocity from its age (+8, +1 a frame, with a drag
    +0x70), its phases (fade in, hold, fade out: +4 1, 2, 3) end at ages in frames, its colour (+0x84-0x90) and two
    more values (+0x74, +0x7c) step by their rates (+0x94-0xa0, +0x78, +0x80) a frame. Native sites: the age's step
    `0x1caf7c` by the frame's time in console frames, the steps' `add.s` (`0x1cabdc`, `0x1cabec`, `0x1cac0c`-`0x1cac3c`)
    by as much. After it a burst's ages at 60 follow 25's by game time (8.3 against 8.0 at 2.48 s, the last gone by
    7.2 s at both).
  - **The play time** (`0x1089a0`, called a frame by `0x108860`): its frame count (+0x14, `0x626444` here) and a second
    every 25 (+9, then minutes, hours, days at +0xa, +0xb, +0xd). At 60 the clock ran 2.4 times as fast. A native site at
    `0x1089ac` adds a console frame once the frames' time adds up to one (at most one a frame); the second's check (the
    count modulo 25 is 1, each call) must not pass again while the count stays, so on those frames the divisor (v1)
    is set to the count itself. After it the paired runs end at 3:11 at both rates (548 and 540 frames counted).
  - **A positional sound's repeat** (`0x2b7d...`, through `0x23a120` and the sound system's `0x23e150`): played again
    only when the stage's frame count (`0x1596b0` counts it at +0x74, `0x23a220` its one reader) is past the last + 10.
    Native sites at `0x2b7ec0`, `0x2b7fac`, `0x2b80b0` (the `addiu 10`) make it 10 console frames in this rate's.
  - **A sound state's lock** (`0x1792d0` changes the state of the object `0x17d1...` updates, with its sounds): no change
    again while its countdown (+0x14, -1 a frame) runs, set to 10 at `0x1794d4`; a native site makes it 10 console
    frames in this rate's.
  - **Both, checked in play** (a temporary trace at the sites; the castle grounds' paired scripts without Unseen): a
    guard raises the alert, the state object (`0x101c6b0` here) goes from 0 to 3 and its lock is set to 10 at 25, 24 at
    60 (its countdown in the RAM dumps 23, 12, 1, 0, then -1 at the 25th frame: 0.4 s at both). Right after, an
    object's positional sound (`0x1e42e20`, its repeat checked every few frames) plays at 11.26, 11.90, 12.38, 12.90 s
    of game time at 25 and 11.31, 11.83, 12.30 s at 60: never closer than 0.4 s at either rate; at 60 the checks 0.25
    and 0.38 s after a play were held back (the first would have played without the fix).
  - **Harmless:** the stage's frame count itself, the sound object's own count (+0x10: read only where it is counted),
    the objects' last-updated stamps (`0x4b10ac`, `0x4b10c0`), libpad's read counter (`0x625a64`), a frame count at
    `0x625aec` (only counted and reset), the render list's frame number (`0x626038`), the render cache's tick
    (`0x626138`), a search's visit count (`0x624bb8`, `0x1ed700`). The rest of what still differs is the mist's and the
    particles' draw data, from the two runs' paths apart after the wall.
  At 25 the RAM outside the render packets (55 dumps) and the ninja's trace are identical to the build before.
