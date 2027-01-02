// Shinobido: Way of the Ninja on BozoEngine: the headless runner (shino-headless) and the window (shinobido).
// The headless runner prints what is not native yet: the end reason, unknown device accesses by site, library calls by
// name (SHINO_CALL_STATS=1). Each stop is the next thing to name or answer.
#include "bozo/app/frame_pacer.h"
#include "bozo/audio/wav.h"
#include "bozo/ee/dispatcher.h"
#include "bozo/host/free_host.h"
#include "bozo/port.h"
#include "bozo/audio/mixer.h"
#include "bozo/render/renderer.h"
#include "bozo/render/texture_replace.h"
#include "shino_camera.h"
#include "shino_cheats.h"
#include "shino_garden.h"
#include "shino_gs.h"
#include "shino_menu.h"
#include "shino_play_as.h"
#include "shino_models.h"
#include "shino_ring.h"
#include "shino_native3d.h"
#include "shino_functions.h"
#include "shino_port.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <cstring>
#include <exception>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN // (no winsock: its s_host macro)
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#ifdef SHINO_WITH_WINDOW
#include "bozo/app/app.h"
#include "bozo/app/audio_device.h"
#include "bozo/app/device_pad.h"
#include "bozo/app/video_settings.h"
#include "bozo/app/window.h"
#endif

namespace
{
    // The folder of this executable ("" when unknown).
    std::filesystem::path executableFolder()
    {
#ifdef _WIN32
        std::wstring buffer(32768, L'\0');
        const DWORD n = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (n == 0 || n >= buffer.size())
            return {};
        buffer.resize(n);
        return std::filesystem::path(buffer).parent_path();
#else
        std::error_code ec;
        const std::filesystem::path self = std::filesystem::read_symlink("/proc/self/exe", ec);
        return ec ? std::filesystem::path() : self.parent_path();
#endif
    }

    // A game folder staged by tools/shino_build.py (the release's launcher builds it on the player's PC) holds what the
    // build's absolute paths name in a developer's tree: the prepared ELF (shino.elf), the symbol map
    // (shino_symbols.txt) and the disc image (disc.iso) beside the executable. Each is taken from there when present, so
    // the folder can be moved; --elf, --iso and --symbols still come first. Only a folder the stage step made (it writes
    // shino_build.json): a developer's build folder is left as it is. (Onimusha_Recomp's scheme.)
    void useStagedFolder(bozo::host::FreeOptions &options)
    {
        const std::filesystem::path here = executableFolder();
        std::error_code ec;
        if (here.empty() || !std::filesystem::exists(here / "shino_build.json", ec))
            return;
        if (std::filesystem::exists(here / "shino.elf", ec))
            options.elf = (here / "shino.elf").string();
        if (std::filesystem::exists(here / "disc.iso", ec))
            options.iso = (here / "disc.iso").string();
        if (std::filesystem::exists(here / "shino_symbols.txt", ec))
            options.symbolMap = (here / "shino_symbols.txt").string();
    }
    // SHINO_ANSWER_DANGER=1 (play drivers): after some missions a rival ninja comes ("I sense danger... This might be
    // the end for me... Continue anyway?", the mission flow's states 13 then 14; the cursor starts on No). The assist answers
    // Yes (Left, then Cross), then fights until the flow leaves play: every 120 frames a teleport just behind the
    // nearest enemy and four Square presses. The script's own input is held back meanwhile.
    class DangerAssist final : public bozo::libs::PadInput
    {
    public:
        explicit DangerAssist(bozo::libs::PadInput *inner) : inner_(inner) {}

        void read(uint32_t frame, int player, bozo::libs::PadInputState &out) override
        {
            if (inner_)
                inner_->read(frame, player, out);
            if (player != 0)
                return;
            if (shino::cheats::grabWanted(frame))
            {
                out.buttons = bozo::libs::kPadTriangle;
                return;
            }
            const uint32_t state = shino::missionFlowState();
            if (state == 13 && phase_ == Phase::Idle)
            {
                phase_ = Phase::Answer;
                start_ = frame;
            }
            if (phase_ == Phase::Idle)
                return;
            const uint32_t at = frame - start_;
            out.buttons = 0;
            if (phase_ == Phase::Answer)
            {
                // the dialog is shown when the flow goes on to 14 (which stays through the rating): from then, Left
                // twice (onto Yes), then Cross
                if (state == 14 && shown_ == 0)
                    shown_ = frame;
                if (shown_ == 0)
                {
                    if (at > 600) // no dialog
                        phase_ = Phase::Idle;
                    return;
                }
                const uint32_t since = frame - shown_;
                if ((since >= 30 && since < 36) || (since >= 60 && since < 66))
                    out.buttons = bozo::libs::kPadLeft;
                else if (since >= 90 && since < 96)
                    out.buttons = bozo::libs::kPadCross;
                else if (since >= 100)
                {
                    phase_ = Phase::Fight;
                    start_ = frame;
                    shown_ = 0;
                    std::printf("[shino:assist] danger: Yes at frame %u, fighting\n", frame);
                }
                return;
            }
            // fighting: until the mission is over (12 complete or failed, or back at the hideout), or 9000 frames
            if (state == 12 || state == 15 || state == 17 || state == 0 || at > 9000) // 17: the encounter's scene over
            {
                std::printf("[shino:assist] fight over at frame %u (state %u)\n", frame, state);
                phase_ = Phase::Idle;
                return;
            }
            const uint32_t step = at % 120;
            if (step == 0)
                shino::cheats::teleportToEnemy();
            if ((step >= 15 && step < 21) || (step >= 35 && step < 41) || (step >= 55 && step < 61) || (step >= 75 && step < 81))
                out.buttons = bozo::libs::kPadSquare;
            else if ((step >= 95 && step < 99) || (step >= 107 && step < 111)) // Grab: a soul fragment a leader drops
                out.buttons = bozo::libs::kPadTriangle;
        }

