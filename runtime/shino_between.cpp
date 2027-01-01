// The frames between the game's: bodies paired from one frame to the next (shino_between.h).
#include "shino_between.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <unordered_map>

namespace shino::between
{
    namespace
    {
        using Matrix = std::array<float, 16>;
        struct MatrixHash
        {
            size_t operator()(const Matrix &m) const
            {
                uint64_t h = 0xCBF29CE484222325ull;
                for (const float f : m)
                {
                    uint32_t bits;
                    std::memcpy(&bits, &f, 4);
                    h = (h ^ bits) * 0x100000001B3ull;
                }
                return static_cast<size_t>(h ^ (h >> 32));
            }
        };
        struct Body
        {
            Matrix matrix{};
            uint64_t key = 0;
            std::vector<uint64_t> kinds; // its parts', one each
            double place[3] = {};        // its origin in the world, or in the camera's space when the camera is not known
            const float *toObject = nullptr; // (this frame's only)
        };
        std::vector<Body> g_before;
        struct View // the camera: the world to window pixels (column-major)
        {
            bool known = false;
            double matrix[16] = {};
        };
        View g_viewBefore;
        uint64_t g_viewKey = 0;
        uint64_t g_keys = 0;

        // A character runs about 34 units a second and falls at under 200: 8 in the longest frame (0.04 s).
        constexpr double kJump = 10.0;

        template <typename A, typename B, typename Out> void multiply(const A *a, const B *b, Out *out) // column-major: a x b
        {
            for (int c = 0; c < 4; ++c)
                for (int r = 0; r < 4; ++r)
                {
                    double sum = 0.0;
                    for (int k = 0; k < 4; ++k)
                        sum += double(a[4 * k + r]) * double(b[4 * c + k]);
                    out[4 * c + r] = static_cast<Out>(sum);
                }
        }

        // m's inverse (column-major); false when it has none.
        bool invert(const double *m, double out[16])
        {
            double a[4][8];
            for (int r = 0; r < 4; ++r)
                for (int c = 0; c < 4; ++c)
                {
                    a[r][c] = m[4 * c + r];
                    a[r][4 + c] = r == c ? 1.0 : 0.0;
                }
            for (int c = 0; c < 4; ++c)
            {
                int pivot = c;
                for (int r = c + 1; r < 4; ++r)
                    if (std::fabs(a[r][c]) > std::fabs(a[pivot][c]))
                        pivot = r;
                if (!(std::fabs(a[pivot][c]) > 1e-12))
                    return false;
                std::swap(a[c], a[pivot]);
                const double by = 1.0 / a[c][c];
                for (double &v : a[c])
                    v *= by;
                for (int r = 0; r < 4; ++r)
                    if (const double f = a[r][c]; r != c && f != 0.0)
                        for (int k = 0; k < 8; ++k)
                            a[r][k] -= f * a[c][k];
            }
            for (int r = 0; r < 4; ++r)
                for (int c = 0; c < 4; ++c)
                    out[4 * c + r] = a[r][4 + c];
            return true;
        }

        // The camera, from the bodies: each one's matrix times the game's own from the world to its space. All give the
        // same one but a few (the radar's needle has a camera of its own): the one most agree on. Until 2027-01-01 it was
        // the matrix with the most parts, the scenery's in most missions; in the challenges, whose ground and hedges are
        // objects placed one by one, that was the ninja's, and all was told from where he stood and looked (issue #23).
        View viewOf(const std::vector<Body> &bodies)
        {
            struct Found
            {
                double matrix[16];
                double from = 0.0; // how far the body it came from is from the world's origin: the nearest gives it best
                uint32_t agree = 0;
            };
            std::vector<Found> found;
            uint32_t told = 0;
            for (const Body &b : bodies)
            {
                if (!b.toObject)
                    continue;
                ++told;
                Found f;
                multiply(b.matrix.data(), b.toObject, f.matrix);
                f.from = std::hypot(double(b.toObject[12]), double(b.toObject[13]), double(b.toObject[14]));
                f.agree = 1;
                bool known = false;
                for (Found &o : found)
                {
                    bool same = true;
                    for (const int r : {0, 1, 3}) // (x, y and w: the depth is w's)
                    {
                        const double length = std::hypot(o.matrix[r], o.matrix[4 + r], o.matrix[8 + r]);
                        for (int c = 0; c < 4; ++c)
                            same = same && std::fabs(o.matrix[4 * c + r] - f.matrix[4 * c + r]) <=
                                               length * (c < 3 ? 1e-3 : 2e-4 * (50.0 + std::max(o.from, f.from)));
                    }
                    if (!same)
                        continue;
                    ++o.agree;
                    if (f.from < o.from)
                        std::copy(f.matrix, f.matrix + 16, o.matrix), o.from = f.from;
                    known = true;
                    break;
                }
                if (!known)
                    found.push_back(f);
            }
            View view;
            const auto most = std::max_element(found.begin(), found.end(), [](const Found &a, const Found &b) { return a.agree < b.agree; });
            if (most != found.end() && most->agree * 2u > told)
            {
                view.known = true;
                std::copy(most->matrix, most->matrix + 16, view.matrix);
            }
            return view;
        }

