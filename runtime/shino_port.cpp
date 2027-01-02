// Shinobido: Way of the Ninja's native port boundary. No hardware execution or interpreter fallback.
//
// Overrides: each registerFunction(0x...) below is listed for bozo-externals by tools/shino_overrides_list.py, so a
// direct call in the generated code reaches the port's function. Native instruction sites: each
// `case 0x...u: // native site` line is listed as a "native 0xADDR" external: the instruction is replaced by the
// handler, inline. docs/RECOMP_NOTES.md says why each one is there.
#include "shino_camera.h"
#include "shino_cheats.h"
#include "shino_garden.h"
#include "shino_gs.h"
#include "shino_marks.h"
#include "shino_menu.h"
#include "shino_play_as.h"
#include "shino_port.h"
#include "bozo/ee/dispatcher.h"
#include "bozo/ee/kernel.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <thread>
#include <unordered_map>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace shino
{
    namespace
    {
        bool g_moviePlaying = false; // the game's movie player (0x327130) under way (moviePlaying)
        void returnZero(uint8_t *, R5900Context *ctx, Runtime *)
        {
            ctx->r[2].ud[0] = 0;
            ctx->pc = ctx->r[31].uw[0];
        }

        // The frame-end wait (0x443728): its passes, the times the clock went to the next event and the cycles it
        // went, the passes that waited with an idle callback (left as they are).
        struct WaitStats
        {
            uint64_t passes = 0, skips = 0, cycles = 0, withCallback = 0;
        } g_wait;
        uint64_t g_owed = 0, g_charged = 0; // owe, chargedCycles (the game's thread)

        // The mission flow's last state (the native site 0x180484), read by the runner's pad assist.
        std::atomic<uint32_t> g_missionFlowState{0};

        // 0x112d60(character, position, type, source): a character's event record (+0x3e4 the type, +0x3e8 the position
        // it is at, +0x3e0 the one it is about: the guards' "seen", type 17, among them), the game's three stores made
        // natively. With the Unseen cheat a "seen" whose source is the player is not recorded (with the stimulus push's
        // native site, 0x16b93c). SHINO_TRACE_SEEN=1: each "seen" and its caller.
        void characterEvent(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t character = ctx->r[4].uw[0], position = ctx->r[5].uw[0], type = ctx->r[6].uw[0];
            const uint32_t source = ctx->r[7].uw[0];
            const bool seen = type == 0x11u;
            if (static const char *all = std::getenv("SHINO_TRACE_EVENTS"); all && std::strtoul(all, nullptr, 16) == character)
                std::printf("[shino:event] %x type %x source %x position %x (from %x) vblank %llu\n", character, type, source,
                            position, ctx->r[31].uw[0], (unsigned long long)bozo::port::vblankCount(rt));
            if (static const bool trace = std::getenv("SHINO_TRACE_SEEN") != nullptr; trace && seen)
                std::printf("[shino:seen] %x sees %x (from %x)\n", character, source, ctx->r[31].uw[0]);
            if (!(seen && cheats::hidesSource(rdram, source, position)))
            {
                auto put = [&](uint32_t at, uint32_t v) { std::memcpy(rdram + ((character + at) & 0x1FFFFFFu), &v, 4); };
                put(0x3e4u, type);
                put(0x3e8u, position);
                put(0x3e0u, source);
            }
            ctx->pc = ctx->r[31].uw[0];
        }

        // Who is in the Hideout's garden (shino_garden.h): a byte of the campaign's state (the pointer at a0+0x74, +0x2df5; 0: no
        // one). 0x2f8b60 reads it (the Hideout's "I feel the presence of enemies in my garden...", its menus, and the
        // mission made of it); 0x2f8b70 stores it (the end of a day, 0x32f5f0, and the end of that mission). Those kept
        // away are not stored, and not read from a save made with them let in.
        uint8_t &gardenByte(uint8_t *rdram, uint32_t campaign)
        {
            uint32_t state;
            std::memcpy(&state, rdram + ((campaign + 0x74u) & 0x1FFFFFFu), 4);
            return rdram[(state + 0x2df5u) & 0x1FFFFFFu];
        }
        void gardenIntruders(uint8_t *rdram, R5900Context *ctx, Runtime *)
        {
            ctx->r[2].ud[0] = garden::intruders(gardenByte(rdram, ctx->r[4].uw[0]));
            ctx->pc = ctx->r[31].uw[0];
        }
        void setGardenIntruders(uint8_t *rdram, R5900Context *ctx, Runtime *)
        {
            gardenByte(rdram, ctx->r[4].uw[0]) = garden::intruders(uint8_t(ctx->r[5].uw[0]));
            ctx->pc = ctx->r[31].uw[0];
        }

        // The ninja's gravity at any frame rate (docs/RECOMP_NOTES.md, 60 frames a second). His vertical velocity (+0x314)
        // is stepped each frame by 0x110140 (the other characters' by 0x3a25a0, the same law), v += g(v) h (g -450, or -100 - 0.4 |v| while |v| is 15 or less: the top of a
        // jump; a fifth of that gliding), and his height by the new v h after it. On the console the step h is 0.04 (25
        // frames a second): his height runs straight from frame to frame, the slope of each 0.04 s the velocity of that
        // step, which g chose at its start. Here a shadow of that steps at 0.04 s in the frames' own time, and each frame
        // stores the velocity that moves him as far as the console would in that frame's time: his height is the
        // console's, sampled more often (the top's weaker gravity and its overshoot included). A velocity the game's other
        // code wrote since (the take-off's, the landing's) starts the shadow again from it. At the console's step the
        // game's own store.
        constexpr float kConsoleStep = 0.04f; // the console's frame: 25 a second
        // Whether the port runs the game at another rate than the console's (SHINO_60FPS, SHINO_FRAME_VBLANKS): at 25
        // frames a second the game's own steps, slow frames' longer ones included, as on the console.
        bool otherRate()
        {
            static const bool other = fps60() ||
                                      (std::getenv("SHINO_FRAME_VBLANKS") && std::atoi(std::getenv("SHINO_FRAME_VBLANKS")) == 1);
            return other;
        }
        // The frame under way in the console's frames: the frame timer's step (+8 of the struct at gp-0x6cec) over 0.04.
        // For the game's code that moves a fixed amount a frame (written for 25 a second): at 60, 0.4167.
        float consoleFrames(const uint8_t *rdram)
        {
            uint32_t timer;
            std::memcpy(&timer, rdram + 0x625a84u, 4); // gp-0x6cec
            if (timer < 0x100000u || timer >= 0x1FFFFF0u)
                return 1.0f;
            float h;
            std::memcpy(&h, rdram + timer + 8u, 4);
            return h > 0.0f && h < 1.0f ? h / kConsoleStep : 1.0f;
        }
        // The whole console frames the game's frames have made up to this one (the frame timer's steps over 0.04 added
        // up, the fraction carried): at 60, 0 or 1 (five in twelve); a slow frame more. Counted once a frame, when the
        // timer's clock (+0x1c) moves: every site reads the same count for a frame, whether it runs before or after the
        // game sets the timer, so each counts each frame once. For the game's frame timers (shino_timers.cpp).
        int32_t consoleTicks(const uint8_t *rdram)
        {
            static uint32_t lastClock = ~0u;
            static float carried = 0.0f;
            static int32_t ticks = 1;
            uint32_t timer, clock;
            std::memcpy(&timer, rdram + 0x625a84u, 4);
            if (timer < 0x100000u || timer >= 0x1FFFFF0u)
                return 1;
            std::memcpy(&clock, rdram + timer + 0x1Cu, 4);
            if (clock != lastClock)
            {
                lastClock = clock;
                carried += std::min(consoleFrames(rdram), 4.0f);
                ticks = static_cast<int32_t>(carried + 1e-4f);
                carried = std::max(0.0f, carried - static_cast<float>(ticks));
            }
            return ticks;
        }

        bool gravityStep(uint8_t *rdram, R5900Context *ctx, int valueRegister, float factor, int objectRegister = 17)
        {
            const float h = ctx->f[20];
            if (!otherRate() || !(h > 0.0f) || std::fabs(h - kConsoleStep) < 1e-6f)
                return false;
            struct Shadow
            {
                uint32_t stored = 0;   // the velocity stored last (its bits)
                float v = 0.0f;        // the console's velocity, the step under way
                float into = 0.0f;     // time into that step
            };
            static std::unordered_map<uint32_t, Shadow> shadows;
            const uint32_t object = ctx->r[objectRegister].uw[0], at = (object + 0x314u) & 0x1FFFFFFu;
            uint32_t current;
            std::memcpy(&current, rdram + at, 4);
            Shadow &sh = shadows[object];
            if (sh.stored != current) // written by the game's other code (or the first time): the console's velocity now
            {
                std::memcpy(&sh.v, &current, 4);
                sh.into = 0.0f;
            }
            auto gravity = [&](float v) { return factor * (std::fabs(v) > 15.0f ? -450.0f : -100.0f + -0.4f * std::fabs(v)); };
            float left = h, moved = 0.0f;
            for (int guard = 0; left > 1e-7f && guard < 64; ++guard)
            {
                if (sh.into == 0.0f) // a console step begins: its velocity
                    sh.v = sh.v + gravity(sh.v) * kConsoleStep;
                const float dt = std::min(left, kConsoleStep - sh.into);
                moved += sh.v * dt;
                sh.into += dt;
                left -= dt;
                if (sh.into >= kConsoleStep - 1e-7f)
                    sh.into = 0.0f;
            }
            const float v = moved / h;
            ctx->f[valueRegister] = v;
            std::memcpy(rdram + at, &v, 4);
            sh.stored = ctx->fu[valueRegister];
            return true;
        }

        // The main camera: the first the scene made (gp-0x6d44, 0x10ab78), the one the player looks through; whether
        // its view was widened last (the widescreen's 4/3).
        uint32_t mainCamera(const uint8_t *rdram)
        {
            uint32_t camera;
            std::memcpy(&camera, rdram + 0x625a2cu, 4);
            return camera;
        }
        bool g_mainWidened = false;

        // The draw distance and the fog's (issue #79). The main view's far plane (+0x84) and its depth's mapping (+0x8c and
        // +0x90: z = the first / w + the second) are the longer ones only while the scene is drawn: the game's fog
        // transitions read them back and go on from them (0x154300), and a save state keeps the stage's own.
        constexpr float kAllOfTheStage = 10000.0f;
        struct DrawnFar
        {
            uint32_t view = 0; // 0: none
            float own[4] = {}, drawn[4] = {}; // +0x84-0x90
        } g_far;
        void drawFarther(uint8_t *rdram, uint32_t camera)
        {
            const float factor = camera::drawDistance();
            uint32_t view = 0, perspective = 0;
            std::memcpy(&view, rdram + ((camera + 0xf4u) & 0x1FFFFFFu), 4);
            if (factor <= 1.0f || !view || camera != mainCamera(rdram))
                return;
            uint8_t *at = rdram + ((view + 0x84u) & 0x1FFFFFFu);
            std::memcpy(&perspective, rdram + ((view + 0x14u) & 0x1FFFFFFu), 4);
            float near, now[4];
            std::memcpy(&near, at - 4, 4);
            std::memcpy(now, at, sizeof(now));
            if (perspective != 1u || !(near > 0.0f && now[0] > near) || (g_far.view == view && now[0] == g_far.drawn[0]))
                return;
            g_far.view = view;
            std::copy(now, now + 4, g_far.own);
            const float far = std::min(now[0] * factor, std::max(now[0], kAllOfTheStage));
            const float nearest = now[2] / near + now[3], farthest = now[2] / now[0] + now[3]; // their depths, kept
            now[2] = (nearest - farthest) / (1.0f / near - 1.0f / far);
            now[3] = farthest - now[2] / far;
            if (now[1] >= now[0]) // no fog there: none still (0x10afb8)
                now[1] = far;
            now[0] = far;
            std::copy(now, now + 4, g_far.drawn);
            std::memcpy(at, now, sizeof(now));
        }
        // A piece of the sky (the moon, ...): a square `inside` the far plane, its four corners (x y z w) at `corners` made as
        // much larger as it hangs farther, so that it looks the same.
        void skyPiece(uint8_t *rdram, uint32_t view, uint32_t corners, float inside)
        {
            if (!view || g_far.view != view || !(g_far.own[0] > inside))
                return;
            const float larger = (g_far.drawn[0] - inside) / (g_far.own[0] - inside);
            for (uint32_t i = 0; i < 4; ++i)
            {
                uint8_t *at = rdram + ((corners + i * 16u) & 0x1FFFFFFu);
                float xy[2];
                std::memcpy(xy, at, sizeof(xy));
                xy[0] *= larger, xy[1] *= larger;
                std::memcpy(at, xy, sizeof(xy));
            }
        }
        void drawnFarther(uint8_t *rdram)
        {
            if (!g_far.view)
                return;
            uint8_t *at = rdram + ((g_far.view + 0x84u) & 0x1FFFFFFu);
            float now[4];
            std::memcpy(now, at, sizeof(now));
            // Not where the game set its own since. The far plane alone tells: the sky's drawing (0x136240) sets its own and
            // then this one again, by the game's setter, whose mapping is rounded otherwise.
            if (now[0] == g_far.drawn[0])
            {
                if (now[1] != g_far.drawn[1])
                    g_far.own[1] = now[1];
                std::memcpy(at, g_far.own, sizeof(g_far.own));
            }
            g_far.view = 0;
        }
        constexpr uint32_t kAspectSetting = 0x64fec9; // the game's Aspect Ratio (Settings): 0 4:3, else 16:9

        constexpr float kPhysicsStep = 0.04f; // the console's frame, the physics world's step while the ninja's body is the physics'

        // At another rate, and the ninja (the characters' table's first, gp-0x6d38) a ragdoll (+0x58c at 1).
        bool physicsByConsoleSteps(const uint8_t *rdram)
        {
            if (!otherRate())
                return false;
            uint32_t table, ninja;
            std::memcpy(&table, rdram + 0x625a38u, 4);
            if (table < 0x100000u || table >= 0x1FFFF00u)
                return false;
            std::memcpy(&ninja, rdram + table + 0x24u, 4);
            if (ninja < 0x100000u || ninja >= 0x1FFF000u)
                return false;
            float weight;
            std::memcpy(&weight, rdram + ninja + 0x58cu, 4);
            return weight >= 1.0f;
        }

        // An object of the game's (0x193c00's) that holds a torch (told by its function table), on the lists of what hangs
        // from what: the object's (+0x20), then each one's (+0x14). A guard's torch hangs from the third.
        bool torchOn(const uint8_t *rdram, uint32_t list, int depth)
        {
            const auto word = [rdram](uint32_t a) {
                uint32_t v;
                std::memcpy(&v, rdram + (a & 0x1FFFFFCu), 4);
                return v;
            };
            uint32_t node = word(list + 4u); // a ring: the next one at +4, what it holds at +8
            for (int i = 0; i < 16 && node != list && node >= 0x100000u && node < 0x2000000u; ++i, node = word(node + 4u))
                if (const uint32_t thing = word(node + 8u); word(thing) == 0x619338u || (depth > 1 && torchOn(rdram, thing + 0x14u, depth - 1)))
                    return true;
            return false;
        }
        bool isTorch(const uint8_t *rdram, uint32_t object) { return torchOn(rdram, object + 0x20u, 3); }
        // How long a torch dropped by the dead stays, in the console's frames: the game's own, or what the player chose.
        constexpr int32_t kTorchStays = 300;
        int32_t torchStays()
        {
            switch (camera::torches())
            {
            case camera::Stay::Minute: return 60 * 25;
            case camera::Stay::Mission: return 0x3FFFFFFF;
            default: return kTorchStays;
            }
        }

        // The game's ray against the world (0x11f510(world gp-0x6d2c, from, to, kind)): its hit's address, or 0. Run on a
        // copy of the context, on the stack below its own, the EE clock untouched: nothing else runs meanwhile.
        constexpr uint32_t kRay = 0x11f510u, kHitBytes = 0x90u; // (a hit: its point +0, normal +0x10, share of the ray +0x78)
        uint32_t castRay(uint8_t *rdram, const R5900Context *ctx, Runtime *rt, uint32_t from, const float to[4])
        {
            bool overridden = false;
            const RecompiledFunction ray = rt->functions.callTarget(kRay, overridden);
            if (!ray || overridden)
                return 0;
            R5900Context c = *ctx;
            const uint32_t stack = ((ctx->r[29].uw[0] & ~0xFu) - 0x100u), end = 0x1389a8u;
            std::memcpy(rdram + (stack & 0x1FFFFFFu), to, 16);
            c.r[29].ud[0] = stack, c.r[31].ud[0] = end;
            std::memcpy(&c.r[4].uw[0], rdram + ((ctx->r[28].uw[0] - 0x6d2cu) & 0x1FFFFFFu), 4);
            c.r[4].uw[1] = 0u;
            c.r[5].ud[0] = from, c.r[6].ud[0] = stack, c.r[7].ud[0] = 0x1000000u;
            c.cycleLimit = ~0ull;
            c.pc = kRay;
            ray(rdram, &c, rt);
            return c.pc == end && !c.leaving ? c.r[2].uw[0] : 0u;
        }
        // The camera's ray went through a crack in a wall (issue #24): the ray from the point it looks at (+0x40 of its
        // view) to the eye (sp+0x5d0) hit nothing, and one 0.04 of its length to each side, or 0.08, or above and below,
        // does, about as far away. The castle's stone walls have such cracks, up to 0.7 of a unit wide, where two of their
        // pieces meet: the eye went into the wall and stayed there, on the console too. The nearer of the two hits, its
        // point put on the camera's ray; 0 when there is none.
        uint32_t crackInWall(uint8_t *rdram, const R5900Context *ctx, Runtime *rt)
        {
            static const bool off = [] { const char *e = std::getenv("SHINO_CAMERA_CRACKS"); return e && *e == '0'; }();
            if (off)
                return 0;
            uint32_t view;
            std::memcpy(&view, rdram + ((ctx->r[20].uw[0] + 0xcu) & 0x1FFFFFFu), 4);
            float at[4], eye[4];
            std::memcpy(at, rdram + ((view + 0x40u) & 0x1FFFFFFu), 16);
            std::memcpy(eye, rdram + ((ctx->r[29].uw[0] + 0x5d0u) & 0x1FFFFFFu), 16);
            const float way[3] = {eye[0] - at[0], eye[1] - at[1], eye[2] - at[2]};
            const float flat = std::sqrt(way[0] * way[0] + way[2] * way[2]), length = std::sqrt(flat * flat + way[1] * way[1]);
            if (!(flat > 0.1f) || !(length < 1000.0f))
                return 0;
            const float side[3] = {way[2] / flat * length, 0.0f, -way[0] / flat * length};
            const float up[3] = {-way[0] * way[1] / flat, flat, -way[2] * way[1] / flat};
            for (const auto &[to, apart] : {std::pair{side, 0.04f}, std::pair{side, 0.08f}, std::pair{up, 0.04f}})
            {
                uint8_t hits[2][kHitBytes];
                float share[2];
                uint32_t found = 0;
                int n = 0;
                for (; n < 2; ++n)
                {
                    const float sign = n ? -apart : apart;
                    const float aim[4] = {eye[0] + sign * to[0], eye[1] + sign * to[1], eye[2] + sign * to[2], eye[3]};
                    found = castRay(rdram, ctx, rt, view + 0x40u, aim);
                    if (!found)
                        break;
                    std::memcpy(hits[n], rdram + (found & 0x1FFFFFFu), kHitBytes);
                    std::memcpy(&share[n], hits[n] + 0x78, 4);
                }
                if (n < 2 || !(std::fabs(share[0] - share[1]) < 0.25f)) // (a wall seen at a slant: one side's hit is further)
                    continue;
                const int nearer = share[1] < share[0];
                const float point[3] = {at[0] + way[0] * share[nearer], at[1] + way[1] * share[nearer], at[2] + way[2] * share[nearer]};
                std::memcpy(hits[nearer], point, sizeof(point));
                std::memcpy(rdram + (found & 0x1FFFFFFu), hits[nearer], kHitBytes);
                if (static const bool trace = std::getenv("SHINO_TRACE_CAMERA") != nullptr; trace)
                    std::printf("[camera] %llu a crack in a wall at %.2f %.2f %.2f\n",
                                static_cast<unsigned long long>(bozo::port::vblankCount(rt)), point[0], point[1], point[2]);
                return found;
            }
            return 0;
        }

        // The camera kept off the wall its ray hit (the hit copied to the mode's +0x140, +0x124 pointing at it): the game
        // sweeps a ball of 1.25 along the ray, which leaves the eye 1.24 from the wall; for a frame now and then, seen at a
        // slant, the ball misses and the eye is left nearly on the stone (0.3 of a unit and less), and on a very wide picture
        // the wall beside it was cut open (issue #24, by the castle's stairs). Drawn towards the point it looks at then.
        void keepOffWall(uint8_t *rdram, uint32_t mode)
        {
            static const bool unkept = [] { const char *e = std::getenv("SHINO_CAMERA_CRACKS"); return e && *e == '0'; }();
            if (unkept)
                return;
            constexpr float kOff = 1.24f;
            uint32_t view, wall;
            std::memcpy(&view, rdram + ((mode + 0xcu) & 0x1FFFFFFu), 4);
            std::memcpy(&wall, rdram + ((mode + 0x124u) & 0x1FFFFFFu), 4);
            if (wall != mode + 0x140u)
                return;
            float row[8], hit[8]; // the eye, the point it looks at; the hit's point and the wall's normal
            std::memcpy(row, rdram + ((view + 0x30u) & 0x1FFFFFFu), sizeof(row));
            std::memcpy(hit, rdram + (wall & 0x1FFFFFFu), sizeof(hit));
            const auto off = [&](const float *p) { return (p[0] - hit[0]) * hit[4] + (p[1] - hit[1]) * hit[5] + (p[2] - hit[2]) * hit[6]; };
            const float eye = off(row), at = off(row + 4);
            if (!(eye < kOff - 0.01f) || !(at > kOff))
                return;
            const float share = (kOff - eye) / (at - eye);
            for (int i = 0; i < 3; ++i)
                row[i] += (row[i + 4] - row[i]) * share;
            std::memcpy(rdram + ((view + 0x30u) & 0x1FFFFFFu), row, 12);
        }

        // A font's height on the screen (0x18c970), asked twice for each character of a text laid out (0x18b040): the game
        // pushes an identity matrix on its 2D stack, works the whole 2D transform out again for it (0x4c1730: matrix
        // products and an inverse) and pops it. A hint box, laid out every frame, took a fifth of the frame so (issue #62).
        // What the height comes from (the font's size, the 2D camera) hardly ever changes: with all of it as it was, the
        // height found then, the three matrices the work leaves written as it left them. The game skips the work by its
        // own branch for no font (0x18c994). SHINO_FONT_HEIGHT=0: always worked out; 2: worked out and compared.
        struct FontHeight
        {
            static constexpr uint32_t kWords = 58;
            std::array<uint32_t, kWords> from{};
            std::array<uint8_t, 0xc0> left{}; // 0x67aad0 to 0x67ab90
            uint32_t height = 0;
            bool known = false;
        };
        std::array<FontHeight, 8> g_fontHeights;
        uint32_t g_fontHeightNext = 0;
        const FontHeight *g_fontHeight = nullptr; // the one to give
        uint64_t g_fontHeightsSame = 0, g_fontHeightsOther = 0;
        int fontHeightMode()
        {
            static const int mode = [] { const char *e = std::getenv("SHINO_FONT_HEIGHT"); return e ? std::atoi(e) : 1; }();
            return mode;
        }
        bool fontHeightFrom(const uint8_t *rdram, const R5900Context *ctx, std::array<uint32_t, FontHeight::kWords> &from)
        {
            const auto at = [&](uint32_t address) { return rdram + (address & 0x1FFFFFFu); };
            const auto word = [&](uint32_t address) { uint32_t v; std::memcpy(&v, at(address), 4); return v; };
            const uint32_t font = word(ctx->r[16].uw[0]), camera = word(0x67abc4u);
            if (!font || !camera)
                return false;
            const uint32_t frame = word(camera + 4u), stack = word(0x67aab0u);
            if (!frame || stack > 31u || (*at(word(frame + 0xa0u) + 3u) & 1u)) // (the frame's matrix to be worked out again)
                return false;
            from[0] = word(font + 4u);
            from[1] = word(camera + 0x14u);
            from[2] = word(0x67ab98u);
            std::memcpy(&from[3], at(0x67aab4u), 16); // the window's size and place
            std::memcpy(&from[7], at(word(0x67aa30u + stack * 4u)), 64); // the identity, its flags its parent's too
            std::memcpy(&from[23], at(0x67a9f0u), 64);
            std::memcpy(&from[39], at(frame + 0x50u), 64);
            for (const int matrix : {7, 23, 39}) // (their fourth column isn't used: a product leaves there what VU0's registers held)
                from[matrix + 7] = from[matrix + 11] = from[matrix + 15] = 0;
            from[55] = word(0x672df0u + word(ctx->r[28].uw[0] - 0x68d8u) + 4u); // the matrices' rules
            from[56] = font;
            from[57] = frame;
            return true;
        }
        bool fontHeightKnown(const uint8_t *rdram, R5900Context *ctx) // 0x18c990: lw a0,0(s0)
        {
            g_fontHeight = nullptr;
            std::array<uint32_t, FontHeight::kWords> from;
            if (fontHeightMode() == 0 || !fontHeightFrom(rdram, ctx, from))
                return false;
            for (const FontHeight &h : g_fontHeights)
                if (h.known && h.from == from)
                    g_fontHeight = &h;
            if (!g_fontHeight || fontHeightMode() == 2)
                return false;
            ctx->r[4].ud[0] = 0; // as with no font
            return true;
        }
        bool fontHeightGiven(uint8_t *rdram, R5900Context *ctx) // 0x18c9ac: mtc1 zero,f20
        {
            if (!g_fontHeight)
                return false;
            std::memcpy(rdram + 0x67aad0u, g_fontHeight->left.data(), g_fontHeight->left.size());
            ctx->f[20] = std::bit_cast<float>(g_fontHeight->height);
            g_fontHeight = nullptr;
            return true;
        }
        void fontHeightFound(const uint8_t *rdram, const R5900Context *ctx) // 0x18c9a8: mov.s f20,f0
        {
            if (fontHeightMode() == 0)
                return;
            const uint32_t height = std::bit_cast<uint32_t>(ctx->f[0]);
            if (g_fontHeight)
            {
                bool same = g_fontHeight->height == height;
                for (uint32_t k = 0; k < 48; ++k) // (the fourth columns aside)
                    same = same && ((k & 15u) == 7u || (k & 15u) == 11u || (k & 15u) == 15u || std::memcmp(rdram + 0x67aad0u + k * 4u, &g_fontHeight->left[k * 4u], 4) == 0);
                ++(same ? g_fontHeightsSame : g_fontHeightsOther);
                if (((g_fontHeightsSame + g_fontHeightsOther) & 0x3FFFu) == 0 || !same)
                    std::printf("[font] heights the same %llu, not %llu\n", static_cast<unsigned long long>(g_fontHeightsSame), static_cast<unsigned long long>(g_fontHeightsOther));
                g_fontHeight = nullptr;
                return;
            }
            FontHeight h;
            if (!fontHeightFrom(rdram, ctx, h.from))
                return;
            std::memcpy(h.left.data(), rdram + 0x67aad0u, h.left.size());
            h.height = height;
            h.known = true;
            g_fontHeights[g_fontHeightNext++ % g_fontHeights.size()] = h;
        }

        bool nativeInstruction(uint8_t *rdram, R5900Context *ctx, Runtime *rt, uint32_t pc)
        {
            switch (pc)
            {
            case 0x0018c990u: // native site: lw a0,0(s0): a font's height known (fontHeightKnown)
                return fontHeightKnown(rdram, ctx);
            case 0x0018c9acu: // native site: mtc1 zero,f20: and given
                return fontHeightGiven(rdram, ctx);
            case 0x0018c9a8u: // native site: mov.s f20,f0: a font's height worked out
                fontHeightFound(rdram, ctx);
                return false;
            case 0x00138f88u: // native site: lwc1 f26,0x18(sp): the camera out of the walls (0x1388e0's end)
                keepOffWall(rdram, ctx->r[20].uw[0]);
                return false;
            case 0x001389a8u: // native site: move s0,v0: what the ray from the ninja to the camera hit (0x1388e0)
                if (ctx->r[2].uw[0] == 0u)
                    if (const uint32_t hit = crackInWall(rdram, ctx, rt))
                        ctx->r[2].ud[0] = hit;
                return false;
            // 0x110140's gravity steps (gravityStep): the stores of the new vertical velocity
            case 0x0011032cu: // native site: swc1 f0,0x314(s1): the jump's gravity
            case 0x0011095cu: // native site: swc1 f0,0x314(s1): the jump's gravity
                return gravityStep(rdram, ctx, 0, 1.0f);
            case 0x001105b0u: // native site: swc1 f0,0x314(s1): gliding (a fifth)
                return gravityStep(rdram, ctx, 0, 0.2f);
            case 0x001104fcu: // native site: swc1 f1,0x314(s1): gliding up (a fifth), stopped at 0
                return gravityStep(rdram, ctx, 1, 0.2f);
            case 0x003a2640u: // native site: swc1 f0,0x314(s0): the other characters' gravity (0x3a25a0, its law 0x10d970)
                return gravityStep(rdram, ctx, 0, 1.0f, 16);
            // A mist puff's frame (0x343880, the puff at a1): its age +1 and its size +0.7 a frame, respawned past 40
            // (0x3436e0), faded in and out over its age (0x343900). At 25 a second a puff lives 1.6 s; at 60 it would
            // live 0.67 s and grow 2.4 times as fast: both steps scaled to the frame's time.
            // The game's frame timers (a field counted up or down by 1 a frame, against a limit in frames: written for 25
            // a second): found by playing at 60 with every +1 / -1 field update counted (the ones that run every frame),
            // read one by one (docs/RECOMP_NOTES.md, "Frame timers at 60"). At another rate they move by the console
            // frames the game's frames made up (consoleTicks: 0 or 1 at 60), so each keeps the console's time.
            case 0x00108a88u: // native site: addiu v0,v0,1: a button combination held (91 frames)
            case 0x001221e0u: // native site: addiu v1,v1,1: frames with no button held (the pad's idle count)
            case 0x00167570u: // native site: addiu v0,v0,1: a character state's frames (900: it ends)
            case 0x00168164u: // native site: addiu v0,v0,1: a character state's frames (its data's seconds x 25)
            case 0x00168b80u: // native site: addiu v0,v0,1: a character's frames up to 4
            case 0x0016cc44u: // native site: addiu v1,v1,1: a character state's frames (10)
            case 0x0016d684u: // native site: addiu v0,v0,-1: a patrol route's wait at a point
            case 0x0016d89cu: // native site: addiu v0,v0,-1: a character's countdown (+0xcec)
            case 0x0016f02cu: // native site: addiu v1,v1,1: a character's frames (+0xd70, 31)
            case 0x0016f428u: // native site: addiu v0,v0,-1: a character's countdown (+0xd84)
            case 0x0016f584u: // native site: addiu v1,v1,-1: a character's countdown (+0xda0)
            case 0x0016fa34u: // native site: addiu v0,v0,1: a character's frames (+0xd94, 61)
            case 0x00173b08u: // native site: addiu v0,v0,1: a character's frames (+0xbe0, every 30)
            case 0x00173ed4u: // native site: addiu v1,v1,1: a character's frames (+0xbe6, 3 and 7)
            case 0x0024eb38u: // native site: addiu v0,v0,1: the Hideout's frames against a limit (+0xa4 / +0xa8)
            case 0x00152230u: // native site: addiu v1,v1,1: a pad recorder's repeat count (+0x144; see 0x152220)
            case 0x0034e1a4u: // native site: addiu v0,v0,1: an enemy's frames (+0xd18, 120)
            case 0x00351198u: // native site: addiu v0,v0,1: an enemy's frames (+0xd18, 130)
            case 0x00354bf0u: // native site: addiu v0,v0,-1: an enemy's countdown (+0xce8)
            case 0x0035f65cu: // native site: addiu v0,v0,1: an enemy's frames (+0x134, 15)
            case 0x0035f6f0u: // native site: addiu v0,v0,1: an enemy's frames (+0x134, 30)
            case 0x00374b98u: // native site: addiu v1,v1,-1: a countdown (+8, kept at 0)
            case 0x0037cd30u: // native site: addiu v1,v1,-1: an enemy action's countdown (+4)
            case 0x0037ce20u: // native site: addiu v0,v0,-1: an enemy action's countdown (+4)
            case 0x0037d524u: // native site: addiu v1,v1,-1: an enemy action's countdown (+0xc)
            case 0x0037d5e0u: // native site: addiu v1,v1,-1: an enemy action's countdown (+0xc)
            case 0x0037d618u: // native site: addiu v0,v0,-1: an enemy action's countdown (+0xc)
            case 0x0037d748u: // native site: addiu v1,v1,-1: an enemy action's countdown (+4)
            case 0x0037da20u: // native site: addiu v0,v0,-1: an enemy action's countdown (+4)
            case 0x0037e684u: // native site: addiu v0,v0,-1: an enemy action's countdown (+0xc)
            case 0x00390b00u: // native site: addiu v0,v0,1: a character state's frames (+0xcc8, 300)
            case 0x003923c8u: // native site: addiu v0,v0,1: a phase's frames (+0x7c, 51)
            case 0x003c0f74u: // native site: addiu v1,v1,1: a cycle's frames (+0x90, every 18)
            case 0x003c3980u: // native site: addiu v0,v0,1: a phase's frames (+0x80, 61)
            case 0x003ec278u: // native site: addiu v1,v1,1: a phase's frames (+0x20, 11)
            case 0x003edba8u: // native site: addiu v0,v0,1: a boss effect's age (+0xe0; its moves by time below)
            case 0x003edf30u: // native site: addiu v1,v1,-1: that effect's slot's countdown (+0x40)
            case 0x004125f0u: // native site: addiu v1,v1,1: Kabuto's fight's effect's frames (+8, 12 a cycle; its steps below)
            case 0x003f8760u: // native site: addiu v0,v0,1: the castle effect's frames (+0x3c)
            case 0x003f8784u: // native site: addiu v0,v0,1: the castle effect's frames (+0x40)
            case 0x003e41d8u: // native site: addiu v1,v1,-5: a 2D sprite part's delay (+6, by 5 a frame)
            {
                if (!otherRate())
                    return false;
                struct Timer
                {
                    uint32_t pc;
                    uint8_t reg;
                    int8_t step;
                };
                static constexpr Timer kTimers[] = {
            {0x00108a88u, 2, 1},
            {0x001221e0u, 3, 1},
            {0x00167570u, 2, 1},
            {0x00168164u, 2, 1},
            {0x00168b80u, 2, 1},
            {0x0016cc44u, 3, 1},
            {0x0016d684u, 2, -1},
            {0x0016d89cu, 2, -1},
            {0x0016f02cu, 3, 1},
            {0x0016f428u, 2, -1},
            {0x0016f584u, 3, -1},
            {0x0016fa34u, 2, 1},
            {0x00173b08u, 2, 1},
            {0x00173ed4u, 3, 1},
            {0x0024eb38u, 2, 1},
            {0x00152230u, 3, 1},
            {0x0034e1a4u, 2, 1},
            {0x00351198u, 2, 1},
            {0x00354bf0u, 2, -1},
            {0x0035f65cu, 2, 1},
            {0x0035f6f0u, 2, 1},
            {0x00374b98u, 3, -1},
            {0x0037cd30u, 3, -1},
            {0x0037ce20u, 2, -1},
            {0x0037d524u, 3, -1},
            {0x0037d5e0u, 3, -1},
            {0x0037d618u, 2, -1},
            {0x0037d748u, 3, -1},
            {0x0037da20u, 2, -1},
            {0x0037e684u, 2, -1},
            {0x00390b00u, 2, 1},
            {0x003923c8u, 2, 1},
            {0x003c0f74u, 3, 1},
            {0x003c3980u, 2, 1},
            {0x003ec278u, 3, 1},
            {0x003edba8u, 2, 1},
            {0x003edf30u, 3, -1},
            {0x004125f0u, 3, 1},
            {0x003f8760u, 2, 1},
            {0x003f8784u, 2, 1},
            {0x003e41d8u, 3, -5}};
                for (const Timer &t : kTimers)
                    if (t.pc == pc)
                    {
                        ctx->r[t.reg].sd[0] = static_cast<int32_t>(ctx->r[t.reg].uw[0] + static_cast<uint32_t>(t.step * consoleTicks(rdram)));
                        return true;
                    }
                return false;
            }
            // Effects stepped a frame, at the console's rate (shino_timers: their counters above). The chieftain's fight's
            // debris (0x155ab0: five emitters of 8 + 16 + 3 pieces, 0x1560a0 / 0x1561f0 / 0x156390 each): a piece waits
            // its delay (+0x48, -1 a frame), then moves a frame (position + velocity, velocity + acceleration, alpha
            // -0.1) whenever the count goes below 0 (the first two set it to 0 again each move, the third leaves it
            // below). By console frames: on a frame with none the count stays, or 0 when below (no move: the next
            // console frame takes it below again). The emitter's age (+0x44, +1.0 a frame: its pieces change at 41 and
            // 44, it ends past 74) by console frames too.
            case 0x001560c0u: // native site: addiu v0,v0,-1: a debris piece's count (+0x48)
            case 0x00156210u: // native site: addiu v0,v0,-1: a debris piece's count (+0x48)
            case 0x001563bcu: // native site: addiu v0,v0,-1: a debris piece's count (+0x48)
            {
                if (!otherRate())
                    return false;
                const int32_t old = static_cast<int32_t>(ctx->r[2].uw[0]), ticks = consoleTicks(rdram);
                ctx->r[2].sd[0] = ticks ? old - ticks : (old < 0 ? 0 : old);
                return true;
            }
            case 0x00155ba8u: // native site: add.s f1,f2,f1: the debris emitter's age + 1.0
                if (!otherRate())
                    return false;
                ctx->f[1] = ctx->f[2] + ctx->f[1] * static_cast<float>(consoleTicks(rdram));
                return true;
            // Kabuto's fight's effect (0x4125e0, four parts): each frame two sizes -0.1, one value +0.01, four halfword
            // angles by their rates, for 12 frames, then new ones at random. Every step by console frames (0 or 1 at
            // 60): it moves on the console's frames.
            case 0x00412664u: // native site: add.s f1,f1,f2: +0xc by -0.1
            case 0x00412670u: // native site: add.s f1,f1,f2: +0x10 by -0.1
                if (!otherRate())
                    return false;
                ctx->f[1] = ctx->f[1] + ctx->f[2] * static_cast<float>(consoleTicks(rdram));
                return true;
            case 0x0041268cu: // native site: add.s f0,f1,f0: +4 by 0.01
                if (!otherRate())
                    return false;
                ctx->f[0] = ctx->f[1] + ctx->f[0] * static_cast<float>(consoleTicks(rdram));
                return true;
            case 0x00412680u: // native site: addu v1,a0,v1: angle +0x2e by +0x30
            case 0x0041269cu: // native site: addu v1,a0,v1: angle +0x22 by +0x28
            case 0x004126acu: // native site: addu v1,a0,v1: angle +0x24 by +0x2a
            case 0x004126bcu: // native site: addu v1,a0,v1: angle +0x26 by +0x2c
                if (!otherRate())
                    return false;
                ctx->r[3].sd[0] = static_cast<int32_t>(ctx->r[4].uw[0] + ctx->r[3].uw[0] * static_cast<uint32_t>(consoleTicks(rdram)));
                return true;
            // A boss effect (0x3edb80, slots of the effect 0x3edef0 updates): moved toward its target by its speed
            // (+0xc) a frame, and down 20 a frame where there is no ground under it. By the frame's time in console
            // frames (smooth at 60; its age and its slot's countdown are console frames above).
            case 0x003edcccu: // native site: lwc1 f12,0xc(s0): its speed, as a step
            {
                if (!otherRate())
                    return false;
                float speed;
                std::memcpy(&speed, rdram + ((ctx->r[16].uw[0] + 0xCu) & 0x1FFFFFFu), 4);
                ctx->f[12] = speed * consoleFrames(rdram);
                return true;
            }
            case 0x003edd9cu: // native site: sub.s f0,f1,f0: its height - 20 (falling)
                if (!otherRate())
                    return false;
                ctx->f[0] = ctx->f[1] - ctx->f[0] * consoleFrames(rdram);
                return true;
            // The movie player (0x327130): it asks for PAL's fields (sceGsResetGraph, video mode 3) and times its pictures
            // and sound by them; the vblank handler leaves them PAL while it runs (at 60, NTSC's otherwise).
            case 0x0032713cu: // native site: move s0,a0: the movie player starts
                g_moviePlaying = true;
                return false;
            case 0x003272bcu: // native site: ld ra,0x10(sp): the movie player returns
                g_moviePlaying = false;
                return false;
            case 0x002a0f00u: // native site: lw a0,0x18(a0): the pause list's buttons pressed (the port's pages, shino_menu.cpp)
                return menu::pauseInput(rdram, ctx);
            case 0x0041119cu: // native site: lw v1,0x18(v1): the title's buttons pressed (Cross, Triangle or Start)
            case 0x004112c4u: // native site: lw v1,0x1c(v1): the title menu's Up (the port's pages, shino_menu.cpp)
            case 0x004112dcu: // native site: lw v1,0x1c(v1): the title menu's Down
            case 0x004112f4u: // native site: lw v1,0x18(v1): the title menu's Cross
            case 0x0041130cu: // native site: lw v1,0x18(v1): the title menu's Triangle
                return menu::titleInput(rdram, ctx, pc);
            // The items lost (shino_garden.h): how many the barbarians take (0x283230), and the share a failed mission takes (0x283720)
            case 0x00283260u: // native site: move s1,a1: the items to take
                ctx->r[17].sd[0] = static_cast<int32_t>(garden::itemsStolen(ctx->r[5].uw[0]));
                return true;
            case 0x00283868u: // native site: lwc1 f1,0x70(v1): the percentage, by the difficulty
            {
                float percent;
                std::memcpy(&percent, rdram + ((ctx->r[3].uw[0] + 0x70u) & 0x1FFFFFFu), 4);
                ctx->f[1] = garden::carriedLost(percent);
                return true;
            }
            case 0x003438a8u: // native site: nop: the puff's age step (f1, 1) and growth (f2, 0.7) are set
                if (!otherRate())
                    return false;
                ctx->f[1] *= consoleFrames(rdram);
                ctx->f[2] *= consoleFrames(rdram);
                return true;
            // The camera's easing, shared by its modes: each frame the look-at point (0x136690) and the eye (0x1367c0)
            // move towards where the mode wants them by a step (the caller's speed, 60 x the frame's time, by a factor)
            // and a share of the rest of the way, 0.12 and 0.1 a frame. The share is per frame: at 60 the camera
            // closed in 2.4 times as fast and trailed the running ninja closer. Its share over k console frames
            // instead, 1 - (1 - share)^k.
            // A character's height onto a step (0x10ec80): each frame it moves towards the ground below by a quarter of
            // what is left (+0x144 the height a frame before), at least 1 unit, and snaps within 1 unit. At 60 a step
            // up or down took 2.4 times less time: the share made 1 - 0.75^k, the least step and the snap k (k the
            // frame's time in console frames; only at another rate).
            case 0x0010fc80u: // native site: mtc1 v1,f3: the snap distance and the least step up (1)
            case 0x0010fcd8u: // native site: mtc1 v1,f0: the least step down (-1)
                if (!otherRate())
                    return false;
                ctx->f[pc == 0x0010fc80u ? 3 : 0] = (pc == 0x0010fc80u ? 1.0f : -1.0f) * consoleFrames(rdram);
                return true;
            case 0x0010fc9cu: // native site: mtc1 v1,f1: the share (0.25)
                if (!otherRate())
                    return false;
                ctx->f[1] = 1.0f - std::pow(0.75f, consoleFrames(rdram));
                return true;
            // A HUD element of six items (0x389400, a method of the class at 0x61daa0; seen through the story's states):
            // each item's phase (+0x9c) by its rate (+0xa0) a frame, wrapped at 2 (a brightness pulse, 0x389da0), its
            // delay (+0xa8, frames) by -1 then its alpha (+0xa4) by 0.15 a frame to 0 or 1, and the whole by 0.15 a frame
            // in or out (+0x270). The phase and the fades by the frame's time in console frames, the delays by console
            // frames.
            case 0x00389808u: // native site: add.s f0,f0,f5: the phase + its rate
                if (!otherRate())
                    return false;
                ctx->f[0] = ctx->f[0] + ctx->f[5] * consoleFrames(rdram);
                return true;
            case 0x00389858u: // native site: sub.s f0,f0,f3: the delay - 1 (before fading out)
            case 0x003898a8u: // native site: sub.s f0,f0,f3: the delay - 1 (before fading in)
                if (!otherRate())
                    return false;
                ctx->f[0] = ctx->f[0] - ctx->f[3] * static_cast<float>(consoleTicks(rdram));
                return true;
            case 0x00389884u: // native site: sub.s f0,f0,f1: the item's alpha - 0.15
                if (!otherRate())
                    return false;
                ctx->f[0] = ctx->f[0] - ctx->f[1] * consoleFrames(rdram);
                return true;
            case 0x003898d4u: // native site: add.s f0,f0,f1: the item's alpha + 0.15
            case 0x003898f4u: // native site: add.s f0,f0,f1: the item's alpha + 0.15
                if (!otherRate())
                    return false;
                ctx->f[0] = ctx->f[0] + ctx->f[1] * consoleFrames(rdram);
                return true;
            case 0x00389a84u: // native site: sub.s f1,f2,f1: the whole's fade - 0.15
                if (!otherRate())
                    return false;
                ctx->f[1] = ctx->f[2] - ctx->f[1] * consoleFrames(rdram);
                return true;
            case 0x00389accu: // native site: add.s f1,f2,f1: the whole's fade + 0.15
                if (!otherRate())
                    return false;
                ctx->f[1] = ctx->f[2] + ctx->f[1] * consoleFrames(rdram);
                return true;
            // Two envelopes (+0x44, +0x48: counted down by 1.0 a frame, shaped over the last 4; 0x356df0 and its twin
            // 0x357340, seen in the story's states and a Mosu encounter), and a screen's fade in (+0x9178 of 0x3847d0's
            // object, by 85 a frame to 255).
            case 0x00356e94u: // native site: sub.s f0,f1,f0: +0x44 - 1
            case 0x00356f38u: // native site: sub.s f0,f1,f0: +0x48 - 1
            case 0x003573e4u: // native site: sub.s f0,f1,f0: +0x44 - 1
            case 0x00357488u: // native site: sub.s f0,f1,f0: +0x48 - 1
                if (!otherRate())
                    return false;
                ctx->f[0] = ctx->f[1] - ctx->f[0] * consoleFrames(rdram);
                return true;
            case 0x00384858u: // native site: add.s f1,f2,f1: the fade + 85
                if (!otherRate())
                    return false;
                ctx->f[1] = ctx->f[2] + ctx->f[1] * consoleFrames(rdram);
                return true;
            // The pad's repeat (0x319d60(a0 the repeat: +0 the delay, 8, +4 the period, 2, +0xc the direction held, +0x10
            // its frames), a1 the buttons held; the global one at gp-0x6c9c's +0x1c, the menus' cursors): while the same
            // direction is held its frames count +1 a frame, it repeats at the delay and then every period. The count's
            // addiu is in a branch's delay slot: here, on a frame that makes up no console frame, the count is lowered by
            // one first (when below the delay, the only case that counts), so the game's +1 leaves it where it was.
            case 0x00319ddcu: // native site: lw v1,0x10(a0): the frames held
            {
                if (!otherRate() || consoleTicks(rdram) != 0)
                    return false;
                const uint32_t a = ctx->r[4].uw[0];
                if (a >= 0x100000u && a < 0x1FFFFE0u)
                {
                    int32_t count, delay;
                    std::memcpy(&count, rdram + a + 0x10u, 4);
                    std::memcpy(&delay, rdram + a, 4);
                    if (count < delay)
                    {
                        --count;
                        std::memcpy(rdram + a + 0x10u, &count, 4);
                    }
                }
                return false;
            }
            // A timed move (0x3fab10(a0 the thing, a1 the move)): for a count of frames (+0x20 of the move, -1 a frame) the
            // thing's +0 and +0x10 by the move's +0 and +0x10 (sceVu0AddVector). The count by console frames, the moves
            // by the frame's time (after both adds, + the move x (k - 1)).
            case 0x003fab28u: // native site: addiu v0,v0,-1: the count
                if (!otherRate())
                    return false;
                ctx->r[2].sd[0] = static_cast<int32_t>(ctx->r[2].uw[0] - static_cast<uint32_t>(consoleTicks(rdram)));
                return true;
            case 0x003fab60u: // native site: move v0,zero: after both adds, + the move x (k - 1)
            {
                if (!otherRate())
                    return false;
                const uint32_t p = ctx->r[17].uw[0], m = ctx->r[16].uw[0];
                if (p >= 0x100000u && p < 0x1FFFFE0u && m >= 0x100000u && m < 0x1FFFFE0u)
                {
                    const float k = consoleFrames(rdram) - 1.0f;
                    for (uint32_t i = 0; i < 0x20u; i += 4)
                    {
                        float x, v;
                        std::memcpy(&x, rdram + p + i, 4);
                        std::memcpy(&v, rdram + m + i, 4);
                        x += v * k;
                        std::memcpy(rdram + p + i, &x, 4);
                    }
                }
                return false;
            }
            // Steps by a rate field, a frame (build/scratch/ratescan.py, docs/RECOMP_NOTES.md "Steps by a rate"): by the
            // frame's time in console frames at another rate.
            // Two fades (0x293490: +0x54 and +0x58 by +0x5c / +0x60, 0.2 up or 0.3 down a frame between 0 and 1, a
            // sound as each starts).
            case 0x002935fcu: // native site: add.s f0,f0,f1: +0x54 + its rate
            case 0x0029360cu: // native site: add.s f0,f0,f1: +0x58 + its rate
                if (!otherRate())
                    return false;
                ctx->f[0] = ctx->f[0] + ctx->f[1] * consoleFrames(rdram);
                return true;
            // A flame's flicker (0x1d6780 from the flame 0x1d79d0: its sizes and alpha by |sin| of two phases, each
            // + a random rate a frame, wrapped at pi), the same in 0x3468a0, and Kabuto's fight's pieces' wobble
            // (0x163730); the flame's fade in (0x1d79d0: +0x24c by 1 / its data's frames up to 1).
            case 0x001d6948u: // native site: add.s f1,f1,f2: the flame's phase +4 + its rate
            case 0x001d69fcu: // native site: add.s f1,f1,f2: the flame's phase +0xc + its rate
            case 0x00346ac0u: // native site: add.s f1,f1,f2: a phase +0x2c + its rate
            case 0x00346ae8u: // native site: add.s f1,f1,f2: a phase +0x34 + its rate
            case 0x001638c0u: // native site: add.s f1,f1,f2: a piece's phase +0x64 + its rate
            case 0x001639b4u: // native site: add.s f1,f1,f2: a piece's phase +0x5c + its rate
            case 0x001d7a58u: // native site: add.s f1,f1,f2: the flame's fade in
                if (!otherRate())
                    return false;
                ctx->f[1] = ctx->f[1] + ctx->f[2] * consoleFrames(rdram);
                return true;
            // The flame's fade out, and a character's animation blend (0x115f10: the old pose's weight +0x58c from 1 by
            // +0x590 a frame, 1/16 unless given, to 0; 0x1811f0 blends the two poses by it).
            case 0x001d7a10u: // native site: sub.s f1,f1,f2: the flame's fade out
            case 0x00115f98u: // native site: sub.s f1,f1,f2: the old pose's weight - its rate
                if (!otherRate())
                    return false;
                ctx->f[1] = ctx->f[1] - ctx->f[2] * consoleFrames(rdram);
                return true;
            // A particle (0x1d8b80, from 0x1d8ca0): a delay (+0x38) by -1 a frame, then a frame's move: the position by
            // its velocity (sceVu0AddVector), +0x10 / +0x14 by +0x30 / +0x34, the velocity's y (+0x24) by -0.01, its
            // age (+0x3c) by 1.0, its alpha (+0x18) from a table by the age, gone past 17.
            case 0x001d8ba4u: // native site: addiu v1,v0,-1: the delay
                if (!otherRate())
                    return false;
                ctx->r[3].sd[0] = static_cast<int32_t>(ctx->r[2].uw[0] - static_cast<uint32_t>(consoleTicks(rdram)));
                return true;
            case 0x001d8bfcu: // native site: lwc1 f4,0x30(s0): after the move, the position + velocity x (k - 1)
            {
                if (!otherRate())
                    return false;
                const uint32_t p = ctx->r[16].uw[0];
                if (p >= 0x100000u && p < 0x1FFFF00u)
                {
                    const float k = consoleFrames(rdram) - 1.0f;
                    for (uint32_t i = 0; i < 16; i += 4)
                    {
                        float x, v;
                        std::memcpy(&x, rdram + p + i, 4);
                        std::memcpy(&v, rdram + p + 0x20u + i, 4);
                        x += v * k;
                        std::memcpy(rdram + p + i, &x, 4);
                    }
                }
                return false;
            }
            case 0x001d8c20u: // native site: add.s f3,f3,f4: +0x10 + its rate
            case 0x001d8c30u: // native site: add.s f3,f3,f4: +0x14 + its rate
                if (!otherRate())
                    return false;
                ctx->f[3] = ctx->f[3] + ctx->f[4] * consoleFrames(rdram);
                return true;
            case 0x001d8c3cu: // native site: sub.s f2,f3,f2: the velocity's y - 0.01
                if (!otherRate())
                    return false;
                ctx->f[2] = ctx->f[3] - ctx->f[2] * consoleFrames(rdram);
                return true;
            case 0x001d8c48u: // native site: add.s f1,f2,f1: the age + 1.0
                if (!otherRate())
                    return false;
                ctx->f[1] = ctx->f[2] + ctx->f[1] * consoleFrames(rdram);
                return true;
            // A marker's scale (+0x1c, 0x3fafc0): x 1.25 a frame up to 1 past 100 units from the ninja, x 0.8 down to 1e-4
            // within: by c^k at another rate.
            case 0x003fb074u: // native site: mtc1 v1,f2: the scale's growth (1.25)
            case 0x003fb0acu: // native site: mtc1 v1,f2: the scale's shrink (0.8)
                if (!otherRate())
                    return false;
                ctx->f[2] = std::pow(pc == 0x003fb074u ? 1.25f : 0.8f, consoleFrames(rdram));
                return true;
            // The camera modes' direction (eight modes, 0x137a40 the one running): each frame the direction it wants is
            // the camera's own (its matrix's +0x20) turned towards the ninja's (or a target's) by InterVector, the share
            // kept pow(c, 60 x the step) (by time already); the eye then eases towards the point behind that direction by
            // its share (0x1367c0, by console frames at another rate, above). The camera turns by the product of the two
            // a frame, so with the eye's share in console frames the direction's must be too: the share kept is raised
            // to 1/k here (the pow's result as a console frame's), only at another rate. Without it the camera swung
            // round a ninja running in a circle 2.2 times as slowly at 60.
            case 0x00137d14u: // native site: mov.s f12,f0: the direction's share kept (0.95 x f24)^(60 x step)
            case 0x00139940u: // native site: mov.s f12,f0: (0.97)^(60 x step)
            case 0x0013a22cu: // native site: mov.s f12,f0: (0.8)^(60 x step)
            case 0x0013a800u: // native site: mov.s f12,f0: (0.98)^(60 x step)
            case 0x0013abecu: // native site: mov.s f12,f0: (0.9)^(60 x step)
            case 0x0013b568u: // native site: mov.s f12,f0: (0.475)^(60 x step)
            case 0x0013bc84u: // native site: mov.s f12,f0: (0.475)^(60 x step)
            case 0x0013c40cu: // native site: mov.s f12,f0: (0.475)^(60 x step)
            {
                if (!otherRate())
                    return false;
                const float t = ctx->f[0];
                ctx->f[12] = t > 0.0f ? std::pow(t, 1.0f / consoleFrames(rdram)) : t;
                return true;
            }
            case 0x0013dcacu: // native site: move s0,v0: the camera's mode picked for the frame (0x13dc80)
                camera::moving(rdram, ctx->r[18].uw[0] & 0x1FFFFFFu);
                return false;
            // Locked on as he struck from above, the camera is left tilted down at the enemy (+0x54, 45 degrees at most) when
            // the finishing move's camera gives it back, and takes a second to level: an option of its own (issue #28).
            case 0x0013d014u: // native site: sd ra,0x10(sp): modes 6 and 7 left (0x13d010)
                camera::sceneEnds(bozo::port::vblankCount(rt), rdram, ctx->r[4].uw[0] & 0x1FFFFFFu);
                return false;
            // The camera turning with the ninja, switched off (the Camera tab, issue #28). The modes that turn with him
            // count the time since the right stick last moved the camera (+0x40): within 0.5 s of it (2 s climbing) they
            // keep the camera's heading, turned by the stick, and later turn it towards where he goes. Off, that time
            // reads 0: the game's own state while the player steers it. (The time itself still counts: the tilt reads it.)
            case 0x00137eb4u: // native site: lwc1 f1,0x40(s1): the mode on the ground (0x137a40)
            case 0x00139634u: // native site: lwc1 f1,0x40(s2): climbing (0x139520)
            case 0x0013a664u: // native site: lwc1 f1,0x40(s2): climbing (0x13a530)
                if (camera::follows())
                    return false;
                ctx->f[1] = 0.0f;
                return true;
            // Held close to him by a wall, the camera moves round to where it has room (0x138460, after 0.5 s too).
            case 0x00137300u: // native site: lwc1 f1,0x40(s0): on the ground (0x1371e0)
            case 0x0013a4acu: // native site: lwc1 f1,0x40(s2): the same, a scene's camera (0x13a2e0)
                if (camera::movesOff())
                    return false;
                ctx->f[1] = 0.0f;
                return true;
            // Hanging from a ledge (0x139db0), once the stick is let go the camera turns towards the wall and its pitch
            // (+0x4c, the player's own) goes to 60 degrees down, one a frame: the turn is the first option's, the tilt one of
            // its own. The time since the stick reads 0 without either; without one of them its share is taken out. A
            // camera on the wall's side (s0) still comes round to his back.
            case 0x00139ee0u: // native site: lwc1 f1,0x40(s1): the time since the stick
                if (camera::follows() || camera::tiltsOnLedges())
                    return false;
                ctx->f[1] = 0.0f;
                return true;
            case 0x0013a230u: // native site: move a0,s2: the share of the heading kept this frame is f12
                if (!camera::follows())
                {
                    // (the camera's heading, sp+0x110, against the one wanted, sp+0x140: more than a quarter turn off)
                    float now[3], wanted[3];
                    std::memcpy(now, rdram + ((ctx->r[29].uw[0] + 0x110u) & 0x1FFFFFFu), sizeof(now));
                    std::memcpy(wanted, rdram + ((ctx->r[29].uw[0] + 0x140u) & 0x1FFFFFFu), sizeof(wanted));
                    if (now[0] * wanted[0] + now[2] * wanted[2] > 0.0f)
                        ctx->f[12] = 1.0f;
                }
                return false;
            case 0x0013a284u: // native site: add.s f0,f3,f2: the pitch it goes to (f3) and a frame's step (f2); it is at f1
                if (camera::tiltsOnLedges())
                    return false;
                ctx->f[3] = ctx->f[0] = ctx->f[1];
                ctx->f[2] = 0.0f;
                return true;
            // Locked on an enemy (0x13b310, the target the character's +0x3e0), the camera turns towards him and tilts by
            // his height: an option of its own.
            case 0x0013b404u: // native site: lwc1 f1,0x40(s1): the time since the stick, locked on
            case 0x0013b6acu: // native site: lwc1 f1,0x40(s1): the same, for the pitch
                if (camera::locks())
                    return false;
                ctx->f[1] = 0.0f;
                return true;
            // Keeping its heading, the game takes it from the matrix, which looks from the eye as it eases after him: a
            // ninja running across pulled it round slowly (14 degrees in 100 frames, more along a wall). The heading of
            // the frame before is given instead; each frame's is noted once the stick has turned it. Not while the stick
            // turns it: the game then sets the view at once, without easing, so a kept heading that the view had not
            // reached was a jump at each touch of the stick.
            case 0x00137f18u: // native site: lwc1 f0,0x190(sp): the heading's x (its z at +8), of length 1
            case 0x0013b980u: // native site: lwc1 f0,0x1e0(sp): the same
                // (f22 / f21: the turn the stick gives this frame)
                if (const bool ground = pc == 0x00137f18u; !(ground ? camera::follows() : camera::locks()) && ctx->f[ground ? 22 : 21] == 0.0f)
                {
                    // (not while the camera moves round what holds it close to him, +0x380 frames: the heading is that move's)
                    float moving;
                    std::memcpy(&moving, rdram + ((ctx->r[17].uw[0] + 0x380u) & 0x1FFFFFFu), 4);
                    if (moving > 0.0f)
                        return false;
                    float heading[3];
                    uint8_t *at = rdram + ((ctx->r[29].uw[0] + (pc == 0x00137f18u ? 0x190u : 0x1e0u)) & 0x1FFFFFFu);
                    std::memcpy(heading, at, sizeof(heading));
                    camera::keptHeading(bozo::port::vblankCount(rt), heading[0], heading[2]);
                    std::memcpy(at, heading, sizeof(heading));
                }
                return false;
            case 0x00137d44u: // native site: lw v0,(s1): the heading decided (a matrix's third row, at sp+0x190)
            case 0x0013b5a0u: // native site: addiu a0,sp,0x100: the same (sp+0x1e0)
            {
                float heading[3];
                std::memcpy(heading, rdram + ((ctx->r[29].uw[0] + (pc == 0x00137d44u ? 0x190u : 0x1e0u)) & 0x1FFFFFFu), sizeof(heading));
                camera::keepHeading(bozo::port::vblankCount(rt), heading[0], heading[2]);
                uint32_t view;
                std::memcpy(&view, rdram + ((ctx->r[17].uw[0] + 0xcu) & 0x1FFFFFFu), 4);
                camera::before(bozo::port::vblankCount(rt), rdram, view & 0x1FFFFFFu);
                return false;
            }
            // Then the eye, eased (0x1367c0): it trails him, which turned and tilted the view as he set off and stopped.
            // While the stick moves the view the game does not ease it: the eye is set where the stick says, at a
            // distance (+0x44) eased another way. He ran away from the camera or towards it, the eye 5 to 7 units behind
            // its place: each touch of the stick drew the view in, or out, and tilted it (issue #28). Both ways the
            // direction is the player's now, and the distance goes on from the frame before's.
            case 0x001382c4u: // native site: lw a0,0xc(s1): the eye eased (the camera's matrix's +0x30; it looks at +0x40)
            case 0x0013ba2cu: // native site: lw a0,0xc(s1): the same, locked on
            case 0x001383c0u: // native site: swc1 f0,0x44(s1): the distance, while the stick moves the view
            case 0x0013bac8u: // native site: swc1 f0,0x44(s1): the same, locked on
            {
                const bool ground = pc == 0x001382c4u || pc == 0x001383c0u;
                if (ground ? camera::follows() : camera::locks())
                    return false;
                const uint32_t mode = ctx->r[17].uw[0];
                uint32_t view;
                std::memcpy(&view, rdram + ((mode + 0xcu) & 0x1FFFFFFu), 4);
                float way[3], row[8]; // the way it is to look (sp+0xe0, of length 1); the eye, the point it looks at
                std::memcpy(way, rdram + ((ctx->r[29].uw[0] + 0xe0u) & 0x1FFFFFFu), sizeof(way));
                std::memcpy(row, rdram + ((view + 0x30u) & 0x1FFFFFFu), sizeof(row));
                camera::Easing easing;
                std::memcpy(&easing.rest, rdram + ((mode + 0x48u) & 0x1FFFFFFu), 4);
                easing.least = ground ? 0.1f * ctx->f[20] * ctx->f[23] : ctx->f[22]; // (0x1367c0's f13 x f12)
                easing.share = 1.0f - std::pow(0.9f, consoleFrames(rdram));
                if (pc == 0x001383c0u || pc == 0x0013bac8u)
                {
                    ctx->f[0] = camera::easedDistance(bozo::port::vblankCount(rt), way, row + 4, easing, ctx->f[0]);
                    return false;
                }
                camera::steadyEye(bozo::port::vblankCount(rt), way, row + 4, easing, row);
                std::memcpy(rdram + ((view + 0x30u) & 0x1FFFFFFu), row, 12);
                return false;
            }
            // The camera tilting by itself, switched off (issue #28). Two parts: the ground's slope (its normal against
            // the camera's way forward) turned into a pitch (+0x54, up to 45 degrees, 45 degrees a second; locked on, the
            // enemy's height, 540 a second), and, 0.5 s after the stick, the player's pitch (+0x4c) held within 10 to 20 degrees
            // while he runs. Off, the ground reads as too steep to follow (its normal's y under 0.342: the game's own
            // test), the slope's pitch given back at the game's rate; and the time since the stick reads 0.
            case 0x00137d58u: // native site: lwc1 f1,0x14(s0): the ground's normal's y (0x137a40)
            case 0x0013b5ccu: // native site: lwc1 f1,0x104(sp): the same, locked on
            {
                const bool ground = pc == 0x00137d58u;
                if (!camera::tilts()) // (the lock-on's tilt becomes the player's own as he lets go: issue #24)
                {
                    if (ground)
                        camera::lockLetGo(bozo::port::vblankCount(rt), rdram, ctx->r[17].uw[0] & 0x1FFFFFFu);
                    else if (camera::locks())
                        camera::lockTilts(bozo::port::vblankCount(rt), rdram, ctx->r[17].uw[0] & 0x1FFFFFFu);
                }
                if (ground ? camera::tilts() : camera::locks())
                    return false;
                uint8_t *slope = rdram + ((ctx->r[17].uw[0] + 0x54u) & 0x1FFFFFFu);
                float pitch;
                std::memcpy(&pitch, slope, 4);
                const float step = 0.7853982f * kConsoleStep * consoleFrames(rdram);
                pitch = std::fabs(pitch) <= step ? 0.0f : pitch - std::copysign(step, pitch);
                std::memcpy(slope, &pitch, 4);
                ctx->f[1] = 0.0f;
                return true;
            }
            case 0x00137f94u: // native site: lwc1 f1,0x40(s1): the time since the stick, for the pitch (0x137a40)
                if (camera::tilts())
                    return false;
                ctx->f[1] = 0.0f;
                return true;
            // The physics (the manager's update 0x1e7130, its world stepped by 0x227da0): the frame's step added up (+0x24)
            // and the world stepped by all of it every frame. The world's solver takes its step size from the settings
            // (0.04, the manager's +0x70) for some of its work and the frame's for the rest: at 60 the ninja's ragdoll in
            // a long fall was steered 2.4 times as hard (32 units/s across against 10). While his body is the physics'
            // (+0x58c at 1, 0x1161f0), at another rate, the world is stepped as on the console: by 0.04 once that much
            // has added up, the rest kept (at most one more step's); he still moves every frame by the velocity he reads
            // back. Not otherwise: a body he carries follows its physics body, and stepped 25 times a second it would
            // jump 0.6 units against him every other frame.
            case 0x001e7154u: // native site: c.ole.s f1,f0: the time added up, stepped only past 0.04
                if (physicsByConsoleSteps(rdram))
                    ctx->f[0] = kPhysicsStep - 1e-5f;
                return false;
            case 0x001e7178u: // native site: lwc1 f12,0x24(s0): the step, 0.04
                if (!physicsByConsoleSteps(rdram))
                    return false;
                ctx->f[12] = kPhysicsStep;
                return true;
            case 0x001e7184u: // native site: sw zero,0x24(s0): the rest kept
            {
                if (!physicsByConsoleSteps(rdram))
                    return false;
                const uint32_t a = ctx->r[16].uw[0];
                if (a >= 0x100000u && a < 0x1FFFFE0u)
                {
                    float acc;
                    std::memcpy(&acc, rdram + a + 0x24u, 4);
                    acc = std::clamp(acc - kPhysicsStep, 0.0f, kPhysicsStep);
                    std::memcpy(rdram + a + 0x24u, &acc, 4);
                }
                return true;
            }
            // A pad recorder's repeat (0x1521a0, the recorder 0x152080's +0xc: the Mission Editor's form and map): each frame
            // a direction held either counts (+0x144, below the delay +0x124) or repeats and goes back by the period
            // (+0x12c): a frame each. At another rate it acts only on frames that make up a console frame: on the others the
            // comparison takes the counting path, whose step (0x152230, a frame timer) adds nothing.
            case 0x00152220u: // native site: slt at,v1,a1: the count against the delay
                if (!otherRate() || consoleTicks(rdram) != 0)
                    return false;
                ctx->r[1].sd[0] = 1;
                return true;
            // The keyboard's repeat (0x3bfbf0(a1 a direction: +0 held, +2 fires, +4 frames, +6 the next repeat's frame); the
            // name and text keyboards): called each frame the direction is held, it fires when the count is 0, counts +1, and
            // at the threshold starts over with the threshold lowered (15, then 7, then one less each time down to 1). Its
            // reader (0x3c0e20, the cursor) acts only on frames that make up a console frame: at another rate, on the others
            // it neither fires nor counts (the count is read as not 0, the +1 adds nothing), so a press fires on the next
            // console frame and the repeats come at the console's times.
            case 0x003bfbf8u: // native site: lh v1,4(a1): the frames (0: fire)
                if (!otherRate() || consoleTicks(rdram) != 0)
                    return false;
                ctx->r[3].sd[0] = 1;
                return true;
            case 0x003bfc0cu: // native site: addiu v1,v1,1: the count
                if (!otherRate() || consoleTicks(rdram) != 0)
                    return false;
                return true;
            // The pad's vibration (0x2f0460(a0 a pad's player: +0 on, +0x20 its script, +0x28 the step, +0x2c / +0x34
            // a step's frames and ramp, +0x60 the motors for scePadSetActDirect)): each frame it steps a small script
            // (0x2f0a60: 2 a level, 5 a ramp over frames, 6 a wait, 0xfe a loop, 0xff the end) and sends the motors, so
            // at 60 a pattern (the 16-step thump of a low health) ran 2.4 times as fast. At another rate, on a frame that
            // makes up no console frame, it stops where it would stop for a pad without vibration (+0 read as 0): the
            // script by console frames, the motors left as they were sent.
            case 0x002f0510u: // native site: lbu v1,0(s2): the pad's vibration on
                if (!otherRate() || consoleTicks(rdram) != 0)
                    return false;
                ctx->r[3].sd[0] = 0;
                return true;
            // The Mission Editor's map: a marker turned 5 degrees a frame up to 180 (+0x15c, 0x2611d0): by the frame's time.
            case 0x00261350u: // native site: add.s f1,f2,f1: the turn + 5
                if (!otherRate())
                    return false;
                ctx->f[1] = ctx->f[2] + ctx->f[1] * consoleFrames(rdram);
                return true;
            // (the share of the rest of the way MOVED a frame: a step + share x (distance - step), madd.s at 0x13670c, added
            // to the point by 0x162c50; k console frames move 1 - (1 - share)^k of it. share^k, taken for the part kept,
            // was here from 2026-12-21 to 27 (0.1.11): the camera hardly trailed at 60.)
            case 0x00136704u: // native site: mtc1 v0,f3: the look-at point's share (0.12)
            case 0x00136834u: // native site: mtc1 v0,f3: the eye's share (0.1)
            {
                if (!otherRate())
                    return false;
                const float share = pc == 0x00136704u ? 0.12f : 0.1f;
                ctx->f[3] = 1.0f - std::pow(1.0f - share, consoleFrames(rdram));
                return true;
            }
            // The sky's clouds (the stage effect updated by 0x1cbd70, type 4 in the stage's list): five sprites about
            // 1000 units away, each stepped a frame by 0x1cc0e0: its position by its velocity, its fade (+0x80) by 0.1
            // up to 64 and back. The effect also steps a fade (+0xa4) by 1, a wobble (+0xb4, +0xb8) by its rates and a
            // time-of-day value (+0x3a4) by 0.005. All by the frame's time in console frames instead.
            case 0x001cc110u: // native site: lbu v1,0x84(s0): after the cloud's position += velocity
            {
                if (!otherRate())
                    return false;
                const uint32_t cloud = ctx->r[16].uw[0];
                const float more = consoleFrames(rdram) - 1.0f;
                for (uint32_t i = 0; i < 4; ++i)
                {
                    float p, v;
                    std::memcpy(&p, rdram + ((cloud + 0x20u + 4u * i) & 0x1FFFFFFu), 4);
                    std::memcpy(&v, rdram + ((cloud + 0x30u + 4u * i) & 0x1FFFFFFu), 4);
                    p += v * more;
                    std::memcpy(rdram + ((cloud + 0x20u + 4u * i) & 0x1FFFFFFu), &p, 4);
                }
                ctx->r[3].ud[0] = rdram[(cloud + 0x84u) & 0x1FFFFFFu];
                return true;
            }
            case 0x001cc128u: // native site: mtc1 a0,f1: the cloud's fade step up (0.1)
            case 0x001cc16cu: // native site: mtc1 v1,f1: the cloud's fade step down (0.1)
            case 0x001cbddcu: // native site: mtc1 v0,f1: the time-of-day value's step (0.005)
            case 0x001cbe9cu: // native site: mtc1 v0,f0: the fade's step down (1)
            case 0x001cbeccu: // native site: mtc1 v0,f0: the fade's step up (1)
            {
                if (!otherRate())
                    return false;
                const uint32_t from = pc == 0x001cc128u ? 4u : pc == 0x001cc16cu ? 3u : 2u;
                const uint32_t to = pc == 0x001cbe9cu || pc == 0x001cbeccu ? 0u : 1u;
                float step;
                std::memcpy(&step, &ctx->r[from].uw[0], 4);
                ctx->f[to] = step * consoleFrames(rdram);
                return true;
            }
            // The particles (0x1cab10 steps an emitter's 64, 0x110 bytes apart; 0x1ca620 spawns one): a particle's
            // drawn position is its start + velocity from its age (+8, +1 a frame), its phases (fade in, hold, fade out)
            // end at ages in frames, its colour (+0x84-0x90) and two more values (+0x74, +0x7c) step by their rates a
            // frame. Its age by the frame's time in console frames, the steps by as much.
            case 0x001caf7cu: // native site: mtc1 v0,f0: the particle's age step (1)
                if (!otherRate())
                    return false;
                ctx->f[0] = consoleFrames(rdram);
                return true;
            case 0x001cabdcu: // native site: add.s f0,f0,f2: +0x74 by +0x78
            case 0x001cabecu: // native site: add.s f0,f0,f2: +0x7c by +0x80
            case 0x001cac0cu: // native site: add.s f0,f0,f2: red by its step
            case 0x001cac1cu: // native site: add.s f0,f0,f2: green by its step
            case 0x001cac2cu: // native site: add.s f0,f0,f2: blue by its step
            case 0x001cac3cu: // native site: add.s f0,f0,f2: alpha by its step
                if (!otherRate())
                    return false;
                ctx->f[0] = ctx->f[0] + ctx->f[2] * consoleFrames(rdram);
                return true;
            // A rotation read from a motion's keys (0x181cb0; s3 the result). The keys are 12-bit, up to 0.5% off unit
            // length. Between two keys the game blends and normalises; on a key it takes it as it is. At 25 it is nearly
            // always between two (2.4 data frames a frame), at 60 always on one, and the root's turn (0x18252c) multiplies
            // the error into the character's matrix each frame: 9% too large in a fast turn, 4 times that at the head.
            case 0x00181e98u: // native site: addiu a0,sp,0x70: the rotation is in s3
            {
                if (!otherRate()) return false;
                float q[4];
                uint8_t *at = rdram + (ctx->r[19].uw[0] & 0x1FFFFF0u);
                std::memcpy(q, at, sizeof q);
                const float length = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
                if (!(length > 0.5f && length < 2.0f)) return false; // not a rotation: as the game has it
                for (float &v : q) v /= length;
                std::memcpy(at, q, sizeof q);
                return false;
            }
            // A positional sound's repeat (0x2b7d..., through 0x23a120): played again only when the stage's frame count
            // (0x1596b0's +0x74, read by 0x23a220) is past the last time + 10. The 10 console frames in this rate's.
            // A sound state's lock (0x1792d0 changes the state of the object 0x17d1... updates, with its sounds): no
            // change again until its countdown (+0x14, -1 a frame) has run out, set to 10 frames.
            case 0x001794d4u: // native site: addiu v1,zero,10
                if (!otherRate())
                    return false;
                ctx->r[3].sd[0] = std::lround(10.0f / consoleFrames(rdram));
                return true;
            case 0x002b7ec0u: // native site: addiu v1,v1,10
            case 0x002b7facu: // native site: addiu v0,v0,10
            case 0x002b80b0u: // native site: addiu v0,v0,10
            {
                if (!otherRate())
                    return false;
                const uint32_t reg = pc == 0x002b7ec0u ? 3u : 2u;
                const int32_t frames = static_cast<int32_t>(std::lround(10.0f / consoleFrames(rdram)));
                ctx->r[reg].sd[0] = static_cast<int32_t>(ctx->r[reg].uw[0] + static_cast<uint32_t>(frames));
                return true;
            }
            // The play time (0x1089a0, a frame): its frame count +0x14, a second every 25 frames into +9 (then minutes,
            // hours, days). Counted in console frames: +1 once they add up to one (at most one a frame, as the console's
            // when its frames run long). The second is checked each call (the count modulo v1 = 25 is 1): when the count
            // stays, v1 becomes the count itself so the check fails (the count modulo itself is 0).
            case 0x001089acu: // native site: addiu a2,a2,1
            {
                if (!otherRate())
                    return false;
                static float frames = 0.0f;
                frames = std::min(frames + consoleFrames(rdram), 2.0f);
                const uint32_t add = frames >= 1.0f ? 1u : 0u;
                frames -= static_cast<float>(add);
                const uint32_t count = ctx->r[6].uw[0] + add;
                ctx->r[6].sd[0] = static_cast<int32_t>(count);
                if (!add && count)
                    ctx->r[3].sd[0] = static_cast<int32_t>(count);
                return true;
            }
            case 0x001cbef0u: // native site: add.s f1,f1,f2: the wobble's x step (+0xbc)
            case 0x001cbf00u: // native site: add.s f1,f1,f2: the wobble's y step (+0xc0)
                if (!otherRate())
                    return false;
                ctx->f[1] = ctx->f[1] + ctx->f[2] * consoleFrames(rdram);
                return true;
            // The 2D sprites' fader (+0x28 of a sprite, stepped by 0x1ca0d0 from each sprite's update 0x151178): its alpha
            // (+4) by its rate (+0) a frame, the rate 255 / (25 x the fade's seconds) (0x1c9f10 / 0x1c9f40): the boot's
            // SCEE logo fades in and out over 0.5 s each (0x2bde60), 0.21 s at 60. By console frames.
            case 0x001ca0f0u: // native site: add.s f1,f2,f1: the alpha + the rate
                if (!otherRate())
                    return false;
                ctx->f[1] = ctx->f[2] + ctx->f[1] * consoleFrames(rdram);
                return true;
            // The stage's fog transition (s1, stepped by 0x154300 from the stage 0x153580 and the night sky 0x1cbd70; set up
            // by 0x154110 over 25 x its seconds frames, +4): each frame the fog's
            // colour and distances (+0x10-0x28) by their deltas (+0x48-0x60) and the elapsed frames (+8) by 1.0 while
            // under +4; then a hold (+0xc) by 1.0 a frame up to 900 (36 s) before a queued next one. By console frames,
            // the transition's last step cut to the frames left (it ends on its target, as at 25).
            case 0x0015436cu: // native site: add.s f0,f0,f1: +0x10 by +0x48
            case 0x0015437cu: // native site: add.s f0,f0,f1: +0x14 by +0x4c
            case 0x0015438cu: // native site: add.s f0,f0,f1: +0x18 by +0x50
            case 0x0015439cu: // native site: add.s f0,f0,f1: +0x1c by +0x54
            case 0x001543acu: // native site: add.s f0,f0,f1: +0x20 by +0x58
            case 0x001543bcu: // native site: add.s f0,f0,f1: +0x24 by +0x5c
            case 0x001543ccu: // native site: add.s f0,f0,f1: +0x28 by +0x60
            case 0x001543f0u: // native site: add.s f0,f1,f0: the elapsed frames + 1.0
            {
                if (!otherRate())
                    return false;
                const uint32_t fog = ctx->r[17].uw[0];
                float frames = consoleFrames(rdram);
                if (fog >= 0x100000u && fog < 0x1FFFF00u)
                {
                    float length, elapsed;
                    std::memcpy(&length, rdram + fog + 4u, 4);
                    std::memcpy(&elapsed, rdram + fog + 8u, 4);
                    if (length - elapsed > 0.0f)
                        frames = std::min(frames, length - elapsed);
                }
                if (pc == 0x001543f0u)
                    ctx->f[0] = ctx->f[1] + frames;
                else
                    ctx->f[0] = ctx->f[0] + ctx->f[1] * frames;
                return true;
            }
            // A speaking character's face (the Hideout's dialogues: the object at gp-0x6bc0 +0x28, played by 0x3fcb10 from
            // 0x24ad40): its letter strings by time (30 a second), and up to three channels (+0x34, 16 bytes each, set by
            // 0x3fcd00 from the scripts) easing a value (+4) towards a target (+0xc) by a delta (+8) a frame, the delta
            // (target - value) / (25 x seconds); stepped by 0x3fce10, which stops it on the target. By console frames.
            // A 2D sprite's puffs (+0x44 of some sprites, made by 0x3e3fc0 in the sprites' constructor; stepped by 0x3e3bf0):
            // each frame, one chance in three (rand() % 3) to start one in a free slot of four; each puff then moves by
            // its velocity, grows by 0.04 twice and ages by 1.0 a frame up to 25 (its life, +0x4c by 0x3e3600), fading as
            // it ages: a second of the console's. The steps by console frames, and the chance only on frames that complete
            // a console frame (at 60 five in twelve): as many puffs a second.
            case 0x003e3c14u: // native site: mfhi v1: rand() % 3, 0 starts a puff
                if (!otherRate() || consoleTicks(rdram) > 0)
                    return false;
                ctx->r[3].sd[0] = 1; // no chance this frame
                return true;
            case 0x003e3d88u: // native site: add.s f0,f0,f1: x + its velocity
            case 0x003e3d98u: // native site: add.s f0,f0,f1: y + its velocity
                if (!otherRate())
                    return false;
                ctx->f[0] = ctx->f[0] + ctx->f[1] * consoleFrames(rdram);
                return true;
            case 0x003e3da4u: // native site: add.s f0,f0,f5: a size + 0.04
            case 0x003e3db0u: // native site: add.s f0,f0,f5: the other + 0.04
                if (!otherRate())
                    return false;
                ctx->f[0] = ctx->f[0] + ctx->f[5] * consoleFrames(rdram);
                return true;
            case 0x003e3e18u: // native site: add.s f0,f0,f4: the age + 1.0
                if (!otherRate())
                    return false;
                ctx->f[0] = ctx->f[0] + ctx->f[4] * consoleFrames(rdram);
                return true;
            case 0x003fce2cu: // native site: add.s f0,f0,f1: the value + the delta
                if (!otherRate())
                    return false;
                ctx->f[0] = ctx->f[0] + ctx->f[1] * consoleFrames(rdram);
                return true;
            // An environment effect's ring of 30 particles (0x173a50, on the fog transition's object like the night sky):
            // each frame one starts at the ring's cursor (+0xbe0) if that slot is free (+0xd8 of the 64-byte slot), the
            // cursor moving on; each live one (0x174140) moves by its velocity (+0x10 by +0x20, sceVu0AddVector) and its
            // life (+0x34) by -1.0. By console frames: the start only on frames that complete a console frame (the slot
            // seen busy otherwise, so the cursor waits), the move and the life by the frame's console frames.
            case 0x00173ac0u: // native site: lw v0,0xd8(v1): the cursor's slot in use
                if (!otherRate() || consoleTicks(rdram) > 0)
                    return false;
                ctx->r[2].sd[0] = 1;
                return true;
            case 0x00174160u: // native site: lwc1 f2,0x34(s0): after the move, the position + velocity x (k - 1)
            {
                if (!otherRate())
                    return false;
                const uint32_t p = ctx->r[16].uw[0];
                if (p >= 0x100000u && p < 0x1FFFF00u)
                {
                    const float k = consoleFrames(rdram) - 1.0f;
                    for (uint32_t i = 0; i < 16; i += 4)
                    {
                        float x, v;
                        std::memcpy(&x, rdram + p + 0x10u + i, 4);
                        std::memcpy(&v, rdram + p + 0x20u + i, 4);
                        x += v * k;
                        std::memcpy(rdram + p + 0x10u + i, &x, 4);
                    }
                }
                return false;
            }
            case 0x00174174u: // native site: sub.s f1,f2,f1: the life - 1.0
                if (!otherRate())
                    return false;
                ctx->f[1] = ctx->f[2] - ctx->f[1] * consoleFrames(rdram);
                return true;
            // A stage effect's swaying pieces (0x1c8db0, from 0x1c8bd0: 20-byte entries at +0x670): each frame a value (+0)
            // by its velocity (+0xc), held to +-0.5, the velocity pushed back by 0.005 while the value is past +-0.01.
            // Both steps by console frames: the same swing in time.
            case 0x001c8dc4u: // native site: add.s f1,f1,f2: the value + its velocity
                if (!otherRate())
                    return false;
                ctx->f[1] = ctx->f[1] + ctx->f[2] * consoleFrames(rdram);
                return true;
            case 0x001c8e40u: // native site: sub.s f0,f1,f0: the velocity - 0.005
                if (!otherRate())
                    return false;
                ctx->f[0] = ctx->f[1] - ctx->f[0] * consoleFrames(rdram);
                return true;
            case 0x001c8e6cu: // native site: add.s f0,f1,f0: the velocity + 0.005
            // A 2D sprite's keyframe animation (+0x40, 0x1c91a0 from the sprites' constructor; stepped by 0x1c9270 from each
            // sprite's update): its time (+4) and its cycle's position (+8) by 1.0 a frame against tables of lengths
            // (0x607200, 0x607260); the values, repeats and phases follow from them. By console frames.
            case 0x001c92b8u: // native site: add.s f0,f1,f0: the time + 1.0
            case 0x001c9354u: // native site: add.s f0,f1,f0: the cycle's position + 1.0
            // A HUD widget's swing (0x3fe990, from 0x3fe3d4): states that turn an angle (+0x90) by 1.57 / n a frame (n
            // frames, +0x9c, at random 3 to 10) to +-1.57, and wait (+0x94 by 1.0 a frame) a random count of frames.
            // A direction (+0x20 of a piece of 0x1dcbf0's, Kabuto's fight and mission 3) turned up by 0.8 a frame to its y,
            // then normalized.
            case 0x001dcc20u: // native site: add.s f0,f1,f0: the direction's y + 0.8
            case 0x003fea54u: // native site: add.s f0,f1,f0: the wait + 1.0
            case 0x003feb08u: // native site: add.s f0,f1,f0: the wait + 1.0
            case 0x003feba0u: // native site: add.s f0,f1,f0: the wait + 1.0
            case 0x003fecc4u: // native site: add.s f0,f1,f0: the wait + 1.0
            case 0x003fed50u: // native site: add.s f0,f1,f0: the wait + 1.0
            // A 2D sprite's part (0x3e4170, from the sprites' update 0x1510a0): a delay (+6, halfword) by -5 a frame to 0
            // while +4 is clear (in the frame timers' table above), then a fade (+0x20) by 0.2 a frame up to 1.
            case 0x003e41b8u: // native site: add.s f0,f1,f0: the fade + 0.2
                if (!otherRate())
                    return false;
                ctx->f[0] = ctx->f[1] + ctx->f[0] * consoleFrames(rdram);
                return true;
            case 0x003feac8u: // native site: add.s f0,f0,f1: the angle + 1.57 / n
            case 0x003febf0u: // native site: add.s f0,f0,f1: the angle + 1.57 / n
                if (!otherRate())
                    return false;
                ctx->f[0] = ctx->f[0] + ctx->f[1] * consoleFrames(rdram);
                return true;
            case 0x003feb60u: // native site: sub.s f0,f0,f1: the angle - 1.57 / n
            case 0x003fec84u: // native site: sub.s f0,f0,f1: the angle - 1.57 / n
            case 0x003feda0u: // native site: sub.s f0,f0,f1: the angle - 1.57 / n
                if (!otherRate())
                    return false;
                ctx->f[0] = ctx->f[0] - ctx->f[1] * consoleFrames(rdram);
                return true;
            // The marks blood leaves (issue #71): four on the ground or a wall (0x1d9dd0 steps them: a life of 96 by 1.0 a
            // frame, then the alpha, 96, by 3) and four that run down a wall (0x1dc9e0: the run's length by 0.03, a life of
            // 64 by 1.0, then the alpha, 116, by 4). Untouched, the first kind was gone in 2.1 s at 60 instead of 5.1.
            // Kept longer ("Blood stays"): the port takes each as it would fade (the first kind at once: a new one is not
            // made while its place is taken), its alpha below 0 so that the game drops it.
            case 0x001d9e24u: // native site: sub.s f0,f0,f2: a mark's life - 1.0
                if (marks::keeping())
                {
                    ctx->f[0] = -1.0f;
                    return true;
                }
                [[fallthrough]];
            case 0x001dca50u: // native site: sub.s f0,f0,f2: a running mark's life - 1.0
                if (!otherRate())
                    return false;
                ctx->f[0] = ctx->f[0] - ctx->f[2] * consoleFrames(rdram);
                return true;
            case 0x001d9e3cu: // native site: sub.s f0,f0,f1: a mark's alpha - 3
            case 0x001dca68u: // native site: sub.s f0,f0,f1: a running mark's alpha - 4
                if (marks::keeping())
                {
                    marks::take(rdram, ctx->r[2].uw[0], pc == 0x001d9e3cu ? marks::Still : marks::Running);
                    ctx->f[0] = -1.0f;
                    return true;
                }
                if (!otherRate())
                    return false;
                ctx->f[0] = ctx->f[0] - ctx->f[1] * consoleFrames(rdram);
                return true;
            case 0x001dca44u: // native site: add.s f0,f0,f3: how far a mark has run + 0.03
                if (!otherRate())
                    return false;
                ctx->f[0] = ctx->f[0] + ctx->f[3] * consoleFrames(rdram);
                return true;
            // What an object is taken away by (0x194de0 and 0x194e50 set it): a delay in frames (+0x64, 0x193c00), then its
            // fade (+0x68 frames, +0x6c a frame, 0x194f60). A torch dropped by the dead has 300 and 10: 12 seconds on the
            // console, 5 at 60. By console frames; a torch's delay longer when the player wants it (issue #71).
            case 0x00194de0u: // native site: lbu t1,0x60(a0): an object goes in a1 frames, fading for a2
                if (ctx->r[5].sw[0] == kTorchStays && isTorch(rdram, ctx->r[4].uw[0]))
                    ctx->r[5].sd[0] = torchStays();
                return false;
            case 0x00193c70u: // native site: addiu v0,v0,-1: the delay before an object goes
            {
                int32_t delay = ctx->r[2].sw[0];
                if (delay > kTorchStays && isTorch(rdram, ctx->r[17].uw[0])) // (the option shortened since)
                    delay = std::min(delay, torchStays());
                ctx->r[2].sd[0] = delay - (otherRate() ? consoleTicks(rdram) : 1);
                return true;
            }
            case 0x00194fa8u: // native site: swc1 f0,0x20(sp): the fade of an object that goes
            {
                const float by = ctx->f[0] * (otherRate() ? float(consoleTicks(rdram)) : 1.0f);
                std::memcpy(rdram + ((ctx->r[29].uw[0] + 0x20u) & 0x1FFFFFFu), &by, 4);
                return true;
            }
            case 0x00194fc4u: // native site: addiu v1,v1,-1: its frames
                ctx->r[3].sd[0] = ctx->r[3].sw[0] - (otherRate() ? consoleTicks(rdram) : 1);
                return true;
            case 0x001d9dd0u: // native site: lw v0,(a0): the marks stepped
            case 0x001dc9e0u: // native site: lw v0,(a0): the running marks stepped
                marks::step(pc == 0x001d9dd0u ? marks::Still : marks::Running, consoleFrames(rdram));
                return false;
            case 0x001d9a34u: // native site: lw v1,(a0): the marks drawn, the port's first
            case 0x001dc00cu: // native site: lw v1,(a0): the running marks drawn, the port's first
                marks::draw(rdram, ctx, rt, ctx->r[4].uw[0], pc == 0x001d9a34u ? marks::Still : marks::Running);
                return false;
            case 0x001d96b0u: // native site: addiu sp,sp,-0x20: the marks' pool made (a mission loaded)
            case 0x001d98d0u: // native site: sw zero,(a0): the marks' pool emptied
                marks::clear(marks::Still);
                return false;
            case 0x001dbc40u: // native site: addiu sp,sp,-0x20: the running marks' pool made
            case 0x001dbe90u: // native site: sw zero,(a0): the running marks' pool emptied
                marks::clear(marks::Running);
                return false;
            case 0x001dbeb0u: // native site: move a3,zero: an object goes (a1): its running marks with it
                marks::detach(ctx->r[5].uw[0]);
                return false;
            // A thrown piece (0x1d9440, from 0x1d9600): while its life (+0x18) is under 128 it moves by its velocity (+0 by
            // +0x20, sceVu0AddVector) with a ray test from where it was, its impact through 0x1554d0; each frame two values
            // (+0x10, +0x14) by their rates (+0x30, +0x34), +0x24 by -0.024 and the life by -4 or -1. By console frames.
            case 0x001d9520u: // native site: addiu a0,sp,0x50: after the move, the position + velocity x (k - 1)
            {
                if (!otherRate())
                    return false;
                const uint32_t p = ctx->r[18].uw[0];
                if (p >= 0x100000u && p < 0x1FFFF00u)
                {
                    const float k = consoleFrames(rdram) - 1.0f;
                    for (uint32_t i = 0; i < 16; i += 4)
                    {
                        float x, v;
                        std::memcpy(&x, rdram + p + i, 4);
                        std::memcpy(&v, rdram + p + 0x20u + i, 4);
                        x += v * k;
                        std::memcpy(rdram + p + i, &x, 4);
                    }
                }
                return false;
            }
            case 0x001d9488u: // native site: add.s f1,f1,f2: +0x10 + its rate
            case 0x001d9498u: // native site: add.s f1,f1,f2: +0x14 + its rate
                if (!otherRate())
                    return false;
                ctx->f[1] = ctx->f[1] + ctx->f[2] * consoleFrames(rdram);
                return true;
            case 0x001d94a4u: // native site: sub.s f0,f1,f0: +0x24 - 0.024
            case 0x001d94c8u: // native site: sub.s f0,f1,f0: the life - 4
            case 0x001d94e0u: // native site: sub.s f0,f1,f0: the life - 1
            // Countdowns by 1.0 a frame: a camera mode's (0x137a40, +0x380) and two in Kabuto's fight (0x3c3170 +0x314,
            // 0x35ff70 +0x20). By console frames.
            // Kabuto's fight's pieces (0x163730, 16, moved by time already): the push behind each (+0x90, its velocity's
            // scale) dies down by its rate (+0x94) a frame.
            case 0x00163b88u: // native site: sub.s f0,f1,f0: the push - its rate
            // A character's fade (+0x2e0, 0x111460, the ninja's and the guards': its magnitude scales the models, +0x444 /
            // +0x44c, by 0x112a30): by 0.125 a frame towards 0 from 1 or -1 (8 frames), its end changing the character's
            // state when +0x280 asks (0x114490).
            case 0x0011157cu: // native site: sub.s f0,f1,f0: the fade - 0.125
            case 0x003c31a4u: // native site: sub.s f0,f1,f0: +0x314 - 1.0
            case 0x0035fff0u: // native site: sub.s f0,f1,f0: +0x20 - 1.0
                if (!otherRate())
                    return false;
                ctx->f[0] = ctx->f[1] - ctx->f[0] * consoleFrames(rdram);
                return true;
            case 0x001114b0u: // native site: sub.s f1,f2,f1: a character's fade - 0.125 (when it ends a state)
            // A trail effect's points (0x342xxx: five lists of 32-byte points): each frame a point's +0x10 by -20
            // (0x3429c0) or -60 (0x342a10) until 0, when it goes.
            case 0x003429d8u: // native site: sub.s f1,f2,f1: a point's +0x10 - 20
            case 0x00342a28u: // native site: sub.s f1,f2,f1: a point's +0x10 - 60
            case 0x001381d0u: // native site: sub.s f1,f2,f1: +0x380 - 1.0
                if (!otherRate())
                    return false;
                ctx->f[1] = ctx->f[2] - ctx->f[1] * consoleFrames(rdram);
                return true;
            // The same mode's pull-in where the camera's line of sight hits a wall or a floor (0x11f510): the eye moved
            // 1/count of the way to the hit (+0x390) a frame while the countdown above runs from 10 (gp-0x7e18), a
            // straight line there in 10 frames. Counted down by console frames, the count's last values fall between 0
            // and 1 (or a rounding's hair above 0), and 1/count went past the hit: the eye through the bridge's deck
            // and back, the camera jumping under the floor. The line's share of this frame: console frames / count,
            // up to all of it.
            case 0x00138178u: // native site: div.s f12,f1,f0: 1.0 / +0x380
            {
                if (!otherRate())
                    return false;
                const float k = consoleFrames(rdram), count = ctx->f[0];
                ctx->f[12] = count > k ? k / count : 1.0f;
                return true;
            }
            case 0x001115b4u: // native site: sub.s f1,f3,f1: a character's fade from -1 - 0.125
                if (!otherRate())
                    return false;
                ctx->f[1] = ctx->f[3] - ctx->f[1] * consoleFrames(rdram);
                return true;
            case 0x001545b0u: // native site: add.s f0,f1,f0: the hold + 1.0
                if (!otherRate())
                    return false;
                ctx->f[0] = ctx->f[1] + consoleFrames(rdram);
                return true;
            // The game's own Aspect Ratio (the byte 0x64fec9) is the port's 16:9 when the port's widescreen is off (0x10b1f0
            // above): the port widens the view and places the 2D itself, so the game's other readers of it see 4:3 (its
            // menus' layout, its letters' spacing, the 2D camera set-ups); only the Settings page (its toggle 0x2a2828,
            // 0x2a28bc, its choice shown 0x2a3938, 0x2a3970) and 0x10b1f0 read the setting itself. Read as 16:9, the game
            // drew its menus for a TV's stretch on top of the port's widening (issue #21).
            case 0x0017e168u: // native site: lbu v0,-0x137(...): the game's Aspect Ratio
            case 0x002a4a1cu: // native site: lbu v0,-0x137(...): the game's Aspect Ratio
            case 0x002a57ccu: // native site: lbu v0,-0x137(...): the game's Aspect Ratio
            case 0x002bd5f4u: // native site: lbu v0,-0x137(...): the game's Aspect Ratio
            case 0x002f5d24u: // native site: lbu v0,-0x137(...): the game's Aspect Ratio
            case 0x003264f8u: // native site: lbu v0,-0x137(...): the game's Aspect Ratio
            case 0x00393b40u: // native site: lbu v0,-0x137(...): the game's Aspect Ratio
            case 0x00393d64u: // native site: lbu v0,-0x137(...): the game's Aspect Ratio
            case 0x003b9c14u: // native site: lbu v0,-0x137(...): the game's Aspect Ratio
            case 0x00414e50u: // native site: lbu v0,-0x137(...): the game's Aspect Ratio
            case 0x004211fcu: // native site: lbu v0,-0x137(...): the game's Aspect Ratio
            case 0x00421424u: // native site: lbu v0,-0x137(...): the game's Aspect Ratio
            case 0x00427944u: // native site: lbu v0,-0x137(...): the game's Aspect Ratio
            case 0x004ecf64u: // native site: lbu v0,-0x137(...): the game's Aspect Ratio
            case 0x004f074cu: // native site: lbu v0,-0x137(...): the game's Aspect Ratio
                ctx->r[2].sd[0] = 0;
                return true;
            case 0x00326f00u: // native site: lbu v1,-0x137(...): the game's Aspect Ratio
                ctx->r[3].sd[0] = 0;
                return true;
            case 0x004f0d68u: // native site: lbu a0,-0x137(...): the game's Aspect Ratio
                ctx->r[4].sd[0] = 0;
                return true;
            case 0x004f12f4u: // native site: lbu a1,-0x137(...): the game's Aspect Ratio
                ctx->r[5].sd[0] = 0;
                return true;
            // Widescreen at the game's own source (docs/NATIVE_3D.md): each camera's view 4/3 as wide, so the game
            // projects and culls for 16:9 itself. The main camera's centred (Hor+); the others' (the radar's: its needle
            // at its view's top right) also shifted an eighth of the screen right, their drawing 3/4 as wide towards the
            // right edge as the HUD's right side is (its ring). Each view's GS set-up marked with its kind.
            //
            // The game's own 16:9 (Settings: Aspect Ratio, the byte 0x64fec9) sets its cameras up for a 16:9 screen
            // (0x10b150(a0 the camera, f12 / f13 the screen's width and height; 16 x 9 from 0x17df90): the aspect
            // gp-0x7ee4 16/9, and gp-0x7edc that over 4/3, which moves the radar's needle right, 0x36f9d0), drawn into
            // the 4:3 frame for a TV to stretch. Here the game sets them up for 4:3 and the setting counts as the port's
            // widescreen: the same view, shown 16:9, the HUD and the radar as there.
            case 0x0010b150u: // native site: lw a2,0xf4(a0): a camera set up for a screen f12 x f13
                if (ctx->f[13] > 0.0f && ctx->f[12] / ctx->f[13] > 1.5f)
                    ctx->f[12] = ctx->f[13] * (4.0f / 3.0f);
                return false;
            case 0x0010af90u: // native site: lw a0,0x108(s0): a camera's (s0) scene begins to be drawn
                drawFarther(rdram, ctx->r[16].uw[0]);
                return false;
            case 0x0010b064u: // native site: lw a0,0x108(s0): ... and is drawn
                if (ctx->r[16].uw[0] == mainCamera(rdram))
                    drawnFarther(rdram);
                return false;
            case 0x001cc54cu: // native site: lwc1 f1,0x84(v0): the moon's distance, the far plane's (of the view v0) less f0
            case 0x001ccd18u: // native site: lwc1 f1,0x84(v0): ... another piece of the sky's
                skyPiece(rdram, ctx->r[2].uw[0], ctx->r[29].uw[0] + 0xd0u, ctx->f[0]);
                return false;
            case 0x001cc9e0u: // native site: lwc1 f1,0x84(v0): ... and a third's
                skyPiece(rdram, ctx->r[2].uw[0], ctx->r[29].uw[0] + 0xb0u, ctx->f[0]);
                return false;
            case 0x002b78c0u: // native site: lwc1 f2,0x84(v1): an object's event when the camera is nearer than the far plane: the stage's
                if (g_far.view != 0u && ctx->r[3].uw[0] == g_far.view)
                {
                    ctx->f[2] = g_far.own[0];
                    return true;
                }
                return false;
            case 0x0045daa8u: // native site: lui a1,0x3f80: a view's (a0) fog (a1: +8 -255 / (its end - its start), +12 its end)
            {
                const uint32_t view = ctx->r[4].uw[0], camera = mainCamera(rdram);
                uint32_t mainView = 0;
                if (camera)
                    std::memcpy(&mainView, rdram + ((camera + 0xf4u) & 0x1FFFFFFu), 4);
                const float factor = camera::fogDistance();
                if (view != mainView || (g_far.view != view && factor == 1.0f))
                    return false;
                uint8_t *fog = rdram + ((ctx->r[5].uw[0] + 8u) & 0x1FFFFFFu);
                float start, values[2];
                std::memcpy(&start, rdram + ((view + 0x88u) & 0x1FFFFFFu), 4);
                std::memcpy(values, fog, sizeof(values));
                float end = values[1];
                if (g_far.view == view && end == g_far.drawn[0]) // it ends at the far plane: at the stage's own
                    end = g_far.own[0];
                if (!(end > start)) // none
                    return false;
                if (factor == camera::kNoLimit) // all before it (and no 1 / 0: the variants' w goes through its scale)
                    start = 2.0f * kAllOfTheStage, end = start + 100.0f;
                else
                    start *= factor, end *= factor;
                values[0] = -255.0f / (end - start);
                values[1] = end;
                std::memcpy(fog, values, sizeof(values));
                return false;
            }
            case 0x0010b1f0u: // native site: mul.s f0,f1,f0: a camera's (a0) horizontal tangent, its vertical x the aspect 4/3
            {
                const uint32_t camera = ctx->r[4].uw[0];
                if (ctx->f[0] > 1.5f) // set up for 16:9 before the site above was here (an older save state)
                    ctx->f[0] = 4.0f / 3.0f;
                // The shape: the port's setting (16:9 or 16:10), else the game's own 16:9
                const float wanted = gs::widescreenAspect(), aspect = wanted > 0.0f ? wanted : rdram[kAspectSetting] != 0 ? 16.0f / 9.0f : 0.0f;
                const bool main = camera == mainCamera(rdram);
                // The player's field of view (the Camera tab, issue #27): both of the main camera's tangents, the
                // horizontal here (f1) and the vertical just put on the stack beside it (0x10b1e8).
                if (const float fov = main ? camera::fovScale(rdram) : 1.0f; fov != 1.0f)
                {
                    uint8_t *at = rdram + ((ctx->r[29].uw[0] + 0x1cu) & 0x1FFFFFFu);
                    float vertical;
                    std::memcpy(&vertical, at, 4);
                    vertical *= fov;
                    std::memcpy(at, &vertical, 4);
                    ctx->f[1] *= fov;
                }
                if (main)
                    gs::widenedTo(aspect);
                const bool on = aspect > 0.0f && gs::wideFrame(); // (wanted, and this frame built widened)
                if (main)
                    g_mainWidened = on;
                // the widened tangent for a shape, and the radar's shift with it: half the widening at each side
                // (an eighth of the screen in 16:9: wide / 16; a twelfth in 16:10: wide / 24), less where the HUD is
                // kept within a narrower shape (its ring there: wide x (span - 4:3's width) / 4; none in 4:3)
                const float base = ctx->f[1] * ctx->f[0]; // (before f0 is written below)
                const auto is169 = [](float a) { return std::fabs(a - 16.0f / 9.0f) < 0.01f; };
                const auto widened = [base, is169](float a) { return base * (is169(a) ? 4.0f / 3.0f : a * 0.75f); }; // (16:9: 4/3 exactly, as before)
                const auto shiftFor = [widened, is169](float a, float span) { // (16:9 and 16:10 as before, exactly)
                    if (span == 1.0f && (is169(a) || std::fabs(a - 1.6f) < 0.01f))
                        return widened(a) / (is169(a) ? 16.0f : 24.0f);
                    return widened(a) * (span - (4.0f / 3.0f) / a) / 4.0f;
                };
                const auto sideShift = [shiftFor](float a) { return shiftFor(a, gs::hudSpan(a)); };
                const float wide = widened(on ? aspect : 16.0f / 9.0f);
                ctx->f[0] = on ? wide : base;
                uint32_t view = 0;
                std::memcpy(&view, rdram + ((camera + 0xf4u) & 0x1FFFFFFu), 4);
                constexpr float kShapes[] = {4.0f / 3.0f, 1.6f, 16.0f / 9.0f, 64.0f / 27.0f, 32.0f / 9.0f, 48.0f / 9.0f};
                if (main && view) // the main camera's view holding the radar's shift (issue #50): the picture off centre
                {
                    float shift;
                    std::memcpy(&shift, rdram + ((view + 0x78u) & 0x1FFFFFFu), 4);
                    bool radars = false;
                    if (shift > 0.0f)
                        for (const float a : kShapes)
                            for (const float hud : kShapes) // (the radar's tangent in 4:3 is 2/3, whatever the field of view)
                                radars = radars || (a > 1.5f && hud <= a &&
                                                    std::fabs(shift - (a * 0.5f) * (gs::spanOf(hud, a) - (4.0f / 3.0f) / a) / 4.0f) < 1e-5f);
                    if (radars)
                    {
                        std::memset(rdram + ((view + 0x78u) & 0x1FFFFFFu), 0, 4);
                        if (std::getenv("SHINO_TRACE_FOV"))
                            std::printf("[shino:fov] frame %llu the main view %08x held the radar's shift %g\n",
                                        static_cast<unsigned long long>(bozo::port::vblankCount(rt)), view, shift);
                    }
                }
                // The projection's horizontal shift (view +0x78, read by 0x4377a0). Not while there is no main camera yet: a
                // stage's first one is set up here (0x10ab70) before it is noted as the main one (0x10ab80), and took the
                // radar's shift for good when the frame was a widened one (issue #50).
                if (!main && view && mainCamera(rdram))
                {
                    static std::unordered_map<uint32_t, float> written; // left alone once the game sets its own
                    float shift;
                    std::memcpy(&shift, rdram + ((view + 0x78u) & 0x1FFFFFFu), 4);
                    auto mine = written.find(view);
                    // the port's own: the one it wrote, or (after a save state's load) the widened view's
                    // (or one the port wrote for another shape, of the picture or the HUD: a save state's)
                    bool ours = shift == (mine == written.end() ? 0.0f : mine->second);
                    for (const float a : kShapes)
                        for (const float hud : kShapes)
                            ours = ours || (a > 1.5f && hud <= a && shift == shiftFor(a, gs::spanOf(hud, a)));
                    if (ours)
                    {
                        shift = on ? sideShift(aspect) : 0.0f; // an eighth of the screen in 16:9 (measured: the radar's needle in its ring)
                        std::memcpy(rdram + ((view + 0x78u) & 0x1FFFFFFu), &shift, 4);
                        written[view] = shift;
                    }
                }
                if (static const bool trace = std::getenv("SHINO_TRACE_FOV") != nullptr; trace)
                    std::printf("[shino:fov] frame %llu camera %08x (main %08x) tangent %g%s\n",
                                static_cast<unsigned long long>(bozo::port::vblankCount(rt)), camera, mainCamera(rdram), ctx->f[0],
                                on ? (main ? " widened" : " widened, shifted right") : "");
                return true;
            }
            // A view made current (0x4c1d80: the screen's state, 0x67aab4 its width's tangent x 2, the menus' 2D set by it) is
            // given its 4:3 tangent when the port widened the view (issue #21). The menus' text is drawn through the
            // radar's view, widened by the site above every frame, but the screen's state is copied from it only when the
            // menus are rebuilt (0x172530: the game's Aspect Ratio toggled, a stage's menus made): copied widened, the
            // Settings page's text spread and clipped, its rows shifted right.
            case 0x004c1dd0u: // native site: mul.s f0,f1,f0: 2 x the view's (a0) horizontal tangent (f0, from +0x68)
            {
                const float wanted = gs::widescreenAspect(), aspect = wanted > 0.0f ? wanted : rdram[kAspectSetting] != 0 ? 16.0f / 9.0f : 0.0f;
                float vertical = 0.0f;
                std::memcpy(&vertical, rdram + ((ctx->r[4].uw[0] + 0x6cu) & 0x1FFFFFFu), 4);
                const float base = vertical * (4.0f / 3.0f);
                if (aspect <= 0.0f || base <= 0.0f || std::fabs(ctx->f[0] - base * aspect * 0.75f) > base * 1e-4f)
                    return false;
                ctx->f[0] = ctx->f[1] * base;
                return true;
            }
            // The screen clears (0x447d00: a view's rectangle in 32-pixel columns, colour if its flags' bit 0, depth if
            // bit 1): its GIF tag marked (bit 44, unused by the GIF) so the GS translator draws it natively (one
            // rectangle, shino_gs_state.cpp's clearBegin).
            case 0x00447e3cu: // native site: pcpyld v1,a0,a1: the clear's GIF tag (a1) and its A+D (a0)
            {
                const uint64_t tag = ctx->r[5].ud[0], ad = ctx->r[4].ud[0];
                ctx->r[3].ud[0] = tag | (1ull << 44);
                ctx->r[3].ud[1] = ad;
                return true;
            }
            case 0x0044735cu: // native site: pcpyld a1,v0,a0: a view's (s2) DTHE (a0) and its address (v0), its kind in bits 8-15
            {
                const uint32_t view = ctx->r[18].uw[0], camera = mainCamera(rdram);
                uint32_t mainView = 0;
                if (camera)
                    std::memcpy(&mainView, rdram + ((camera + 0xf4u) & 0x1FFFFFFu), 4);
                const gs::ViewKind kind = view == mainView ? (g_mainWidened ? gs::ViewKind::MainWide : gs::ViewKind::Main)
                                                           : gs::ViewKind::Other;
                const uint64_t dthe = ctx->r[4].ud[0], address = ctx->r[2].ud[0];
                ctx->r[5].ud[0] = dthe | (uint64_t(kind) << 8);
                ctx->r[5].ud[1] = address;
                return true;
            }
            // 0x444e40, the render scheduler's set-up: VIF0 / VIF1 error masks (ERR.ME0, mask the interrupts of
            // VIF codes' I bits). No VIF: reads give 0, writes nothing.
            case 0x00444f38u: // native site: lw a0,0x3820(at): VIF0_ERR
            case 0x00444f54u: // native site: lw a0,0x3820(at): VIF0_ERR
                ctx->r[4].ud[0] = 0;
                return true;
            case 0x00444f4cu: // native site: sw a0,0x3820(at): VIF0_ERR
            case 0x00444f60u: // native site: sw a0,0x3c20(at): VIF1_ERR
                return true;
            // The 3D's VU0 data senders (0x1ec118, 0x21c8a0): CHCR |= TTE, then sceDmaSend(VIF0, a static chain). No
            // VIF0: the CHCR read gives 0 and the write is dropped (libdma's native send completes the transfer), and
            // the chain goes to the port's VU0 where the delay slot of the sceDmaSend call makes its address.
            case 0x001ec2ccu: // native site: lw v1,0(v0): VIF0 CHCR
            case 0x0021c8c8u: // native site: lw v1,0(v0): VIF0 CHCR
                ctx->r[3].ud[0] = 0;
                return true;
            case 0x001ec2dcu: // native site: sw v1,0(v0): VIF0 CHCR
            case 0x0021c8d8u: // native site: sw v1,0(v0): VIF0 CHCR
                return true;
            case 0x001ec2ecu: // native site: addiu a1,a1,0x1500: sceDmaSend's chain
            case 0x0021c8e8u: // native site: addiu a1,a1,0x1a80: sceDmaSend's chain
                ctx->r[5].sd[0] = static_cast<int32_t>(ctx->r[5].uw[0] + (pc == 0x001ec2ecu ? 0x1500u : 0x1a80u));
                vif0Chain(rdram, rt, ctx->r[5].uw[0]);
                return true;
            // 0x443640's frame-end wait (0x443728 to 0x443760): it loops, 32 EE cycles a pass, while the two frame
            // counters gp-0x6810 / gp-0x6814 differ or the flag gp-0x6800 is set (the vblank's handler changes them),
            // calling the idle callback gp-0x6854 each pass when there is one. With none, nothing but an event can end
            // the wait: the clock goes to the next event at once (as the dispatcher idles when every thread waits)
            // instead of hundreds of thousands of passes a frame. SHINO_NO_WAIT_SKIP=1: the loop as it is.
            case 0x00443728u: // native site: lw v1,-0x6810(gp): the frame-end wait's poll
            {
                const uint32_t gp = ctx->r[28].uw[0];
                auto w = [&](uint32_t a) { uint32_t v; std::memcpy(&v, rdram + (a & 0x1FFFFFFu), 4); return v; };
                const uint32_t shown = w(gp - 0x6810u), queued = w(gp - 0x6814u);
                ctx->r[3].sd[0] = static_cast<int32_t>(shown); // the load the site replaces
                ++g_wait.passes;
                const bool waiting = shown != queued || rdram[(gp - 0x6800u) & 0x1FFFFFFu] != 0;
                static const bool skip = std::getenv("SHINO_NO_WAIT_SKIP") == nullptr;
                const bool callback = w(gp - 0x6854u) != 0;
                if (g_owed != 0)
                {
                    // The PC's time the frames before took too long: the fields it is worth pass here, and the game's
                    // frame timer counts them (issue #62).
                    bozo::port::accountCycles(rt, ctx, g_owed);
                    g_charged += std::exchange(g_owed, 0);
                }
                else if (waiting && callback)
                    ++g_wait.withCallback;
                else if (waiting && skip)
                {
                    const uint64_t now = bozo::port::now(rt), next = bozo::port::kernel(rt).nextEvent();
                    if (next > now && next != ~0ull)
                    {
                        bozo::port::accountCycles(rt, ctx, next - now);
                        ++g_wait.skips;
                        g_wait.cycles += next - now;
                    }
                }
                return true;
            }
            // 0x16b8c0(queue a1, source a2, priority a3, kind t0, position t1), the first step of 0x16b3a0, the push of a
            // stimulus into a guard's brain (its three queues at +0x394, +0x3a4, +0x3b4, from which the brain takes its
            // target): it refreshes the queue's record of that source and answers 1 when there was one, and the push then
            // adds nothing. The Unseen cheat answers 1 for the player: no new stimulus of his reaches a guard's brain (a
            // refresh calls sceVu0CopyVector, so its argument registers are gone here: only a record already queued, from
            // before the cheat, is refreshed). SHINO_TRACE_STIMULI=1: each new stimulus and the push's callers.
            case 0x0016b93cu: // native site: ld ra,0(sp): the stimulus update's return
            {
                std::memcpy(&ctx->r[31].ud[0], rdram + (ctx->r[29].uw[0] & 0x1FFFFFFu), 8);
                if (ctx->r[2].uw[0] != 0)
                    return true;
                const uint32_t source = ctx->r[6].uw[0];
                const bool hidden = cheats::hidesSource(rdram, source, 0);
                if (static const bool trace = std::getenv("SHINO_TRACE_STIMULI") != nullptr; trace)
                {
                    // The push's caller (0x16b3a0 keeps ra at +0x70 of its 0xc0 frame) and, through 0x16b790 (ra at +0x60
                    // of 0x80), the one above.
                    auto w = [&](uint32_t a) { uint32_t v; std::memcpy(&v, rdram + (a & 0x1FFFFFFu), 4); return v; };
                    float at[3];
                    std::memcpy(at, rdram + (ctx->r[9].uw[0] & 0x1FFFFFFu), sizeof at);
                    const uint32_t sp = ctx->r[29].uw[0], caller = w(sp + 0x10 + 0x70), above = w(sp + 0xd0 + 0x60);
                    std::printf("[shino:stimulus] queue %x source %x priority %d kind %d at %.1f %.1f %.1f%s from %x, %x vblank "
                                "%llu\n", ctx->r[5].uw[0], source, ctx->r[7].sw[0], ctx->r[8].sw[0], at[0], at[1], at[2],
                                hidden ? " hidden" : "", caller, above, (unsigned long long)bozo::port::vblankCount(rt));
                }
                if (hidden)
                    ctx->r[2].ud[0] = 1;
                return true;
            }
            // 0x373c40(mission, event, flag): the mission's event (its byte +0x50, what the script's GetEventTiming reads:
            // its start, the target found, the item delivered, the player dead...). SHINO_TRACE_MISSION_EVENTS=1: each.
            case 0x00373c54u: // native site: sb s1,0x50(a0): the mission's event
            {
                rdram[(ctx->r[4].uw[0] + 0x50u) & 0x1FFFFFFu] = static_cast<uint8_t>(ctx->r[17].uw[0]);
                if (static const bool trace = std::getenv("SHINO_TRACE_MISSION_EVENTS") != nullptr; trace)
                    std::printf("[shino:mission] event %u (flag %u) from %x vblank %llu%c", ctx->r[17].uw[0] & 0xffu,
                                ctx->r[6].uw[0], ctx->r[31].uw[0], (unsigned long long)bozo::port::vblankCount(rt), 10);
                return true;
            }
            // 0x180470(manager, state): the mission flow's state machine (+0xc its state, 23 of them; some raise the
            // mission's event through 0x2f7bf0). SHINO_TRACE_MISSION_EVENTS=1: each change too.
            case 0x00180484u: // native site: sw a1,0xc(a0): the mission flow's state
            {
                const uint32_t at = (ctx->r[4].uw[0] + 0xcu) & 0x1FFFFFFu;
                if (static const bool trace = std::getenv("SHINO_TRACE_MISSION_EVENTS") != nullptr; trace)
                {
                    uint32_t old;
                    std::memcpy(&old, rdram + at, 4);
                    std::printf("[shino:mission] %x state %u -> %u from %x vblank %llu%c", ctx->r[4].uw[0], old,
                                ctx->r[5].uw[0], ctx->r[31].uw[0], (unsigned long long)bozo::port::vblankCount(rt), 10);
                }
                std::memcpy(rdram + at, &ctx->r[5].uw[0], 4);
                g_missionFlowState.store(ctx->r[5].uw[0]);
                return true;
            }
            // The player's character (shino_play_as.h). A mission's characters are asked for (0x14e110), waited for
            // (0x14d6b0, 0x14d830), given their sounds (0x14e260) and made (0x14e360) one entry at a time; the player's
            // reads whose looks he has (0x62a006: the game's own "Goh Model Change" and its hidden clothes, chosen in the
            // Hideout and saved), then asks 0x2f80a0 for a character to be instead (the game's own: the bear and 337).
            case 0x001be978u: // native site: slti at,s0,0x28: a place in the queue of files to read (40)?
                // The main thread looks again and again while the queue is full (a character's 300 motions). The file
                // thread sleeps between its looks at the drive, on the real clock in a window, while the game's ran
                // ahead at the speed of the loop: 600 fields without a frame, a frozen game's sign, in two seconds, and
                // its alarm could be lost (BozoEngine up to 0.7.119). Here the loop rests, and its time is the real one.
                ctx->r[1].ud[0] = ctx->r[16].sd[0] < 0x28;
                if (!ctx->r[1].ud[0] && rt->port && rt->port->realTime())
                {
                    const auto from = std::chrono::steady_clock::now();
                    std::this_thread::sleep_for(std::chrono::microseconds(500));
                    const auto rested = std::chrono::steady_clock::now() - from;
                    bozo::port::accountCycles(rt, ctx, uint64_t(double(std::chrono::nanoseconds(rested).count()) * 0.294912));
                }
                return true;
            case 0x001bea9cu: // native site: addiu v0,v0,1: the queue's length, a file added to it
                // The game wakes the file thread when the length was 0 at its look before the file was copied in
                // (0x1be974). The thread could end its last file since then and sleep (the engine lets it run even with
                // the game's interrupts off): nothing woke it again, and the load never ended. The length now decides.
                if (ctx->r[2].sd[0] == 0)
                    ctx->r[16].ud[0] = 0;
                ctx->r[2].sd[0] = static_cast<int32_t>(ctx->r[2].uw[0] + 1u);
                return true;
            case 0x0014dcb4u: // native site: lw v0,0x88(a0): a mission asks for its characters
                play_as::missionLoads(rdram);
                std::memcpy(&ctx->r[2].uw[0], rdram + ((ctx->r[4].uw[0] + 0x88u) & 0x1FFFFFFu), 4);
                ctx->r[2].sd[0] = static_cast<int32_t>(ctx->r[2].uw[0]);
                return true;
            // A mission whose author fixed its character (flag 0x10: the editor's own) goes straight to Goh: not when the
            // player chose another.
            case 0x0014d750u: // native site: andi v0,v0,0x10: the mission's character fixed
            case 0x0014d8bcu: // native site: andi v0,v0,0x10: the mission's character fixed
            case 0x0014e1f0u: // native site: andi v0,v0,0x10: the mission's character fixed
            case 0x0014e2e4u: // native site: andi v0,v0,0x10: the mission's character fixed
                ctx->r[2].ud[0] = play_as::chosen() ? 0u : ctx->r[2].uw[0] & 0x10u;
                return true;
            case 0x0014ebacu: // native site: andi v1,v1,0x10: the mission's character fixed
                ctx->r[3].ud[0] = play_as::chosen() ? 0u : ctx->r[3].uw[0] & 0x10u;
                return true;
            // The player's strength when he is another: by default the table's own (row -1); the port keeps the row of the
            // one he stands for (0 Goh, 1 Kinu), whose health and force grow with the story.
            case 0x0014ec04u: // native site: addiu s0,zero,-1: the player's row in the strength table
            {
                int16_t kinu;
                std::memcpy(&kinu, rdram + 0x629ffcu, 2);
                ctx->r[16].sd[0] = play_as::chosen() ? (kinu ? 1 : 0) : -1;
                return true;
            }
            case 0x0014d770u: // native site: lh s1,-0x5ffa(v0): the player's looks
            case 0x0014e210u: // native site: lh s1,-0x5ffa(v0): the player's looks
            case 0x0014e304u: // native site: lh s1,-0x5ffa(v0): the player's looks
            case 0x0014ebdcu: // native site: lh s1,-0x5ffa(v0): the player's looks
            case 0x0031ae64u: // native site: lh s1,-0x5ffa(v0): the player's looks (a guard who sees him: another's hide Goh)
            {
                int16_t own;
                std::memcpy(&own, rdram + 0x62a006u, 2);
                ctx->r[17].sd[0] = play_as::looks(own);
                return true;
            }
            case 0x003698e8u: // native site: lh v0,-0x5ffa(v0): the player's looks (what the characters' minds need)
            {
                int16_t own;
                std::memcpy(&own, rdram + 0x62a006u, 2);
                ctx->r[2].sd[0] = play_as::looks(own);
                return true;
            }
            case 0x002f8110u: // native site: move v0,s0: the character to be instead (0: none)
                ctx->r[2].ud[0] = ctx->r[16].uw[0] ? ctx->r[16].uw[0] : play_as::character();
                return true;
            // 0x326860, the movie player's vblank handler: CSR.FIELD (bit 13) picks the field's half offset.
            case 0x00326880u: // native site: ld v0,0x1000(v0): CSR
                ctx->r[2].ud[0] = (bozo::port::vblankCount(rt) & 1u) << 13;
                if (static const bool trace = std::getenv("SHINO_TRACE_MOVIE") != nullptr; trace && bozo::port::vblankCount(rt) % 25 == 0)
                {
                    // The movie's audio feed (0x672540): +0 state, +0x38 EE ring bytes, +0x44 IOP buffer, +0x48 its
                    // size, +0x4c write position, +0x54 bytes sent; the display flag gp-0x6a7c.
                    const uint8_t *ram = rdram;
                    auto w = [&](uint32_t a) { uint32_t v; std::memcpy(&v, ram + a, 4); return v; };
                    const uint32_t s = 0x672540u;
                    std::printf("[shino:movie] vblank %llu state=%u ring=%x iop=%x size=%x pos=%x sent=%x display=%u\n",
                                (unsigned long long)bozo::port::vblankCount(rt), w(s), w(s + 0x38), w(s + 0x44), w(s + 0x48),
                                w(s + 0x4c), w(s + 0x54), w(0x62c770u - 0x6a7cu));
                }
                return true;
            default:
                return false;
            }
        }
    } // namespace

    uint32_t missionFlowState() { return g_missionFlowState.load(); }
    bool moviePlaying() { return g_moviePlaying; }

    bool fps60()
    {
        static const bool on = !(std::getenv("SHINO_60FPS") && *std::getenv("SHINO_60FPS") == '0');
        return on;
    }

    void owe(uint64_t cycles) { g_owed += cycles; }
    bool owing() { return g_owed != 0; }
    uint64_t chargedCycles() { return g_charged; }

    void reportWait()
    {
        std::printf("[shino:wait] frame-end wait: %llu passes, %llu went to the next event (%llu cycles), %llu with an idle "
                    "callback\n", (unsigned long long)g_wait.passes, (unsigned long long)g_wait.skips,
                    (unsigned long long)g_wait.cycles, (unsigned long long)g_wait.withCallback);
    }

    void install(Runtime &, bozo::port::Registry &r)
    {
        // 0x4454a0, the game's path reset (from 0x44ff70, the graphics init): it resets VIF1, VIF0 and the GIF through
        // their FBRST / CTRL registers and the VUs through VI28 (cfc2/ctc2 FBRST), then calls sceGsResetPath and
        // sceDmaReset, both no-ops natively. There is no VIF, GIF or VU to reset.
        r.registerFunction(0x4454a0, returnZero);
        r.registerFunction(0x112d60, characterEvent);
        r.registerFunction(0x2f8b60, gardenIntruders);
        r.registerFunction(0x2f8b70, setGardenIntruders);
        installRender(r);
        r.nativeGraphics(&nativeInstruction);
    }
} // namespace shino
