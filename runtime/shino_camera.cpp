// The camera's options (shino_camera.h).
#include "shino_camera.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>
#include <system_error>

namespace shino::camera
{
    namespace
    {
        constexpr const char *kFovNames[kScenes] = {"fov", "fov_hideout", "fov_cutscenes"};
        constexpr const char *kFovVariables[kScenes] = {"SHINO_FOV", "SHINO_FOV_HIDEOUT", "SHINO_FOV_CUTSCENES"};

        constexpr const char *kStayNames[kStays] = {"game", "minute", "mission"};

        void parseStay(std::string_view text, Stay &stay)
        {
            for (int i = 0; i < kStays; ++i)
                if (text == kStayNames[i])
                    stay = static_cast<Stay>(i);
        }
        bool parseFov(const char *text, float &fov)
        {
            char *end = nullptr;
            const float value = std::strtof(text, &end);
            if (end == text || !std::isfinite(value))
                return false;
            fov = std::clamp(value, kMinFov, kMaxFov);
            return true;
        }
        // "100" to "1000", or the word for no limit
        constexpr const char *kAll = "all", *kOff = "off";
        void parseDistance(const char *text, const char *noLimit, float &distance)
        {
            char *end = nullptr;
            if (std::string_view(text) == noLimit)
                distance = kNoLimit;
            else if (const float value = std::strtof(text, &end); end != text && std::isfinite(value))
                distance = std::clamp(value, kDistances[0], kFarthest);
        }
        Options fromEnvironment()
        {
            Options o;
            for (int i = 0; i < kScenes; ++i)
                if (const char *e = std::getenv(kFovVariables[i]))
                    parseFov(e, o.fov[i]);
            const auto off = [](const char *name) {
                const char *e = std::getenv(name);
                return e && std::string_view(e) == "0";
            };
            o.follow = !off("SHINO_CAMERA_FOLLOW");
            o.close = !off("SHINO_CAMERA_CLOSE");
            o.tilt = !off("SHINO_CAMERA_TILT");
            o.ledge = !off("SHINO_CAMERA_LEDGE");
            o.lock = !off("SHINO_CAMERA_LOCK");
            o.kill = !off("SHINO_CAMERA_KILL");
            o.blur = !off("SHINO_BLUR");
            o.blurCutscenes = !off("SHINO_BLUR_CUTSCENES");
            if (const char *e = std::getenv("SHINO_BLOOD"))
                parseStay(e, o.blood);
            if (const char *e = std::getenv("SHINO_TORCHES"))
                parseStay(e, o.torches);
            if (const char *e = std::getenv("SHINO_DRAW_DISTANCE"))
                parseDistance(e, kAll, o.drawDistance);
            if (const char *e = std::getenv("SHINO_FOG"))
                parseDistance(e, kOff, o.fog);
            return o;
        }

        std::mutex g_lock; // the file, and one writer at a time
        std::filesystem::path g_file;
        // What the game's thread reads each frame.
        std::atomic<float> g_fov[kScenes];
        std::atomic<bool> g_follow, g_close, g_tilt, g_ledge, g_lockOn, g_kill, g_blur, g_blurCutscenes;
        std::atomic<Stay> g_blood, g_torches;
        std::atomic<float> g_drawDistance, g_fogDistance;
        void store(const Options &o)
        {
            for (int i = 0; i < kScenes; ++i)
                g_fov[i].store(std::clamp(o.fov[i], kMinFov, kMaxFov), std::memory_order_relaxed);
            g_follow.store(o.follow, std::memory_order_relaxed);
            g_close.store(o.close, std::memory_order_relaxed);
            g_tilt.store(o.tilt, std::memory_order_relaxed);
            g_ledge.store(o.ledge, std::memory_order_relaxed);
            g_lockOn.store(o.lock, std::memory_order_relaxed);
            g_kill.store(o.kill, std::memory_order_relaxed);
            g_blur.store(o.blur, std::memory_order_relaxed);
            g_blurCutscenes.store(o.blurCutscenes, std::memory_order_relaxed);
            g_blood.store(o.blood, std::memory_order_relaxed);
            g_torches.store(o.torches, std::memory_order_relaxed);
            g_drawDistance.store(o.drawDistance, std::memory_order_relaxed);
            g_fogDistance.store(o.fog, std::memory_order_relaxed);
        }
        const bool g_started = (store(fromEnvironment()), true);