        // The bodies' places: their origins taken back through the camera's matrix, so the camera's own move does not show
        // in them.
        void place(std::vector<Body> &bodies, const View *view)
        {
            double back[16];
            const bool world = view && invert(view->matrix, back);
            for (Body &b : bodies)
            {
                const float *m = b.matrix.data();
                if (world)
                {
                    double p[4];
                    for (int r = 0; r < 4; ++r)
                        p[r] = back[r] * m[12] + back[4 + r] * m[13] + back[8 + r] * m[14] + back[12 + r] * m[15];
                    const double w = std::fabs(p[3]) > 1e-9 ? p[3] : 1e-9;
                    for (int k = 0; k < 3; ++k)
                        b.place[k] = p[k] / w;
                    continue;
                }
                // x and y less the picture's middle times w, over the lens's length; the depth
                const double depth2 = double(m[3]) * m[3] + double(m[7]) * m[7] + double(m[11]) * m[11];
                for (int k = 0; k < 2; ++k)
                {
                    const double middle = depth2 > 0.0 ? (double(m[k]) * m[3] + double(m[4 + k]) * m[7] + double(m[8 + k]) * m[11]) / depth2 : 0.0;
                    const double lens = std::hypot(m[k] - middle * m[3], m[4 + k] - middle * m[7], m[8 + k] - middle * m[11]);
                    b.place[k] = (m[12 + k] - middle * m[15]) / std::max(lens, 1e-9);
                }
                b.place[2] = m[15];
            }
        }

        bool project(const float *m, const float v[3], float &x, float &y)
        {
            const float w = m[3] * v[0] + m[7] * v[1] + m[11] * v[2] + m[15];
            if (!(w > 1e-3f))
                return false;
            x = (m[0] * v[0] + m[4] * v[1] + m[8] * v[2] + m[12]) / w;
            y = (m[1] * v[0] + m[5] * v[1] + m[9] * v[2] + m[13]) / w;
            return true;
        }
    }

    namespace
    {
        struct Known
        {
            Sprite sprite{};
            float speed[3] = {}; // what it moved by to come here, when known
            bool moving = false;
            uint32_t number = 0;
        };
        struct SpriteList
        {
            uint64_t kind = 0;
            std::vector<Known> sprites;
            bool taken = false;
        };
        std::vector<SpriteList> g_lists, g_listsBefore;
        int32_t g_listFrom = -1;  // the current list's in the frame before
        uint32_t g_listNext = 0;  // its first sprite not passed yet
        uint32_t g_sprites = 0;   // numbers given

        // How unlike the frame before's `a` and `b` are as one particle a frame apart: they rise 0.2 to 0.3 of a unit, a
        // unit or so apart, and grow by a few hundredths of their size. Its speed known, it tells them apart by itself.
        float unlike(const Known &a, const Sprite &b)
        {
            float off[3];
            for (int i = 0; i < 3; ++i)
                off[i] = b.at[i] - a.sprite.at[i] - (a.moving ? a.speed[i] : 0.0f);
            return (a.moving ? 3.0f : 1.0f) * std::sqrt(off[0] * off[0] + off[1] * off[1] + off[2] * off[2]) +
                   0.5f * (std::fabs(b.size[0] - a.sprite.size[0]) + std::fabs(b.size[1] - a.sprite.size[1]));
        }
        constexpr float kAlone = 1.5f; // what one with no other half costs: two unlike by over twice that are two
    }

    void newSprites(uint64_t kind, const Sprite *first, uint32_t count)
    {
        g_lists.push_back({kind, {}, false});
        g_listFrom = -1;
        g_listNext = 0;
        // The frame before's list of that kind with a sprite nearest one of the first of these (each brazier has its own).
        float least = 8.0f;
        for (size_t l = 0; l < g_listsBefore.size(); ++l)
        {
            const SpriteList &list = g_listsBefore[l];
            if (list.taken || list.kind != kind)
                continue;
            for (size_t i = 0; i < std::min<size_t>(list.sprites.size(), 6); ++i)
                for (uint32_t k = 0; k < std::min(count, 3u); ++k)
                    if (const float d = unlike(list.sprites[i], first[k]); d < least)
                        least = d, g_listFrom = static_cast<int32_t>(l);
        }
        if (g_listFrom >= 0)
            g_listsBefore[static_cast<size_t>(g_listFrom)].taken = true;
    }

