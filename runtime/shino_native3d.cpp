// Native 3D (docs/NATIVE_3D.md): the 3D renderers' batches drawn from VU1 memory by BozoEngine's renderer; the main
// renderer's objects made here whole (SHINO_NATIVE_OBJECTS), no VU code run for them.
//
// The main renderer (microcode set 0x539c40) draws an object in batches: `MSCAL 0` (the setup), then `MSCNT` for each
// next batch (at 0x3968, where the variant ended: back to the batch's prelude at pair 51). The prelude reads the batch's buffer and count (`xtop
// vi1`, `xitop vi9`: four quadwords a vertex, position, UV, colour), the lighting makes each vertex's colour, then `jr
// vi12` enters the variant the object's flags chose. The main variant (pair 1023, 95% of the set's batches) transforms
// the strip by the object's model-view-projection (1008-1011), sets each triangle's ADC from its facing (the cull mode
// at 1023.z), and builds the GS packet: STQ from the UV, RGBA from the colour, XYZF with the fog.
//
// Here the program stops at the variant's entry (vu::Unit::stopAt) and the batch is drawn as triangles in the object's
// space with a matrix to GS screen space, the same transform, colours, fog and culling, without the GS packet.
#include "shino_native3d.h"

#include "bozo/render/renderer.h"
#include "shino_gs.h"
#include "shino_port.h"
#include "shino_vu.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <vector>

namespace shino::native3d
{
    namespace
    {
        // The variants drawn natively: the renderer's microcode (its MPG packet in the executable), the variant's entry
        // pair, the next batches' program (MSCAL), and what the variant does with a strip.
        struct Kind
        {
            uint32_t packet, variant, program;
            bool clipper;        // the main renderer's: ADC by the clip-space determinant, the clipper, the first pass written back
            bool replay = false; // the variant run (its kicks held), then its packets replayed: strips drawn natively
            bool list = false;   // a clipper's triangle list (three vertices a triangle) rather than strips
            bool twoPass = false; // set 0x599510's 657: the strip again with an environment map (see batch())
            bool ortho = false;   // set 0x59d290's 520: the rows applied as they are, no divide by w (see batch())
            bool text = false;    // set 0x5c0120's 198: the menus' text, three quadwords a vertex (see textBatch())
        };
        constexpr Kind kKinds[] = {
            {0x539c30u, 1023u, 0x72du, true},  // the main renderer (next batches: MSCNT at 0x3968), flags 0xa / 0xb
            {0x539c30u, 554u, 0x72du, false},  // the main renderer, its unclipped variant (the characters' 644, the same code)
            {0x539c30u, 1438u, 0x72du, true, false, true}, // the main renderer's clipped triangle lists (flags 0xe / 0xf)
            {0x579a00u, 644u, 0x787u, false},  // the characters' (MSCNT at 0x3c38), flags 0x9: no clipping, screen-space culling
            {0x579a00u, 1113u, 0x787u, true},  // the characters' clipped variant (flags 0xb): the main 1023's code, smaller buffers
            // Sets 0x5cc000 and 0x5e7cd0: the main renderer's and the characters' code (their buffers elsewhere), the
            // variants 21 pairs on, the setup's UVs transformed
            {0x5cc000u, 1044u, 0x742u, true},              // = 1023
            {0x5cc000u, 575u, 0x742u, false},              // = 554
            {0x5cc000u, 1459u, 0x742u, true, false, true}, // = 1438
            {0x5e7cd0u, 665u, 0x79cu, false},              // = 644
            {0x5e7cd0u, 1134u, 0x79cu, true},              // = 1113
            // Set 0x599510 (the characters' code, its own variant table): 657 is 644 and the strip again, environment-mapped
            {0x599510u, 657u, 0x74du, false, false, false, true},
            // ... and 1149 is the characters' 1113 (the clipper) with the same second pass (its tail 0x3a78 makes the
            // first strip from the clipper's output, then the subroutine at 0x3bb8)
            {0x599510u, 1149u, 0x74du, true, false, false, true},
            // Set 0x59d290 (MSCAL 0x2f88): 520 is 657's two passes (the same subroutine, 0x30d8) of a strip made without
            // the divide by w
            {0x59d290u, 520u, 0x5f1u, false, false, false, true, true},
            // Set 0x5c0120: the menus' text and frames (the memory card's screens). Its setup lays out the glyphs (six
            // vertices each from the records at itop, the font's metrics at 975-980); 198 draws them.
            {0x5c0120u, 198u, 0u, false, false, false, false, false, true},
            {0x5c0120u, 290u, 0u, false, false, false, false, false, true}, // fogged; its clipper's batches declined
        };
        constexpr uint32_t kKindCount = sizeof(kKinds) / sizeof(kKinds[0]);
        uint32_t g_kind = 0;   // the kind of the batch drawn last
        // A replayed variant's batch: its vertices in the object's space and on the GS screen, its matrix, and the GIF
        // packets the variant sent (each a tag and its data, EOP set), in order.
        struct Replay
        {
            bool active = false;
            uint32_t count = 0;
            std::vector<std::array<float, 3>> position;
            std::vector<std::array<float, 2>> screen;
            float matrix[16] = {};
            std::vector<std::vector<uint8_t>> packets;
        } g_replay;
        struct ReplayStats
        {
            uint64_t batches = 0, strips = 0, native = 0, other = 0, misaligned = 0;
        } g_replayStats;
        uint32_t g_packet = 0; // the renderer takeOverAt found last
        uint32_t g_objectBatch = 0; // the batch of its object under way (objectStart)

        // ---- The main renderer's setup, natively (verify only, for now) -------------------------------------------
        // The program's VU1 data memory as it starts (the batch at TOP, ITOP vertices, its morph targets after it).
        std::vector<uint8_t> g_raw;
        uint32_t g_rawTop = 0, g_rawCount = 0;
        bool g_rawValid = false;
        struct SetupStats
        {
            uint64_t batches = 0, vertices = 0, positionDiffers = 0, uvDiffers = 0, normalDiffers = 0, colourDiffers = 0, unsupported = 0;
        };
        std::array<SetupStats, 5> g_setup; // by kObjectRenderers
        uint64_t g_setupClamped = 0;       // skinned vertices whose unclamped chain was not finite (nativeSetupCore)
        uint64_t g_skinVertices = 0, g_skinBlends = 0; // skinned vertices, and those whose rows were blended (not the previous one's)
        uint64_t g_pointClamped = 0;       // point-lit vertices whose unclamped light was not finite (nativeSetupCore)