        constexpr struct Switch
        {
            const char *name;
            bool Options::*option;
        } kSwitches[] = {{"follow", &Options::follow}, {"close", &Options::close}, {"tilt", &Options::tilt},
                         {"ledge", &Options::ledge}, {"lock", &Options::lock}, {"kill", &Options::kill},
                         {"blur", &Options::blur}, {"blur_cutscenes", &Options::blurCutscenes}};

        void write(const Options &o)
        {
            // Beside it first: a full disk or a crash leaves the old file.
            std::filesystem::path beside = g_file;
            beside += ".new";
            {
                std::ofstream f(beside, std::ios::trunc);
                f << "# Shinobido's camera (F2, Camera)\n"
                     "# fov, fov_hideout, fov_cutscenes: the field of view in percent of the game's own, 50 to 150\n"
                     "# follow: the camera turns towards where the ninja goes; close: held close to him by a wall, it moves off;\n"
                     "# tilt: it tilts with the ground's slope; ledge: it looks down on him as he hangs from a ledge;\n"
                     "# lock: it keeps the enemy locked on in view; kill: it stays tilted after a finishing move from above\n"
                     "# blur: the Hideout's soft glow; blur_cutscenes: each frame's trail on the next in cutscenes (on, off)\n"
                     "# blood, torches: how long blood and the torches of the dead stay (game, minute, mission)\n"
                     "# draw_distance: how far the scenery is drawn, in percent of the stage's own, 100 to 1000, or all\n"
                     "# fog: how far its fog begins and ends, in percent of the stage's own, 100 to 1000, or off\n";
                char line[64];
                for (int i = 0; i < kScenes; ++i)
                {
                    std::snprintf(line, sizeof(line), "%s = %.6g\n", kFovNames[i], double(o.fov[i]));
                    f << line;
                }
                for (const Switch &s : kSwitches)
                    f << s.name << " = " << (o.*s.option ? "on" : "off") << "\n";
                f << "blood = " << kStayNames[int(o.blood)] << "\n";
                f << "torches = " << kStayNames[int(o.torches)] << "\n";
                const auto distance = [&](const char *name, float value, const char *noLimit) {
                    std::snprintf(line, sizeof(line), "%.6g", double(value));
                    f << name << " = " << (value == kNoLimit ? noLimit : line) << "\n";
                };
                distance("draw_distance", o.drawDistance, kAll);
                distance("fog", o.fog, kOff);
                f.flush();
                if (!f)
                {
                    std::fprintf(stderr, "[shino:camera] the options could not be saved\n");
                    return;
                }
            }
            std::error_code error;
            std::filesystem::rename(beside, g_file, error);
            if (error)
                std::fprintf(stderr, "[shino:camera] the options could not be saved: %s\n", error.message().c_str());
        }
    }