    void moreSprites(const Sprite *sprites, uint32_t count, uint32_t *numbers)
    {
        if (g_lists.empty() || count == 0u)
            return;
        std::vector<Known> &now = g_lists.back().sprites;
        static const std::vector<Known> none;
        const std::vector<Known> &before = g_listFrom >= 0 ? g_listsBefore[static_cast<size_t>(g_listFrom)].sprites : none;
        // The cheapest way to go through both lists together: paired, gone, or new. (Not over kReach out of step.)
        constexpr uint32_t kReach = 12u;
        const uint32_t from = g_listNext, left = static_cast<uint32_t>(before.size()) - from;
        const uint32_t rows = std::min(left, count + kReach), columns = count + 1u;
        static std::vector<float> cost;
        static std::vector<uint8_t> step; // 1 paired, 2 gone, 3 new
        cost.assign(size_t(rows + 1u) * columns, 1e30f);
        step.assign(cost.size(), 0u);
        cost[0] = 0.0f;
        for (uint32_t i = 0; i <= rows; ++i)
            for (uint32_t j = i > kReach ? i - kReach : 0u; j <= std::min(count, i + kReach); ++j)
            {
                const size_t c = size_t(i) * columns + j;
                const auto take = [&](float value, uint8_t how) {
                    if (value < cost[c])
                        cost[c] = value, step[c] = how;
                };
                if (i && j)
                    take(cost[c - columns - 1u] + unlike(before[from + i - 1u], sprites[j - 1u]), 1);
                if (i)
                    take(cost[c - columns] + kAlone, 2);
                if (j)
                    take(cost[c - 1u] + kAlone, 3);
            }
        // (what is left of the frame before's costs nothing: gone, or the next part of the list's)
        uint32_t end = rows;
        for (uint32_t i = 0; i <= rows; ++i)
            if (cost[size_t(i) * columns + count] < cost[size_t(end) * columns + count])
                end = i;
        const size_t base = now.size();
        now.resize(base + count);
        std::vector<int32_t> pairOf(count, -1);
        for (uint32_t i = end, j = count; (i || j) && step[size_t(i) * columns + j] != 0u;)
        {
            const uint8_t how = step[size_t(i) * columns + j];
            if (how == 1u)
                pairOf[j - 1u] = static_cast<int32_t>(from + i - 1u);
            i -= how != 3u ? 1u : 0u;
            j -= how != 2u ? 1u : 0u;
        }
        for (uint32_t j = 0; j < count; ++j)
        {
            Known &k = now[base + j];
            k.sprite = sprites[j];
            if (pairOf[j] >= 0)
            {
                const Known &was = before[static_cast<size_t>(pairOf[j])];
                k.number = was.number;
                k.moving = true;
                for (int i = 0; i < 3; ++i)
                    k.speed[i] = sprites[j].at[i] - was.sprite.at[i];
            }
            else
                k.number = ++g_sprites;
            numbers[j] = k.number;
        }
        g_listNext = from + end;
    }

    void endSprites()
    {
        std::swap(g_lists, g_listsBefore);
        g_lists.clear();
        g_listFrom = -1;
        for (SpriteList &l : g_listsBefore)
            l.taken = false;
    }

    void forget()
    {
        g_before.clear();
        g_viewBefore = {};
        g_lists.clear();
        g_listsBefore.clear();
    }

