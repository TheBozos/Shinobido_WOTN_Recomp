<img src="docs/branding/shino_banner.png" alt="Shinobido: Way of the Ninja, native PC port by The Bozos" width="100%">

<div align="center">

# Shinobido_WOTN_Recomp

**A native PC port of *Shinobido: Way of the Ninja* (PAL, `SCES-53931`), made by statically recompiling the game's PlayStation 2 code to C++. Windows and Linux; macOS later.**<br>
Built on [BozoEngine](https://github.com/TheBozos/BozoEngine), The Bozos' own toolchain: the game's EE code recompiled to C++, every library and kernel call it makes answered by native code. No PS2 hardware model at any level: no GS, VU, VIF/GIF, DMA, IOP or SPU2.

![Platform](https://img.shields.io/badge/platform-Windows%20%7C%20Linux%20(macOS%20later)-1b8cff)
![Compiler](https://img.shields.io/badge/compiler-GCC%20%7C%20Clang-1b8cff)
![Based on](https://img.shields.io/badge/based%20on-BozoEngine-17a35b)
![Status](https://img.shields.io/badge/status-playable%20to%20the%20ending-17a35b)

</div>

> [!IMPORTANT]
> No game files are included: no ELF, IRX modules, data archives, or code generated from them.
> You need **your own copy** of the European release, PS2 ID **`SCES-53931`** (disc version 1.00, English, French,
> German, Spanish and Italian). The port is built against that disc's executable:
>
> | File | SHA-1 |
> |---|---|
> | `SCES_539.31` | `dbadec418726d0049c4311ef6fa97204cf6fe3f8` |

## Status

**The game plays from boot to its ending (2026-11-26).** The whole story was played on the port, serving Lord Ichijo:
all eight soul fragments, the rival ninja (Kabuto, the Mosu twins, the Kenobi duo), Goh's turn as a bear, the end of
the war and the final fight with Gamuran, then the ending, Goh and Kinu's epilogue and the staff credits. Every
mission, scene, movie and boss fight on the way ran without a port fault. The run used the port's cheats and play
drivers (infinite health, one-hit kills, teleports, a script that plays each day in the Hideout), so it shows that the
game works end to end, not that it was played by hand; [docs/RECOMP_NOTES.md](docs/RECOMP_NOTES.md) ("The ending") has
the route.

What runs natively:
- the boot, from "Sony Computer Entertainment Europe presents" and the memory card check to the title screen;
- the movies (the Acquire logo, the intro, the story's movies), decoded natively with their sound;
- the 3D: the renderers' objects made whole on the CPU (setup, skinning, lighting, environment maps, fog, clipping)
  and drawn by BozoEngine's renderer, checked bit for bit against the VU's work (`SHINO_NATIVE_3D=verify`);
- the 2D: the HUD, the particles, the menus' text and the screen clears drawn natively; in every scene surveyed
  (2026-11-28) nothing of the game's drawing is read from GS packets any more;
- the game's render scheduler, and the VU1 and VU0 microprograms that still run (the menus' text set-up among them,
  and the game's VU0 maths) recompiled to C++ from the player's executable at build time; the textures decoded from
  the game's own uploads;
- the sound modules (Sony's LIBSD and SDRDRV, Acquire's TORAST and TORASE), statically compiled: the music and the
  sound effects play;
- memory card saves, and save states that keep the sound.

What the PC adds:
- **60 frames a second** by default, through the game's own frame timer (its jumps and falls kept on the console's
  path); `SHINO_60FPS=0` runs it at 25, as on a PAL console.
- **Widescreen** (the Video tab): 16:9, 16:10, or ultrawide 21:9, 32:9 and 48:9 (the HUD at the screen's edges or
  within any narrower of these shapes, 4:3 too); the game's cameras widened (Hor+), so it projects, culls and clips for that shape itself;
  the HUD kept in proportion. The movies and the menus' pictures stay 4:3.
- **The 3D at the window's resolution**, not the console's 512 or 640 wide, and sharper still with the Video tab's
  render scale (2 to 4: the 3D drawn that many times larger and averaged down) and anti-aliasing (MSAA 2x to 8x);
  texture smoothing (trilinear, anisotropic), texture upscaling (2x, 4x) and texture packs: one made for PCSX2 as it is,
  or your own PNGs (an AI upscaler's, hand edits) drawn instead of the game's textures, from a dump of your own disc's
  ([docs/TEXTURE_PACKS.md](docs/TEXTURE_PACKS.md)).
- **The window's options** (F2): the Video tab (size, mode, the above, the frame rate, widescreen) and a Cheats tab
  (infinite health, one-hit kills, guards that never spot the ninja, teleports, the mission's goal).
- **The camera** (F2, the Camera tab): the field of view by tenths of a percent, for the missions, the Hideout and the
  cutscenes; its turning with the ninja, its tilting with the ground and its framing of a locked-on enemy each switched
  off; the game's blur, in the Hideout and in the cutscenes; how long blood and the torches of the dead stay; how far the
  scenery is drawn; and how far its fog begins, or none.
- **Saves to and from PCSX2** (F2, the Memory cards tab): the saves of a PS2 memory card file (`.ps2`, such as PCSX2's
  `Mcd001.ps2`) imported, or the port's exported to one. Importing closes the game first; a save it replaces is kept
  in a backup folder.
- **The same in the game's menus**: R1 / L1 from the pause menu's list or the title's main menu open the port's pages,
  drawn with the game's font and brush and steered with the pad: Video (window, resolution, render scale,
  anti-aliasing, texture smoothing, widescreen; applied and saved), Camera, Character (who the ninja is, in a circle that turns), Cheats (in the pause menu: the toggles, the
  teleports, completing the mission) and Close Game.

The movies play at their own 25 pictures a second with their sound, and a listen through the boot, the intro, the
story's movies, the castle's cutscene and play found nothing wrong (2026-11-27). The busiest fight measured (a town
fight, replayed at 25) runs uncapped at about 85 to 115 frames a second on the development PC.

Next:
- **Drawing from the game's model functions**: meshes and textures read once per model, not from each frame's
  packets ([docs/NATIVE_3D.md](docs/NATIVE_3D.md), "The plan").
- **Speed** for slower PCs: in a busy frame the recompiled game code is now the largest part, then VU0's programs.
- A **macOS** build.

[docs/RECOMP_NOTES.md](docs/RECOMP_NOTES.md) has every boot step, how the drawing works and what is next;
[docs/NATIVE_3D.md](docs/NATIVE_3D.md) the native renderer.

## Screenshots

![The ring of characters](docs/screenshots/2026-12-30-character-ring.png)

*The Character page, one of the port's additions: choose who you play as from a circle of 33 characters, in 3D and idling (here in 16:9).*

| | |
|---|---|
| ![Sony Computer Entertainment Europe presents](docs/screenshots/2026-11-23-scee-presents.png) | ![The title's logo](docs/screenshots/2026-11-23-title-logo.png) |
| The boot's first screen, drawn by the game's VU1 text program | The title: its logo and background, from the game's own textures |
| ![The intro movie](docs/screenshots/2026-11-23-intro-movie.png) | ![The intro movie, the rooftops](docs/screenshots/2026-11-23-intro-movie-rooftops.png) |
| The intro movie, decoded natively | The intro movie: the rooftops at night |
| ![The main menu](docs/screenshots/2026-11-23-main-menu.png) | ![The opening cutscene](docs/screenshots/2026-11-23-opening-cutscene.png) |
| The main menu ("New Game", on fresh memory cards) | The opening in-engine cutscene at Utakata Castle |
| ![Gameplay at the castle](docs/screenshots/2026-11-23-gameplay-castle.png) | ![Combat](docs/screenshots/2026-11-24-combat.png) |
| Gameplay: the ninja in the castle grounds, with his HUD | Combat: a guard has spotted him (the detection eyes) |
| ![The Hideout](docs/screenshots/2026-11-24-hideout.png) | ![The second mission](docs/screenshots/2026-11-24-second-mission.png) |
| The Hideout after the first mission: the Mission Scroll menu | The second mission begins: a town, the letter's box on his back |
| ![Goh as a bear](docs/screenshots/2026-11-26-bear.png) | ![Gamuran](docs/screenshots/2026-11-26-gamuran.png) |
| "The killer whale's eye": Goh's soul put into a bear | The final enemy: Gamuran |
| ![The ending](docs/screenshots/2026-11-26-ending.png) | ![The credits](docs/screenshots/2026-11-26-credits.png) |
| The ending: Goh after the last fight | The staff credits |

## Goal

A fully playable *Shinobido: Way of the Ninja* as a native executable on Windows, Linux and macOS, from the intro to
the end of the story. Accuracy first: the console's picture by default, the PC's options (widescreen, resolution,
anti-aliasing, frame rate) on top, each off or as the console unless chosen.

## How it works

```
disc (your ISO) ──► scripts/extract_iso.sh ──► game/ (SCES_539.31, IOP/MODULES/*.IRX, VOLUME.DAT, SOUND/*.TRS)
                                   │
            tools/shino_prepare.py ──► build/bozo/shino_prep/shino.elf (its code sections described)
                                   │
 recomp/shino_symbols.txt (names for the stripped ELF: scripts/symbols.sh) + runtime/ overrides
                                   │
        bozo-externals ──► the externals list   bozo-recomp ──► C++ (build/bozo/shino_gen/)
                                   │
              CMakeLists.txt ──► BozoEngine runtime + generated code + runtime/ ──► shinobido (window), shino-headless
```

- The retail executable is stripped. `recomp/shino_symbols.txt` names its library and kernel functions:
  BozoEngine's `bozo_symbolmap.py` matches them against executables that keep their symbols (Dark Cloud's, Twisted
  Metal: Black's and Onimusha: Warlords'), and `recomp/shino_symbols_reviewed.txt` adds the ones read from the code,
  each with its evidence. Every named function BozoEngine knows is answered natively.
- `tools/shino_prepare.py` describes the executable's code to bozo-recomp: its one section mixes code, VU microcode
  and data, so the code (`0x100000-0x4f1500`) and the C++ static constructors the linker left among the data
  (`0x614b80-0x617484`) are given as the code sections.
- `runtime/shino_port.cpp` registers the port's overrides by address and its native instruction sites;
  `runtime/shino_main.cpp` is the headless runner and the window.
- Drawing (bring-up path): `runtime/shino_render.cpp` answers the game's render scheduler and its vblank flip;
  `runtime/shino_vu1.cpp` runs the VIF1 stream and the game's VU1 microprograms, which `tools/shino_vu1_recomp.py`
  recompiles from the executable's microcode packets (an interpreter for the rest); `runtime/shino_gs.cpp` and
  `runtime/shino_gs_state.cpp` turn their GS packets into native draws and decode the textures from the game's
  uploads. To be replaced by native draws at the game's own functions, as the other ports do.
- Sound: `tools/shino_bozo_audio.py` compiles the IOP sound modules from the disc (BozoEngine's `tools/native_irx`),
  `runtime/shino_audio.cpp` runs them. Movies: BozoEngine's native libmpeg with a minimal static FFmpeg
  (`scripts/build_ffmpeg.sh`).
- Nothing derived from the disc is committed: the generated code is in `build/`.

## Requirements

- Windows 10/11 with [MSYS2](https://www.msys2.org/) (UCRT64), or a 64-bit Linux with X11 or Wayland; macOS is the
  goal, not built yet
- CMake 3.21+, Ninja, GCC 13+ or Clang with C++20
- GNU make and curl (the movies' minimal FFmpeg is built from its source once: scripts/build_ffmpeg.sh)
- `bsdtar` (libarchive) to extract the disc, Python 3
- To regenerate the symbol map: reference executables that keep their symbols (scripts/symbols.sh)
- A CPU with AVX2 (the runtime is built for `x86-64-v3`)
- Your own copy of `SCES-53931` (check the hash above)

## Play (the release)

1. Download `Shinobido_WOTN_Recomp-<version>-bozo.zip` from the
   [releases](https://github.com/TheBozos/Shinobido_WOTN_Recomp/releases) and check its SHA-256 against the release
   page (`Get-FileHash` in PowerShell).
2. Unzip it anywhere except Program Files (about 10 GB free) and start **Shinobido Launcher.exe**.
3. Select your disc image of the European release (`SCES-53931`: a .iso, or a .bin with its .cue), **Prepare the
   game** (once: the game is built on your PC from your disc with the bundled tools, offline), then **Play**.

Nothing of the game is in the download. Saves and settings stay in `%APPDATA%\Shinobido_WOTN_Recomp`, unless you choose
another place: the launcher's Maintenance tab, "Where files are kept", keeps them beside the game (portable) or in any
folder, and copies there what you have. By hand: a `portable.txt` beside the launcher does the same, its files in `user`
next to it or in the folder you write in it. The launcher offers updates.

**Linux.** Download `Shinobido_WOTN_Recomp-<version>-linux.tar.gz` and check it (`sha256sum`). It holds the same
launcher (`shinobido-launcher`), our code and the SDL3 and Dear ImGui sources, but no compiler: the game is built with
your system's. Install GCC, CMake, Ninja, pkg-config, Python 3 and the FFmpeg (`libavcodec`, `libavutil`), X11 or
Wayland, OpenGL and audio development files; on Debian or Ubuntu:

```bash
sudo apt install build-essential cmake ninja-build pkg-config python3 libavcodec-dev libavutil-dev libx11-dev \
  libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxtst-dev libxfixes-dev libxkbcommon-dev \
  libwayland-dev libdecor-0-dev libegl-dev libgl-dev libpipewire-0.3-dev libpulse-dev libasound2-dev libudev-dev
```

On Fedora, Arch or openSUSE, **Prepare the game** names the packages when one is missing. Then `tar xzf` it anywhere
with about 10 GB free, run `Shinobido_WOTN_Recomp_Bozo/shinobido-launcher` and follow step 3 above. The disc picker is
your desktop's file dialog (xdg-desktop-portal) or zenity. Saves and settings are in `~/.local/share/shinobido-recomp`;
Update installs the next Linux release.

[RecompLauncher](https://recomplauncher.com) can install either download too (`recomplauncher.json`). What changed in
each release: [CHANGELOG.md](CHANGELOG.md). How a release is made: `tools/make_release.py`, `tools/make_build_kit.py`,
`.github/workflows/release.yml` and [docs/RELEASE_CHECKLIST.md](docs/RELEASE_CHECKLIST.md) (the scheme of TMB_Recomp
and Onimusha_Recomp; the launcher in `launcher/`, the build driver `tools/shino_build.py`).

## Build and run

```bash
git clone https://github.com/TheBozos/Shinobido_WOTN_Recomp.git
cd Shinobido_WOTN_Recomp
scripts/extract_iso.sh "/path/to/Shinobido - Way of the Ninja (Europe) (En,Fr,De,Es,It).iso"   # disc files -> game/
scripts/build_runtime.sh                       # recompile + runtime -> build/bozo
scripts/run.sh --frames 600                    # shino-headless: runs and reports what is not native yet
```

`build/bozo/shinobido.exe` is the window build. It reads the disc image at the repository's root under its No-Intro
name (`Shinobido - Way of the Ninja (Europe) (En,Fr,De,Es,It).iso`); give another place with `--iso FILE` or
configure with `-DSHINO_ISO=FILE`. `scripts/build_runtime.sh -DSHINO_WINDOW=OFF` builds the headless runner alone.

BozoEngine comes from its releases: `cmake/bozo_engine.json` pins one by version and SHA-256, and configuring fetches
it into `BozoEngine/` (only when the pin changes; `cmake -P cmake/bozo_engine_fetch.cmake` does it on its own). An
engine bump is a newer release's version and hash there. To build on a BozoEngine checkout instead (engine work not
released yet), configure with `-DBOZO_ENGINE_DIR=<checkout>`.

Save states: F5 saves, F7 loads, F6 / Shift+F6 pick the slot (0-9). From the command line:
`--save-state FILE --save-state-at N` and `--load-state FILE`. A state holds the sound too (since 2026-11-24:
older states do not load).

Cheats: the settings window's Cheats tab (F2): infinite health, one-hit kills, guards that never spot the ninja (they
still hear him and go to look), a teleport (to a point, forward, back or up from where the ninja stands, or to the
mission's goal, the item to take or the nearest enemy) and four saved positions to go back to. Without a window:
`SHINO_CHEAT_HEALTH=1`, `SHINO_CHEAT_KILLS=1`, `SHINO_CHEAT_UNSEEN=1`, `SHINO_TELEPORT=<x>,<y>,<z>`.

### Scripted play

How the port was played to its ending: runs driven by scripts, from save states, without a hand on the pad. Add
`--hidden` to run the window build without showing it, `--mute` for no sound. The scripts, states and frame numbers
below were made at 25 frames a second: run them with `SHINO_60FPS=0` (`tools/play` does).

- **Pad scripts:** `--pad-script FILE`, a comma-separated list of `<frame>:<BUTTON>/<frames held>` keyed on game
  frames (`5300:CROSS/4,5420:START/4`; `UP DOWN LEFT RIGHT CROSS CIRCLE SQUARE TRIANGLE START SELECT L1 R1 L2 R2 L3 R3`).
- **Timed teleports:** `SHINO_TELEPORT_AT="<frame>:<what>;..."`, where `<what>` is `x,y,z`, `goal`, `item`, `enemy`
  (behind the nearest), `char<n>` (behind character n) or `done` (the mission's goals marked complete).
- **The rival ninja:** `SHINO_ANSWER_DANGER=1` answers "I sense danger... Continue anyway?" with Yes and fights him.
- **Captures:** `PS2X_CAPTURE_SCENE=1 PS2X_CAPTURE_WINDOW_DIR=DIR SHINO_CAPTURE_FRAMES=<frame>,<first>:<last>:<step>`
  writes the window's picture at those frames as `DIR/frame_<n>.png`; `tools/play/shino_sheet.py DIR out.png` makes a
  contact sheet of them.
- **Missions:** `tools/play/shino_cycle.sh <state> <frame> <k> <out.state> [mode]` plays one Hideout day from a save
  state at the Hideout: accepts the k-th mission of the list, completes it (`done` marks its goals done, `kill` runs
  the kill loop, `mixed`, `drop`, `thief`, `goal`, `garden`: see the script's header), passes the rating and saves the
  next Hideout state. `tools/play/shino_pick.sh <state> <frame>` reads the day's offers and picks one;
  `tools/play/shino_chain.sh` runs cycles one after another. Captures go to `build/cyc/<name>/`.

Speed: `SHINO_PROFILE=1` prints where each frame's time goes (the recompiled code, VU0, VU1, the GS translator, VIF,
uploads); `SHINO_SAMPLE=<first flip>:<last flip>` samples the game thread into `build/samples.txt`, and
`tools/shino_samples.py build/bozo/shinobido.exe` names the functions. `SHINO_VU_VERIFY=1` runs every VU program both
compiled and interpreted and reports any difference. [docs/RECOMP_NOTES.md](docs/RECOMP_NOTES.md) has the rest.

Native 3D (on by default): the 3D renderers' batches are drawn by BozoEngine's renderer instead of translating their
GS packets, and their objects are made whole on the CPU (setup, skinning, lighting, environment mapping, fog, drawing:
no VU code for them). `SHINO_NATIVE_3D=0` goes back to translating the GS packets; `SHINO_NATIVE_OBJECTS=0` keeps the VU
for the objects (the batches still drawn natively). `SHINO_NATIVE_3D=verify` and `SHINO_NATIVE_OBJECTS=verify` compare
the native work with the VU's.
[docs/NATIVE_3D.md](docs/NATIVE_3D.md) has the details.

60 frames a second (the default; the console's is 25): the game's own frame timer told so, and its jumps and falls kept
on the console's path (docs/RECOMP_NOTES.md, "50 and 60 frames a second"). `SHINO_60FPS=0` runs it at 25.

### Windows

The same scripts run in an MSYS2 **UCRT64** shell, with MSYS2's GCC (MSVC is not supported for this port).

```bash
pacman -S --needed mingw-w64-ucrt-x86_64-{gcc,cmake,ninja,pkgconf,libarchive,python} make git
```

## Disc facts

- `SYSTEM.CNF`: `BOOT2 = cdrom0:\SCES_539.31;1`, `VER = 1.00`, `VMODE = PAL`.
- One stripped executable (5.4 MB, entry `0x100008`, image `0x100000-0x67c280`), built on Sony's SDK 3.0
  (`PsIIlibkernl 3000`, `libmc 3030`, `libpad 3020`).
- The game's data is in `VOLUME.DAT` (547 MB); music, ambience and voices in `SOUND/*.TRS`; movies are PSS
  (`PAL/COMMON`, and per voice language `PAL/MVE` English, `PAL/MVJ` Japanese).
- IOP: `IOPRP300.IMG`, Sony's pad, memory card and sound libraries, and Acquire's sound driver (`TORAST.IRX`,
  `TORASE.IRX`). [docs/RECOMP_NOTES.md](docs/RECOMP_NOTES.md) has the details.

## Repository layout

| Path | What |
|---|---|
| `BozoEngine/` | the engine (MIT): the release `cmake/bozo_engine.json` pins, fetched, not committed |
| `runtime/` | the port: overrides, native sites, the runner and the window (`app/`: icon, manifest, version) |
| `recomp/` | the symbol map of the stripped ELF and the names read by hand |
| `tools/` | the ELF's preparation, the overrides list, the VU1 recompiler, the RPC pairing, the disassemblers |
| `scripts/` | extract, symbols, build, run |
| `docs/` | recompilation notes, branding (`docs/branding/make_logo.py`) |

## Credits

The Bozos (boubou666, Arzaroth). The logo is The Bozos' clown as a ninja, drawn by `docs/branding/make_logo.py` on
BozoEngine's logo tool: generic shapes only, no game art.

## Legal

This project contains no code or data from the game. You must own the game to use it. *Shinobido: Way of the Ninja*
is a trademark of its respective owners; this project is not affiliated with or endorsed by them. MIT licence, see
[LICENSE](LICENSE).