        // What the setup leaves in the batch (four quadwords a vertex: position, UV, colour, normal), from the raw batch:
        // the colours and normals converted (itof0, the normals over 128), the positions and normals blended towards the
        // morph targets after the batch when 1020.w (the weight) is not 0, then the light list from 980 (type 2 a
        // constant colour, 128 a point light) and the colours clamped to 255; times the material colour (1019) in the
        // end. False for a light type not read yet. As the VU's loops do it: most go four vertices at a time, to the
        // batch rounded up to four (vi11) and over the stale vertices past it; the morph of a lit object and the point
        // lights to the batch's own end (vi10). The outputs cover the rounded batch.
        //
        // The characters' (skin): the batch comes in at five quadwords a vertex (position, UV, colour, normal, and four
        // bone weights whose low 16 bits are the bones' indices) and leaves at four, in place: each vertex's matrix the
        // four bones' rows (696-699 past the index) blended by the weights, the position (morphed first, as above, with
        // the targets after the five-quadword batch) and the normal transformed by it; unlit, the colour times the
        // material and slot 3 left alone. The lights after are the main renderer's code, word for word.
        struct SetupOut
        {
            std::vector<std::array<float, 4>> position, uv, colour, normal;
        };
        // Four lanes at a time, each result clamped as the VU's arithmetic (vu::clamped: no NaN, nothing past the
        // largest finite): the same SSE operations as the VU model's, so the same bits.
        inline __m128 ldq(const uint8_t *mem, uint32_t qw) { return _mm_loadu_ps(reinterpret_cast<const float *>(mem + 16u * (qw & 0x3FFu))); }
        inline __m128 cl(__m128 x) { return vu::clamped(x); }
        inline __m128 itof4(__m128 x) { return _mm_cvtepi32_ps(_mm_castps_si128(x)); }
        inline __m128 mul4(__m128 a, __m128 b) { return cl(_mm_mul_ps(a, b)); }
        inline __m128 madd4(__m128 acc, __m128 a, __m128 b) { return cl(_mm_add_ps(acc, _mm_mul_ps(a, b))); }
        template <int L> inline __m128 bc(__m128 x) { return _mm_shuffle_ps(x, x, _MM_SHUFFLE(L, L, L, L)); }
        inline void st4(std::array<float, 4> &d, __m128 x) { _mm_storeu_ps(d.data(), x); }
        inline __m128 ld4(const std::array<float, 4> &d) { return _mm_loadu_ps(d.data()); }
        // The same without the clamps, for a chain whose result comes out finite: then every step's was (an infinity or
        // NaN in a multiply or an add leaves the result one or the other), and clamping a finite value changes nothing,
        // so the bits are the clamped chain's. (No FMA: the build targets SSE2, a multiply and an add stay two roundings.)
        template <bool Clamp> inline __m128 mulC(__m128 a, __m128 b) { return Clamp ? mul4(a, b) : _mm_mul_ps(a, b); }
        template <bool Clamp> inline __m128 maddC(__m128 acc, __m128 a, __m128 b)
        {
            return Clamp ? madd4(acc, a, b) : _mm_add_ps(acc, _mm_mul_ps(a, b));
        }
        inline bool finite4(__m128 x) // every lane finite
        {
            const __m128 magnitude = _mm_andnot_ps(_mm_set1_ps(-0.0f), x);
            return _mm_movemask_ps(_mm_cmplt_ps(magnitude, _mm_set1_ps(std::numeric_limits<float>::infinity()))) == 0xF;
        }
        bool nativeSetupCore(const uint8_t *mem, uint32_t base, uint32_t count, SetupOut &out, bool skin, bool unlitNormals)
        {
            auto F = [&](uint32_t qw, int i) {
                float x;
                std::memcpy(&x, mem + 16u * (qw & 0x3FFu) + 4u * static_cast<uint32_t>(i), 4);
                return x;
            };
            auto I = [&](uint32_t qw, int i) {
                int32_t x;
                std::memcpy(&x, mem + 16u * (qw & 0x3FFu) + 4u * static_cast<uint32_t>(i), 4);
                return x;
            };
            using V4 = std::array<float, 4>;
            const auto C = vu::clampF; // each result as the VU's arithmetic leaves it
            const uint32_t all = ((4u * count + 12u) & 0x7FF0u) / 4u; // vi11
            out.position.resize(all); // (every one written below: no fill)
            out.uv.resize(all);
            out.colour.resize(all);
            out.normal.resize(all);
            const float weight = F(1020, 3);
            const bool morph = weight + 0.0f != 0.0f;
            const float w1 = 1.0f - weight, w2 = 0.0f + weight; // vf27.w, vf27.x
            const float inv128 = 0.0078125f;
            const V4 material = {F(1019, 0), F(1019, 1), F(1019, 2), F(1019, 3)};
            const bool lit = (I(980, 3) & 0xFFFF) != 0;
            const uint32_t converted = lit && morph ? count : all;
            auto F4 = [&](uint32_t qw) { return V4{F(qw, 0), F(qw, 1), F(qw, 2), F(qw, 3)}; };
            if (skin)
            {
                for (uint32_t k = count; k < all; ++k) // past the batch: as they are
                {
                    const uint32_t q = base + 4u * k;
                    out.position[k] = F4(q);
                    out.uv[k] = F4(q + 1);
                    out.colour[k] = F4(q + 2);
                    out.normal[k] = F4(q + 3);
                }
                const __m128 W1 = _mm_set1_ps(w1), W2 = _mm_set1_ps(w2), one = _mm_set1_ps(1.0f), zero = _mm_setzero_ps();
                const __m128 N1 = _mm_set1_ps(C(w1 * inv128)), N2 = _mm_set1_ps(C(w2 * inv128)), I128 = _mm_set1_ps(inv128);
                const __m128 mat = ldq(mem, 1019);
                // The four blended rows depend on the weights' quadword alone (the bones' rows do not change in the
                // batch): a vertex with the previous one's weights (the same bits) takes its rows as they were.
                __m128i lastW = _mm_setzero_si128();
                bool haveRows = false;
                __m128 rowsU[4];
                for (uint32_t k = 0; k < count; ++k)
                {
                    const uint32_t in = base + 5u * k;
                    __m128 pos = ldq(mem, in), uv = ldq(mem, in + 1);
                    if (k > 0) // the first vertex's straight from memory, the others' copied by ADDx (clamped, -0 made +0)
                    {
                        uv = cl(_mm_add_ps(uv, zero));
                        if (!morph)
                            pos = cl(_mm_add_ps(pos, zero));
                    }
                    const __m128 wq = ldq(mem, in + 4);
                    const __m128i wbits = _mm_castps_si128(wq);
                    const bool turned = lit || unlitNormals; // (set 0x599510: unlit, the normals turned as well)
                    // The position (morphed), the four bones' rows 696-699 blended (699 the translation), the position
                    // and the normal through them: unclamped first (mulC / maddC), clamped where that is not finite.
                    __m128 position, normal = _mm_setzero_ps();
                    auto skinned = [&]<bool Clamp>() {
                        __m128 p = pos;
                        if (morph)
                            p = maddC<Clamp>(mulC<Clamp>(p, W1), ldq(mem, base + 5u * count + k), W2);
                        __m128 R[4]; // the four bones' rows 696-699 blended
                        auto blend = [&](__m128 *out4) {
                            uint32_t bone[4];
                            std::memcpy(bone, &wbits, 16);
                            const uint32_t b0 = 696u + (bone[0] & 0xFFFFu), b1 = 696u + (bone[1] & 0xFFFFu),
                                           b2 = 696u + (bone[2] & 0xFFFFu), b3 = 696u + (bone[3] & 0xFFFFu);
                            // A bone's rows as the VU reads them: exponent 255 is a number there, not a NaN or an
                            // infinity, so a bone weighted 0 adds 0 whatever it holds. (Bone 0, 696-699, follows the
                            // output packets, 430-695: the VU's packets leave it finite, but natively nothing is built
                            // there and it keeps the VIF's last data, NaN patterns included; a NaN times 0 made a whole
                            // row 0 and threw the vertex across the screen: player reports, 2026-12-02.)
                            auto rowOf = [&](uint32_t q) { return Clamp ? cl(ldq(mem, q)) : ldq(mem, q); };
                            for (uint32_t r = 0; r < 4; ++r)
                            {
                                __m128 acc = mulC<Clamp>(rowOf(b0 + r), bc<0>(wq));
                                acc = maddC<Clamp>(acc, rowOf(b1 + r), bc<1>(wq));
                                acc = maddC<Clamp>(acc, rowOf(b2 + r), bc<2>(wq));
                                out4[r] = maddC<Clamp>(acc, rowOf(b3 + r), bc<3>(wq));
                            }
                        };
                        if constexpr (Clamp)
                            blend(R);
                        else
                        {
                            if (!haveRows || _mm_movemask_epi8(_mm_cmpeq_epi32(wbits, lastW)) != 0xFFFF)
                            {
                                blend(rowsU);
                                lastW = wbits;
                                haveRows = true;
                                ++g_skinBlends;
                            }
                            for (int r = 0; r < 4; ++r)
                                R[r] = rowsU[r];
                        }
                        // The rows into the position (699, then 696 x, 697 y, 698 z) and the normal (696 x, 697 y,
                        // 698 z): the same steps in the same order.
                        __m128 n = _mm_setzero_ps();
                        if (turned)
                            n = morph ? maddC<Clamp>(mulC<Clamp>(itof4(ldq(mem, in + 3)), N1), itof4(ldq(mem, base + 6u * count + k)), N2)
                                      : mulC<Clamp>(itof4(ldq(mem, in + 3)), I128);
                        position = mulC<Clamp>(R[3], one);
                        position = maddC<Clamp>(position, R[0], bc<0>(p));
                        position = maddC<Clamp>(position, R[1], bc<1>(p));
                        position = maddC<Clamp>(position, R[2], bc<2>(p));
                        normal = mulC<Clamp>(R[0], bc<0>(n));
                        normal = maddC<Clamp>(normal, R[1], bc<1>(n));
                        normal = maddC<Clamp>(normal, R[2], bc<2>(n));
                        if (!turned)
                        {
                            normal = _mm_setzero_ps();
                            return finite4(position);
                        }
                        return finite4(position) && finite4(normal);
                    };
                    if (!skinned.template operator()<false>()) [[unlikely]]
                    {
                        ++g_setupClamped;
                        // SHINO_TRACE_CLAMP_ROWS=<n>: the first n clamped vertices' inputs (debugging broken bodies).
                        if (static int left = std::getenv("SHINO_TRACE_CLAMP_ROWS") ? std::atoi(std::getenv("SHINO_TRACE_CLAMP_ROWS")) : 0; left > 0)
                        {
                            --left;
                            auto hex = [&](uint32_t qw) {
                                uint32_t w[4];
                                std::memcpy(w, mem + 16u * (qw & 0x3FFu), 16);
                                std::printf(" %03x:%08x %08x %08x %08x", qw & 0x3FFu, w[0], w[1], w[2], w[3]);
                            };
                            std::printf("[shino:clamp] vertex %u of %u, base %u, morph %g; pos/uv/col/nrm/w", k, count, base, weight);
                            for (uint32_t q = 0; q < 5; ++q)
                                hex(in + q);
                            uint32_t bone[4];
                            std::memcpy(bone, &wbits, 16);
                            for (int b = 0; b < 4; ++b)
                            {
                                std::printf("\n[shino:clamp]  bone %u rows", bone[b] & 0xFFFFu);
                                for (uint32_t r = 0; r < 4; ++r)
                                    hex(696u + (bone[b] & 0xFFFFu) + r);
                            }
                            std::printf("\n");
                        }
                        skinned.template operator()<true>();
                    }
                    st4(out.position[k], position);
                    st4(out.uv[k], uv);
                    __m128 colour = itof4(ldq(mem, in + 2));
                    if (turned)
                    {
                        st4(out.normal[k], normal);
                        if (!lit)
                            colour = mul4(colour, mat);
                    }
                    else
                    {
                        colour = mul4(colour, mat);
                        out.normal[k] = F4(base + 4u * k + 3); // slot 3 not written
                    }
                    st4(out.colour[k], colour);
                }
                g_skinVertices += count;
                if (!lit)
                    return true; // (unlit: no pass over the rounded batch)
            }
            const __m128 W1 = _mm_set1_ps(w1), W2 = _mm_set1_ps(w2);
            const __m128 N1 = _mm_set1_ps(C(w1 * inv128)), N2 = _mm_set1_ps(C(w2 * inv128)), I128 = _mm_set1_ps(inv128);
            const __m128 mat = _mm_loadu_ps(material.data());
            for (uint32_t k = 0; !skin && k < all; ++k)
            {
                const uint32_t q = base + 4u * k;
                st4(out.uv[k], ldq(mem, q + 1));
                __m128 p = ldq(mem, q);
                if (k >= converted) // left as they are (the lit morph's loop ends at the batch's end)
                {
                    st4(out.position[k], p);
                    st4(out.colour[k], ldq(mem, q + 2));
                    st4(out.normal[k], ldq(mem, q + 3));
                    continue;
                }
                if (morph) // ACC = p (1 - a), then + target a
                    p = madd4(mul4(p, W1), ldq(mem, base + 4u * count + k), W2);
                st4(out.position[k], p);
                st4(out.colour[k], itof4(ldq(mem, q + 2)));
                if (lit)
                    st4(out.normal[k], morph ? madd4(mul4(itof4(ldq(mem, q + 3)), N1), itof4(ldq(mem, base + 5u * count + k)), N2)
                                             : mul4(itof4(ldq(mem, q + 3)), I128));
                else
                    st4(out.normal[k], ldq(mem, q + 3));
            }
            if (!lit)
            {
                for (V4 &c : out.colour)
                    st4(c, mul4(ld4(c), mat));
                return true;
            }
            // the world rows (976-979): the lights brought into the object's space
            V4 rows[4];
            for (int r = 0; r < 4; ++r)
                rows[r] = {F(976 + r, 0), F(976 + r, 1), F(976 + r, 2), F(976 + r, 3)};
            const V4 c1020 = {F(1020, 0), F(1020, 1), F(1020, 2), F(1020, 3)};
            for (uint32_t at = 980, guard = 0; guard < 16; ++guard)
            {
                const int type = I(at, 3) & 0xFFFF;
                V4 rec0 = {F(at, 0), F(at, 1), F(at, 2), F(at, 3)}, rec1 = {F(at + 1, 0), F(at + 1, 1), F(at + 1, 2), F(at + 1, 3)};
                // ACC = row0 x + row1 y + row2 z, + row3 (the position)
                V4 lp;
                for (int i = 0; i < 3; ++i)
                {
                    float acc = C(rows[0][i] * rec1[0]);
                    acc = C(acc + rows[1][i] * rec1[1]);
                    acc = C(acc + rows[2][i] * rec1[2]);
                    lp[i] = C(acc + rows[3][i] * 1.0f);
                }
                if (type == 2)
                {
                    for (int i = 0; i < 3; ++i)
                        rec0[i] = C(rec0[i] * c1020[0]);
                    const __m128 add = _mm_loadu_ps(rec0.data());
                    for (V4 &c : out.colour) // (xyz: w kept)
                    {
                        const __m128 old = ld4(c);
                        st4(c, vu::keepW(cl(_mm_add_ps(old, add)), old));
                    }
                    at += 1;
                    continue;
                }
                if (type == 128)
                {
                    // A point light (VU 0x6b8): its colour times nd (the normal against the way to the light), times
                    // 1/distance - 1/radius (the radius rec1.w times 976.w), added where positive. The 1/radius is the
                    // DIV the RSQRT after it waits for (shino_vu.h divideV): without that wait, a stale Q.
                    // Each vertex unclamped first; where that comes out not finite (a vertex on the light: RSQRT of 0,
                    // the largest finite on the VU, infinite here, and 0 x infinite a NaN) again with every step as
                    // the VU's (clamped; DIV and RSQRT by divideResult), as the skinning does. Four vertices at a time
                    // (their x y z gathered into a register each): the same IEEE operations lane by lane (SQRTPS and
                    // DIVPS round as SQRTSS and DIVSS), so the same bits; the batch's last vertices one by one.
                    const float radius = rec1[3] * rows[0][3];
                    V4 light, lightC;
                    for (int i = 0; i < 3; ++i)
                    {
                        light[i] = rec0[i] * c1020[2];
                        lightC[i] = C(rec0[i] * c1020[2]);
                    }
                    const float q0 = 1.0f / radius, minus = 0.0f - q0;
                    const float minusC = C(0.0f - vu::divideResult(0, 1.0f, C(radius)));
                    // (the light's own values not finite: its every vertex clamped, the unclamped minus not the VU's)
                    const bool exact = std::isfinite(radius) && std::isfinite(minus) && std::isfinite(light[0]) &&
                                       std::isfinite(light[1]) && std::isfinite(light[2]);
                    auto clampedVertex = [&](uint32_t k) {
                        ++g_pointClamped;
                        const V4 &p = out.position[k], &n = out.normal[k];
                        V4 &c = out.colour[k];
                        float d[3], dd[3], dn[3];
                        for (int i = 0; i < 3; ++i)
                        {
                            d[i] = C(lp[i] - p[i]);
                            dd[i] = C(d[i] * d[i]);
                            dn[i] = C(d[i] * n[i]);
                        }
                        const float dist2C = C(C(dd[0] + dd[2]) + 1.0f * dd[1]);
                        const float ndC = std::max(C(C(dn[0] + dn[2]) + 1.0f * dn[1]), 0.0f);
                        const float q1C = vu::divideResult(2, 1.0f, dist2C);
                        for (int i = 0; i < 3; ++i)
                        {
                            const float lc = C(lightC[i] * ndC);
                            float acc = C(c[i] + 0.0f);
                            acc = C(acc + lc * minusC);
                            c[i] = std::max(C(acc + lc * q1C), c[i]);
                        }
                    };
                    uint32_t k = 0;
                    if (exact)
                    {
                        const __m128 LX = _mm_set1_ps(lp[0]), LY = _mm_set1_ps(lp[1]), LZ = _mm_set1_ps(lp[2]);
                        const __m128 L0 = _mm_set1_ps(light[0]), L1 = _mm_set1_ps(light[1]), L2 = _mm_set1_ps(light[2]);
                        const __m128 M = _mm_set1_ps(minus), zero = _mm_setzero_ps(), one = _mm_set1_ps(1.0f);
                        const __m128 inf = _mm_set1_ps(std::numeric_limits<float>::infinity()), sign = _mm_set1_ps(-0.0f);
                        auto finite = [&](__m128 x) { return _mm_cmplt_ps(_mm_andnot_ps(sign, x), inf); };
                        for (; k + 4 <= count; k += 4)
                        {
                            __m128 px = ld4(out.position[k]), py = ld4(out.position[k + 1]), pz = ld4(out.position[k + 2]),
                                   pw = ld4(out.position[k + 3]);
                            _MM_TRANSPOSE4_PS(px, py, pz, pw);
                            __m128 nx = ld4(out.normal[k]), ny = ld4(out.normal[k + 1]), nz = ld4(out.normal[k + 2]),
                                   nw = ld4(out.normal[k + 3]);
                            _MM_TRANSPOSE4_PS(nx, ny, nz, nw);
                            __m128 cx = ld4(out.colour[k]), cy = ld4(out.colour[k + 1]), cz = ld4(out.colour[k + 2]),
                                   cw = ld4(out.colour[k + 3]);
                            _MM_TRANSPOSE4_PS(cx, cy, cz, cw);
                            const __m128 dx = _mm_sub_ps(LX, px), dy = _mm_sub_ps(LY, py), dz = _mm_sub_ps(LZ, pz);
                            // (dx dx + dz dz) + 1 (dy dy), (dx nx + dz nz) + 1 (dy ny): 1 x is exact, left out
                            const __m128 dist2 = _mm_add_ps(_mm_add_ps(_mm_mul_ps(dx, dx), _mm_mul_ps(dz, dz)), _mm_mul_ps(dy, dy));
                            __m128 nd = _mm_add_ps(_mm_add_ps(_mm_mul_ps(dx, nx), _mm_mul_ps(dz, nz)), _mm_mul_ps(dy, ny));
                            nd = _mm_max_ps(zero, nd); // std::max(nd, 0): 0 where 0 > nd, else nd
                            const __m128 q1 = _mm_div_ps(one, _mm_sqrt_ps(dist2));
                            auto lit = [&](__m128 c, __m128 L) {
                                const __m128 lc = _mm_mul_ps(L, nd);
                                __m128 acc = _mm_add_ps(c, zero);
                                acc = _mm_add_ps(acc, _mm_mul_ps(lc, M));
                                return _mm_add_ps(acc, _mm_mul_ps(lc, q1));
                            };
                            const __m128 rx = lit(cx, L0), ry = lit(cy, L1), rz = lit(cz, L2);
                            const int ok = _mm_movemask_ps(_mm_and_ps(_mm_and_ps(finite(dist2), finite(rx)),
                                                                      _mm_and_ps(finite(ry), finite(rz))));
                            // std::max(r, c): c where r < c, else r (MAXPS(c, r): c where c > r, else r)
                            cx = _mm_max_ps(cx, rx);
                            cy = _mm_max_ps(cy, ry);
                            cz = _mm_max_ps(cz, rz);
                            _MM_TRANSPOSE4_PS(cx, cy, cz, cw);
                            const __m128 lanes[4] = {cx, cy, cz, cw};
                            for (uint32_t j = 0; j < 4; ++j)
                            {
                                if (ok >> j & 1) [[likely]]
                                    st4(out.colour[k + j], lanes[j]);
                                else
                                    clampedVertex(k + j);
                            }
                        }
                    }
                    for (; k < count; ++k)
                    {
                        if (!exact)
                        {
                            clampedVertex(k);
                            continue;
                        }
                        const V4 &p = out.position[k], &n = out.normal[k];
                        const float dx = lp[0] - p[0], dy = lp[1] - p[1], dz = lp[2] - p[2];
                        // ACC.x = d.x d.x + d.z d.z (addaz), then + 1 d.y d.y (maddy by vf25 = 1)
                        const float dist2 = (dx * dx + dz * dz) + 1.0f * (dy * dy);
                        float nd = (dx * n[0] + dz * n[2]) + 1.0f * (dy * n[1]);
                        nd = std::max(nd, 0.0f);
                        const float q1 = 1.0f / std::sqrt(dist2);
                        V4 &c = out.colour[k];
                        float r[3];
                        for (int i = 0; i < 3; ++i)
                        {
                            const float lc = light[i] * nd;
                            float acc = c[i] + 0.0f;
                            acc = acc + lc * minus;
                            r[i] = acc + lc * q1;
                        }
                        if (!std::isfinite(dist2) || !std::isfinite(r[0]) || !std::isfinite(r[1]) || !std::isfinite(r[2])) [[unlikely]]
                        {
                            clampedVertex(k);
                            continue;
                        }
                        for (int i = 0; i < 3; ++i)
                            c[i] = std::max(r[i], c[i]);
                    }
                    at += 2;
                    continue;
                }
                if (type == 129)
                {
                    // A spotlight (VU 0x830; the characters' 0x990): the point light's falloff, added only where the
                    // vertex is inside the cone: the cosine (the way to the light against the spot's direction, rec2's
                    // xyz turned into the object's space and scaled by 979.w) against the cutoff (rec2.w times 979.w),
                    // by the sign flag of cutoff - cosine (FMAND of the MAC flags 4 pairs on). Each step clamped.
                    const V4 rec2 = {F(at + 2, 0), F(at + 2, 1), F(at + 2, 2), F(at + 2, 3)};
                    V4 dir;
                    for (int i = 0; i < 3; ++i)
                        dir[i] = C(C(C(C(rows[0][i] * rec2[0]) + rows[1][i] * rec2[1]) + rows[2][i] * rec2[2]) * rows[3][3]);
                    const float cutoff = C(rec2[3] * rows[3][3]);
                    const float radius = C(rec1[3] * rows[0][3]);
                    V4 colour;
                    for (int i = 0; i < 3; ++i)
                        colour[i] = C(rec0[i] * c1020[2]);
                    const float minus = C(0.0f - vu::divideResult(0, 1.0f, radius));
                    for (uint32_t k = 0; k < count; ++k)
                    {
                        const V4 &P = out.position[k], &n = out.normal[k];
                        float d[3], dd[3], dn[3], ds[3];
                        for (int i = 0; i < 3; ++i)
                        {
                            d[i] = C(lp[i] - P[i]);
                            dd[i] = C(d[i] * d[i]);
                            dn[i] = C(d[i] * n[i]);
                            ds[i] = C(d[i] * dir[i]);
                        }
                        const float dist2 = C(C(dd[0] + dd[2]) + 1.0f * dd[1]);
                        const float nd = std::max(C(C(dn[0] + dn[2]) + 1.0f * dn[1]), 0.0f);
                        const float q = vu::divideResult(2, 1.0f, dist2);
                        const float cosine = C(C(C(ds[0] + ds[2]) + 1.0f * ds[1]) * q);
                        if (std::signbit(C(cutoff - cosine)))
                            continue; // outside the cone
                        V4 &c = out.colour[k];
                        for (int i = 0; i < 3; ++i)
                        {
                            const float lc = C(colour[i] * nd);
                            const float add = std::max(C(C(lc * minus) + lc * q), 0.0f);
                            c[i] = C(c[i] + add);
                        }
                    }
                    at += 3;
                    continue;
                }
                if (type == 0)
                    break;
                return false; // a light type not read yet
            }
            const __m128 limit = _mm_set1_ps(255.0f);
            for (V4 &c : out.colour) // MINII then MUL, each clamped (a NaN 0): min_ps(I, c) as the VU model's
                st4(c, mul4(cl(_mm_min_ps(limit, ld4(c))), mat));
            return true;
        }

        // Sets 0x5cc000 and 0x5e7cd0 (the main renderer's and the characters' code, their variants 21 pairs on) end their
        // setup with a texture transform: each UV (the batch rounded up to four) becomes 958 + 956 u + 957 v (x and y).
        bool nativeSetup(const uint8_t *mem, uint32_t base, uint32_t count, SetupOut &out, bool skin, bool uvTransform,
                         bool unlitNormals = false)
        {
            if (!nativeSetupCore(mem, base, count, out, skin, unlitNormals))
                return false;
            if (!uvTransform)
                return true;
            auto F = [&](uint32_t qw, int i) {
                float x;
                std::memcpy(&x, mem + 16u * (qw & 0x3FFu) + 4u * static_cast<uint32_t>(i), 4);
                return x;
            };
            const __m128 m956 = ldq(mem, 956), m957 = ldq(mem, 957), t = mul4(ldq(mem, 958), _mm_set1_ps(1.0f));
            const __m128 xy = _mm_castsi128_ps(_mm_set_epi32(0, 0, -1, -1));
            for (std::array<float, 4> &uv : out.uv) // (x and y: z and w kept)
            {
                const __m128 old = ld4(uv), r = madd4(madd4(t, m956, bc<0>(old)), m957, bc<1>(old));
                st4(uv, _mm_or_ps(_mm_and_ps(xy, r), _mm_andnot_ps(xy, old)));
            }
            (void)F;
            return true;
        }

        struct Stats
        {
            uint64_t batches = 0, vertices = 0, triangles = 0, culled = 0, rejected = 0, clipped = 0;
            uint64_t compared = 0, flagDiffers = 0, positionDiffers = 0;
            double positionError = 0.0;
        } g_stats;
        struct OrthoStats // set 0x59d290's 520 alone (verify: its batches' packets compared, those that differ)
        {
            uint64_t batches = 0, compared = 0, vertices = 0, differs = 0;
        } g_ortho;

