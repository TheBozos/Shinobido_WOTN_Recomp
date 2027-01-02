// Who breaks into the Hideout's garden between missions, and what makes the player lose items: two choices in the window's
// Cheats tab and on the Cheats page of the pause menu, kept in garden.ini.
//
// Who is in the garden is a byte of the campaign's state (the mission object's +4, its +0x74, then +0x2df5): 0 no one, 1 to
// 3 a lord's men, 0xb to 0xd a rival clan's, 0xe barbarians. The end of each day (0x32f5f0) decides it: one of its counters
// (a lord's +0x70, a clan's +4, the barbarians' at the campaign record's +0x40) at 71 or more sends them, and goes back to
// 0. The story's own flags (category 0xb, 0x20 and 0x98) make it 0. While it is set the Hideout says so (0x24e820), Mission
// Scroll stays shut (0x24ed34) and 0x3059a0 makes the mission of it (type 6, "deffence"), whose end (0x31bc90) clears it.
// The port answers 0 for those who are kept away where the byte is read (0x2f8b60) and written (0x2f8b70). The counters go
// back to 0 as when they come, so letting them in again brings none early.
//
// The game takes items in two places:
// - the garden: each barbarian who fled or is left at the end of that mission takes one from the shelf (0x283230, a1 how
//   many; "You lost some items."). The lords' men and the clans take half of the money instead: not changed here.
// - a mission failed: a share of what the ninja carries (0x283720), by the difficulty: nothing on Easy, a third on Normal,
//   two thirds on Hard and Crazy Ninja, all of it on Very Hard.
// Without one of them the port makes that number 0.
#pragma once

#include <cstdint>
#include <filesystem>

namespace shino::garden
{
    enum class Invasions
    {
        All, // as in the game
        NoBarbarians,
        None
    };
    enum class ItemsLost
    {
        GardenAndMissions, // as in the game
        Garden,
        Missions,
        None
    };
    constexpr int kInvasions = 3, kItemsLost = 4;
    extern const char *const kInvasionNames[kInvasions];  // as the menus show them
    extern const char *const kItemsLostNames[kItemsLost];

    // Any thread; each change is saved.
    Invasions invasions();
    void setInvasions(Invasions who);
    ItemsLost itemsLost();
    void setItemsLost(ItemsLost where);
    // The player's file (garden.ini), read now and written by each change. SHINO_GARDEN_INVASIONS and SHINO_ITEMS_LOST take
    // the file's words, for a run without one.
    void useFile(const std::filesystem::path &file);

    // ---- The game's thread ----
    uint8_t intruders(uint8_t announced);  // who is in the garden, as the game is told (0: no one)
    uint32_t itemsStolen(uint32_t count);  // how many items the barbarians take
    float carriedLost(float percent);      // the share of what he carries that a failed mission takes
}
