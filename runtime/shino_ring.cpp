// The ring of characters (shino_ring.h): the models read by shino_models.h, posed here and drawn by the native renderer
// after the game's frame, into it, with a depth of their own.
#include "shino_ring.h"
#include "shino_models.h"
#include "shino_play_as.h"
#include "shino_port.h"

#include "bozo/render/renderer.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>
#include <vector>

namespace shino::ring
{
    namespace
    {
        using bozo::render::Material;
        using RenderVertex = bozo::render::Vertex;
        constexpr float kPi = 3.14159265f;

        // Each one's place on the ring, as wide as he is (the models' units: a man is about 17 high).
        float widthOf(int number)
        {
            switch (number)
            {
            case 15: case 286: return 17.0f; // Kabuto, Taraba
            case 260: return 16.0f;          // the Barbarian Chieftain
            case 320: return 26.0f;          // the bear
            case 12: case 18: return 13.0f;  // Uzumushi, Gamuran
            default: return 11.0f;
            }
        }
        // How much of him the view takes: his height, more for the widest.
        float sizeOf(int number)
        {
            switch (number)
            {
            case 15: case 286: return 24.0f;
            case 320: return 21.5f;
            case 260: return 19.0f;
            default: return 17.5f;
            }
        }

        // ---- The models, loaded on a thread of their own ---------------------------------------------------------------
        struct Slot
        {
            std::shared_ptr<const models::Character> character;
            bool tried = false;
        };
        struct Loading
        {
            std::mutex lock; // slots, wanted
            std::vector<Slot> slots;
            int from = 0; // the nearest to this one first
            std::jthread thread;
        } g_loading;

        void loadAll(std::stop_token stop)
        {
            const auto list = play_as::characters();
            const auto started = std::chrono::steady_clock::now();
            while (!stop.stop_requested())
            {
                int next = -1;
                {
                    std::lock_guard guard(g_loading.lock);
                    const int n = int(g_loading.slots.size());
                    for (int away = 0; away <= n / 2 && next < 0; ++away)
                        for (const int way : {1, -1})
                            if (const int i = ((g_loading.from + away * way) % n + n) % n; next < 0 && !g_loading.slots[size_t(i)].tried)
                                next = i;
                }
                if (next < 0)
                {
                    if (std::getenv("SHINO_TRACE_RING")) // how long it took
                        std::printf("[shino:ring] all loaded in %.0f ms\n",
                                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count());
                    return;
                }
                const int number = list[size_t(next)].number;
                auto made = models::load(number < 0 ? 0 : number); // (the game's own: Goh, 0)
                std::lock_guard guard(g_loading.lock);
                g_loading.slots[size_t(next)] = {std::move(made), true};
            }
        }

        // ---- The ring --------------------------------------------------------------------------------------------------
        struct Ring
        {
            std::vector<float> angle; // of each place, from the first one's
            float radius = 0;
            int front = 0;
            float turned = 0, target = 0; // the ring's turn: the front one's angle, on its way
            float size = 17.5f;           // the view's
            float clock = 0;
            uint32_t closed = 0; // frames since the page went
            bool open = false;
            // They come in from the front one outwards, a few a frame: all at once, their textures' way to the GPU held the
            // picture for a tenth of a second.
            int opened = 0;               // the front one then
            int shown = 0;                // how far from him they are drawn
        } g;

        void place()
        {
            if (!g.angle.empty())
                return;
            const auto list = play_as::characters();
            float around = 0;
            for (const auto &c : list)
                around += widthOf(c.number);
            g.radius = around / (2 * kPi);
            float at = 0, before = 0;
            for (size_t i = 0; i < list.size(); ++i)
            {
                const float half = widthOf(list[i].number) / 2;
                at += i ? before + half : 0;
                before = half;
                g.angle.push_back(at / around * 2 * kPi);
            }
        }