        // A GS vertex as a variant's packet holds it (PACKED ST, RGBAQ, XYZF2).
        struct Out
        {
            uint32_t s = 0, t = 0, q = 0, rgba = 0, x = 0, y = 0, z = 0, f = 0, adc = 0;
        };
        // Verify: the last batch made natively (clip positions as the variant stores them, the ADC flags, the GS vertices
        // its fast path would send) and the GS vertices the VU's variant sent.
        struct Last
        {
            uint32_t base = 0, count = 0;
            std::vector<std::array<float, 4>> clip;
            std::vector<uint16_t> adc;
            std::vector<Out> out;
        } g_last;
        std::vector<Out> g_kicked;
        bool g_capturing = false, g_fastPath = false;
        struct OutStats
        {
            uint64_t batches = 0, differs = 0, vertices = 0;
            std::array<uint64_t, 7> byField{}; // ST, Q, RGBA, XY, Z, fog, ADC
        } g_out;
        uint32_t bitsOf(float f)
        {
            uint32_t u;
            std::memcpy(&u, &f, 4);
            return u;
        }
        int32_t ftoi(float f, float scale)
        {
            const float g = f * scale;
            return std::isnan(g) ? 0 : g >= 2147483520.0f ? INT32_MAX : g <= -2147483648.0f ? INT32_MIN : static_cast<int32_t>(g);
        }

        const vu::Image *imageOf(uint32_t packet)
        {
            for (uint32_t id = 0; id < vu::kImageCount; ++id)
                if (vu::kImages[id].source == packet)
                    return &vu::kImages[id];
            return nullptr;
        }

        float lane(const vu::Unit &v, uint32_t qw, int i) { return reinterpret_cast<const float *>(v.data + 16u * (qw & v.qwMask))[i]; }
        // The fog's levels, i / 255 for each integer the clamped fog truncates to (0-255; a NaN's the divide itself)
        const std::array<float, 256> kFogLevel = [] {
            std::array<float, 256> t{};
            for (int i = 0; i < 256; ++i)
                t[i] = static_cast<float>(i) / 255.0f;
            return t;
        }();
        // A clip test's three bits (x y z, from MOVMSKPS) spread to the flags' places for + (1 4 16; - the same << 1)
        constexpr uint8_t kSpread[8] = {0, 1, 4, 5, 16, 17, 20, 21};
        uint32_t word(const vu::Unit &v, uint32_t qw, int i) { return reinterpret_cast<const uint32_t *>(v.data + 16u * (qw & v.qwMask))[i]; }

        float bitsAsFloat(uint32_t u)
        {
            float f;
            std::memcpy(&f, &u, 4);
            return f;
        }
        // Set 0x599510's second pass for a vertex (its subroutine at 0x3bb8): the normal (slot 3) through the matrix at
        // 963-965, less 966.xy, times -966.zw and the first pass's Q (the ST the GS divides by that Q again: an
        // environment map); the colour (slot 2) times 965.w, x y z no more than 255, by ftoi0. Each step as the VU's.
        struct SecondPass
        {
            float s, t;
            uint32_t rgba;
        };
        SecondPass secondPass(const vu::Unit &v, uint32_t q, float firstQ)
        {
            const __m128 n = ldq(v.data, q + 3), c = ldq(v.data, q + 2);
            const __m128 m = madd4(madd4(mul4(ldq(v.data, 963), bc<0>(n)), ldq(v.data, 964), bc<1>(n)), ldq(v.data, 965), bc<2>(n));
            const __m128 k966 = ldq(v.data, 966);
            const __m128 st = cl(_mm_sub_ps(m, _mm_mul_ps(k966, _mm_set1_ps(1.0f)))); // MSUBw: ACC - 966 vf0.w
            alignas(16) float a[4], k[4];
            _mm_store_ps(a, st);
            _mm_store_ps(k, k966);
            const float zs = vu::clampF(0.0f - k[2]), ws = vu::clampF(0.0f - k[3]);
            SecondPass r;
            r.s = vu::clampF(a[0] * vu::clampF(zs * firstQ));
            r.t = vu::clampF(a[1] * vu::clampF(ws * firstQ));
            // MULw.xyz by 965.w, MINIi.xyz 255, FTOI0 (w as it is)
            const float scale = lane(v, 965, 3);
            alignas(16) float col[4];
            _mm_store_ps(col, c);
            uint32_t rgba = 0;
            for (int i = 0; i < 4; ++i)
            {
                float x = col[i];
                if (i < 3)
                {
                    x = vu::clampF(x * scale);
                    x = std::isnan(x) || !(255.0f < x) ? x : 255.0f; // min_ps(255, x)
                    x = vu::clampF(x);
                }
                rgba |= (static_cast<uint32_t>(ftoi(x, 1.0f)) & 0xFFu) << (8 * i);
            }
            r.rgba = rgba;
            return r;
        }


        // ---- Whole objects natively (SHINO_NATIVE_OBJECTS) ----------------------------------------------------------
        // The main renderer's object whose variant is drawn natively and whose lights are all read: none of its programs
        // run on the VU (its setup and batches made here).
        bool g_objectNative = false;
        uint32_t g_objectVariant = 0;
        bool g_writeBack = false; // batch(): the first pass's results written back (as in skip mode)
        struct ObjectStats
        {
            uint64_t objects = 0, native = 0, batches = 0, vertices = 0, compared = 0, differs = 0, words = 0, tpcDiffers = 0;
            std::array<uint64_t, 2> notNative{}; // a variant not computed here, a light not read
        };
        std::array<ObjectStats, 5> g_objects; // by kObjectRenderers

        // The setup's choice of variant (pairs 0x28-0x188) from the flags (1023.x): bit 1 the clipping camera, then bits
        // 3, 2 and 0; the main renderer's entries, or the characters' (the same code, their own variants).
        // A renderer's variant entries in the setup's order: bit 1 set: bit 3 (bit 2 set, clear), then bit 2 set (bit 0 set,
        // clear), bit 2 clear (bit 0 set, clear); bit 1 clear: bit 2 set (bit 0 set, clear), bit 2 clear (bit 0 set, clear).
        using VariantTable = std::array<uint32_t, 10>;
        constexpr VariantTable kMainVariants = {1438u, 1023u, 947u, 785u, 843u, 710u, 642u, 499u, 554u, 434u};
        constexpr VariantTable kCharacterVariants = {1528u, 1113u, 1037u, 875u, 933u, 800u, 732u, 589u, 644u, 524u};
        constexpr VariantTable k599510Variants = {1514u, 1149u, 1071u, 905u, 965u, 815u, 746u, 602u, 657u, 534u};
        uint32_t variantOf(uint32_t flags, const VariantTable &t)
        {
            const bool b0 = flags & 1u, b2 = flags & 4u, b3 = flags & 8u;
            if (flags & 2u)
            {
                if (b3)
                    return b2 ? t[0] : t[1];
                return b2 ? (b0 ? t[2] : t[3]) : (b0 ? t[4] : t[5]);
            }
            return b2 ? (b0 ? t[6] : t[7]) : (b0 ? t[8] : t[9]);
        }
        // The renderers made whole here: the microcode, the next batches' program (MSCNT's TPC), the output buffers
        // (left out of verify's compare), and whether the batch comes in skinned (five quadwords a vertex).
        struct ObjectRenderer
        {
            uint32_t packet, program, outFirst, outEnd;
            bool characters;        // the characters' code (skinned), else the main renderer's
            uint32_t variantOffset; // its variants' entries past the template's
            bool uvTransform;       // its setup ends with the texture transform (956-958)
            const char *name;
            const VariantTable *own = nullptr; // its own variant table (else the template's, plus variantOffset)
            bool unlitNormals = false;         // unlit, its setup turns the normals too (set 0x599510)
        };
        constexpr ObjectRenderer kObjectRenderers[] = {
            {0x539c30u, 0x72du, 552u, 1008u, false, 0u, false, "main"},       // 1023, 554, 1438 native
            {0x579a00u, 0x787u, 430u, 696u, true, 0u, false, "characters'"}, // 644, 1113 native (the bones from 696)
            {0x5cc000u, 0x742u, 544u, 956u, false, 21u, true, "0x5cc000"},   // the main renderer's, the UVs transformed
            {0x5e7cd0u, 0x79cu, 430u, 696u, true, 21u, true, "0x5e7cd0"},    // the characters', the UVs transformed
            // the characters' code, three output buffers in turn (360, 473, 586) and the second pass's constants (956-966)
            {0x599510u, 0x74du, 360u, 696u, true, 0u, false, "0x599510", &k599510Variants, true}, // 657 native
        };
        constexpr uint32_t kObjectRendererCount = sizeof(kObjectRenderers) / sizeof(kObjectRenderers[0]);
        const ObjectRenderer *g_objectRenderer = nullptr;
        const ObjectRenderer *objectRenderer(uint32_t packet)
        {
            for (const ObjectRenderer &o : kObjectRenderers)
                if (o.packet == packet)
                    return &o;
            return nullptr;
        }
        bool variantNative(const ObjectRenderer &r, uint32_t variant)
        {
            if (r.own)
                return variant == 657u; // set 0x599510's
            const uint32_t v = variant - r.variantOffset;
            return r.characters ? v == 644u || v == 1113u : v == 1023u || v == 554u || v == 1438u;
        }
        // The light list at 980 has only the types nativeSetup reads (0 ends it; 2 a constant colour; 128 a point light;
        // 129 a spotlight).
        bool lightsRead(const uint8_t *mem)
        {
            for (uint32_t at = 980, guard = 0; guard < 16; ++guard)
            {
                uint32_t w;
                std::memcpy(&w, mem + 16u * (at & 0x3FFu) + 12u, 4);
                switch (w & 0xFFFFu)
                {
                case 0: return true;
                case 2: at += 1; break;
                case 128: at += 2; break;
                case 129: at += 3; break;
                default: return false;
                }
            }
            return false;
        }
    }

    Mode mode()
    {
        static const Mode m = [] {
            const char *e = std::getenv("SHINO_NATIVE_3D"); // (unset: on)
            if (e && *e == '0')
                return Mode::Off;
            if (!e || !*e)
                return Mode::On;
            return std::strcmp(e, "verify") == 0 ? Mode::Verify : std::strcmp(e, "skip") == 0 ? Mode::Skip : Mode::On;
        }();
        return m;
    }

    const uint8_t *takeOverAt(const vu::Unit &v)
    {
        // A renderer: its microcode's image, its entries checked (the setup at pair 0, the next batches' program, each
        // native variant's), and those variants' pairs marked.
        struct Renderer
        {
            uint32_t packet = 0;
            const vu::Image *image = nullptr;
            std::vector<uint32_t> pairs;
            std::array<uint8_t, 2048> stops{};
        };
        static std::vector<Renderer> renderers = [] {
            std::vector<Renderer> list;
            for (const Kind &k : kKinds)
            {
                auto it = std::find_if(list.begin(), list.end(), [&](const Renderer &r) { return r.packet == k.packet; });
                if (it == list.end())
                {
                    list.push_back({});
                    it = list.end() - 1;
                    it->packet = k.packet;
                    it->image = imageOf(k.packet);
                    it->pairs = {0u, k.program};
                }
                it->pairs.push_back(k.variant);
                it->stops[k.variant] = 1;
            }
            return list;
        }();
        if (v.vu0)
            return nullptr;
        for (const Renderer &r : renderers)
        {
            const vu::Image *im = r.image;
            bool loaded = im != nullptr;
            for (const uint32_t p : r.pairs)
            {
                if (!loaded || p < im->start || p >= im->start + im->count)
                {
                    loaded = false;
                    break;
                }
                const uint32_t k = p - im->start;
                loaded = v.micro[2 * p] == im->code[2 * k] && v.micro[2 * p + 1] == im->code[2 * k + 1];
            }
            if (loaded)
            {
                g_packet = r.packet;
                return r.stops.data();
            }
        }
        return nullptr;
    }

    // Set 0x5c0120's variants 198 (pairs 198-236) and 290 (290-390): the setup's vertices at vi1 (vi9 of them, three
    // quadwords each: position, ST, colour), the rows applied as they are (no divide by w: the GS's x y z; Q 1), each
    // vertex's CLIP of x 1021.y, y 1022.y, 1021.z + 1022.z w against 1 (the guard band, the depth range). 198: ADC on a
    // vertex when it or one of the two before is outside (FCAND of the last three), F 0xff (0 with ADC). 290: F the fog,
    // 1014.z w - 1014.w 1014.z from 0 to 255, no ADC; a batch with a vertex outside goes to its clipper (declined here,
    // the VU draws it) or, every vertex outside one plane, is not drawn. One strip kicked with 1018's tag.
    namespace
    {
        bool g_declined = false;
        struct TextStats
        {
            uint64_t batches = 0, vertices = 0, triangles = 0, compared = 0, comparedVertices = 0, differs = 0, declined = 0;
        } g_text;
    }

    bool declined() { return g_declined; }

    bool textBatch(vu::Unit &v, bool submit, bool fogged)
    {
        const uint32_t base = v.vi[1], count = v.vi[9];
        // The rows as the setup leaves them in vf28-vf31 (x y z times 1015, row 3's x y less 0.5 first), vf2 = 1016 with
        // 1017's x y added
        const float sx = lane(v, 1015, 0), sy = lane(v, 1015, 1), sz = lane(v, 1015, 2);
        __m128 rows[4];
        for (uint32_t c = 0; c < 4; ++c)
        {
            float x = lane(v, 1008 + c, 0), y = lane(v, 1008 + c, 1);
            if (c == 3)
                x = vu::clampF(x - 0.5f), y = vu::clampF(y - 0.5f);
            rows[c] = _mm_setr_ps(vu::clampF(x * sx), vu::clampF(y * sy), vu::clampF(lane(v, 1008 + c, 2) * sz), lane(v, 1008 + c, 3));
        }
        const float ox = vu::clampF(lane(v, 1016, 0) + lane(v, 1017, 0)), oy = vu::clampF(lane(v, 1016, 1) + lane(v, 1017, 1));
        const float oz = lane(v, 1016, 2);
        const float gx = lane(v, 1021, 1), gy = lane(v, 1022, 1), d0 = lane(v, 1021, 2), d1 = lane(v, 1022, 2);
        static std::vector<std::array<float, 4>> screen;
        static std::vector<uint8_t> outside;
        static std::vector<uint16_t> adc;
        static std::vector<bozo::render::Vertex> corner;
        screen.resize(count);
        outside.assign(count, 0);
        adc.assign(count, 0);
        corner.resize(count);
        const __m128 r3 = cl(rows[3]);
        for (uint32_t k = 0; k < count; ++k)
        {
            const uint32_t q = base + 3u * k;
            const __m128 pv = ldq(v.data, q);
            alignas(16) float t[4];
            _mm_store_ps(t, madd4(madd4(madd4(r3, rows[0], bc<0>(pv)), rows[1], bc<1>(pv)), rows[2], bc<2>(pv)));
            const float cx = vu::clampF(t[0] * gx), cy = vu::clampF(t[1] * gy), cz = vu::clampF(d0 + vu::clampF(d1 * t[3]));
            outside[k] = std::fabs(cx) > 1.0f || std::fabs(cy) > 1.0f || std::fabs(cz) > 1.0f;
            if (fogged && outside[k]) // 290's clipper (or nothing drawn): the VU's
            {
                ++g_text.declined;
                return false;
            }
            float fog = 255.0f;
            if (fogged) // ACC = -(1014.w kz), + w kz; MINIi 255, MAX 0
            {
                const float kz = lane(v, 1014, 2);
                fog = vu::clampF(vu::clampF(0.0f - vu::clampF(lane(v, 1014, 3) * kz)) + vu::clampF(t[3] * kz));
                fog = std::max(std::min(fog, 255.0f), 0.0f);
            }
            screen[k] = {vu::clampF(t[0] + ox), vu::clampF(t[1] + oy), vu::clampF(t[2] + oz), fog};
            adc[k] = !fogged && (outside[k] || (k >= 1 && outside[k - 1]) || (k >= 2 && outside[k - 2])) ? 0x8000u : 0u;
            bozo::render::Vertex &out = corner[k];
            out.x = lane(v, q, 0);
            out.y = lane(v, q, 1);
            out.z = lane(v, q, 2);
            out.u = lane(v, q + 1, 0);
            out.v = lane(v, q + 1, 1);
            uint32_t rgba = 0;
            for (int i = 0; i < 4; ++i)
                rgba |= (static_cast<uint32_t>(ftoi(lane(v, q + 2, i), 1.0f)) & 0xFFu) << (8 * i);
            out.rgba = rgba;
            // F: 198's 0xff (0x7fff), 0 with ADC (0x8000); 290's the fog
            out.fog = fogged ? float(static_cast<uint32_t>(ftoi(fog, 16.0f) >> 4) & 0xFFu) / 255.0f : adc[k] ? 0.0f : 1.0f;
            out.q = 1.0f;
        }
        ++g_text.batches;
        g_text.vertices += count;
        if (mode() == Mode::Verify)
        {
            g_last.out.assign(count, {});
            for (uint32_t k = 0; k < count; ++k)
            {
                const uint32_t q = base + 3u * k;
                Out &o = g_last.out[k];
                o.s = bitsOf(lane(v, q + 1, 0));
                o.t = bitsOf(lane(v, q + 1, 1));
                o.q = bitsOf(1.0f);
                o.rgba = corner[k].rgba;
                o.x = static_cast<uint32_t>(ftoi(screen[k][0], 16.0f)) & 0xFFFFu;
                o.y = static_cast<uint32_t>(ftoi(screen[k][1], 16.0f)) & 0xFFFFu;
                o.z = static_cast<uint32_t>(ftoi(screen[k][2], 16.0f) >> 4) & 0xFFFFFFu;
                o.f = fogged ? static_cast<uint32_t>(ftoi(screen[k][3], 16.0f) >> 4) & 0xFFu : adc[k] ? 0x00u : 0xFFu;
                o.adc = adc[k] ? 1u : 0u;
            }
            g_kicked.clear();
            g_capturing = true;
            g_fastPath = true;
            g_last.base = base;
            g_last.count = count;
            g_last.adc = adc;
        }
        if (!submit)
            return true;
        static std::vector<bozo::render::Vertex> triangles;
        triangles.clear();
        for (uint32_t k = 2; k < count; ++k)
            if (!adc[k])
                for (uint32_t j = k - 2; j <= k; ++j)
                    triangles.push_back(corner[j]);
        g_text.triangles += triangles.size() / 3;
        if (triangles.empty())
            return true;
        float matrix[16];
        for (uint32_t c = 0; c < 4; ++c)
        {
            alignas(16) float r[4];
            _mm_store_ps(r, rows[c]);
            matrix[4 * c + 0] = r[0] + (c == 3 ? ox : 0.0f);
            matrix[4 * c + 1] = r[1] + (c == 3 ? oy : 0.0f);
            matrix[4 * c + 2] = r[2] + (c == 3 ? oz : 0.0f);
            matrix[4 * c + 3] = c == 3 ? 1.0f : 0.0f;
        }
        const uint32_t tag1 = word(v, 1018, 1);
        const uint64_t prim = (tag1 >> 14) & 1u ? uint64_t((tag1 >> 15) & 0x7FFu) : ~0ull;
        gs::nativeTriangles(prim, matrix, triangles.data(), static_cast<uint32_t>(triangles.size()));
        return true;
    }

