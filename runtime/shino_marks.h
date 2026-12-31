// The blood left on the ground and the walls (issue #71), kept longer than the game keeps it: the game has room for four
// marks of each kind and drops them after 5 seconds. With "Blood stays" set (shino_camera.h's options) a mark the game is
// done with goes to the port's own list, drawn by the game's own code. Read and drawn on the game's thread, from native
// sites (shino_port.cpp). docs/RECOMP_NOTES.md, "Blood that stays".
#pragma once

#include <cstdint>

struct R5900Context;
struct Runtime;
namespace bozo::state
{
    class Archive;
}

namespace shino::marks
{
    enum Kind
    {
        Still,   // on the ground or a wall: the pool at gp-0x6cb4 (0x1d9dd0 steps it, 0x1d9a20 draws it)
        Running, // down a wall: the pool at gp-0x6cb0 (0x1dc9e0, 0x1dbff0), on an object's matrix or the world's
    };
    bool keeping(); // the option is on
    // A mark's `record` in the game's pool starts to fade: the port has it from now on (the game's is to be dropped).
    void take(const uint8_t *rdram, uint32_t record, Kind kind);
    // Once a frame of the game, `frames` of the console's.
    void step(Kind kind, float frames);
    // As the game draws its pool of that kind (`ctx`: in the draw function, its stack taken).
    void draw(uint8_t *rdram, const R5900Context *ctx, Runtime *rt, uint32_t pool, Kind kind);
    void clear(Kind kind);          // the pool is made, or emptied
    void detach(uint32_t object);   // the object goes: its marks with it
    void serialize(bozo::state::Archive &a);
    void forget();
}
