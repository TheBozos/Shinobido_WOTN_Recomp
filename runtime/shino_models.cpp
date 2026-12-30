// The game's characters read from its disc (shino_models.h).
#include "shino_models.h"

#include "bozo/libs/cd.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <stdexcept>
#include <string_view>

namespace shino::models
{
    namespace
    {
        using bozo::render::Texture;

        // ---- The disc: VOLUME.DAT ----------------------------------------------------------------------------------------
        // A big-endian header (0xFADEBABE, the files' number twice, their data's start, the size), then 24 bytes a file in
        // the order of their names' hashes: the hash, the data's place and size, a flag, the name's place and length.
        std::string g_path;
        bozo::libs::DiscImage g_disc;
        uint32_t g_volume = 0, g_volumeBytes = 0, g_data = 0;
        struct Entry
        {
            uint32_t hash, at, bytes;
        };
        std::vector<Entry> g_entries;

        struct Bytes : std::vector<uint8_t>
        {
            using std::vector<uint8_t>::vector;
            const uint8_t *at(size_t offset, size_t count) const
            {
                if (offset > size() || count > size() - offset)
                    throw std::runtime_error("a file ends early");
                return data() + offset;
            }
            template <class T> T get(size_t offset) const
            {
                T v;
                std::memcpy(&v, at(offset, sizeof(T)), sizeof(T));
                return v;
            }
            uint32_t word(size_t offset) const { return get<uint32_t>(offset); }
            uint16_t half(size_t offset) const { return get<uint16_t>(offset); }
            float real(size_t offset) const { return get<float>(offset); }
            std::string text(size_t offset, size_t most = 256) const
            {
                std::string s;
                for (; s.size() < most && offset < size() && (*this)[offset] != 0; ++offset)
                    s += char((*this)[offset]);
                return s;
            }
        };

        Bytes readVolume(uint64_t at, uint32_t bytes)
        {
            if (at + bytes > g_volumeBytes)
                throw std::runtime_error("past VOLUME.DAT's end");
            const uint32_t sector = bozo::libs::kSectorBytes, first = uint32_t(at / sector), skip = uint32_t(at % sector);
            const uint32_t count = (skip + bytes + sector - 1) / sector;
            Bytes all(size_t(count) * sector);
            if (!g_disc.read(g_volume + first, count, all.data()))
                throw std::runtime_error("the disc cannot be read");
            all.erase(all.begin(), all.begin() + skip);
            all.resize(bytes);
            return all;
        }
        uint32_t big(const Bytes &b, size_t at) { return __builtin_bswap32(b.word(at)); }
        void openVolume()
        {
            if (!g_entries.empty())
                return;
            std::string error;
            if (!g_disc.isOpen() && !g_disc.open(g_path, error))
                throw std::runtime_error("the disc cannot be opened: " + error);
            if (!g_disc.findFile("VOLUME.DAT", g_volume, g_volumeBytes))
                throw std::runtime_error("no VOLUME.DAT on the disc");
            const Bytes header = readVolume(0, 20);
            const uint32_t count = big(header, 4);
            if (big(header, 0) != 0xFADEBABEu || count > 100000u)
                throw std::runtime_error("VOLUME.DAT is not as expected");
            g_data = big(header, 12);
            const Bytes table = readVolume(20, count * 24);
            for (uint32_t i = 0; i < count; ++i)
                g_entries.push_back({big(table, i * 24), big(table, i * 24 + 4), big(table, i * 24 + 8)});
            std::sort(g_entries.begin(), g_entries.end(), [](const Entry &a, const Entry &b) { return a.hash < b.hash; });
        }
        Bytes file(std::string_view name)
        {
            openVolume();
            uint32_t hash = 0;
            for (char c : name)
                hash = hash * 19u + uint8_t(c == '/' ? '\\' : c >= 'a' && c <= 'z' ? c - 32 : c);
            const auto it = std::lower_bound(g_entries.begin(), g_entries.end(), hash, [](const Entry &e, uint32_t h) { return e.hash < h; });
            if (it == g_entries.end() || it->hash != hash)
                throw std::runtime_error("not on the disc: " + std::string(name));
            return readVolume(uint64_t(g_data) + it->at, it->bytes);
        }
        // A list of names: their number, their places, then the names (model/mdlfile.bin, motion/mtnfile.bin).
        std::string listed(const Bytes &list, int i)
        {
            if (i < 0 || uint32_t(i) >= list.word(0))
                throw std::runtime_error("no such name in a list");
            return list.text(list.word(4 + 4 * size_t(i)));
        }

