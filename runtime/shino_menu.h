// The port's pages in the game's pause menu: Video (the window's settings), Camera, Cheats, Character
// (shino_ring.h) and Close Game, reached from the
// game's own list with R1 / L1 (all but Cheats from the title's main menu too), drawn in the game's look (its font
// and its brush, from its GS memory) over the paused
// picture. docs/RECOMP_NOTES.md, "The port's pages in the pause menu".
#pragma once
#include "bozo/app/video_settings.h"

#include <cstdint>
#include <vector>

struct R5900Context;

namespace shino::menu
{
    // The native site 0x2a0f00 (the pause list's `lw a0,0x18(a0)`: the buttons pressed this frame, tested against Up,
    // Down, Cross and Triangle): the game's list or one of the port's pages takes them. Always replaces the load.
    bool pauseInput(uint8_t *rdram, R5900Context *ctx);
    // The title's main menu (one item at a time: New Game, Mission Editor, ... Options): its input (0x411240) loads the
    // pad's buttons four times, `lw v1,off(v1)` (0x4112c4 Up and 0x4112dc Down from the repeating +0x1c, 0x4112f4
    // Cross and 0x41130c Triangle from +0x18), and 0x41119c the pressed ones for Cross, Triangle or Start: the game's
    // values unless a page is open (then none); the first steers the pages (Video, Camera and Close Game there).
    bool titleInput(uint8_t *rdram, R5900Context *ctx, uint32_t pc);
    // At the flip, before the overlay is published (the game's thread): the hint on the game's list, or the page open.
    // `width` x `height`: the frame's screen (GS pixels); `narrow`: a 4:3
    // picture's width in the one shown (1: not widescreen); `depthMax`: the depth buffer's range.
    void draw(float width, float height, float narrow, float depthMax);

    // The window's settings (window builds; unset: the Video page says they are not available) and the game's end.
    void setVideoAccess(bozo::app::video::Shared (*shared)(), void (*post)(const bozo::app::video::Settings &, bool));
    // The HUD's shapes (video_settings.h's hudShapes, hudShape, setHudShape and hudShapeName: the window's library, which
    // shino-headless is built without).
    struct HudShapeAccess
    {
        std::vector<int> (*shapes)(const bozo::app::video::Settings &) = nullptr;
        int (*shape)(const bozo::app::video::Settings &) = nullptr;
        void (*set)(bozo::app::video::Settings &, int) = nullptr;
        const char *(*name)(int) = nullptr;
    };
    void setHudShapeAccess(const HudShapeAccess &access); // before the game runs
    void setQuit(void (*quit)());
}
