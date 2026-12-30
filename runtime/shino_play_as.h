// Playing as another of the game's characters (issue #29), chosen in the window's Cheats tab or the Cheats page of the game's
// own menus. docs/RECOMP_NOTES.md, "Playing as another character".
#pragma once

#include <cstdint>
#include <filesystem>
#include <span>

namespace bozo::state
{
    class Archive;
}

namespace shino::play_as
{
    struct Choice
    {
        int character = -1;      // the character table's number (chara/chdata.bin); -1: the game's own (Goh, or Kinu)
        bool theirMoves = false; // the other's motions where he has them; false: only his looks (the game's "Goh Model Change")
    };
    Choice choice(); // any thread
    void choose(const Choice &choice); // any thread, saved: from the next mission loaded on

    // Who can be chosen: the game's own list for its "Goh Model Change" (0x532ba0), with its names.
    struct Character
    {
        int number;
        const char *name;
    };
    std::span<const Character> characters(); // the first: -1, the game's own
    int indexOf(int number);                 // in characters(): 0 when not there
    // The player's file (play_as.ini), read now and written by each choice.
    void useFile(const std::filesystem::path &file);

    // ---- The game's thread ----
    // A mission asks for its characters: the choice made is this mission's, its motions put in place.
    void missionLoads(uint8_t *rdram);
    bool chosen(); // another character in this mission
    // The character the player is altogether (Kinu, the bear: made to be played), or 0: Goh with another's looks.
    uint32_t character();
    // Whose looks he has: `own` is the game's (the disguise worn; -1 none).
    int32_t looks(int32_t own);
    // In a save state: the mission's choice, and the motions it replaced.
    void serialize(bozo::state::Archive &a);
    void forget(); // a state without them: the game's own
}