    namespace
    {
        // The game's fog goes by the depth straight ahead, not by the distance: a wall far to a side, but little deep, has
        // none. A 4:3 view sees next to nothing of it; a wider one showed at its sides, clear, what the fog hides in the
        // middle (issue #68). Past the 4:3 view's sides the depth is the distance's (across and ahead) over what it is on
        // that side: the same there, so without a seam, and nothing changes within the 4:3 view.
        struct SideFog
        {
            float across = 0.0f;     // clip x to the view's own (as w is); 0: the depth as it is
            float side = 0.0f;       // the 4:3 view's side: x over w
            float scale = 1.0f;      // 1 / sqrt(1 + side^2)
            float depth(float x, float w) const
            {
                const float sideways = std::fabs(x) * across;
                return sideways <= side * w || across == 0.0f ? w : std::sqrt(sideways * sideways + w * w) * scale;
            }
        };
        SideFog sideFogOf(const float row[4][4], float sx)
        {
            static const bool off = [] { const char *v = std::getenv("SHINO_SIDE_FOG"); return v && *v == '0'; }();
            const float share = gs::consoleShare();
            if (off || share >= 1.0f || sx == 0.0f)
                return {};
            // The picture's side is at x = w sx / 2: the view's horizontal tangent from the two rows' lengths (the object's
            // own scale is in both).
            const float half = 0.5f * sx;
            const float x2 = row[0][0] * row[0][0] + row[1][0] * row[1][0] + row[2][0] * row[2][0];
            const float w2 = row[0][3] * row[0][3] + row[1][3] * row[1][3] + row[2][3] * row[2][3];
            const float tangent = std::sqrt(w2 / x2) * std::fabs(half);
            if (!(tangent > 0.0f && tangent < 100.0f)) // (a flat or empty matrix)
                return {};
            SideFog f;
            f.across = tangent / std::fabs(half);
            f.side = tangent * share;
            f.scale = 1.0f / std::sqrt(1.0f + f.side * f.side);
            return f;
        }
    }

