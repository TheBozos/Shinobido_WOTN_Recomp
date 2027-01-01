// The camera's options (issues #27, #28 and #42), set in the window's Camera tab (F2, runtime/app/shino_camera_ui.cpp) or the
// Camera page of the game's own menus (shino_menu.cpp), kept in the user folder's camera.ini; for runs without a window
// (and hidden ones, which leave the player's file alone) from the environment: SHINO_FOV, SHINO_FOV_HIDEOUT and
// SHINO_FOV_CUTSCENES=<percent>, SHINO_CAMERA_FOLLOW=0, SHINO_CAMERA_CLOSE=0, SHINO_CAMERA_TILT=0, SHINO_CAMERA_LEDGE=0,
// SHINO_CAMERA_LOCK=0, SHINO_CAMERA_KILL=0,
// SHINO_BLUR=0, SHINO_BLUR_CUTSCENES=0, SHINO_BLOOD and SHINO_TORCHES=minute or
// mission, SHINO_DRAW_DISTANCE=<percent> or all, SHINO_FOG=<percent> or off. Read on the game's thread by the camera's
// native sites (shino_port.cpp). docs/RECOMP_NOTES.md, "The camera's options".
#pragma once

#include <cstdint>
#include <filesystem>
#include <iterator>
#include <limits>

namespace shino::camera
{
    // Where the main camera is: each has its own field of view.
    enum class Scene
    {
        Mission,
        Hideout,
        Cutscene,
    };
    constexpr int kScenes = 3;
    constexpr float kMinFov = 50.0f, kMaxFov = 150.0f; // percent of the game's own (its tangent)

    // How long the blood on the ground and the walls (shino_marks.h) and the torches dropped by the dead stay (issue
    // #71): as the game has them (5 seconds, four marks of a kind; 12 seconds), a minute, or until the mission ends.
    enum class Stay
    {
        Game,
        Minute,
        Mission,
    };
    constexpr int kStays = 3;

    // How far the scenery is drawn, and where its fog begins and ends (issue #79), in percent of the stage's own; the last
    // step: all of the stage, and no fog.
    constexpr float kFarthest = 1000.0f; // the most in percent; more is kNoLimit
    constexpr float kNoLimit = std::numeric_limits<float>::infinity();
    constexpr float kDistances[] = {100.0f, 125.0f, 150.0f, 200.0f, 300.0f, 400.0f, kNoLimit}; // the menus' steps
    constexpr int kDistanceSteps = int(std::size(kDistances));
    int distanceStep(float percent); // the nearest one

    struct Options
    {
        float fov[kScenes] = {100.0f, 100.0f, 100.0f}; // by Scene
        bool follow = true;                            // it turns towards where the ninja goes (the game's way)
        bool close = true;                             // held close to him by a wall, it moves round to where it has room
        bool tilt = true;                              // it tilts with the ground's slope, and levels as he runs
        bool ledge = true;                             // it rises and looks down on him as he hangs from a ledge
        bool lock = true;                              // it keeps the enemy locked on in view, whatever the ones above
        bool kill = true;                              // after a finishing move it is left tilted as the lock-on had it
        bool blur = true;                              // the game's soft blur: the Hideout's glow
        bool blurCutscenes = true;                     // the cutscenes': each frame's trail on the next
        Stay blood = Stay::Game, torches = Stay::Game;
        float drawDistance = 100.0f, fog = 100.0f;
    };
    Options options(); // any thread
    // Any thread: takes effect at the next frame; written to the file when `save` (and one was loaded).
    void setOptions(const Options &options, bool save);
    // The window's start (not a hidden run's): the file read, and written from then on.
    void useFile(const std::filesystem::path &file);
    // The window's Camera tab (only in the window build).
    void registerMenu();

    // ---- The game's thread ----
    Scene scene(const uint8_t *rdram);
    // The scale of the main camera's tangents now (1: the game's own).
    float fovScale(const uint8_t *rdram);
    bool follows();
    bool movesOff();
    bool tilts();
    bool tiltsOnLedges();
    bool locks();
    bool keepsKillTilt();
    // Once a frame: where the game is, for blurs().
    void frame(const uint8_t *rdram);
    // The picture blended onto itself (or the frame before onto it) over the whole screen is drawn.
    bool blurs();
    Stay torches(); // how long a dropped one stays
    // The draw distance and the fog's, as factors (1: the game's own; kNoLimit: everything, no fog).
    float drawDistance();
    float fogDistance();
    // With the following off, the heading the camera keeps: `x`, `z` (the way it looks along the ground, of length 1)
    // are replaced by the one kept last frame, unless it is not of last frame or far from where the camera looks.
    void keptHeading(uint64_t vblank, float &x, float &z);
    void keepHeading(uint64_t vblank, float x, float z);
    // The main camera's mode object, as the game picks its mode for the frame (0x13dc80).
    void moving(const uint8_t *rdram, uint32_t mode);
    // A scene's camera (a finishing move's: modes 6 and 7) ends: the slope's pitch (the mode object's +0x54) as it was before
    // the lock-on tilted it, when it was not the ground's camera that filmed the move.
    void sceneEnds(uint64_t vblank, uint8_t *rdram, uint32_t mode);
    // With the tilting off, the tilt a lock-on gave the view (the mode object's +0x54) as he lets go: it goes into the
    // player's own pitch (+0x4c), so the view stays as it was, and is the lock-on's again when he locks on next.
    void lockTilts(uint64_t vblank, uint8_t *rdram, uint32_t mode); // each frame locked on
    void lockLetGo(uint64_t vblank, uint8_t *rdram, uint32_t mode); // each frame on the ground, not locked on
    // The camera's matrix (`view`: the eye at +0x30, the point it looks at at +0x40), before its mode moves it this frame.
    void before(uint64_t vblank, const uint8_t *rdram, uint32_t view);
    // How the game eases the eye: towards `rest` from the point it looks at, by `least` units and `share` of what is left.
    struct Easing
    {
        float rest, least, share;
    };
    // The eye's distance this frame, looking `way` (of length 1): the frame before's and how far the point it looks at
    // (`target`) went that way, eased. `otherwise` when that is not known, or far off.
    float easedDistance(uint64_t vblank, const float way[3], const float target[3], const Easing &easing, float otherwise);
    // The eye eased after the ninja, with a heading given back by keptHeading this frame: placed so that the view turns
    // and tilts only towards the way wanted (`way`), by the easing's share of what is left, whatever way he runs; he only
    // changes its distance.
    void steadyEye(uint64_t vblank, const float way[3], const float target[3], const Easing &easing, float eye[3]);
}
