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

        bool parseFov(const char *text, float &fov)
        {
            char *end = nullptr;
            const float value = std::strtof(text, &end);
            if (end == text || !std::isfinite(value))
                return false;
            fov = std::clamp(value, kMinFov, kMaxFov);
            return true;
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
            o.tilt = !off("SHINO_CAMERA_TILT");
            o.lock = !off("SHINO_CAMERA_LOCK");
            o.blur = !off("SHINO_BLUR");
            o.blurCutscenes = !off("SHINO_BLUR_CUTSCENES");
            return o;
        }

        std::mutex g_lock; // the file, and one writer at a time
        std::filesystem::path g_file;
        // What the game's thread reads each frame.
        std::atomic<float> g_fov[kScenes];
        std::atomic<bool> g_follow, g_tilt, g_lockOn, g_blur, g_blurCutscenes;
        void store(const Options &o)
        {
            for (int i = 0; i < kScenes; ++i)
                g_fov[i].store(std::clamp(o.fov[i], kMinFov, kMaxFov), std::memory_order_relaxed);
            g_follow.store(o.follow, std::memory_order_relaxed);
            g_tilt.store(o.tilt, std::memory_order_relaxed);
            g_lockOn.store(o.lock, std::memory_order_relaxed);
            g_blur.store(o.blur, std::memory_order_relaxed);
            g_blurCutscenes.store(o.blurCutscenes, std::memory_order_relaxed);
        }
        const bool g_started = (store(fromEnvironment()), true);

        void write(const Options &o)
        {
            // Beside it first: a full disk or a crash leaves the old file.
            std::filesystem::path beside = g_file;
            beside += ".new";
            {
                std::ofstream f(beside, std::ios::trunc);
                f << "# Shinobido's camera (F2, Camera)\n"
                     "# fov, fov_hideout, fov_cutscenes: the field of view in percent of the game's own, 50 to 150\n"
                     "# follow: the camera turns towards where the ninja goes; tilt: it tilts with the ground's slope;\n"
                     "# lock: it keeps the enemy locked on in view\n"
                     "# blur: the Hideout's soft glow; blur_cutscenes: each frame's trail on the next in cutscenes (on, off)\n";
                char line[64];
                for (int i = 0; i < kScenes; ++i)
                {
                    std::snprintf(line, sizeof(line), "%s = %.6g\n", kFovNames[i], double(o.fov[i]));
                    f << line;
                }
                f << "follow = " << (o.follow ? "on" : "off") << "\ntilt = " << (o.tilt ? "on" : "off") << "\nlock = " << (o.lock ? "on" : "off")
                  << "\nblur = " << (o.blur ? "on" : "off") << "\nblur_cutscenes = " << (o.blurCutscenes ? "on" : "off") << "\n";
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
        o.tilt = g_tilt.load(std::memory_order_relaxed);
        o.lock = g_lockOn.load(std::memory_order_relaxed);
        o.blur = g_blur.load(std::memory_order_relaxed);
        o.blurCutscenes = g_blurCutscenes.load(std::memory_order_relaxed);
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
            if (name == "follow" && (value == "on" || value == "off"))
                o.follow = value == "on";
            if (name == "tilt" && (value == "on" || value == "off"))
                o.tilt = value == "on";
            if (name == "lock" && (value == "on" || value == "off"))
                o.lock = value == "on";
            if (name == "blur" && (value == "on" || value == "off"))
                o.blur = value == "on";
            if (name == "blur_cutscenes" && (value == "on" || value == "off"))
                o.blurCutscenes = value == "on";
        }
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
    bool tilts() { return g_tilt.load(std::memory_order_relaxed); }
    bool locks() { return g_lockOn.load(std::memory_order_relaxed); }

    namespace
    {
        bool g_inCutscene = false;
    }
    void frame(const uint8_t *rdram) { g_inCutscene = scene(rdram) == Scene::Cutscene; }
    bool blurs() { return (g_inCutscene ? g_blurCutscenes : g_blur).load(std::memory_order_relaxed); }

    namespace
    {
        struct Heading
        {
            uint64_t vblank = 0;
            float x = 0, z = 0;
            uint64_t given = ~0ull; // the frame keptHeading last gave it back
        } g_heading;
        constexpr uint64_t kLastFrame = 8; // fields: a frame's at 25 a second is 2, a slow one's more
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
    void steadyEye(uint64_t vblank, float x, float z, const float target[3], float share, float eye[3])
    {
        const Heading &h = g_heading;
        const float looked = std::hypot(x, z), away = std::hypot(target[0] - eye[0], target[2] - eye[2]);
        if (h.given != vblank || h.vblank != vblank || !(looked > 1e-3f) || !(away > 1e-3f))
            return;
        const float left = std::atan2(h.x * z - h.z * x, h.x * x + h.z * z); // from the heading to where it looked
        const float turn = left * (1.0f - std::clamp(share, 0.0f, 1.0f)), c = std::cos(turn), s = std::sin(turn);
        eye[0] = target[0] - away * (h.x * c - h.z * s);
        eye[2] = target[2] - away * (h.z * c + h.x * s);
    }
}
