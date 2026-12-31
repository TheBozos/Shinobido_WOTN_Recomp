# Texture packs and texture upscaling

Two ways to sharpen the game's textures, both from BozoEngine (its `docs/texture-replace.md` and
`docs/texture-upscale.md`):

- **Texture upscaling** (F2, Video tab, *Texture upscaling*: 2x or 4x): each texture enlarged on the PC as it is first
  drawn, on background threads (about 40 ms a texture, the game kept at 60 frames a second). It adds detail where a
  texture is drawn large: up close, and at a render scale over 1. Far textures look as they did.
- **A texture pack**: PNG or DDS files drawn instead of the game's textures: a pack made for PCSX2 as it is, or your own,
  for example the textures run through an AI upscaler (Real-ESRGAN, chaiNNer, Upscayl...) or edited by hand. A file in the
  pack takes precedence over upscaling.

Both apply to the game's own art: the textures it uploads (the 3D, the HUD, the menus, the fonts). The movies and the
pictures the game draws itself (its frame buffers) are left alone. Nothing of the game ships with this project: a pack
is made on your PC from your own disc, and it is yours.

## A pack made for PCSX2

Copy it into `texture_pack` in your user folder (the launcher's Textures tab, *3. Open texture_pack*), then **Play**. The
pack's folder (`SCES-53931`, with `replacements` in it) or its files alone: the subfolders are read too, except PCSX2's own
`dumps`. Unzip it first. Keep the files' names (`1a1bf721bf6d4059-7350a7596555d702-00005dd4.dds`) and formats: there is
nothing to rename or to convert. F2, Video tab, *Texture pack* switches it on and off to compare.

- It must be made for the European game (SCES-53931). PCSX2 names a texture by its data, so most of a pack for another
  version may work too, but not where that version's textures differ.
- Read: PNG, and DDS in BC7, BC1 to BC3 (DXT1 to DXT5) or 32-bit colours, the texture's size or 2, 4 or 8 times it.
  Others are refused, with a line in the log.

## Making a pack

Shinobido Launcher's **Textures** tab walks through the three steps: it switches the dump on and opens the two
folders; the upscaling or editing is yours.

1. **Dump the textures.** In the launcher's Textures tab, *Save textures* on, then **Play**: every texture the game
   draws is written once to `texture_dump` in your user folder, as `<identity>.png`, with a line in `index.tsv` (size,
   format, TEX0, TEXA). The dump holds what was drawn while it was on: play through the places and the menus you want
   in the pack (a texture already in the folder is not written again, so the dump grows over several sessions). Switch
   it off when you have them.
   - Without the launcher, the game takes `SHINO_TEXTURE_DUMP=1` (or `=<folder>` to write elsewhere). On Windows, in
     PowerShell, from the folder you unzipped: `$env:SHINO_TEXTURE_DUMP = "1"; & ".\game\Play Shinobido.cmd"`; on
     Linux `SHINO_TEXTURE_DUMP=1 ./game/play_shinobido.sh`.
2. **Make the replacements.** Keep each file's name. A replacement is the texture's size, or 2, 4 or 8 times it each
   way (the same factor both ways, no side over 8192); any other size is refused, with a message in the log.
   - The alpha is the console's: 128 is opaque (up to 255). Keep the alpha channel as it is in the dump: an upscaler
     that works on RGBA keeps it; one that drops it makes a transparent texture opaque.
   - A texture you leave out is drawn as the game's (or upscaled, with *Texture upscaling* on).
3. **Install the pack.** Put the PNG files in `texture_pack` in your user folder (the Textures tab opens it):
   `%APPDATA%\Shinobido_WOTN_Recomp\texture_pack` on Windows, `~/.local/share/shinobido-recomp/texture_pack` on Linux.
   The Video tab (F2) then shows a *Texture pack* box to switch it on or off. `texture_pack = <folder>` in `video.ini`
   (or `PS2X_TEXTURE_PACK=<folder>`) reads a pack from another folder; `off` none.

While editing a pack, `PS2X_TEXTURE_PACK_RELOAD=1` reads changed files again every 2 seconds and draws them in the game
running; `PS2X_TEXTURE_STATS=1` logs the replacements loaded, refused and kept every 10 seconds.

## How a texture is named

A pack's file can have either of two names. The port's own:

The name is BozoEngine's texture identity: the XXH64 of the decoded texture's RGBA texels, seeded with the XXH64 of its
width and height (`bozo::render::textureIdentity`). It depends only on the picture, not on where the game put it in the
GS's memory, so the same texture has the same name whenever and wherever the game loads it. A texture drawn with two
palettes is two textures, with two names.

PCSX2's (`<texture>-<palette>-<format>`): the XXH3-64 of the texture's data as it lies in the GS's memory, the XXH3-64 of the
palette's 16 or 256 colours, and TEX0's format and size. The port computes the same as it decodes a texture (`pcsx2Name` in
`runtime/shino_gs_state.cpp`, BozoEngine's `bozo/render/pcsx2_names.h`), and the dump's `index.tsv` lists it for each file
(the `pcsx2` column), so a pack can also be converted from one name to the other. For a texture with both, the file with the
port's name is taken.

## Checked (2026-12-03)

From `build/play5200.state` (the castle grounds, frames 5200 to 6020, 960 x 720):
- The dump wrote 117 textures (the walls, the ground, the ninja, the faces, the HUD, the compass); a second run wrote
  none: the same 117 names.
- A test pack (each dumped texture 4x larger and its colours inverted) drew the ground, the walls, the ninja and the
  HUD from the pack's files.
- 4x upscaling made the 117 copies in 4.7 s of background work (40 ms each), the game at 60 frames a second the whole
  run. At 960 x 720 the picture changed little (0.6% of the pixels): the grounds' textures are drawn about a texel a
  pixel there.
- `SHINO_TEXTURE_DUMP` unset and no pack: nothing changes (the textures are only marked as the game's art; upscaling is
  off by default).