        // ---- RenderWare's chunks -------------------------------------------------------------------------------------------
        struct Chunk
        {
            uint32_t type = 0;
            size_t at = 0, bytes = 0;
            size_t end() const { return at + bytes; }
        };
        std::vector<Chunk> chunks(const Bytes &b, size_t at, size_t end)
        {
            std::vector<Chunk> list;
            end = std::min(end, b.size());
            while (at + 12 <= end)
            {
                const Chunk c{b.word(at), at + 12, b.word(at + 4)};
                if (c.bytes > end - c.at)
                    break;
                list.push_back(c);
                at = c.end();
            }
            return list;
        }
        std::vector<Chunk> chunks(const Bytes &b, const Chunk &in) { return chunks(b, in.at, in.end()); }
        const Chunk *find(const std::vector<Chunk> &list, uint32_t type)
        {
            for (const Chunk &c : list)
                if (c.type == type)
                    return &c;
            return nullptr;
        }
        Chunk need(const Bytes &b, const Chunk &in, uint32_t type)
        {
            const std::vector<Chunk> list = chunks(b, in);
            const Chunk *c = find(list, type);
            if (!c)
                throw std::runtime_error("a model without one of its parts");
            return *c;
        }
        constexpr uint32_t kStruct = 1, kString = 2, kExtension = 3, kTexture = 6, kMaterial = 7, kMaterialList = 8, kFrameList = 0xE,
                           kGeometry = 0xF, kClump = 0x10, kTextureNative = 0x15, kTextureDictionary = 0x16, kGeometryList = 0x1A,
                           kSkin = 0x116, kHAnim = 0x11E, kBinMesh = 0x50E, kNativeData = 0x510;

