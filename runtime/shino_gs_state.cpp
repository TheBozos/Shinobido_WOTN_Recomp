// Shinobido's GS translator: the registers the game's GIF packets set, its primitives drawn natively, its image
// transfers kept for the textures.
//
// Bring-up path (docs/RECOMP_NOTES.md, "Drawing"): the 2D the game sends as GIF packets (movies' frames, menus, text,
// fades) is drawn from the packets themselves. The textures are decoded from a copy of the GS local memory the image
// transfers fill (the GS's block and column arrangement for each format), keyed by TEX0. Only the draws into the
// frame buffer being displayed are shown; draws into other buffers (render-to-texture) are counted. The 3D, drawn by
// the VU1 programs, is not here.
#include "shino_gs.h"
#include "shino_between.h"
#include "shino_camera.h"
#include "shino_port.h"
#include "shino_menu.h"
#include "bozo/render/renderer.h"
#include "bozo/hash.h"
#include "bozo/xxh3.h"
#include "bozo/render/pcsx2_names.h"
#include "bozo/render/texture.h"
#include "shino_texture_dump.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <immintrin.h>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <optional>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace shino::gs
{
    namespace
    {
        using bozo::render::Material;
        using bozo::render::Texture;
        using bozo::render::Vertex;

        // ---- The GS local memory (4 MB) and its arrangements -----------------------------------------------------
        std::vector<uint32_t> g_mem(1u << 20);
        std::array<uint32_t, 512> g_pageGeneration{}; // per 8 KB page, bumped by every write into it
        uint32_t g_generation = 1;

        constexpr uint8_t kBlock32[4][8] = {{0, 1, 4, 5, 16, 17, 20, 21}, {2, 3, 6, 7, 18, 19, 22, 23},
                                            {8, 9, 12, 13, 24, 25, 28, 29}, {10, 11, 14, 15, 26, 27, 30, 31}};
        constexpr uint8_t kBlock16[8][4] = {{0, 2, 8, 10},    {1, 3, 9, 11},    {4, 6, 12, 14},   {5, 7, 13, 15},
                                            {16, 18, 24, 26}, {17, 19, 25, 27}, {20, 22, 28, 30}, {21, 23, 29, 31}};
        constexpr uint8_t kBlock16S[8][4] = {{0, 2, 16, 18},  {1, 3, 17, 19},   {8, 10, 24, 26},  {9, 11, 25, 27},
                                             {4, 6, 20, 22},  {5, 7, 21, 23},   {12, 14, 28, 30}, {13, 15, 29, 31}};
        constexpr uint8_t kColumn32[8][8] = {{0, 1, 4, 5, 8, 9, 12, 13},         {2, 3, 6, 7, 10, 11, 14, 15},
                                             {16, 17, 20, 21, 24, 25, 28, 29},   {18, 19, 22, 23, 26, 27, 30, 31},
                                             {32, 33, 36, 37, 40, 41, 44, 45},   {34, 35, 38, 39, 42, 43, 46, 47},
                                             {48, 49, 52, 53, 56, 57, 60, 61},   {50, 51, 54, 55, 58, 59, 62, 63}};
        constexpr uint8_t kColumn16[8][16] = {
            {0, 2, 8, 10, 16, 18, 24, 26, 1, 3, 9, 11, 17, 19, 25, 27},
            {4, 6, 12, 14, 20, 22, 28, 30, 5, 7, 13, 15, 21, 23, 29, 31},
            {32, 34, 40, 42, 48, 50, 56, 58, 33, 35, 41, 43, 49, 51, 57, 59},
            {36, 38, 44, 46, 52, 54, 60, 62, 37, 39, 45, 47, 53, 55, 61, 63},
            {64, 66, 72, 74, 80, 82, 88, 90, 65, 67, 73, 75, 81, 83, 89, 91},
            {68, 70, 76, 78, 84, 86, 92, 94, 69, 71, 77, 79, 85, 87, 93, 95},
            {96, 98, 104, 106, 112, 114, 120, 122, 97, 99, 105, 107, 113, 115, 121, 123},
            {100, 102, 108, 110, 116, 118, 124, 126, 101, 103, 109, 111, 117, 119, 125, 127}};
        constexpr uint8_t kColumn8[16][16] = {
            {0, 4, 16, 20, 32, 36, 48, 52, 2, 6, 18, 22, 34, 38, 50, 54},
            {8, 12, 24, 28, 40, 44, 56, 60, 10, 14, 26, 30, 42, 46, 58, 62},
            {33, 37, 49, 53, 1, 5, 17, 21, 35, 39, 51, 55, 3, 7, 19, 23},
            {41, 45, 57, 61, 9, 13, 25, 29, 43, 47, 59, 63, 11, 15, 27, 31},
            {96, 100, 112, 116, 64, 68, 80, 84, 98, 102, 114, 118, 66, 70, 82, 86},
            {104, 108, 120, 124, 72, 76, 88, 92, 106, 110, 122, 126, 74, 78, 90, 94},
            {65, 69, 81, 85, 97, 101, 113, 117, 67, 71, 83, 87, 99, 103, 115, 119},
            {73, 77, 89, 93, 105, 109, 121, 125, 75, 79, 91, 95, 107, 111, 123, 127},
            {128, 132, 144, 148, 160, 164, 176, 180, 130, 134, 146, 150, 162, 166, 178, 182},
            {136, 140, 152, 156, 168, 172, 184, 188, 138, 142, 154, 158, 170, 174, 186, 190},
            {161, 165, 177, 181, 129, 133, 145, 149, 163, 167, 179, 183, 131, 135, 147, 151},
            {169, 173, 185, 189, 137, 141, 153, 157, 171, 175, 187, 191, 139, 143, 155, 159},
            {224, 228, 240, 244, 192, 196, 208, 212, 226, 230, 242, 246, 194, 198, 210, 214},
            {232, 236, 248, 252, 200, 204, 216, 220, 234, 238, 250, 254, 202, 206, 218, 222},
            {193, 197, 209, 213, 225, 229, 241, 245, 195, 199, 211, 215, 227, 231, 243, 247},
            {201, 205, 217, 221, 233, 237, 249, 253, 203, 207, 219, 223, 235, 239, 251, 255}};
        constexpr uint16_t kColumn4[16][32] = {
            {0, 8, 32, 40, 64, 72, 96, 104, 2, 10, 34, 42, 66, 74, 98, 106, 4, 12, 36, 44, 68, 76, 100, 108, 6, 14, 38, 46, 70, 78, 102, 110},
            {16, 24, 48, 56, 80, 88, 112, 120, 18, 26, 50, 58, 82, 90, 114, 122, 20, 28, 52, 60, 84, 92, 116, 124, 22, 30, 54, 62, 86, 94, 118, 126},
            {65, 73, 97, 105, 1, 9, 33, 41, 67, 75, 99, 107, 3, 11, 35, 43, 69, 77, 101, 109, 5, 13, 37, 45, 71, 79, 103, 111, 7, 15, 39, 47},
            {81, 89, 113, 121, 17, 25, 49, 57, 83, 91, 115, 123, 19, 27, 51, 59, 85, 93, 117, 125, 21, 29, 53, 61, 87, 95, 119, 127, 23, 31, 55, 63},
            {192, 200, 224, 232, 128, 136, 160, 168, 194, 202, 226, 234, 130, 138, 162, 170, 196, 204, 228, 236, 132, 140, 164, 172, 198, 206, 230, 238, 134, 142, 166, 174},
            {208, 216, 240, 248, 144, 152, 176, 184, 210, 218, 242, 250, 146, 154, 178, 186, 212, 220, 244, 252, 148, 156, 180, 188, 214, 222, 246, 254, 150, 158, 182, 190},
            {129, 137, 161, 169, 193, 201, 225, 233, 131, 139, 163, 171, 195, 203, 227, 235, 133, 141, 165, 173, 197, 205, 229, 237, 135, 143, 167, 175, 199, 207, 231, 239},
            {145, 153, 177, 185, 209, 217, 241, 249, 147, 155, 179, 187, 211, 219, 243, 251, 149, 157, 181, 189, 213, 221, 245, 253, 151, 159, 183, 191, 215, 223, 247, 255},
            {256, 264, 288, 296, 320, 328, 352, 360, 258, 266, 290, 298, 322, 330, 354, 362, 260, 268, 292, 300, 324, 332, 356, 364, 262, 270, 294, 302, 326, 334, 358, 366},
            {272, 280, 304, 312, 336, 344, 368, 376, 274, 282, 306, 314, 338, 346, 370, 378, 276, 284, 308, 316, 340, 348, 372, 380, 278, 286, 310, 318, 342, 350, 374, 382},
            {321, 329, 353, 361, 257, 265, 289, 297, 323, 331, 355, 363, 259, 267, 291, 299, 325, 333, 357, 365, 261, 269, 293, 301, 327, 335, 359, 367, 263, 271, 295, 303},
            {337, 345, 369, 377, 273, 281, 305, 313, 339, 347, 371, 379, 275, 283, 307, 315, 341, 349, 373, 381, 277, 285, 309, 317, 343, 351, 375, 383, 279, 287, 311, 319},
            {448, 456, 480, 488, 384, 392, 416, 424, 450, 458, 482, 490, 386, 394, 418, 426, 452, 460, 484, 492, 388, 396, 420, 428, 454, 462, 486, 494, 390, 398, 422, 430},
            {464, 472, 496, 504, 400, 408, 432, 440, 466, 474, 498, 506, 402, 410, 434, 442, 468, 476, 500, 508, 404, 412, 436, 444, 470, 478, 502, 510, 406, 414, 438, 446},
            {385, 393, 417, 425, 449, 457, 481, 489, 387, 395, 419, 427, 451, 459, 483, 491, 389, 397, 421, 429, 453, 461, 485, 493, 391, 399, 423, 431, 455, 463, 487, 495},
            {401, 409, 433, 441, 465, 473, 497, 505, 403, 411, 435, 443, 467, 475, 499, 507, 405, 413, 437, 445, 469, 477, 501, 509, 407, 415, 439, 447, 471, 479, 503, 511}};

        // Every table a permutation (a mistyped entry would scramble textures silently).
        template <class T, size_t R, size_t C> void checkPermutation(const T (&t)[R][C], const char *name)
        {
            std::vector<int> seen(R * C, 0);
            for (size_t r = 0; r < R; ++r)
                for (size_t c = 0; c < C; ++c)
                {
                    if (t[r][c] >= R * C || seen[t[r][c]]++)
                        throw std::runtime_error(std::string("GS table not a permutation: ") + name);
                }
        }
        struct TableCheck
        {
            TableCheck()
            {
                checkPermutation(kBlock32, "block32");
                checkPermutation(kBlock16, "block16");
                checkPermutation(kBlock16S, "block16S");
                checkPermutation(kColumn32, "column32");
                checkPermutation(kColumn16, "column16");
                checkPermutation(kColumn8, "column8");
                checkPermutation(kColumn4, "column4");
            }
        } g_tableCheck;

        // Addresses: CT32 words, CT16 halfwords, T8 bytes, T4 nibbles; bp in 64-word blocks, bw in 64-pixel units.
        inline uint32_t addr32(uint32_t bp, uint32_t bw, uint32_t x, uint32_t y)
        {
            const uint32_t block = bp + ((y >> 5) * bw << 5) + ((x >> 6) << 5) + kBlock32[(y >> 3) & 3][(x >> 3) & 7];
            return ((block << 6) + kColumn32[y & 7][x & 7]) & 0xFFFFFu;
        }
        inline uint32_t addr16(uint32_t bp, uint32_t bw, uint32_t x, uint32_t y, bool s)
        {
            const uint32_t b = s ? kBlock16S[(y >> 3) & 7][(x >> 4) & 3] : kBlock16[(y >> 3) & 7][(x >> 4) & 3];
            const uint32_t block = bp + ((y >> 6) * bw << 5) + ((x >> 6) << 5) + b;
            return ((block << 7) + kColumn16[y & 7][x & 15]) & 0x1FFFFFu;
        }
        inline uint32_t addr8(uint32_t bp, uint32_t bw, uint32_t x, uint32_t y)
        {
            const uint32_t block = bp + ((y >> 6) * ((bw + 1) >> 1) << 5) + ((x >> 7) << 5) + kBlock32[(y >> 4) & 3][(x >> 4) & 7];
            return ((block << 8) + kColumn8[y & 15][x & 15]) & 0x3FFFFFu;
        }
        inline uint32_t addr4(uint32_t bp, uint32_t bw, uint32_t x, uint32_t y)
        {
            const uint32_t block = bp + ((y >> 7) * ((bw + 1) >> 1) << 5) + ((x >> 7) << 5) + kBlock16[(y >> 4) & 7][(x >> 5) & 3];
            return ((block << 9) + kColumn4[y & 15][x & 31]) & 0x7FFFFFu;
        }

        uint8_t *memBytes() { return reinterpret_cast<uint8_t *>(g_mem.data()); }
        uint64_t g_changes = 0; // values changed in the local memory, all told (texture()'s quick check)
        void touch(uint32_t wordAddress)
        {
            g_pageGeneration[(wordAddress >> 11) & 511] = g_generation;
            ++g_changes;
        }

        // A pixel of format psm written / read (the value in the format's own bits). A page is marked changed only when
        // a value in it does change: the game uploads its textures again each frame, and the same bytes keep their
        // decoded textures (texture()).
        void writePixel(uint32_t psm, uint32_t bp, uint32_t bw, uint32_t x, uint32_t y, uint32_t v)
        {
            auto put32 = [](uint32_t a, uint32_t value) {
                if (g_mem[a] != value)
                {
                    g_mem[a] = value;
                    touch(a);
                }
            };
            switch (psm)
            {
            case 0x00: case 0x30: put32(addr32(bp, bw, x, y), v); break;
            case 0x01: case 0x31: { const uint32_t a = addr32(bp, bw, x, y); put32(a, (g_mem[a] & 0xFF000000u) | (v & 0xFFFFFFu)); break; }
            case 0x02: case 0x0A: case 0x32: case 0x3A:
            {
                const uint32_t a = addr16(bp, bw, x, y, psm == 0x0A || psm == 0x3A);
                uint16_t &h = reinterpret_cast<uint16_t *>(g_mem.data())[a];
                if (h != static_cast<uint16_t>(v))
                {
                    h = static_cast<uint16_t>(v);
                    touch(a >> 1);
                }
                break;
            }
            case 0x13:
            {
                const uint32_t a = addr8(bp, bw, x, y);
                if (memBytes()[a] != static_cast<uint8_t>(v))
                {
                    memBytes()[a] = static_cast<uint8_t>(v);
                    touch(a >> 2);
                }
                break;
            }
            case 0x14:
            {
                const uint32_t a = addr4(bp, bw, x, y);
                uint8_t &b = memBytes()[a >> 1];
                const uint8_t n = (a & 1) ? static_cast<uint8_t>((b & 0x0F) | (v << 4)) : static_cast<uint8_t>((b & 0xF0) | (v & 0x0F));
                if (b != n)
                {
                    b = n;
                    touch(a >> 3);
                }
                break;
            }
            case 0x1B: { const uint32_t a = addr32(bp, bw, x, y); put32(a, (g_mem[a] & 0x00FFFFFFu) | (v << 24)); break; }
            case 0x24: { const uint32_t a = addr32(bp, bw, x, y); put32(a, (g_mem[a] & ~0x0F000000u) | ((v & 15u) << 24)); break; }
            case 0x2C: { const uint32_t a = addr32(bp, bw, x, y); put32(a, (g_mem[a] & ~0xF0000000u) | ((v & 15u) << 28)); break; }
            default: break;
            }
        }
        uint32_t readPixel(uint32_t psm, uint32_t bp, uint32_t bw, uint32_t x, uint32_t y)
        {
            switch (psm)
            {
            case 0x00: case 0x01: case 0x30: case 0x31: return g_mem[addr32(bp, bw, x, y)];
            case 0x02: case 0x0A: case 0x32: case 0x3A:
                return reinterpret_cast<const uint16_t *>(g_mem.data())[addr16(bp, bw, x, y, psm == 0x0A || psm == 0x3A)];
            case 0x13: return memBytes()[addr8(bp, bw, x, y)];
            case 0x14: { const uint32_t a = addr4(bp, bw, x, y); return (memBytes()[a >> 1] >> ((a & 1) * 4)) & 15u; }
            case 0x1B: return g_mem[addr32(bp, bw, x, y)] >> 24;
            case 0x24: return (g_mem[addr32(bp, bw, x, y)] >> 24) & 15u;
            case 0x2C: return g_mem[addr32(bp, bw, x, y)] >> 28;
            default: return 0;
            }
        }

        // ---- Whole blocks of an upload (CT32 8 x 8, CT16 16 x 8 pixels: 256 bytes), with SSE2 ---------------------
        // The column arrangement in a block (kColumn32 / kColumn16): a CT32 row's pixel pairs are 8-byte runs, two
        // rows interleaved by 8 bytes; a CT16 row's pixels p and p + 8 alternate, two rows interleaved the same way.
        // So a block is a few unpacks of its rows. `rows` points at the block's top-left pixel, `stride` the upload's
        // row in bytes. Each 16 bytes compared with what is there before it is stored: whether any changed.
        inline bool storeChanged(uint8_t *to, __m128i value, bool changed)
        {
            const __m128i old = _mm_loadu_si128(reinterpret_cast<const __m128i *>(to));
            const bool differs = _mm_movemask_epi8(_mm_cmpeq_epi8(old, value)) != 0xFFFF;
            _mm_storeu_si128(reinterpret_cast<__m128i *>(to), value);
            return changed || differs;
        }
        bool writeBlock32(uint8_t *block, const uint8_t *rows, uint32_t stride)
        {
            bool changed = false;
            for (uint32_t r = 0; r < 8; r += 2)
            {
                const uint8_t *a = rows + r * stride, *b = a + stride;
                const __m128i a0 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(a)); // pixels 0-3
                const __m128i a1 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(a + 16)); // 4-7
                const __m128i b0 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(b));
                const __m128i b1 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(b + 16));
                uint8_t *to = block + r * 32; // words 16 * (r / 2): rows r, r + 1
                changed = storeChanged(to, _mm_unpacklo_epi64(a0, b0), changed);       // words 0-3: p0 p1 of both
                changed = storeChanged(to + 16, _mm_unpackhi_epi64(a0, b0), changed);  // 4-7: p2 p3
                changed = storeChanged(to + 32, _mm_unpacklo_epi64(a1, b1), changed);  // 8-11: p4 p5
                changed = storeChanged(to + 48, _mm_unpackhi_epi64(a1, b1), changed);  // 12-15: p6 p7
            }
            return changed;
        }
        bool writeBlock16(uint8_t *block, const uint8_t *rows, uint32_t stride)
        {
            bool changed = false;
            for (uint32_t r = 0; r < 8; r += 2)
            {
                const uint8_t *a = rows + r * stride, *b = a + stride;
                const __m128i a0 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(a)); // pixels 0-7
                const __m128i a1 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(a + 16)); // 8-15
                const __m128i b0 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(b));
                const __m128i b1 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(b + 16));
                const __m128i alo = _mm_unpacklo_epi16(a0, a1), ahi = _mm_unpackhi_epi16(a0, a1); // p0 p8 p1 p9 ...
                const __m128i blo = _mm_unpacklo_epi16(b0, b1), bhi = _mm_unpackhi_epi16(b0, b1);
                uint8_t *to = block + r * 32; // halfwords 32 * (r / 2)
                changed = storeChanged(to, _mm_unpacklo_epi64(alo, blo), changed);
                changed = storeChanged(to + 16, _mm_unpackhi_epi64(alo, blo), changed);
                changed = storeChanged(to + 32, _mm_unpacklo_epi64(ahi, bhi), changed);
                changed = storeChanged(to + 48, _mm_unpackhi_epi64(ahi, bhi), changed);
            }
            return changed;
        }
        // The two against the tables, at start-up (a wrong unpack would scramble every texture silently).
        struct BlockWriterCheck
        {
            BlockWriterCheck()
            {
                alignas(16) uint8_t got[256], want[256];
                uint8_t src[16 * 64];
                for (uint32_t i = 0; i < sizeof(src); ++i)
                    src[i] = static_cast<uint8_t>(i * 7 + (i >> 8) * 13);
                std::memset(got, 0, sizeof(got));
                writeBlock32(got, src, 64);
                for (uint32_t r = 0; r < 8; ++r)
                    for (uint32_t c = 0; c < 8; ++c)
                        std::memcpy(want + 4 * kColumn32[r][c], src + r * 64 + 4 * c, 4);
                if (std::memcmp(got, want, 256) != 0)
                    throw std::runtime_error("GS upload: CT32 block writer does not match the column table");
                std::memset(got, 0, sizeof(got));
                writeBlock16(got, src, 64);
                for (uint32_t r = 0; r < 8; ++r)
                    for (uint32_t c = 0; c < 16; ++c)
                        std::memcpy(want + 2 * kColumn16[r][c], src + r * 64 + 2 * c, 2);
                if (std::memcmp(got, want, 256) != 0)
                    throw std::runtime_error("GS upload: CT16 block writer does not match the column table");
            }
        } g_blockWriterCheck;

        // ---- The registers ------------------------------------------------------------------------------------
        struct Context
        {
            uint64_t tex0 = 0, tex1 = 0, clamp = 0, xyoffset = 0, scissor = 0, alpha = 0, test = 0, frame = 0, zbuf = 0;
        };
        struct State
        {
            uint64_t prim = 0, prmode = 0, prmodecont = 1, rgbaq = 0, texa = 0, fogcol = 0, texclut = 0;
            uint64_t bitbltbuf = 0, trxpos = 0, trxreg = 0;
            float s = 0, t = 0, q = 1;
            uint32_t u = 0, v = 0, fog = 0xFF;
            Context ctx[2];
        } g_s;

        struct GsVertex
        {
            float x, y, u, v, q;
            uint32_t z, rgba, fog;
        };
        // The primitive's vertices so far (at most three kept: a strip's last two, a fan's first and last).
        struct VertexQueue
        {
            GsVertex v[4];
            uint32_t n = 0;
            size_t size() const { return n; }
            void clear() { n = 0; }
            GsVertex *data() { return v; }
            void push_back(const GsVertex &x) { v[n++] = x; }
            void eraseAt(uint32_t i) // spelled out (GCC made the loop a memmove call)
            {
                if (i == 0 && n > 1)
                    v[0] = v[1];
                if (i <= 1 && n > 2)
                    v[1] = v[2];
                if (n > 3)
                    v[2] = v[3];
                --n;
            }
        } g_queue;

        // ---- Textures -----------------------------------------------------------------------------------------
        struct Cached
        {
            std::shared_ptr<Texture> texture;
            uint32_t generation = 0;
        };
        std::unordered_map<uint64_t, Cached> g_textures;
        std::unordered_map<uint64_t, std::shared_ptr<Texture>> g_byContent; // by the hash of the bytes decoded
        uint64_t g_decodes = 0;
        uint64_t g_lookups = 0, g_hashes = 0, g_hashedBytes = 0; // SHINO_PROFILE: lookUpTexture's work

        uint32_t expand16(uint32_t c, uint64_t texa)
        {
            const uint32_t r = (c & 31u) << 3, g = ((c >> 5) & 31u) << 3, b = ((c >> 10) & 31u) << 3;
            const bool aemZero = ((texa >> 15) & 1u) && (c & 0x7FFFu) == 0;
            const uint32_t a = aemZero ? 0u : ((c & 0x8000u) ? (texa >> 32) & 0xFFu : texa & 0xFFu);
            return r | g << 8 | b << 16 | a << 24;
        }
        // A decoded texel as the renderer takes it: the GS's alpha as it is (0x80 opaque; its shader scales it, as
        // bozo::render::Texture says). Scaled to 255 here before, a texel's alpha counted twice: half-transparent smoke
        // and dust drawn near opaque, and passing alpha tests the GS fails.
        uint32_t toRgba8(uint32_t c) { return c; }

        // The texture TEX0 names, decoded from the local memory (cached until a page it spans is written).
        std::shared_ptr<Texture> lookUpTexture(uint64_t tex0);
        // Whether a texture at this block is a picture the game draws (a displayed frame buffer, or a FRAME it drew
        // into), not its art: texture upscaling and texture packs leave it alone (Texture::asset).
        bool drawnPicture(uint32_t tbp);
        uint64_t g_assets = 0, g_pictures = 0; // decodes of each kind (the stats line)
        // The newest page generation over where the texture TEX0 names may read: its rows at its buffer width, its
        // palette's page.
        uint32_t textureGeneration(uint64_t tex0)
        {
            const uint32_t tbp = tex0 & 0x3FFFu, tbw = (tex0 >> 14) & 0x3Fu, psm = (tex0 >> 20) & 0x3Fu;
            const uint32_t tw = std::min<uint32_t>(1u << ((tex0 >> 26) & 0xFu), 1024u);
            const uint32_t th = std::min<uint32_t>(1u << ((tex0 >> 30) & 0xFu), 1024u);
            const uint32_t cbp = (tex0 >> 37) & 0x3FFFu;
            const bool indexed = psm == 0x13 || psm == 0x14 || psm == 0x1B || psm == 0x24 || psm == 0x2C;
            uint32_t generation = 0;
            const uint32_t bpp = psm == 0x14 || psm == 0x24 || psm == 0x2C ? 4 : psm == 0x13 || psm == 0x1B ? 8 : (psm == 0x02 || psm == 0x0A) ? 16 : 32;
            const uint32_t width = std::max(tw, std::max(tbw, 1u) * 64u);
            const uint32_t bytes = width * th * bpp / 8 + 8192;
            for (uint32_t p = tbp / 32; p <= (tbp * 256 + bytes) / 8192 && p < 512; ++p)
                generation = std::max(generation, g_pageGeneration[p]);
            if (indexed)
                generation = std::max(generation, g_pageGeneration[(cbp / 32) & 511]);
            return generation;
        }

        // The font's and the brush's sizes drawn since the last flip (drawnTextures).
        std::vector<std::shared_ptr<const Texture>> g_drawn;
        void noteDrawn(const std::shared_ptr<Texture> &t)
        {
            if (!t || !((t->width == 1024 && t->height == 256) || (t->width == 256 && t->height == 16)) || g_drawn.size() >= 8)
                return;
            if (std::find(g_drawn.begin(), g_drawn.end(), t) == g_drawn.end())
                g_drawn.push_back(t);
        }

        const std::shared_ptr<Texture> &texture(uint64_t tex0)
        {
            // The textures used lately (a 3D frame alternates between a few): one is still good while nothing was
            // written since, or nothing in its pages (the generation over them the same: the uploads between draws go
            // elsewhere, mostly).
            struct Recent
            {
                uint64_t tex0 = ~0ull, texa = ~0ull, changes = ~0ull;
                uint32_t generation = 0;
                std::shared_ptr<Texture> texture;
            };
            static std::array<Recent, 64> recent;
            Recent &r = recent[(tex0 ^ (tex0 >> 14) ^ (tex0 >> 37) ^ g_s.texa) & 63u];
            if (r.texture && r.tex0 == tex0 && r.texa == g_s.texa)
            {
                if (r.changes == g_changes)
                {
                    noteDrawn(r.texture);
                    return r.texture;
                }
                if (textureGeneration(tex0) == r.generation)
                {
                    r.changes = g_changes;
                    noteDrawn(r.texture);
                    return r.texture;
                }
            }
            r.texture = lookUpTexture(tex0);
            r.tex0 = tex0;
            r.texa = g_s.texa;
            r.changes = g_changes;
            r.generation = textureGeneration(tex0);
            noteDrawn(r.texture);
            return r.texture;
        }
        // The name PCSX2 gives the texture (bozo/render/pcsx2_names.h), so that a texture pack made for PCSX2 is found
        // (docs/TEXTURE_PACKS.md): of its blocks or its texels in the local memory, and of the palette's colours it uses.
        // The game draws with no REGION_CLAMP or REGION_REPEAT and no mip levels, so a name is of the whole texture.
        bozo::render::Pcsx2Name pcsx2Name(uint64_t tex0, const std::array<uint32_t, 256> &palette, uint32_t entries)
        {
            const uint32_t tbp = tex0 & 0x3FFFu, buffer = std::max<uint32_t>((tex0 >> 14) & 0x3Fu, 1u), psm = (tex0 >> 20) & 0x3Fu;
            const uint32_t tw = std::min<uint32_t>(1u << ((tex0 >> 26) & 0xFu), 1024u);
            const uint32_t th = std::min<uint32_t>(1u << ((tex0 >> 30) & 0xFu), 1024u);
            static std::vector<uint8_t> bytes; // what is hashed, in one piece
            bytes.clear();
            if (bozo::render::Pcsx2Name::hashedByBlocks(tex0))
            {
                const uint32_t bw = psm == 0x14 ? 32u : psm == 0x13 ? 16u : 8u, bh = bw == 8u ? 8u : 16u;
                for (uint32_t y = 0; y < th; y += bh)
                    for (uint32_t x = 0; x < tw; x += bw)
                    {
                        const uint32_t at = psm == 0x14   ? addr4(tbp, buffer, x, y) / 2u
                                            : psm == 0x13 ? addr8(tbp, buffer, x, y)
                                                          : addr32(tbp, buffer, x, y) * 4u;
                        const uint8_t *block = memBytes() + (at & 0x3FFF00u);
                        bytes.insert(bytes.end(), block, block + 256);
                    }
            }
            else
                for (uint32_t y = 0; y < th; ++y)
                    for (uint32_t x = 0; x < tw; ++x)
                    {
                        const uint32_t p = readPixel(psm, tbp, buffer, x, y);
                        if (entries)
                        {
                            bytes.push_back(static_cast<uint8_t>(p));
                            continue;
                        }
                        uint32_t c = p;
                        if (psm == 0x01 || psm == 0x31)
                            c = (p & 0xFFFFFFu) | (((g_s.texa >> 15) & 1u) && (p & 0xFFFFFFu) == 0 ? 0u : uint32_t(g_s.texa & 0xFFu) << 24);
                        else if (psm != 0x00 && psm != 0x30)
                            c = expand16(p, g_s.texa);
                        const auto *raw = reinterpret_cast<const uint8_t *>(&c);
                        bytes.insert(bytes.end(), raw, raw + 4);
                    }
            bozo::render::Pcsx2Name name;
            name.texture = bozo::hash::xxh3_64(bytes.data(), bytes.size());
            name.palette = entries ? bozo::hash::xxh3_64(palette.data(), entries * 4u) : 0u;
            name.format = bozo::render::Pcsx2Name::formatOf(tex0, g_s.texa);
            return name;
        }

        std::shared_ptr<Texture> lookUpTexture(uint64_t tex0)
        {
            ++g_lookups;
            const uint32_t tbp = tex0 & 0x3FFFu, tbw = (tex0 >> 14) & 0x3Fu, psm = (tex0 >> 20) & 0x3Fu;
            const uint32_t tw = std::min<uint32_t>(1u << ((tex0 >> 26) & 0xFu), 1024u);
            const uint32_t th = std::min<uint32_t>(1u << ((tex0 >> 30) & 0xFu), 1024u);
            const uint32_t cbp = (tex0 >> 37) & 0x3FFFu, cpsm = (tex0 >> 51) & 0xFu, csa = (tex0 >> 56) & 0x1Fu;
            const bool indexed = psm == 0x13 || psm == 0x14 || psm == 0x1B || psm == 0x24 || psm == 0x2C;
            const uint32_t generation = textureGeneration(tex0);
            const uint32_t bpp = psm == 0x14 || psm == 0x24 || psm == 0x2C ? 4 : psm == 0x13 || psm == 0x1B ? 8 : (psm == 0x02 || psm == 0x0A) ? 16 : 32;
            const uint64_t key = (tex0 & 0x7FFFFFFFFFull) | (indexed ? (tex0 & 0x1FFFFFE000000000ull) : 0) | uint64_t(g_s.texa & 1) << 63;
            Cached &c = g_textures[key ^ (g_s.texa >> 32) * 0x9E3779B97F4A7C15ull];
            if (c.texture && c.generation == generation)
                return c.texture;
            prof::Scope timed(prof::Decode);
            // The palette's colours (the 16 or 256 the texture uses).
            std::array<uint32_t, 256> palette{};
            const uint32_t entries = indexed ? (bpp == 4 ? 16u : 256u) : 0u;
            if (indexed)
            {
                const uint32_t offset = bpp == 4 ? csa * 16 : 0;
                for (uint32_t i = 0; i < entries; ++i)
                {
                    uint32_t x, y;
                    bozo::render::csm1Position((i + offset) & 0xFFu, x, y);
                    const uint32_t raw = cpsm == 0x00 || cpsm == 0x01 ? readPixel(0x00, cbp, 1, x, y)
                                                                       : expand16(readPixel(cpsm == 0x0A ? 0x0A : 0x02, cbp, 1, x, y), g_s.texa);
                    palette[i] = cpsm == 0x01 ? (raw & 0xFFFFFFu) | 0x80000000u : raw;
                }
            }
            // The same picture decoded before (a texture the game streams through a shared area, swapped back in): the
            // bytes it reads and its palette's colours, hashed.
            // Exactly the GS blocks (256 bytes each) the texture's pixels are in: a texture streamed in next to it, in the
            // same pages, leaves its hash (and its decoded copy) alone.
            // Seeded with what the decoded picture depends on besides the bytes: the format, the size, the palette's
            // format and offset, TEXA; not where the texture is (the game streams the same texture into different slots).
            ++g_hashes;
            const uint64_t shape = uint64_t(psm) | uint64_t(tw) << 8 | uint64_t(th) << 20 |
                                   (indexed ? uint64_t(cpsm) << 32 | uint64_t(csa) << 36 | uint64_t((tex0 >> 55) & 1u) << 41 : 0);
            uint64_t content = shape * 0xC2B2AE3D27D4EB4Full ^ (g_s.texa * 0x9E3779B97F4A7C15ull);
            {
                const bool t32 = psm == 0x00 || psm == 0x01 || psm == 0x1B || psm == 0x24 || psm == 0x2C || psm == 0x30 || psm == 0x31;
                const bool t16 = psm == 0x02 || psm == 0x0A || psm == 0x32 || psm == 0x3A;
                const uint32_t bw = t32 ? 8 : t16 ? 16 : psm == 0x13 ? 16 : 32, bh = t32 || t16 ? 8 : 16;
                const uint32_t buffer = std::max(tbw, 1u);
                for (uint32_t by = 0; by < th; by += bh)
                    for (uint32_t bx = 0; bx < tw; bx += bw)
                    {
                        const uint32_t at = t32 ? addr32(tbp, buffer, bx, by) * 4u
                                            : t16 ? addr16(tbp, buffer, bx, by, psm == 0x0A || psm == 0x3A) * 2u
                                            : psm == 0x13 ? addr8(tbp, buffer, bx, by)
                                                          : addr4(tbp, buffer, bx, by) / 2u;
                        content = bozo::hash::xxh64(memBytes() + (at & 0x3FFF00u), 256, content);
                        g_hashedBytes += 256;
                    }
            }
            if (indexed) // the colours used, not the palette area around them (other palettes change there)
                content = bozo::hash::xxh64(palette.data(), entries * 4u, content);
            if (auto known = g_byContent.find(content); known != g_byContent.end())
            {
                c.texture = known->second;
                c.generation = generation;
                return c.texture;
            }
            auto t = std::make_shared<Texture>();
            t->width = tw;
            t->height = th;
            t->key = key;
            t->version = ++g_decodes;
            // The game's art (its uploads), which texture upscaling and the player's texture pack may replace
            // (docs/TEXTURE_PACKS.md); not a frame buffer or a picture the game drew.
            t->asset = !drawnPicture(tbp);
            ++(t->asset ? g_assets : g_pictures);
            t->rgba.resize(size_t(tw) * th);
            // The texels, one loop per format (readPixel's switch out of the loop).
            const uint32_t buffer = std::max(tbw, 1u);
            const uint64_t texa = g_s.texa;
            auto decode = [&](auto read) {
                uint32_t *out = t->rgba.data();
                for (uint32_t y = 0; y < th; ++y)
                    for (uint32_t x = 0; x < tw; ++x)
                    {
                        uint32_t c32;
                        const uint32_t p = read(x, y);
                        if (indexed)
                            c32 = palette[p & 0xFFu];
                        else if (psm == 0x00)
                            c32 = p;
                        else if (psm == 0x01)
                            c32 = (p & 0xFFFFFFu) | ((((texa >> 15) & 1u) && (p & 0xFFFFFFu) == 0) ? 0u : (uint32_t(texa & 0xFFu) << 24));
                        else
                            c32 = expand16(p, texa);
                        *out++ = toRgba8(c32);
                    }
            };
            const uint16_t *mem16 = reinterpret_cast<const uint16_t *>(g_mem.data());
            const uint8_t *mem8 = memBytes();
            switch (psm)
            {
            case 0x00: case 0x01: case 0x30: case 0x31: decode([&](uint32_t x, uint32_t y) { return g_mem[addr32(tbp, buffer, x, y)]; }); break;
            case 0x02: case 0x32: decode([&](uint32_t x, uint32_t y) { return uint32_t(mem16[addr16(tbp, buffer, x, y, false)]); }); break;
            case 0x0A: case 0x3A: decode([&](uint32_t x, uint32_t y) { return uint32_t(mem16[addr16(tbp, buffer, x, y, true)]); }); break;
            case 0x13: decode([&](uint32_t x, uint32_t y) { return uint32_t(mem8[addr8(tbp, buffer, x, y)]); }); break;
            case 0x14: decode([&](uint32_t x, uint32_t y) { const uint32_t a = addr4(tbp, buffer, x, y); return (uint32_t(mem8[a >> 1]) >> ((a & 1) * 4)) & 15u; }); break;
            default: decode([&](uint32_t x, uint32_t y) { return readPixel(psm, tbp, buffer, x, y); }); break;
            }
            // The Hideout menus' English "NEW" badge (issue #82): its picture on the disc is not clear around the pin (black
            // at 18 of 128) and the word (cream at 21), so the board behind shows its two boxes; the other languages' are
            // clear there. Known by its palette; its name for a texture pack stays the disc's.
            constexpr uint32_t kBadgeBlack = 0x12040404u, kBadgeCream = 0x15BBD2E1u;
            const auto has = [&](uint32_t colour) { return std::find(palette.begin(), palette.begin() + entries, colour) != palette.begin() + entries; };
            if (indexed && tw == 64 && th == 64 && has(kBadgeBlack) && has(kBadgeCream))
                for (uint32_t &texel : t->rgba)
                    if (texel == toRgba8(kBadgeBlack) || texel == toRgba8(kBadgeCream))
                        texel = 0u;
            c.texture = t;
            c.generation = generation;
            if (g_byContent.size() >= 4096)
                g_byContent.clear();
            g_byContent.emplace(content, t);
            if (t->asset)
                t->pcsx2 = pcsx2Name(tex0, palette, entries).key();
            // SHINO_TEXTURE_DUMP: the art as PNGs named for a texture pack (shino_texture_dump.h)
            if (static const bool s_dump = texdump::enabled(); s_dump && t->asset)
                texdump::note(*t, tex0, g_s.texa, pcsx2Name(tex0, palette, entries).text());
            // SHINO_DUMP_TEXTURES=<flip>: each texture decoded from that flip on, raw RGBA as build/tex/<tex0>_<w>x<h>.rgba
            if (static const char *d = std::getenv("SHINO_DUMP_TEXTURES"); d && gs::flips() >= static_cast<uint64_t>(std::atoll(d)))
            {
                char name[96];
                std::snprintf(name, sizeof(name), "build/tex/%016llx_%ux%u.rgba", (unsigned long long)tex0, tw, th);
                if (FILE *f = std::fopen(name, "wb"))
                {
                    std::fwrite(t->rgba.data(), 4, t->rgba.size(), f);
                    std::fclose(f);
                }
            }
            return t;
        }

        // ---- Image transfers (host to local) -------------------------------------------------------------------
        struct Image
        {
            uint32_t psm = 0, bp = 0, bw = 1, x0 = 0, y0 = 0, w = 0, h = 0, x = 0, y = 0;
            bool active = false;
            uint32_t carry = 0, carryBits = 0; // CT24's three-byte pixels across quadwords
            std::vector<uint8_t> data;         // the transfer's quadwords, written when complete (imageData)
            uint32_t need = 0;                 // its bytes
        } g_image;

        std::array<uint64_t, 64> g_uploadBytes{}, g_uploadCount{}; // by PSM (the report)
        uint64_t g_uploadsByBlock = 0, g_uploadsByRow = 0, g_uploadsByPixel = 0;
        uint64_t g_blocksCompared = 0, g_blocksChanged = 0; // SHINO_PROFILE: the block path's work

        void imagePixel(uint32_t value)
        {
            Image &im = g_image;
            if (im.y >= im.h)
                return;
            writePixel(im.psm, im.bp, im.bw, im.x0 + im.x, im.y0 + im.y, value);
            if (++im.x == im.w)
            {
                im.x = 0;
                ++im.y;
            }
        }

        // ---- The frame's draws, by the frame buffer they go into ----------------------------------------------------
        struct Batch
        {
            Material material;
            std::shared_ptr<const Texture> texture;
            uint32_t first = 0, count = 0; // its vertices in the renderer's frame being built (appendVertices)
            uint64_t made = 0; // the material's serial (emit): batches with the same one and texture merge
            // A native draw's batch (nativeTriangles): object-space vertices and their matrix to window pixels; the
            // others are window pixels already (an identity matrix).
            bool native = false;
            std::array<float, 16> matrix{};
            // A native draw's object (nativeObject): its number this frame and its kind, 0 none; some of its vertices, for
            // the frames between the game's (between::pair).
            uint32_t object = 0;
            uint64_t kind = 0;
            float corners[between::kCorners][3] = {};
            uint32_t cornerCount = 0;
            std::vector<Vertex> behind; // its triangles cut or left out at the camera's near plane, whole (keepsBehind)
            std::vector<uint32_t> numbers; // a posed object's: each triangle's in it (keepsPoses)
            // The characters' soft edges (softEdges): a character's draw; a draw they wait through, a character's or a
            // solid one (his sword comes between his parts); the faint pixels of one, which wait; the draw whose soft
            // edges are left for then, by the game's own alpha reference (0: none left).
            bool character = false, waited = false, soft = false;
            uint8_t softFrom = 0;
        };
        std::unordered_map<uint32_t, std::vector<Batch>> g_frameDraws; // FRAME.FBP -> draws in order
        // The object the native draws belong to (nativeObject): its number this frame (0: none) and its kind.
        uint32_t g_object = 0, g_objects = 0;
        uint64_t g_objectKind = 0;
        bool g_objectPosed = false;
        std::vector<std::array<float, 16>> g_toObject; // by the object's number less one: the world to its space (0s: not given)
        // The posed objects' triangles not drawn this frame (hiddenTriangles), by object: their ids are its body's.
        struct Hidden
        {
            uint32_t object = 0, count = 0; // triangles
        };
        std::vector<Hidden> g_hidden;
        std::vector<Vertex> g_hiddenVertices;
        std::vector<uint32_t> g_hiddenNumbers;
        // The frame's vertices are made straight into the renderer's frame being built (Renderer::appendVertices): a
        // batch is a range of them, drawn at the flip (drawRange) without a copy; a two-pass draw's batches share one.
        bozo::render::Renderer &g_renderer = bozo::render::Renderer::instance();
        std::map<std::string, uint64_t> g_survey;                      // SHINO_SURVEY
        uint32_t g_displayFbp = 0;                                     // the frame buffer shown last
        uint64_t g_prims = 0, g_offscreenPrims = 0, g_flips = 0, g_uploads = 0, g_checksum = 0xCBF29CE484222325ull;
        uint64_t g_nativeChecksum = 0xCBF29CE484222325ull; // SHINO_CHECKSUM: the native batches (gs::nativeTriangles)

        // The frame buffers the game displays (DISPFB's FBP, flip), as TEX0's block pointers: a texture there is a frame.
        std::array<uint32_t, 4> g_frameBuffers{~0u, ~0u, ~0u, ~0u};
        // A texture that is the other displayed frame buffer: the previous frame (the game blends it over the new one,
        // an afterimage, every frame of play). The renderer samples its copy of the frame presented last.
        bool samplesPreviousFrame(const Context &c, uint64_t attrs)
        {
            if (!((attrs >> 4) & 1u))
                return false;
            const uint32_t tbp = c.tex0 & 0x3FFFu, psm = (c.tex0 >> 20) & 0x3Fu, target = (c.frame & 0x1FFu) * 32u;
            if ((psm != 0x00 && psm != 0x01) || tbp == target)
                return false;
            for (const uint32_t b : g_frameBuffers)
                if (b == tbp)
                    return true;
            return false;
        }

        bool drawnPicture(uint32_t tbp)
        {
            if (tbp % 32u)
                return false;
            if (std::find(g_frameBuffers.begin(), g_frameBuffers.end(), tbp) != g_frameBuffers.end())
                return true;
            return g_frameDraws.count(tbp / 32u) != 0;
        }

        // A textured draw whose texture is the frame buffer it draws into (TEX0's TBP its FRAME's, 32-bit): the GS reads
        // the frame as it is at each primitive (the Hideout's glow: the scene blended onto itself shifted by 2 pixels).
        // The renderer draws on the GPU, the local memory there not holding the picture: the draw samples a copy of the
        // frame drawn so far (Material::sampleTarget), its u, v in GS pixels.
        bool samplesOwnFrame(const Context &c, uint64_t attrs)
        {
            if (!((attrs >> 4) & 1u))
                return false;
            const uint32_t tbp = c.tex0 & 0x3FFFu, psm = (c.tex0 >> 20) & 0x3Fu;
            return (psm == 0x00 || psm == 0x01) && tbp == (c.frame & 0x1FFu) * 32u;
        }

        Material material(const Context &c, uint64_t attrs)
        {
            Material m;
            m.textured = (attrs >> 4) & 1u;
            // Untextured: the GS draws the vertex colour as it is (0xff full), not as a modulation (0x80 neutral)
            m.directColour = !m.textured;
            if (samplesPreviousFrame(c, attrs))
            {
                m.fromFrame = 1;
                m.source = Material::kPreviousFrame;
            }
            else if (samplesOwnFrame(c, attrs))
                m.sampleTarget = true;
            // FRAME's FBMSK: a channel all of whose 8 bits are masked is not written (the game's depth-only draws mask
            // all 32: textured, about 16 a frame in play).
            const uint32_t fbmsk = static_cast<uint32_t>(c.frame >> 32);
            m.colourMask = 0;
            for (uint32_t channel = 0; channel < 4; ++channel)
                if (((fbmsk >> (8 * channel)) & 0xFFu) != 0xFFu)
                    m.colourMask |= static_cast<uint8_t>(1u << channel);
            // TEST's ZTE / ZTST (GEQUAL, GREATER; ALWAYS no test; NEVER is not drawn, emit), ZBUF's ZMSK.
            const uint32_t ztst = ((c.test >> 16) & 1u) ? uint32_t(c.test >> 17) & 3u : 1u;
            m.depthTest = ztst >= 2;
            m.depthGreater = ztst == 3;
            m.depthWrite = !((c.zbuf >> 32) & 1u);
            m.tex0 = c.tex0;
            m.alphaBlend = (attrs >> 6) & 1u;
            m.blend = m.alphaBlend ? bozo::render::blendOf(c.alpha) : Material::Blend::Opaque; // PRIM.ABE off: no blending
            const uint64_t test = c.test;
            m.alphaTest = test & 1u;
            if (m.alphaTest)
            {
                m.alphaRef = static_cast<uint8_t>((test >> 4) & 0xFFu);
                using F = Material::AlphaFunc;
                static const F funcs[8] = {F::Never, F::Always, F::Less, F::LessEqual, F::Equal, F::GreaterEqual, F::Greater, F::NotEqual};
                m.alphaFunc = funcs[(test >> 1) & 7u];
            }
            using TF = Material::TextureFunction;
            static const TF tfx[4] = {TF::Modulate, TF::Decal, TF::Highlight, TF::Highlight2};
            m.textureFunction = tfx[(c.tex0 >> 35) & 3u];
            m.textureAlpha = (c.tex0 >> 34) & 1u;
            m.clampU = (c.clamp & 3u) == 1u;
            m.clampV = ((c.clamp >> 2) & 3u) == 1u;
            m.nearest = ((c.tex1 >> 5) & 1u) == 0u;
            m.useQ = ((attrs >> 4) & 1u) && !((attrs >> 8) & 1u); // textured with STQ
            // PRIM.FGE: the colour goes toward FOGCOL by 1 - F / 255 (each vertex's F, from XYZF or FOG), after the
            // texture function and before blending, as the GS does
            m.fog = (attrs >> 5) & 1u;
            m.fogColour = m.fog ? static_cast<uint32_t>(g_s.fogcol & 0xFFFFFFu) : 0u;
            return m;
        }

        // A primitive's vertices in GS screen coordinates (over 16) as native triangles.
        // What a primitive's vertices are made with (PRIM's attributes and the context): its texture (or the previous
        // frame's size), U / V's scale. The texture's size is a power of two, so U / 16 / width is U times the exact
        // 1 / (16 x width): the same bits, no division.
        struct Maker
        {
            const Context *c = nullptr;
            uint64_t attrs = 0;
            bool textured = false, fst = false, gouraud = false, previousFrame = false, ownFrame = false;
            const std::shared_ptr<Texture> *tex = nullptr;
            float su = 1.0f, sv = 1.0f, tw = 1.0f, th = 1.0f;
            Vertex operator()(const GsVertex &g, uint32_t colour) const
            {
                Vertex r;
                r.x = g.x;
                r.y = g.y;
                r.z = float(g.z); // GS Z, larger nearer (Screen::depthMax from ZBUF's format)
                r.rgba = colour;
                r.fog = float(g.fog) * (1.0f / 255.0f); // F (drawn when PRIM.FGE is set)
                if (fst)
                {
                    r.u = g.u * su;
                    r.v = g.v * sv;
                }
                else
                {
                    // STQ: S / Q, T / Q at the vertex and Q for the renderer to interpolate them in perspective
                    // (Material::useQ), as the GS does; divided and interpolated linearly, a floor's texture smears.
                    const float q = g.q != 0.0f ? g.q : 1.0f;
                    r.u = g.u / q;
                    r.v = g.v / q;
                    r.q = q;
                    if (ownFrame) // across the frame's texture (TW, TH) in GS pixels
                    {
                        r.u *= tw;
                        r.v *= th;
                    }
                }
                return r;
            }
        };
        Maker makerFor(uint64_t attrs)
        {
            static const std::shared_ptr<Texture> none;
            Maker m;
            m.attrs = attrs;
            m.c = &g_s.ctx[(attrs >> 9) & 1u];
            m.textured = (attrs >> 4) & 1u;
            m.fst = (attrs >> 8) & 1u;
            m.gouraud = (attrs >> 3) & 1u;
            m.previousFrame = samplesPreviousFrame(*m.c, attrs);
            m.ownFrame = !m.previousFrame && samplesOwnFrame(*m.c, attrs);
            m.tex = m.textured && !m.previousFrame && !m.ownFrame ? &texture(m.c->tex0) : &none; // no copy a primitive
            const std::shared_ptr<Texture> &tex = *m.tex;
            if (m.ownFrame) // u, v in GS pixels (UV: 1/16 pixel; STQ: scaled by TEX0's size in the maker)
            {
                m.tw = float(1u << ((m.c->tex0 >> 26) & 0xFu));
                m.th = float(1u << ((m.c->tex0 >> 30) & 0xFu));
                m.su = m.sv = 1.0f / 16.0f;
            }
            else if (m.fst)
            {
                // The texture's size: decoded, or TEX0's for the previous frame (u, v across the frame, 0 to 1).
                const float tw = tex ? float(tex->width) : m.previousFrame ? float(1u << ((m.c->tex0 >> 26) & 0xFu)) : 1.0f;
                const float th = tex ? float(tex->height) : m.previousFrame ? float(1u << ((m.c->tex0 >> 30) & 0xFu)) : 1.0f;
                m.su = 1.0f / (16.0f * tw);
                m.sv = 1.0f / (16.0f * th);
            }
            return m;
        }

        // The draw's materials from the registers they are made of: made again only when one of those changed. The
        // alpha test's failing pixels (TEST.AFAIL): KEEP drops them; FB_ONLY still writes their colour (not Z),
        // ZB_ONLY their Z (not the colour), RGB_ONLY their RGB: a second pass with the opposite test.
        struct Made
        {
            uint64_t in[9] = {~0ull, ~0ull, ~0ull, ~0ull, ~0ull, ~0ull, ~0ull, ~0ull, ~0ull};
            Material pass, fail;
            bool drawPass = true, twoPass = false;
            uint8_t softFrom = 0; // a character's soft edges: the game's alpha reference (softEdges)
            uint64_t serial = 0; // even: the pass, odd: the failing pixels
        } g_made;

        // A character's hair, fringes and ties: textures with soft edges, drawn in the order of the model's parts. Their
        // pixels from half opaque on write their depth (TEST: GEQUAL 0x40, those under it their colour alone), so what is
        // behind a soft edge and drawn after it, another lock of hair, the blade, is hidden there, and the ground drawn
        // before shows through instead: thin light lines in the hair, a dark rim around what hangs before the blade, as on
        // the PlayStation 2 (issue #69). Here only the pixels as good as opaque are drawn in the parts' order. The others
        // blend over the characters once their parts are all drawn (softLast: at the next draw that may be seen through),
        // and then only is the depth of those from half opaque on written: they hide what is drawn after as before, but
        // not one another. SHINO_SOFT_EDGES=0: as the game.
        constexpr uint32_t kHiding = 0x78u;
        bool g_character = false; // the draw being placed is a character's
        bool softEdges(const Context &c, const Material &m, uint32_t alphaLo, uint32_t alphaHi)
        {
            static const bool off = [] { const char *v = std::getenv("SHINO_SOFT_EDGES"); return v && *v == '0'; }();
            return !off && m.alphaTest && m.alphaFunc == Material::AlphaFunc::GreaterEqual && m.alphaRef < kHiding && ((c.test >> 12) & 3u) == 1u &&
                   m.alphaBlend && m.depthWrite && m.depthTest && alphaLo < kHiding && alphaHi >= 0x80u; // (not one that fades as a whole)
        }
        void softLast(std::vector<Batch> &list) // the soft edges moved behind the draws they wait through
        {
            static std::vector<Batch> ordered, held, depths;
            if (std::none_of(list.begin(), list.end(), [](const Batch &b) { return b.soft; }))
                return;
            ordered.clear();
            held.clear();
            depths.clear();
            const auto release = [&] {
                std::move(held.begin(), held.end(), std::back_inserter(ordered));
                std::move(depths.begin(), depths.end(), std::back_inserter(ordered));
                held.clear();
                depths.clear();
            };
            // (a see-through one of the scene's between two of the characters' draws isn't the next: a part may come yet)
            const size_t last = static_cast<size_t>(std::find_if(list.rbegin(), list.rend(), [](const Batch &b) { return b.character; }).base() - list.begin());
            for (size_t i = 0; i < list.size(); ++i)
            {
                Batch &b = list[i];
                if (!b.waited && (!b.native || i >= last))
                    release();
                if (b.softFrom)
                {
                    depths.push_back(b);
                    depths.back().material.alphaRef = b.softFrom;
                    depths.back().material.colourMask = 0;
                }
                (b.soft ? held : ordered).push_back(std::move(b));
            }
            release();
            list.swap(ordered);
        }

        // Where a primitive's triangles go: its frame buffer's last batch (or last two: a two-pass draw), a new one when
        // the texture or the materials changed. False for ZTST NEVER (not drawn). The vectors stay good while no other
        // primitive is placed.
        // The alpha a texture's texels give, in the GS's units (0x80 opaque): the lowest and the highest, by its decode.
        std::pair<uint32_t, uint32_t> texelAlpha(const Texture &t)
        {
            static std::unordered_map<uint64_t, std::pair<uint32_t, uint32_t>> known;
            if (auto f = known.find(t.version); f != known.end())
                return f->second;
            uint32_t lo = 255, hi = 0;
            for (const uint32_t c : t.rgba)
            {
                lo = std::min(lo, c >> 24);
                hi = std::max(hi, c >> 24);
            }
            if (t.rgba.empty())
                lo = hi = 0x80;
            if (known.size() >= 8192)
                known.clear();
            return known[t.version] = {lo, hi};
        }
        // The source alpha a primitive can have (the alpha test's input): its vertices' alpha (lo, hi) through TCC and
        // TFX with the texture's texels (GS units, 0x80 one).
        std::pair<uint32_t, uint32_t> sourceAlpha(const Maker &m, uint32_t lo, uint32_t hi)
        {
            if (!m.textured)
                return {lo, hi};
            const Texture *t = m.tex ? m.tex->get() : nullptr;
            if (!t || m.previousFrame)
                return {0u, 255u};
            if (!((m.c->tex0 >> 34) & 1u)) // TCC RGB: the vertices' alpha
                return {lo, hi};
            const auto [tlo, thi] = texelAlpha(*t);
            switch ((m.c->tex0 >> 35) & 3u)
            {
            case 0: return {(tlo * lo) >> 7, std::min(255u, (thi * hi + 127u) >> 7)}; // MODULATE (the high end rounded up)
            case 2: return {std::min(255u, tlo + lo), std::min(255u, thi + hi)}; // HIGHLIGHT
            default: return {tlo, thi};                                          // DECAL, HIGHLIGHT2
            }
        }

        bool targetFor(const Maker &m, Batch *&into, Batch *&alsoInto, const std::array<float, 16> *matrix = nullptr,
                       uint32_t alphaLo = 0, uint32_t alphaHi = 255)
        {
            const Context &c = *m.c;
            into = alsoInto = nullptr;
            if (((c.test >> 16) & 1u) && ((c.test >> 17) & 3u) == 0u)
                return false; // ZTST NEVER
            const uint32_t fbp = c.frame & 0x1FFu;
            Made &made = g_made;
            const uint64_t soft = g_character && alphaLo < kHiding && alphaHi >= 0x80u ? 1u : 0u;
            const uint64_t in[9] = {c.tex0, c.tex1, c.clamp, c.alpha, c.test, c.zbuf, (m.attrs & 0x170u) | soft << 32, c.frame,
                                    (m.attrs & 0x20u) ? g_s.fogcol : 0u}; // (PRIM's TME, FGE, ABE, FST; FOGCOL when fogged)
            bool changed = false;
            for (int k = 0; k < 9; ++k)
                changed |= in[k] != made.in[k];
            if (changed)
            {
                std::memcpy(made.in, in, sizeof(in));
                made.serial += 2;
                made.pass = material(c, m.attrs);
                made.softFrom = soft && softEdges(c, made.pass, alphaLo, alphaHi) ? made.pass.alphaRef : 0u;
                if (made.softFrom)
                    made.pass.alphaRef = kHiding;
                const uint32_t afail = (c.test >> 12) & 3u;
                made.twoPass = made.pass.alphaTest && afail != 0u && made.pass.alphaFunc != Material::AlphaFunc::Always;
                made.drawPass = true;
                if (made.twoPass)
                {
                    using F = Material::AlphaFunc;
                    static const F opposite[8] = {F::Always, F::Never, F::GreaterEqual, F::Greater, F::NotEqual, F::Less, F::LessEqual, F::Equal};
                    Material &fail = made.fail;
                    fail = made.pass;
                    fail.alphaFunc = opposite[static_cast<uint32_t>(made.pass.alphaFunc)];
                    if (fail.alphaFunc == F::Always)
                        fail.alphaTest = false;
                    if (afail == 1u)
                        fail.depthWrite = false;
                    else if (afail == 2u)
                        fail.colourMask = 0;
                    else
                    {
                        fail.colourMask = 0x7u;
                        fail.depthWrite = false;
                    }
                    made.drawPass = made.pass.alphaFunc != F::Never;
                }
            }
            // (the frame buffer's list kept from the last primitive: the lists stay in the map from frame to frame)
            static uint32_t listFbp = ~0u;
            static std::vector<Batch> *listOf = nullptr;
            if (fbp != listFbp)
            {
                listOf = &g_frameDraws[fbp];
                listFbp = fbp;
            }
            auto &list = *listOf;
            const std::shared_ptr<Texture> &tex = *m.tex;
            // A batch grows only while its vertices are the last made (another frame buffer's draws between: a new one).
            const uint32_t end = g_renderer.builtVertices();
            auto same = [&](const Batch &b, uint64_t serial) {
                return !b.material.sampleTarget && b.made == serial && b.texture == tex && b.first + b.count == end && b.native == (matrix != nullptr) &&
                       (!matrix || (b.matrix == *matrix && b.object == g_object));
            };
            // (solid: opaque, or cut out by the alpha test, its depth written)
            const bool cutOut = made.pass.alphaTest && made.pass.alphaFunc == Material::AlphaFunc::GreaterEqual && made.pass.alphaRef >= 0x40u && alphaHi >= 0x80u;
            const bool waited = matrix && (g_character || ((alphaLo >= kHiding || cutOut) && made.pass.depthTest && made.pass.depthWrite));
            auto fresh = [&](const Material &material, uint64_t serial) {
                Batch b;
                b.material = material;
                if (matrix)
                {
                    b.native = true;
                    b.matrix = *matrix;
                    b.object = g_object;
                    b.kind = g_objectKind;
                    b.material.useQ = false; // the matrix gives the perspective
                }
                b.character = matrix && g_character;
                b.waited = waited;
                b.soft = made.softFrom && serial == made.serial + 1u;
                b.softFrom = b.soft ? 0u : made.softFrom;
                b.texture = tex;
                b.made = serial;
                b.first = end;
                list.push_back(std::move(b));
            };
            const size_t n = list.size();
            // A two-pass draw (TEST's AFAIL: the pixels failing the alpha test drawn otherwise): the GS takes each
            // primitive's passing and failing pixels together, primitive after primitive. A pair of batches grown over
            // several primitives draws all their passes, then all their fails: where they overlap, another picture (the
            // dust about a running character: each puff's opaque middle wrote its depth first and hid the soft edges of
            // the puffs drawn after it, a hard pale disc where PCSX2 shows a soft cloud). So a primitive whose alpha
            // (the source alpha's range) passes the test everywhere, or fails it everywhere, is one single-pass draw,
            // and one that can do both gets a pair of its own.
            int alphaOutcome = 0; // 1 all pass, -1 all fail, 0 either
            if (made.twoPass && made.drawPass)
            {
                using F = Material::AlphaFunc;
                const uint32_t ref = made.pass.alphaRef;
                auto passes = [&](uint32_t a) {
                    switch (made.pass.alphaFunc)
                    {
                    case F::Less: return a < ref;
                    case F::LessEqual: return a <= ref;
                    case F::Equal: return a == ref;
                    case F::GreaterEqual: return a >= ref;
                    case F::Greater: return a > ref;
                    case F::NotEqual: return a != ref;
                    case F::Never: return false;
                    default: return true;
                    }
                };
                const bool monotonic = made.pass.alphaFunc != F::Equal && made.pass.alphaFunc != F::NotEqual;
                if (monotonic || alphaLo == alphaHi)
                {
                    const bool lo = passes(alphaLo), hi = passes(alphaHi);
                    if (lo == hi)
                        alphaOutcome = lo ? 1 : -1;
                }
            }
            if (!made.twoPass || !made.drawPass || alphaOutcome != 0)
            {
                const bool fail = made.twoPass && (!made.drawPass || alphaOutcome < 0);
                const uint64_t serial = made.serial + (fail ? 1u : 0u);
                if (!(n && same(list[n - 1], serial)))
                    fresh(fail ? made.fail : made.pass, serial);
                into = &list.back();
                into->waited = into->waited && waited;
                into->character = into->character || (matrix && g_character);
            }
            else
            {
                fresh(made.pass, made.serial);
                fresh(made.fail, made.serial + 1);
                into = &list[list.size() - 2];
                alsoInto = &list.back();
            }
            return true;
        }

        // Room for a primitive's n vertices in the frame being built, counted to its batch (and the two-pass draw's
        // other batch: the same range).
        Vertex *place(Batch *into, Batch *alsoInto, uint32_t n)
        {
            Vertex *p = g_renderer.appendVertices(n);
            into->count += n;
            if (alsoInto)
                alsoInto->count += n;
            return p;
        }

        void checksum(const Vertex *p, size_t n) // SHINO_CHECKSUM: FNV-1a over what is drawn
        {
            for (size_t i = 0; i < n; ++i)
                for (const uint8_t b : std::bit_cast<std::array<uint8_t, sizeof(Vertex)>>(p[i]))
                    g_checksum = (g_checksum ^ b) * 0x100000001B3ull;
        }

        void noteDraw(); // widescreen: a draw of the widened main view makes the frame a 16:9 one (below)
        // SHINO_TRACE_PACKET_DRAWS=<n>: every n flips, the primitives drawn from the game's packets (not by a native
        // path: the 3D's batches, the 2D programs, the clears), by GIF path, with a sample of each kind.
        Path g_path = Path::Gif;
        bool g_hudDraw = false;    // ... 2D on the screen (the HUD's, a menu's): no 3D of the view set up last (noteDraw)
        bool g_nativeDraw = false; // a native path is drawing (screenPrimitives, a clear, a native strip's packets)
        struct PacketDraws
        {
            uint64_t prims[4] = {};
            std::map<uint64_t, std::string> kinds; // (path, type, attributes) -> a sample
        } g_packetDraws;
        void notePacketDraw(const GsVertex *v, uint32_t count, uint32_t type, uint64_t attrs)
        {
            static const int every = std::getenv("SHINO_TRACE_PACKET_DRAWS") ? std::atoi(std::getenv("SHINO_TRACE_PACKET_DRAWS")) : 0;
            if (!every || g_nativeDraw)
                return;
            ++g_packetDraws.prims[int(g_path) & 3];
            const uint64_t key = (uint64_t(g_path) << 40) | (uint64_t(type) << 32) | (attrs & 0x7FFu);
            if (g_packetDraws.kinds.size() < 24 && !g_packetDraws.kinds.count(key))
            {
                float x0 = v[0].x, x1 = v[0].x, y0 = v[0].y, y1 = v[0].y;
                for (uint32_t i = 0; i < count; ++i)
                    x0 = std::min(x0, v[i].x), x1 = std::max(x1, v[i].x), y0 = std::min(y0, v[i].y), y1 = std::max(y1, v[i].y);
                char text[160];
                std::snprintf(text, sizeof(text), "path %d prim %03llx (type %u) x %.0f..%.0f y %.0f..%.0f rgba %08x",
                              int(g_path), (unsigned long long)(attrs & 0x7FFu), type, x0, x1, y0, y1, v[0].rgba);
                g_packetDraws.kinds[key] = text;
            }
        }

        // The game's blur (issue #42): the whole screen blended, less than half and at the frame's own brightness, with
        // the frame itself (the Hideout's glow) or the one before (the cutscenes' trail). Its fans' triangles have every
        // corner at the screen's.
        float frameWidth(const Context &c);
        bool wholeScreenBlur(const Context &c, uint64_t attrs, const GsVertex *v, uint32_t count)
        {
            if (!((attrs >> 6) & 1u) || (c.alpha & 0xFFu) != 0x44u || !(samplesOwnFrame(c, attrs) || samplesPreviousFrame(c, attrs)))
                return false;
            const float width = frameWidth(c);
            for (uint32_t i = 0; i < count; ++i)
                if ((std::fabs(v[i].x) > 4.0f && std::fabs(v[i].x - width) > 4.0f) || (std::fabs(v[i].y) > 4.0f && v[i].y < 440.0f) ||
                    (v[i].rgba & 0xFFFFFFu) != 0x808080u || (v[i].rgba >> 24) >= 0x40u)
                    return false;
            return true;
        }

        void emit(const GsVertex *v, uint32_t count, uint32_t type, uint64_t attrs)
        {
            if (type == 0 || type == 7)
                return; // points, the undefined type: not drawn
            // SHINO_SKIP_TBP=<hex>: the GS path's draws from the texture at that TBP left out (what a layer adds to the
            // picture; with SHINO_NATIVE_3D=0 for the 3D's).
            if (static const char *skip = std::getenv("SHINO_SKIP_TBP"); skip &&
                (g_s.ctx[(attrs >> 9) & 1u].tex0 & 0x3FFFu) == std::strtoull(skip, nullptr, 16))
                return;
            if (!camera::blurs() && wholeScreenBlur(g_s.ctx[(attrs >> 9) & 1u], attrs, v, count))
                return;
            noteDraw();
            notePacketDraw(v, count, type, attrs);
            const Maker make = makerFor(attrs);
            const Context &c = *make.c;
            const bool textured = make.textured, fst = make.fst, gouraud = make.gouraud;
            const std::shared_ptr<Texture> &tex = *make.tex;
            ++g_prims;
            Batch *into = nullptr, *alsoInto = nullptr;
            {
                uint32_t lo = 255, hi = 0;
                for (uint32_t i = 0; i < count; ++i)
                {
                    lo = std::min(lo, v[i].rgba >> 24);
                    hi = std::max(hi, v[i].rgba >> 24);
                }
                if (!gouraud || type == 6) // flat: the last vertex's colour (a sprite's second corner)
                    lo = hi = v[count - 1].rgba >> 24;
                const auto [alo, ahi] = sourceAlpha(make, lo, hi);
                targetFor(make, into, alsoInto, nullptr, alo, ahi);
            }
            Vertex tri[6]; // the primitive's triangles
            uint32_t made = 0;
            if (type == 6) // sprite: two corners
            {
                const uint32_t col = v[1].rgba;
                const Vertex a = make(v[0], col), b = make(v[1], col);
                Vertex tr = a, bl = a;
                tr.x = b.x; tr.u = b.u;
                bl.y = b.y; bl.v = b.v;
                tri[0] = a; tri[1] = tr; tri[2] = b;
                tri[3] = a; tri[4] = b; tri[5] = bl;
                made = 6;
            }
            else if (type >= 3) // triangles (list, strip, fan)
            {
                const uint32_t flat = v[2].rgba;
                for (uint32_t i = 0; i < 3; ++i)
                    tri[i] = make(v[i], gouraud ? v[i].rgba : flat);
                made = 3;
            }
            else // lines as thin quads
            {
                const Vertex a = make(v[0], gouraud ? v[0].rgba : v[1].rgba), b = make(v[1], v[1].rgba);
                Vertex a2 = a, b2 = b;
                a2.y += 1; b2.y += 1;
                tri[0] = a; tri[1] = b; tri[2] = b2;
                tri[3] = a; tri[4] = b2; tri[5] = a2;
                made = 6;
            }
            if (into) // drawn (not ZTST NEVER): into the frame being built
                std::memcpy(place(into, alsoInto, made), tri, made * sizeof(Vertex));
            const size_t madeCount = made;
            struct View
            {
                const Vertex *p;
                size_t n;
                size_t size() const { return n; }
                const Vertex &operator[](size_t i) const { return p[i]; }
                const Vertex *begin() const { return p; }
                const Vertex *end() const { return p + n; }
            } const out{tri, madeCount};
            if (static const char *dump = std::getenv("SHINO_DUMP_PRIMS"); dump && g_flips == static_cast<uint64_t>(std::atoll(dump)))
                std::printf("[shino:prim] type=%u tex=%d fbp=%x tex0=%llx v0=(%.1f,%.1f) v1=(%.1f,%.1f) rgba=%08x abe=%d\n", type,
                            int(textured), unsigned(c.frame & 0x1FFu), (unsigned long long)c.tex0, v[0].x, v[0].y,
                            v[count > 1 ? 1 : 0].x, v[count > 1 ? 1 : 0].y, v[count - 1].rgba, int((attrs >> 6) & 1u));
            if (static const char *dump = std::getenv("SHINO_DUMP_PRIMS"); dump && g_flips == static_cast<uint64_t>(std::atoll(dump)) && textured)
                std::printf("[shino:uv] fst=%d tex1=%llx clamp=%llx stq0=(%g %g %g) stq1=(%g %g %g) stq2=(%g %g %g) uv0=(%.3f %.3f) uv2=(%.3f %.3f)\n",
                            int(fst), (unsigned long long)c.tex1, (unsigned long long)c.clamp, v[0].u, v[0].v, v[0].q,
                            v[count > 1 ? 1 : 0].u, v[count > 1 ? 1 : 0].v, v[count > 1 ? 1 : 0].q, v[count > 2 ? 2 : 0].u,
                            v[count > 2 ? 2 : 0].v, v[count > 2 ? 2 : 0].q, out[0].u, out[0].v, out[out.size() > 2 ? 2 : 0].u,
                            out[out.size() > 2 ? 2 : 0].v);
            // SHINO_PICK=<flip>,<x>,<y>[,<x>,<y>...]: every triangle over those window pixels, in drawing order.
            if (static const char *pick = std::getenv("SHINO_PICK"); pick && g_flips == std::strtoull(pick, nullptr, 10))
                // (the variable read once: getenv a primitive was a good part of the translator's time)
                for (const char *at = std::strchr(pick, ','); at;)
                {
                    float px = std::strtof(at + 1, nullptr);
                    at = std::strchr(at + 1, ',');
                    if (!at)
                        break;
                    float py = std::strtof(at + 1, nullptr);
                    at = std::strchr(at + 1, ',');
                    for (size_t i = 0; i + 2 < out.size(); i += 3)
                    {
                        const Vertex &a = out[i], &b = out[i + 1], &d = out[i + 2];
                        auto side = [&](const Vertex &p, const Vertex &q) { return (q.x - p.x) * (py - p.y) - (q.y - p.y) * (px - p.x); };
                        const float s0 = side(a, b), s1 = side(b, d), s2 = side(d, a);
                        // A triangle of no area (a strip's degenerate joins) has every side 0: over no pixel.
                        if ((b.x - a.x) * (d.y - a.y) == (b.y - a.y) * (d.x - a.x))
                            continue;
                        if (!((s0 >= 0 && s1 >= 0 && s2 >= 0) || (s0 <= 0 && s1 <= 0 && s2 <= 0)))
                            continue;
                        std::printf("[shino:pick] at=%.0f,%.0f type=%u tex=%d tex0=%llx tex1=%llx clamp=%llx abe=%d fge=%d f=%u alpha=%llx test=%llx fst=%d %ux%u "
                                    "xy=(%.0f,%.0f)(%.0f,%.0f)(%.0f,%.0f) uvq=(%.3f %.3f %.4f)(%.3f %.3f %.4f)(%.3f %.3f %.4f) rgba=%08x z=%u zs=(%.0f %.0f %.0f)\n",
                                    px, py, type, int(textured), (unsigned long long)c.tex0, (unsigned long long)c.tex1,
                                    (unsigned long long)c.clamp, int((attrs >> 6) & 1u), int((attrs >> 5) & 1u), unsigned(v[0].fog), (unsigned long long)c.alpha,
                                    (unsigned long long)c.test, int(fst), tex ? tex->width : 0, tex ? tex->height : 0, a.x, a.y,
                                    b.x, b.y, d.x, d.y, a.u, a.v, a.q, b.u, b.v, b.q, d.u, d.v, d.q, a.rgba, v[0].z, a.z, b.z, d.z);
                    }
            }
            if (static const bool sum = std::getenv("SHINO_CHECKSUM") != nullptr; sum) // FNV-1a over what is drawn
                for (const Vertex &x : out)
                    for (const uint8_t b : std::bit_cast<std::array<uint8_t, sizeof(Vertex)>>(x))
                        g_checksum = (g_checksum ^ b) * 0x100000001B3ull;
            // SHINO_SURVEY=1: the primitives by what the renderer does not do yet (a scissor short of the frame, FRAME's
            // FBMSK, a texture where a frame buffer is), every 250 flips.
            if (static const bool survey = std::getenv("SHINO_SURVEY") != nullptr; survey)
            {
                const uint32_t fbmsk = static_cast<uint32_t>(c.frame >> 32), fbw = ((c.frame >> 16) & 0x3Fu) * 64u;
                const uint32_t x1 = (c.scissor >> 16) & 0x7FFu, y1 = (c.scissor >> 48) & 0x7FFu;
                const bool clipped = (c.scissor & 0x7FFu) != 0 || ((c.scissor >> 32) & 0x7FFu) != 0 || x1 + 1 < fbw || y1 + 1 < 448;
                const uint32_t tbp = c.tex0 & 0x3FFFu;
                const bool fromFrame = textured && (tbp == (c.frame & 0x1FFu) * 32u || tbp == 0u || tbp == 0x1180u /* 0x8c*32 */);
                char key[160];
                std::snprintf(key, sizeof(key), "fbp=%x%s%s%s%s", unsigned(c.frame & 0x1FFu),
                              clipped ? " scissor" : "", fbmsk ? " fbmsk" : "", fromFrame ? " tex-from-frame" : "",
                              (c.frame & 0x1FFu) != g_displayFbp ? " offscreen" : "");
                if (clipped || fbmsk || fromFrame)
                {
                    char detail[96];
                    if (fromFrame)
                        std::snprintf(detail, sizeof(detail), " [type %u tex0 %llx alpha %llx xy %.0f,%.0f %.0f,%.0f]", type,
                                      (unsigned long long)c.tex0, (unsigned long long)c.alpha, out[0].x, out[0].y,
                                      out[out.size() / 2].x, out[out.size() / 2].y);
                    else
                        std::snprintf(detail, sizeof(detail), " [scissor %llx fbmsk %08x tbp %x]", (unsigned long long)c.scissor, fbmsk, tbp);
                    std::strncat(key, detail, sizeof(key) - std::strlen(key) - 1);
                }
                ++g_survey[key];
            }
        }

        void vertexKick(uint64_t xyz, uint32_t z, uint32_t fog, bool draw)
        {
            const uint64_t attrs = (g_s.prmodecont & 1u) ? g_s.prim : (g_s.prmode & ~7ull) | (g_s.prim & 7u);
            const Context &c = g_s.ctx[(attrs >> 9) & 1u];
            if (static const char *dump = std::getenv("SHINO_DUMP_KICKS"); dump && g_flips == static_cast<uint64_t>(std::atoll(dump)))
                std::printf("[shino:kick] prim=%03llx prmodecont=%llx draw=%d queue=%zu xy=%llx\n", (unsigned long long)g_s.prim,
                            (unsigned long long)g_s.prmodecont, int(draw), g_queue.size(), (unsigned long long)xyz);
            GsVertex v; // window pixels: the primitive coordinate less the context's XYOFFSET
            v.x = (float(xyz & 0xFFFFu) - float(c.xyoffset & 0xFFFFu)) / 16.0f;
            v.y = (float((xyz >> 32) & 0xFFFFu) - float((c.xyoffset >> 32) & 0xFFFFu)) / 16.0f;
            v.z = z;
            v.fog = fog;
            v.rgba = static_cast<uint32_t>(g_s.rgbaq & 0xFFFFFFFFu);
            // Q is RGBAQ's: a packed ST's Q waits for the next RGBAQ (issue #25: a sprite sent ST, RGBAQ, XYZ2, ST, XYZ2
            // has its first ST's Q at both corners; the second ST's, the next one's leftover, made its texture streaks).
            v.q = std::bit_cast<float>(static_cast<uint32_t>(g_s.rgbaq >> 32));
            if ((attrs >> 8) & 1u)
            {
                v.u = float(g_s.u);
                v.v = float(g_s.v);
            }
            else
            {
                v.u = g_s.s;
                v.v = g_s.t;
            }
            const uint32_t type = attrs & 7u;
            g_queue.push_back(v);
            static const uint32_t need[8] = {1, 2, 2, 3, 3, 3, 2, 1};
            if (g_queue.size() < need[type])
                return;
            if (draw)
                emit(g_queue.data() + g_queue.size() - need[type] - (type == 5 ? 0 : 0), need[type], type, attrs);
            switch (type)
            {
            case 2: g_queue.eraseAt(0); break;                                    // line strip: keep the last
            case 4: g_queue.eraseAt(0); break;                                    // triangle strip: keep two
            case 5: g_queue.eraseAt(1); break;                                    // fan: keep the first and the last
            default: g_queue.clear(); break;
            }
        }

        // The common XGKICK tag, triangles: its registers only ST, RGBAQ, UV, FOG and XYZ (and NOP), so what its
        // primitives are drawn with (PRIM, the context, the texture, the materials, the batch) is the same for every one
        // of them: found once, at the first triangle drawn, and each triangle made into the batch as its vertices come.
        // The same vertices, batches and checksum as register by register (packedOne, vertexKick, emit), which takes
        // any other tag, and every tag while a primitive trace is on.
        bool packedFast(const uint8_t *vuMemory, uint32_t at, uint64_t regs, uint32_t nreg, uint32_t loops)
        {
            static const bool traced = std::getenv("SHINO_DUMP_PRIMS") || std::getenv("SHINO_PICK") ||
                                       std::getenv("SHINO_SURVEY") || std::getenv("SHINO_DUMP_KICKS") ||
                                       std::getenv("SHINO_SKIP_TBP");
            if (traced || loops == 0)
                return false;
            bool xyz = false;
            for (uint32_t k = 0; k < nreg; ++k)
            {
                const uint32_t r = static_cast<uint32_t>(regs >> (4 * k)) & 0xFu;
                if (r == 0x4 || r == 0x5)
                    xyz = true;
                else if (r != 0x1 && r != 0x2 && r != 0x3 && r != 0xA && r != 0xF)
                    return false;
            }
            State &s = g_s;
            const uint64_t attrs = (s.prmodecont & 1u) ? s.prim : (s.prmode & ~7ull) | (s.prim & 7u);
            const uint32_t type = attrs & 7u;
            if (!xyz || type < 3 || type > 5)
                return false;
            const Context &c = s.ctx[(attrs >> 9) & 1u];
            const float ox = float(c.xyoffset & 0xFFFFu), oy = float((c.xyoffset >> 32) & 0xFFFFu);
            const bool stq = !((attrs >> 8) & 1u), gouraud = (attrs >> 3) & 1u;
            static const bool sum = std::getenv("SHINO_CHECKSUM") != nullptr;
            Maker make;
            bool placed = false, drawn = false, twoPass = false;
            Batch *into = nullptr, *alsoInto = nullptr;
            for (uint32_t l = 0; l < loops; ++l)
                for (uint32_t k = 0; k < nreg; ++k, ++at)
                {
                    uint64_t lo, hi;
                    const uint8_t *q = vuMemory + 16 * (at & 0x3FFu);
                    std::memcpy(&lo, q, 8);
                    std::memcpy(&hi, q + 8, 8);
                    const uint32_t r = static_cast<uint32_t>(regs >> (4 * k)) & 0xFu;
                    uint32_t z, fog;
                    switch (r)
                    {
                    case 0x1: // RGBAQ (packedOne)
                        s.rgbaq = (lo & 0xFFu) | ((lo >> 24) & 0xFF00u) | ((hi & 0xFFu) << 16) | ((hi >> 8) & 0xFF000000u) |
                                  (uint64_t(std::bit_cast<uint32_t>(s.q)) << 32);
                        continue;
                    case 0x2: // ST, Q
                        s.s = std::bit_cast<float>(static_cast<uint32_t>(lo));
                        s.t = std::bit_cast<float>(static_cast<uint32_t>(lo >> 32));
                        s.q = std::bit_cast<float>(static_cast<uint32_t>(hi));
                        continue;
                    case 0x3: s.u = lo & 0x3FFFu; s.v = (lo >> 32) & 0x3FFFu; continue;
                    case 0xA: s.fog = (hi >> 36) & 0xFFu; continue;
                    case 0x4: z = (hi >> 4) & 0xFFFFFFu; fog = (hi >> 36) & 0xFFu; break; // XYZF2
                    case 0x5: z = static_cast<uint32_t>(hi); fog = s.fog; break;          // XYZ2
                    default: continue;                                                     // NOP
                    }
                    // the vertex (vertexKick): window pixels, the primitive coordinate less the context's XYOFFSET
                    GsVertex v;
                    v.x = (float(lo & 0xFFFFu) - ox) / 16.0f;
                    v.y = (float((lo >> 32) & 0xFFFFu) - oy) / 16.0f;
                    v.z = z;
                    v.fog = fog;
                    v.rgba = static_cast<uint32_t>(s.rgbaq & 0xFFFFFFFFu);
                    v.q = std::bit_cast<float>(static_cast<uint32_t>(s.rgbaq >> 32)); // RGBAQ's (vertexKick)
                    v.u = stq ? s.s : float(s.u);
                    v.v = stq ? s.t : float(s.v);
                    g_queue.push_back(v);
                    if (g_queue.size() < 3)
                        continue;
                    if (!((hi >> 47) & 1u)) // ADC clear: drawn
                    {
                        const GsVertex *t = g_queue.data() + g_queue.size() - 3;
                        if (!placed)
                        {
                            make = makerFor(attrs);
                            drawn = targetFor(make, into, alsoInto);
                            placed = true;
                            twoPass = g_made.twoPass && g_made.drawPass; // then each triangle by its own alpha (targetFor)
                            notePacketDraw(g_queue.data() + g_queue.size() - 3, 3, attrs & 7u, attrs);
                            noteDraw();
                        }
                        if (twoPass)
                        {
                            uint32_t lo = t[2].rgba >> 24, hi = lo;
                            if (gouraud)
                                for (int k = 0; k < 2; ++k)
                                {
                                    lo = std::min(lo, t[k].rgba >> 24);
                                    hi = std::max(hi, t[k].rgba >> 24);
                                }
                            const auto [alo, ahi] = sourceAlpha(make, lo, hi);
                            drawn = targetFor(make, into, alsoInto, nullptr, alo, ahi);
                        }
                        ++g_prims;
                        const uint32_t flat = t[2].rgba;
                        const Vertex a = make(t[0], gouraud ? t[0].rgba : flat), b = make(t[1], gouraud ? t[1].rgba : flat),
                                     d = make(t[2], gouraud ? t[2].rgba : flat);
                        if (drawn) // straight into the frame being built
                        {
                            Vertex *p = place(into, alsoInto, 3);
                            p[0] = a;
                            p[1] = b;
                            p[2] = d;
                        }
                        if (sum)
                        {
                            const Vertex three[3] = {a, b, d};
                            checksum(three, 3);
                        }
                    }
                    switch (type)
                    {
                    case 4: g_queue.eraseAt(0); break; // strip: keep two
                    case 5: g_queue.eraseAt(1); break; // fan: keep the first and the last
                    default: g_queue.clear(); break;
                    }
                }
            return true;
        }
    } // namespace

    namespace
    {
        // A raw XYZ register's X (bits 0-15) and Y (16-31) as vertexKick takes them (X low, Y at bit 32).
        uint64_t rawXy(uint64_t value) { return (value & 0xFFFFu) | (((value >> 16) & 0xFFFFu) << 32); }
    }
    void imageFlush();
    void imageQuadword(const uint8_t *quadword);

    void drawnTextures(uint32_t width, uint32_t height, std::vector<std::shared_ptr<const bozo::render::Texture>> &out)
    {
        for (const auto &t : g_drawn)
            if (t->width == width && t->height == height)
                out.push_back(t);
    }
    float (*widescreenWanted)() = nullptr;
    float (*widescreenHudWanted)() = nullptr;
    void (*widescreenShown)(float) = nullptr;
    namespace
    {
        float kWide = 0.75f;                  // a 4:3 picture's width in the widened one: 3/4 in 16:9, 5/6 in 16:10
        float g_hudSpan = 1.0f;               // the HUD's edges' place: the screen's edges (1) or a narrower area's (hudSpan)
        float g_wideAspect = 16.0f / 9.0f;    // the shape the main camera was widened to (widenedTo)
        float g_wantAspect = 0.0f;            // the shape wanted when the main camera was last set up (0: 4:3)
        bool g_wideFrame = false;             // this frame built for the widened picture (decided at the flip before)
    }
    void widenedTo(float aspect)
    {
        g_wantAspect = aspect;
        if (aspect > 0.0f)
            g_wideAspect = aspect, kWide = (4.0f / 3.0f) / aspect, g_hudSpan = hudSpan(aspect);
    }
    float hudSpan(float aspect)
    {
        static const float fromEnvironment = [] {
            const char *e = std::getenv("SHINO_WIDESCREEN_HUD");
            const std::string_view v = e ? e : "";
            return v == "4:3" ? 4.0f / 3.0f : v == "16:10" ? 1.6f : v == "16:9" ? 16.0f / 9.0f : v == "21:9" ? 64.0f / 27.0f
                   : v == "32:9" ? 32.0f / 9.0f : 0.0f;
        }();
        return spanOf(fromEnvironment > 0.0f ? fromEnvironment : widescreenHudWanted ? widescreenHudWanted() : 0.0f, aspect);
    }
    float spanOf(float hud, float aspect) { return hud > 0.0f && hud < aspect - 0.001f ? hud / aspect : 1.0f; }
    bool wideFrame() { return g_wideFrame; }
    float consoleShare() { return g_wideFrame ? kWide : 1.0f; }
    float widescreenAspect()
    {
        static const float fromEnvironment = [] {
            const char *e = std::getenv("SHINO_WIDESCREEN");
            const std::string_view v = e ? e : "";
            return v == "16:10" ? 16.0f / 10.0f : v == "21:9" ? 64.0f / 27.0f : v == "32:9" ? 32.0f / 9.0f : v == "48:9" ? 48.0f / 9.0f
                   : (v == "1" || v == "16:9") ? 16.0f / 9.0f : 0.0f;
        }();
        if (fromEnvironment > 0.0f)
            return fromEnvironment;
        return widescreenWanted ? widescreenWanted() : 0.0f;
    }
    bool widescreenOn() { return widescreenAspect() > 0.0f; }
    namespace
    {
        ViewKind g_view = ViewKind::Unmarked; // the view last set up (its GS set-up's mark)
        bool g_frameWide = false;             // this frame's main view widened (the game drew it for 16:9)
        bool g_frameHad3D = false;            // a draw of the main view this frame, widened or not (native or the GS
                                              // packets'; not 2D through its camera, the menus' letters)
        bool g_lastWide = false;              // the frame before shown 16:9
        // The 2D narrowed: in a frame built for the widened picture. Decided once a frame, at the flip before (a frame
        // drew 3D: the next one is widened), so the camera, the 2D and the picture shown agree within a frame: each
        // frame deciding by its own draws as they came narrowed the 2D of frames shown 4:3 (the boot's memory card box,
        // the title, whose camera is widened but draws no 3D) and showed 16:9 pages of the title's menus whose only
        // draws through the camera are their letters.
        bool narrowing() { return g_wideFrame; }
        void noteDraw()
        {
            if (g_hudDraw)
                return;
            if (g_view == ViewKind::MainWide || g_view == ViewKind::Main)
                g_frameHad3D = true;
        }
        float frameWidth(const Context &c) { return float(((c.frame >> 16) & 0x3Fu) * 64u); }
        // Where a 4:3 drawing at screen x stays put in the 16:9 picture: the left edge, the centre or the right edge
        // for x in the screen's left, middle or right third (the HUD's elements keep to their side).
        float anchorFor(float x, float width) { return x < width / 3.0f ? 0.0f : x > width * 2.0f / 3.0f ? width : width * 0.5f; }
        // Where an anchor (the 4:3 drawing's left edge, middle or right edge) is in the widened picture: the screen's
        // edges, or (the HUD kept within a narrower shape) that area's.
        float placedAt(float anchor, float width, float span = g_hudSpan) { return width * 0.5f + (anchor - width * 0.5f) * span; }
        // The area a page or a message box is kept within: the HUD's, 16:9 at the widest (issue #47: stretched across a
        // 21:9 picture and wider, the mission scroll covered the screen and the hints' frame ran from edge to edge, their
        // text a narrow column in the middle).
        float pageSpan() { return std::min(g_hudSpan, spanOf(16.0f / 9.0f, g_wideAspect)); }
        // A HUD primitive narrowed towards its anchor this frame: its vertices in the frame being built, its bounds as
        // the game drew them (4:3) and the anchor it was narrowed towards. Text drawn through a camera (nativeTriangles:
        // a flat, unturned 2D matrix: the menus' and the message boxes' letters) is narrowed towards the middle by the
        // widened camera: a piece too, its vertices in the object's units (unit: those of a screen pixel).
        struct HudPiece
        {
            uint32_t first = 0, count = 0;
            float x0 = 0, x1 = 0, y0 = 0, y1 = 0, anchor = 0, width = 0, unit = 1.0f;
            bool text = false;
        };
        std::vector<HudPiece> g_hudPieces;
        // This frame's bands (stretched across, their ends at the nearer edge): the pieces against their ends, outside
        // them (a bar's caps), go with them, joined to nothing (a row of labels on the bar would carry a cap away).
        struct HudBand
        {
            float x0, x1, y0, y1, width;
            uint32_t first = 0, count = 0; // its vertices in the frame being built
        };
        std::vector<HudBand> g_hudBands;
        // This frame's pages (the mission scroll's paper: opaque, from a side across most of the screen), stretched to
        // their share of a 16:9 picture at most; the elements over one are placed by the same area.
        std::vector<HudBand> g_hudPages;
        // A band's ends in the widened picture, within an area
        std::pair<float, float> bandEnds(const HudBand &b, float span)
        {
            return {placedAt(0.0f, b.width, span) + b.x0 * kWide, placedAt(b.width, b.width, span) - (b.width - b.x1) * kWide};
        }
        // Two bands of the same ends, one against the other's top or bottom
        bool besides(const HudBand &a, const HudBand &b)
        {
            return a.width == b.width && std::fabs(a.x0 - b.x0) <= 4.0f && std::fabs(a.x1 - b.x1) <= 4.0f &&
                   (std::fabs(a.y1 - b.y0) <= 1.0f || std::fabs(b.y1 - a.y0) <= 1.0f);
        }
        // At the flip: the pieces that overlap or touch, one element of the HUD (a box and its borders, a row and its
        // ends, the life bar's parts), narrowed towards one anchor, its third by the whole element's bounds; a piece
        // narrowed towards another (a box's border in the screen's left third, its panel in the middle one) moved there.
        // Each piece by its own third tore such elements apart: the Hideout's message boxes lost their borders.
        void regroupHud(bozo::render::Renderer &renderer)
        {
            const size_t n = g_hudPieces.size();
            const uint32_t built = renderer.builtVertices();
            if (n == 0u || built == 0u)
            {
                g_hudPieces.clear();
                g_hudBands.clear();
                g_hudPages.clear();
                return;
            }
            std::vector<uint32_t> group(n);
            for (uint32_t i = 0; i < n; ++i)
                group[i] = i;
            auto root = [&](uint32_t i) {
                while (group[i] != i)
                    i = group[i] = group[group[i]];
                return i;
            };
            constexpr float kTouch = 1.0f; // (GS pixels: pieces drawn edge to edge)
            const float inPage = pageSpan();
            // A band with others drawn against its top or bottom is a box's (the hints': its frame's top, middle and
            // bottom), not a bar across the screen (the Hideout's): kept within the pages' area, its ends with it.
            std::vector<bool> boxed(g_hudBands.size(), false);
            for (size_t i = 0; i < g_hudBands.size(); ++i)
                for (size_t j = i + 1; j < g_hudBands.size(); ++j)
                    if (besides(g_hudBands[i], g_hudBands[j]))
                        boxed[i] = boxed[j] = true;
            std::vector<bool> cap(n, false), pictured(n, false), within(n, false); // (within: its element is on a page or a box's end)
            for (uint32_t i = 0; i < n; ++i)
            {
                const HudPiece &p = g_hudPieces[i];
                for (size_t k = 0; k < g_hudBands.size(); ++k)
                    if (const HudBand &b = g_hudBands[k]; !p.text && b.width == p.width && p.y0 <= b.y1 + kTouch && b.y0 <= p.y1 + kTouch &&
                        ((p.x1 <= b.x0 + kTouch && p.x1 >= b.x0 - kTouch) || (p.x0 >= b.x1 - kTouch && p.x0 <= b.x1 + kTouch)))
                    {
                        cap[i] = true;
                        within[i] = within[i] || boxed[k];
                    }
            }
            // The enemies' eyes along the top, one each: a row filled from its middle outwards, 46 pixels apart. The fourth's
            // and the fifth's middles are in the screen's side thirds by a few pixels, and the fifth is over the life bar's
            // end: on a very wide picture they went by the compass and the life bar, far from the others (issue #47). All
            // of them to the middle, joined to nothing else: `eye`, their panels and what is drawn in them.
            std::vector<bool> eye(n, false);
            const auto isPanel = [](const HudPiece &p) {
                return !p.text && std::fabs(p.x1 - p.x0 - 44.0f) <= 0.5f && std::fabs(p.y0 - 23.4f) <= 1.0f && std::fabs(p.y1 - 58.8f) <= 1.0f;
            };
            for (const HudPiece &panel : g_hudPieces)
                if (isPanel(panel))
                    for (uint32_t i = 0; i < n; ++i)
                    {
                        const HudPiece &p = g_hudPieces[i];
                        const float x = (p.x0 + p.x1) * 0.5f, y = (p.y0 + p.y1) * 0.5f;
                        eye[i] = eye[i] || (!p.text && p.x1 - p.x0 <= 60.0f && x > panel.x0 && x < panel.x1 && y > panel.y0 && y < panel.y1);
                    }
            for (uint32_t i = 0; i < n; ++i)
                for (uint32_t j = i + 1; j < n; ++j)
                {
                    const HudPiece &a = g_hudPieces[i], &b = g_hudPieces[j];
                    if (a.width != b.width || cap[i] || cap[j] || eye[i] || eye[j])
                        continue;
                    bool joined = a.x0 <= b.x1 + kTouch && b.x0 <= a.x1 + kTouch && a.y0 <= b.y1 + kTouch && b.y0 <= a.y1 + kTouch;
                    // A line's words, and the button pictures beside them ("SELECT button" Help, the circle and Next):
                    // a word and what is on its row (overlapping half the lower's height), as tall within half again,
                    // at most that height apart. (Not a box's end: much taller than its letters.)
                    if (!joined && (a.text || b.text))
                    {
                        const float ha = a.y1 - a.y0, hb = b.y1 - b.y0, low = std::min(ha, hb), high = std::max(ha, hb);
                        const float overlap = std::min(a.y1, b.y1) - std::max(a.y0, b.y0);
                        const float gap = std::max(a.x0, b.x0) - std::min(a.x1, b.x1);
                        joined = low > 0.0f && high <= low * 1.5f && overlap >= 0.5f * low && gap <= high;
                    }
                    if (joined)
                        group[root(i)] = root(j);
                }
            std::vector<float> lo(n, 0.0f), hi(n, 0.0f);
            std::vector<bool> seen(n, false);
            for (uint32_t i = 0; i < n; ++i)
            {
                const uint32_t r = root(i);
                lo[r] = seen[r] ? std::min(lo[r], g_hudPieces[i].x0) : g_hudPieces[i].x0;
                hi[r] = seen[r] ? std::max(hi[r], g_hudPieces[i].x1) : g_hudPieces[i].x1;
                seen[r] = true;
                pictured[r] = pictured[r] || !g_hudPieces[i].text;
                for (const HudBand &page : g_hudPages)
                    if (const HudPiece &p = g_hudPieces[i]; !cap[i] && page.width == p.width && p.x0 < page.x1 && page.x0 < p.x1 && p.y0 < page.y1 && page.y0 < p.y1)
                        within[r] = true;
            }
            // each element's letters' left edge; an element with a picture whose letters start where a row of letters
            // with none does (within a pixel) is in that column
            std::vector<float> textLo(n, 0.0f);
            std::vector<bool> lettered(n, false), column(n, false);
            for (uint32_t i = 0; i < n; ++i)
                if (const uint32_t r = root(i); g_hudPieces[i].text)
                {
                    textLo[r] = lettered[r] ? std::min(textLo[r], g_hudPieces[i].x0) : g_hudPieces[i].x0;
                    lettered[r] = true;
                }
            for (uint32_t r = 0; r < n; ++r)
                if (root(r) == r && lettered[r] && pictured[r])
                    for (uint32_t t = 0; t < n && !column[r]; ++t)
                        column[r] = root(t) == t && lettered[t] && !pictured[t] && g_hudPieces[t].width == g_hudPieces[r].width &&
                                    std::fabs(textLo[t] - textLo[r]) <= 1.0f;
            // (the frame's vertices: appendVertices(0) is their end, good until the next append)
            bozo::render::Vertex *vertices = renderer.appendVertices(0) - built;
            for (uint32_t i = 0; i < n; ++i)
            {
                const HudPiece &p = g_hudPieces[i];
                const uint32_t r = root(i);
                // (an element whose letters start in a column of letters with no picture goes with them, to the middle:
                // the Settings page's selected row, its label on the row marker, the other rows' labels at its left edge;
                // towards the left edge, it left them (issue #21))
                const float anchor = column[r] || eye[r] ? p.width * 0.5f : anchorFor((lo[r] + hi[r]) * 0.5f, p.width);
                // (text with no picture of the HUD's: as the widened camera drew it, towards the middle, with the rest
                // of the camera's 2D; with one, it goes where that goes: a button's label with its button)
                const float span = within[r] ? inPage : g_hudSpan;
                if ((anchor == p.anchor && span == g_hudSpan) || p.first + p.count > built || !pictured[r])
                    continue;
                // (from where its own anchor put it (the middle: the same in any area) to where its element's does)
                const float shift = ((placedAt(anchor, p.width, span) - anchor * kWide) -
                                     (placedAt(p.anchor, p.width) - p.anchor * kWide)) * p.unit;
                for (uint32_t k = 0; k < p.count; ++k)
                    vertices[p.first + k].x += shift;
            }
            if (inPage != g_hudSpan)
                for (size_t k = 0; k < g_hudBands.size(); ++k)
                    if (const HudBand &b = g_hudBands[k]; boxed[k] && b.first + b.count <= built)
                    {
                        const auto [from0, from1] = bandEnds(b, g_hudSpan);
                        const auto [to0, to1] = bandEnds(b, inPage);
                        for (uint32_t i = 0; i < b.count; ++i)
                            if (float &x = vertices[b.first + i].x; from1 > from0)
                                x = to0 + (x - from0) * (to1 - to0) / (from1 - from0);
                    }
            g_hudPieces.clear();
            g_hudBands.clear();
            g_hudPages.clear();
        }
    }

    void setPath(Path path) { g_path = path; }

    void screenPrimitives(uint64_t prim, const ScreenVertex *vertices, uint32_t count, Place place)
    {
        struct Native
        {
            bool was = g_nativeDraw;
            explicit Native(bool hud) { g_nativeDraw = true, g_hudDraw = hud; }
            ~Native() { g_nativeDraw = was, g_hudDraw = false; }
        } native(place == Place::Hud);
        writeRegister(0x00, prim);
        const uint64_t attrs = (g_s.prmodecont & 1u) ? g_s.prim : (g_s.prmode & ~7ull) | (g_s.prim & 7u);
        const Context &c = g_s.ctx[(attrs >> 9) & 1u];
        const uint32_t type = attrs & 7u;
        static const uint32_t need[8] = {1, 2, 2, 3, 3, 3, 2, 1};
        // Widescreen: the HUD's primitives 3/4 as wide (narrow); the particles already drawn for 16:9 by the game. Each
        // primitive by its bounds (a quad's two triangles share them, so a quad is never torn): one across the whole
        // screen is a picture (textured, opaque, not a frame buffer, and at least half as tall as the frame is wide: the
        // Hideout's help pages) kept in proportion in the middle with black at the sides, or a layer over the screen (a
        // tint, a fade, a vignette, a band across it: the mission list's rows) stretched across it, as is a large one at a
        // side (the vignette's quarters); one at least 3/4 as wide as the screen is a band (the Hideout's bottom bar's
        // middle), stretched with its ends where the pieces drawn against them go; the others 3/4 as wide towards their
        // third of the screen, each element's pieces (those that overlap or touch) towards one (regroupHud, at the flip).
        // SHINO_DUMP_NARROW=1 logs each primitive of a 16:9 frame's HUD with its bounds.
        const float width = frameWidth(c);
        const uint32_t tbp = static_cast<uint32_t>(c.tex0 & 0x3FFFu);
        const bool fromFrame = tbp == (c.frame & 0x1FFu) * 32u || tbp == g_displayFbp * 32u;
        const bool narrow = narrowing() && width > 0.0f && place == Place::Hud;
        static uint64_t s_calls = 0; // (SHINO_DUMP_NARROW's: which primitives came in one batch)
        ++s_calls;
        GsVertex g[3];
        for (uint32_t i = 0; i + need[type] <= count; i += need[type])
        {
            HudPiece piece; // narrowed towards an anchor (count: its vertices, when drawn)
            bool toAnchor = false, isBand = false;
            for (uint32_t j = 0; j < need[type]; ++j)
            {
                const ScreenVertex &w = vertices[i + j];
                GsVertex &v = g[j];
                v.x = (float(w.x & 0xFFFFu) - float(c.xyoffset & 0xFFFFu)) / 16.0f;
                v.y = (float(w.y & 0xFFFFu) - float((c.xyoffset >> 32) & 0xFFFFu)) / 16.0f;
                v.z = w.z;
                v.fog = w.fog;
                v.rgba = w.rgba;
                v.q = w.q;
                v.u = w.s;
                v.v = w.t;
            }
            if (narrow)
            {
                float x0 = g[0].x, x1 = g[0].x, y0 = g[0].y, y1 = g[0].y;
                uint32_t alpha = 0xFFu;
                for (uint32_t j = 0; j < need[type]; ++j)
                {
                    x0 = std::min(x0, g[j].x), x1 = std::max(x1, g[j].x);
                    y0 = std::min(y0, g[j].y), y1 = std::max(y1, g[j].y);
                    alpha = std::min(alpha, g[j].rgba >> 24);
                }
                const bool left = x0 <= width * 0.02f, right = x1 >= width * 0.98f;
                const bool picture = left && right && y1 - y0 >= width * 0.5f && ((attrs >> 4) & 1u) && alpha >= 0x80u && !fromFrame;
                if (static const bool dump = std::getenv("SHINO_DUMP_NARROW") != nullptr; dump)
                    std::printf("[narrow] flip %llu batch %llu prim %u type %u x %.1f-%.1f y %.1f-%.1f textured %d tbp %x alpha %u%s\n",
                                static_cast<unsigned long long>(g_flips), static_cast<unsigned long long>(s_calls), i, type, x0, x1,
                                y0, y1, int((attrs >> 4) & 1u), tbp, alpha, picture ? " picture" : "");
                // (the vignette's quarters, faint, shrink below half the screen in the shadows (to 250 of 512 at least):
                // pieces then, they joined the life bar, the eye and the radar into one element narrowed towards the
                // middle, the HUD drawn as in 4:3 for as long, with the vignette's dark edges inside the picture)
                const bool faintCorner = (left || right) && x1 - x0 >= width * 0.4f && y1 - y0 >= width * 0.4f && alpha < 0x80u;
                const bool layer = (left && right) || ((left || right) && x1 - x0 >= width * 0.5f) || faintCorner;
                // (a band is a bar: the pause menu's Check Mission paper, 0.78 of the screen across and nearly all its
                // height, is a page, narrowed whole with its title, rules and text)
                // (the game's 4:3 drawing judged, whatever the shape shown: 3/4 of its width in 16:9 and 16:10 alike)
                // (a taller one drawn between bands of its width, against one's top or bottom, is their box's middle: the
                // hints' of four lines and more, 141 of 512 tall; or a narrower one: a short hint's box is exactly 3/4 wide at
                // its top and bottom, and 2 pixels less between them (issue #47))
                bool band = !picture && !layer && x1 - x0 >= width * 0.75f && y1 - y0 <= width * 0.25f;
                if (!band && !picture && !layer)
                    for (const HudBand &b : g_hudBands)
                        band = band || besides(b, {x0, x1, y0, y1, width});
                if (band) // its ends where pieces drawn against them go (narrowed towards the nearer edge), between them stretched
                {
                    isBand = true;
                    g_hudBands.push_back({x0, x1, y0, y1, width});
                    const auto [to0, to1] = bandEnds(g_hudBands.back(), g_hudSpan);
                    const float scale = (to1 - to0) / (x1 - x0);
                    for (uint32_t j = 0; j < need[type]; ++j)
                        g[j].x = to0 + (g[j].x - x0) * scale;
                }
                else if (layer && !(left && right) && ((attrs >> 4) & 1u) && alpha >= 0x80u && !fromFrame) // a page
                {
                    g_hudPages.push_back({x0, x1, y0, y1, width});
                    for (uint32_t j = 0; j < need[type]; ++j)
                        g[j].x = placedAt(g[j].x, width, pageSpan());
                }
                else if (picture || !layer)
                {
                    const float anchor = picture ? width * 0.5f : anchorFor((x0 + x1) * 0.5f, width);
                    const float to = placedAt(anchor, width);
                    for (uint32_t j = 0; j < need[type]; ++j)
                        g[j].x = to + (g[j].x - anchor) * kWide;
                    if (!picture)
                    {
                        toAnchor = true;
                        piece.x0 = x0, piece.x1 = x1, piece.y0 = y0, piece.y1 = y1, piece.anchor = anchor, piece.width = width;
                    }
                    if (picture) // black where the picture no longer reaches
                    {
                        const uint64_t plain = (attrs & ~0x1FFull) | 6u; // a sprite, flat, untextured, unblended
                        const float side = width * (1.0f - kWide) * 0.5f;
                        for (const float from : {0.0f, width - side})
                        {
                            GsVertex b[2] = {g[0], g[0]};
                            b[0].x = from, b[1].x = from + side, b[0].y = y0, b[1].y = y1;
                            b[0].rgba = b[1].rgba = 0x80000000u;
                            if (!vertices[i + need[type] - 1].adc)
                                emit(b, 2, 6, plain);
                        }
                    }
                }
            }
            if (!vertices[i + need[type] - 1].adc)
            {
                piece.first = g_renderer.builtVertices();
                emit(g, need[type], type, attrs);
                piece.count = g_renderer.builtVertices() - piece.first;
                if (toAnchor && piece.count != 0u) // (regrouped at the flip: regroupHud)
                    g_hudPieces.push_back(piece);
                if (isBand)
                    g_hudBands.back().first = piece.first, g_hudBands.back().count = piece.count;
            }
        }
        if (count) // the registers as the packets leave them
        {
            const ScreenVertex &l = vertices[count - 1];
            g_s.rgbaq = l.rgba | (uint64_t(std::bit_cast<uint32_t>(l.q)) << 32);
            g_s.s = l.s;
            g_s.t = l.t;
            g_s.q = l.q;
            g_s.fog = l.fog;
        }
    }

    void nativeObject(uint64_t kind, bool posed, const float *toObject)
    {
        static const bool poses = [] {
            const char *v = std::getenv("SHINO_BETWEEN_POSES");
            return !v || std::strcmp(v, "0") != 0;
        }();
        // (at the game's rate: no frames between, the batches merged whatever they are)
        const bool between = kind != 0u && g_renderer.frameRate() != 0;
        g_object = between ? ++g_objects : 0u;
        g_objectKind = between ? kind : 0u;
        g_objectPosed = between && posed && poses;
        if (between)
        {
            g_toObject.resize(g_objects); // (0s for those with none)
            if (toObject)
                std::copy(toObject, toObject + 16, g_toObject.back().begin());
        }
    }

    namespace
    {
        uint32_t g_spriteObject = 0; // the frame's particles are one object (0: none yet)
    }
    bool drawsBetween()
    {
        static const bool off = [] { const char *v = std::getenv("SHINO_BETWEEN_SPRITES"); return v && *v == '0'; }();
        return !off && g_renderer.frameRate() != 0;
    }
    void worldSprites(uint64_t prim, const float matrix[16], const WorldSprite *sprites, const ScreenVertex *corners, uint32_t count, bool first)
    {
        writeRegister(0x00, prim);
        const uint64_t attrs = (g_s.prmodecont & 1u) ? g_s.prim : (g_s.prmode & ~7ull) | (g_s.prim & 7u);
        const Maker make = makerFor(attrs);
        static std::vector<between::Sprite> places;
        static std::vector<uint32_t> kept, numbers;
        static std::vector<Vertex> triangles;
        places.clear();
        numbers.clear();
        triangles.clear();
        kept.resize(count);
        for (uint32_t i = 0; i < count; ++i)
            places.push_back({{sprites[i].at[0], sprites[i].at[1], sprites[i].at[2]}, {sprites[i].size[0], sprites[i].size[1]}});
        if (first)
            between::newSprites(make.c->tex0, places.data(), count);
        between::moreSprites(places.data(), count, kept.data());
        for (uint32_t i = 0; i < count; ++i)
        {
            const ScreenVertex *w = corners + 2u * i;
            if (w[1].adc)
                continue;
            Vertex v[2]; // (as emit makes a sprite's: the second corner's colour)
            for (int k = 0; k < 2; ++k)
            {
                GsVertex g{};
                g.z = w[k].z, g.fog = w[k].fog, g.rgba = w[k].rgba, g.q = w[k].q, g.u = w[k].s, g.v = w[k].t;
                v[k] = make(g, w[1].rgba);
            }
            const auto corner = [&](int x, int y) {
                Vertex r = v[0];
                r.u = v[x].u, r.v = v[y].v;
                const float sx = x ? 1.0f : -1.0f, sy = y ? 1.0f : -1.0f;
                float *to[3] = {&r.x, &r.y, &r.z};
                for (int k = 0; k < 3; ++k)
                    *to[k] = sprites[i].at[k] + sx * sprites[i].across[k] + sy * sprites[i].down[k];
                return r;
            };
            const Vertex a = corner(0, 0), tr = corner(1, 0), b = corner(1, 1), bl = corner(0, 1);
            triangles.insert(triangles.end(), {a, tr, b, a, b, bl});
            numbers.push_back(2u * kept[i]);
            numbers.push_back(2u * kept[i] + 1u);
        }
        if (!triangles.empty())
        {
            const uint32_t object = g_object;
            const uint64_t kind = g_objectKind;
            const bool posed = g_objectPosed;
            if (g_spriteObject == 0u)
                g_spriteObject = ++g_objects;
            g_object = g_spriteObject;
            g_objectKind = 0x53505249544553ull;
            g_objectPosed = true;
            nativeTriangles(~0ull, matrix, triangles.data(), static_cast<uint32_t>(triangles.size()), false, nullptr, 0, numbers.data());
            g_object = object;
            g_objectKind = kind;
            g_objectPosed = posed;
        }
        if (count) // the registers as the packets leave them
        {
            const ScreenVertex &l = corners[2u * count - 1u];
            g_s.rgbaq = l.rgba | (uint64_t(std::bit_cast<uint32_t>(l.q)) << 32);
            g_s.s = l.s;
            g_s.t = l.t;
            g_s.q = l.q;
            g_s.fog = l.fog;
        }
    }

    bool keepsBehind() { return g_object != 0u; }
    bool keepsPoses() { return g_objectPosed; }
    void hiddenTriangles(const Vertex *vertices, uint32_t count, const uint32_t *numbers)
    {
        if (!g_objectPosed || count == 0u)
            return;
        g_hiddenVertices.insert(g_hiddenVertices.end(), vertices, vertices + count);
        g_hiddenNumbers.insert(g_hiddenNumbers.end(), numbers, numbers + count / 3u);
        g_hidden.push_back({g_object, count / 3u});
    }

    namespace
    {
        // The part of the triangles that the older matrix has in front of the camera's near plane and the newer one behind
        // it, appended to `out`: what a frame between the two still shows and the newer one's cut left out. `half`: half
        // the picture's width. The near plane as shino_native3d.cpp cuts there: w 1, and nearer past the 4:3 view's sides.
        void leftBehind(const std::vector<Vertex> &triangles, const float *older, const float *newer, float half, std::vector<Vertex> &out)
        {
            const float share = consoleShare(), side = half * share, nearest = kSideNear * share;
            const auto w = [](const float *m, const Vertex &v) { return m[3] * v.x + m[7] * v.y + m[11] * v.z + m[15]; };
            const auto x = [&](const float *m, const Vertex &v) { return m[0] * v.x + m[4] * v.y + m[8] * v.z + m[12] - half * w(m, v); };
            for (size_t t = 0; t + 2 < triangles.size(); t += 3)
            {
                // Most have nothing to show, all of them behind the camera in both frames: seen by their corners alone, not
                // cut plane by plane (9 % of the game thread's time in the castle at 48:9; issue #62).
                const float n0 = w(newer, triangles[t]), n1 = w(newer, triangles[t + 1]), n2 = w(newer, triangles[t + 2]);
                if (n0 > 1.01f && n1 > 1.01f && n2 > 1.01f)
                    continue;
                const float o0 = w(older, triangles[t]), o1 = w(older, triangles[t + 1]), o2 = w(older, triangles[t + 2]);
                const float furthest = std::max({o0, o1, o2}), closest = std::min({o0, o1, o2});
                if (furthest < std::min(nearest, 1.001f))
                    continue;
                for (int part = 0; part < (share < 1.0f ? 3 : 1); ++part) // past the plane; nearer, to the left and to the right
                {
                    if (part == 0 ? furthest < 1.001f : furthest < nearest || closest > 1.001f)
                        continue;
                    // (the newer's plane a hundredth over the cut's: no seam between the two)
                    const auto inside = [&](int plane, const Vertex &v) {
                        switch (plane)
                        {
                        case 0: return 1.01f - w(newer, v);
                        case 1: return part == 0 ? w(older, v) - 1.001f : w(older, v) - nearest;
                        case 2: return 1.001f - w(older, v);
                        default: return (part == 1 ? -x(older, v) : x(older, v)) - side;
                        }
                    };
                    Vertex poly[12];
                    uint32_t n = 3;
                    std::copy(&triangles[t], &triangles[t] + 3, poly);
                    for (int plane = 0; plane < (part == 0 ? 2 : 4) && n >= 3; ++plane)
                    {
                        Vertex kept[12];
                        uint32_t m = 0;
                        for (uint32_t i = 0; i < n; ++i)
                        {
                            const Vertex &a = poly[i], &b = poly[(i + 1) % n];
                            const float da = inside(plane, a), db = inside(plane, b);
                            if (da >= 0.0f && m < 12)
                                kept[m++] = a;
                            if ((da >= 0.0f) == (db >= 0.0f) || m >= 12)
                                continue;
                            const float at = da / (da - db);
                            const auto mix = [at](float from, float to) { return from + (to - from) * at; };
                            Vertex v = a;
                            v.x = mix(a.x, b.x), v.y = mix(a.y, b.y), v.z = mix(a.z, b.z);
                            v.u = mix(a.u, b.u), v.v = mix(a.v, b.v), v.fog = mix(a.fog, b.fog);
                            v.rgba = 0;
                            for (int shift = 0; shift < 32; shift += 8)
                                v.rgba |= (static_cast<uint32_t>(mix(float((a.rgba >> shift) & 0xFFu), float((b.rgba >> shift) & 0xFFu)) + 0.5f) & 0xFFu) << shift;
                            kept[m++] = v;
                        }
                        std::copy(kept, kept + m, poly);
                        n = m;
                    }
                    for (uint32_t i = 1; i + 1 < n; ++i)
                        for (const uint32_t k : {0u, i, i + 1u})
                            out.push_back(poly[k]);
                }
            }
        }
    }

    void nativeTriangles(uint64_t prim, const float matrix[16], const Vertex *vertices, uint32_t count, bool nearCut,
                         const Vertex *behind, uint32_t behindCount, const uint32_t *numbers, bool character)
    {
        if (prim != ~0ull)
            writeRegister(0x00, prim);
        const uint64_t attrs = (g_s.prmodecont & 1u) ? g_s.prim : (g_s.prmode & ~7ull) | (g_s.prim & 7u);
        const Maker make = makerFor(attrs);
        const Context &c = *make.c;
        // GS screen pixels to window pixels: less the context's XYOFFSET (12.4), as vertexKick takes it off.
        std::array<float, 16> m;
        std::copy(matrix, matrix + 16, m.begin());
        const float ox = float(c.xyoffset & 0xFFFFu) / 16.0f, oy = float((c.xyoffset >> 32) & 0xFFFFu) / 16.0f;
        for (int col = 0; col < 4; ++col)
        {
            m[4 * col + 0] -= ox * m[4 * col + 3];
            m[4 * col + 1] -= oy * m[4 * col + 3];
        }
        // Widescreen: 2D drawn through a camera (flat and unturned: x from the vertices' x (and z: the letters' 520 adds
        // it), y from their y alone; the radar's needle is a turned 3D model, moved by its camera) is a HUD piece narrowed
        // towards the middle (regroupHud), its bounds as drawn for 4:3.
        HudPiece text;
        const float width = frameWidth(c);
        const bool flat = narrowing() && count != 0u && width > 0.0f && m[3] == 0.0f && m[7] == 0.0f && m[11] == 0.0f &&
                          m[15] > 0.0f && m[0] > 0.0f && m[1] == 0.0f && m[2] == 0.0f && m[4] == 0.0f && m[9] == 0.0f;
        if (flat)
        {
            // (the letters' view is the radar's, shifted sideways for its ring (shino_port.cpp, 0x10b1f0): their places
            // take the shift off at the view's plane, 1 away, and they are 1.1 away: a tenth of it was left, up to 5
            // pixels to the right in 48:9, "Okay" leaving its button (issue #47). In 4:3 there is none.)
            m[12] += m[8];
            m[8] = 0.0f;
            float x0 = 0.0f, x1 = 0.0f, y0 = 0.0f, y1 = 0.0f;
            for (uint32_t i = 0; i < count; ++i)
            {
                const Vertex &v = vertices[i];
                const float x = (m[0] * v.x + m[8] * v.z + m[12]) / m[15], y = (m[5] * v.y + m[13]) / m[15];
                x0 = i ? std::min(x0, x) : x, x1 = i ? std::max(x1, x) : x;
                y0 = i ? std::min(y0, y) : y, y1 = i ? std::max(y1, y) : y;
            }
            const float middle = width * 0.5f;
            text.x0 = middle + (x0 - middle) / kWide, text.x1 = middle + (x1 - middle) / kWide;
            text.y0 = y0, text.y1 = y1, text.anchor = middle, text.width = width, text.unit = m[15] / m[0], text.text = true;
            if (static const bool dump = std::getenv("SHINO_DUMP_NARROW") != nullptr; dump)
                std::printf("[narrow] flip %llu text x %.1f-%.1f y %.1f-%.1f tbp %x\n", static_cast<unsigned long long>(g_flips), text.x0,
                            text.x1, y0, y1, static_cast<uint32_t>(c.tex0 & 0x3FFFu));
            // (letters wholly off the 4:3 screen were never seen: the Settings page's stray "/" at 775 of 512, right of
            // Aspect Ratio's row, shown by the widened view in 48:9 (issue #21))
            if (text.x0 >= width || text.x1 <= 0.0f)
                return;
        }
        // The radar's needle (no divide by w, turned): drawn last, at a depth just past the near plane (65,200 of 65,535),
        // which the walls kept nearer beside a widened view hid. In front of all there.
        const bool needle = g_wideFrame && !flat && count != 0u && m[3] == 0.0f && m[7] == 0.0f && m[11] == 0.0f && m[15] > 0.0f;
        if (needle)
            m[14] += 65535.0f * m[15];
        // widescreen: the main view's 3D makes the next frame a widened one (not its 2D: letters through the camera)
        if (!(count != 0u && m[3] == 0.0f && m[7] == 0.0f && m[11] == 0.0f && m[15] > 0.0f && m[0] > 0.0f && m[1] == 0.0f &&
              m[2] == 0.0f && m[4] == 0.0f && m[9] == 0.0f))
            noteDraw();
        Batch *into = nullptr, *alsoInto = nullptr;
        uint32_t lo = 255, hi = 0; // the vertices' alpha (Gouraud: the triangles' corners)
        for (uint32_t i = 0; i < count; ++i)
        {
            lo = std::min(lo, vertices[i].rgba >> 24);
            hi = std::max(hi, vertices[i].rgba >> 24);
        }
        for (uint32_t i = 0; i < behindCount; ++i)
        {
            lo = std::min(lo, behind[i].rgba >> 24);
            hi = std::max(hi, behind[i].rgba >> 24);
        }
        const auto [alo, ahi] = count || behindCount ? sourceAlpha(make, lo, hi) : std::pair<uint32_t, uint32_t>{0u, 255u};
        g_character = character;
        const bool placed = targetFor(make, into, alsoInto, &m, alo, ahi);
        g_character = false;
        if (!placed)
            return;
        if (g_object != 0u)
            for (Batch *b : {into, alsoInto})
                if (b && b->cornerCount == 0u) // (a new one: vertices spread over its first draw)
                    for (; b->cornerCount < std::min(count, between::kCorners); ++b->cornerCount)
                    {
                        const Vertex &v = vertices[size_t(b->cornerCount) * count / std::min(count, between::kCorners)];
                        b->corners[b->cornerCount][0] = v.x, b->corners[b->cornerCount][1] = v.y, b->corners[b->cornerCount][2] = v.z;
                    }
        // Cut at the camera's near plane: in a frame between the game's the camera is not the one they were cut for, and
        // a corner nearer than the plane, or behind it, keeps the range's end rather than wraps.
        // (and in a widened view, whose sides are cut nearer than the console's plane)
        if (nearCut && (g_object != 0u || g_wideFrame))
            for (Batch *b : {into, alsoInto})
                if (b)
                {
                    b->material.depthClamp = true;
                    b->behind.insert(b->behind.end(), behind, behind + behindCount);
                }
        if (needle)
            for (Batch *b : {into, alsoInto})
                if (b)
                    b->material.depthClamp = true;
        const uint32_t first = g_renderer.builtVertices();
        Vertex *p = place(into, alsoInto, count);
        std::copy(vertices, vertices + count, p);
        if (numbers && g_objectPosed)
            for (Batch *b : {into, alsoInto})
                if (b)
                    b->numbers.insert(b->numbers.end(), numbers, numbers + count / 3u);
        if (flat) // (regrouped at the flip)
        {
            text.first = first;
            text.count = g_renderer.builtVertices() - first;
            g_hudPieces.push_back(text);
        }
        g_prims += count / 3;
        if (static const bool sum = std::getenv("SHINO_CHECKSUM") != nullptr; sum) // the native batches' own: matrix and vertices
        {
            for (const uint8_t b : std::bit_cast<std::array<uint8_t, sizeof(m)>>(m))
                g_nativeChecksum = (g_nativeChecksum ^ b) * 0x100000001B3ull;
            for (uint32_t i = 0; i < count; ++i)
                for (const uint8_t b : std::bit_cast<std::array<uint8_t, sizeof(Vertex)>>(vertices[i]))
                    g_nativeChecksum = (g_nativeChecksum ^ b) * 0x100000001B3ull;
        }
    }

    namespace
    {
        // The screen clear under way: its sprites (x0, y0, x1, y1 in the context's pixels, colour, Z), and how many
        // clears and sprites were drawn so.
        struct ClearSprite
        {
            float x0, y0, x1, y1;
            uint32_t rgba, z;
        };
        struct Clear
        {
            bool active = false;
            std::vector<ClearSprite> sprites;
            float pending[2] = {};
            uint32_t pendingZ = 0;
            bool half = false; // a sprite's first corner kept
            int candidate = -1; // clearMaybe: the registers of 0x447d00's order seen so far (-1: none)
            uint64_t clears = 0, merged = 0, rectangles = 0, unmarked = 0;
        } g_clear;

        // The clear's sprites drawn: one rectangle when they share their colour and Z and tile it (each column side by
        // side, no overlap), each as it is otherwise; with the clear's own PRIM, FRAME (its colour mask), ZBUF and TEST.
        void clearFlush()
        {
            Clear &c = g_clear;
            if (c.sprites.empty())
                return;
            const bool was = g_nativeDraw;
            g_nativeDraw = true;
            struct Restore
            {
                bool was;
                ~Restore() { g_nativeDraw = was; }
            } restore{was};
            const uint64_t attrs = (g_s.prmodecont & 1u) ? g_s.prim : (g_s.prmode & ~7ull) | (g_s.prim & 7u);
            float x0 = c.sprites[0].x0, y0 = c.sprites[0].y0, x1 = c.sprites[0].x1, y1 = c.sprites[0].y1, area = 0.0f;
            bool alike = true;
            for (const ClearSprite &p : c.sprites)
            {
                x0 = std::min(x0, p.x0), y0 = std::min(y0, p.y0), x1 = std::max(x1, p.x1), y1 = std::max(y1, p.y1);
                area += (p.x1 - p.x0) * (p.y1 - p.y0);
                alike &= p.rgba == c.sprites[0].rgba && p.z == c.sprites[0].z;
            }
            auto draw = [&](float a, float b, float e, float d, uint32_t rgba, uint32_t z) {
                GsVertex g[2] = {};
                g[0].x = a, g[0].y = b, g[1].x = e, g[1].y = d;
                for (GsVertex &v : g)
                {
                    v.z = z;
                    v.rgba = rgba;
                    v.q = 1.0f;
                    v.fog = 0xFFu;
                }
                emit(g, 2, 6, (attrs & ~7ull) | 6u);
                ++c.rectangles;
            };
            if (alike && std::fabs(area - (x1 - x0) * (y1 - y0)) < 0.5f)
            {
                draw(x0, y0, x1, y1, c.sprites[0].rgba, c.sprites[0].z);
                c.merged += c.sprites.size();
            }
            else
                for (const ClearSprite &p : c.sprites)
                    draw(p.x0, p.y0, p.x1, p.y1, p.rgba, p.z);
            c.sprites.clear();
        }
    }

    void clearMaybe() { g_clear.candidate = 0; }

    void clearBegin()
    {
        g_clear.candidate = -1;
        g_clear.active = true;
        g_clear.half = false;
        g_clear.sprites.clear();
        ++g_clear.clears;
    }

    void clearEnd()
    {
        clearFlush();
        g_clear.active = false;
        g_clear.candidate = -1;
    }

    void writeRegister(uint32_t address, uint64_t value)
    {
        State &s = g_s;
        if (g_clear.candidate >= 0) // an unmarked packet that may be the clear: its registers in 0x447d00's order
        {
            static const uint32_t order[7] = {0x4C, 0x4E, 0x45, 0x47, 0x18, 0x40, 0x00};
            const int at = g_clear.candidate;
            const bool fits = address == order[at] && (address != 0x47 || ((value >> 16) & 7u) == 3u) // ZTE, ZTST always
                              && (address != 0x00 || (value & 0x7FFu) == 6u);                         // a flat sprite
            g_clear.candidate = fits ? at + 1 : -1;
            if (g_clear.candidate == 7)
            {
                clearBegin();
                ++g_clear.unmarked;
            }
            if (g_clear.active && address == 0x00) // (the PRIM itself, set as it comes)
            {
                s.prim = value;
                g_queue.clear();
                return;
            }
        }
        if (g_clear.active) // the screen clear: its sprites kept (PRIM sprite, RGBAQ, XYZ2 / XYZF2), drawn at its end
        {
            if (address == 0x04 || address == 0x05 || address == 0x0C || address == 0x0D)
            {
                const uint64_t attrs = (s.prmodecont & 1u) ? s.prim : (s.prmode & ~7ull) | (s.prim & 7u);
                const Context &c = s.ctx[(attrs >> 9) & 1u];
                const float x = (float(value & 0xFFFFu) - float(c.xyoffset & 0xFFFFu)) / 16.0f;
                const float y = (float((value >> 16) & 0xFFFFu) - float((c.xyoffset >> 32) & 0xFFFFu)) / 16.0f;
                const uint32_t z = (address == 0x04 || address == 0x0C) ? static_cast<uint32_t>(value >> 32) & 0xFFFFFFu
                                                                       : static_cast<uint32_t>(value >> 32);
                if ((attrs & 7u) == 6u && !g_clear.half)
                {
                    g_clear.pending[0] = x, g_clear.pending[1] = y;
                    g_clear.half = true;
                }
                else if ((attrs & 7u) == 6u)
                {
                    g_clear.sprites.push_back({std::min(g_clear.pending[0], x), std::min(g_clear.pending[1], y),
                                               std::max(g_clear.pending[0], x), std::max(g_clear.pending[1], y),
                                               static_cast<uint32_t>(s.rgbaq & 0xFFFFFFFFu), z});
                    g_clear.half = false;
                }
                return;
            }
            if (address != 0x00 && address != 0x01)
                clearFlush(); // the clear's state changes: its rectangle first
        }
        switch (address)
        {
        case 0x00: s.prim = value; g_queue.clear(); break;
        case 0x01: s.rgbaq = value; s.q = std::bit_cast<float>(static_cast<uint32_t>(value >> 32)); break;
        case 0x02: s.s = std::bit_cast<float>(static_cast<uint32_t>(value)); s.t = std::bit_cast<float>(static_cast<uint32_t>(value >> 32)); break;
        case 0x03: s.u = value & 0x3FFFu; s.v = (value >> 16) & 0x3FFFu; break;
        case 0x04: vertexKick(rawXy(value), (value >> 32) & 0xFFFFFFu, static_cast<uint32_t>(value >> 56), true); break;
        case 0x05: vertexKick(rawXy(value), static_cast<uint32_t>(value >> 32), s.fog, true); break;
        case 0x0C: vertexKick(rawXy(value), (value >> 32) & 0xFFFFFFu, static_cast<uint32_t>(value >> 56), false); break;
        case 0x0D: vertexKick(rawXy(value), static_cast<uint32_t>(value >> 32), s.fog, false); break;
        case 0x06: case 0x07: s.ctx[address - 0x06].tex0 = value; break;
        case 0x08: case 0x09: s.ctx[address - 0x08].clamp = value; break;
        case 0x0A: s.fog = static_cast<uint32_t>(value >> 56); break;
        case 0x14: case 0x15: s.ctx[address - 0x14].tex1 = value; break;
        case 0x16: case 0x17: // TEX2: TEX0's PSM (bits 20-25) and palette fields (37-63) only
        {
            constexpr uint64_t fields = (0x3Full << 20) | (~0ull << 37);
            uint64_t &t = s.ctx[address - 0x16].tex0;
            t = (t & ~fields) | (value & fields);
            break;
        }
        case 0x18: case 0x19: s.ctx[address - 0x18].xyoffset = value; break;
        case 0x45: // DTHE (not drawn): the port's mark of the view whose draws follow (shino_port.cpp)
            g_view = static_cast<ViewKind>((value >> 8) & 0xFFu);
            if (g_view == ViewKind::MainWide)
                g_frameWide = true;
            break;
        case 0x1A: s.prmodecont = value; break;
        case 0x1B: s.prmode = value; break;
        case 0x1C: s.texclut = value; break;
        case 0x3B: s.texa = value; break;
        case 0x3D: s.fogcol = value; break;
        case 0x40: case 0x41: s.ctx[address - 0x40].scissor = value; break;
        case 0x42: case 0x43: s.ctx[address - 0x42].alpha = value; break;
        case 0x47: case 0x48: s.ctx[address - 0x47].test = value; break;
        case 0x4C: case 0x4D: s.ctx[address - 0x4C].frame = value; break;
        case 0x4E: case 0x4F: s.ctx[address - 0x4E].zbuf = value; break;
        case 0x50: s.bitbltbuf = value; break;
        case 0x51: s.trxpos = value; break;
        case 0x52: s.trxreg = value; break;
        case 0x53: // TRXDIR: 0 host to local starts with the next IMAGE data; 2 local to local is a copy
            if ((value & 3u) == 0)
            {
                Image &im = g_image;
                imageFlush(); // a transfer cut short: what came of it
                im.psm = (s.bitbltbuf >> 56) & 0x3Fu;
                im.bp = (s.bitbltbuf >> 32) & 0x3FFFu;
                im.bw = std::max<uint32_t>((s.bitbltbuf >> 48) & 0x3Fu, 1u);
                im.x0 = (s.trxpos >> 32) & 0x7FFu;
                im.y0 = (s.trxpos >> 48) & 0x7FFu;
                im.w = s.trxreg & 0xFFFu;
                im.h = (s.trxreg >> 32) & 0xFFFu;
                im.x = im.y = 0;
                im.carry = im.carryBits = 0;
                const uint32_t bits = im.psm == 0x01 || im.psm == 0x31 ? 24u : (im.psm & 0xFu) == 0x2 || (im.psm & 0xFu) == 0xA ? 16u
                                      : im.psm == 0x13 || im.psm == 0x1B ? 8u : im.psm == 0x14 || im.psm == 0x24 || im.psm == 0x2C ? 4u : 32u;
                im.need = static_cast<uint32_t>((uint64_t(im.w) * im.h * bits / 8u + 15u) / 16u * 16u);
                im.data.clear();
                im.active = im.need != 0;
                ++g_uploads;
                ++g_generation;
            }
            else if ((value & 3u) == 2) // local to local: a rectangle copied pixel by pixel
            {
                const uint32_t spsm = (s.bitbltbuf >> 24) & 0x3Fu, sbp = s.bitbltbuf & 0x3FFFu, sbw = std::max<uint32_t>((s.bitbltbuf >> 16) & 0x3Fu, 1u);
                const uint32_t dpsm = (s.bitbltbuf >> 56) & 0x3Fu, dbp = (s.bitbltbuf >> 32) & 0x3FFFu, dbw = std::max<uint32_t>((s.bitbltbuf >> 48) & 0x3Fu, 1u);
                const uint32_t sx = s.trxpos & 0x7FFu, sy = (s.trxpos >> 16) & 0x7FFu, dx = (s.trxpos >> 32) & 0x7FFu, dy = (s.trxpos >> 48) & 0x7FFu;
                const uint32_t w = s.trxreg & 0xFFFu, h = (s.trxreg >> 32) & 0xFFFu;
                ++g_generation;
                for (uint32_t y = 0; y < h; ++y)
                    for (uint32_t x = 0; x < w; ++x)
                        writePixel(dpsm, dbp, dbw, dx + x, dy + y, readPixel(spsm, sbp, sbw, sx + x, sy + y));
            }
            break;
        case 0x54: // HWREG: image data written as a register
        {
            uint8_t q[8];
            std::memcpy(q, &value, 8);
            imageBytes(q, 8); // half a quadword of the image's pixels
            break;
        }
        default: break;
        }
    }

    namespace
    {
        void packedOne(uint32_t r, uint64_t lo, uint64_t hi);
    }
    void packed(uint32_t r, uint64_t lo, uint64_t hi) { packedOne(r, lo, hi); }

    // A PACKED tag's data (loops x nreg quadwords) in VU1 data memory from quadword `at` (wrapping at 1024): the
    // registers in turn, all in this file (no call a quadword).
    void packedRun(const uint8_t *vuMemory, uint32_t at, uint64_t regs, uint32_t nreg, uint32_t loops)
    {
        if (packedFast(vuMemory, at, regs, nreg, loops))
            return;
        for (uint32_t l = 0; l < loops; ++l)
            for (uint32_t k = 0; k < nreg; ++k, ++at)
            {
                uint64_t lo, hi;
                const uint8_t *q = vuMemory + 16 * (at & 0x3FFu);
                std::memcpy(&lo, q, 8);
                std::memcpy(&hi, q + 8, 8);
                packedOne(static_cast<uint32_t>(regs >> (4 * k)) & 0xFu, lo, hi);
            }
    }

    namespace
    {
    inline void packedOne(uint32_t r, uint64_t lo, uint64_t hi)
    {
        State &s = g_s;
        switch (r)
        {
        case 0x0: writeRegister(0x00, lo & 0x7FFu); break;
        case 0x1: // RGBAQ: R G B A in the four words' low bytes, Q from the last ST
            s.rgbaq = (lo & 0xFFu) | ((lo >> 24) & 0xFF00u) | ((hi & 0xFFu) << 16) | ((hi >> 8) & 0xFF000000u) |
                      (uint64_t(std::bit_cast<uint32_t>(s.q)) << 32);
            break;
        case 0x2: // ST, and Q for the next RGBAQ
            s.s = std::bit_cast<float>(static_cast<uint32_t>(lo));
            s.t = std::bit_cast<float>(static_cast<uint32_t>(lo >> 32));
            s.q = std::bit_cast<float>(static_cast<uint32_t>(hi));
            break;
        case 0x3: s.u = lo & 0x3FFFu; s.v = (lo >> 32) & 0x3FFFu; break;
        case 0x4: // XYZF2 (ADC: XYZF3)
            vertexKick((lo & 0xFFFFu) | (((lo >> 32) & 0xFFFFu) << 32), (hi >> 4) & 0xFFFFFFu, (hi >> 36) & 0xFFu, !((hi >> 47) & 1u));
            break;
        case 0x5: // XYZ2 (ADC: XYZ3)
            vertexKick((lo & 0xFFFFu) | (((lo >> 32) & 0xFFFFu) << 32), static_cast<uint32_t>(hi), s.fog, !((hi >> 47) & 1u));
            break;
        case 0xA: s.fog = (hi >> 36) & 0xFFu; break;
        case 0xC: vertexKick((lo & 0xFFFFu) | (((lo >> 32) & 0xFFFFu) << 32), (hi >> 4) & 0xFFFFFFu, (hi >> 36) & 0xFFu, false); break;
        case 0xD: vertexKick((lo & 0xFFFFu) | (((lo >> 32) & 0xFFFFu) << 32), static_cast<uint32_t>(hi), s.fog, false); break;
        case 0xE: writeRegister(static_cast<uint32_t>(hi & 0xFFu), lo); break; // A+D
        case 0xF: break;
        default: writeRegister(r, lo); break; // TEX0_1/2, CLAMP_1/2: the register's value as is
        }
    }

    } // namespace

    void reglist(uint32_t r, uint64_t value) { writeRegister(r, value); }

    void imageBegin() {}

    // An upload's quadwords gathered; complete, written to the local memory, unless they are the bytes the
    // destination already holds from the same upload (Uploaded).
    void imageData(const uint8_t *quadword) { imageBytes(quadword, 16); }

    namespace
    {
        // An upload's pixels written: `src` holds them all (`size` bytes, at least im.need), straight from the DMA data
        // or gathered. The game's uploads are all CT32 or CT16 (its 4- and 8-bit textures sent as 32- and 16-bit
        // pixels): whole blocks when aligned (writeBlock32 / 16: each compared as it is stored), rows otherwise. A page
        // is marked written only where a value changed.
        void writeUpload(const uint8_t *src, size_t size)
        {
            Image &im = g_image;
            g_uploadBytes[im.psm & 63u] += im.need;
            ++g_uploadCount[im.psm & 63u];
            if (size >= im.need && im.x == 0 && im.y == 0 && (im.psm == 0x00 || im.psm == 0x30 || im.psm == 0x02))
            {
                uint16_t *mem16 = reinterpret_cast<uint16_t *>(g_mem.data());
                const bool ct16 = im.psm == 0x02;
                const uint32_t blockW = ct16 ? 16u : 8u, bpp = ct16 ? 2u : 4u;
                if (im.x0 % blockW == 0 && im.w % blockW == 0 && im.y0 % 8u == 0 && im.h % 8u == 0)
                {
                    ++g_uploadsByBlock;
                    const uint32_t stride = im.w * bpp;
                    for (uint32_t by = 0; by < im.h; by += 8)
                        for (uint32_t bx = 0; bx < im.w; bx += blockW)
                        {
                            const uint32_t x = im.x0 + bx, y = im.y0 + by;
                            uint32_t at;
                            if (ct16)
                            {
                                const uint32_t b = im.bp + ((y >> 6) * im.bw << 5) + ((x >> 6) << 5) + kBlock16[(y >> 3) & 7][(x >> 4) & 3];
                                at = ((b << 7) & 0x1FFF80u) * 2u;
                            }
                            else
                            {
                                const uint32_t b = im.bp + ((y >> 5) * im.bw << 5) + ((x >> 6) << 5) + kBlock32[(y >> 3) & 3][(x >> 3) & 7];
                                at = ((b << 6) & 0xFFFC0u) * 4u;
                            }
                            const uint8_t *rows = src + by * stride + bx * bpp;
                            ++g_blocksCompared;
                            if (ct16 ? writeBlock16(memBytes() + at, rows, stride) : writeBlock32(memBytes() + at, rows, stride))
                            {
                                ++g_blocksChanged;
                                touch(at / 4u);
                            }
                        }
                }
                else if (++g_uploadsByRow; ct16)
                    for (uint32_t y = 0; y < im.h; ++y)
                        for (uint32_t x = 0; x < im.w; ++x, src += 2)
                        {
                            uint16_t value;
                            std::memcpy(&value, src, 2);
                            const uint32_t a = addr16(im.bp, im.bw, im.x0 + x, im.y0 + y, false);
                            if (mem16[a] != value)
                            {
                                mem16[a] = value;
                                touch(a >> 1);
                            }
                        }
                else
                    for (uint32_t y = 0; y < im.h; ++y)
                        for (uint32_t x = 0; x < im.w; ++x, src += 4)
                        {
                            uint32_t value;
                            std::memcpy(&value, src, 4);
                            const uint32_t a = addr32(im.bp, im.bw, im.x0 + x, im.y0 + y);
                            if (g_mem[a] != value)
                            {
                                g_mem[a] = value;
                                touch(a);
                            }
                        }
                im.active = false;
                return;
            }
            ++g_uploadsByPixel;
            for (size_t at = 0; at + 16 <= size && im.active; at += 16)
                imageQuadword(src + at);
            im.active = false;
        }
    }

    void imageBytes(const uint8_t *bytes, uint32_t count)
    {
        Image &im = g_image;
        if (!im.active)
            return;
        if (im.data.empty() && count >= im.need) // all of it here: written from the DMA data, no copy
        {
            writeUpload(bytes, count);
            return;
        }
        im.data.insert(im.data.end(), bytes, bytes + count);
        if (im.data.size() < im.need)
            return;
        writeUpload(im.data.data(), im.data.size());
        im.data.clear();
    }

    // What came of an upload cut short (a new TRXDIR before its data was all there), written as it is.
    void imageFlush()
    {
        Image &im = g_image;
        if (!im.active)
            return;
        writeUpload(im.data.data(), im.data.size());
        im.data.clear();
    }

    void imageQuadword(const uint8_t *quadword)
    {
        Image &im = g_image;
        switch (im.psm)
        {
        case 0x00: case 0x30:
            for (int i = 0; i < 4; ++i) { uint32_t v; std::memcpy(&v, quadword + 4 * i, 4); imagePixel(v); }
            break;
        case 0x01: case 0x31: // three bytes a pixel, across quadwords
            for (int i = 0; i < 16; ++i)
            {
                im.carry |= uint32_t(quadword[i]) << im.carryBits;
                if ((im.carryBits += 8) == 24) { imagePixel(im.carry); im.carry = im.carryBits = 0; }
            }
            break;
        case 0x02: case 0x0A: case 0x32: case 0x3A:
            for (int i = 0; i < 8; ++i) { uint16_t v; std::memcpy(&v, quadword + 2 * i, 2); imagePixel(v); }
            break;
        case 0x13: case 0x1B:
            for (int i = 0; i < 16; ++i) imagePixel(quadword[i]);
            break;
        case 0x14: case 0x24: case 0x2C:
            for (int i = 0; i < 16; ++i) { imagePixel(quadword[i] & 15u); imagePixel(quadword[i] >> 4); }
            break;
        default: break;
        }
        if (im.y >= im.h)
            im.active = false;
    }

    // The frame shown (DISPFB's FBP) published: its draws as the overlay, mapped by the context's XYOFFSET.
    void flip(Runtime *rt, R5900Context *ctx, uint64_t dispfb, uint64_t display)
    {
        ++g_flips;
        // Widescreen: this frame shown 16:9 when its main view was drawn so (by the game, widened) and drew 3D; movies
        // and the menus' pictures stay 4:3
        {
            if (static const bool trace = std::getenv("SHINO_TRACE_WIDE") != nullptr; trace && g_flips % 50 == 0)
                std::printf("[shino:wide] flip %llu main view widened %d drew %d\n", static_cast<unsigned long long>(g_flips),
                            g_frameWide, g_frameHad3D);
            if (static const int every = std::getenv("SHINO_TRACE_PACKET_DRAWS") ? std::atoi(std::getenv("SHINO_TRACE_PACKET_DRAWS")) : 0;
                every > 0 && g_flips % every == 0)
            {
                const PacketDraws &p = g_packetDraws;
                std::printf("[shino:packets] flip %llu drawn from packets: VU1 %llu, DIRECT %llu, GIF %llu\n",
                            static_cast<unsigned long long>(g_flips), (unsigned long long)p.prims[1], (unsigned long long)p.prims[2],
                            (unsigned long long)p.prims[3]);
                for (const auto &k : p.kinds)
                    std::printf("[shino:packets]   %s\n", k.second.c_str());
                g_packetDraws = {};
            }
            if (static const bool changes = std::getenv("SHINO_TRACE_WIDE_CHANGES") != nullptr; changes && g_wideFrame != g_lastWide)
                std::printf("[shino:wide] flip %llu shown %s (main view widened %d drew %d)\n",
                            static_cast<unsigned long long>(g_flips), g_lastWide ? "4:3" : "16:9", g_frameWide, g_frameHad3D);
            g_lastWide = g_wideFrame;
            if (widescreenShown)
                widescreenShown(g_lastWide ? g_wideAspect : 0.0f);
            g_wideFrame = g_wantAspect > 0.0f && g_frameHad3D; // the next frame's
            g_frameWide = g_frameHad3D = false;
            g_view = ViewKind::Unmarked;
        }
        auto &renderer = bozo::render::Renderer::instance();
        regroupHud(renderer); // widescreen: the HUD's elements narrowed whole (each piece's anchor its element's)
        const uint32_t fbp = dispfb & 0x1FFu;
        g_displayFbp = fbp;
        if (std::find(g_frameBuffers.begin(), g_frameBuffers.end(), fbp * 32u) == g_frameBuffers.end())
        {
            std::rotate(g_frameBuffers.rbegin(), g_frameBuffers.rbegin() + 1, g_frameBuffers.rend());
            g_frameBuffers[0] = fbp * 32u;
        }
        if (!g_survey.empty() && g_flips % 250 == 0)
        {
            std::printf("[shino:survey] flips %llu:\n", (unsigned long long)g_flips);
            for (const auto &[what, count] : g_survey)
                std::printf("[shino:survey]   %8llu %s\n", (unsigned long long)count, what.c_str());
            g_survey.clear();
        }
        bozo::render::Screen screen;
        const uint64_t off = g_s.ctx[0].xyoffset;
        screen.originX = 0.0f; // the vertices are window pixels already (vertexKick)
        screen.originY = 0.0f;
        // DISPLAY1: DW (32-43) + 1 over MAGH (23-26) + 1 is the width in frame pixels; DH (44-54) + 1 the height in
        // lines, the frame's own in interlaced frame mode (Shinobido's 512 x 512 PAL frame).
        const uint32_t magh = ((display >> 23) & 0xFu) + 1u, dw = ((display >> 32) & 0xFFFu) + 1u, dh = ((display >> 44) & 0x7FFu) + 1u;
        screen.width = display ? float(dw / magh) : 512.0f;
        screen.height = display ? float(dh) : 512.0f;
        // The Z buffer's range from ZBUF's PSMZ: Z32, Z24, Z16 / Z16S.
        const uint32_t psmz = (g_s.ctx[0].zbuf >> 24) & 0xFu;
        screen.depthMax = psmz == 0u ? 4294967295.0f : psmz == 1u ? 16777215.0f : 65535.0f;
        std::optional<prof::Scope> timed(std::in_place, prof::Submit); // up to the frame's end (pacing is not counted)
        renderer.continueFrame(screen); // the frame's vertices, made since the last flip, kept
        uint64_t shown = 0;
        // The frame's draws in submission order through the 3D path: the GS's depth test (TEST, ZBUF) on GS Z, the
        // vertices window pixels already (an identity matrix).
        static const float kIdentity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        if (auto it = g_frameDraws.find(fbp); it != g_frameDraws.end())
        {
            softLast(it->second);
            // Frames between the game's (the Video tab's frame rate over 60): the native objects' batches keyed by the
            // body they are of, drawn with its matrix between the two frames'; the rest as the newer frame has them.
            static std::vector<between::Part> parts;
            size_t part = 0;
            parts.clear();
            const bool interpolating = g_renderer.frameRate() != 0; // (the window's thread may set it meanwhile)
            between::Camera camera;
            // Drawn to nothing: a key's matrix in this frame, for the next one's batches with it to come from. Its triangle
            // is a point behind the camera (w under 0), nothing on the screen to tell a jump by.
            const auto drawNothing = [&](uint64_t key, const float *m) {
                const float length = m[3] * m[3] + m[7] * m[7] + m[11] * m[11];
                if (!(length > 0.0f))
                    return;
                Material nothing;
                nothing.colourMask = 0;
                nothing.depthTest = nothing.depthWrite = false;
                Vertex point{};
                const float along = -(m[15] + 10.0f) / length;
                point.x = along * m[3], point.y = along * m[7], point.z = along * m[11];
                const Vertex triangle[3] = {point, point, point};
                renderer.setKey(key);
                renderer.draw(nothing, m, triangle, 3, nullptr);
            };
            if (interpolating)
            {
                for (const Batch &b : it->second)
                    if (b.object != 0u)
                    {
                        const float *toObject = b.object <= g_toObject.size() && g_toObject[b.object - 1u][15] != 0.0f ? g_toObject[b.object - 1u].data() : nullptr;
                        parts.push_back({b.matrix.data(), b.kind, b.corners, b.cornerCount, toObject});
                    }
                camera = between::pair(parts, screen.width, screen.height);
                if (camera.known)
                    drawNothing(camera.key, camera.matrix);
            }
            else
                between::forget();
            // Of a body's alike objects (the same kind), which one: its triangles' ids with the body's key.
            static std::unordered_map<uint64_t, std::pair<uint32_t, uint32_t>> alike; // body and kind -> the last object, its number
            static std::unordered_map<uint32_t, uint64_t> objects; // the posed ones drawn: their triangles' ids start from this
            static std::vector<uint64_t> ids;
            static std::unordered_set<uint64_t> entered; // the bodies that came into view, their own matrices given
            entered.clear();
            // A piece that came into view (between::Part::entered): in the world, under the camera.
            const auto drawEntered = [&](const Batch &b, const between::Part &of, const std::vector<Vertex> &vertices) {
                static std::vector<Vertex> placed;
                placed.assign(vertices.begin(), vertices.end());
                const float *m = of.toWorld;
                for (Vertex &v : placed)
                {
                    const float x = v.x, y = v.y, z = v.z;
                    v.x = m[0] * x + m[4] * y + m[8] * z + m[12];
                    v.y = m[1] * x + m[5] * y + m[9] * z + m[13];
                    v.z = m[2] * x + m[6] * y + m[10] * z + m[14];
                }
                renderer.setKey(camera.key);
                renderer.draw(b.material, camera.matrix, placed.data(), static_cast<uint32_t>(placed.size()), b.texture);
                renderer.setKey(of.key);
            };
            alike.clear();
            objects.clear();
            const auto mix = [](uint64_t h, uint64_t x) {
                h = (h ^ x) * 0x9E3779B97F4A7C15ull;
                return h ^ (h >> 29);
            };
            for (const Batch &b : it->second)
            {
                const between::Part *of = interpolating && b.object != 0u ? &parts[part++] : nullptr;
                if (of && of->entered && entered.insert(of->key).second)
                    drawNothing(of->key, b.matrix.data());
                renderer.setKey(of ? of->key : 0u);
                const bool built = b.count != 0u && b.first + b.count <= renderer.builtVertices(); // (since the last flip only)
                if (built && of && !b.numbers.empty() && b.numbers.size() * 3u == b.count)
                {
                    const uint64_t object = mix(mix(0xCBF29CE484222325ull, of->key), b.kind);
                    const auto [known, first] = objects.try_emplace(b.object, 0u); // (its soft edges come after other objects)
                    if (first)
                    {
                        auto &[last, number] = alike[object];
                        if (last != b.object)
                            last = b.object, ++number;
                        known->second = mix(object, number);
                    }
                    const uint64_t from = known->second;
                    ids.clear();
                    for (const uint32_t t : b.numbers)
                        ids.push_back(t ? mix(from, t) | 1u : 0u);
                    // (drawTracked copies them to the frame's end: not from the frame itself, which may move as it grows)
                    static std::vector<Vertex> posed;
                    const Vertex *made = renderer.appendVertices(0) - renderer.builtVertices();
                    posed.assign(made + b.first, made + b.first + b.count);
                    if (of->entered) // (where its triangles are, for the next frame's to come from)
                    {
                        Material nothing;
                        nothing.colourMask = 0;
                        nothing.depthTest = nothing.depthWrite = false;
                        renderer.drawTracked(nothing, b.matrix.data(), posed.data(), b.count, nullptr, ids.data());
                        drawEntered(b, *of, posed);
                    }
                    else
                        renderer.drawTracked(b.material, b.matrix.data(), posed.data(), b.count, b.texture, ids.data());
                }
                else if (built && of && of->entered)
                {
                    static std::vector<Vertex> own;
                    const Vertex *made = renderer.appendVertices(0) - renderer.builtVertices();
                    own.assign(made + b.first, made + b.first + b.count);
                    drawEntered(b, *of, own);
                }
                else if (built)
                    renderer.drawRange(b.material, b.native ? b.matrix.data() : kIdentity, b.first, b.count, b.texture);
                if (of && of->hasBefore && !b.behind.empty())
                {
                    static std::vector<Vertex> left;
                    left.clear();
                    leftBehind(b.behind, of->before, b.matrix.data(), screen.width * 0.5f, left);
                    if (!left.empty() && of->entered)
                        drawEntered(b, *of, left);
                    else if (!left.empty())
                    {
                        const uint32_t first = renderer.builtVertices(), count = static_cast<uint32_t>(left.size());
                        std::copy(left.begin(), left.end(), renderer.appendVertices(count));
                        renderer.drawRange(b.material, b.matrix.data(), first, count, b.texture);
                    }
                }
                shown += b.count / 3;
            }
            // The posed objects' triangles not drawn, drawn to nothing: one that turns into view by the next frame then has a
            // place to come from. Drawn where the newer frame has it, it stood out beside a limb that moves fast.
            if (!g_hidden.empty())
            {
                static std::vector<Vertex> hidden;
                hidden.clear();
                ids.clear();
                size_t at = 0;
                for (const Hidden &h : g_hidden)
                {
                    if (const auto from = objects.find(h.object); from != objects.end())
                    {
                        hidden.insert(hidden.end(), g_hiddenVertices.begin() + 3 * at, g_hiddenVertices.begin() + 3 * (at + h.count));
                        for (size_t t = at; t < at + h.count; ++t)
                            ids.push_back(mix(from->second, g_hiddenNumbers[t]) | 1u);
                    }
                    at += h.count;
                }
                if (!hidden.empty())
                {
                    Material nothing;
                    nothing.colourMask = 0;
                    nothing.depthTest = nothing.depthWrite = false;
                    renderer.setKey(0u);
                    renderer.drawTracked(nothing, hidden.data(), static_cast<uint32_t>(hidden.size()), nullptr, ids.data());
                }
            }
        }
        g_hidden.clear();
        g_hiddenVertices.clear();
        g_hiddenNumbers.clear();
        renderer.setKey(0u);
        g_object = g_objects = g_spriteObject = 0;
        g_toObject.clear();
        g_objectKind = 0;
        between::endSprites();
        if (static const bool onShinoTestQuad = std::getenv("SHINO_TEST_QUAD") != nullptr; onShinoTestQuad) // presentation check: a red quad over the frame
        {
            Material m;
            m.textured = false;
            m.depthTest = false;
            m.depthWrite = false;
            m.alphaBlend = false;
            Vertex a, b, c2, d;
            a.x = 100; a.y = 100; b.x = 300; b.y = 100; c2.x = 300; c2.y = 300; d.x = 100; d.y = 300;
            a.rgba = b.rgba = c2.rgba = d.rgba = 0x800000FFu;
            const Vertex quad[6] = {a, b, c2, a, c2, d};
            renderer.drawOverlay(m, quad, 6, nullptr);
        }
        for (auto &[f, list] : g_frameDraws)
            if (f != fbp)
                for (const Batch &b : list)
                    g_offscreenPrims += b.count / 3;
        // The lists emptied, kept in the map (emit keeps a pointer to the last one); their vertices went with the frame.
        for (auto &[f, list] : g_frameDraws)
            list.clear();
        menu::draw(screen.width, screen.height, g_lastWide ? kWide : 1.0f, screen.depthMax); // the port's pages in the pause menu, over the frame
        g_drawn.clear();
        renderer.publishOverlay(screen);
        renderer.endFrame();
        if (static const bool onShinoTraceFlip = std::getenv("SHINO_TRACE_FLIP") != nullptr; onShinoTraceFlip && g_flips % 30 == 1)
            std::printf("[shino:flip] %llu fbp=%x shown=%llu triangles, screen %.0fx%.0f (DISPLAY %llx), xyoffset=%llx\n",
                        (unsigned long long)g_flips, fbp, (unsigned long long)shown, screen.width, screen.height,
                        (unsigned long long)display, (unsigned long long)off);
        if (static const bool onShinoTraceDraws = std::getenv("SHINO_TRACE_DRAWS") != nullptr; onShinoTraceDraws && g_flips % 60 == 1)
        {
            const auto draws = renderer.takeFrameDraws();
            std::printf("[shino:draws] flip %llu: lists=%u batches=%u vertices=%u enabled=%d alone=%d\n",
                        (unsigned long long)g_flips, draws.lists, draws.batches, draws.vertices, int(renderer.enabled()),
                        int(renderer.presentsAlone()));
        }
        timed.reset();
        if (prof::on() && g_flips % 250 == 0)
        {
            static uint64_t lookups = 0, hashes = 0, hashed = 0, decodes = 0;
            std::printf("[shino:profile] textures a flip: %.0f looked up, %.0f hashed (%.0f KB), %.1f decoded\n",
                        double(g_lookups - lookups) / 250, double(g_hashes - hashes) / 250,
                        double(g_hashedBytes - hashed) / 250 / 1024, double(g_decodes - decodes) / 250);
            lookups = g_lookups, hashes = g_hashes, hashed = g_hashedBytes, decodes = g_decodes;
            static uint64_t uploads = 0, bytes = 0, blocks = 0, changedBlocks = 0, prims = 0;
            uint64_t uploadBytes = 0;
            for (const uint64_t b : g_uploadBytes)
                uploadBytes += b;
            std::printf("[shino:profile] uploads a flip: %.0f, %.0f KB written, %.0f blocks "
                        "compared, %.0f changed; %.0f primitives\n",
                        double(g_uploads - uploads) / 250,
                        double(uploadBytes - bytes) / 250 / 1024, double(g_blocksCompared - blocks) / 250,
                        double(g_blocksChanged - changedBlocks) / 250, double(g_prims - prims) / 250);
            uploads = g_uploads, bytes = uploadBytes, blocks = g_blocksCompared;
            changedBlocks = g_blocksChanged, prims = g_prims;
        }
        prof::flip();
        // SHINO_CHECKSUM: the running checksums every 500 flips (SHINO_CHECKSUM_EVERY: every n): what the GS translator
        // drew, and the native batches
        static const uint64_t checksumEvery = std::getenv("SHINO_CHECKSUM_EVERY") ? std::max<uint64_t>(1, std::strtoull(std::getenv("SHINO_CHECKSUM_EVERY"), nullptr, 10)) : 500;
        if (static const bool onShinoChecksum = std::getenv("SHINO_CHECKSUM") != nullptr; onShinoChecksum && g_flips % checksumEvery == 0)
            std::printf("[shino:checksum] flip %llu %016llx native %016llx\n", (unsigned long long)g_flips, (unsigned long long)g_checksum,
                        (unsigned long long)g_nativeChecksum);
        bozo::port::frameEnd(rt, ctx);
    }

    uint64_t flips() { return g_flips; }

    // A frame the port starts itself (a movie's picture, runtime/shino_render.cpp): the renderer's beginFrame drops the
    // vertices made since the last flip, so the draws over them go too.
    void dropDraws()
    {
        for (auto &[f, list] : g_frameDraws)
            list.clear();
    }

    void serializeMemory(bozo::state::Archive &a)
    {
        a.begin("gsmem");
        a.raw(g_mem.data(), g_mem.size() * sizeof(uint32_t));
        a.end();
        if (a.loading())
        {
            ++g_generation;
            g_pageGeneration.fill(g_generation);
            ++g_changes;
        }
    }

    void reportState()
    {
        if (g_clear.clears)
            std::printf("[shino:gs] screen clears %llu natively (%llu found unmarked): %llu rectangles (%llu columns merged)\n",
                        (unsigned long long)g_clear.clears, (unsigned long long)g_clear.unmarked,
                        (unsigned long long)g_clear.rectangles, (unsigned long long)g_clear.merged);
        std::printf("[shino:upload] written by block %llu, by row %llu, by pixel %llu\n",(unsigned long long)g_uploadsByBlock,
                    (unsigned long long)g_uploadsByRow, (unsigned long long)g_uploadsByPixel);
        for (uint32_t psm = 0; psm < 64; ++psm)
            if (g_uploadCount[psm])
                std::printf("[shino:upload] psm %02x: %llu uploads, %llu bytes\n", psm, (unsigned long long)g_uploadCount[psm],
                            (unsigned long long)g_uploadBytes[psm]);
        std::printf("[shino:gs] prims=%llu offscreen_triangles=%llu flips=%llu uploads=%llu (blocks changed %llu of %llu) texture_decodes=%llu (art %llu, drawn pictures %llu)\n",
                    (unsigned long long)g_prims, (unsigned long long)g_offscreenPrims, (unsigned long long)g_flips,
                    (unsigned long long)g_uploads, (unsigned long long)g_blocksChanged, (unsigned long long)g_blocksCompared, (unsigned long long)g_decodes,
                    (unsigned long long)g_assets, (unsigned long long)g_pictures);
        if (texdump::enabled())
            std::printf("[shino:texdump] %llu textures written\n", (unsigned long long)texdump::files());
    }
} // namespace shino::gs