        // ---- Drawing ---------------------------------------------------------------------------------------------------
        struct View
        {
            float width, height, xs; // the frame's GS pixels, the narrowing
            float focal = 640.0f;    // of the 640 x 480 picture
            float pitch = 0.13f, eyeY = 0, eyeZ = 0;
            float depthMax = 16777215.0f;
        };
        // A character's place to the camera (rows, as the models'): turned by `yaw`, at (x, y, z), the camera at (0, eyeY,
        // eyeZ) looking down by the pitch towards -z.
        models::Matrix toCamera(const View &v, float yaw, float x, float y, float z)
        {
            const float c = std::cos(yaw), s = std::sin(yaw), cp = std::cos(v.pitch), sp = std::sin(v.pitch);
            models::Matrix world;
            world.m = {{{c, 0, -s}, {0, 1, 0}, {s, 0, c}, {x, y - v.eyeY, z - v.eyeZ}}};
            models::Matrix r;
            for (int i = 0; i < 4; ++i)
            {
                const auto &w = world.m[size_t(i)];
                r.m[size_t(i)] = {w[0], w[1] * cp - w[2] * sp, w[1] * sp + w[2] * cp}; // (z: towards the camera)
            }
            return r;
        }
        constexpr float kNear = 4.0f, kFar = 600.0f;
        // The same to the screen (the renderer's columns): x, y in GS pixels, the depth the GS's way (nearer: larger).
        void toScreen(const View &v, const models::Matrix &m, float out[16])
        {
            const float fx = v.focal * v.width / 640.0f * v.xs, fy = v.focal * v.height / 480.0f;
            const float a = v.depthMax * 0.96f / (1 / kNear - 1 / kFar), b = v.depthMax * 0.02f - a / kFar;
            for (int i = 0; i < 4; ++i)
            {
                const auto &r = m.m[size_t(i)];
                const float w = -r[2], one = i == 3 ? 1.0f : 0.0f;
                out[4 * i + 0] = r[0] * fx + w * v.width * 0.5f;
                out[4 * i + 1] = -r[1] * fy + w * v.height * 0.5f;
                out[4 * i + 2] = b * w + a * one;
                out[4 * i + 3] = w;
            }
        }

        constexpr uint32_t rgb(uint32_t r, uint32_t gr, uint32_t b, uint32_t a = 0x80) { return r | gr << 8 | b << 16 | a << 24; }
        constexpr uint32_t kDark = rgb(0x12, 0x09, 0x0B); // where the ring goes: the fog's colour

        Material plain()
        {
            Material m;
            m.textured = false;
            m.directColour = true;
            m.blend = Material::Blend::Opaque;
            m.alphaBlend = false;
            return m;
        }

        // The paused picture covered, its depth with it: dark, a little light behind the ring.
        void drawBack(const View &v)
        {
            Material m = plain();
            m.depthTest = false; // (written: the farthest)
            static const float kIdentity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
            struct Band
            {
                float y;
                uint32_t colour;
            };
            static constexpr Band kBands[] = {{0, rgb(0x04, 0x02, 0x03)}, {150, kDark}, {215, rgb(0x2A, 0x10, 0x13)}, {260, kDark}, {480, rgb(0x05, 0x03, 0x04)}};
            std::vector<RenderVertex> quads;
            for (size_t i = 0; i + 1 < std::size(kBands); ++i)
            {
                RenderVertex a, b, c, d;
                a.x = c.x = 0;
                b.x = d.x = v.width;
                a.y = b.y = kBands[i].y * v.height / 480.0f;
                c.y = d.y = kBands[i + 1].y * v.height / 480.0f;
                a.rgba = b.rgba = kBands[i].colour;
                c.rgba = d.rgba = kBands[i + 1].colour;
                quads.insert(quads.end(), {a, b, d, a, d, c});
            }
            auto &renderer = bozo::render::Renderer::instance();
            renderer.setKey(0);
            renderer.draw(m, kIdentity, quads.data(), uint32_t(quads.size()), nullptr);
        }

        // How far into the dark at a distance from the camera (1: not at all).
        float light(float distance, float front)
        {
            return std::clamp(1.0f - (distance - front - 4.0f) / (g.radius * 1.7f), 0.16f, 1.0f);
        }