        // ---- Textures ------------------------------------------------------------------------------------------------------
        // The GS memory's arrangements (as shino_gs_state.cpp has them): the 4- and 8-bit pictures are uploaded as 16- and
        // 32-bit ones a quarter of their size, so their texels are read back the way the GS would.
        constexpr uint8_t kBlock32[4][8] = {{0, 1, 4, 5, 16, 17, 20, 21}, {2, 3, 6, 7, 18, 19, 22, 23},
                                            {8, 9, 12, 13, 24, 25, 28, 29}, {10, 11, 14, 15, 26, 27, 30, 31}};
        constexpr uint8_t kBlock16[8][4] = {{0, 2, 8, 10},    {1, 3, 9, 11},    {4, 6, 12, 14},   {5, 7, 13, 15},
                                            {16, 18, 24, 26}, {17, 19, 25, 27}, {20, 22, 28, 30}, {21, 23, 29, 31}};
        // Within a block: columns of 64 bytes. A 32-bit one holds 8 x 2 pixels, a 16-bit one 16 x 2.
        uint32_t column32(uint32_t x, uint32_t y)
        {
            static constexpr uint8_t k[2][8] = {{0, 1, 4, 5, 8, 9, 12, 13}, {2, 3, 6, 7, 10, 11, 14, 15}};
            return ((y & 7u) >> 1) * 16u + k[y & 1u][x & 7u];
        }
        uint32_t column16(uint32_t x, uint32_t y)
        {
            static constexpr uint8_t k[2][16] = {{0, 2, 8, 10, 16, 18, 24, 26, 1, 3, 9, 11, 17, 19, 25, 27},
                                                 {4, 6, 12, 14, 20, 22, 28, 30, 5, 7, 13, 15, 21, 23, 29, 31}};
            return ((y & 7u) >> 1) * 32u + k[y & 1u][x & 15u];
        }
        // An 8-bit column holds 16 x 4 pixels, a 4-bit one 32 x 4: the 32- and 16-bit ones' halves, every other column's
        // upper and lower pairs of lines changed round.
        uint32_t column8(uint32_t x, uint32_t y)
        {
            static constexpr uint8_t k[4][16] = {{0, 4, 16, 20, 32, 36, 48, 52, 2, 6, 18, 22, 34, 38, 50, 54},
                                                 {8, 12, 24, 28, 40, 44, 56, 60, 10, 14, 26, 30, 42, 46, 58, 62},
                                                 {33, 37, 49, 53, 1, 5, 17, 21, 35, 39, 51, 55, 3, 7, 19, 23},
                                                 {41, 45, 57, 61, 9, 13, 25, 29, 43, 47, 59, 63, 11, 15, 27, 31}};
            const uint32_t column = (y & 15u) >> 2;
            return column * 64u + k[y & 3u][(x & 15u) ^ ((column & 1u) << 2)];
        }
        uint32_t column4(uint32_t x, uint32_t y)
        {
            static constexpr uint8_t k[4][32] = {
                {0, 8, 32, 40, 64, 72, 96, 104, 2, 10, 34, 42, 66, 74, 98, 106, 4, 12, 36, 44, 68, 76, 100, 108, 6, 14, 38, 46, 70, 78, 102, 110},
                {16, 24, 48, 56, 80, 88, 112, 120, 18, 26, 50, 58, 82, 90, 114, 122, 20, 28, 52, 60, 84, 92, 116, 124, 22, 30, 54, 62, 86, 94, 118, 126},
                {65, 73, 97, 105, 1, 9, 33, 41, 67, 75, 99, 107, 3, 11, 35, 43, 69, 77, 101, 109, 5, 13, 37, 45, 71, 79, 103, 111, 7, 15, 39, 47},
                {81, 89, 113, 121, 17, 25, 49, 57, 83, 91, 115, 123, 19, 27, 51, 59, 85, 93, 117, 125, 21, 29, 53, 61, 87, 95, 119, 127, 23, 31, 55, 63}};
            const uint32_t column = (y & 15u) >> 2;
            return column * 128u + k[y & 3u][(x & 31u) ^ ((column & 1u) << 2)];
        }
        // Pixel numbers (words, halfwords, bytes, nibbles) in a picture `pages` pages wide.
        uint32_t at32(uint32_t pages, uint32_t x, uint32_t y)
        {
            return ((((y >> 5) * pages + (x >> 6)) * 32u + kBlock32[(y >> 3) & 3u][(x >> 3) & 7u]) << 6) + column32(x, y);
        }
        uint32_t at16(uint32_t pages, uint32_t x, uint32_t y)
        {
            return ((((y >> 6) * pages + (x >> 6)) * 32u + kBlock16[(y >> 3) & 7u][(x >> 4) & 3u]) << 7) + column16(x, y);
        }
        uint32_t at8(uint32_t pages, uint32_t x, uint32_t y)
        {
            return ((((y >> 6) * pages + (x >> 7)) * 32u + kBlock32[(y >> 4) & 3u][(x >> 4) & 7u]) << 8) + column8(x, y);
        }
        uint32_t at4(uint32_t pages, uint32_t x, uint32_t y)
        {
            return ((((y >> 7) * pages + (x >> 7)) * 32u + kBlock16[(y >> 4) & 7u][(x >> 5) & 3u]) << 9) + column4(x, y);
        }

        uint64_t g_textures = 0; // so far: their keys

