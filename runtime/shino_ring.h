// The ring of characters: who the ninja is, chosen among the game's characters standing in a circle that turns (the
// Character page of the port's pages, shino_menu.cpp). docs/RECOMP_NOTES.md, "The ring of characters".
#pragma once

#include <cstdint>

namespace shino::ring
{
    void open();         // on the character chosen now; the models start loading
    void turn(int way);  // 1: the next one comes to the front, -1: the one before
    int front();         // in play_as::characters()
    // The frame's 3D, over all that the game drew: a picture of 640 x 480 square pixels laid over width x height GS
    // pixels, narrowed towards the centre by `narrow` (more of the ring to the sides in widescreen).
    void draw(float width, float height, float narrow, float depthMax);
    void close();        // the page is gone: its models are let go a moment later
    void idle();         // a frame without the page
    void end();          // the program ends: no thread left behind
}