    Options options()
    {
        Options o;
        for (int i = 0; i < kScenes; ++i)
            o.fov[i] = g_fov[i].load(std::memory_order_relaxed);
        o.follow = g_follow.load(std::memory_order_relaxed);
        o.close = g_close.load(std::memory_order_relaxed);
        o.tilt = g_tilt.load(std::memory_order_relaxed);
        o.ledge = g_ledge.load(std::memory_order_relaxed);
        o.lock = g_lockOn.load(std::memory_order_relaxed);
        o.kill = g_kill.load(std::memory_order_relaxed);
        o.blur = g_blur.load(std::memory_order_relaxed);
        o.blurCutscenes = g_blurCutscenes.load(std::memory_order_relaxed);
        o.blood = g_blood.load(std::memory_order_relaxed);
        o.torches = g_torches.load(std::memory_order_relaxed);
        o.drawDistance = g_drawDistance.load(std::memory_order_relaxed);
        o.fog = g_fogDistance.load(std::memory_order_relaxed);
        return o;
    }
    void setOptions(const Options &o, bool save)
    {
        const std::lock_guard lock(g_lock);
        store(o);
        if (save && !g_file.empty())
            write(options());
    }
    void useFile(const std::filesystem::path &file)
    {
        const std::lock_guard lock(g_lock);
        g_file = file;
        Options o = options();
        std::ifstream f(file);
        bool close = false; // the file has it (0.1.16's has not: "follow" was both)
        for (std::string line; std::getline(f, line);)
        {
            line.erase(std::remove_if(line.begin(), line.end(), [](char c) { return c == ' ' || c == '\t' || c == '\r'; }), line.end());
            const size_t equals = line.find('=');
            if (line.empty() || line[0] == '#' || equals == std::string::npos)
                continue;
            const std::string name = line.substr(0, equals), value = line.substr(equals + 1);
            for (int i = 0; i < kScenes; ++i)
                if (name == kFovNames[i])
                    parseFov(value.c_str(), o.fov[i]);
            if (name == "blood")
                parseStay(value, o.blood);
            if (name == "torches")
                parseStay(value, o.torches);
            if (name == "draw_distance")
                parseDistance(value.c_str(), kAll, o.drawDistance);
            if (name == "fog")
                parseDistance(value.c_str(), kOff, o.fog);
            for (const Switch &s : kSwitches)
                if (name == s.name && (value == "on" || value == "off"))
                {
                    o.*s.option = value == "on";
                    close |= s.option == &Options::close;
                }
        }
        if (!close && !o.follow)
            o.close = false;
        store(o);
    }

    Scene scene(const uint8_t *rdram)
    {
        const auto word = [rdram](uint32_t address) {
            uint32_t value;
            std::memcpy(&value, rdram + address, 4);
            return value;
        };
        // The in-engine cutscenes fix the frame timer's step (gp-0x6cec, its +0x40: 0x316890), nothing else does.
        if (const uint32_t timer = word(0x625a84u); timer >= 0x100000u && timer < 0x1FFFF00u && rdram[timer + 0x40u] != 0)
            return Scene::Cutscene;
        return word(0x625ab4u) != 0 ? Scene::Hideout : Scene::Mission; // gp-0x6cbc: the Hideout's scene, 0 in a mission
    }
    float fovScale(const uint8_t *rdram) { return g_fov[int(scene(rdram))].load(std::memory_order_relaxed) / 100.0f; }
    bool follows() { return g_follow.load(std::memory_order_relaxed); }
    bool movesOff() { return g_close.load(std::memory_order_relaxed); }
    bool tilts() { return g_tilt.load(std::memory_order_relaxed); }
    bool tiltsOnLedges() { return g_ledge.load(std::memory_order_relaxed); }
    bool keepsKillTilt() { return g_kill.load(std::memory_order_relaxed); }
    bool locks() { return g_lockOn.load(std::memory_order_relaxed); }

