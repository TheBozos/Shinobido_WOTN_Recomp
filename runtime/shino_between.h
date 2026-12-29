// The frames drawn between the game's (F2's frame rate over 60): which body of the frame before each body of this one is.
// A body is all that the frame draws with one matrix: a character with its limbs, a crate, the whole scenery (it comes in
// world space, with the camera's matrix alone). The renderer draws it with its matrix between its two frames', so every
// part of it moves by the same move and none can come off it (issue #23). docs/RECOMP_NOTES.md, "Frames between".
#pragma once

#include <cstdint>
#include <vector>

namespace shino::between
{
    constexpr uint32_t kCorners = 4u;

    // One batch of the frame, in the order drawn.
    struct Part
    {
        const float *matrix = nullptr;               // its vertices to window pixels (column-major, 16)
        uint64_t kind = 0;                           // what it is, the same from frame to frame wherever it is drawn
        const float (*corners)[3] = nullptr;         // some of its vertices, up to kCorners
        uint32_t cornerCount = 0;
        float before[16] = {};    // out: its body's matrix in the frame before, with hasBefore
        bool hasBefore = false;
        uint64_t key = 0; // out: its body's, for Renderer::setKey: the one the same body had in the frame before
    };
    // The game's thread, once a frame: the parts' keys. A body with none before it (new, teleported, a camera cut) gets
    // a key of its own, and the renderer draws it where it is.
    void pair(std::vector<Part> &parts, float width, float height);
    // No frame before the next one (the frame rate back to the game's).
    void forget();
}
