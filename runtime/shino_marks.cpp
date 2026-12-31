// The blood kept longer than the game keeps it (shino_marks.h).
#include "shino_marks.h"

#include "shino_camera.h"
#include "shino_port.h"
#include "bozo/ee/dispatcher.h"
#include "bozo/state.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <vector>

namespace shino::marks
{
    namespace
    {
        constexpr uint32_t kRam = 0x2000000u, kShowBlood = 0x64FECAu;
        // The game's pools: 16 bytes (how many, the next one's place), four records, and what its draw reads after them.
        constexpr uint32_t kHead = 0x10u, kRecords = 4u, kTail = 0x10u, kLargest = 0x70u;
        struct Layout
        {
            uint32_t record, alpha, draw; // a record's size, its alpha's place; the pool's draw function
            float fade;                   // the alpha's fall in a frame of the console's
            size_t most;
        };
        constexpr Layout kLayouts[2] = {{0x60u, 0x48u, 0x1d9a20u, 3.0f, 128}, {0x70u, 0x58u, 0x1dbff0u, 4.0f, 64}};
        struct Mark
        {
            std::array<uint8_t, kLargest> record;
            float age; // in frames of the console's (25 a second)
            float left; // its alpha, as it fades
            uint32_t fading;
        };
        static_assert(sizeof(Mark) == kLargest + 12u);
        std::vector<Mark> g_kept[2];
        bool g_drawing = false;

        float lifetime() // in frames of the console's
        {
            switch (camera::options().blood)
            {
            case camera::Stay::Minute: return 60.0f * 25.0f;
            case camera::Stay::Mission: return 1e30f;
            default: return 0.0f;
            }
        }
        uint32_t object(const Mark &m) // a running mark's (0: the world)
        {
            uint32_t o;
            std::memcpy(&o, m.record.data(), 4);
            return o;
        }
    }

    bool keeping() { return camera::options().blood != camera::Stay::Game; }

    void take(const uint8_t *rdram, uint32_t record, Kind kind)
    {
        const Layout &l = kLayouts[kind];
        record &= kRam - 1u;
        if (record + l.record > kRam)
            return;
        Mark m{};
        std::memcpy(m.record.data(), rdram + record, l.record);
        std::memcpy(&m.left, m.record.data() + l.alpha, 4);
        std::vector<Mark> &kept = g_kept[kind];
        if (kept.size() >= l.most) // no room: the oldest one goes
            kept.erase(kept.begin());
        kept.push_back(m);
    }

    void step(Kind kind, float frames)
    {
        std::vector<Mark> &kept = g_kept[kind];
        if (kept.empty())
            return;
        const Layout &l = kLayouts[kind];
        const float life = lifetime();
        // The oldest ones fade before the list is full: the last eighth of it is for them.
        size_t over = kept.size() > l.most - l.most / 8 ? kept.size() - (l.most - l.most / 8) : 0;
        for (Mark &m : kept)
        {
            m.age += frames;
            if (m.age >= life || over > 0)
                m.fading = 1;
            if (over > 0)
                --over;
            if (m.fading)
                m.left -= l.fade * frames;
        }
        std::erase_if(kept, [](const Mark &m) { return !(m.left > 0.0f); });
    }

    void draw(uint8_t *rdram, const R5900Context *ctx, Runtime *rt, uint32_t pool, Kind kind)
    {
        const std::vector<Mark> &kept = g_kept[kind];
        if (g_drawing || kept.empty() || rdram[kShowBlood] == 0)
            return;
        const Layout &l = kLayouts[kind];
        const uint32_t size = kHead + kRecords * l.record + kTail;
        pool &= kRam - 1u;
        const uint32_t stack = ((ctx->r[29].uw[0] & (kRam - 1u) & ~0xFu) - 0x200u), end = l.draw + 0x14u;
        if (pool + size > kRam || stack < 0x100000u || stack + size > kRam)
            return;
        bool overridden = false;
        const RecompiledFunction function = rt->functions.callTarget(l.draw, overridden);
        if (!function || overridden)
            return;
        g_drawing = true;
        // The game's draw function on a pool of the port's, on the stack below its own: four marks at a time.
        for (size_t at = 0; at < kept.size(); at += kRecords)
        {
            uint8_t *const to = rdram + stack;
            std::memcpy(to, rdram + pool, size);
            const uint32_t count = uint32_t(std::min<size_t>(kRecords, kept.size() - at));
            std::memset(to + kHead, 0, kRecords * l.record);
            std::memcpy(to, &count, 4);
            for (uint32_t i = 0; i < count; ++i)
            {
                const Mark &m = kept[at + i];
                uint8_t *const record = to + kHead + i * l.record;
                std::memcpy(record, m.record.data(), l.record);
                std::memcpy(record + l.alpha, &m.left, 4);
            }
            R5900Context c = *ctx;
            c.r[29].ud[0] = stack - 0x10u, c.r[31].ud[0] = end, c.r[4].ud[0] = stack;
            c.cycleLimit = ~0ull;
            c.pc = l.draw;
            function(rdram, &c, rt);
            if (c.pc != end || c.leaving)
                break;
        }
        g_drawing = false;
    }

    void clear(Kind kind) { g_kept[kind].clear(); }
    void detach(uint32_t gone)
    {
        if (gone != 0)
            std::erase_if(g_kept[Running], [gone](const Mark &m) { return object(m) == gone; });
    }
    void forget()
    {
        for (std::vector<Mark> &kept : g_kept)
            kept.clear();
    }
    void serialize(bozo::state::Archive &a)
    {
        a.begin("marks");
        for (int kind = 0; kind < 2; ++kind)
        {
            std::vector<Mark> &kept = g_kept[kind];
            uint32_t count = uint32_t(kept.size());
            a.raw(&count, 4);
            if (a.loading())
            {
                bozo::state::require(a, count <= kLayouts[kind].most, "too many blood marks");
                kept.assign(count, Mark{});
            }
            if (count > 0)
                a.raw(kept.data(), count * sizeof(Mark));
            if (a.loading()) // (a crafted file)
                std::erase_if(kept, [kind](const Mark &m) {
                    const uint32_t o = kind == Running ? object(m) : 0u;
                    return !std::isfinite(m.age) || !std::isfinite(m.left) || (o & 0xFu) != 0 || o >= kRam - 0x200u;
                });
        }
        a.end();
    }
}
