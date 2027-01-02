# Changelog

All notable changes for players. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and versions follow [Semantic Versioning](https://semver.org/).

## [Unreleased]

## [0.1.23] - 2027-01-02

The launcher offers the update (on Windows and Linux); it then builds the game again before it starts (your saves and
settings are kept).

### Fixed
- Above 60 FPS, the ground, the hedges, the fences and the props of the challenge maps and of the Mission Editor's camp no
  longer jump when the camera turns, and nothing flickers any more at the picture's edges as it comes into view (issues
  #13 and #23).
- The hair, the cords and the fringes of the characters blend with what is behind them: no more light lines in the hair,
  nor a dark rim where a sword passes behind a fringe. The PlayStation 2 showed those too (issue #69).
- With a hint box open, a frame takes about a fifth less work: the game worked the height of its letters out again for
  every letter, every frame (issue #62).
- The game no longer slows down when explosions, mines or a fight throw many bodies about: it ran out of the PlayStation 2's
  own processor time, whatever the PC (down to 40 updates a second instead of 60; issue #62).

## [0.1.22] - 2027-01-01

The launcher offers the update (on Windows and Linux); it then builds the game again before it starts (your saves and
settings are kept).

### Added
- Blood on the ground and the walls, and the torches of the dead, can stay longer: a minute, or the whole mission. The two
  choices are in the Camera settings (F2, and the pause menu's Camera page); unless you change them, all is as in the game
  (issue #71).
- The draw distance and the fog distance can be changed, each on its own: from the game's up to four times farther, then
  everything and no fog. The two choices are in the Camera settings (F2, and the pause menu's Camera page); unless you
  change them, all is as in the game. Drawing farther can lower the frame rate in open places (issue #79).

### Fixed
- In wide pictures, the title screen's Game Data page is shown in 4:3 like the other pages there, and no longer jumps
  sideways each time the line of help changes (issue #81).
- The "NEW" badges on the Hideout's menus no longer have a dark box around them (issue #82).
- Turning anti-aliasing off should no longer let walls show what is behind them in small tiles, seen on one player's PC
  (issue #80). We could not reproduce it: if you still see it, please tell us.
- At 60 FPS, the torches of the dead stay as long as on the PlayStation 2 (about 12 seconds, it was 5), and so does
  everything the game takes away after a while (issue #71).
- At 60 FPS, the hood or the hair of a guard no longer stretches into big grey spikes when he falls or turns fast.

## [0.1.21] - 2026-12-31

The launcher offers the update (on Windows and Linux); it then builds the game again before it starts (your saves and
settings are kept).

### Fixed
- An update stopped halfway (the PC shut down) is offered again at the launcher's next start, instead of leaving the old
  game's code under a launcher that says it is up to date.
- In wide pictures, the fog hides what is far away at the sides as it does in the middle (issue #68).
- With texture smoothing off, the same textures are no longer sent to the graphics card again and again: the frame rate
  without a limit had dropped there (issue #62).
- At 60 FPS, the blood on the ground and the walls stays as long as on the PlayStation 2 (about 5 seconds, it was 2), and
  runs down a wall at its speed (issue #71).

### Changed
- In the game's settings (F2), a setting that cannot be used looks dimmed, and "Upscaling filter" says it needs texture
  upscaling (issue #70).
- The launcher's page stays in the middle of a wide window, and "Where files are kept" has shorter names (System, Portable,
  Custom) with each folder on a line of its own (issue #70).

## [0.1.20] - 2026-12-31

The launcher offers the update (on Windows and Linux); it then builds the game again before it starts (your saves and
settings are kept).

### Added
- Texture packs made for PCSX2 work as they are: copy one into `texture_pack` (the launcher's Textures tab opens it), with
  nothing to rename or convert. DDS files in PCSX2's usual formats are read, and so are the pack's subfolders (issue #18).

### Changed
- The question asked before a save state is deleted (F2) is centred, its text and its buttons.
- After a break in the sound, it is back in time with the game at once.

### Fixed
- The pages opened with R1 (pause menu and title), the circle of characters among them, no longer close by themselves when
  the PC is busy or slow.

## [0.1.19] - 2026-12-30

The launcher offers the update (on Windows and Linux); it then builds the game again before it starts (your saves and
settings are kept).

### Added
- The launcher's "Where files are kept" (Maintenance) has a button that deletes the old copies left in the folders no longer
  in use. It shows which ones, how many files, and whether any is newer than yours, and asks first. Only the game's and the
  launcher's own files go (issue #52).

### Changed
- "Where files are kept" offers System, Recomp (beside the game) and Other (another folder), in that order. In a folder that
  already holds other files, yours go in a folder named Shinobido.
- With a frame rate above 60, flames, smoke, sparks and blood move between the game's frames too, with the rest of the
  picture: a brazier's flame no longer shakes over its basket when the camera turns (issue #51).

### Fixed
- When the PC cannot hold 60 frames a second (very wide pictures, big fights), the game no longer runs slow: it keeps its
  speed and draws fewer frames, and the sound no longer breaks up (issue #62).
- With the camera's tilting off, the view stays where it is when you let go of the lock-on, instead of tilting down to the
  ground (issue #24).
- In very wide pictures, a short hint (the well's) has its whole box, 16:9 wide at most, and the eyes that tell what the
  enemies saw stay together at the top, in the middle (issue #47).

## [0.1.18] - 2026-12-30

The launcher offers the update (on Windows and Linux); it then builds the game again before it starts (your saves and
settings are kept).

### Added
- A screen to choose who you play as: all the characters stand in a circle, in 3D and moving as they do when they wait, and
  Left and Right turn it. It is the Character page of the pause menu's pages (R1), and of the title's; Cross on the Cheats
  page's "Play as" opens it too. Up and Down give them the ninja's moves or their own, Cross chooses.

### Fixed
- The port's pages in the pause menu show the game's brush stroke behind the chosen row again, instead of a plain red bar.

## [0.1.17] - 2026-12-30

The launcher offers the update (on Windows and Linux); it then builds the game again before it starts (your saves and
settings are kept).

### Added
- Play as another character (issue #29): in F2's Cheats tab, or the Cheats page of the game's pause menu, choose one of 32,
  Kinu, Zaji, Ageha, the lords, their warriors, a barbarian, the princess, the bear... from the next mission loaded on. He
  keeps the ninja's moves; "their own moves" gives him his (experimental: many have none for a wall, a ledge or a finish).
- Three more switches for the camera, in F2's Camera tab and in the game's pause menu (issue #28): "Moves off when close to
  him", "Tilts when he hangs" (from an edge) and "Stays tilted after a kill" (from above, locked on). On, the camera is the
  game's own.
- Your saves, settings and logs can be kept beside the game (portable) or in any folder: the launcher's Maintenance tab,
  "Where files are kept". What you have is copied there, and nothing is deleted. A `portable.txt` beside the launcher, or
  `shinobido --user-dir <folder>`, does it by hand (issue #52).
- The settings window (F2) can be moved and resized with the mouse, and keeps its place. At the end of its Video tab: how
  dark the game gets behind it (0 to 100%), an automatic reset, and "Reset layout" (issue #53).
- Each save state has a Delete button, which asks first (issue #54).

### Fixed
- The camera no longer goes into the castle's stone walls through the cracks between their pieces, nor ends up right against a
  wall for a frame now and then (issue #24).
- After a mission loads on a wide screen, the picture is no longer shifted to one side (issue #50).
- At 21:9 and wider, a hints' box of four lines or more keeps its panel within its frame (issue #47).
- With a frame rate above 60, the characters' own movements are drawn between the game's frames too: a sword no longer
  floats away from the hand that swings it (issue #51).

## [0.1.16] - 2026-12-29

The launcher offers the update (on Windows and Linux); it then builds the game again before it starts (your saves and
settings are kept).

### Changed
- Installing or updating the game starts faster: the steps before the compilation take a few seconds instead of over a
  minute.

### Fixed
- The ground and the walls right next to the camera are no longer cut away, letting you see through them, at any picture
  shape, nor flickering with a frame rate above 60 (issue #24).
- On a wide screen, a wall beside the camera no longer stops short of the picture's edge (issue #24).
- At 21:9 and wider, the mission scroll and the hints' box keep the shape they have at 16:9 instead of stretching across the
  screen, and follow the HUD's shape when it is narrower (issue #47).
- On a wide screen, "Okay" stays in the middle of its button, and the menus' text in its place (issue #47).
- With "Turns with the ninja" off, touching the right stick while he runs away from the camera or towards it no longer makes
  the view jump (issue #28).

## [0.1.15] - 2026-12-28

The launcher offers the update (on Windows and Linux); it then builds the game again before it starts (your saves and
settings are kept).

### Added
- The camera's options have a third switch, "Follows the locked-on enemy" (F2's Camera tab, and the Camera page in the
  game's menus): the view turns to the enemy you lock on to, whatever the two other switches say. On by default
  (issue #28).
- Two switches for the game's blur, in the same places: "In the Hideout" (its soft glow) and "In cutscenes" (each frame's
  trail on the next). Off, the picture is sharp and as bright (issue #42).

### Fixed
- With a frame rate above 60, characters' limbs, walls and bridge rails no longer come off or vanish for an instant. It had
  come back, worse, in 0.1.13 (issue #23).
- With "Turns with the ninja" and "Tilts with the ground" off, locking on to an enemy frames it again (issue #28).
- With "Turns with the ninja" off, the view no longer shifts as he starts or stops, nor jumps when you move the right
  stick while he runs (issue #28).

## [0.1.14] - 2026-12-28

The launcher offers the update (on Windows and Linux); it then builds the game again before it starts (your saves and
settings are kept).

### Changed
- Installing or updating the game takes less work for your PC: about 40% less processor time to build it.

### Fixed
- The launcher's "What's new" no longer breaks a sentence in two, nor runs a list's lines together.

### Security
- Save states: a damaged file, or one made to do harm, is refused instead of being believed, and the game goes on where
  it was. Before, one could make the game write, rename or delete a file outside its memory cards' folder. Load only
  save states you trust all the same.

## [0.1.13] - 2026-12-27

(0.1.12 was not published; its Memory cards tab is here.)

The launcher offers the update (on Windows and Linux); it then builds the game again before it starts (your saves and
settings are kept).

### Added
- The settings window (F2) has a Camera tab, and the game's menus (R1) a Camera page (saved with your settings):
  - the field of view, from 50% to 150% of the game's own by tenths of a percent, or a value typed (Ctrl + click), seen
    as it moves; one for the missions, one for the Hideout and one for the cutscenes (issue #27);
  - "Turns with the ninja": off, the camera no longer turns towards where he goes, only the right stick (and R1, behind
    him) turns it (issue #28);
  - "Tilts with the ground": off, the camera no longer tilts by itself on roofs, slopes and edges, nor levels as he runs
    (issue #28).
- The settings window (F2) has a Memory cards tab: import your saves from a PS2 memory card file (`.ps2`, the cards
  PCSX2 keeps, such as `Mcd001.ps2`), or export the port's to one (issue #32).

### Changed
- The HUD's place with a widescreen on is chosen by its shape, from 4:3 up to the picture's own (the screen's edges):
  4:3 or 16:9 in 16:9, 4:3 or 16:10 in 16:10, and 4:3, 16:10, 16:9, 21:9, 32:9 and 48:9 in the ultrawide ones, those
  with room for it. It replaces "HUD (ultrawide)", whose choice is kept (issue #22).

### Fixed
- At 60 frames a second and above, the camera again turns with the ninja and trails him as on the console: since 0.1.11
  it swung round him about four times too fast when he ran across the view.

## [0.1.11] - 2026-12-21

The launcher offers the update (on Windows and Linux); it then builds the game again before it starts (your saves and
settings are kept).

### Fixed
- Above 60 frames a second, guards, bodies and crates no longer deform for a moment (a guard's arms drawn off his body)
  when alike ones are drawn in another order (issue #23).
- Braziers' and lanterns' fire no longer breaks into thin vertical red streaks (issue #25).
- With a widescreen on, the Settings page keeps its layout when Aspect Ratio is toggled (the text no longer stretches
  and clips), its selected row stays in line with the others, and no stray "/" shows beside it (issue #21).
- At 60 frames a second and above, the camera trails the ninja as loosely as on the console (it followed too tightly).
- Texture smoothing (trilinear or anisotropic) no longer makes the frame rate stutter: the textures the game swaps
  every frame keep their smoothed copies (issue #26; BozoEngine 0.7.93).

## [0.1.10] - 2026-12-18

The launcher offers the update (on Windows and Linux); it then builds the game again before it starts (your saves and
settings are kept).

### Added
- Ultrawide widescreen (issue #17): the Video tab's (and the pause menu's) Widescreen also offers 21:9, 32:9 and 48:9,
  and a "HUD (ultrawide)" choice keeps the HUD at the screen's edges or within the middle 16:9.
- With a binding on the mouse's movement (mouse look), the window keeps the cursor captured while it has focus (issue
  #12; BozoEngine 0.7.86).

### Fixed
- Widescreen: the HUD no longer jumps towards the middle for a moment when the ninja steps into the shadows (the
  screen's dark edges were taken for part of the HUD; issue #14).
- Widescreen: the boot's memory card box, the title screen and its menus are no longer squeezed towards the middle
  in their 4:3 picture (issue #16).
- At 60 frames a second, the camera no longer sinks under the floor (below the bridge's deck) when tilted up
  (issue #15).

## [0.1.9] - 2026-12-16

The launcher offers the update (on Windows and Linux); it then builds the game again before it starts (your saves and
settings are kept).

### Added
- Widescreen in 16:10 as well as 16:9, for 1920x1200 screens (asked for in issue #9): the Video tab's (and the pause
  menu's) Widescreen is now Off / 16:9 / 16:10. The view widens to the shape chosen, and the HUD, menus, boxes and pages
  keep in place and in proportion in either.

## [0.1.8] - 2026-12-16

The launcher offers the update (on Windows and Linux); it then builds the game again before it starts (your saves and
settings are kept).

### Fixed
- Widescreen (16:9): the pause menu's Check Mission page was stretched across the screen while its title, picture and
  text stayed narrow, so they no longer sat on the paper. The page now keeps its shape, everything on it in place.
  Reported by a player on 0.1.7.

## [0.1.7] - 2026-12-07

The launcher offers the update (on Windows and Linux); it then builds the game again before it starts (your saves and
settings are kept).

### Fixed
- Settings (F2), Video, Frame rate over 60: the trees, the buildings, the ground and the characters' limbs twitched
  back and forth (most when the camera moves); the frames between the game's are now steady. Reported by a player on
  0.1.6.
- Widescreen (16:9): menu labels came apart from their buttons, out of their place: on the mission scroll "Next" ran
  into "START button", "Help" drifted away from "SELECT button", and the title away from its icon. A label now
  goes with its button, as in 4:3. Reported by a player on 0.1.6.

## [0.1.6] - 2026-12-06

The launcher offers the update (on Windows and Linux); it then builds the game again before it starts (your saves and
settings are kept).

### Fixed
- After an update, the game could still be the previous version's: Shinobido Launcher's Play started the game built before the
  update until you pressed Rebuild now, and RecompLauncher did not build it again at all, so the update's fixes
  were missing. Play now builds the game again first (only what changed), and RecompLauncher rebuilds it after each
  update.
- Widescreen (16:9): the game's boxes and panels came apart. The Hideout's message boxes lost their borders to the
  screen's sides, the Equipment screen's panel was torn between its slots, and the mission list's rows were squeezed
  into the middle with black blocks at their sides. Each now keeps its shape, as in 4:3. Reported by a player on 0.1.5.

## [0.1.5] - 2026-12-03

The launcher offers the update (on Windows and Linux); it then asks for a Rebuild, as after any update (your saves and
settings are kept).

### Added
- **Texture packs**: your own PNG files drawn instead of the game's textures (the 3D, the HUD, the menus), for example
  the textures run through an AI upscaler. Shinobido Launcher's new **Textures** tab walks through it: *Save textures*
  makes the game write each texture it draws to `texture_dump` in your user folder, named for the pack (or start the
  game with `SHINO_TEXTURE_DUMP=1`); put the replacements (the same size, or 2, 4 or 8 times larger) in `texture_pack`
  there, and switch the pack on or off in F2, Video tab. How: `docs/TEXTURE_PACKS.md`. Asked for by a player
  (issue #2).

### Fixed
- Settings (F2), Video, Texture upscaling (2x, 4x): it changed nothing; the game's textures are now upscaled, which adds
  detail where they are drawn large (up close, and at a render scale over 1).

## [0.1.4] - 2026-12-03

On Windows the launcher offers the update; it then asks for a Rebuild, as after any update (your saves and settings are
kept). The game itself is the same as 0.1.3's. On Linux this is the first release: download the `.tar.gz`.

### Added
- **A Linux download**, `Shinobido_WOTN_Recomp-<version>-linux.tar.gz`: the same launcher for Linux
  (`shinobido-launcher`), the code and the SDL3 and Dear ImGui sources. It builds the game with your system's compiler,
  Python and FFmpeg; **Prepare the game** names the packages to install for your distribution when one is missing, and
  the Update button installs the next Linux release. Saves and settings are in `~/.local/share/shinobido-recomp`.
- RecompLauncher can install and run the Linux download too (`recomplauncher.json`: `kit/python3`, the system's, for
  the setup step; `game/shinobido` to play).

## [0.1.3] - 2026-12-02

The launcher offers the update; it then asks for a Rebuild, as after any update (your saves and settings are kept).

### Fixed
- Settings (F2), Video, Frame rate: "Match the monitor" (and a set rate over 60) now draws frames between the game's, as it says: on a 120, 144 or 240 Hz monitor the camera and the characters move at the monitor's rate, the cutscenes too (they play at 25 frames a second). It changed nothing before: each of the game's frames was shown several times. The game itself still runs at 60; the characters' poses, the particles and the HUD move at the game's rate, and the frames between add one game frame (17 ms) of input lag. The F3 counter's large number is the game's frames a second (60); the presents a second, below it, are the monitor's. Reported by a player on 0.1.1.

## [0.1.2] - 2026-12-02

The launcher offers the update; it then asks for a Rebuild, as after any update (your saves and settings are kept).

### Fixed
- Characters' bodies sometimes drawn in pieces (a foot or a sleeve stretched across the screen, for a frame or a few), mostly up close, in fights and executions, at 60 frames a second: leftover data in the VU's memory, harmless on the console, spoiled the skinning of the PC's renderer. Reported by two players on 0.1.1.

## [0.1.1] - 2026-12-01

The launcher, fixed after checking the published 0.1.0 end to end. The game's own code is the same as 0.1.0's. An installed 0.1.0 updates from the launcher, which then asks for a Rebuild as after any update (your saves and settings are kept).

### Fixed
- Shinobido Launcher's Settings: "Game default" now names the game's own window size (960 × 720) and writes that one; it said and wrote 640 × 448, which opened the game in a smaller window.
- Shinobido Launcher's progress bar while preparing the game: it counted a step this build does not have (converting textures, from Onimusha's launcher), so it stopped short of the end and overestimated the time left; the steps' shares are now this game's own (compiling is most of it).

## [0.1.0] - 2026-12-01

The first release: Shinobido: Way of the Ninja (Europe, SCES-53931) as a native PC game, built on your PC from your own disc by **Shinobido Launcher**. Nothing of the game is in the download.

### Added
- **The whole game, boot to credits:** the movies with their sound, the Hideout, every kind of mission, the bosses, the story and its ending, natively on PC (the game's code recompiled; its 3D drawn by BozoEngine's renderer, its sound modules recompiled).
- **60 frames a second** (the console's is 25), with the game's timers, jumps, falls and physics kept on the console's path; 25 a second is one switch away (`SHINO_60FPS=0`).
- **The picture and the sound checked against PCSX2**: the Hideout, the pause and Equipment screens, five missions including the final one, play frame by frame, and the music to within 0.2 dB in every band (the SPU2's own Gaussian interpolation).
- The window's settings (F2): display mode, render scale, frame rate, anti-aliasing, texture smoothing, widescreen (the 3D drawn at 16:9), controls, save states (F5 / F7), and cheats (infinite health, one-hit kills, unseen, teleports).
- The game's own saves (its memory cards) kept in `%APPDATA%\Shinobido_WOTN_Recomp`.
- **Shinobido Launcher**: checks your disc image (.iso, or .bin with its .cue) against the European release, prepares the game with the bundled build kit (offline: no MSYS2, git or Python to install), starts it, offers updates. English and French.
- RecompLauncher support: the release carries a `recomplauncher.json` (the disc checked against Redump's European dump, the video settings, the memory cards backed up).

### Known limits
- The whole game was played through by scripted test runs (with cheats and teleports), not by hand with a controller. One spot is known not to be checked by hand: carrying the glowing stone's chest down from the top of Dandala Peak.
- Tested on one PC. Windows only (Linux is not qualified).
- The volume options take effect once the game has loaded its options from a memory card, as on the console: a New Game with no save plays at full volume until the options are changed.
