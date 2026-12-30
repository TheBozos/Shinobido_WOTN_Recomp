// Playing as another character (shino_play_as.h).
#include "shino_play_as.h"

#include "bozo/state.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <string>
#include <system_error>

namespace shino::play_as
{
    namespace
    {
        constexpr uint32_t kManager = 0x625a38, kRecords = 0x625a3c, kRecordCount = 0x625a40; // gp-0x6d38, -0x6d34, -0x6d30
        constexpr uint32_t kKinuPlays = 0x629ffc; // the save's: Kinu in Goh's place (the title's choice)
        constexpr uint32_t kRecordBytes = 252, kTwoRows = 2 * 518;
        constexpr uint32_t kRam = 0x2000000;

        // Made to be played: with their own moves they are the player's character altogether (the title offers Kinu, a
        // mission the bear, 1; in the list he is 320, the wild one).
        bool altogether(const Choice &c) { return c.theirMoves && (c.character == 1 || c.character == 2); }

        constexpr Character kCharacters[] = {
            {-1, "The game's own"},
            {2, "Kinu"},
            {4, "Zaji"},
            {7, "Ageha"},
            {8, "Usuba"},
            {12, "Uzumushi"},
            {13, "Hebitonbo"},
            {15, "Kabuto"},
            {18, "Gamuran"},
            {264, "Kenobi Ninja"},
            {275, "Mosu Ninja"},
            {286, "Taraba Ninja"},
            {19, "Nobuteru Ichijo"},
            {336, "Nobuteru Ichijo 2"},
            {21, "Kagetora Akame"},
            {23, "Sadame"},
            {24, "Sadame 2"},
            {367, "Ichijo Warrior"},
            {97, "Ichijo Samurai General"},
            {368, "Akame Warrior"},
            {172, "Akame Samurai General"},
            {369, "Sadame Warrior"},
            {247, "Sadame Samurai General"},
            {251, "Yojimbo"},
            {256, "Barbarian"},
            {260, "Barbarian Chieftain"},
            {297, "Merchant 1"},
            {301, "Merchant 2"},
            {305, "Merchant 3"},
            {309, "Girl 1"},
            {313, "Girl 2"},
            {317, "Princess"},
            {320, "Bear"},
        };

        // SHINO_PLAY_AS=<number>[:moves]
        Choice fromEnvironment()
        {
            Choice c;
            if (const char *e = std::getenv("SHINO_PLAY_AS"); e && *e)
            {
                c.character = std::atoi(e);
                c.theirMoves = std::strstr(e, ":moves") != nullptr;
            }
            return c;
        }
        // Both in one word: (character + 1) * 2 + theirMoves.
        uint32_t pack(const Choice &c)
        {
            return (c.character > 0 && c.character < 380 ? uint32_t(c.character) + 1u : 0u) * 2u + (c.theirMoves ? 1u : 0u);
        }
        Choice unpack(uint32_t v) { return {int(v / 2u) - 1, (v & 1u) != 0}; }

        std::atomic<uint32_t> g_choice{pack(fromEnvironment())};
        std::mutex g_lock; // the file
        std::filesystem::path g_file;

        void write(const Choice &c)
        {
            // Beside it first: a full disk or a crash leaves the old file.
            std::filesystem::path beside = g_file;
            beside += ".new";
            {
                std::ofstream f(beside, std::ios::trunc);
                f << "# Who the ninja is in missions (F2, Cheats)\n"
                     "# character: a number of the game's character table, -1 the game's own; "
                  << kCharacters[indexOf(c.character)].name
                  << "\n# moves: own (Goh's: only the other's looks) or theirs\n"
                     "character = "
                  << c.character << "\nmoves = " << (c.theirMoves ? "theirs" : "own") << "\n";
                f.flush();
                if (!f)
                {
                    std::fprintf(stderr, "[shino:play-as] the choice could not be saved\n");
                    return;
                }
            }
            std::error_code error;
            std::filesystem::rename(beside, g_file, error);
            if (error)
                std::fprintf(stderr, "[shino:play-as] the choice could not be saved: %s\n", error.message().c_str());
        }

        // The motions of a character's actions (chara/act2mtn.bin): rows of 518 numbers, the first 518 itself, then one an
        // action (-1: none), two rows a character. The player's are replaced in memory for the mission.
        using Rows = std::array<int16_t, kTwoRows>;
        struct Mission
        {
            uint32_t packed = pack(fromEnvironment());
            uint32_t replaced = 0; // the first of the player's rows, when they were replaced
            Rows own{}, put{};     // what they held, and hold
        } g;