    void batch(vu::Unit &v, uint32_t pc, bool submit)
    {
        g_declined = false;
        const uint32_t base = v.vi[1], count = v.vi[9];
        for (uint32_t i = 0; i < kKindCount; ++i)
            if (kKinds[i].packet == g_packet && kKinds[i].variant == pc / 8u)
                g_kind = i;
        const Kind &kind = kKinds[g_kind];
        if (kind.text)
        {
            g_declined = !textBatch(v, submit, kind.variant == 290u);
            return;
        }
        const ObjectRenderer *setupOf = objectRenderer(kind.packet);
        const bool skin = setupOf && setupOf->characters, uvOut = skin || (setupOf && setupOf->uvTransform);
        if (g_rawValid && setupOf && g_rawTop == base && g_rawCount == count)
        {
            SetupOut s;
            SetupStats &st = g_setup[static_cast<size_t>(setupOf - kObjectRenderers)];
            ++st.batches;
            if (!nativeSetup(g_raw.data(), base, count, s, skin, setupOf->uvTransform, setupOf->unlitNormals))
                ++st.unsupported;
            else
                for (uint32_t k = 0; k < s.position.size(); ++k) // (the batch rounded up to four)
                {
                    const uint32_t q = base + 4u * k;
                    st.vertices++;
                    bool dp = false, du = false, dn = false, dc = false;
                    for (int i = 0; i < 4; ++i)
                    {
                        dp |= std::memcmp(&s.position[k][i], v.data + 16u * (q & v.qwMask) + 4u * i, 4) != 0;
                        du |= uvOut && std::memcmp(&s.uv[k][i], v.data + 16u * ((q + 1) & v.qwMask) + 4u * i, 4) != 0;
                        dc |= std::memcmp(&s.colour[k][i], v.data + 16u * ((q + 2) & v.qwMask) + 4u * i, 4) != 0;
                        dn |= std::memcmp(&s.normal[k][i], v.data + 16u * ((q + 3) & v.qwMask) + 4u * i, 4) != 0;
                    }
                    st.positionDiffers += dp;
                    st.uvDiffers += du;
                    st.normalDiffers += dn;
                    st.colourDiffers += dc;
                    if ((dp || du || dc || dn) && st.positionDiffers + st.uvDiffers + st.colourDiffers + st.normalDiffers <= 6)
                        std::printf("[shino:native3d] setup %s vertex %u of %u (slots differ: %d%d%d%d): position %g %g %g %g, the VU's %g %g %g %g; colour %g %g %g, the VU's %g %g %g%c",
                                    setupOf->name, k, count, dp, du, dc, dn, s.position[k][0], s.position[k][1], s.position[k][2], s.position[k][3],
                                    lane(v, q, 0), lane(v, q, 1), lane(v, q, 2), lane(v, q, 3), s.colour[k][0], s.colour[k][1], s.colour[k][2],
                                    lane(v, q + 2, 0), lane(v, q + 2, 1), lane(v, q + 2, 2), 10);
                }
        }
        ++g_stats.batches;
        g_stats.vertices += count;
        // The camera rows as the setup leaves them in vf28-vf31: x and y less half of w, times the screen scale (1015);
        // rows 0-2 without z, row 3's z the depth scale. The variant takes z = w for its facing test.
        float row[4][4];
        const float sx = lane(v, 1015, 0), sy = lane(v, 1015, 1), sz = lane(v, 1015, 2);
        for (uint32_t c = 0; c < 4; ++c)
        {
            const float x = lane(v, 1008 + c, 0), y = lane(v, 1008 + c, 1), w = lane(v, 1008 + c, 3);
            const float half = w * 0.5f;
            row[c][0] = (x - half) * sx;
            row[c][1] = (y - half) * sy;
            row[c][2] = c == 3 ? sz : 0.0f;
            row[c][3] = w;
        }
        // The GS screen point: 1016 + 1017 + the row sums over w (X, Y), 1016.z + the depth over w (Z).
        const float cx = lane(v, 1016, 0) + lane(v, 1017, 0), cy = lane(v, 1016, 1) + lane(v, 1017, 1), cz = lane(v, 1016, 2);
        float matrix[16];
        for (uint32_t c = 0; c < 4; ++c)
        {
            matrix[4 * c + 0] = row[c][0] + cx * row[c][3];
            matrix[4 * c + 1] = row[c][1] + cy * row[c][3];
            matrix[4 * c + 2] = row[c][2] + cz * row[c][3];
            matrix[4 * c + 3] = row[c][3];
        }
        // Fog (1014.zw): F = scale x (w - far), from 0 to 255.
        const float fogScale = lane(v, 1014, 2), fogFar = lane(v, 1014, 3);
        const SideFog sideFog = submit && !kind.ortho ? sideFogOf(row, sx) : SideFog{};
        // Set 0x59d290's 520 (its setup at 0, the variant at 0x1040): vf24-vf26 the rows 1008-1010 times the screen
        // scale (1015) in x y z, their w times 1014.z; vf27 row 3: x and y less 0.5 times the scale, plus 1016 + 1017
        // (x y) or 1016 (z), its w (1011.w kz) - 1014.w kz. A vertex's x y z are the GS's (no divide), its w the fog.
        __m128 orow[4] = {};
        if (kind.ortho)
        {
            const float kz = lane(v, 1014, 2);
            for (uint32_t c = 0; c < 3; ++c)
                orow[c] = _mm_setr_ps(vu::clampF(lane(v, 1008 + c, 0) * sx), vu::clampF(lane(v, 1008 + c, 1) * sy),
                                      vu::clampF(lane(v, 1008 + c, 2) * sz), vu::clampF(lane(v, 1008 + c, 3) * kz));
            const float tx = vu::clampF(vu::clampF(lane(v, 1011, 0) - 0.5f) * sx), ty = vu::clampF(vu::clampF(lane(v, 1011, 1) - 0.5f) * sy);
            const float tz = vu::clampF(lane(v, 1011, 2) * sz);
            orow[3] = _mm_setr_ps(vu::clampF(tx + vu::clampF(lane(v, 1016, 0) + lane(v, 1017, 0))),
                                  vu::clampF(ty + vu::clampF(lane(v, 1016, 1) + lane(v, 1017, 1))), vu::clampF(tz + lane(v, 1016, 2)),
                                  vu::clampF(vu::clampF(lane(v, 1011, 3) * kz) - vu::clampF(lane(v, 1014, 3) * kz)));
            for (uint32_t c = 0; c < 4; ++c)
            {
                alignas(16) float r[4];
                _mm_store_ps(r, orow[c]);
                matrix[4 * c + 0] = r[0];
                matrix[4 * c + 1] = r[1];
                matrix[4 * c + 2] = r[2];
                matrix[4 * c + 3] = c == 3 ? 1.0f : 0.0f;
            }
        }
        // The facing test's cull mode (1023.z): ADC = (mode + 0x7fe0 | 0x7fe0) + 32 if the determinant is negative, plus
        // 0x8000 on odd triangles (a strip's winding), its bit 15.
        const uint16_t mode7 = static_cast<uint16_t>((static_cast<uint16_t>(word(v, 1023, 2)) + 0x7FE0u) | 0x7FE0u);

        // The first pass covers the vertices in pairs (to vi11 = vi1 + (4 count + 4 & 0x7ff8)): one past the batch's
        // own when the count is odd.
        // (a list's: three at a time, the batch's own)
        const uint32_t passed = kind.clipper && !kind.list ? std::max<uint32_t>(((4u * count + 4u) & 0x7FF8u) / 4u, 2u) : count;
        // (the working buffers kept from batch to batch: no allocation a batch)
        static std::vector<std::array<float, 4>> clip;
        static std::vector<uint16_t> adc;
        static std::vector<bozo::render::Vertex> corner;
        clip.resize(passed);
        adc.assign(passed, 0);
        corner.resize(count);
        // The rows with z = w (lane 2 takes lane 3's), as the variant's vf24 and vf28-vf30
        const __m128 rz[4] = {_mm_setr_ps(row[0][0], row[0][1], row[0][3], row[0][3]), _mm_setr_ps(row[1][0], row[1][1], row[1][3], row[1][3]),
                              _mm_setr_ps(row[2][0], row[2][1], row[2][3], row[2][3]), _mm_setr_ps(row[3][0], row[3][1], row[3][3], row[3][3])};
        const __m128 r3c = kind.ortho ? cl(orow[3]) : cl(rz[3]);
        const __m128 r0 = kind.ortho ? orow[0] : rz[0], r1 = kind.ortho ? orow[1] : rz[1], r2 = kind.ortho ? orow[2] : rz[2];
        // The clip flags as the variant's CLIP makes them (a vertex outside the guard band, 1021.y / 1022.y of a pixel
        // either side, or nearer than w 1 / farther than w 2500 by 1021.z / 1022.z, against |w|): a triangle all of
        // whose corners are outside one plane is rejected, as the variant's clipper does; the others are drawn whole and
        // the GPU clips them (a triangle reaching behind the camera too: the renderer's w). Made in the pass below.
        const float guardX = lane(v, 1021, 1), guardY = lane(v, 1022, 1), depth0 = lane(v, 1021, 2), depth1 = lane(v, 1022, 2);
        static std::vector<uint8_t> outside;
        outside.assign(passed, 0);
        // Every vertex the first pass went over outside one plane: the variant draws none of the batch.
        uint8_t allOutside = kind.clipper ? 63u : 0u;
        const __m128 signBit = _mm_set1_ps(-0.0f), colourMax = _mm_set1_ps(2147483520.0f);
        const __m128i lowByte = _mm_set1_epi32(0xFF);
        for (uint32_t k = 0; k < passed; ++k)
        {
            const uint32_t q = base + 4u * k;
            const __m128 pv = ldq(v.data, q);
            const float px = _mm_cvtss_f32(pv), py = lane(v, q, 1), pz = lane(v, q, 2);
            // As the variant does it: ACC = row 3, then + row 0 x, + row 1 y, then + row 2 z, each step clamped as the
            // VU's (no NaN, nothing past the largest finite: what stale vertices past the batch may hold)
            _mm_storeu_ps(clip[k].data(), madd4(madd4(madd4(r3c, r0, bc<0>(pv)), r1, bc<1>(pv)), r2, bc<2>(pv)));
            const std::array<float, 4> &r = clip[k];
            if (kind.clipper)
            {
                // x > |w|, x < -|w| (1, 2), y (4, 8), z (16, 32): the six compares as two
                const float x = r[0] * guardX, y = r[1] * guardY, w = r[3], aw = std::fabs(w);
                const float z = depth0 + depth1 * w;
                const __m128 xyz = _mm_setr_ps(x, y, z, 0.0f), aw4 = _mm_set1_ps(aw);
                const int above = _mm_movemask_ps(_mm_cmpgt_ps(xyz, aw4)) & 7;
                const int below = _mm_movemask_ps(_mm_cmplt_ps(xyz, _mm_xor_ps(aw4, signBit))) & 7;
                outside[k] = static_cast<uint8_t>(kSpread[above] | kSpread[below] << 1);
                allOutside &= outside[k];
            }
            if (k >= count)
                continue;
            bozo::render::Vertex &out = corner[k];
            out.x = px;
            out.y = py;
            out.z = pz;
            out.u = lane(v, q + 1, 0);
            out.v = lane(v, q + 1, 1);
            // Each channel's integer (truncated; a NaN 0, 2147483520 and up INT32_MAX, -2^31 and down INT32_MIN), its low
            // byte: CVTTPS2DQ's for all four (out of range and NaN 0x80000000, the low byte 0 as INT32_MIN's and the
            // NaN's 0), 0xFF where 2147483520 and up (INT32_MAX's)
            const __m128 cv = ldq(v.data, q + 2);
            const __m128i ge = _mm_castps_si128(_mm_cmpge_ps(cv, colourMax));
            __m128i n = _mm_and_si128(_mm_or_si128(_mm_cvttps_epi32(cv), ge), lowByte);
            n = _mm_packs_epi32(n, n);
            out.rgba = static_cast<uint32_t>(_mm_cvtsi128_si32(_mm_packus_epi16(n, n)));
            float f = kind.ortho ? r[3] : fogScale * (sideFog.depth(r[0], r[3]) - fogFar); // (520's w is the fog already)
            f = kind.ortho ? std::max(std::min(f, 255.0f), 0.0f) : std::min(std::max(f, 0.0f), 255.0f);
            const int32_t level = static_cast<int32_t>(f);
            out.fog = static_cast<uint32_t>(level) < 256u ? kFogLevel[level] : static_cast<float>(level) / 255.0f;
            out.q = 1.0f;
        }
        if (kind.replay && mode() == Mode::On)
        {
            Replay &r = g_replay;
            r.active = true;
            r.count = count;
            r.position.resize(count);
            r.screen.resize(count);
            std::copy(matrix, matrix + 16, r.matrix);
            for (uint32_t k = 0; k < count; ++k)
            {
                r.position[k] = {corner[k].x, corner[k].y, corner[k].z};
                r.screen[k] = {cx + clip[k][0] / clip[k][3], cy + clip[k][1] / clip[k][3]};
            }
            r.packets.clear();
            ++g_replayStats.batches;
            return;
        }
        auto cross = [](const std::array<float, 4> &a, const std::array<float, 4> &b) {
            // OPMULA / OPMSUB with fs = a, ft = b: a.yzx b.zxy - b.yzx a.zxy, on (x, y, w)
            const float ax = a[0], ay = a[1], aw = a[2], bx = b[0], by = b[1], bw = b[2];
            return std::array<float, 3>{ay * bw - by * aw, aw * bx - bw * ax, ax * by - bx * ay};
        };
        auto dot = [](const std::array<float, 3> &c, const std::array<float, 4> &d) {
            const float px = c[0] * d[0], py = c[1] * d[1], pz = c[2] * d[2];
            return (pz + px) + py;
        };
        std::array<float, 3> last{};
        if (!kind.clipper)
        {
            // The characters' variant: each triangle's facing from its corners on the screen as it makes them (P = the
            // clip position times Q, Q = kz / (the rows' w scaled by kz)), the z of the edges' cross product as its
            // OPMULA / OPMSUB leave it (A.x B.y - B.x A.y), the edges taken one way on alternate vertices and the other
            // way between (the strip's winding); ADC where the sign differs from the cull mode (1023.z).
            const uint32_t cull = word(v, 1023, 2) & 0xFFFFu;
            const float kz = lane(v, 1014, 2);
            static std::vector<std::array<float, 2>> P;
            P.resize(count);
            for (uint32_t j = 0; j < count; ++j)
            {
                if (kind.ortho) // 520: the screen point as it is
                {
                    P[j] = {clip[j][0], clip[j][1]};
                    continue;
                }
                const uint32_t q = base + 4u * j;
                const float px = lane(v, q, 0), py = lane(v, q, 1), pz = lane(v, q, 2);
                float wk = row[3][3] * kz;
                wk = wk + (row[0][3] * kz) * px;
                wk = wk + (row[1][3] * kz) * py;
                wk = wk + (row[2][3] * kz) * pz;
                const float Qk = kz / wk;
                P[j] = {clip[j][0] * Qk, clip[j][1] * Qk};
            }
            for (uint32_t k = 2; k < count; ++k)
            {
                std::array<float, 2> A, B;
                if ((k & 1u) != 0) // the odd vertices: A from this one back, B from the one before two back
                {
                    A = {P[k][0] - P[k - 1][0], P[k][1] - P[k - 1][1]};
                    B = {P[k - 2][0] - P[k - 1][0], P[k - 2][1] - P[k - 1][1]};
                }
                else
                {
                    A = {P[k - 1][0] - P[k - 2][0], P[k - 1][1] - P[k - 2][1]};
                    B = {P[k - 1][0] - P[k][0], P[k - 1][1] - P[k][1]};
                }
                const float ab = A[0] * B[1], ba = B[0] * A[1];
                const float z = ab - ba;
                const uint32_t sign = std::signbit(z) ? 32u : 0u;
                adc[k] = sign != cull ? 0x8000u : 0u;
            }
        }
        // A triangle list's (1438): each triangle's facing, cross(v1, v0) . v2, on its third vertex; the first two 0.
        for (uint32_t k = 2; kind.clipper && kind.list && k < passed; k += 3)
        {
            const float d = dot(cross(clip[k - 1], clip[k - 2]), clip[k]);
            const uint16_t sign = std::signbit(d) ? 32u : 0u;
            adc[k] = static_cast<uint16_t>(mode7 + sign) & 0x8000u;
        }
        for (uint32_t k = 2; kind.clipper && !kind.list && k < passed; ++k)
        {
            float d;
            if ((k & 1u) == 0)
            {
                last = cross(clip[k], clip[k - 1]);
                d = dot(last, clip[k - 2]);
            }
            else
                d = dot(last, clip[k]);
            const uint16_t sign = std::signbit(d) ? 32u : 0u;
            const uint16_t sum = static_cast<uint16_t>(mode7 + sign + ((k & 1u) ? 0x8000u : 0u));
            adc[k] = sum & 0x8000u;
        }
        // (the clip flags made in the first pass, above)
        static std::vector<bozo::render::Vertex> triangles;
        triangles.clear();
        triangles.reserve(count * 3);
        // Those cut or left out at the near plane, whole, for the frames between the game's (gs::keepsBehind)
        static std::vector<bozo::render::Vertex> behind, behind2;
        behind.clear();
        behind2.clear();
        const bool keepBehind = kind.clipper && submit && gs::keepsBehind();
        // Each triangle's number in its object, by the strip's vertex it ends on, for the frames between the game's too
        // (gs::keepsPoses): those culled change from frame to frame, so the order drawn does not tell which is which.
        static std::vector<uint32_t> numbers;
        numbers.clear();
        const bool keepPoses = skin && submit && gs::keepsPoses();
        static std::vector<bozo::render::Vertex> hidden; // those not drawn whole (gs::hiddenTriangles)
        static std::vector<uint32_t> hiddenNumbers;
        hidden.clear();
        hiddenNumbers.clear();
        const auto hide = [&](uint32_t k) {
            for (uint32_t j = k - 2; j <= k; ++j)
                hidden.push_back(corner[j]);
            hiddenNumbers.push_back((g_objectBatch << 12 | k) + 1u);
        };
        if (keepPoses && allOutside)
            for (uint32_t k = 2; k < count; k += kind.list ? 3u : 1u)
                hide(k);
        // Widescreen: the console's near plane (w 1) is made for a 4:3 view. Past its sides it cut walls that a wider one
        // sees beside the camera (seen through, issue #24): there, and there only, they are kept nearer. `side`: the 4:3
        // view's side on that plane, in x (clip[][0]).
        const float share = kind.clipper && submit ? gs::consoleShare() : 1.0f, side = 0.5f * sx * share, nearest = gs::kSideNear * share;
        const bool wideSides = share < 1.0f;
        // A two-pass variant's second strip (657, 1149, 520: the subroutine at 0x3bb8 / 0x30d8): each vertex's again with
        // the second pass's UVs and colour (the environment map from its normal), its triangles made (and cut) with the
        // first strip's. Q as the first strip's: 1 / w for a clipper's, kz / (w kz) the characters', 1 without the divide.
        static std::vector<bozo::render::Vertex> corner2, second;
        second.clear();
        const bool twoStrips = kind.twoPass && submit;
        if (twoStrips)
        {
            corner2.assign(corner.begin(), corner.end());
            const float kz = lane(v, 1014, 2);
            for (uint32_t k = 0; k < count; ++k)
            {
                const uint32_t q = base + 4u * k;
                const float px = lane(v, q, 0), py = lane(v, q, 1), pz = lane(v, q, 2);
                float wk = row[3][3] * kz;
                wk = wk + (row[0][3] * kz) * px;
                wk = wk + (row[1][3] * kz) * py;
                wk = wk + (row[2][3] * kz) * pz;
                const float Q = kind.ortho ? 1.0f : kind.clipper ? 1.0f / clip[k][3] : kz / wk;
                const SecondPass sp = secondPass(v, q, Q);
                corner2[k].u = sp.s / Q;
                corner2[k].v = sp.t / Q;
                corner2[k].rgba = sp.rgba;
            }
        }
        for (uint32_t k = 2; k < count && (!allOutside || ((keepBehind || wideSides) && (allOutside & 32u))); k += kind.list ? 3u : 1u)
        {
            if (adc[k])
            {
                ++g_stats.culled;
                if (keepPoses && !allOutside)
                    hide(k);
                continue;
            }
            // As the clipper orders it: all three nearer than the near plane (or farther than the far one) rejected;
            // a guard-band plane only decides with every corner in front (behind the camera a corner's x and y are
            // mirrored: what is left after the near cut may well be on the picture).
            const uint8_t all = outside[k] & outside[k - 1] & outside[k - 2], any = outside[k] | outside[k - 1] | outside[k - 2];
            if (keepBehind && (any & 32u))
                for (uint32_t j = k - 2; j <= k; ++j)
                {
                    behind.push_back(corner[j]);
                    if (twoStrips)
                        behind2.push_back(corner2[j]);
                }
            if ((all & (wideSides ? 16u : 48u)) || ((all & 15u) && !(any & 32u)))
            {
                ++g_stats.rejected;
                if (keepPoses && !allOutside)
                    hide(k);
                continue;
            }
            // Across the near or the far plane (the depth flags): cut there as the variant's clipper does, the corners'
            // attributes interpolated in clip space (linear in the object's space); the guard band's planes are left
            // to the GPU (what lies past them is off the picture).
            if (!((outside[k] | outside[k - 1] | outside[k - 2]) & 48u))
            {
                triangles.push_back(corner[k - 2]);
                triangles.push_back(corner[k - 1]);
                triangles.push_back(corner[k]);
                if (keepPoses)
                    numbers.push_back((g_objectBatch << 12 | k) + 1u); // (a batch: under 256 vertices)
                if (twoStrips)
                    for (uint32_t j = k - 2; j <= k; ++j)
                        second.push_back(corner2[j]);
                continue;
            }
            ++g_stats.clipped;
            if (keepPoses && !allOutside)
                hide(k);
            struct Corner
            {
                bozo::render::Vertex v;
                float x, w;
                bozo::render::Vertex v2; // the second strip's (two-pass)
            };
            const auto cornerOf = [&](uint32_t j) { return Corner{corner[j], clip[j][0], clip[j][3], twoStrips ? corner2[j] : corner[j]}; };
            const Corner whole[3] = {cornerOf(k - 2), cornerOf(k - 1), cornerOf(k)};
            // Inside: near, z >= -w (w >= 1); far, z <= w (w <= 2500), z = depth0 + depth1 w. By w, not the clip flags'
            // |w|: behind the camera |w| bends the distance, so that a corner made there stayed behind it, and the
            // renderer's depth wraps for one (the floor and the walls by the camera left out, issue #24). The near
            // plane a thousandth further: a corner made on it, its w made again from its position, stays past 1.
            // Then, in a widened view, the parts nearer than it to the left and to the right of the 4:3 one's.
            for (int part = 0; part < (wideSides && (any & 32u) ? 3 : 1); ++part)
            {
                const auto distance = [&](const Corner &c, int plane) {
                    const float z = depth0 + depth1 * c.w, front = z + c.w - 0.002f;
                    if (part == 0)
                        return plane == 0 ? front : c.w - z;
                    return plane == 0 ? c.w - nearest : plane == 1 ? -front : (part == 1 ? -c.x : c.x) - side;
                };
                Corner poly[9];
                std::copy(whole, whole + 3, poly);
                uint32_t n = 3;
                for (int plane = 0; plane < (part == 0 ? 2 : 3) && n >= 3; ++plane)
                {
                    Corner out[9];
                    uint32_t m = 0;
                    for (uint32_t i = 0; i < n; ++i)
                    {
                        const Corner &a = poly[i], &b = poly[(i + 1) % n];
                        const float da = distance(a, plane), db = distance(b, plane);
                        if (da >= 0.0f && m < 9)
                            out[m++] = a;
                        if ((da >= 0.0f) != (db >= 0.0f) && m < 9)
                        {
                            const float t = da / (da - db);
                            Corner c;
                            auto mix = [t](float x, float y) { return x + (y - x) * t; };
                            auto mixVertex = [&](const bozo::render::Vertex &p, const bozo::render::Vertex &r) {
                                bozo::render::Vertex o;
                                o.x = mix(p.x, r.x);
                                o.y = mix(p.y, r.y);
                                o.z = mix(p.z, r.z);
                                o.u = mix(p.u, r.u);
                                o.v = mix(p.v, r.v);
                                o.fog = mix(p.fog, r.fog);
                                o.q = 1.0f;
                                uint32_t rgba = 0;
                                for (int ch = 0; ch < 4; ++ch)
                                {
                                    const float ca = float((p.rgba >> (8 * ch)) & 0xFFu), cb = float((r.rgba >> (8 * ch)) & 0xFFu);
                                    rgba |= (static_cast<uint32_t>(mix(ca, cb) + 0.5f) & 0xFFu) << (8 * ch);
                                }
                                o.rgba = rgba;
                                return o;
                            };
                            c.x = mix(a.x, b.x);
                            c.w = mix(a.w, b.w);
                            c.v = mixVertex(a.v, b.v);
                            c.v2 = mixVertex(a.v2, b.v2);
                            out[m++] = c;
                        }
                    }
                    std::copy(out, out + m, poly);
                    n = m;
                }
                for (uint32_t i = 1; i + 1 < n; ++i)
                {
                    triangles.push_back(poly[0].v);
                    triangles.push_back(poly[i].v);
                    triangles.push_back(poly[i + 1].v);
                    if (keepPoses)
                        numbers.push_back(0u);
                    if (twoStrips)
                    {
                        second.push_back(poly[0].v2);
                        second.push_back(poly[i].v2);
                        second.push_back(poly[i + 1].v2);
                    }
                }
            }
        }
        g_stats.triangles += triangles.size() / 3;
        // The buffer as the variant's first pass leaves it: each vertex's clip position (x, y, w, w) in slot 0, its ADC
        // in slot 1's w. Programs after it read them: the light passes over the same vertices.
        if ((mode() == Mode::Skip || g_writeBack) && kind.clipper) // (otherwise the VU's own variant writes them)
            for (uint32_t k = 0; k < passed; ++k)
            {
                const uint32_t q = base + 4u * k;
                std::memcpy(v.data + 16u * (q & v.qwMask), clip[k].data(), 16);
                const uint32_t flag = adc[k];
                std::memcpy(v.data + 16u * ((q + 1) & v.qwMask) + 12, &flag, 4);
            }
        if (mode() == Mode::Verify)
        {
            // The fast path's GS vertices (the variant's output loop): STQ = (s, t, 1) Q, Q = 1 / w; RGBA by ftoi0;
            // XYZ = ftoi4 of 1016 + 1017 + the row sums times Q; F = ftoi4 of the fog, ADC.
            g_last.out.assign(count, {});
            for (uint32_t k = 0; k < count; ++k)
            {
                const uint32_t q = base + 4u * k;
                const float w = clip[k][3], Q = 1.0f / w;
                Out &o = g_last.out[k];
                o.s = bitsOf(lane(v, q + 1, 0) * Q);
                o.t = bitsOf(lane(v, q + 1, 1) * Q);
                o.q = bitsOf(1.0f * Q);
                o.rgba = corner[k].rgba;
                o.x = static_cast<uint32_t>(ftoi(cx + clip[k][0] * Q, 16.0f)) & 0xFFFFu;
                o.y = static_cast<uint32_t>(ftoi(cy + clip[k][1] * Q, 16.0f)) & 0xFFFFu;
                o.z = static_cast<uint32_t>(ftoi(cz + sz * Q, 16.0f) >> 4) & 0xFFFFFFu;
                float f = fogScale * (w - fogFar);
                f = std::min(std::max(f, 0.0f), 255.0f);
                o.f = static_cast<uint32_t>(ftoi(f, 16.0f) >> 4) & 0xFFu;
                o.adc = adc[k] ? 1u : 0u;
                if (kind.ortho)
                {
                    // 520: STQ = (s, t, 1); XYZ = ftoi4 of the row sums; F the fog (no more than 255, no less than 0),
                    // with ADC 2048 more (bit 15 of ftoi4)
                    o.s = bitsOf(lane(v, q + 1, 0));
                    o.t = bitsOf(lane(v, q + 1, 1));
                    o.q = bitsOf(1.0f);
                    o.x = static_cast<uint32_t>(ftoi(clip[k][0], 16.0f)) & 0xFFFFu;
                    o.y = static_cast<uint32_t>(ftoi(clip[k][1], 16.0f)) & 0xFFFFu;
                    o.z = static_cast<uint32_t>(ftoi(clip[k][2], 16.0f) >> 4) & 0xFFFFFFu;
                    const float fw = std::max(std::min(clip[k][3], 255.0f), 0.0f);
                    const uint32_t word3 = static_cast<uint32_t>(ftoi(adc[k] ? fw + 2048.0f : fw, 16.0f));
                    o.f = (word3 >> 4) & 0xFFu;
                    o.adc = (word3 >> 15) & 1u;
                }
                else if (!kind.clipper)
                {
                    // The characters' variant: w by rows scaled by kz (1014.z), Q = kz / that; the fog word
                    // min(max(w, a), b) - a, a = 1014.w kz, b = 255 + a; with ADC 2048.5 more (bit 15 of ftoi4).
                    const float kz = lane(v, 1014, 2), a = lane(v, 1014, 3) * kz, b = 255.0f + lane(v, 1014, 3) * kz;
                    const float px = lane(v, q, 0), py = lane(v, q, 1), pz = lane(v, q, 2);
                    float wk = row[3][3] * kz;
                    wk = wk + (row[0][3] * kz) * px;
                    wk = wk + (row[1][3] * kz) * py;
                    wk = wk + (row[2][3] * kz) * pz;
                    const float Qk = kz / wk;
                    o.s = bitsOf(lane(v, q + 1, 0) * Qk);
                    o.t = bitsOf(lane(v, q + 1, 1) * Qk);
                    o.q = bitsOf(1.0f * Qk);
                    o.x = static_cast<uint32_t>(ftoi(clip[k][0] * Qk - (0.0f - cx), 16.0f)) & 0xFFFFu;
                    o.y = static_cast<uint32_t>(ftoi(clip[k][1] * Qk - (0.0f - cy), 16.0f)) & 0xFFFFu;
                    o.z = static_cast<uint32_t>(ftoi(sz * Qk - (0.0f - cz), 16.0f) >> 4) & 0xFFFFFFu;
                    const float fw = std::min(std::max(wk, a), b);
                    const uint32_t word3 = static_cast<uint32_t>(ftoi(adc[k] ? fw - (a - 2048.5f) : fw - a, 16.0f));
                    o.f = (word3 >> 4) & 0xFFu;
                    o.adc = (word3 >> 15) & 1u;
                }
            }
            if (kind.twoPass) // the second strip: ST and Q, RGBA of the second pass, XYZF the first's
            {
                const size_t first = g_last.out.size();
                for (uint32_t k = 0; k < count; ++k)
                {
                    Out o = g_last.out[k];
                    const SecondPass sp = secondPass(v, base + 4u * k, bitsAsFloat(o.q));
                    o.s = bitsOf(sp.s);
                    o.t = bitsOf(sp.t);
                    o.rgba = sp.rgba;
                    g_last.out.push_back(o);
                }
                (void)first;
            }
            g_kicked.clear();
            g_capturing = true;
            g_fastPath = true; // no vertex outside a clip plane: the variant's output loop, not its clipper
            for (uint32_t k = 0; k < passed && k < outside.size(); ++k)
                g_fastPath &= outside[k] == 0;
            g_last.base = base;
            g_last.count = count;
            g_last.clip = clip;
            g_last.adc = adc;
        }
        if (!submit)
            return;
        if (keepPoses)
            gs::hiddenTriangles(hidden.data(), static_cast<uint32_t>(hidden.size()), hiddenNumbers.data());
        // The vertex GIF tag (1018): PRIM in its word 1 (bits 15-25) when PRE is set (bit 14).
        auto primOf = [&](uint32_t tag) {
            const uint32_t tag1 = word(v, tag, 1);
            return (tag1 >> 14) & 1u ? uint64_t((tag1 >> 15) & 0x7FFu) : ~0ull;
        };
        if (kind.twoPass)
        {
            // Set 0x599510's 657 and 1149 (its subroutine at 0x3bb8), 0x59d290's 520: the register packet at 959 (FOGCOL,
            // TEX0_1), the strip; the one at 956 (FOGCOL, TEX0_2), the strip again with the second pass's UVs and colours
            // (its own tag at 962), made with the first above.
            gs::path1(v.data, 959);
            if (!triangles.empty() || !behind.empty())
                gs::nativeTriangles(primOf(1018), matrix, triangles.data(), static_cast<uint32_t>(triangles.size()), kind.clipper, behind.data(),
                                    static_cast<uint32_t>(behind.size()), keepPoses ? numbers.data() : nullptr, skin);
            gs::path1(v.data, 956);
            if (!second.empty() || !behind2.empty())
                gs::nativeTriangles(primOf(962), matrix, second.data(), static_cast<uint32_t>(second.size()), kind.clipper, behind2.data(),
                                    static_cast<uint32_t>(behind2.size()), keepPoses ? numbers.data() : nullptr, skin);
            return;
        }
        if (triangles.empty() && behind.empty())
            return;
        gs::nativeTriangles(primOf(1018), matrix, triangles.data(), static_cast<uint32_t>(triangles.size()), kind.clipper, behind.data(),
                            static_cast<uint32_t>(behind.size()), keepPoses ? numbers.data() : nullptr, skin);
    }

