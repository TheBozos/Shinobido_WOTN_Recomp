// The camera's options (issues #27, #28 and #42), set in the window's Camera tab (F2, runtime/app/shino_camera_ui.cpp) or the
// Camera page of the game's own menus (shino_menu.cpp), kept in the user folder's camera.ini; for runs without a window
// (and hidden ones, which leave the player's file alone) from the environment: SHINO_FOV, SHINO_FOV_HIDEOUT and
// SHINO_FOV_CUTSCENES=<percent>, SHINO_CAMERA_FOLLOW=0, SHINO_CAMERA_TILT=0, SHINO_CAMERA_LOCK=0,
// SHINO_BLUR=0, SHINO_BLUR_CUTSCENES=0. Read on the game's thread by the camera's
// native sites (shino_port.cpp). docs/RECOMP_NOTES.md, "The camera's options".
#pragma once

#include <cstdint>
#include <filesystem>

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

    struct Options
    {
        float fov[kScenes] = {100.0f, 100.0f, 100.0f}; // by Scene
        bool follow = true;                            // it turns towards where the ninja goes (the game's way)
        bool tilt = true;                              // it tilts with the ground's slope, and levels as he runs
        bool lock = true;                              // it keeps the enemy locked on in view, whatever the two above
        bool blur = true;                              // the game's soft blur: the Hideout's glow
        bool blurCutscenes = true;                     // the cutscenes': each frame's trail on the next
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
    bool tilts();
    bool locks();
    // Once a frame: where the game is, for blurs().
    void frame(const uint8_t *rdram);
    // The picture blended onto itself (or the frame before onto it) over the whole screen is drawn.
    bool blurs();
    // With the following off, the heading the camera keeps: `x`, `z` (the way it looks along the ground, of length 1)
    // are replaced by the one kept last frame, unless it is not of last frame or far from where the camera looks.
    void keptHeading(uint64_t vblank, float &x, float &z);
    void keepHeading(uint64_t vblank, float x, float z);
    // The eye eased after the ninja, with a heading given back by keptHeading this frame: it is moved round the point
    // it looks at (`target`) so that the view turns only towards that heading, by `share` of what is left from where it
    // looked (`x`, `z`), whatever way he runs.
    void steadyEye(uint64_t vblank, float x, float z, const float target[3], float share, float eye[3]);
}
