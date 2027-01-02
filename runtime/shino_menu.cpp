// The port's pages in the game's pause menu (shino_menu.h). Nothing is written to the game's memory and nothing is added
// to save states: the game's list stays as it is; the port only reads the buttons it was about to read, takes them while
// a page of its own is open, and draws over the paused picture with the game's font and brush (textures read from the
// game's GS memory as the game uploaded them).
#include "shino_menu.h"
#include "shino_camera.h"
#include "shino_cheats.h"
#include "shino_garden.h"
#include "shino_gs.h"
#include "shino_play_as.h"
#include "shino_ring.h"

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
        // The game's font (1024 x 256, 4-bit: glyphs in boxes outlined in blue, rows 25 texels apart) and its menus'
        // brush (256 x 16, grey: the selected row's stroke, drawn red), taken from the textures the game's own draws used
        // this frame (in play the font is TEX0 0x2007980629443ac0, on the title 0x2005480629442840: wherever the game put
        // it; it streams other textures through those pages too). The last that is the font (or the brush) is kept,
        // under keys of the port's own for its GPU copies.
        constexpr uint64_t kFontKey = 0x53484E4F464F4E54ull, kBrushKey = 0x53484E4F42525348ull;

        enum class Page
        {
            None,
            Video,
            Camera,
            Cheats,
            Character,
            Close,
        };
        const char *pageName(Page p)
        {
            return p == Page::Video ? "Video" : p == Page::Camera ? "Camera" : p == Page::Cheats ? "Cheats" : p == Page::Character ? "Character" : "Close Game";
        }
        // Where the pages are reached from: the pause menu (all of them) or the title's main menu (no Cheats: nothing in
        // play).
        enum class Where
        {
            Pause,
            Title,
        };

        enum VideoRow
        {
            Mode,
            Resolution,
            RenderScale,
            AntiAliasing,
            Smoothing,
            Widescreen,
            WideHud,
            ApplyVideo,
            VideoRows
        };
        enum CameraRow
        {
            FovMission, // as camera::Scene
            FovHideout,
            FovCutscene,
            Follow,
            Close,
            Tilt,
            Ledge,
            LockOn,
            KillTilt,
            Blur,
            BlurCutscenes,
            BloodStays,
            TorchesStay,
            DrawDistance,
            FogDistance,
            CameraRows
        };
        enum CheatRow
        {
            Health,
            Kills,
            Unseen,
            Invasions,
            ItemsLost,
            PlayAs,
            Moves,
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
            bool listSeen = false; // the game's list read its buttons since the last flip (its menu is on screen)
            int missed = 2;        // flips in a row without
            Where where = Where::Pause;
            video::Settings edited;
            bool theirMoves = false; // on the ring of characters, before one is chosen
            bool fromCheats = false; // the ring opened from the Cheats page: back to it
            std::string status;
        } g;

        std::atomic<video::Shared (*)()> g_shared{nullptr};
        std::atomic<void (*)(const video::Settings &, bool)> g_post{nullptr};
        std::atomic<void (*)()> g_quit{nullptr};
        HudShapeAccess g_hud;

        video::Shared windowSettings()
        {
            const auto f = g_shared.load(std::memory_order_acquire);
            return f ? f() : video::Shared{};
        }
        int rowCount(Page p) { return p == Page::Video ? VideoRows : p == Page::Camera ? CameraRows : p == Page::Cheats ? CheatRows : 2; }
        std::vector<Page> pages()
        {
            if (g.where == Where::Title)
                return {Page::Video, Page::Camera, Page::Character, Page::Close};
            return {Page::Video, Page::Camera, Page::Cheats, Page::Character, Page::Close};
        }

        void open(Page p)
        {
            g.page = p;
            g.row = p == Page::Close ? 1 : 0; // Close Game: on "No"
            g.status.clear();
            g.fromCheats = false;
            if (p == Page::Video)
                g.edited = windowSettings().applied;
            if (p == Page::Character)
            {
                g.theirMoves = play_as::choice().theirMoves;
                ring::open();
            }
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
        // The Widescreen row's place: 0 off, 1 16:9, 2 16:10, 3-5 21:9, 32:9, 48:9
        int widescreenShape(const video::Settings &s)
        {
            if (!s.widescreen)
                return 0;
            if (s.widescreenUltrawide >= 1 && s.widescreenUltrawide <= 3)
                return 2 + s.widescreenUltrawide;
            return s.widescreen16x10 ? 2 : 1;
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
            case Widescreen: // Off, 16:9, 16:10, 21:9, 32:9, 48:9 (Cross: the next one, round)
            {
                const int at = widescreenShape(s);
                const int to = way == 0 ? (at + 1) % 6 : std::clamp(at + way, 0, 5);
                s.widescreen = to != 0;
                if (to != 0)
                {
                    s.widescreenUltrawide = to >= 3 ? to - 2 : 0;
                    if (to < 3)
                        s.widescreen16x10 = to == 2;
                }
                break;
            }
            case WideHud: // the shape the HUD keeps within: those the picture has room for, its own last (the edges)
            {
                const std::vector<int> shapes = g_hud.shapes ? g_hud.shapes(s) : std::vector<int>{};
                if (shapes.empty())
                    return; // no widescreen
                const int at = int(std::find(shapes.begin(), shapes.end(), g_hud.shape(s)) - shapes.begin());
                g_hud.set(s, shapes[size_t(std::clamp(at + way, 0, int(shapes.size()) - 1))]);
                break;
            }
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
            case Widescreen:
            {
                static const char *kShapes[] = {"Off", "16:9", "16:10", "21:9", "32:9", "48:9"};
                return kShapes[widescreenShape(s)];
            }
            case WideHud:
            {
                const char *name = g_hud.name ? g_hud.name(g_hud.shape(s)) : nullptr;
                return name ? name : "None";
            }
            default: return "";
            }
        }

        // ---- Camera --------------------------------------------------------------------------------------------------
        // Applied at once, saved with it (camera.ini): half a percent of the field of view a press (the window's tab: any).
        void stepCamera(int way)
        {
            camera::Options o = camera::options();
            if (g.row <= FovCutscene)
                o.fov[g.row] = std::clamp((way > 0 ? std::floor(o.fov[g.row] * 2.0f + 1.001f) : std::ceil(o.fov[g.row] * 2.0f - 1.001f)) / 2.0f,
                                          camera::kMinFov, camera::kMaxFov);
            else if (g.row == Follow)
                o.follow = !o.follow;
            else if (g.row == Close)
                o.close = !o.close;
            else if (g.row == Tilt)
                o.tilt = !o.tilt;
            else if (g.row == Ledge)
                o.ledge = !o.ledge;
            else if (g.row == LockOn)
                o.lock = !o.lock;
            else if (g.row == KillTilt)
                o.kill = !o.kill;
            else if (g.row == Blur)
                o.blur = !o.blur;
            else if (g.row == BlurCutscenes)
                o.blurCutscenes = !o.blurCutscenes;
            else if (g.row == BloodStays)
                o.blood = static_cast<camera::Stay>((int(o.blood) + camera::kStays + way) % camera::kStays);
            else if (g.row == TorchesStay)
                o.torches = static_cast<camera::Stay>((int(o.torches) + camera::kStays + way) % camera::kStays);
            else if (float &distance = g.row == DrawDistance ? o.drawDistance : o.fog; g.row == DrawDistance || g.row == FogDistance)
                distance = camera::kDistances[(camera::distanceStep(distance) + camera::kDistanceSteps + way) % camera::kDistanceSteps];
            camera::setOptions(o, true);
        }

        // ---- Input -----------------------------------------------------------------------------------------------------
        // `repeated`: the presses with a held direction's repeats (the pad's +0x1c), for the field of view's long way.
        void pageInput(uint32_t pressed, uint32_t repeated)
        {
            if ((g.page == Page::Camera && g.row <= FovCutscene) || g.page == Page::Character)
                pressed |= repeated & (kLeft | kRight);
            const int rows = rowCount(g.page);
            if (pressed & (kR1 | kL1))
            {
                const std::vector<Page> list = pages();
                int at = 0;
                for (int i = 0; i < int(list.size()); ++i)
                    if (list[i] == g.page)
                        at = i;
                if ((pressed & kR1) && at == int(list.size()) - 1)
                    g.page = Page::None; // past the last page: back to the game's list
                else if ((pressed & kL1) && at == 0)
                    g.page = Page::None;
                else
                    open(list[at + ((pressed & kR1) ? 1 : -1)]);
                return;
            }
            if (pressed & (kTriangle | kCircle))
            {
                const bool back = g.page == Page::Character && g.fromCheats;
                g.page = back ? Page::Cheats : Page::None;
                g.row = back ? int(PlayAs) : 0;
                g.status.clear();
                return;
            }
            if (g.page == Page::Character)
            {
                ring::turn((pressed & kRight) ? 1 : (pressed & kLeft) ? -1 : 0);
                const play_as::Character &front = play_as::characters()[size_t(ring::front())];
                if ((pressed & (kUp | kDown)) && front.number > 0)
                    g.theirMoves = !g.theirMoves;
                if (pressed & (kUp | kDown | kLeft | kRight))
                    g.status.clear();
                if (pressed & kCross)
                {
                    play_as::choose({front.number, g.theirMoves});
                    g.status = "Chosen: from the next mission loaded on";
                }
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
            case Page::Camera:
                if (way || (pressed & kCross))
                    stepCamera(way ? way : 1);
                break;
            case Page::Cheats:
            {
                using cheats::Cheat;
                const Cheat toggles[] = {Cheat::InfiniteHealth, Cheat::OneHitKills, Cheat::Unseen};
                if (g.row <= Unseen && ((pressed & kCross) || way))
                    cheats::setEnabled(toggles[g.row], !cheats::enabled(toggles[g.row]));
                else if (g.row == Invasions && ((pressed & kCross) || way))
                    garden::setInvasions(garden::Invasions((int(garden::invasions()) + (way ? way : 1) + garden::kInvasions) % garden::kInvasions));
                else if (g.row == ItemsLost && ((pressed & kCross) || way))
                    garden::setItemsLost(garden::ItemsLost((int(garden::itemsLost()) + (way ? way : 1) + garden::kItemsLost) % garden::kItemsLost));
                else if (g.row == PlayAs || g.row == Moves)
                {
                    if (g.row == PlayAs && !way && (pressed & kCross)) // the ring of characters
                    {
                        open(Page::Character);
                        g.fromCheats = true;
                        break;
                    }
                    if (!way && !(pressed & kCross))
                        break;
                    play_as::Choice c = play_as::choice();
                    if (g.row == PlayAs)
                    {
                        const auto list = play_as::characters();
                        const int n = int(list.size());
                        c.character = list[size_t((play_as::indexOf(c.character) + way + n) % n)].number;
                    }
                    else if (c.character > 0)
                        c.theirMoves = !c.theirMoves;
                    play_as::choose(c);
                    g.status = "From the next mission loaded on";
                }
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
            if ((inside >> 24) > 60u && (outside >> 24) < 20u && (inside & 0xFFu) > 100u) // (0x58 at its strongest)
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
        const uint32_t kValue = rgba(0xD8, 0xC0, 0x90, 0x80), kBrush = rgba(0x88, 0x14, 0x20, 0xB8);

        void drawPage(const Mapper &m, const std::shared_ptr<const Texture> &brush) // (the ring of characters under its page)
        {
            Batch panel, strokes, glyphs;
            // The brush's stroke lies in the left 5/8 of its texture, thinning out to the right.
            const auto stroke = [&](float x0, float y0, float x1, float y1) { strokes.quad(m, x0, y0, x1, y1, kBrush, 0, 0, 0.62f, 1); };
            const bool ringShown = g.page == Page::Character;
            const float up = ringShown ? 34.0f : 0.0f; // the pages' names out of the characters' way
            // The panel: the paused picture dimmed further, the game's list under it hidden.
            if (!ringShown)
            {
                panel.quad(m, 60, 56, 580, 424, rgba(0, 0, 0, 0xF0));
                panel.quad(m, 60, 56, 580, 57, rgba(0x70, 0x18, 0x20, 0x60));
                panel.quad(m, 60, 423, 580, 424, rgba(0x70, 0x18, 0x20, 0x60));
            }
            // The pages' names across the top, L1 / R1 at the ends.
            const float title = 22;
            const std::vector<Page> list = pages();
            float x = 320 + 20;
            for (Page p : list)
                x -= (textWidth(pageName(p), title) + 40) / 2;
            text(glyphs, m, "L1", 76, 72 - up, 16, kDim);
            text(glyphs, m, "R1", 564 - textWidth("R1", 16), 72 - up, 16, kDim);
            for (Page p : list)
            {
                const float w = textWidth(pageName(p), title);
                if (p == g.page)
                    stroke(x - 18, 68 - up, x + w + 18, 68 - up + title + 2);
                text(glyphs, m, pageName(p), x, 69 - up, title, p == g.page ? kChosen : kDim);
                x += w + 40;
            }
            // The rows.
            // (A long page's closer together, the last one still above the line of help.)
            const float top = 118, left = 110, right = 530;
            // (The Cheats' above its line of what was done.)
            const float bottom = g.page == Page::Cheats ? 328.0f : 370.0f;
            const float step = std::min(30.0f, std::floor((bottom - top) / float(std::max(rowCount(g.page) - 1, 1))));
            const float size = std::min(18.0f, step - 2.0f);
            auto row = [&](int i, std::string_view label, const std::string &value, bool available = true) {
                const float y = top + float(i) * step;
                if (i == g.row)
                    stroke(left - 30, y - 3, right + 30, y + size + 3);
                text(glyphs, m, label, left, y, size, !available ? kDim : i == g.row ? kChosen : kText);
                if (!value.empty())
                    text(glyphs, m, value, right - textWidth(value, size), y, size, !available ? kDim : i == g.row ? kChosen : kValue);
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
                const char *labels[VideoRows] = {"Window", "Resolution", "Render scale", "Anti-aliasing", "Texture smoothing", "Widescreen", "HUD", "Apply and save"};
                for (int i = 0; i < VideoRows; ++i)
                    row(i, labels[i], i == ApplyVideo ? std::string() : videoValue(i, g.edited, shared),
                        i != WideHud || g.edited.widescreen);
                break;
            }
            case Page::Camera:
            {
                const camera::Options o = camera::options();
                const char *labels[] = {"Field of view in missions", "Field of view in the Hideout", "Field of view in cutscenes"};
                for (int i = 0; i < camera::kScenes; ++i)
                {
                    char value[16];
                    std::snprintf(value, sizeof(value), "%.1f%%", double(o.fov[i]));
                    row(i, labels[i], value);
                }
                row(Follow, "Turns with the ninja", o.follow ? "On" : "Off");
                row(Close, "Moves off when close to him", o.close ? "On" : "Off");
                row(Tilt, "Tilts with the ground", o.tilt ? "On" : "Off");
                row(Ledge, "Tilts when he hangs", o.ledge ? "On" : "Off");
                row(LockOn, "Follows the locked-on enemy", o.lock ? "On" : "Off");
                row(KillTilt, "Stays tilted after a kill", o.kill ? "On" : "Off");
                row(Blur, "Blur in the Hideout", o.blur ? "On" : "Off");
                row(BlurCutscenes, "Blur in cutscenes", o.blurCutscenes ? "On" : "Off");
                static const char *const kTimes[] = {"A minute", "The whole mission"};
                row(BloodStays, "Blood stays", o.blood == camera::Stay::Game ? "5 seconds" : kTimes[int(o.blood) - 1]);
                row(TorchesStay, "Dropped torches stay", o.torches == camera::Stay::Game ? "12 seconds" : kTimes[int(o.torches) - 1]);
                const auto distance = [](float percent, const char *noLimit) {
                    char value[16];
                    std::snprintf(value, sizeof(value), "%.0f%%", double(percent));
                    return std::string(percent == 100.0f ? "As in the game" : percent == camera::kNoLimit ? noLimit : value);
                };
                row(DrawDistance, "Draw distance", distance(o.drawDistance, "Everything"));
                row(FogDistance, "Fog distance", distance(o.fog, "No fog"));
                break;
            }
            case Page::Cheats:
            {
                using cheats::Cheat;
                auto onOff = [](Cheat c) { return std::string(cheats::enabled(c) ? "On" : "Off"); };
                row(Health, "Infinite health", onOff(Cheat::InfiniteHealth));
                row(Kills, "One-hit kills", onOff(Cheat::OneHitKills));
                row(Unseen, "Guards never spot the ninja", onOff(Cheat::Unseen));
                row(Invasions, "Garden invasions", garden::kInvasionNames[int(garden::invasions())]);
                row(ItemsLost, "Items lost", garden::kItemsLostNames[int(garden::itemsLost())]);
                const play_as::Choice who = play_as::choice();
                row(PlayAs, "Play as", play_as::characters()[size_t(play_as::indexOf(who.character))].name);
                row(Moves, "Moves", who.character > 0 && who.theirMoves ? "Theirs" : "The ninja's", who.character > 0);
                row(ToGoal, "Teleport to the mission's goal", "");
                row(ToItem, "Teleport to the item", "");
                row(ToEnemy, "Teleport behind an enemy", "");
                row(Complete, "Complete the mission", "");
                break;
            }
            case Page::Character: // the ring itself: shino_ring.cpp, under this
            {
                const play_as::Character &front = play_as::characters()[size_t(ring::front())];
                const play_as::Choice who = play_as::choice();
                const float big = 26, w = textWidth(front.name, big);
                stroke(320 - w / 2 - 50, 366, 320 + w / 2 + 50, 366 + big + 8);
                text(glyphs, m, front.name, 320 - w / 2, 370, big, kChosen);
                text(glyphs, m, "<", 320 - w / 2 - 74, 370, big, kText);
                text(glyphs, m, ">", 320 + w / 2 + 74 - textWidth(">", big), 370, big, kText);
                const bool chosen = who.character == front.number && (front.number <= 0 || who.theirMoves == g.theirMoves);
                std::string line = front.number <= 0 ? std::string("As the game has it") : g.theirMoves ? std::string("With their own moves") : std::string("With the ninja's moves");
                if (!g.status.empty())
                    line = g.status;
                else if (chosen)
                    line += "   (chosen now)";
                text(glyphs, m, line, 320 - textWidth(line, 16) / 2, 408, 16, kValue);
                const std::string_view help = "Left / Right: turn   Up / Down: moves   Cross: play as   Triangle: back";
                text(glyphs, m, help, 320 - textWidth(help, 14) / 2, 440, 14, kDim);
                break;
            }
            case Page::Close:
                text(glyphs, m, "Close the game? What is not saved is lost.", left, top, size, kText);
                row(2, "Yes, close the game", "");
                row(3, "No", "");
                break;
            default: break;
            }
            if (!g.status.empty() && !ringShown)
                text(glyphs, m, g.status, 320 - textWidth(g.status, 16) / 2, 352, 16, kValue);
            const std::string_view help = "Up / Down: choose   Left / Right: change   Cross: confirm   Triangle: back";
            if (!ringShown)
                text(glyphs, m, help, 320 - textWidth(help, 14) / 2, 396, 14, kDim);
            submit(panel.vertices, nullptr, 0);
            if (brush)
                submit(strokes.vertices, brush, kBrushKey);
            else
            {
                for (Vertex &v : strokes.vertices)
                    v.rgba = rgba(0x50, 0x08, 0x0C, 0xB0); // untextured: 0x80 the full colour; alpha by 255
                submit(strokes.vertices, nullptr, 0);
            }
            submit(glyphs.vertices, g_font.texture, kFontKey);
        }
        void drawHint(const Mapper &m)
        {
            Batch glyphs;
            // Under the pause menu's list; on the title between its menu and the copyright lines.
            const bool title = g.where == Where::Title;
            const std::string_view hint = title ? "R1: Video, Camera, Character, Close Game" : "R1: Video, Camera, Cheats, Character, Close Game";
            text(glyphs, m, hint, 320 - textWidth(hint, 15) / 2, title ? 404 : 440, 15, kDim);
            submit(glyphs.vertices, g_font.texture, kFontKey);
        }
    } // namespace

    bool pauseInput(uint8_t *rdram, R5900Context *ctx)
    {
        const uint32_t pad = ctx->r[4].uw[0];
        uint32_t pressed;
        std::memcpy(&pressed, rdram + ((pad + 0x18u) & 0x1FFFFFFu), 4);
        if (g.where != Where::Pause)
            g.page = Page::None;
        g.where = Where::Pause;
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
        uint32_t repeated;
        std::memcpy(&repeated, rdram + ((pad + 0x1Cu) & 0x1FFFFFFu), 4);
        pageInput(pressed, repeated);
        if (g.page == Page::Close)
            g.row += 2;
        ctx->r[4].sd[0] = 0;
        return true;
    }

    bool titleInput(uint8_t *rdram, R5900Context *ctx, uint32_t pc)
    {
        const uint32_t pad = ctx->r[3].uw[0], field = pc == 0x004112c4u || pc == 0x004112dcu ? 0x1Cu : 0x18u;
        uint32_t value;
        std::memcpy(&value, rdram + ((pad + field) & 0x1FFFFFFu), 4);
        if (pc == 0x004112c4u) // the menu's first test, once a frame while it takes input: the port's pages
        {
            uint32_t pressed;
            std::memcpy(&pressed, rdram + ((pad + 0x18u) & 0x1FFFFFFu), 4);
            if (g.where != Where::Title)
                g.page = Page::None;
            g.where = Where::Title;
            g.listSeen = true;
            if (g.page == Page::None)
            {
                if (pressed & kR1)
                    open(Page::Video);
                else if (pressed & kL1)
                    open(Page::Close);
            }
            else
            {
                if (g.page == Page::Close)
                    g.row = g.row >= 2 ? g.row - 2 : g.row;
                pageInput(pressed, value); // (value: the repeating ones, for this pc)
                if (g.page == Page::Close)
                    g.row += 2;
            }
        }
        ctx->r[3].sd[0] = g.page == Page::None ? static_cast<int32_t>(value) : 0;
        return true;
    }

    void draw(float width, float height, float narrow, float depthMax)
    {
        // Every frame, whatever is on screen: the game draws text with its font in many places (the boot's screens, the
        // menus, the pause menu), not always where the pages open (the title's own items are pictures). Each texture
        // tried once (the last few remembered).
        {
            static std::array<std::shared_ptr<const Texture>, 8> tried;
            static size_t next = 0;
            std::vector<std::shared_ptr<const Texture>> drawn;
            gs::drawnTextures(1024, 256, drawn);
            gs::drawnTextures(256, 16, drawn);
            for (const auto &t : drawn)
            {
                if (t == g_font.texture || t == g_brush || std::find(tried.begin(), tried.end(), t) != tried.end())
                    continue;
                tried[next++ % tried.size()] = t;
                if (t->width == 1024)
                    parseFont(t);
                else
                    takeBrush(t);
            }
        }
        // A late picture can be followed by another before the game reads its buttons again (one or two at a time measured,
        // on a busy PC or with 30 to 90 ms added to each): an open page closes after a few such pictures, not at the
        // first, and the hint stays for one.
        g.missed = g.listSeen ? 0 : g.missed + 1;
        g.listSeen = false;
        const bool open = g.missed <= (g.page == Page::None ? 1 : 5);
        if (!open)
        {
            g.page = Page::None; // the menu closed (or another of its screens): the port's pages too
            ring::close();
            ring::idle();
            return;
        }
        if (!g_font.ok)
            return;
        Mapper m;
        m.width = width;
        m.height = height;
        m.xs = narrow; // a 4:3 picture's width in the one shown (1: not widescreen)
        if (g.page == Page::Character)
            ring::draw(width, height, narrow, depthMax);
        else
        {
            ring::close();
            ring::idle();
        }
        if (g.page == Page::None)
            drawHint(m);
        else
            drawPage(m, g_brush);
    }

    void setHudShapeAccess(const HudShapeAccess &access) { g_hud = access; }
    void setVideoAccess(video::Shared (*shared)(), void (*post)(const video::Settings &, bool))
    {
        g_shared.store(shared, std::memory_order_release);
        g_post.store(post, std::memory_order_release);
    }
    void setQuit(void (*quit)()) { g_quit.store(quit, std::memory_order_release); }
}