    void compare(const vu::Unit &v)
    {
        g_capturing = false;
        const bool ortho = kKinds[g_kind].ortho, text = kKinds[g_kind].text;
        g_ortho.batches += ortho;
        if (g_fastPath && g_kicked.size() == g_last.out.size() && !g_kicked.empty()) // the fast path: a GS vertex a batch vertex
        {
            ++g_out.batches;
            g_ortho.compared += ortho;
            g_ortho.vertices += ortho ? g_kicked.size() : 0;
            g_text.compared += text;
            g_text.comparedVertices += text ? g_kicked.size() : 0;
            for (size_t k = 0; k < g_kicked.size(); ++k)
            {
                const Out &a = g_last.out[k], &b = g_kicked[k];
                ++g_out.vertices;
                const bool d[7] = {a.s != b.s || a.t != b.t, a.q != b.q, a.rgba != b.rgba, a.x != b.x || a.y != b.y, a.z != b.z,
                                   a.f != b.f, k >= 2 && a.adc != b.adc}; // (ADC: the strip's first two vertices draw nothing)
                bool any = false;
                for (int i = 0; i < 7; ++i)
                    if (d[i])
                    {
                        ++g_out.byField[i];
                        any = true;
                    }
                g_ortho.differs += ortho && any;
                g_text.differs += text && any;
                if (any && g_out.differs++ < 12)
                    std::printf("[shino:native3d] packet vertex %zu: native st %08x %08x q %08x rgba %08x xy %x %x z %x f %x adc %u; the VU's "
                                "st %08x %08x q %08x rgba %08x xy %x %x z %x f %x adc %u%c", k, a.s, a.t, a.q, a.rgba, a.x, a.y, a.z, a.f, a.adc,
                                b.s, b.t, b.q, b.rgba, b.x, b.y, b.z, b.f, b.adc, 10);
            }
        }
        const Last &l = g_last;
        // (0x599510's 1149 keeps its first pass in its own layout, lane 2 and the ADC word its own: its packets compared
        // above; natively the VU's variant still runs and writes it)
        if (!kKinds[g_kind].clipper || kKinds[g_kind].twoPass)
        {
            ++g_stats.compared;
            return;
        }
        // The variant's first pass covers the vertices in pairs: what it wrote for the batch's own.
        for (uint32_t k = 0; k < l.clip.size(); ++k)
        {
            const uint32_t q = l.base + 4u * k;
            const uint16_t vuAdc = static_cast<uint16_t>(word(v, q + 1, 3));
            if (k >= 2 && (vuAdc & 0x8000u) != l.adc[k] && g_stats.flagDiffers++ < 20)
                std::printf("[shino:native3d] batch %llu vertex %u: ADC %x, the VU's %x%c", (unsigned long long)g_stats.batches, k,
                            l.adc[k], vuAdc, 10);
            for (int i = 0; i < 4; ++i)
            {
                const float a = l.clip[k][i], b = lane(v, q, i);
                const double e = std::fabs(double(a) - double(b)) / std::max(1.0, std::fabs(double(b)));
                g_stats.positionError = std::max(g_stats.positionError, e);
                if (e > 1e-5 && g_stats.positionDiffers++ < 20)
                    std::printf("[shino:native3d] batch %llu vertex %u lane %d: %g, the VU's %g%c", (unsigned long long)g_stats.batches,
                                k, i, a, b, 10);
            }
        }
        ++g_stats.compared;
    }

    int objectsMode()
    {
        static const int m = [] {
            const char *e = std::getenv("SHINO_NATIVE_OBJECTS"); // (unset: on, with native 3D on)
            if (mode() != Mode::On || (e && *e == '0'))
                return 0;
            return e && std::strcmp(e, "verify") == 0 ? 2 : 1;
        }();
        return m;
    }

    bool programNative(vu::Unit &v, uint32_t pc, uint32_t top, uint32_t itop, bool submit)
    {
        const ObjectRenderer *r = objectRenderer(g_packet);
        if (!r)
            return false;
        ObjectStats &st = g_objects[static_cast<size_t>(r - kObjectRenderers)];
        if (pc == 0) // an object's setup: native when its variant and its lights are
        {
            ++st.objects;
            const uint32_t flags = word(v, 1023, 0) & 0xFFFFu;
            const uint32_t variant = r->own ? variantOf(flags, *r->own) : variantOf(flags, r->characters ? kCharacterVariants : kMainVariants) + r->variantOffset;
            const bool native = variantNative(*r, variant);
            const bool lit = (word(v, 980, 3) & 0xFFFFu) != 0;
            g_objectNative = native && (!lit || lightsRead(v.data));
            g_objectVariant = variant;
            g_objectRenderer = r;
            if (!g_objectNative)
            {
                ++st.notNative[native ? 1 : 0];
                return false;
            }
            ++st.native;
            const uint32_t entry = variant; // isw.y vi12, 1023: the variant's entry kept in 1023.y
            std::memcpy(v.data + 16u * 1023u + 4u, &entry, 4);
        }
        else if (pc != r->program * 8u || !g_objectNative || g_objectRenderer != r) // (MSCNT: the object's next batch)
            return false;
        ++st.batches;
        st.vertices += itop;
        // The setup in place: positions (skinned, morphed), UVs, colours (lit), normals, as the VU's leaves the buffer
        static SetupOut s; // (kept: no allocation a batch)
        nativeSetup(v.data, top, itop, s, r->characters, r->uvTransform, r->unlitNormals);
        for (uint32_t k = 0; k < s.position.size(); ++k) // (the batch rounded up to four vertices)
        {
            const uint32_t q = top + 4u * k;
            std::memcpy(v.data + 16u * (q & v.qwMask), s.position[k].data(), 16);
            if (r->characters || r->uvTransform)
                std::memcpy(v.data + 16u * ((q + 1) & v.qwMask), s.uv[k].data(), 16);
            std::memcpy(v.data + 16u * ((q + 2) & v.qwMask), s.colour[k].data(), 16);
            std::memcpy(v.data + 16u * ((q + 3) & v.qwMask), s.normal[k].data(), 16);
        }
        v.vi[1] = static_cast<uint16_t>(top);
        v.vi[9] = static_cast<uint16_t>(itop);
        g_writeBack = true;
        batch(v, g_objectVariant * 8u, submit);
        g_writeBack = false;
        v.tpc = r->program * 8u; // as the variant ends (its E bit's pair before the program): the next batch is an MSCNT
        return true;
    }

    void compareObject(const vu::Unit &v, const uint8_t *native)
    {
        // everything but the output packets (the main renderer's 552-1007, the characters' 430-695)
        const ObjectRenderer &r = *g_objectRenderer;
        ObjectStats &st = g_objects[static_cast<size_t>(&r - kObjectRenderers)];
        ++st.compared;
        uint32_t words = 0;
        for (uint32_t q = 0; q < 1024; ++q)
        {
            if (q >= r.outFirst && q < r.outEnd)
                continue;
            for (int i = 0; i < 4; ++i)
                if (std::memcmp(v.data + 16 * q + 4 * i, native + 16 * q + 4 * i, 4) != 0)
                {
                    if (++words <= 4 && st.differs < 8)
                    {
                        uint32_t a, b;
                        std::memcpy(&a, native + 16 * q + 4 * i, 4);
                        std::memcpy(&b, v.data + 16 * q + 4 * i, 4);
                        std::printf("[shino:native3d] object memory %u.%c: native %08x, the VU's %08x (variant %u)%c", q, "xyzw"[i], a, b,
                                    g_objectVariant, 10);
                    }
                }
        }
        st.differs += words != 0;
        st.words += words;
        st.tpcDiffers += v.tpc != r.program * 8u;
    }

    // ---- 2D: the screen-space triangles of set 0x4f3f60 ----------------------------------------------------------
    // Its one program (0; the next batches MSCNT at 0x168): ITOP triangles at TOP, three vertices of four quadwords each
    // (the screen point xy and z, S T Q, the colour); each goes out as a packet of its own, the tag of 1018 (NLOOP 3:
    // a fan of three) and per vertex ST = (s q, t q, q), RGBA = ftoi0(colour x 1019), XYZF2 = ftoi4(xy + 1017.xy, z) with
    // F 255; the packets at TOP + 192 (1023.w), ended by a tag of NLOOP 0 with EOP, kicked at once.
    namespace
    {
        struct ScreenStats
        {
            uint64_t programs = 0, triangles = 0, compared = 0, differs = 0;
        } g_screen;
        const vu::Image *screenImage()
        {
            static const vu::Image *im = imageOf(0x4f3f60u);
            return im;
        }
        // The packets the program builds, quadword by quadword (its output from TOP + 192), and the draw.
        void screenTriangles(const vu::Unit &v, uint32_t top, uint32_t count, std::vector<std::array<uint32_t, 4>> &packets,
                             std::vector<gs::ScreenVertex> &vertices)
        {
            packets.clear();
            vertices.clear();
            const __m128 material = ldq(v.data, 1019), offset = _mm_setr_ps(lane(v, 1017, 0), lane(v, 1017, 1), 0.0f, 0.0f);
            std::array<uint32_t, 4> tag;
            std::memcpy(tag.data(), v.data + 16u * 1018u, 16);
            tag[0] = 3u; // (MFIR.x 3: NLOOP)
            for (uint32_t t = 0; t < count; ++t)
            {
                packets.push_back(tag);
                for (uint32_t j = 0; j < 3; ++j)
                {
                    const uint32_t q = top + 12u * t + 4u * j;
                    alignas(16) float p[4], stq[4], c[4];
                    _mm_store_ps(p, ldq(v.data, q));
                    _mm_store_ps(stq, ldq(v.data, q + 1));
                    _mm_store_ps(c, mul4(ldq(v.data, q + 2), material));
                    float st[3] = {vu::clampF(stq[0] * stq[2]), vu::clampF(stq[1] * stq[2]), stq[2]};
                    alignas(16) float xy[4];
                    _mm_store_ps(xy, cl(_mm_add_ps(_mm_setr_ps(p[0], p[1], 0.0f, 0.0f), offset)));
                    std::array<uint32_t, 4> stWords{}, rgbaWords{}, xyzWords{};
                    std::memcpy(stWords.data(), st, 12);
                    std::memcpy(&stWords[3], v.data + 16u * ((q + 1) & 0x3FFu) + 12u, 4); // (SQ.xyz: w as it was... see verify)
                    for (int i = 0; i < 4; ++i)
                        rgbaWords[i] = static_cast<uint32_t>(ftoi(c[i], 1.0f));
                    xyzWords[0] = static_cast<uint32_t>(ftoi(xy[0], 16.0f));
                    xyzWords[1] = static_cast<uint32_t>(ftoi(xy[1], 16.0f));
                    xyzWords[2] = static_cast<uint32_t>(ftoi(p[2], 16.0f));
                    xyzWords[3] = 4080u; // MFIR.w 4080: F 255
                    packets.push_back(stWords);
                    packets.push_back(rgbaWords);
                    packets.push_back(xyzWords);
                    // the vertex as the GS takes it from the packet
                    gs::ScreenVertex out;
                    out.x = xyzWords[0] & 0xFFFFu;
                    out.y = xyzWords[1] & 0xFFFFu;
                    out.z = (xyzWords[2] >> 4) & 0xFFFFFFu; // (XYZF2: Z in bits 4-27)
                    out.fog = (xyzWords[3] >> 4) & 0xFFu;
                    out.adc = (xyzWords[3] >> 15) & 1u;
                    out.rgba = (rgbaWords[0] & 0xFFu) | (rgbaWords[1] & 0xFFu) << 8 | (rgbaWords[2] & 0xFFu) << 16 | (rgbaWords[3] & 0xFFu) << 24;
                    out.s = st[0];
                    out.t = st[1];
                    out.q = st[2];
                    vertices.push_back(out);
                }
            }
        }
    }

    bool screenProgram(vu::Unit &v, uint32_t pc, uint32_t top, uint32_t itop, bool submit)
    {
        const vu::Image *im = screenImage();
        if (!im || v.vu0 || (pc != 0 && pc != 0x168u) || im->start != 0 || im->count < 46)
            return false;
        for (const uint32_t p : {0u, 11u, 45u}) // the program (its entry, its loop, the continuation) loaded
            if (v.micro[2 * p] != im->code[2 * p] || v.micro[2 * p + 1] != im->code[2 * p + 1])
                return false;
        ++g_screen.programs;
        v.tpc = 0x168u; // as it ends (E at 0x158): the next batch an MSCNT
        if (itop == 0)
            return true; // (no triangle: nothing kicked)
        const uint32_t out = (top + 192u) & 0xFFFFu;
        std::memcpy(v.data + 16u * 1023u + 12u, &out, 4); // ISW.w vi11, 1023
        static std::vector<std::array<uint32_t, 4>> packets;
        static std::vector<gs::ScreenVertex> vertices;
        screenTriangles(v, top, itop, packets, vertices);
        g_screen.triangles += itop;
        // the packets in VU1 memory as the program leaves them (ST by SQ.xyz: its w kept), and the end (ISWR.x 0x8000)
        for (size_t k = 0; k < packets.size(); ++k)
        {
            const bool st = k % 10 != 0 && (k % 10) % 3 == 1;
            std::memcpy(v.data + 16u * ((out + k) & 0x3FFu), packets[k].data(), st ? 12 : 16);
        }
        const uint32_t end = 0x8000u;
        std::memcpy(v.data + 16u * ((out + packets.size()) & 0x3FFu), &end, 4);
        if (submit)
            gs::screenPrimitives(word(v, 1018, 1) >> 15 & 0x7FFu, vertices.data(), static_cast<uint32_t>(vertices.size()), gs::Place::Hud);
        return true;
    }