        // The floor: the ring they stand on, and a shadow under each.
        void drawFloor(const View &v, float front)
        {
            Material m = plain();
            m.blend = Material::Blend::Alpha;
            m.alphaBlend = true;
            m.depthTest = m.depthWrite = false;
            m.fog = true;
            m.fogColour = kDark & 0xFFFFFFu;
            std::vector<RenderVertex> band;
            constexpr int kSteps = 160;
            const auto point = [&](float radius, float angle, uint32_t colour) {
                RenderVertex p;
                p.x = std::sin(angle) * radius;
                p.z = std::cos(angle) * radius;
                p.rgba = colour;
                p.fog = light(std::hypot(p.x, v.eyeZ - p.z), front);
                return p;
            };
            struct Line
            {
                float from, to;
                uint32_t inner, outer;
            };
            const float r = g.radius;
            const Line lines[] = {{r - 16, r - 7, rgb(0x30, 0x14, 0x17, 0x00), rgb(0x30, 0x14, 0x17, 0x50)},
                                  {r - 7, r + 7, rgb(0x30, 0x14, 0x17, 0x50), rgb(0x3C, 0x18, 0x1C, 0x60)},
                                  {r + 7, r + 7.5f, rgb(0x98, 0x1C, 0x2A), rgb(0x98, 0x1C, 0x2A)},
                                  {r + 7.5f, r + 16, rgb(0x3C, 0x18, 0x1C, 0x50), rgb(0x3C, 0x18, 0x1C, 0x00)}};
            for (const Line &l : lines)
                for (int i = 0; i < kSteps; ++i)
                {
                    const float a0 = 2 * kPi * float(i) / kSteps, a1 = 2 * kPi * float(i + 1) / kSteps;
                    const RenderVertex a = point(l.from, a0, l.inner), b = point(l.to, a0, l.outer), c = point(l.to, a1, l.outer),
                                       d = point(l.from, a1, l.inner);
                    if (std::max({a.z, b.z, c.z, d.z}) > v.eyeZ - kNear * 2)
                        continue; // beside or behind the camera
                    band.insert(band.end(), {a, b, c, a, c, d});
                }
            float matrix[16];
            toScreen(v, toCamera(v, 0, 0, 0, 0), matrix);
            auto &renderer = bozo::render::Renderer::instance();
            renderer.setKey(0);
            renderer.draw(m, matrix, band.data(), uint32_t(band.size()), nullptr);
        }
        void drawShadow(const float matrix[16], float width, uint32_t strength)
        {
            Material m = plain();
            m.blend = Material::Blend::Alpha;
            m.alphaBlend = true;
            m.depthTest = m.depthWrite = false;
            std::array<RenderVertex, 3 * 24> fan;
            for (int i = 0; i < 24; ++i)
            {
                fan[size_t(i) * 3].rgba = strength << 24;
                for (int k = 0; k < 2; ++k)
                {
                    const float a = 2 * kPi * float(i + k) / 24;
                    fan[size_t(i) * 3 + 1 + size_t(k)].x = std::cos(a) * width * 0.5f;
                    fan[size_t(i) * 3 + 1 + size_t(k)].z = std::sin(a) * width * 0.5f;
                }
            }
            bozo::render::Renderer::instance().draw(m, matrix, fan.data(), uint32_t(fan.size()), nullptr);
        }

        uint64_t mix(uint64_t h, uint64_t x)
        {
            h = (h ^ x) * 0x9E3779B97F4A7C15ull;
            return h ^ (h >> 29);
        }