    private:
        enum class Phase { Idle, Answer, Fight };
        bozo::libs::PadInput *inner_;
        Phase phase_ = Phase::Idle;
        uint32_t start_ = 0, shown_ = 0;
    };
} // namespace

int main(int argc, char **argv)
{
    bozo::host::FreeOptions options;
    // 60 frames a second (shino::fps60: the default; SHINO_60FPS=0 the console's 25): fields at NTSC's rate and a frame every field; the game's frame timer told so
    // (shino_render.cpp, frameTimer60).
    const bool fps60 = shino::fps60();
    const uint32_t fieldsPerSecond = fps60 ? 60u : 50u;
    options.framePeriodCycles = 294912000 / fieldsPerSecond; // PAL (VMODE = PAL in SYSTEM.CNF)
    // The GS's colour arithmetic (Renderer::setGsArithmetic): texel x colour / 128 and the fog's / 256 truncated, as the
    // GS computes them. Exact (rounded once), the night missions' fogged scenes read 3-5 levels brighter than PCSX2's
    // (median 37 where it has 32); truncated, within 1-2 (docs/RECOMP_NOTES.md). SHINO_GS_ARITHMETIC=0: exact.
    {
        const char *e = std::getenv("SHINO_GS_ARITHMETIC");
        bozo::render::Renderer::instance().setGsArithmetic(!(e && *e == '0'));
    }
    // The SPU2's own 4-point Gaussian interpolation of the voices (Mixer::setGaussianInterpolation): with Catmull-Rom the
    // Hideout's music read 1-6 dB brighter than PCSX2's above 4 kHz (as loud below); with it, within 0.2 dB in every band
    // from 200 Hz up (docs/RECOMP_NOTES.md). SHINO_GAUSSIAN=0: Catmull-Rom.
    {
        const char *e = std::getenv("SHINO_GAUSSIAN");
        bozo::audio::Mixer::setGaussianInterpolation(!(e && *e == '0'));
    }
    bool window = false;
    bool mute = false; // --mute: no sound through the speakers (hidden runs, tests, captures)
#ifdef SHINO_WITH_WINDOW
    window = true;
    {
        bozo::app::Identity identity{"Shinobido: Way of the Ninja", "Shinobido_WOTN_Recomp", "shinobido-recomp", "SCES_539.31"};
        identity.portableIn = {".", ".."}; // portable.txt beside the game, or beside the launcher (a release's game\ folder)
        bozo::app::setIdentity(identity);
    }
    bozo::app::WindowOptions windowOptions;
    windowOptions.title = "Shinobido: Way of the Ninja - BozoEngine";
    windowOptions.width = 960;
    windowOptions.height = 720;
    // SHINO_CAPTURE_FRAMES=<item>[,<item>...], each <frame> or <first>:<last>:<step>: the window's picture at those game
    // frames (the pad script's frames), as frame_<n>.png in PS2X_CAPTURE_WINDOW_DIR (play tests: what the screen shows).
    if (const char *e = std::getenv("SHINO_CAPTURE_FRAMES"))
        for (const char *p = e; p && *p;)
        {
            unsigned long long first, last, step;
            if (std::sscanf(p, "%llu:%llu:%llu", &first, &last, &step) == 3 && step > 0)
                for (unsigned long long f = first; f <= last; f += step)
                    windowOptions.captureFrames.push_back(f);
            else if (std::sscanf(p, "%llu", &first) == 1)
                windowOptions.captureFrames.push_back(first);
            p = std::strchr(p, ',');
            if (p)
                ++p;
        }
#endif
    options.elf = SHINO_DEFAULT_ELF;
    options.iso = SHINO_DEFAULT_ISO;
    // SCES_539.31 is stripped: the symbol map (recomp/shino_symbols.txt) names the functions the engine answers.
    options.symbolMap = SHINO_SYMBOL_MAP;
    useStagedFolder(options); // (a release's game folder: shino.elf, disc.iso and shino_symbols.txt beside it)
    // The boot waits for the IOP sound modules' RPC servers before any frame ends: they advance while it waits.
    options.advanceLibrariesWhileStalled = true;
    // The game's threads share lists behind di ... ei (the heap, the files to load): no other thread comes in between, as
    // on the PS2 (a load of 300 motions crashed about 1 time in 40).
    options.holdInterruptsOff = true;
    options.frames = window ? 0 : 600;
    options.printGameOutput = true;
    std::string wav, dumpRam;
    for (int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        if (a == "--frames" && i + 1 < argc)
            options.frames = std::stoul(argv[++i]);
        else if (a == "--pad-script" && i + 1 < argc)
            options.padScript = argv[++i];
        else if (a == "--card-dir" && i + 1 < argc)
            options.cardDir = argv[++i];
#ifdef SHINO_WITH_WINDOW
        else if (a == "--user-dir" && i + 1 < argc) // saves, settings, logs (bozo/app/app.h, userDirectory)
            bozo::app::setUserDirectory(argv[++i]);
#endif
        else if (a == "--out" && i + 1 < argc)
            options.out = argv[++i];
        else if (a == "--elf" && i + 1 < argc)
            options.elf = argv[++i];
        else if (a == "--iso" && i + 1 < argc)
            options.iso = argv[++i];
        else if (a == "--symbols" && i + 1 < argc)
            options.symbolMap = argv[++i];
        else if (a == "--wav" && i + 1 < argc)
            wav = argv[++i];
        else if (a == "--headless")
            window = false;
        else if (a == "--profile-io")
            options.profileIo = true;
        else if (a == "--mute")
            mute = true;
        else if (a == "--quiet")
            options.printGameOutput = false;
        else if (a == "--dump-ram" && i + 1 < argc)
            dumpRam = argv[++i];
        else if (a == "--load-state" && i + 1 < argc)
            options.loadState = argv[++i];
        else if (a == "--save-state" && i + 1 < argc)
            options.saveState = argv[++i];
        else if (a == "--save-state-at" && i + 1 < argc)
            options.saveStateFrame = std::stoul(argv[++i]);
#ifdef SHINO_WITH_WINDOW
        else if (a == "--no-vsync")
            windowOptions.vsync = false;
        else if (a == "--fullscreen")
            windowOptions.fullscreen = true;
        else if (a == "--hidden") // no visible window: it presents offscreen (screenshots and captures still work)
            windowOptions.hidden = true;
#endif
        else
        {
            std::fprintf(stderr, "Usage: shinobido [--frames N] [--headless] [--elf FILE] [--iso FILE] [--symbols FILE]\n"
                                 "                 [--card-dir DIR] [--pad-script FILE] [--wav FILE] [--out FILE]\n"
                                 "                 [--profile-io] [--quiet] [--mute]\n"
                                 "                 [--dump-ram FILE] [--load-state FILE] [--save-state FILE --save-state-at N]\n"
                                 "                 [--fullscreen] [--no-vsync] [--hidden] [--user-dir DIR]\n");
            return a == "--help" ? 0 : 2;
        }
    }
#ifdef SHINO_WITH_WINDOW
    // The memory cards of a played game live in the user folder (%APPDATA%\Shinobido_WOTN_Recomp: mc0, mc1, or
    // PS2X_USER_DIR), so a save outlives the session without --card-dir. Headless and scripted runs (a pad script, a
    // hidden window's captures) keep fresh cards in memory unless given --card-dir, so a test never touches the
    // player's saves; SHINO_MEMORY_CARDS=1 keeps them in memory for a played game too. (Onimusha_Recomp's rule.)
    if (window && !windowOptions.hidden && options.padScript.empty() && options.cardDir.empty() &&
        !std::getenv("SHINO_MEMORY_CARDS") && !bozo::app::userDirectory().empty())
    {
        options.cardDir = bozo::app::userDirectory().string();
        std::printf("[shino] memory cards in %s\n", options.cardDir.c_str());
    }
    // The player's video settings (video.ini and the Video tab: the size, mode, render scale, widescreen ...; PS2X_*
    // over them) for a run shown; a hidden (scripted) run keeps the window's defaults, its captures the same size.
    bozo::app::video::offerWidescreen(true);
    bozo::app::video::offerWidescreen16x10(true); // the views widened to any shape (shino_port.cpp, shino_gs_state.cpp)
    bozo::app::video::offerWidescreenUltrawide(true); // 21:9, 32:9, 48:9
    bozo::app::video::offerHudShapes(true);           // the HUD within any of them no wider than the picture (gs::hudSpan)
    if (!windowOptions.hidden)
    {
        bozo::app::video::loadAtStartup(windowOptions.width, windowOptions.height);
        if (windowOptions.fullscreen)
            bozo::app::video::edited().mode = bozo::app::video::WindowMode::Borderless;
        windowOptions.videoSettings = true;
    }
    // A hidden run's frame rate (the tests of the frames between the game's): PS2X_FRAME_RATE, n a second or "monitor"
    else if (const char *rate = std::getenv("PS2X_FRAME_RATE"); rate && *rate)
        bozo::render::Renderer::instance().setFrameRate(std::strcmp(rate, "monitor") == 0 ? -1 : std::clamp(std::atoi(rate), 0, 1000));
    // A hidden run's texture pack (its tests): PS2X_TEXTURE_PACK, a folder
    if (const char *pack = std::getenv("PS2X_TEXTURE_PACK"); windowOptions.hidden && pack && *pack && std::string(pack) != "off")
        bozo::render::TextureReplacements::instance().setFolder(pack);
    // A hidden run's texture smoothing (its tests): PS2X_TEXTURE_SMOOTHING, trilinear or 2 to 16 (anisotropic)
    if (const char *smooth = std::getenv("PS2X_TEXTURE_SMOOTHING"); windowOptions.hidden && smooth && *smooth)
        bozo::render::Renderer::instance().setTextureSmoothing(std::strcmp(smooth, "trilinear") == 0 ? 1 : std::clamp(std::atoi(smooth), 0, 16));
#endif
    // SHINO_REAL_TIME=0: a window run on the EE clock alone (nothing host-timed: the same frames as headless), for
    // captures to compare between builds or modes.
    options.realTime = window && !(std::getenv("SHINO_REAL_TIME") && *std::getenv("SHINO_REAL_TIME") == '0');
    // A frame that takes the PC longer than the console's fields: the game's clock keeps the PC's time all the same, so
    // the next frames span more fields and step the game further, as the console's slow frames do (its frame timer
    // counts them), and the sound, made on that clock, does not run dry. Without it the game went on in slow motion and
    // the sound broke up (issue #62: 40 frames a second at 48:9). The engine charges the time at a frame's end outside
    // the interrupt handlers; this game's frames all end in one, so the port does (onFrame below, shino::owe), and the
    // engine only lets the sound catch up as far. SHINO_KEEP_TIME=0: as before.
    options.hostTimeClock = options.realTime && !(std::getenv("SHINO_KEEP_TIME") && *std::getenv("SHINO_KEEP_TIME") == '0');
    options.gameTag = "SCES-53931"; // a save state loads only into Shinobido
    bozo::host::FreeHost host(options);
    // The pause menu's Close Game (shino_menu.cpp): the run ends at the frame's end, as the window's close does.
    static bozo::host::FreeHost *s_host = &host;
    shino::menu::setQuit([] { s_host->requestStop(); });
    bozo::ee::Dispatcher d(host);
    shino::installAudio(host.libraries(), d.runtime().memory.ram());
    shino::installState(*host.stateSections());
    // The movies (libmpeg native): the SDK's results, pictures as soon as decoded (the player queues them and shows
    // them from its own vblank handler), and a read-ahead long enough for the audio the player waits for before its
    // first picture (the first audio packet comes after 14 pictures; it wants 0x6000 bytes).
    host.libraries().mpegOptions = {.referenceLayout = false, .paced = false, .sdkNodata = false, .picturesAhead = 32, .sdkDemux = true};
    // A PAL disc (SYSTEM.CNF: VMODE = PAL): the game's graphics init asks for the console's own video mode (0), which
    // is PAL's 50 fields a second here; the movie player asks for PAL explicitly.
    host.libraries().palConsole = !fps60;
    // The console's clock (sceCdReadClock: the date saves carry, the Mission Editor's construction data among them):
    // the host's in a window shown (or with SHINO_HOST_CLOCK=1), as a console's is the real date; hidden and headless
    // runs keep the engine's fixed date (2001/06/18), so scripted runs stay the same from run to run.
    host.libraries().cd.hostClock = std::getenv("SHINO_HOST_CLOCK") != nullptr;
#ifdef SHINO_WITH_WINDOW
    if (window && !windowOptions.hidden)
        host.libraries().cd.hostClock = true;
#endif
    d.setFunctions(shino_function_table, shino_function_count, shino_resume_table, shino_resume_count);
    bozo::port::Registry registry;
    shino::install(d.runtime(), registry);
    std::string error;
    if (!host.setUp(d, shino_external_table, shino_external_count, &registry, error))
    {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 2;
    }

    bozo::app::FramePacer pacer;
    pacer.setPaced(window);
    // Each frame held to the game's own time: the vblanks (PAL fields, 50 a second) it spanned. The game flips every
    // second vblank (its vblank handler's minimum is 2: 25 frames a second, menus and gameplay alike), so a cap of 50
    // frames a second ran it at twice its speed wherever the port kept up. PS2X_FRAME_CAP overrides.
    const bool capFromEnvironment = std::getenv("PS2X_FRAME_CAP") != nullptr;
    if (!capFromEnvironment)
        pacer.setCap(fps60 ? 60 : 25);
    uint64_t lastFrameCycles = 0, lastCharged = 0;
    bozo::host::HostClock hostClock; // the game's clock behind the PC's (options.hostTimeClock)
    std::chrono::steady_clock::time_point lastFrameEnd{};
    constexpr double kField = 294912000.0 / 60.0;  // the EE's cycles in a 60th of a second
    double livedByPc = 0.0, livedByGame = 0.0; // 60ths of a second since hostClock was told
    host.onFrame = [&](uint64_t f, const R5900Context *ctx)
    {
        if (static bool rateSet = false; !rateSet) // a save state keeps the field rate it was made with: this run's
        {
            if (fps60)
                d.kernel().fieldRate(60000, 1001);
            else if (d.kernel().field() && d.kernel().field() < 5400000u) // PAL's 5,898,240 cycles
                d.kernel().fieldRate(50, 1); // a state made at 60 brought NTSC's: the game at 60 frames a second
            rateSet = true;
        }
        const uint64_t now = d.now();
        if (!capFromEnvironment && lastFrameCycles && now >= lastFrameCycles)
        {
            // the fields at the kernel's own rate: 60 a second in play at 60, but PAL's 50 while a movie plays (a
            // fixed 60 ran the movies a fifth fast in the window, and a fifth of their sound was cut to keep up)
            const uint64_t field = d.kernel().field() ? d.kernel().field() : options.framePeriodCycles;
            // (none for a frame that was ready late, ended with the one after it: in fights it was held a field all the
            // same, and the game ran slow by as much, issue #62)
            const double cycles = std::min(double(now - lastFrameCycles) / double(field), 10.0), spanned = std::floor(cycles + 0.5);
            // Fields charged for time the PC has already spent are not waited for again.
            const uint64_t charged = shino::chargedCycles();
            const double paid = double(charged - std::exchange(lastCharged, charged)) / double(field);
            const double held = std::max(0.05, spanned - paid);
            pacer.setCap(static_cast<uint32_t>(294912000.0 / (held * double(field)) + 0.5));
            if (options.hostTimeClock)
            {
                // This frame's time on the PC (with the wait for the one before) against its fields'. A quarter of a
                // second and more (a pause, a load) is not made up.
                const auto ended = std::chrono::steady_clock::now();
                const double seconds = std::chrono::duration<double>(ended - lastFrameEnd).count();
                if (lastFrameEnd != std::chrono::steady_clock::time_point{} && seconds < 0.25 && !shino::moviePlaying())
                {
                    livedByPc += seconds * 60.0;
                    livedByGame += (cycles - paid) * double(field) / kField;
                    if (!shino::owing()) // (else with the next frame's)
                        shino::owe(static_cast<uint64_t>(hostClock.frame(std::exchange(livedByPc, 0.0), std::exchange(livedByGame, 0.0)) * kField));
                }
                if (static const bool trace = std::getenv("SHINO_TRACE_PACE") != nullptr; trace)
                    std::printf("[shino:pace] %.2f ms, %.0f fields, held %.2f, behind %.2f, owed %d\n", seconds * 1000.0, spanned, held,
                                hostClock.lag(), int(shino::owing()));
                lastFrameEnd = ended;
            }
        }
        lastFrameCycles = now;
        // The memory card's dates (the date a file made or written gets: the Mission Editor's "Save Date"): the engine's
        // fixed one unless the host's clock is the console's (above); then the host's, in Japan time as a PS2 keeps it:
        // the game takes 9 hours off for a console set to GMT (no time zone is offered it), so the local time plus 9
        // hours shows the player's own time.
        if (host.libraries().cd.hostClock)
        {
            const std::time_t now = std::time(nullptr);
            std::tm utc = *std::gmtime(&now);
            utc.tm_isdst = -1;
            const std::time_t t = now + (now - std::mktime(&utc)) + 9 * 3600; // local time, read as UTC, + 9 h
            if (const std::tm *g = std::gmtime(&t))
                host.libraries().mc.date = {static_cast<uint8_t>(g->tm_sec), static_cast<uint8_t>(g->tm_min),
                                            static_cast<uint8_t>(g->tm_hour), static_cast<uint8_t>(g->tm_mday),
                                            static_cast<uint8_t>(g->tm_mon + 1), static_cast<uint16_t>(g->tm_year + 1900)};
        }
        // SHINO_DUMP_RAM_AT=<frame>,<frame>...: the EE's RAM at each of those frames' end, as build/ram_<frame>.bin (the
        // memory searches that found the cheats' fields, docs/RECOMP_NOTES.md).
        if (static const char *at = std::getenv("SHINO_DUMP_RAM_AT"); at)
            for (const char *p = at; *p;)
            {
                char *next = nullptr;
                const uint64_t want = std::strtoull(p, &next, 10);
                if (want == f)
                {
                    const std::string name = "build/ram_" + std::to_string(f) + ".bin";
                    if (FILE *file = std::fopen(name.c_str(), "wb"))
                    {
                        std::fwrite(d.runtime().memory.ram(), 1, 0x2000000u, file);
                        std::fclose(file);
                    }
                }
                if (!next || next == p)
                    break;
                p = *next ? next + 1 : next;
            }
        // SHINO_TRACE_CHARACTERS=<every>: every character of the table at gp-0x6d38 (0x625a38: 16-byte entries from +0x20,
        // the object at +4), its first 4 KB, every n frames into build/characters_trace.bin (frame, count, then each
        // object's address and bytes): the search for the guards' fields.
        if (static const char *every = std::getenv("SHINO_TRACE_CHARACTERS"); every && f % std::max(1ull, std::strtoull(every, nullptr, 10)) == 0)
        {
            static FILE *trace = std::fopen("build/characters_trace.bin", "wb");
            const uint8_t *ram = d.runtime().memory.ram();
            uint32_t table;
            std::memcpy(&table, ram + 0x625a38u, 4);
            if (trace && table >= 0x100000u && table < 0x1F00000u)
            {
                uint32_t objects[64];
                uint32_t count = 0;
                for (uint32_t i = 0; i < 64; ++i)
                {
                    uint32_t object, self;
                    std::memcpy(&object, ram + table + 0x20 + 16 * i + 4, 4);
                    if (object < 0x100000u || object >= 0x1FFF000u)
                        continue;
                    std::memcpy(&self, ram + object, 4);
                    if (self == object)
                        objects[count++] = object;
                }
                const uint64_t frame = f;
                std::fwrite(&frame, 8, 1, trace);
                std::fwrite(&count, 4, 1, trace);
                for (uint32_t i = 0; i < count; ++i)
                {
                    std::fwrite(&objects[i], 4, 1, trace);
                    std::fwrite(ram + objects[i], 1, 0x1000u, trace);
                }
                std::fflush(trace);
            }
        }
        shino::camera::frame(d.runtime().memory.ram());
        // SHINO_TRACE_TIME=1: each frame, the game's clock (its frame timer's vblank count, +0x1c of the struct at
        // gp-0x6cec, and its step +8 in seconds) and the ninja's position (+0x40): play compared by game time, at 25 and
        // at 60 frames a second.
        if (static const bool timeTrace = std::getenv("SHINO_TRACE_TIME") != nullptr; timeTrace)
        {
            const uint8_t *ram = d.runtime().memory.ram();
            auto r32 = [&](uint32_t a) {
                uint32_t x;
                std::memcpy(&x, ram + (a & 0x1FFFFFCu), 4);
                return x;
            };
            auto rf = [&](uint32_t a) { return std::bit_cast<float>(r32(a)); };
            const uint32_t timer = r32(0x0062C770u - 0x6CECu), player = r32(0x625d64u);
            if (timer >= 0x100000u && timer < 0x1FFFF00u)
                std::printf("[shino:time] frame %llu clock %u step %.4f player %.2f %.2f %.2f motion %u%c", (unsigned long long)f,
                            r32(timer + 0x1c), rf(timer + 8), player ? rf(player + 0x40) : 0.0f, player ? rf(player + 0x44) : 0.0f,
                            player ? rf(player + 0x48) : 0.0f, r32(0x6711b4u), 10);
            // (the main camera, gp-0x6d44: the way it looks, its matrix's third row, its eye, and where it is:
            // camera::Scene, 0 a mission, 1 the Hideout, 2 a cutscene)
            if (const uint32_t main = r32(0x625a2cu); main >= 0x100000u && main < 0x1FFFF00u)
                std::printf("[shino:view] frame %llu looks %.5f %.5f %.5f eye %.3f %.3f %.3f scene %d%c", (unsigned long long)f, rf(main + 0x20), rf(main + 0x24),
                            rf(main + 0x28), rf(main + 0x30), rf(main + 0x34), rf(main + 0x38), int(shino::camera::scene(ram)), 10);
        }
        // SHINO_TRACE_PLAYER=<every>[:<address>]: the player's object (or the one at that address) (the pointer at gp-0x6a0c, 0x625d64), its first 8 KB, every n
        // frames into build/player_trace.bin (frame, then the bytes): the search for its fields.
        if (static const char *every = std::getenv("SHINO_TRACE_PLAYER"); every && f % std::max(1ull, std::strtoull(every, nullptr, 10)) == 0)
        {
            static FILE *trace = std::fopen("build/player_trace.bin", "wb");
            const uint8_t *ram = d.runtime().memory.ram();
            uint32_t object;
            std::memcpy(&object, ram + 0x625d64u, 4);
            if (const char *colon = std::strchr(every, ':')) // <every>:<address>: that object instead (a guard's)
                object = static_cast<uint32_t>(std::strtoul(colon + 1, nullptr, 16));
            if (trace && object)
            {
                const uint64_t frame = f;
                std::fwrite(&frame, 8, 1, trace);
                std::fwrite(ram + (object & 0x1FFFFFFu), 1, 0x2000u, trace);
                std::fflush(trace);
            }
        }
        // SHINO_POKE=<frame>:<address>:<x>,<y>,<z>[;...]: three floats written at a frame's end (the search for the
        // player's position: does writing there move him).
        if (static const char *poke = std::getenv("SHINO_POKE"); poke)
            for (const char *p = poke; p && *p;)
            {
                char *e = nullptr;
                const uint64_t at = std::strtoull(p, &e, 10);
                const uint32_t address = static_cast<uint32_t>(std::strtoul(e + 1, &e, 16));
                float v[3] = {};
                for (int k = 0; k < 3 && e && *e; ++k)
                    v[k] = std::strtof(e + 1, &e);
                if (at == f)
                {
                    std::memcpy(d.runtime().memory.ram() + (address & 0x1FFFFFFu), v, sizeof(v));
                    std::printf("[shino:poke] frame %llu: %g %g %g at %x\n", (unsigned long long)f, v[0], v[1], v[2], address);
                }
                p = e ? std::strchr(e, ';') : nullptr;
                if (p)
                    ++p;
            }
        // SHINO_TELEPORT_AT=<frame>:<x>,<y>,<z>[;...]: teleports at those frames (play tests: a place to look at);
        // <frame>:goal, <frame>:item, <frame>:enemy teleport to those places of the mission, <frame>:char<n> behind the
        // character table's entry n, <frame>:done marks the mission completed, <frame>:walk<x>,<z>[,<step>] queues a
        // walk to (x, z), step units a frame (shino_cheats.h).
        if (static const char *e = std::getenv("SHINO_TELEPORT_AT"); e)
            for (const char *p = e; p && *p;)
            {
                unsigned long long at;
                float v[3];
                char word[8] = {};
                if (std::sscanf(p, "%llu:%f,%f,%f", &at, &v[0], &v[1], &v[2]) == 4 && at == f)
                    shino::cheats::teleportTo(v[0], v[1], v[2]);
                else if (float w[4]; std::sscanf(p, "%llu:fly%f,%f,%f,%f", &at, &w[0], &w[1], &w[2], &w[3]) >= 4 && at == f)
                    shino::cheats::flyTo(w[0], w[1], w[2], std::sscanf(p, "%llu:fly%f,%f,%f,%f", &at, &w[0], &w[1], &w[2], &w[3]) == 5 ? w[3] : 0.2f);
                else if (int n = std::sscanf(p, "%llu:walk%f,%f,%f", &at, &v[0], &v[1], &v[2]); n >= 3 && at == f)
                    shino::cheats::walkTo(v[0], v[1], n == 4 ? v[2] : 0.2f);
                else if (int index; std::sscanf(p, "%llu:char%d", &at, &index) == 2 && at == f)
                    shino::cheats::teleportToCharacter(index);
                else if (std::sscanf(p, "%llu:%5[a-z]", &at, word) == 2 && at == f)
                {
                    if (std::strcmp(word, "goal") == 0)
                        shino::cheats::teleportToGoal();
                    else if (std::strcmp(word, "item") == 0)
                        shino::cheats::teleportToItem();
                    else if (std::strcmp(word, "enemy") == 0)
                        shino::cheats::teleportToEnemy();
                    else if (std::strcmp(word, "done") == 0)
                        shino::cheats::completeMission();
                }
                p = std::strchr(p, ';');
                if (p)
                    ++p;
            }
        // SHINO_POKE_AT=<frame>:<hex address>=<float>[,<float>...][;...]: floats written there at that frame (tests:
        // an object moved by hand), repeated every frame up to <frame>+<n> with <frame>+<n>:... (one entry a frame)
        if (static const char *e = std::getenv("SHINO_POKE_AT"); e)
            for (const char *p = e; p && *p;)
            {
                unsigned long long at;
                unsigned address;
                int used = 0;
                if (std::sscanf(p, "%llu:%x=%n", &at, &address, &used) == 2 && used > 0 && at == f && address < 0x2000000u)
                {
                    const char *q = p + used;
                    uint8_t *ram = d.runtime().memory.ram();
                    for (uint32_t k = 0; q && *q && *q != ';' && address + 4 * k + 4 <= 0x2000000u; ++k)
                    {
                        const float v = std::strtof(q, nullptr);
                        std::memcpy(ram + address + 4 * k, &v, 4);
                        q = std::strpbrk(q, ",;");
                        if (!q || *q == ';')
                            break;
                        ++q;
                    }
                }
                p = std::strchr(p, ';');
                if (p)
                    ++p;
            }
        shino::cheats::setFrame(f);
        shino::native3d::setFrame(static_cast<uint32_t>(f));
        // SHINO_TRACE_CLAMP=<n>: the frames whose skinning took the clamped path for n vertices or more.
        if (static const long clampTrace = std::getenv("SHINO_TRACE_CLAMP") ? std::atol(std::getenv("SHINO_TRACE_CLAMP")) : 0; clampTrace > 0)
        {
            static uint64_t last = 0;
            const uint64_t now = shino::native3d::clampedVertices();
            if (now - last >= static_cast<uint64_t>(clampTrace))
                std::printf("[shino:clamp] frame %u: %llu vertices\n", static_cast<unsigned>(f), static_cast<unsigned long long>(now - last));
            last = now;
        }
        shino::cheats::apply(d.runtime().memory.ram()); // the frame boundary: the game thread
        pacer.frameEnd();
        shino::traceSound(f);
        if (f % 60 == 0)
            std::printf("[shino] frame=%llu pc=%x cycles=%llu\n", (unsigned long long)f, ctx->pc,
                        (unsigned long long)d.now());
    };
    bozo::audio::WavWriter recording;
    if (!wav.empty() && !recording.open(wav))
    {
        std::fprintf(stderr, "cannot open WAV %s\n", wav.c_str());
        return 2;
    }
#ifdef SHINO_WITH_WINDOW
    bozo::app::DevicePad devices;
    bozo::app::AudioDevice audio;
    if (window && options.padScript.empty())
        host.libraries().pad.input = &devices;
#endif
    DangerAssist dangerAssist(host.libraries().pad.input);
    if (const char *e = std::getenv("SHINO_ANSWER_DANGER"); e && *e == '1')
        host.libraries().pad.input = &dangerAssist;
    host.onAudio = [&](uint64_t, const int16_t *pcm, size_t count)
    {
        if (recording.isOpen())
            recording.write(pcm, count);
#ifdef SHINO_WITH_WINDOW
        if (window && !mute)
            audio.push(pcm, count);
#endif
    };
    shino::models::useDisc(options.iso); // (the ring of characters reads its own)
    auto run = [&]()
    {
#ifdef SHINO_WITH_WINDOW
        if (window && !mute)
            audio.open();
#endif
        uint64_t frames = 0;
        try
        {
            frames = host.run();
        }
        catch (const std::exception &e)
        {
            std::fprintf(stderr, "[shino] native failure: %s\n", e.what());
            return 1;
        }
        if (!dumpRam.empty())
            if (FILE *f = std::fopen(dumpRam.c_str(), "wb"))
            {
                std::fwrite(d.runtime().memory.ram(), 1, 0x2000000u, f);
                std::fclose(f);
            }
        std::printf("[shino] frames=%llu end=%s\n", (unsigned long long)frames, host.endReason().c_str());
        const auto &stats = host.stats();
        std::printf("[shino] compatibility: %llu register accesses, %llu unknown; %llu native VU0 calls\n",
                    (unsigned long long)stats.ioAccesses, (unsigned long long)stats.ioUnknown,
                    (unsigned long long)stats.vu0Calls);
        std::printf("[shino] calls: %llu kernel, %llu library, %llu port overrides\n",
                    (unsigned long long)stats.kernelCalls, (unsigned long long)stats.libraryCalls,
                    (unsigned long long)stats.overrideCalls);
        for (const auto &[name, count] : stats.unanswered)
            std::printf("[shino:unanswered] %10llu %s\n", (unsigned long long)count, name.c_str());
        shino::reportRender();
        if (std::getenv("SHINO_CALL_STATS"))
        {
            std::vector<std::pair<uint64_t, std::string>> byName;
            for (const auto &[name, count] : stats.libraryByName)
                byName.emplace_back(count, name);
            std::sort(byName.rbegin(), byName.rend());
            for (const auto &[count, name] : byName)
                std::printf("[shino:lib] %10llu %s\n", (unsigned long long)count, name.c_str());
        }
        for (const auto &[site, counts] : stats.ioSites)
            std::printf("[shino:io] pc=%08x address=%08x reads=%llu writes=%llu %s\n", site.first, site.second,
                        (unsigned long long)counts[0], (unsigned long long)counts[1],
                        host.functionAt(site.first).c_str());
        return host.endReason().rfind("FAULT:", 0) == 0 ? 1 : 0;
    };
    int result;
#ifdef SHINO_WITH_WINDOW
    if (window)
    {
        bozo::app::Game game;
        game.run = run;
        game.stop = [&] { host.requestStop(); };
        game.framesEnded = [&] { return host.framesEnded(); };
        game.saveState = [&](int slot) { host.requestSave(bozo::app::stateSlotPath(slot)); };
        game.loadState = [&](int slot) { host.requestLoad(bozo::app::stateSlotPath(slot)); };
        // The Memory cards tab (F2): saves imported from a PS2 card file (.ps2, PCSX2's) and exported to one (issue #32).
        game.memoryCards = options.cardDir;
        host.onStateMessage = [](bool, const std::string &message) { bozo::app::notify(message); };
        shino::cheats::registerMenu(); // the Cheats tab (F2)
        // The Camera tab (F2) and page; a hidden run leaves the player's options alone, as his video.ini
        if (!windowOptions.hidden && !bozo::app::userDirectory().empty())
        {
            shino::camera::useFile(bozo::app::userDirectory() / "camera.ini");
            shino::play_as::useFile(bozo::app::userDirectory() / "play_as.ini"); // the Cheats tab's "Play as"
            shino::garden::useFile(bozo::app::userDirectory() / "garden.ini");   // and its "Garden invasions" and "Items lost"
        }
        shino::camera::registerMenu();
        // The pause menu's Video page edits the same settings as the Video tab (posted to the window's thread, saved).
        shino::menu::setVideoAccess(&bozo::app::video::shared, &bozo::app::video::post);
        shino::menu::setHudShapeAccess({&bozo::app::video::hudShapes, &bozo::app::video::hudShape, &bozo::app::video::setHudShape,
                                        &bozo::app::video::hudShapeName});
        // Widescreen (the Video tab's, PS2X_WIDESCREEN): the views widened and the picture shown 16:9 (shino_gs_state.cpp)
        shino::gs::widescreenWanted = [] { return bozo::app::video::widescreenAspect(bozo::app::video::shared().applied); };
        shino::gs::widescreenHudWanted = [] {
            const auto settings = bozo::app::video::shared().applied;
            return bozo::app::video::hudShapeAspect(bozo::app::video::hudShape(settings));
        };
        shino::gs::widescreenShown = [](float aspect) { bozo::app::setPictureAspect(aspect); };
        result = bozo::app::runWindow(windowOptions, game, &devices);
    }
    else
#endif
        result = run();
    shino::ring::end();
    recording.close();
    return result;
}
