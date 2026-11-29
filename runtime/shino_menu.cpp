// The port's pages in the game's pause menu (shino_menu.h). Nothing is written to the game's memory and nothing is added
// to save states: the game's list stays as it is; the port only reads the buttons it was about to read, takes them while
// a page of its own is open, and draws over the paused picture with the game's font and brush (textures read from the
// game's GS memory as the game uploaded them).
#include "shino_menu.h"
#include "shino_cheats.h"
#include "shino_gs.h"

#include "bozo/render/renderer.h"
#include "bozo/runtime_api.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace shino::menu
{
    namespace
    {
        namespace video = bozo::app::video;
        using bozo::render::Material;
        using bozo::render::Texture;
        using bozo::render::Vertex;

        // The pad's bits as the game tests them (its masks at gp-0x7eb8...: the PS2's button bits).
        constexpr uint32_t kL2 = 0x1, kR2 = 0x2, kL1 = 0x4, kR1 = 0x8, kTriangle = 0x10, kCircle = 0x20, kCross = 0x40;
        constexpr uint32_t kUp = 0x1000, kRight = 0x2000, kDown = 0x4000, kLeft = 0x8000;
        // The game's font (1024 x 256, 4-bit: glyphs in boxes outlined in blue, rows 25 texels apart, ASCII from '!'
        // first) and its menus' brush (256 x 16, grey: the selected row's stroke, drawn red).
        // The game streams textures through those GS pages: the font is there while it draws text, then often something
        // else. The last decode that is the font (or the brush) is kept, under keys of the port's own for its GPU copies.
        constexpr uint64_t kFontTex0 = 0x2007980629443ac0ull, kBrushTex0 = 0x2007578521413a80ull;
        constexpr uint64_t kFontKey = 0x53484E4F464F4E54ull, kBrushKey = 0x53484E4F42525348ull;

        enum class Page
        {
            None,
            Video,
            Cheats,
            Close,
        };
        constexpr Page kPages[] = {Page::Video, Page::Cheats, Page::Close};
        const char *pageName(Page p) { return p == Page::Video ? "Video" : p == Page::Cheats ? "Cheats" : "Close Game"; }

        enum VideoRow
        {
            Mode,
            Resolution,
            RenderScale,
            AntiAliasing,
            Smoothing,
            Widescreen,
            ApplyVideo,
            VideoRows
        };
        enum CheatRow
        {
            Health,
            Kills,
            Unseen,
            ToGoal,
            ToItem,
            ToEnemy,
            Complete,
            CheatRows
        };
        constexpr float kRenderScales[] = {0.5f, 0.75f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f};
        constexpr int kAntiAliasings[] = {0, 2, 4, 8}, kSmoothings[] = {0, 1, 2, 4, 8, 16};

        struct State
        {
            Page page = Page::None;
            int row = 0;
            bool listSeen = false; // the game's list read its buttons since the last flip (the pause menu is open)
            video::Settings edited;
            std::string status;
        } g;

        std::atomic<video::Shared (*)()> g_shared{nullptr};
        std::atomic<void (*)(const video::Settings &, bool)> g_post{nullptr};
        std::atomic<void (*)()> g_quit{nullptr};

        video::Shared windowSettings()
        {
            const auto f = g_shared.load(std::memory_order_acquire);
            return f ? f() : video::Shared{};
        }
        int rowCount(Page p) { return p == Page::Video ? VideoRows : p == Page::Cheats ? CheatRows : 2; }

        void open(Page p)
        {
            g.page = p;
            g.row = p == Page::Close ? 1 : 0; // Close Game: on "No"
            g.status.clear();
            if (p == Page::Video)
                g.edited = windowSettings().applied;
        }

        // ---- Video ---------------------------------------------------------------------------------------------------
        template <class T, size_t N> int nearestIndex(const T (&list)[N], T value)
        {
            int best = 0;
            for (int i = 0; i < int(N); ++i)
                if (std::abs(double(list[i]) - double(value)) < std::abs(double(list[best]) - double(value)))
                    best = i;
            return best;
        }
        void stepVideo(int way)
        {
            video::Settings &s = g.edited;
            const video::Shared shared = windowSettings();
            switch (g.row)
            {
            case Mode: s.mode = static_cast<video::WindowMode>((int(s.mode) + 3 + way) % 3); break;
            case Resolution:
                if (s.mode != video::WindowMode::Borderless && !shared.resolutions.empty())
                {
                    const auto &sizes = shared.resolutions;
                    const int n = int(sizes.size());
                    int at = -1;
                    for (int i = 0; i < n; ++i)
                        if (sizes[i] == std::pair{s.width, s.height})
                            at = i;
                    at = at < 0 ? (way > 0 ? 0 : n - 1) : std::clamp(at + way, 0, n - 1);
                    s.width = sizes[at].first;
                    s.height = sizes[at].second;
                }
                break;
            case RenderScale:
                s.renderScale = kRenderScales[std::clamp(nearestIndex(kRenderScales, s.renderScale) + way, 0, int(std::size(kRenderScales)) - 1)];
                break;
            case AntiAliasing:
                s.antiAliasing = kAntiAliasings[std::clamp(nearestIndex(kAntiAliasings, s.antiAliasing) + way, 0, int(std::size(kAntiAliasings)) - 1)];
                break;
            case Smoothing:
                s.textureSmoothing = kSmoothings[std::clamp(nearestIndex(kSmoothings, s.textureSmoothing) + way, 0, int(std::size(kSmoothings)) - 1)];
                break;
            case Widescreen: s.widescreen = !s.widescreen; break;
            default: return;
            }
            g.status.clear();
        }
        std::string videoValue(int row, const video::Settings &s, const video::Shared &shared)
        {
            char text[64] = "";
            switch (row)
            {
            case Mode: return s.mode == video::WindowMode::Fullscreen ? "Fullscreen" : s.mode == video::WindowMode::Borderless ? "Borderless" : "Windowed";
            case Resolution:
                if (s.mode == video::WindowMode::Borderless)
                    std::snprintf(text, sizeof(text), "%d x %d (the monitor's)", shared.monitor.first, shared.monitor.second);
                else
                    std::snprintf(text, sizeof(text), "%d x %d", s.width, s.height);
                return text;
            case RenderScale: std::snprintf(text, sizeof(text), "%d%%", int(std::lround(s.renderScale * 100))); return text;
            case AntiAliasing: return s.antiAliasing ? std::to_string(s.antiAliasing) + "x" : "Off";
            case Smoothing: return s.textureSmoothing == 0 ? "Off" : s.textureSmoothing == 1 ? "Trilinear" : std::to_string(s.textureSmoothing) + "x";
            case Widescreen: return s.widescreen ? "16:9" : "Off";
            default: return "";
            }
        }

        // ---- Input -----------------------------------------------------------------------------------------------------
        void pageInput(uint32_t pressed)
        {
            const int rows = rowCount(g.page);
            if (pressed & (kR1 | kL1))
            {
                int at = 0;
                for (int i = 0; i < 3; ++i)
                    if (kPages[i] == g.page)
                        at = i;
                if ((pressed & kR1) && at == 2)
                    g.page = Page::None; // past the last page: back to the game's list
                else if ((pressed & kL1) && at == 0)
                    g.page = Page::None;
                else
                    open(kPages[at + ((pressed & kR1) ? 1 : -1)]);
                return;
            }
            if (pressed & (kTriangle | kCircle))
            {
                g.page = Page::None;
                return;
            }
            if (pressed & kUp)
                g.row = (g.row + rows - 1) % rows;
            if (pressed & kDown)
                g.row = (g.row + 1) % rows;
            const int way = (pressed & kRight) ? 1 : (pressed & kLeft) ? -1 : 0;
            switch (g.page)
            {
            case Page::Video:
                if (way)
                    stepVideo(way);
                if ((pressed & kCross) && g.row == ApplyVideo)
                {
                    if (const auto post = g_post.load(std::memory_order_acquire); post && windowSettings().open)
                    {
                        post(g.edited, true);
                        g.status = "Applied and saved";
                    }
                }
                else if ((pressed & kCross) && g.row != ApplyVideo)
                    stepVideo(1);
                break;
            case Page::Cheats:
            {
                using cheats::Cheat;
                const Cheat toggles[] = {Cheat::InfiniteHealth, Cheat::OneHitKills, Cheat::Unseen};
                if (g.row <= Unseen && ((pressed & kCross) || way))
                    cheats::setEnabled(toggles[g.row], !cheats::enabled(toggles[g.row]));
                else if (pressed & kCross)
                {
                    if (!cheats::player().valid)
                        g.status = "The ninja is not in play";
                    else if (g.row == ToGoal && cheats::goal().valid)
                        cheats::teleportToGoal(), g.status = "To the mission's goal";
                    else if (g.row == ToItem && cheats::item().valid)
                        cheats::teleportToItem(), g.status = "To the item";
                    else if (g.row == ToEnemy && cheats::enemy().valid)
                        cheats::teleportToEnemy(), g.status = "Behind the nearest enemy";
                    else if (g.row == Complete)
                        cheats::completeMission(), g.status = "Mission marked complete";
                    else
                        g.status = "Not found in this mission";
                }
                break;
            }
            case Page::Close:
                if (way)
                    g.row ^= 1;
                if ((pressed & kCross) && g.row == 0)
                    if (const auto quit = g_quit.load(std::memory_order_acquire))
                        quit();
                if ((pressed & kCross) && g.row == 1)
                    g.page = Page::None;
                break;
            default: break;
            }
        }

        // ---- Drawing ---------------------------------------------------------------------------------------------------
        // The font's glyphs: their boxes found in the texture (the blue lines; a red dot at each corner), in rows of 24
        // texels: box 0 the space, 1-63 ASCII 33-95, 64-93 ASCII 97-126 ('a' to '~'), 95 the backquote (out of order).
        struct Glyph
        {
            float u0 = 0, v0 = 0, u1 = 0, v1 = 0, width = 0;
        };
        struct Font
        {
            std::shared_ptr<const Texture> texture;
            uint64_t version = 0;
            std::array<Glyph, 95> glyphs{}; // by ASCII code - 32
            bool ok = false;
        } g_font;
        constexpr float kCell = 24.0f; // a glyph box's height in texels

        bool isLine(uint32_t rgba) { return (rgba & 0xFFu) < 40u && ((rgba >> 8) & 0xFFu) < 40u && ((rgba >> 16) & 0xFFu) > 200u && (rgba >> 24) > 100u; }
        void parseFont(const std::shared_ptr<const Texture> &t)
        {
            const int w = int(t->width), h = int(t->height);
            if (w != 1024 || h != 256 || t->rgba.size() < size_t(w) * h || !isLine(t->rgba[1]) || !isLine(t->rgba[w]))
                return; // something else in the font's pages now
            Font font;
            font.texture = t;
            font.version = t->version;
            int count = 0; // boxes so far
            for (int band = 0; band * 25 + 25 <= h && count < 96; ++band)
            {
                const int y0 = band * 25; // the band's top line; its glyphs y0 + 1 .. y0 + 24
                std::vector<int> lines;
                for (int x = 0; x < w; ++x)
                {
                    int blue = 0;
                    for (int y = y0 + 1; y < y0 + 25; ++y)
                        blue += isLine(t->rgba[size_t(y) * w + x]);
                    if (blue >= 20)
                        lines.push_back(x);
                }
                for (size_t i = 0; i + 1 < lines.size() && count < 96; ++i)
                {
                    const int x0 = lines[i] + 1, x1 = lines[i + 1]; // the box's texels x0 .. x1 - 1
                    if (x1 - x0 < 2)
                        continue;
                    const int box = count++, code = box <= 63 ? 32 + box : box <= 93 ? 33 + box : box == 95 ? '`' : -1;
                    if (code < 0)
                        continue;
                    Glyph &gl = font.glyphs[code - 32];
                    gl.u0 = (float(x0) + 0.5f) / float(w);
                    gl.u1 = (float(x1) - 0.5f) / float(w);
                    gl.v0 = (float(y0 + 1) + 0.5f) / float(h);
                    gl.v1 = (float(y0 + 25) - 0.5f) / float(h);
                    gl.width = float(x1 - x0);
                }
            }
            font.ok = count == 96;
            if (font.ok)
                g_font = font;
        }
        // The brush: grey and opaque at its left half's middle row, clear at its right end.
        std::shared_ptr<const Texture> g_brush;
        void takeBrush(const std::shared_ptr<const Texture> &t)
        {
            if (!t || t == g_brush || t->width != 256 || t->height != 16 || t->rgba.size() < 256u * 16u)
                return;
            const uint32_t inside = t->rgba[8 * 256 + 40], outside = t->rgba[8 * 256 + 252];
            if ((inside >> 24) > 100u && (outside >> 24) < 20u && (inside & 0xFFu) > 100u)
                g_brush = t;
        }

        // The page's layout in a 640 x 480 picture of square pixels, mapped to the frame's GS pixels (and narrowed
        // towards the centre when the picture is shown 16:9).
        struct Mapper
        {
            float width = 512, height = 512, xs = 1;
            float x(float vx) const { return width * 0.5f + (vx - 320.0f) * width / 640.0f * xs; }
            float y(float vy) const { return vy * height / 480.0f; }
        };
        uint32_t rgba(uint32_t r, uint32_t gr, uint32_t b, uint32_t a) { return r | gr << 8 | b << 16 | a << 24; }

        struct Batch
        {
            std::vector<Vertex> vertices;
            void quad(const Mapper &m, float x0, float y0, float x1, float y1, uint32_t colour, float u0 = 0, float v0 = 0,
                      float u1 = 1, float v1 = 1)
            {
                auto point = [&](float vx, float vy, float u, float v) {
                    Vertex p;
                    p.x = m.x(vx);
                    p.y = m.y(vy);
                    p.u = u;
                    p.v = v;
                    p.rgba = colour;
                    return p;
                };
                const Vertex a = point(x0, y0, u0, v0), b = point(x1, y0, u1, v0), c = point(x1, y1, u1, v1), d = point(x0, y1, u0, v1);
                vertices.insert(vertices.end(), {a, b, c, a, c, d});
            }
        };
        float textWidth(std::string_view s, float size)
        {
            float w = 0;
            for (unsigned char ch : s)
                w += g_font.glyphs[ch >= 32 && ch < 127 ? ch - 32 : 0].width * size / kCell;
            return w;
        }
        void text(Batch &b, const Mapper &m, std::string_view s, float x, float y, float size, uint32_t colour)
        {
            for (unsigned char ch : s)
            {
                const Glyph &gl = g_font.glyphs[ch >= 32 && ch < 127 ? ch - 32 : 0];
                const float w = gl.width * size / kCell;
                if (ch >= 33 && ch < 127)
                    b.quad(m, x, y, x + w, y + size, colour, gl.u0, gl.v0, gl.u1, gl.v1);
                x += w;
            }
        }

        void submit(const std::vector<Vertex> &v, const std::shared_ptr<const Texture> &texture, uint64_t tex0)
        {
            if (v.empty())
                return;
            Material mat;
            mat.textured = texture != nullptr;
            mat.tex0 = tex0;
            mat.alphaBlend = true;
            mat.blend = Material::Blend::Alpha;
            mat.depthTest = false;
            mat.depthWrite = false;
            mat.clampU = mat.clampV = true;
            bozo::render::Renderer::instance().drawOverlay(mat, v.data(), uint32_t(v.size()), texture);
        }

        // Colours, as the game modulates its textures (0x80 the texel as it is).
        const uint32_t kText = rgba(0xB0, 0xB0, 0xB0, 0x80), kChosen = rgba(0xE8, 0xE8, 0xE8, 0x80), kDim = rgba(0x68, 0x68, 0x68, 0x80);
        const uint32_t kValue = rgba(0xD8, 0xC0, 0x90, 0x80), kBrush = rgba(0x88, 0x14, 0x20, 0x80);

        void drawPage(const Mapper &m, const std::shared_ptr<const Texture> &brush)
        {
            Batch panel, strokes, glyphs;
            // The panel: the paused picture dimmed further, the game's list under it hidden.
            panel.quad(m, 60, 56, 580, 424, rgba(0, 0, 0, 0xF0));
            panel.quad(m, 60, 56, 580, 57, rgba(0x70, 0x18, 0x20, 0x60));
            panel.quad(m, 60, 423, 580, 424, rgba(0x70, 0x18, 0x20, 0x60));
            // The pages' names across the top, L1 / R1 at the ends.
            const float title = 22;
            float x = 320 - (textWidth("Video", title) + textWidth("Cheats", title) + textWidth("Close Game", title) + 2 * 40) / 2;
            text(glyphs, m, "L1", 76, 72, 16, kDim);
            text(glyphs, m, "R1", 564 - textWidth("R1", 16), 72, 16, kDim);
            for (Page p : kPages)
            {
                const float w = textWidth(pageName(p), title);
                if (p == g.page)
                    strokes.quad(m, x - 18, 68, x + w + 18, 68 + title + 2, kBrush);
                text(glyphs, m, pageName(p), x, 69, title, p == g.page ? kChosen : kDim);
                x += w + 40;
            }
            // The rows.
            const float size = 18, top = 118, step = 30, left = 110, right = 530;
            auto row = [&](int i, std::string_view label, const std::string &value) {
                const float y = top + float(i) * step;
                if (i == g.row)
                    strokes.quad(m, left - 30, y - 3, right + 30, y + size + 3, kBrush);
                text(glyphs, m, label, left, y, size, i == g.row ? kChosen : kText);
                if (!value.empty())
                    text(glyphs, m, value, right - textWidth(value, size), y, size, i == g.row ? kChosen : kValue);
            };
            switch (g.page)
            {
            case Page::Video:
            {
                const video::Shared shared = windowSettings();
                if (!shared.open)
                {
                    text(glyphs, m, "The window's settings are not", left, top, size, kText);
                    text(glyphs, m, "available in this run.", left, top + step, size, kText);
                    break;
                }
                const char *labels[VideoRows] = {"Window", "Resolution", "Render scale", "Anti-aliasing", "Texture smoothing", "Widescreen", "Apply and save"};
                for (int i = 0; i < VideoRows; ++i)
                    row(i, labels[i], i == ApplyVideo ? std::string() : videoValue(i, g.edited, shared));
                break;
            }
            case Page::Cheats:
            {
                using cheats::Cheat;
                auto onOff = [](Cheat c) { return std::string(cheats::enabled(c) ? "On" : "Off"); };
                row(Health, "Infinite health", onOff(Cheat::InfiniteHealth));
                row(Kills, "One-hit kills", onOff(Cheat::OneHitKills));
                row(Unseen, "Guards never spot the ninja", onOff(Cheat::Unseen));
                row(ToGoal, "Teleport to the mission's goal", "");
                row(ToItem, "Teleport to the item", "");
                row(ToEnemy, "Teleport behind an enemy", "");
                row(Complete, "Complete the mission", "");
                break;
            }
            case Page::Close:
                text(glyphs, m, "Close the game? What is not saved is lost.", left, top, size, kText);
                row(2, "Yes, close the game", "");
                row(3, "No", "");
                break;
            default: break;
            }
            if (!g.status.empty())
                text(glyphs, m, g.status, 320 - textWidth(g.status, 16) / 2, 352, 16, kValue);
            const std::string_view help = "Up / Down: choose   Left / Right: change   Cross: confirm   Triangle: back";
            text(glyphs, m, help, 320 - textWidth(help, 14) / 2, 396, 14, kDim);
            submit(panel.vertices, nullptr, 0);
            if (brush)
                submit(strokes.vertices, brush, kBrushKey);
            submit(glyphs.vertices, g_font.texture, kFontKey);
        }
        void drawHint(const Mapper &m)
        {
            Batch glyphs;
            const std::string_view hint = "R1: Video, Cheats, Close Game";
            text(glyphs, m, hint, 320 - textWidth(hint, 15) / 2, 440, 15, kDim);
            submit(glyphs.vertices, g_font.texture, kFontKey);
        }
    } // namespace

    bool pauseInput(uint8_t *rdram, R5900Context *ctx)
    {
        const uint32_t pad = ctx->r[4].uw[0];
        uint32_t pressed;
        std::memcpy(&pressed, rdram + ((pad + 0x18u) & 0x1FFFFFFu), 4);
        g.listSeen = true;
        if (g.page == Page::None)
        {
            if (pressed & kR1)
                open(Page::Video);
            else if (pressed & kL1)
                open(Page::Close);
            ctx->r[4].sd[0] = g.page == Page::None ? static_cast<int32_t>(pressed) : 0;
            return true;
        }
        // Close Game's rows are 2 and 3 on the page (its question above them): steer them as 0 and 1.
        if (g.page == Page::Close)
        {
            g.row -= 2;
            if (g.row < 0)
                g.row += 2;
        }
        pageInput(pressed);
        if (g.page == Page::Close)
            g.row += 2;
        ctx->r[4].sd[0] = 0;
        return true;
    }

    void draw(float width, float height, bool wide)
    {
        const bool open = g.listSeen;
        g.listSeen = false;
        if (!open)
        {
            g.page = Page::None; // the pause menu closed (or another of its screens): the port's pages too
            return;
        }
        if (const auto font = gs::texture(kFontTex0); font && (font != g_font.texture || font->version != g_font.version))
            parseFont(font);
        takeBrush(gs::texture(kBrushTex0));
        if (!g_font.ok)
            return;
        Mapper m;
        m.width = width;
        m.height = height;
        m.xs = wide ? 0.75f : 1.0f;
        if (g.page == Page::None)
            drawHint(m);
        else
            drawPage(m, g_brush);
    }

    void setVideoAccess(video::Shared (*shared)(), void (*post)(const video::Settings &, bool))
    {
        g_shared.store(shared, std::memory_order_release);
        g_post.store(post, std::memory_order_release);
    }
    void setQuit(void (*quit)()) { g_quit.store(quit, std::memory_order_release); }
}
