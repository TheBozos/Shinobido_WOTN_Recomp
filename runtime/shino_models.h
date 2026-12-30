// The game's characters as its disc has them (the RenderWare models, their textures and motions in VOLUME.DAT), read by
// the port for its own screens, apart from the game: nothing goes through the PS2's memory. docs/RECOMP_NOTES.md, "The
// ring of characters".
#pragma once

#include "bozo/render/texture.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace shino::models
{
    // The disc image the game runs from, before anything is loaded.
    void useDisc(const std::string &path);

    struct Matrix // rows: x, y, z, the translation (a point is a row: p' = p * M)
    {
        std::array<std::array<float, 3>, 4> m{};
    };
    struct Vertex
    {
        float x, y, z, nx, ny, nz, u, v;
        std::array<uint8_t, 4> bone;    // in Part::bones
        std::array<float, 4> weight;    // their sum 1
    };
    struct Mesh
    {
        std::shared_ptr<const bozo::render::Texture> texture; // null: none
        bool clear = false;              // some of its texels see through
        std::vector<Vertex> vertices;
        std::vector<uint32_t> triangles; // three a triangle
    };
    struct Part // the body, the head
    {
        std::vector<int> node;      // each bone's frame in the body's skeleton (the head: its own frames)
        std::vector<Matrix> bind;   // model space to the bone's
        std::vector<Mesh> meshes;
    };
    struct Frame
    {
        int parent = -1;
        int track = -1; // the motion's, 0-20 (the skeleton's node ids); -1: as the model has it
        Matrix local;
    };
    struct Key
    {
        float value[4];
        float at; // in 60ths of a second
    };
    struct Character
    {
        std::vector<Frame> frames; // parents first
        std::vector<Part> parts;   // the body, then the head
        std::vector<Matrix> headFrames; // the head's frames, already placed on the neck
        int neck = -1;             // the body's frame the head hangs from
        float scale = 0;           // the motion's heights to the model's units
        std::vector<Key> height;   // the hips' place
        std::array<std::vector<Key>, 21> turns; // quaternions
        float length = 0;          // the motion's, in 60ths of a second
    };
    // A character of the table (chara/chdata.bin's number) with his idle motion; null when it cannot be read (said once on
    // stderr). Any thread, one at a time.
    std::shared_ptr<const Character> load(int number);

    // Each bone's matrix (its bind pose taken off) at a time of the idle motion, part by part.
    void pose(const Character &c, float at, std::vector<std::vector<Matrix>> &bones);
}
