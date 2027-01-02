// The garden's invasions and the items lost (shino_garden.h).
#include "shino_garden.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>
#include <system_error>

namespace shino::garden
{
    const char *const kInvasionNames[kInvasions] = {"All", "No barbarians", "None"};
    const char *const kItemsLostNames[kItemsLost] = {"Garden and missions", "Garden only", "Missions only", "None"};

    namespace
    {
        constexpr uint8_t kBarbarians = 0xe;
        // The file's words and the environment's, by the choices' order
        constexpr std::string_view kInvasionWords[kInvasions] = {"all", "no-barbarians", "none"};
        constexpr std::string_view kItemsLostWords[kItemsLost] = {"garden-and-missions", "garden", "missions", "none"};

        template <class T, size_t N> bool choose(std::atomic<T> &choice, const std::string_view (&words)[N], std::string_view word)
        {
            const auto *const found = std::find(words, words + N, word);
            if (found == words + N)
                return false;
            choice.store(static_cast<T>(found - words), std::memory_order_relaxed);
            return true;
        }
        template <class T, size_t N> T fromEnvironment(const char *name, const std::string_view (&words)[N])
        {
            std::atomic<T> choice{T{}};
            if (const char *e = std::getenv(name); e && *e && !choose(choice, words, e))
                std::fprintf(stderr, "[shino:garden] %s: \"%s\" is not a choice\n", name, e);
            return choice.load();
        }

        std::atomic<Invasions> g_invasions{fromEnvironment<Invasions>("SHINO_GARDEN_INVASIONS", kInvasionWords)};
        std::atomic<ItemsLost> g_itemsLost{fromEnvironment<ItemsLost>("SHINO_ITEMS_LOST", kItemsLostWords)};
        std::mutex g_lock; // the file
        std::filesystem::path g_file;

        void write()
        {
            if (g_file.empty())
                return;
            // Beside it first: a full disk or a crash leaves the old file.
            std::filesystem::path beside = g_file;
            beside += ".new";
            {
                std::ofstream f(beside, std::ios::trunc);
                f << "# The Hideout's garden and the items lost (F2, Cheats)\n"
                     "# invasions: all (as in the game), no-barbarians or none\n"
                     "# items-lost: garden-and-missions (as in the game), garden, missions or none\n"
                     "invasions = "
                  << kInvasionWords[int(invasions())] << "\nitems-lost = " << kItemsLostWords[int(itemsLost())] << "\n";
                f.flush();
                if (!f)
                {
                    std::fprintf(stderr, "[shino:garden] the choices could not be saved\n");
                    return;
                }
            }
            std::error_code error;
            std::filesystem::rename(beside, g_file, error);
            if (error)
                std::fprintf(stderr, "[shino:garden] the choices could not be saved: %s\n", error.message().c_str());
        }
    }

    Invasions invasions() { return g_invasions.load(std::memory_order_relaxed); }
    ItemsLost itemsLost() { return g_itemsLost.load(std::memory_order_relaxed); }
    void setInvasions(Invasions who)
    {
        const std::lock_guard lock(g_lock);
        g_invasions.store(who, std::memory_order_relaxed);
        write();
    }
    void setItemsLost(ItemsLost where)
    {
        const std::lock_guard lock(g_lock);
        g_itemsLost.store(where, std::memory_order_relaxed);
        write();
    }
    void useFile(const std::filesystem::path &file)
    {
        const std::lock_guard lock(g_lock);
        g_file = file;
        std::ifstream f(file);
        for (std::string line; std::getline(f, line);)
        {
            line.erase(std::remove_if(line.begin(), line.end(), [](char ch) { return ch == ' ' || ch == '\t' || ch == '\r'; }), line.end());
            if (line.empty() || line[0] == '#')
                continue;
            const size_t equals = line.find('=');
            const std::string_view key = std::string_view(line).substr(0, equals);
            const std::string_view word = equals == std::string::npos ? std::string_view{} : std::string_view(line).substr(equals + 1);
            if (!(key == "invasions" && choose(g_invasions, kInvasionWords, word)) && !(key == "items-lost" && choose(g_itemsLost, kItemsLostWords, word)))
                std::fprintf(stderr, "[shino:garden] garden.ini: \"%s\" is not a choice\n", line.c_str());
        }
    }

    uint8_t intruders(uint8_t announced)
    {
        const Invasions who = invasions();
        return who == Invasions::None || (who == Invasions::NoBarbarians && announced == kBarbarians) ? uint8_t(0) : announced;
    }
    uint32_t itemsStolen(uint32_t count)
    {
        const ItemsLost where = itemsLost();
        return where == ItemsLost::GardenAndMissions || where == ItemsLost::Garden ? count : 0;
    }
    float carriedLost(float percent)
    {
        const ItemsLost where = itemsLost();
        return where == ItemsLost::GardenAndMissions || where == ItemsLost::Missions ? percent : 0.0f;
    }
}
