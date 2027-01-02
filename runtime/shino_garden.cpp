// The garden's invasions (shino_garden.h).
#include "shino_garden.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <string>
#include <system_error>

namespace shino::garden
{
    namespace
    {
        // SHINO_GARDEN_INVASIONS=0: none
        bool fromEnvironment()
        {
            const char *e = std::getenv("SHINO_GARDEN_INVASIONS");
            return !e || std::strcmp(e, "0") != 0;
        }

        std::atomic<bool> g_invasions{fromEnvironment()};
        std::mutex g_lock; // the file
        std::filesystem::path g_file;

        void write(bool on)
        {
            // Beside it first: a full disk or a crash leaves the old file.
            std::filesystem::path beside = g_file;
            beside += ".new";
            {
                std::ofstream f(beside, std::ios::trunc);
                f << "# The Hideout's garden (F2, Cheats)\n"
                     "# invasions: on (enemies break into it, as in the game) or off\n"
                     "invasions = "
                  << (on ? "on" : "off") << "\n";
                f.flush();
                if (!f)
                {
                    std::fprintf(stderr, "[shino:garden] the choice could not be saved\n");
                    return;
                }
            }
            std::error_code error;
            std::filesystem::rename(beside, g_file, error);
            if (error)
                std::fprintf(stderr, "[shino:garden] the choice could not be saved: %s\n", error.message().c_str());
        }
    }

    bool invasions() { return g_invasions.load(std::memory_order_relaxed); }
    void setInvasions(bool on)
    {
        const std::lock_guard lock(g_lock);
        g_invasions.store(on, std::memory_order_relaxed);
        if (!g_file.empty())
            write(on);
    }
    void useFile(const std::filesystem::path &file)
    {
        const std::lock_guard lock(g_lock);
        g_file = file;
        std::ifstream f(file);
        for (std::string line; std::getline(f, line);)
        {
            line.erase(std::remove_if(line.begin(), line.end(), [](char ch) { return ch == ' ' || ch == '\t' || ch == '\r'; }), line.end());
            if (line == "invasions=on" || line == "invasions=off")
                g_invasions.store(line == "invasions=on", std::memory_order_relaxed);
        }
    }

    uint8_t intruders(uint8_t announced) { return invasions() ? announced : uint8_t(0); }
}
