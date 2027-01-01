// The frames drawn between the game's (F2's frame rate over 60): which body of the frame before each body of this one is.
// A body is all that the frame draws with one matrix: a character with its limbs, a crate, a hedge, a block of the ground,
// the scenery that comes in world space. The renderer draws it with its matrix between its two frames', so every part of it
// moves by the same move and none can come off it (issue #23). docs/RECOMP_NOTES.md, "Frames between".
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
        const float *toObject = nullptr;             // the world to its object's space, as the game gave it (column-major,
                                                     // 16), null: not known
        float before[16] = {};    // out: its body's matrix in the frame before, with hasBefore
        bool hasBefore = false;
        uint64_t key = 0; // out: its body's, for Renderer::setKey: the one the same body had in the frame before
        // out: its body came into view in this frame. Drawn under the camera's matrix and key, its vertices taken into the
        // world by toWorld, it stands still there while the camera moves, as what is beside it does.
        bool entered = false;
        float toWorld[16] = {};
    };
    // The frame's camera: the world to window pixels.
    struct Camera
    {
        bool known = false;
        float matrix[16] = {};
        uint64_t key = 0; // the same while the picture is not cut
    };
    // The game's thread, once a frame: the parts' keys, and the camera. After a cut each body gets a key of its own, and the
    // renderer draws it where it is.
    Camera pair(std::vector<Part> &parts, float width, float height);

    // The particles (the flames, the smoke, the sparks): sprites in the world, listed oldest first by the game each frame,
    // the new ones last, those gone left out. Which of the frame before's each one is, by its place, its speed and its size,
    // in the order of the list.
    struct Sprite
    {
        float at[3], size[2];
    };
    void newSprites(uint64_t kind, const Sprite *first, uint32_t count); // a list starts (`first`: its first ones)
    void moreSprites(const Sprite *sprites, uint32_t count, uint32_t *numbers); // out: each one's number, kept while it lives
    void endSprites(); // the frame's end
    // No frame before the next one (the frame rate back to the game's).
    void forget();
}
