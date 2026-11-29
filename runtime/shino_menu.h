// The port's pages in the game's pause menu: Video (the window's settings), Cheats and Close Game, reached from the
// game's own list with R1 / L1 and drawn in the game's look (its font and its brush, from its GS memory) over the paused
// picture. docs/RECOMP_NOTES.md, "The port's pages in the pause menu".
#pragma once
#include "bozo/app/video_settings.h"

#include <cstdint>

struct R5900Context;

namespace shino::menu
{
    // The native site 0x2a0f00 (the pause list's `lw a0,0x18(a0)`: the buttons pressed this frame, tested against Up,
    // Down, Cross and Triangle): the game's list or one of the port's pages takes them. Always replaces the load.
    bool pauseInput(uint8_t *rdram, R5900Context *ctx);
    // At the flip, before the overlay is published (the game's thread): the hint on the game's list, or the page open.
    // `width` x `height`: the frame's screen (GS pixels); `wide`: the picture shown 16:9.
    void draw(float width, float height, bool wide);

    // The window's settings (window builds; unset: the Video page says they are not available) and the game's end.
    void setVideoAccess(bozo::app::video::Shared (*shared)(), void (*post)(const bozo::app::video::Settings &, bool));
    void setQuit(void (*quit)());
}