        // One character, posed: each vertex by its bones, lit from the camera's upper left (and a little from behind), his
        // see-through meshes after the others.
        void drawCharacter(const models::Character &c, const float matrix[16], float yaw, float at, float fog,
                           float bright, uint64_t key)
        {
            static std::vector<std::vector<models::Matrix>> bones;
            static std::vector<RenderVertex> posed, out;
            static std::vector<uint64_t> ids;
            models::pose(c, at, bones);
            auto &renderer = bozo::render::Renderer::instance();
            const bool between = renderer.frameRate() != 0;
            renderer.setKey(between ? key : 0u);
            // The lights in the character's own space (he is turned by the yaw).
            const float cy = std::cos(yaw), sy = std::sin(yaw);
            const auto turned = [&](float x, float y, float z) { return std::array<float, 3>{x * cy - z * sy, y, x * sy + z * cy}; };
            const std::array<float, 3> front = turned(-0.42f, 0.50f, 0.757f), rim = turned(0.75f, 0.35f, -0.56f);
            uint32_t mesh = 0;
            for (const bool clear : {false, true})
                for (size_t p = 0; p < c.parts.size(); ++p)
                    for (const models::Mesh &m : c.parts[p].meshes)
                    {
                        ++mesh;
                        if (m.clear != clear || m.triangles.empty())
                            continue;
                        posed.resize(m.vertices.size());
                        for (size_t i = 0; i < m.vertices.size(); ++i)
                        {
                            const models::Vertex &v = m.vertices[i];
                            float x = 0, y = 0, z = 0, nx = 0, ny = 0, nz = 0;
                            for (int k = 0; k < 4; ++k)
                            {
                                const float w = v.weight[size_t(k)];
                                if (w == 0)
                                    continue;
                                const auto &b = bones[p][v.bone[size_t(k)]].m;
                                x += w * (v.x * b[0][0] + v.y * b[1][0] + v.z * b[2][0] + b[3][0]);
                                y += w * (v.x * b[0][1] + v.y * b[1][1] + v.z * b[2][1] + b[3][1]);
                                z += w * (v.x * b[0][2] + v.y * b[1][2] + v.z * b[2][2] + b[3][2]);
                                nx += w * (v.nx * b[0][0] + v.ny * b[1][0] + v.nz * b[2][0]);
                                ny += w * (v.nx * b[0][1] + v.ny * b[1][1] + v.nz * b[2][1]);
                                nz += w * (v.nx * b[0][2] + v.ny * b[1][2] + v.nz * b[2][2]);
                            }
                            const float n = 1 / std::max(std::sqrt(nx * nx + ny * ny + nz * nz), 1e-6f);
                            const float lit = std::max(0.0f, (nx * front[0] + ny * front[1] + nz * front[2]) * n);
                            const float back = std::max(0.0f, (nx * rim[0] + ny * rim[1] + nz * rim[2]) * n);
                            const auto shade = [&](float ambient, float key_, float rim_) {
                                return uint32_t(std::clamp((ambient + key_ * lit + rim_ * back) * bright * 128.0f, 0.0f, 255.0f));
                            };
                            RenderVertex &o = posed[i];
                            o.x = x;
                            o.y = y;
                            o.z = z;
                            o.u = v.u;
                            o.v = v.v;
                            o.fog = fog;
                            o.rgba = rgb(shade(0.50f, 0.78f, 0.70f), shade(0.48f, 0.75f, 0.42f), shade(0.50f, 0.71f, 0.40f));
                        }
                        out.clear();
                        ids.clear();
                        for (const uint32_t i : m.triangles)
                            out.push_back(posed[i]);
                        Material mat;
                        mat.textured = m.texture != nullptr;
                        mat.tex0 = m.texture ? m.texture->key : 0;
                        mat.fog = true;
                        mat.fogColour = kDark & 0xFFFFFFu;
                        mat.alphaBlend = clear;
                        mat.blend = clear ? Material::Blend::Alpha : Material::Blend::Opaque;
                        mat.alphaTest = clear;
                        mat.alphaRef = 0x28;
                        mat.mipmap.levels = 4;
                        mat.mipmap.linearLevels = true;
                        if (between)
                        {
                            for (size_t t = 0; t < m.triangles.size() / 3; ++t)
                                ids.push_back(mix(mix(key, mesh), t) | 1u);
                            renderer.drawTracked(mat, matrix, out.data(), uint32_t(out.size()), m.texture, ids.data());
                        }
                        else
                            renderer.draw(mat, matrix, out.data(), uint32_t(out.size()), m.texture);
                    }
        }
    } // namespace

    void open()
    {
        place();
        g.front = play_as::indexOf(play_as::choice().character);
        g.turned = g.target = g.angle[size_t(g.front)];
        g.size = sizeOf(play_as::characters()[size_t(g.front)].number);
        g.open = true;
        g.opened = g.front;
        g.shown = 0;
        g.closed = 0;
        std::lock_guard guard(g_loading.lock);
        g_loading.from = g.front;
        if (g_loading.slots.empty())
        {
            g_loading.slots.resize(play_as::characters().size());
            g_loading.thread = std::jthread(loadAll); // (one before has ended: its slots were let go after it)
        }
    }