    // ---- 2D: set 0x601710's particles ------------------------------------------------------------------------------
    // Its setup (MSCAL 0) makes the camera's rows (x and y less half of w, times the screen scale and 1006.y / 1007.y),
    // the sprites' size factors (1005.xy x those), the depth clamps (the near one 1014.w + 255 / 1014.z, the far one
    // 1014.w), the fog's and the clip test's depth offsets (1016 + 1017, 1014; +3072.1 in w: ADC), the colour's bias
    // ((1 - 1019) x 2^23: the colour's integer in a float's low bits) and the count of chunks (1005.z); each chunk is a
    // program (the next by MSCNT at 0x2d8; its two output buffers, 416 and 677, in turn) of ITOP particles (1005.w the
    // last's): at TOP the positions, at +52 the UVs, +104 the colours, +156 the sizes (their strides 1003.xyz). A
    // particle is a sprite: its corners the transformed centre less and plus the size, w clamped to the depth range, Q
    // = 1 / w, XY and Z by Q and the scales, F from w; ST (uv.z, uv.w, 1) then (uv.x, uv.y) by SQ.xy (the second
    // corner's Q the word left in the buffer); the second corner ADC when a corner is outside a clip plane. Each step
    // as the VU's arithmetic (clamped), from the program read pair by pair.
    namespace
    {
        using F4 = std::array<float, 4>;
        struct SpriteSetup
        {
            F4 r28, r29, r30, r31, v21, v22, v23, v24, v25, v26;
            float v27w = 0;
        };
        struct SpriteState
        {
            bool valid = false;
            SpriteSetup s;
            int16_t chunks = -1; // vi15
            uint16_t b12 = 0, b13 = 416, b14 = 677;
        } g_sprites;
        struct SpriteStats
        {
            uint64_t programs = 0, particles = 0, compared = 0, differs = 0;
        } g_spriteStats;
        struct SpriteChunk
        {
            bool chunk = false;
            uint32_t at = 0, top = 0, count = 0;
        } g_spriteLast; // the chunk made last (verify)
        const vu::Image *spriteImage()
        {
            static const vu::Image *im = imageOf(0x601710u);
            return im;
        }
        float vmax(float a, float b) { return vu::clampF(b > a ? b : a); } // MAX: max_ps(ft, fs)
        float vmin(float a, float b) { return vu::clampF(b < a ? b : a); } // MINI: min_ps(ft, fs)
        SpriteSetup spriteSetup(const vu::Unit &v)
        {
            const auto C = vu::clampF;
            auto M = [&](uint32_t q) { return F4{lane(v, q, 0), lane(v, q, 1), lane(v, q, 2), lane(v, q, 3)}; };
            SpriteSetup s;
            F4 v28 = M(1008), v29 = M(1009), v30 = M(1010), v31 = M(1011), v2 = M(1007), v1 = M(1006), v24 = M(1016), v4 = M(1017);
            F4 v23 = M(1015), v3 = M(1014), v26 = M(1005), v21 = M(1019), v7{}, v25{};
            const float half = 0.5f;
            const float w21 = C(v28[3] * half), w22 = C(v29[3] * half), w23 = C(v30[3] * half), w5 = C(v31[3] * half);
            for (int i = 0; i < 2; ++i)
            {
                v28[i] = C(v28[i] - w21);
                v29[i] = C(v29[i] - w22);
                v30[i] = C(v30[i] - w23);
                v31[i] = C(v31[i] - w5);
            }
            const float q0 = vu::divideResult(0, 1.0f, v1[2]);
            {
                const float v1y = C(0.0f + v2[0]), v2x = v1[1]; // ADDx.y vf1 / MR32.x vf2, in one pair
                v1[1] = v1y;
                v2[0] = v2x;
            }
            v24[0] = C(v24[0] + v4[0]);
            v24[1] = C(v24[1] + v4[1]);
            v28[2] = v28[3];
            v7[0] = v2[0];
            v7[1] = v2[1]; // MOVE.xy vf7, vf2 before MUL.xy vf2 (one pair)
            v2[0] = C(v2[0] * v23[0]);
            v2[1] = C(v2[1] * v23[1]);
            v23[3] = C(1.0f * v3[2]);
            v29[2] = v29[3];
            v23[2] = C(v23[2] * q0);
            v30[2] = v30[3];
            v3[2] = C(0.0f - v3[2]);
            v31[2] = v31[3];
            float acc[4] = {0, 0, C(v24[2] + 0.0f), 0};
            for (int i = 0; i < 3; ++i)
                v28[i] = C(v28[i] * v2[i]);
            v24[3] = v3[3];
            v24[2] = C(acc[2] - v2[2] * v23[2]);
            v26[3] = v3[3];
            for (int i = 0; i < 3; ++i)
                v29[i] = C(v29[i] * v2[i]);
            v26[2] = v3[3];
            for (int i = 0; i < 3; ++i)
                v30[i] = C(v30[i] * v2[i]);
            v23[0] = v1[0];
            v23[1] = v1[1];
            const float v8[3] = {0.0f, 0.0f, 1.0f};
            for (int i = 0; i < 3; ++i)
                acc[i] = C(v1[i] * v8[i]);
            F4 v1b = M(1004);
            v26[0] = C(v26[0] * v7[0]);
            v26[1] = C(v26[1] * v7[1]);
            const float q1 = vu::divideResult(0, 1.0f, v3[2]);
            v24[3] = C(v24[3] * v3[2]);
            for (int i = 0; i < 3; ++i)
                v31[i] = C(acc[i] + v31[i] * v2[i]);
            v26[2] = C(0.0f + 255.0f);
            v1b[0] = C(v1b[0] * v26[0]);
            v1b[1] = C(v1b[1] * v26[1]);
            for (int i = 0; i < 3; ++i)
                v25[i] = v24[i];
            acc[2] = C(0.0f + v3[3]);
            F4 v22;
            for (int i = 0; i < 4; ++i)
                v22[i] = C(1.0f - v21[i]);
            v25[3] = C(v24[3] + 3072.1f);
            v1b[0] = C(v1b[0] + v1b[0]);
            v1b[1] = C(v1b[1] + v1b[1]);
            v26[2] = C(acc[2] - v26[2] * q1);
            for (int i = 0; i < 4; ++i)
                v22[i] = C(v22[i] * 8388608.0f);
            s.v27w = C(v23[3] * 1.0f);
            v31[1] = C(v31[1] + v1b[1]);
            v31[0] = C(v31[0] - v1b[0]);
            s.r28 = v28;
            s.r29 = v29;
            s.r30 = v30;
            s.r31 = v31;
            s.v21 = v21;
            s.v22 = v22;
            s.v23 = v23;
            s.v24 = v24;
            s.v25 = v25;
            s.v26 = v26;
            return s;
        }
        uint32_t clipBits(const float *p, float w)
        {
            const float aw = std::fabs(w);
            return (p[0] > aw ? 1u : 0u) | (p[0] < -aw ? 2u : 0u) | (p[1] > aw ? 4u : 0u) | (p[1] < -aw ? 8u : 0u) |
                   (p[2] > aw ? 16u : 0u) | (p[2] < -aw ? 32u : 0u);
        }
        uint32_t floatBits(float f)
        {
            uint32_t u;
            std::memcpy(&u, &f, 4);
            return u;
        }
        // One chunk's packets: the tag, then five quadwords a particle (the masks of their stores) and the vertices drawn.
        void spriteChunk(const vu::Unit &v, const SpriteSetup &s, uint32_t top, uint32_t count,
                         std::vector<std::array<uint32_t, 4>> &packets, std::vector<uint8_t> &masks, std::vector<gs::ScreenVertex> &vertices)
        {
            const auto C = vu::clampF;
            packets.clear();
            masks.clear();
            vertices.clear();
            std::array<uint32_t, 4> tag;
            std::memcpy(tag.data(), v.data + 16u * 1018u, 16);
            tag[0] = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(static_cast<uint16_t>(count + 0x8000u)))); // MFIR.x
            packets.push_back(tag);
            masks.push_back(15);
            uint32_t strides[3];
            for (int i = 0; i < 3; ++i)
                strides[i] = word(v, 1003, i) & 0xFFFFu;
            uint32_t uvAt = top + 52u, colourAt = top + 104u, sizeAt = top + 156u;
            for (uint32_t k = 0; k < count; ++k)
            {
                const float px = lane(v, top + k, 0), py = lane(v, top + k, 1), pz = lane(v, top + k, 2);
                float a[4];
                for (int i = 0; i < 4; ++i)
                {
                    const F4 *rows[4] = {&s.r31, &s.r28, &s.r29, &s.r30};
                    float x = C(s.r31[i] + 0.0f);
                    x = C(x + s.r28[i] * px);
                    x = C(x + s.r29[i] * py);
                    a[i] = C(x + s.r30[i] * pz);
                    (void)rows;
                }
                const float size[4] = {lane(v, sizeAt, 0), lane(v, sizeAt, 1), 0.0f, 0.0f};
                float c2[4], c3[4];
                for (int i = 0; i < 4; ++i)
                {
                    c2[i] = C(a[i] - s.v26[i] * size[i]);
                    c3[i] = C(a[i] + s.v26[i] * size[i]);
                }
                const float rawW = c2[3];
                const float q = vu::divideResult(0, 1.0f, rawW);
                c3[3] = vmin(rawW, s.v26[3]);
                const uint32_t clip = clipBits(c2, rawW) | clipBits(c3, rawW);
                c2[3] = vmax(c3[3], s.v26[2]);
                c3[3] = vmax(c3[3], s.v26[2]);
                const float v27[4] = {C(s.v23[0] * q), C(s.v23[1] * q), C(s.v23[2] * q), s.v27w};
                const F4 &offsetB = clip ? s.v25 : s.v24;
                std::array<uint32_t, 4> xyzA, xyzB;
                for (int i = 0; i < 4; ++i)
                {
                    xyzA[i] = static_cast<uint32_t>(ftoi(C(C(c2[i] * v27[i]) + s.v25[i]), 16.0f));
                    xyzB[i] = static_cast<uint32_t>(ftoi(C(C(c3[i] * v27[i]) + offsetB[i]), 16.0f));
                }
                // the colour: the bias plus 1019 times it (its bits)
                std::array<uint32_t, 4> colour;
                for (int i = 0; i < 4; ++i)
                    colour[i] = floatBits(C(C(s.v22[i] + 0.0f) + s.v21[i] * lane(v, colourAt, i)));
                const float uv[4] = {lane(v, uvAt, 0), lane(v, uvAt, 1), lane(v, uvAt, 2), lane(v, uvAt, 3)};
                const std::array<uint32_t, 4> stA = {floatBits(uv[2]), floatBits(uv[3]), floatBits(1.0f), floatBits(1.0f)};
                const std::array<uint32_t, 4> stB = {floatBits(uv[0]), floatBits(uv[1]), 0u, 0u};
                packets.push_back(stA);
                masks.push_back(15);
                packets.push_back(colour);
                masks.push_back(15);
                packets.push_back(xyzA);
                masks.push_back(15);
                packets.push_back(stB);
                masks.push_back(3); // SQ.xy
                packets.push_back(xyzB);
                masks.push_back(15);
                uvAt += strides[0];
                colourAt += strides[1];
                sizeAt += strides[2];
            }
        }
        // The chunk's particles where they are in the world, and the camera's matrix, to GS pixels times w: for the frames
        // drawn between the game's. False when the view cannot be turned back (then drawn as they are on the screen).
        bool spriteWorld(const vu::Unit &v, const SpriteSetup &s, uint32_t top, uint32_t count, float matrix[16],
                         std::vector<gs::WorldSprite> &out)
        {
            const F4 *rows[4] = {&s.r28, &s.r29, &s.r30, &s.r31};
            for (int c = 0; c < 4; ++c)
            {
                const F4 &r = *rows[c];
                for (int i = 0; i < 3; ++i)
                    matrix[4 * c + i] = r[i] * s.v23[i] + s.v25[i] * r[3];
                matrix[4 * c + 3] = r[3];
            }
            // a step along the picture's x (y), at the same depth: d with x(d) = 1 (0), y(d) = 0 (1), w(d) = 0
            const double x[3] = {s.r28[0], s.r29[0], s.r30[0]}, y[3] = {s.r28[1], s.r29[1], s.r30[1]}, w[3] = {s.r28[3], s.r29[3], s.r30[3]};
            const auto cross = [](const double *a, const double *b, double *r) {
                r[0] = a[1] * b[2] - a[2] * b[1], r[1] = a[2] * b[0] - a[0] * b[2], r[2] = a[0] * b[1] - a[1] * b[0];
            };
            double across[3], down[3];
            cross(y, w, across);
            cross(w, x, down);
            const double whole = x[0] * across[0] + x[1] * across[1] + x[2] * across[2];
            if (!(std::fabs(whole) > 1e-9))
                return false;
            const uint32_t stride = word(v, 1003, 2) & 0xFFFFu;
            out.resize(count);
            for (uint32_t k = 0; k < count; ++k)
            {
                gs::WorldSprite &o = out[k];
                o.size[0] = lane(v, top + 156u + k * stride, 0), o.size[1] = lane(v, top + 156u + k * stride, 1);
                for (int i = 0; i < 3; ++i)
                {
                    o.at[i] = lane(v, top + k, i);
                    o.across[i] = static_cast<float>(across[i] / whole * s.v26[0] * o.size[0]);
                    o.down[i] = static_cast<float>(down[i] / whole * s.v26[1] * o.size[1]);
                }
            }
            return true;
        }
        // The vertices from the packets as they stand in VU1 memory (the second corner's Q the word there)
        void spriteVertices(const vu::Unit &v, uint32_t at, uint32_t count, std::vector<gs::ScreenVertex> &vertices)
        {
            vertices.clear();
            for (uint32_t k = 0; k < count; ++k)
            {
                const uint32_t p = at + 1u + 5u * k;
                auto W = [&](uint32_t q, int i) { return word(v, p + q, i); };
                const uint32_t rgba = (W(1, 0) & 0xFFu) | (W(1, 1) & 0xFFu) << 8 | (W(1, 2) & 0xFFu) << 16 | (W(1, 3) & 0xFFu) << 24;
                for (int corner = 0; corner < 2; ++corner)
                {
                    const uint32_t st = corner ? 3u : 0u, xyz = corner ? 4u : 2u;
                    gs::ScreenVertex x;
                    x.x = W(xyz, 0) & 0xFFFFu;
                    x.y = W(xyz, 1) & 0xFFFFu;
                    x.z = (W(xyz, 2) >> 4) & 0xFFFFFFu;
                    x.fog = (W(xyz, 3) >> 4) & 0xFFu;
                    x.adc = (W(xyz, 3) >> 15) & 1u;
                    x.rgba = rgba;
                    x.s = lane(v, p + st, 0);
                    x.t = lane(v, p + st, 1);
                    x.q = lane(v, p, 2); // the first ST's, through RGBAQ (no RGBAQ after the second ST)
                    vertices.push_back(x);
                }
            }
        }
    }

    bool spriteProgram(vu::Unit &v, uint32_t pc, uint32_t top, uint32_t itop, bool submit, bool verifying)
    {
        const vu::Image *im = spriteImage();
        if (!im || v.vu0 || (pc != 0 && pc != 0x2d8u && pc != 0x300u) || im->start != 0 || im->count < 97)
            return false;
        for (const uint32_t p : {0u, 33u, 66u, 91u, 96u})
            if (v.micro[2 * p] != im->code[2 * p] || v.micro[2 * p + 1] != im->code[2 * p + 1])
                return false;
        SpriteState &st = g_sprites;
        g_spriteLast.chunk = false;
        if (pc == 0x300u)
        {
            if (!verifying)
                v.tpc = 0x300u; // (B 0x2f0: E again)
            return true;
        }
        if (pc == 0)
        {
            st.s = spriteSetup(v);
            st.valid = true;
            st.chunks = static_cast<int16_t>((word(v, 1005, 2) & 0xFFFFu) - 1u);
            st.b13 = 416;
            st.b14 = 677;
        }
        else
        {
            if (!st.valid)
                return false; // (a continuation of a setup the VU ran)
            const uint16_t old14 = st.b14;
            st.b14 = st.b12;
            st.b13 = old14;
        }
        ++g_spriteStats.programs;
        if (st.chunks < 0)
        {
            if (!verifying)
                v.tpc = 0x300u; // E at 0x2f0
            return true;
        }
        const uint32_t count = st.chunks > 0 ? itop : (word(v, 1005, 3) & 0xFFFFu);
        static std::vector<std::array<uint32_t, 4>> packets;
        static std::vector<uint8_t> masks;
        static std::vector<gs::ScreenVertex> vertices;
        spriteChunk(v, st.s, top, count, packets, masks, vertices);
        g_spriteStats.particles += count;
        g_spriteLast = {true, st.b14, top, count};
        static std::vector<gs::WorldSprite> world;
        float camera[16];
        const bool inWorld = submit && count != 0u && gs::drawsBetween() && spriteWorld(v, st.s, top, count, camera, world);
        if (!verifying) // the packets in VU1 memory as the program leaves them (the masks of its stores)
            for (size_t k = 0; k < packets.size(); ++k)
                for (int i = 0; i < 4; ++i)
                    if ((masks[k] >> i) & 1u)
                        std::memcpy(v.data + 16u * ((st.b14 + k) & 0x3FFu) + 4u * i, &packets[k][i], 4);
        if (submit)
        {
            spriteVertices(v, st.b14, count, vertices);
            const uint64_t prim = word(v, 1018, 1) >> 15 & 0x7FFu;
            if (inWorld && (prim & 7u) == 6u)
                gs::worldSprites(prim, camera, world.data(), vertices.data(), count, pc == 0u);
            else
                gs::screenPrimitives(prim, vertices.data(), static_cast<uint32_t>(vertices.size()));
        }
        st.b12 = st.b13;
        --st.chunks;
        if (!verifying) // (verifying: the VU's own run follows from the unit as it is)
        {
            v.vi[12] = st.b12;
            v.vi[13] = st.b13;
            v.vi[14] = st.b14;
            v.vi[15] = static_cast<uint16_t>(st.chunks);
            v.tpc = 0x2d8u;
        }
        return true;
    }

    void compareSprites(const vu::Unit &v)
    {
        // The VU's packets where the chunk went (vi14) against the ones built here (the second ST's z and w not written)
        if (!g_spriteLast.chunk)
            return;
        const uint32_t at = g_spriteLast.at;
        static std::vector<std::array<uint32_t, 4>> packets;
        static std::vector<uint8_t> masks;
        static std::vector<gs::ScreenVertex> vertices;
        spriteChunk(v, g_sprites.s, g_spriteLast.top, g_spriteLast.count, packets, masks, vertices);
        ++g_spriteStats.compared;
        uint32_t words = 0;
        for (size_t k = 0; k < packets.size(); ++k)
            for (int i = 0; i < 4; ++i)
            {
                if (!((masks[k] >> i) & 1u))
                    continue;
                const uint32_t vu = word(v, at + k, i);
                if (vu != packets[k][i] && ++words <= 4 && g_spriteStats.differs < 6)
                    std::printf("[shino:native2d] sprite packet %zu.%c: native %08x, the VU's %08x%c", k, "xyzw"[i], packets[k][i], vu, 10);
            }
        g_spriteStats.differs += words != 0;
    }

    void compareScreen(const vu::Unit &v, uint32_t top, uint32_t itop)
    {
        // The VU's packets (TOP + 192 on) against the ones built here: every word but ST's w (SQ.xyz leaves it as it was)
        static std::vector<std::array<uint32_t, 4>> packets;
        static std::vector<gs::ScreenVertex> vertices;
        screenTriangles(v, top, itop, packets, vertices);
        ++g_screen.compared;
        uint32_t words = 0;
        for (size_t k = 0; k < packets.size(); ++k)
            for (int i = 0; i < 4; ++i)
            {
                if (k % 10 != 0 && (k % 10) % 3 == 1 && i == 3) // (ST at 1, 4, 7 of each triangle's ten)
                    continue;
                uint32_t vu;
                std::memcpy(&vu, v.data + 16u * ((top + 192u + k) & 0x3FFu) + 4u * i, 4);
                if (vu != packets[k][i] && ++words <= 3 && g_screen.differs < 6)
                    std::printf("[shino:native2d] packet quadword %zu.%c: native %08x, the VU's %08x%c", k, "xyzw"[i], packets[k][i], vu, 10);
            }
        g_screen.differs += words != 0;
    }

    void objectStart(const vu::Unit &v, uint32_t pc, uint32_t top, uint32_t itop)
    {
        if (pc != 0u) // (an MSCNT: the object's next batch)
        {
            ++g_objectBatch;
            return;
        }
        g_objectBatch = 0;
        const ObjectRenderer *r = objectRenderer(g_packet);
        if (!r || itop == 0u || bozo::render::Renderer::instance().frameRate() == 0) // (the game's rate: nothing keyed)
        {
            gs::nativeObject(0);
            return;
        }
        // What the object is: its renderer, its flags (1023.x) and its first batch as it comes in (the vertices before
        // the setup: a character's in its bind pose), the same from one frame to the next wherever it is drawn.
        uint64_t h = 0xCBF29CE484222325ull;
        auto mix = [&](const void *p, size_t n) {
            const uint8_t *b = static_cast<const uint8_t *>(p);
            for (size_t i = 0; i < n; ++i)
                h = (h ^ b[i]) * 0x100000001B3ull;
        };
        const uint32_t flags = word(v, 1023, 0) & 0xFFFFu, stride = r->characters ? 5u : 4u;
        mix(&g_packet, 4);
        mix(&flags, 4);
        mix(&itop, 4);
        const uint32_t vertices = std::min<uint32_t>(itop, 6u);
        for (uint32_t q = 0; q < stride * vertices; ++q)
            if (r->characters ? (q % stride) != 2u : (q % stride) < 2u) // (not the colours: lit, or a fade)
                mix(v.data + 16u * ((top + q) & v.qwMask), 16);
        // The world to the object's space (976-979: what takes the lights there), its columns.
        float toObject[16] = {};
        for (uint32_t c = 0; c < 4; ++c)
            for (int i = 0; i < 3; ++i)
                toObject[4 * c + i] = lane(v, 976 + c, i);
        toObject[15] = 1.0f;
        gs::nativeObject(h ? h : 1u, r->characters, toObject);
    }

    void programStart(const vu::Unit &v, uint32_t top, uint32_t itop)
    {
        g_rawValid = mode() == Mode::Verify && objectRenderer(g_packet) != nullptr;
        if (!g_rawValid)
            return;
        g_raw.assign(v.data, v.data + 16384);
        g_rawTop = top;
        g_rawCount = itop;
    }

    bool capturing() { return g_capturing || g_replay.active; }

    void captureKick(const uint8_t *mem, uint32_t address)
    {
        if (g_replay.active) // each packet kept whole (its tag with EOP set, then its data)
            for (int packets = 0, at = static_cast<int>(address); packets < 64; ++packets)
            {
                const uint8_t *tag = mem + 16 * (static_cast<uint32_t>(at) & 0x3FFu);
                uint64_t lo;
                std::memcpy(&lo, tag, 8);
                const uint32_t loops = lo & 0x7FFFu, flg = (lo >> 58) & 3u, nreg = (lo >> 60) ? uint32_t(lo >> 60) : 16u;
                const uint32_t qwords = flg == 0 ? loops * nreg : flg == 1 ? (loops * nreg + 1) / 2 : loops;
                std::vector<uint8_t> p(16u * (qwords + 1));
                for (uint32_t q = 0; q <= qwords; ++q)
                    std::memcpy(p.data() + 16 * q, mem + 16 * ((static_cast<uint32_t>(at) + q) & 0x3FFu), 16);
                const uint64_t eop = lo | (1ull << 15);
                std::memcpy(p.data(), &eop, 8);
                g_replay.packets.push_back(std::move(p));
                at += static_cast<int>(qwords + 1);
                if ((lo >> 15) & 1u)
                    break;
            }
        for (int packets = 0; packets < 64; ++packets)
        {
            const uint8_t *tag = mem + 16 * (address & 0x3FFu);
            uint64_t lo, regs;
            std::memcpy(&lo, tag, 8);
            std::memcpy(&regs, tag + 8, 8);
            const uint32_t loops = lo & 0x7FFFu, flg = (lo >> 58) & 3u, nreg = (lo >> 60) ? uint32_t(lo >> 60) : 16u;
            const uint32_t qwords = flg == 0 ? loops * nreg : flg == 1 ? (loops * nreg + 1) / 2 : loops;
            if (flg == 0)
                for (uint32_t i = 0; i < loops; ++i)
                {
                    Out o;
                    bool vertex = false;
                    for (uint32_t r = 0; r < nreg; ++r)
                    {
                        uint32_t w[4];
                        std::memcpy(w, mem + 16 * ((address + 1 + i * nreg + r) & 0x3FFu), 16);
                        switch ((regs >> (4 * r)) & 15u)
                        {
                        case 0x2: // ST (Q in the third word)
                            o.s = w[0];
                            o.t = w[1];
                            o.q = w[2];
                            break;
                        case 0x1: // RGBAQ
                            o.rgba = (w[0] & 0xFFu) | (w[1] & 0xFFu) << 8 | (w[2] & 0xFFu) << 16 | (w[3] & 0xFFu) << 24;
                            break;
                        case 0x4: // XYZF2
                            o.x = w[0] & 0xFFFFu;
                            o.y = w[1] & 0xFFFFu;
                            o.z = (w[2] >> 4) & 0xFFFFFFu;
                            o.f = (w[3] >> 4) & 0xFFu;
                            o.adc = (w[3] >> 15) & 1u;
                            vertex = true;
                            break;
                        default:
                            break;
                        }
                    }
                    if (vertex)
                        g_kicked.push_back(o);
                }
            address += qwords + 1;
            if ((lo >> 15) & 1u)
                break;
        }
    }

    void finish(const vu::Unit &)
    {
        Replay &r = g_replay;
        if (!r.active)
            return;
        r.active = false;
        static std::vector<uint8_t> memory(16384);
        for (const std::vector<uint8_t> &p : r.packets)
        {
            uint64_t lo, regs;
            std::memcpy(&lo, p.data(), 8);
            std::memcpy(&regs, p.data() + 8, 8);
            const uint32_t loops = lo & 0x7FFFu, flg = (lo >> 58) & 3u, nreg = (lo >> 60) ? uint32_t(lo >> 60) : 16u;
            // A strip of the batch: PACKED, ST, RGBAQ and XYZF2 (or XYZ2) a vertex, as many as the batch's
            int st = -1, rgbaq = -1, xyz = -1, uv = -1;
            for (uint32_t i = 0; i < nreg; ++i)
                switch ((regs >> (4 * i)) & 15u)
                {
                case 0x2: st = static_cast<int>(i); break;
                case 0x1: rgbaq = static_cast<int>(i); break;
                case 0x3: uv = static_cast<int>(i); break;
                case 0x4: case 0x5: xyz = static_cast<int>(i); break;
                default: break;
                }
            bool strip = flg == 0 && xyz >= 0 && uv < 0 && loops == r.count && r.count >= 3;
            std::vector<bozo::render::Vertex> corners;
            std::vector<bool> adc;
            if (strip)
            {
                ++g_replayStats.strips;
                corners.resize(loops);
                adc.resize(loops);
                const bool xyzf = ((regs >> (4 * xyz)) & 15u) == 0x4u;
                for (uint32_t k = 0; k < loops && strip; ++k)
                {
                    auto field = [&](int reg) {
                        std::array<uint32_t, 4> w;
                        std::memcpy(w.data(), p.data() + 16 * (1 + k * nreg + static_cast<uint32_t>(reg)), 16);
                        return w;
                    };
                    const auto x = field(xyz);
                    // the packet's vertex on the screen against the batch's: the same vertex, or not this strip
                    const float px = float(x[0] & 0xFFFFu) / 16.0f, py = float(x[1] & 0xFFFFu) / 16.0f;
                    if (std::fabs(px - r.screen[k][0]) > 0.5f || std::fabs(py - r.screen[k][1]) > 0.5f)
                    {
                        strip = false;
                        ++g_replayStats.misaligned;
                        break;
                    }
                    bozo::render::Vertex &c = corners[k];
                    c.x = r.position[k][0];
                    c.y = r.position[k][1];
                    c.z = r.position[k][2];
                    if (st >= 0)
                    {
                        const auto s = field(st);
                        float S, T, Q;
                        std::memcpy(&S, &s[0], 4);
                        std::memcpy(&T, &s[1], 4);
                        std::memcpy(&Q, &s[2], 4);
                        c.u = Q != 0.0f ? S / Q : S;
                        c.v = Q != 0.0f ? T / Q : T;
                    }
                    if (rgbaq >= 0)
                    {
                        const auto cw = field(rgbaq);
                        c.rgba = (cw[0] & 0xFFu) | (cw[1] & 0xFFu) << 8 | (cw[2] & 0xFFu) << 16 | (cw[3] & 0xFFu) << 24;
                    }
                    c.fog = xyzf ? float((x[3] >> 4) & 0xFFu) / 255.0f : 1.0f;
                    c.q = 1.0f;
                    adc[k] = (x[3] >> 15) & 1u;
                }
            }
            if (strip)
            {
                std::vector<bozo::render::Vertex> triangles;
                triangles.reserve(3 * loops);
                for (uint32_t k = 2; k < loops; ++k)
                    if (!adc[k])
                    {
                        triangles.push_back(corners[k - 2]);
                        triangles.push_back(corners[k - 1]);
                        triangles.push_back(corners[k]);
                    }
                const uint64_t prim = (lo >> 46) & 1u ? (lo >> 47) & 0x7FFu : ~0ull;
                if (!triangles.empty())
                    gs::nativeTriangles(prim, r.matrix, triangles.data(), static_cast<uint32_t>(triangles.size()));
                else if (prim != ~0ull)
                    gs::writeRegister(0x00, prim);
                ++g_replayStats.native;
                continue;
            }
            // anything else as the GS takes it
            ++g_replayStats.other;
            std::memcpy(memory.data(), p.data(), std::min<size_t>(p.size(), memory.size()));
            gs::path1(memory.data(), 0);
        }
        r.packets.clear();
    }

    uint64_t clampedVertices() { return g_setupClamped; }
    static uint32_t s_gameFrame = 0;
    void setFrame(uint32_t frame) { s_gameFrame = frame; }
    uint32_t frame() { return s_gameFrame; }

    void report()
    {
        if (mode() == Mode::Off)
            return;
        const Stats &s = g_stats;
        std::printf("[shino:native3d] batches %llu, vertices %llu, triangles %llu drawn, %llu culled, %llu outside, %llu cut at near / far",
                    (unsigned long long)s.batches, (unsigned long long)s.vertices, (unsigned long long)s.triangles, (unsigned long long)s.culled,
                    (unsigned long long)s.rejected, (unsigned long long)s.clipped);
        if (mode() == Mode::Verify)
        {
            std::printf("; compared %llu: ADC differed %llu, positions %llu (largest relative error %.3g)", (unsigned long long)s.compared,
                        (unsigned long long)s.flagDiffers, (unsigned long long)s.positionDiffers, s.positionError);
            std::printf("; fast-path packets %llu, %llu vertices: ST %llu, Q %llu, RGBA %llu, XY %llu, Z %llu, fog %llu, ADC %llu differ",
                        (unsigned long long)g_out.batches, (unsigned long long)g_out.vertices, (unsigned long long)g_out.byField[0],
                        (unsigned long long)g_out.byField[1], (unsigned long long)g_out.byField[2], (unsigned long long)g_out.byField[3],
                        (unsigned long long)g_out.byField[4], (unsigned long long)g_out.byField[5], (unsigned long long)g_out.byField[6]);
        }
        for (uint32_t r = 0; r < kObjectRendererCount; ++r)
            if (const SetupStats &st = g_setup[r]; st.batches)
                std::printf("; native setup (%s) %llu batches (%llu with a light not read), %llu vertices: position %llu, UV %llu, normal %llu, colour %llu differ",
                            kObjectRenderers[r].name, (unsigned long long)st.batches, (unsigned long long)st.unsupported,
                            (unsigned long long)st.vertices, (unsigned long long)st.positionDiffers, (unsigned long long)st.uvDiffers,
                            (unsigned long long)st.normalDiffers, (unsigned long long)st.colourDiffers);
        if (g_setupClamped)
            std::printf("; skinned vertices clamped step by step %llu", (unsigned long long)g_setupClamped);
        if (g_skinVertices)
            std::printf("; skinned vertices %llu, their rows blended for %llu (the others the previous vertex's)",
                        (unsigned long long)g_skinVertices, (unsigned long long)g_skinBlends);
        if (g_pointClamped)
            std::printf("; point-lit vertices clamped step by step %llu", (unsigned long long)g_pointClamped);
        for (uint32_t r = 0; r < kObjectRendererCount; ++r)
        {
            const ObjectStats &o = g_objects[r];
            const char *name = kObjectRenderers[r].name;
            if (o.objects)
                std::printf("; %s objects %llu, %llu whole natively (%llu batches, %llu vertices; not: %llu by variant, %llu by light)", name,
                            (unsigned long long)o.objects, (unsigned long long)o.native, (unsigned long long)o.batches,
                            (unsigned long long)o.vertices, (unsigned long long)o.notNative[0], (unsigned long long)o.notNative[1]);
            if (o.compared)
                std::printf("; %s programs compared %llu: memory differs in %llu (%llu words), TPC in %llu", name, (unsigned long long)o.compared,
                            (unsigned long long)o.differs, (unsigned long long)o.words, (unsigned long long)o.tpcDiffers);
        }
        if (g_text.batches)
            std::printf("; set 0x5c0120's 198 (the menus' text) %llu batches, %llu vertices, %llu triangles natively (%llu to 290's clipper on the VU); compared %llu (%llu vertices): %llu differ",
                        (unsigned long long)g_text.batches, (unsigned long long)g_text.vertices, (unsigned long long)g_text.triangles,
                        (unsigned long long)g_text.declined, (unsigned long long)g_text.compared, (unsigned long long)g_text.comparedVertices, (unsigned long long)g_text.differs);
        if (g_ortho.batches)
            std::printf("; set 0x59d290's 520 %llu batches, %llu compared (%llu vertices): %llu differ", (unsigned long long)g_ortho.batches,
                        (unsigned long long)g_ortho.compared, (unsigned long long)g_ortho.vertices, (unsigned long long)g_ortho.differs);
        if (g_screen.programs)
            std::printf("; 2D (0x4f3f60) %llu programs, %llu triangles natively", (unsigned long long)g_screen.programs,
                        (unsigned long long)g_screen.triangles);
        if (g_screen.compared)
            std::printf("; 2D packets compared %llu: %llu differ", (unsigned long long)g_screen.compared, (unsigned long long)g_screen.differs);
        if (g_spriteStats.programs)
            std::printf("; particles (0x601710) %llu programs, %llu sprites natively", (unsigned long long)g_spriteStats.programs,
                        (unsigned long long)g_spriteStats.particles);
        if (g_spriteStats.compared)
            std::printf("; particle packets compared %llu: %llu differ", (unsigned long long)g_spriteStats.compared,
                        (unsigned long long)g_spriteStats.differs);
        if (g_replayStats.batches)
            std::printf("; replayed %llu batches: strips %llu (%llu drawn natively, %llu not the batch's on the screen), %llu other packets",
                        (unsigned long long)g_replayStats.batches, (unsigned long long)g_replayStats.strips,
                        (unsigned long long)g_replayStats.native, (unsigned long long)g_replayStats.misaligned,
                        (unsigned long long)g_replayStats.other);
        std::printf("%c", 10);
    }
}
