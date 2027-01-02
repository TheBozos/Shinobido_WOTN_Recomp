// The garden's invasions: whether enemies break into the Hideout's garden between missions ("I feel the presence of enemies
// in my garden..."), chosen in the window's Cheats tab or the Cheats page of the pause menu. SHINO_GARDEN_INVASIONS=0: none.
//
// Who is there is a byte of the campaign's state (the mission object's +4, its +0x74, then +0x2df5): 0 no one, 1 to 3 a
// lord's men, 0xb to 0xd a rival clan's, 0xe barbarians. The end of each day (0x32f5f0) decides it: one of its counters (a
// lord's +0x70, a clan's +4, the barbarians' at the campaign record's +0x40) at 71 or more sends them, and goes back to 0.
// The story's own flags (category 0xb, 0x20 and 0x98) make it 0. While it is set the Hideout says so (0x24e820), Mission
// Scroll stays shut (0x24ed34) and 0x3059a0 makes the mission of it (type 6, "deffence"), whose end (0x31bc90) clears it.
//
// With the invasions off the port answers 0 where the byte is read (0x2f8b60) and stores 0 where it is written (0x2f8b70).
// The counters go back to 0 as when the enemies come, so switching them on again brings none early.
#pragma once

#include <cstdint>
#include <filesystem>

namespace shino::garden
{
    bool invasions();          // any thread; true: as in the game
    void setInvasions(bool on); // any thread, saved
    // The player's file (garden.ini), read now and written by each change.
    void useFile(const std::filesystem::path &file);

    // ---- The game's thread ----
    // Who is in the garden, as the game is told: `announced` is its own (0: no one).
    uint8_t intruders(uint8_t announced);
}