    Camera pair(std::vector<Part> &parts, float width, float height)
    {
        // This frame's bodies.
        std::vector<Body> now;
        std::unordered_map<Matrix, uint32_t, MatrixHash> byMatrix;
        std::vector<uint32_t> bodyOf(parts.size());
        for (size_t i = 0; i < parts.size(); ++i)
        {
            Matrix m;
            std::copy(parts[i].matrix, parts[i].matrix + 16, m.begin());
            const auto [at, fresh] = byMatrix.try_emplace(m, static_cast<uint32_t>(now.size()));
            if (fresh)
                now.push_back({m, 0, {}, {}, nullptr});
            if (!now[at->second].toObject)
                now[at->second].toObject = parts[i].toObject;
            now[at->second].kinds.push_back(parts[i].kind);
            bodyOf[i] = at->second;
        }
        // How many parts each shares with each of the frame before's.
        std::unordered_map<uint64_t, std::vector<uint32_t>> owners;
        for (uint32_t o = 0; o < g_before.size(); ++o)
            for (const uint64_t kind : g_before[o].kinds)
                if (auto &list = owners[kind]; list.empty() || list.back() != o)
                    list.push_back(o);
        struct Choice
        {
            uint32_t body, before, shared;
            double far;
        };
        std::vector<Choice> choices;
        std::unordered_map<uint32_t, uint32_t> shared;
        for (uint32_t n = 0; n < now.size(); ++n)
        {
            shared.clear();
            uint32_t most = 0;
            for (const uint64_t kind : now[n].kinds)
                if (const auto it = owners.find(kind); it != owners.end())
                    for (const uint32_t o : it->second)
                        most = std::max(most, ++shared[o]);
            for (const auto &[o, count] : shared)
                // (half the most: a guard's parts out of the view are not drawn, so another guard may share more)
                if (count * 2u >= most)
                    choices.push_back({n, o, count, 0.0});
        }
        const View view = viewOf(now);
        const bool world = view.known && g_viewBefore.known;
        place(now, world ? &view : nullptr);
        place(g_before, world ? &g_viewBefore : nullptr);
        for (Choice &c : choices)
            c.far = std::hypot(now[c.body].place[0] - g_before[c.before].place[0], now[c.body].place[1] - g_before[c.before].place[1],
                               now[c.body].place[2] - g_before[c.before].place[2]);
        // Each with the nearest, the nearest pairs first; one whose nearest is another's is new.
        std::sort(choices.begin(), choices.end(), [](const Choice &a, const Choice &b) {
            return a.far != b.far ? a.far < b.far : a.shared != b.shared ? a.shared > b.shared : a.body != b.body ? a.body < b.body : a.before < b.before;
        });
        std::vector<int32_t> from(now.size(), -1);
        std::vector<bool> decided(now.size(), false), taken(g_before.size(), false);
        for (const Choice &c : choices)
        {
            if (decided[c.body])
                continue;
            decided[c.body] = true;
            if (taken[c.before] || (world && c.far > kJump))
                continue;
            taken[c.before] = true;
            from[c.body] = static_cast<int32_t>(c.before);
        }
        // A camera cut: 60% or more of the parts on the screen moved over 7.5% of its width (the renderer's own measure,
        // which sees bodies here, too few to tell by).
        uint32_t seen = 0, moved = 0;
        for (size_t i = 0; i < parts.size(); ++i)
        {
            const int32_t o = from[bodyOf[i]];
            if (o < 0)
                continue;
            float least = -1.0f;
            for (uint32_t k = 0; k < parts[i].cornerCount; ++k)
            {
                float ax, ay, bx, by;
                if (!project(g_before[static_cast<size_t>(o)].matrix.data(), parts[i].corners[k], ax, ay) ||
                    !project(parts[i].matrix, parts[i].corners[k], bx, by))
                    continue;
                const auto shown = [&](float x, float y) { return x >= 0.0f && x <= width && y >= 0.0f && y <= height; };
                if (!shown(ax, ay) && !shown(bx, by))
                    continue;
                const float move = std::hypot(bx - ax, by - ay);
                least = least < 0.0f ? move : std::min(least, move);
            }
            seen += least >= 0.0f ? 1u : 0u;
            moved += least > 0.075f * width ? 1u : 0u;
        }
        const bool cut = seen >= 6u && moved * 10u >= seen * 6u;
        for (size_t n = 0; n < now.size(); ++n)
            now[n].key = !cut && from[n] >= 0 ? g_before[static_cast<size_t>(from[n])].key : ++g_keys;
        if (cut || !world)
            g_viewKey = ++g_keys;
        // What came into view: its place in the world, and where the frame before's camera would have seen it.
        double back[16];
        std::vector<Matrix> toWorld(now.size()), entering(now.size());
        const bool enters = world && !cut && invert(view.matrix, back);
        for (size_t n = 0; enters && n < now.size(); ++n)
            if (from[n] < 0)
            {
                multiply(back, now[n].matrix.data(), toWorld[n].data());
                multiply(g_viewBefore.matrix, toWorld[n].data(), entering[n].data());
            }
        for (size_t i = 0; i < parts.size(); ++i)
        {
            const int32_t o = cut ? -1 : from[bodyOf[i]];
            parts[i].entered = enters && o < 0;
            if (parts[i].entered)
            {
                std::copy(toWorld[bodyOf[i]].begin(), toWorld[bodyOf[i]].end(), parts[i].toWorld);
                std::copy(entering[bodyOf[i]].begin(), entering[bodyOf[i]].end(), parts[i].before);
            }
            parts[i].key = now[bodyOf[i]].key;
            parts[i].hasBefore = o >= 0 || parts[i].entered;
            if (o >= 0)
                std::copy(g_before[static_cast<size_t>(o)].matrix.begin(), g_before[static_cast<size_t>(o)].matrix.end(), parts[i].before);
        }
        g_before = std::move(now);
        g_viewBefore = view;
        Camera camera;
        camera.known = view.known;
        camera.key = g_viewKey;
        std::copy(view.matrix, view.matrix + 16, camera.matrix);
        return camera;
    }
}