        struct Picture
        {
            std::shared_ptr<const Texture> texture;
            bool clear = false;
        };
        // A raster as RenderWare stores it for the PS2: its size and depth, then packets for the GS: the texels' upload (0x50
        // bytes of registers, its width and height at +0x20, then the pixels), then the palette's.
        Picture picture(const Bytes &b, const Chunk &native)
        {
            Chunk last; // (the first structure is the platform and the filter, the raster the last one)
            for (const Chunk &c : chunks(b, native))
                if (c.type == kStruct)
                    last = c;
            const std::vector<Chunk> inner = chunks(b, last);
            if (inner.size() < 2)
                throw std::runtime_error("a texture without its raster");
            const size_t head = inner[0].at, data = inner[1].at;
            const uint32_t w = b.word(head), h = b.word(head + 4), depth = b.word(head + 8), texels = b.word(head + 48);
            if (w == 0 || h == 0 || w > 1024 || h > 1024)
                throw std::runtime_error("a texture of an unknown size");
            const uint32_t upW = b.word(data + 0x20), upH = b.word(data + 0x24);
            if (upW > 1024 || upH > 1024)
                throw std::runtime_error("a texture of an unknown size");
            auto t = std::make_shared<Texture>();
            t->width = w;
            t->height = h;
            t->rgba.resize(size_t(w) * h);
            if (depth == 32)
                std::memcpy(t->rgba.data(), b.at(data + 0x50, size_t(w) * h * 4), size_t(w) * h * 4);
            else if (depth == 4 || depth == 8)
            {
                const uint32_t pages = std::max(1u, (w + 127) / 128); // (as wide in the upload's pages, 64 pixels each)
                std::vector<uint8_t> memory((size_t(std::max(1u, (h + 127) / 64)) * pages + 1) * 8192);
                if (depth == 4)
                    for (uint32_t y = 0; y < upH; ++y)
                        for (uint32_t x = 0; x < upW; ++x)
                        {
                            const size_t to = size_t(at16(pages, x, y)) * 2;
                            if (to + 2 <= memory.size())
                                std::memcpy(memory.data() + to, b.at(data + 0x50 + (size_t(y) * upW + x) * 2, 2), 2);
                        }
                else
                    for (uint32_t y = 0; y < upH; ++y)
                        for (uint32_t x = 0; x < upW; ++x)
                        {
                            const size_t to = size_t(at32(pages, x, y)) * 4;
                            if (to + 4 <= memory.size())
                                std::memcpy(memory.data() + to, b.at(data + 0x50 + (size_t(y) * upW + x) * 4, 4), 4);
                        }
                const size_t palette = data + texels + 0x50;
                std::array<uint32_t, 256> colours{};
                for (uint32_t i = 0; i < (depth == 4 ? 16u : 256u); ++i) // (CSM1: 16 wide, a big one's middle rows changed round)
                    colours[i] = b.word(palette + 4 * size_t(depth == 4 ? i : (i & 0xE7u) | (i & 8u) << 1 | (i & 16u) >> 1));
                for (uint32_t y = 0; y < h; ++y)
                    for (uint32_t x = 0; x < w; ++x)
                    {
                        const uint32_t p = depth == 4 ? at4(pages, x, y) : at8(pages, x, y);
                        const uint8_t v = memory.at(depth == 4 ? p >> 1 : p);
                        t->rgba[size_t(y) * w + x] = colours[depth == 4 ? (v >> ((p & 1u) * 4)) & 15u : v];
                    }
            }
            else
                throw std::runtime_error("a texture of an unknown depth");
            Picture made;
            made.clear = std::any_of(t->rgba.begin(), t->rgba.end(), [](uint32_t c) { return (c >> 24) < 0x78u; });
            t->key = 0x52494E4700000000ull + ++g_textures;
            t->version = t->key;
            t->asset = true;
            made.texture = std::move(t);
            return made;
        }