    void turn(int way)
    {
        const int n = int(g.angle.size());
        if (n == 0 || way == 0)
            return;
        g.front = (g.front + way + n) % n;
        const float to = g.angle[size_t(g.front)]; // the short way round, on from where it was going
        g.target += std::remainder(to - g.target, 2 * kPi);
        std::lock_guard guard(g_loading.lock);
        g_loading.from = g.front;
    }
    int front() { return g.front; }

    void draw(float width, float height, float narrow, float depthMax)
    {
        if (!g.open)
            return;
        const float frame = 1.0f / (fps60() ? 60.0f : 25.0f);
        g.clock += frame;
        const float ease = 1 - std::exp(-frame * 9.0f);
        g.turned += (g.target - g.turned) * ease;
        const auto list = play_as::characters();
        g.size += (sizeOf(list[size_t(g.front)].number) - g.size) * ease;

        View v;
        v.width = width;
        v.height = height;
        v.xs = narrow;
        v.depthMax = depthMax;
        // The front one between the pages' names and his own: his feet at y 338 of the 480, `size` units up at y 96.
        const float distance = v.focal * g.size / 242.0f;
        const float down = std::atan((338.0f - 240.0f) / v.focal); // his feet's line under the view's centre one
        v.eyeZ = g.radius + 5.0f + distance;
        v.eyeY = distance * std::tan(v.pitch + down);

        drawBack(v);
        drawFloor(v, distance);

        std::vector<std::shared_ptr<const models::Character>> characters;
        {
            std::lock_guard guard(g_loading.lock);
            for (const Slot &s : g_loading.slots)
                characters.push_back(s.character);
        }
        struct One
        {
            size_t i;
            float angle, x, z, distance, forward;
        };
        std::vector<One> shown;
        const float edge = 320.0f / narrow / v.focal; // the picture's side, a unit away
        for (size_t i = 0; i < characters.size(); ++i)
        {
            const int n = int(characters.size()), away = std::abs(int(i) - g.opened);
            if (!characters[i] || std::min(away, n - away) > g.shown)
                continue;
            const float angle = std::remainder(g.angle[i] - g.turned, 2 * kPi);
            // The one coming to the front takes a step out of the ring.
            const float forward = std::clamp(1.0f - std::abs(angle) * g.radius / 11.0f, 0.0f, 1.0f), r = g.radius + 5.0f * forward;
            const One one{i, angle, std::sin(angle) * r, std::cos(angle) * r, v.eyeZ - std::cos(angle) * r, forward};
            if (one.distance < kNear * 2 || std::abs(one.x) - widthOf(list[i].number) > one.distance * edge)
                continue;
            shown.push_back(one);
        }
        ++g.shown;
        std::sort(shown.begin(), shown.end(), [](const One &a, const One &b) { return a.distance > b.distance; }); // the farthest first: hair
        for (const One &one : shown)
        {
            // Turned a little to where the light comes from, all of them outwards.
            const float yaw = one.angle - 0.22f * one.forward;
            float matrix[16];
            toScreen(v, toCamera(v, yaw, one.x, 0, one.z), matrix);
            const float fog = light(std::hypot(one.x, one.distance), distance);
            bozo::render::Renderer::instance().setKey(0);
            drawShadow(matrix, widthOf(list[one.i].number) * 0.95f, uint32_t(0x60 * fog));
            drawCharacter(*characters[one.i], matrix, yaw, g.clock * 60.0f + float(one.i) * 37.0f, fog, 0.80f + 0.38f * one.forward,
                          mix(0x52494E4743484152ull, one.i + 1));
        }
        bozo::render::Renderer::instance().setKey(0);
    }

    void close()
    {
        if (g.open)
            g.closed = 0;
        g.open = false;
    }
    void idle()
    {
        if (g.open || g_loading.slots.empty() || ++g.closed < 600)
            return;
        end(); // (loads take a fraction of a second: long over by now)
        g_loading.slots.clear();
    }
    void end()
    {
        g_loading.thread.request_stop();
        if (g_loading.thread.joinable())
            g_loading.thread.join();
    }
}
