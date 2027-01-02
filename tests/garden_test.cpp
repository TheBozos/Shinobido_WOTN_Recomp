// The garden's invasions and the items lost (runtime/shino_garden.*): the defaults, each choice, the file and the
// environment. Needs no game file.
//   g++ -std=c++20 -I runtime tests/garden_test.cpp runtime/shino_garden.cpp -o garden_test
//   ./garden_test <folder>
//   SHINO_GARDEN_INVASIONS=no-barbarians SHINO_ITEMS_LOST=missions ./garden_test <folder> environment
#include "shino_garden.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace
{
    namespace garden = shino::garden;
    using garden::Invasions;
    using garden::ItemsLost;

    int g_failed = 0;
    void check(bool ok, const char *what)
    {
        if (!ok)
        {
            std::fprintf(stderr, "garden_test: %s\n", what);
            ++g_failed;
        }
    }
    std::string read(const std::filesystem::path &file)
    {
        std::ifstream f(file);
        return {std::istreambuf_iterator<char>(f), {}};
    }
    void write(const std::filesystem::path &file, const char *text) { std::ofstream(file, std::ios::trunc) << text; }
    bool are(Invasions who, ItemsLost where) { return garden::invasions() == who && garden::itemsLost() == where; }
}

int main(int argc, char **argv)
{
    if (argc < 2)
        return 2;
    if (argc > 2)
    {
        check(are(Invasions::NoBarbarians, ItemsLost::Missions), "the environment's words are taken");
        return g_failed != 0;
    }
    const std::filesystem::path file = std::filesystem::path(argv[1]) / "garden.ini";
    std::filesystem::remove(file);

    garden::useFile(file);
    check(are(Invasions::All, ItemsLost::GardenAndMissions), "without a file, as in the game");
    check(!std::filesystem::exists(file), "reading writes no file");

    // Who comes: every value of the game's byte, so the lords' men (1 to 3) and the clans (0xb to 0xd) among them
    for (int who = 0; who < 256; ++who)
    {
        garden::setInvasions(Invasions::All);
        check(garden::intruders(uint8_t(who)) == who, "all: the game is told its own");
        garden::setInvasions(Invasions::NoBarbarians);
        check(garden::intruders(uint8_t(who)) == (who == 0xe ? 0 : who), "no barbarians: only they are kept away");
        garden::setInvasions(Invasions::None);
        check(garden::intruders(uint8_t(who)) == 0, "none: no one comes");
    }

    // What is lost, and where
    const struct
    {
        ItemsLost where;
        bool garden, missions;
        const char *saved;
    } losses[garden::kItemsLost] = {
        {ItemsLost::GardenAndMissions, true, true, "\nitems-lost = garden-and-missions\n"},
        {ItemsLost::Garden, true, false, "\nitems-lost = garden\n"},
        {ItemsLost::Missions, false, true, "\nitems-lost = missions\n"},
        {ItemsLost::None, false, false, "\nitems-lost = none\n"},
    };
    for (const auto &loss : losses)
    {
        garden::setItemsLost(loss.where);
        check(garden::itemsStolen(12) == (loss.garden ? 12u : 0u), "the barbarians' share");
        check(garden::carriedLost(100.0f) == (loss.missions ? 100.0f : 0.0f), "the failed mission's share");
        check(read(file).find(loss.saved) != std::string::npos, "the items' choice is saved");
        garden::setItemsLost(ItemsLost::GardenAndMissions);
        write(file, (std::string("# a comment") + loss.saved).c_str());
        garden::useFile(file);
        check(garden::itemsLost() == loss.where, "the items' choice is read");
    }
    const struct
    {
        Invasions who;
        const char *saved;
    } invasions[garden::kInvasions] = {
        {Invasions::All, "\ninvasions = all\n"}, {Invasions::NoBarbarians, "\ninvasions = no-barbarians\n"}, {Invasions::None, "\ninvasions = none\n"}};
    for (const auto &choice : invasions)
    {
        garden::setInvasions(choice.who);
        check(read(file).find(choice.saved) != std::string::npos, "the invasions' choice is saved");
        garden::setInvasions(Invasions::All);
        write(file, choice.saved);
        garden::useFile(file);
        check(garden::invasions() == choice.who, "the invasions' choice is read");
    }

    write(file, "invasions = no-barbarians\r\nitems-lost = garden\r\n");
    garden::useFile(file);
    check(are(Invasions::NoBarbarians, ItemsLost::Garden), "a CRLF file is read, both lines");
    write(file, "invasions = maybe\nitems-lost\n# invasions = none\n");
    garden::useFile(file);
    check(are(Invasions::NoBarbarians, ItemsLost::Garden), "another word, or none, changes nothing");

    std::filesystem::remove(file);
    return g_failed != 0;
}