        uint32_t word(const uint8_t *rdram, uint32_t a)
        {
            uint32_t v = 0;
            if (a <= kRam - 4)
                std::memcpy(&v, rdram + a, 4);
            return v;
        }
        // Where a character's two rows are, or 0.
        uint32_t rowsOf(const uint8_t *rdram, uint32_t character)
        {
            const uint32_t records = word(rdram, kRecords), manager = word(rdram, kManager);
            const uint32_t table = manager ? word(rdram, (manager + 0x830u) & (kRam - 1)) : 0;
            // (bit 0 of either pointer: still being read)
            if (!records || (records & 1u) || !table || (table & 1u) || character >= word(rdram, kRecordCount))
                return 0;
            const uint32_t record = (records & (kRam - 1)) + character * kRecordBytes;
            int16_t row = -1;
            if (record <= kRam - 4)
                std::memcpy(&row, rdram + record + 2, 2);
            if (row <= 0)
                return 0;
            const uint32_t at = (table & (kRam - 1)) + uint32_t(row) * 518u * 2u;
            if (at > kRam - sizeof(Rows))
                return 0;
            Rows rows;
            std::memcpy(rows.data(), rdram + at, sizeof(rows));
            return rows[0] == 518 && rows[518] == 518 ? at : 0;
        }
    }

    Choice choice() { return unpack(g_choice.load(std::memory_order_relaxed)); }
    void choose(const Choice &c)
    {
        const std::lock_guard lock(g_lock);
        g_choice.store(pack(c), std::memory_order_relaxed);
        if (!g_file.empty())
            write(choice());
    }
    std::span<const Character> characters() { return kCharacters; }
    int indexOf(int number)
    {
        for (size_t i = 0; i < std::size(kCharacters); ++i)
            if (kCharacters[i].number == number)
                return int(i);
        return 0;
    }
    void useFile(const std::filesystem::path &file)
    {
        const std::lock_guard lock(g_lock);
        g_file = file;
        Choice c = choice();
        std::ifstream f(file);
        for (std::string line; std::getline(f, line);)
        {
            line.erase(std::remove_if(line.begin(), line.end(), [](char ch) { return ch == ' ' || ch == '\t' || ch == '\r'; }), line.end());
            if (line.starts_with("character="))
            {
                // Only the list's: another number may be no person at all (an oxcart), or stop the game.
                c.character = std::atoi(line.c_str() + 10);
                c.character = kCharacters[indexOf(c.character)].number;
            }
            else if (line.starts_with("moves="))
                c.theirMoves = line == "moves=theirs";
        }
        g_choice.store(pack(c), std::memory_order_relaxed);
    }

    void missionLoads(uint8_t *rdram)
    {
        g.packed = pack(choice());
        // The mission before's put back, unless the table was read again since.
        if (g.replaced && std::memcmp(rdram + g.replaced, g.put.data(), sizeof(Rows)) == 0)
            std::memcpy(rdram + g.replaced, g.own.data(), sizeof(Rows));
        g.replaced = 0;
        const Choice c = unpack(g.packed);
        if (c.character <= 0 || !c.theirMoves || altogether(c))
            return;
        int16_t kinu;
        std::memcpy(&kinu, rdram + kKinuPlays, 2);
        const uint32_t player = rowsOf(rdram, kinu ? 2u : 0u), other = rowsOf(rdram, uint32_t(c.character));
        if (!player || !other)
            return;
        Rows theirs;
        std::memcpy(g.own.data(), rdram + player, sizeof(Rows));
        std::memcpy(theirs.data(), rdram + other, sizeof(Rows));
        g.put = g.own;
        for (size_t i = 1; i < 518; ++i)
            if (theirs[i] >= 0 || theirs[518 + i] >= 0)
            {
                g.put[i] = theirs[i];
                g.put[518 + i] = theirs[518 + i];
            }
        std::memcpy(rdram + player, g.put.data(), sizeof(Rows));
        g.replaced = player;
    }
    bool chosen() { return unpack(g.packed).character > 0; }
    uint32_t character()
    {
        const Choice c = unpack(g.packed);
        return altogether(c) ? uint32_t(c.character) : 0u;
    }
    int32_t looks(int32_t own)
    {
        const Choice c = unpack(g.packed);
        return c.character > 0 && !altogether(c) ? c.character : own;
    }

    void forget() { g = {}, g.packed = 0; }
    void serialize(bozo::state::Archive &a)
    {
        a.begin("playas");
        a.raw(&g.packed, 4);
        a.raw(&g.replaced, 4);
        a.raw(g.own.data(), sizeof(Rows));
        a.raw(g.put.data(), sizeof(Rows));
        a.end();
        if (a.loading() && g.replaced > kRam - sizeof(Rows)) // (a crafted file)
            g.replaced = 0;
    }
}