        // ---- Models --------------------------------------------------------------------------------------------------------
        Matrix product(const Matrix &a, const Matrix &b) // a, then b
        {
            Matrix r;
            for (int i = 0; i < 4; ++i)
                for (int j = 0; j < 3; ++j)
                    r.m[i][j] = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j] + (i == 3 ? b.m[3][j] : 0.0f);
            return r;
        }
        Matrix inverse(const Matrix &a) // a turn and a place
        {
            Matrix r;
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j)
                    r.m[i][j] = a.m[j][i];
            for (int j = 0; j < 3; ++j)
                r.m[3][j] = -(a.m[3][0] * r.m[0][j] + a.m[3][1] * r.m[1][j] + a.m[3][2] * r.m[2][j]);
            return r;
        }

        // A mesh's packet: DMA tags, then VIF code: batches of vertices, each four or five arrays at the places 0 (position),
        // 1 (texture), 2 (colour), 3 (normal), 4 (weights, the bone's number + 1 in each one's bits 2-9), run by an MSCAL.
        void readMesh(const Bytes &b, size_t at, size_t bytes, Mesh &mesh)
        {
            Bytes code;
            const auto add = [&](size_t from, size_t count) {
                const uint8_t *p = b.at(from, count);
                code.insert(code.end(), p, p + count);
            };
            for (size_t p = at; p + 16 <= at + bytes;)
            {
                const uint32_t tag = b.word(p), id = (tag >> 28) & 7u;
                const size_t count = size_t(tag & 0xFFFFu) * 16, address = size_t(b.word(p + 4) & 0x7FFFFFFFu) * 16;
                add(p + 8, 8);
                p += 16;
                if (id == 3) // REF: the data elsewhere in the packet (numbered in quadwords in the file)
                {
                    if (address + count > bytes)
                        throw std::runtime_error("a mesh's data past its end");
                    add(at + address, count);
                    continue;
                }
                if (id != 1 && id != 6 && id != 7)
                    throw std::runtime_error("a mesh with an unknown packet");
                add(p, count);
                p += count;
                if (id != 1)
                    break;
            }
            struct
            {
                size_t at[5] = {};
                uint32_t count = 0;
                bool has[5] = {};
            } batch;
            const auto run = [&] {
                if (batch.count == 0)
                    return;
                if (!batch.has[0])
                    throw std::runtime_error("a mesh without positions");
                const uint32_t first = uint32_t(mesh.vertices.size());
                for (uint32_t i = 0; i < batch.count; ++i)
                {
                    Vertex v{};
                    v.x = code.real(batch.at[0] + i * 12);
                    v.y = code.real(batch.at[0] + i * 12 + 4);
                    v.z = code.real(batch.at[0] + i * 12 + 8);
                    if (batch.has[1])
                    {
                        v.u = code.real(batch.at[1] + i * 8);
                        v.v = code.real(batch.at[1] + i * 8 + 4);
                    }
                    if (batch.has[3])
                    {
                        const uint8_t *n = code.at(batch.at[3] + i * 3, 3);
                        v.nx = float(int8_t(n[0])) / 127.0f;
                        v.ny = float(int8_t(n[1])) / 127.0f;
                        v.nz = float(int8_t(n[2])) / 127.0f;
                    }
                    v.weight[0] = 1.0f;
                    if (batch.has[4])
                    {
                        float sum = 0;
                        for (int k = 0; k < 4; ++k)
                        {
                            const uint32_t w = code.word(batch.at[4] + i * 16 + 4 * size_t(k)), bone = (w & 0x3FFu) >> 2;
                            v.weight[k] = bone ? std::bit_cast<float>(w & ~0x3FFu) : 0.0f;
                            v.bone[k] = uint8_t(bone ? bone - 1 : 0);
                            sum += v.weight[k];
                        }
                        for (float &w : v.weight)
                            w = sum > 0 ? w / sum : 0.0f;
                        if (sum <= 0)
                            v.weight[0] = 1.0f;
                    }
                    mesh.vertices.push_back(v);
                }
                const auto same = [&](uint32_t i, uint32_t j) {
                    const Vertex &p = mesh.vertices[i], &q = mesh.vertices[j];
                    return p.x == q.x && p.y == q.y && p.z == q.z;
                };
                for (uint32_t i = first; i + 2 < first + batch.count; ++i) // a strip, its joins empty triangles
                    if (!same(i, i + 1) && !same(i + 1, i + 2) && !same(i, i + 2))
                        mesh.triangles.insert(mesh.triangles.end(), {i, i + 1, i + 2});
                batch = {};
            };
            for (size_t p = 0; p + 4 <= code.size();)
            {
                const uint32_t c = code.word(p), command = (c >> 24) & 0x7Fu;
                p += 4;
                if (command == 0x14 || command == 0x15 || command == 0x17)
                    run();
                else if (command == 0x20) // STMASK
                    p += 4;
                else if (command == 0x30 || command == 0x31) // STROW, STCOL
                    p += 16;
                else if (command >= 0x60)
                {
                    const uint32_t count = ((c >> 16) & 0xFFu) ? (c >> 16) & 0xFFu : 256u, slot = c & 0x3FFu;
                    const uint32_t parts = ((command >> 2) & 3u) + 1u, size = 4u >> (command & 3u);
                    if ((command & 3u) == 3u)
                        throw std::runtime_error("a mesh of an unknown format");
                    static constexpr uint32_t kBytes[5] = {12, 8, 0, 3, 16};
                    if (slot < 5 && (kBytes[slot] == 0 || kBytes[slot] == parts * size))
                    {
                        batch.at[slot] = p;
                        batch.has[slot] = true;
                        batch.count = slot == 0 ? count : batch.count;
                    }
                    code.at(p, size_t(count) * parts * size);
                    p += (size_t(count) * parts * size + 3) & ~size_t(3);
                }
            }
            run();
        }

        struct Model
        {
            std::vector<Frame> frames;
            std::vector<int> ids;   // each frame's node id (-1: not of the skeleton)
            std::vector<int> nodes; // the skeleton's order -> frames
            std::vector<Part> parts;
        };
        Model model(const std::string &name)
        {
            const Bytes b = file("model/" + name);
            std::map<std::string, Picture> pictures;
            Model made;
            for (const Chunk &top : chunks(b, 0, b.size()))
            {
                if (top.type == kTextureDictionary)
                    for (const Chunk &t : chunks(b, top))
                    {
                        if (t.type != kTextureNative)
                            continue;
                        if (const Chunk named = need(b, t, kString); true)
                            pictures[b.text(named.at, named.bytes)] = picture(b, t);
                    }
                if (top.type != kClump || !made.frames.empty())
                    continue;
                // The frames: a matrix and a parent each; their node ids, and the skeleton's order, in their extensions.
                const Chunk list = need(b, top, kFrameList), table = need(b, list, kStruct);
                const uint32_t count = b.word(table.at);
                if (count > 256)
                    throw std::runtime_error("a model of too many frames");
                std::vector<int> order;
                for (uint32_t i = 0; i < count; ++i)
                {
                    Frame f;
                    const size_t at = table.at + 4 + size_t(i) * 56;
                    for (int r = 0; r < 4; ++r)
                        for (int k = 0; k < 3; ++k)
                            f.local.m[r][k] = b.real(at + 4 * size_t(r * 3 + k));
                    f.parent = int32_t(b.word(at + 48));
                    if (f.parent >= int(i))
                        throw std::runtime_error("a model whose frames are not in order");
                    made.frames.push_back(f);
                    made.ids.push_back(-1);
                }
                uint32_t frame = 0;
                for (const Chunk &e : chunks(b, list))
                {
                    if (e.type != kExtension)
                        continue;
                    const std::vector<Chunk> plugins = chunks(b, e);
                    if (const Chunk *anim = find(plugins, kHAnim); anim && frame < count)
                    {
                        made.ids[frame] = int32_t(b.word(anim->at + 4));
                        const uint32_t bones = b.word(anim->at + 8);
                        for (uint32_t i = 0; i < bones && i < 256; ++i)
                            order.push_back(int32_t(b.word(anim->at + 20 + size_t(i) * 12)));
                    }
                    ++frame;
                }
                for (const int id : order)
                {
                    const auto it = std::find(made.ids.begin(), made.ids.end(), id);
                    if (it == made.ids.end())
                        throw std::runtime_error("a skeleton's node without its frame");
                    made.nodes.push_back(int(it - made.ids.begin()));
                }
                for (const Chunk &g : chunks(b, need(b, top, kGeometryList)))
                {
                    if (g.type != kGeometry)
                        continue;
                    Part part;
                    std::vector<std::string> materials;
                    for (const Chunk &m : chunks(b, need(b, g, kMaterialList)))
                    {
                        if (m.type != kMaterial)
                            continue;
                        const std::vector<Chunk> inside = chunks(b, m);
                        const Chunk *t = find(inside, kTexture);
                        const Chunk named = t ? need(b, *t, kString) : Chunk{};
                        materials.push_back(t ? b.text(named.at, named.bytes) : std::string());
                    }
                    const Chunk extension = need(b, g, kExtension), bins = need(b, extension, kBinMesh), native = need(b, extension, kNativeData);
                    const std::vector<Chunk> plugins = chunks(b, extension);
                    if (const Chunk *skin = find(plugins, kSkin))
                    {
                        const size_t at = skin->at + 16; // (a structure's head, then the platform)
                        const uint32_t bones = *b.at(at, 1), used = *b.at(at + 1, 1);
                        if (bones != made.nodes.size())
                            throw std::runtime_error("a skin of another skeleton");
                        for (uint32_t i = 0; i < bones; ++i)
                        {
                            Matrix m;
                            for (int r = 0; r < 4; ++r)
                                for (int k = 0; k < 3; ++k)
                                    m.m[r][k] = b.real(at + 4 + used + size_t(i) * 64 + 4 * size_t(r * 4 + k));
                            part.bind.push_back(m);
                            part.node.push_back(made.nodes[i]);
                        }
                    }
                    else
                        throw std::runtime_error("a model without a skin");
                    const uint32_t meshes = b.word(bins.at + 4);
                    size_t at = native.at + 16;
                    for (uint32_t i = 0; i < meshes; ++i)
                    {
                        const uint32_t bytes = b.word(at), material = b.word(bins.at + 12 + size_t(i) * 8 + 4);
                        at += 8;
                        Mesh mesh;
                        if (material < materials.size())
                            if (const auto it = pictures.find(materials[material]); it != pictures.end())
                                mesh.texture = it->second.texture, mesh.clear = it->second.clear;
                        b.at(at, bytes);
                        readMesh(b, at, bytes, mesh);
                        at += bytes;
                        for (const Vertex &v : mesh.vertices)
                            for (const uint8_t bone : v.bone)
                                if (bone >= part.bind.size())
                                    throw std::runtime_error("a vertex on no bone");
                        part.meshes.push_back(std::move(mesh));
                    }
                    made.parts.push_back(std::move(part));
                }
            }
            if (made.frames.empty())
                throw std::runtime_error("no model in " + name);
            return made;
        }
        std::vector<Matrix> placed(const std::vector<Frame> &frames)
        {
            std::vector<Matrix> all;
            for (const Frame &f : frames)
                all.push_back(f.parent < 0 ? f.local : product(f.local, all[size_t(f.parent)]));
            return all;
        }

        // ---- Motions (.nmt) ------------------------------------------------------------------------------------------------
        // A header (its length in seconds at +4, the table's place at +0x24); the table: the bones' number at +6, the tracks'
        // places at +12 (from the table): the ninja's way, a turn, the hips' place, then each bone's turn. A track: its keys'
        // number at +2, then 16 bytes a key from +8: four 16-bit values (4096: 1), the frame it is at (a place's at +6).
        std::vector<Key> track(const Bytes &b, size_t table, uint32_t i, bool place)
        {
            const size_t at = table + b.word(table + 12 + size_t(i) * 4);
            const uint32_t count = b.half(at + 2);
            std::vector<Key> keys;
            for (uint32_t k = 0; k < count; ++k)
            {
                Key key;
                const size_t from = at + 8 + size_t(k) * 16;
                for (int j = 0; j < 4; ++j)
                    key.value[j] = float(int16_t(b.half(from + size_t(j) * 2))) / (place ? 1.0f : 4096.0f);
                key.at = float(b.half(from + (place ? 6 : 8)));
                keys.push_back(key);
            }
            if (keys.empty())
                throw std::runtime_error("a motion's track without keys");
            return keys;
        }
        void sample(const std::vector<Key> &keys, float at, bool turn, float out[4])
        {
            size_t i = 0;
            while (i + 1 < keys.size() && keys[i + 1].at <= at)
                ++i;
            const Key &a = keys[i], &b = keys[std::min(i + 1, keys.size() - 1)];
            const float between = b.at > a.at ? std::clamp((at - a.at) / (b.at - a.at), 0.0f, 1.0f) : 0.0f;
            float way = 1;
            if (turn && a.value[0] * b.value[0] + a.value[1] * b.value[1] + a.value[2] * b.value[2] + a.value[3] * b.value[3] < 0)
                way = -1;
            for (int j = 0; j < 4; ++j)
                out[j] = a.value[j] + (b.value[j] * way - a.value[j]) * between;
        }
    } // namespace

    void useDisc(const std::string &path) { g_path = path; }

    std::shared_ptr<const Character> load(int number)
    {
        try
        {
            static Bytes models, motions, characters, actions; // the tables, read once
            if (actions.empty())
            {
                models = file("model/mdlfile.bin");
                motions = file("motion/mtnfile.bin");
                characters = file("chara/chdata.bin");
                actions = file("chara/act2mtn.bin");
            }
            // His record: the body's model, his row of motions, two heads (the second the finer one: a few have only the first).
            const size_t record = size_t(number) * 252;
            const auto field = [&](size_t i) { return int(characters.get<int16_t>(record + i * 2)); };
            const int row = field(1), head = field(3) >= 0 ? field(3) : field(2);
            const int idle = actions.get<int16_t>((size_t(row) * 518 + 1) * 2); // the row's first action
            Model body = model(listed(models, field(0)));
            auto made = std::make_shared<Character>();
            made->frames = std::move(body.frames);
            for (size_t i = 0; i < made->frames.size(); ++i)
                if (body.ids[i] >= 0 && body.ids[i] < int(made->turns.size()))
                    made->frames[i].track = body.ids[i];
            const std::vector<Matrix> bind = placed(made->frames);
            for (size_t i = 0; i < made->frames.size(); ++i)
            {
                if (made->frames[i].track == 0)
                    made->scale = bind[i].m[3][1] / 4096.0f; // the hips' height in the motions: 4096 standing
                if (made->frames[i].track == 10)
                    made->neck = int(i);
            }
            made->parts = std::move(body.parts);
            if (head >= 0 && made->neck >= 0)
            {
                Model h = model(listed(models, head));
                const Matrix off = inverse(bind[size_t(made->neck)]); // the head stands where the body's neck is
                for (const Matrix &m : placed(h.frames))
                    made->headFrames.push_back(product(m, off));
                for (Part &p : h.parts)
                {
                    for (int &node : p.node)
                        node = -1 - node; // (the head's own frames)
                    made->parts.push_back(std::move(p));
                }
            }
            const Bytes motion = file("motion/" + listed(motions, idle));
            const size_t table = motion.word(0x24);
            if (motion.half(table + 6) < made->turns.size())
                throw std::runtime_error("a motion of fewer bones");
            made->length = motion.real(4) * 60.0f;
            made->height = track(motion, table, 2, true);
            for (uint32_t i = 0; i < made->turns.size(); ++i)
                made->turns[i] = track(motion, table, 3 + i, false);
            return made;
        }
        catch (const std::exception &e)
        {
            std::fprintf(stderr, "[shino:models] character %d: %s\n", number, e.what());
            return nullptr;
        }
    }

    void pose(const Character &c, float at, std::vector<std::vector<Matrix>> &bones)
    {
        if (c.length > 0)
            at = std::fmod(at, c.length);
        static thread_local std::vector<Matrix> now;
        now.clear();
        for (const Frame &f : c.frames)
        {
            Matrix m = f.local;
            if (f.track >= 0)
            {
                float q[4];
                sample(c.turns[size_t(f.track)], at, true, q);
                const float n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
                const float x = q[0] / n, y = q[1] / n, z = q[2] / n, w = q[3] / n;
                m.m[0] = {1 - 2 * (y * y + z * z), 2 * (x * y + w * z), 2 * (x * z - w * y)};
                m.m[1] = {2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x)};
                m.m[2] = {2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y)};
                if (f.track == 0)
                {
                    float p[4];
                    sample(c.height, at, false, p);
                    m.m[3] = {p[0] * c.scale, p[1] * c.scale, p[2] * c.scale};
                }
            }
            now.push_back(f.parent < 0 ? m : product(m, now[size_t(f.parent)]));
        }
        bones.resize(c.parts.size());
        for (size_t p = 0; p < c.parts.size(); ++p)
        {
            const Part &part = c.parts[p];
            bones[p].resize(part.bind.size());
            for (size_t i = 0; i < part.bind.size(); ++i)
                bones[p][i] = part.node[i] >= 0 ? product(part.bind[i], now[size_t(part.node[i])])
                                                : product(part.bind[i], product(c.headFrames[size_t(-1 - part.node[i])], now[size_t(c.neck)]));
        }
    }
}