    namespace
    {
        bool g_inCutscene = false;
        uint32_t g_mode = 0;        // the main camera's mode object, once it has run
        float g_groundPitch = 0.0f; // its slope's pitch when the ground's camera last ran
        // The camera as the frame before left it, noted before its mode moves it
        struct Before
        {
            uint64_t vblank = ~0ull;
            uint32_t view = 0;
            float eye[3] = {}, target[3] = {};
        } g_before;
    }
    void frame(const uint8_t *rdram)
    {
        g_inCutscene = scene(rdram) == Scene::Cutscene;
        // SHINO_TRACE_CAMERA=1: each frame, the game's clock (vblanks), the camera's eye and the point it looks at, its
        // mode's number, the player's pitch and the slope's.
        if (static const bool trace = std::getenv("SHINO_TRACE_CAMERA") != nullptr; trace)
        {
            uint32_t timer = 0, clock = 0, view = 0, number = 0;
            std::memcpy(&timer, rdram + 0x625a84u, 4);
            if (g_mode == 0 || timer < 0x100000u || timer > 0x1FFFF00u)
                return;
            float at[8], pitch[3];
            std::memcpy(&clock, rdram + timer + 0x1cu, 4);
            std::memcpy(&view, rdram + g_mode + 0xcu, 4);
            std::memcpy(&number, rdram + g_mode + 0x78u, 4);
            std::memcpy(pitch, rdram + g_mode + 0x4cu, sizeof(pitch));
            std::memcpy(at, rdram + (view & 0x1FFFFFFu) + 0x30u, sizeof(at));
            std::printf("[camera] %u eye %.4f %.4f %.4f at %.4f %.4f %.4f mode %x pitch %.3f slope %.3f\n", clock, at[0], at[1], at[2], at[4],
                        at[5], at[6], number, pitch[0], pitch[2]);
        }
    }
    float drawDistance() { return g_drawDistance.load(std::memory_order_relaxed) / 100.0f; }
    float fogDistance() { return g_fogDistance.load(std::memory_order_relaxed) / 100.0f; }
    int distanceStep(float percent)
    {
        int nearest = 0;
        for (int i = 1; i < kDistanceSteps; ++i)
            if (percent == kDistances[i] || std::fabs(percent - kDistances[i]) < std::fabs(percent - kDistances[nearest]))
                nearest = i;
        return nearest;
    }
    Stay torches() { return g_torches.load(std::memory_order_relaxed); }
    bool blurs() { return (g_inCutscene ? g_blurCutscenes : g_blur).load(std::memory_order_relaxed); }

    namespace
    {
        constexpr uint64_t kLastFrame = 8; // fields: a frame's at 25 a second is 2, a slow one's more
        struct Heading
        {
            uint64_t vblank = 0;
            float x = 0, z = 0;
            uint64_t given = ~0ull; // the frame keptHeading last gave it back
        } g_heading;
    }
    void keptHeading(uint64_t vblank, float &x, float &z)
    {
        Heading &h = g_heading;
        if (vblank < h.vblank || vblank - h.vblank > kLastFrame || h.x * x + h.z * z < 0.7071f)
            return;
        x = h.x;
        z = h.z;
        h.given = vblank;
    }
    void keepHeading(uint64_t vblank, float x, float z)
    {
        const float length = std::sqrt(x * x + z * z);
        if (length > 1e-3f)
            g_heading = {vblank, x / length, z / length, g_heading.given};
    }
    void moving(const uint8_t *rdram, uint32_t mode)
    {
        uint32_t number;
        std::memcpy(&number, rdram + mode + 0x78u, 4);
        if (number == 0u)
            std::memcpy(&g_groundPitch, rdram + mode + 0x54u, 4);
        g_mode = mode;
    }
    void sceneEnds(uint64_t vblank, uint8_t *rdram, uint32_t mode)
    {
        // (A move filmed by the ground's camera, 0x137a40, has had the slope's pitch eased back meanwhile.)
        if (keepsKillTilt() || (vblank >= g_before.vblank && vblank - g_before.vblank <= kLastFrame))
            return;
        std::memcpy(rdram + mode + 0x54u, &g_groundPitch, 4);
    }
    namespace
    {
        struct LockTilt
        {
            uint64_t vblank = ~0ull;        // the last frame locked on
            float pitch = 0.0f, given = 0.0f; // the player's pitch as he let go, and the lock-on's tilt added to it
        } g_lockTilt;
    }
    void lockTilts(uint64_t vblank, uint8_t *rdram, uint32_t mode)
    {
        LockTilt &l = g_lockTilt;
        if (l.given != 0.0f)
        {
            float pitch, slope;
            std::memcpy(&pitch, rdram + mode + 0x4cu, 4);
            std::memcpy(&slope, rdram + mode + 0x54u, 4);
            // (what is left of it: he may have moved the view since, and the game keeps it within its limits)
            const float side = l.given > 0.0f ? 1.0f : -1.0f;
            const float back = side * std::clamp((pitch - l.pitch) * side, 0.0f, std::fabs(l.given));
            pitch -= back, slope += back;
            std::memcpy(rdram + mode + 0x4cu, &pitch, 4);
            std::memcpy(rdram + mode + 0x54u, &slope, 4);
            l.given = 0.0f;
        }
        l.vblank = vblank;
    }
    void lockLetGo(uint64_t vblank, uint8_t *rdram, uint32_t mode)
    {
        LockTilt &l = g_lockTilt;
        const bool justNow = vblank >= l.vblank && vblank - l.vblank <= kLastFrame;
        l.vblank = ~0ull;
        if (!justNow)
            return;
        float pitch, slope;
        std::memcpy(&pitch, rdram + mode + 0x4cu, 4);
        std::memcpy(&slope, rdram + mode + 0x54u, 4);
        l.pitch = pitch, l.given = slope;
        pitch += slope, slope = 0.0f; // (the game keeps the sum within the player's limits itself, right after)
        std::memcpy(rdram + mode + 0x4cu, &pitch, 4);
        std::memcpy(rdram + mode + 0x54u, &slope, 4);
    }
    void before(uint64_t vblank, const uint8_t *rdram, uint32_t view)
    {
        g_before.vblank = vblank;
        g_before.view = view;
        std::memcpy(g_before.eye, rdram + view + 0x30u, sizeof(g_before.eye));
        std::memcpy(g_before.target, rdram + view + 0x40u, sizeof(g_before.target));
    }
    float easedDistance(uint64_t vblank, const float way[3], const float target[3], const Easing &easing, float otherwise)
    {
        const Before &b = g_before;
        if (b.vblank != vblank)
            return otherwise;
        const float was = std::hypot(b.target[0] - b.eye[0], b.target[1] - b.eye[1], b.target[2] - b.eye[2]);
        const float left = was + (target[0] - b.target[0]) * way[0] + (target[1] - b.target[1]) * way[1] +
                           (target[2] - b.target[2]) * way[2] - easing.rest; // the point went on, the eye not yet
        const float size = std::fabs(left);
        if (!(size < easing.rest)) // (a jump, or a wall's: the game's own)
            return otherwise;
        const float kept = size <= easing.least ? 0.0f : (size - easing.least) * (1.0f - easing.share);
        return easing.rest + std::copysign(kept, left);
    }
    void steadyEye(uint64_t vblank, const float way[3], const float target[3], const Easing &easing, float eye[3])
    {
        const Heading &h = g_heading;
        const Before &b = g_before;
        if (h.given != vblank || h.vblank != vblank || b.vblank != vblank)
            return;
        const float x = b.target[0] - b.eye[0], y = b.target[1] - b.eye[1], z = b.target[2] - b.eye[2], along = std::hypot(x, z);
        const float wanted = std::hypot(way[0], way[2]);
        if (!(along > 1e-3f) || !(wanted > 1e-3f))
            return;
        const float left = 1.0f - std::clamp(easing.share, 0.0f, 1.0f);
        const float turn = left * std::atan2(way[0] * z - way[2] * x, way[0] * x + way[2] * z); // from the way wanted to where it looked
        const float pitch = std::atan2(way[1], wanted), up = pitch + left * (std::atan2(y, along) - pitch);
        const float hx = way[0] / wanted, hz = way[2] / wanted, c = std::cos(turn), s = std::sin(turn), level = std::cos(up);
        const float now[3] = {(hx * c - hz * s) * level, std::sin(up), (hz * c + hx * s) * level};
        const float away = easedDistance(vblank, now, target, easing, std::hypot(target[0] - eye[0], target[1] - eye[1], target[2] - eye[2]));
        for (int i = 0; i < 3; ++i)
            eye[i] = target[i] - away * now[i];
    }
}
