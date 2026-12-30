#pragma once

// Where the player's own files are kept: memory cards, save states, settings, logs, texture packs. The system's folder
// for them (plat::standardUserDirectory) unless a portable.txt stands in the release's folder: then the folder it names,
// or "user" beside it. The game reads the same file when it is started without the launcher (BozoEngine's
// bozo/app/app.h, userDirectory); started by the launcher it is told the folder.

#include <atomic>
#include <cstdint>
#include <string>

namespace data_folder
{
    // The folder in use: PS2X_USER_DIR's, portable.txt's, else the system's; the first that can be written in. problem:
    // the ones passed over and why.
    std::string find(const std::string &release, std::string &problem);
    // PS2X_USER_DIR is set: the launcher does not choose.
    bool forced();
    // The portable one: <release>/user.
    std::string portable(const std::string &release);
    // The folder to use when the player picks this one: itself when it is empty or already holds the player's files, else
    // "Shinobido" in it, so what is there and the game's own files stay apart.
    std::string within(const std::string &picked);
    // Made if needed, and a file can be written in it.
    bool usable(const std::string &folder, std::string &why);
    // portable.txt written for this folder ("" or the system's: removed). False: it could not be.
    bool choose(const std::string &release, const std::string &folder);
    // One folder inside the other, or the same.
    bool overlaps(const std::string &a, const std::string &b);
    // What `from` holds copied to `to` where `to` does not have it or has an older one (a memory card's save whole or not at
    // all). Nothing is lost: an older one goes to the folder "replaced" there, `from` is left as it is, and the logs and
    // crash reports stay. False with error set when a file could not be copied, or when it was stopped (cancel; error empty).
    bool copyNewer(const std::string &from, const std::string &to, std::atomic<size_t> &copied, const std::atomic<bool> &cancel,
                   std::string &error);

    // What a folder that is no longer in use still holds of the game's and the launcher's files (the names they write; any
    // other file in it is the player's own, and links lead elsewhere: neither is counted nor deleted).
    struct Old
    {
        std::string folder;
        size_t files = 0;
        uint64_t bytes = 0;
        size_t only = 0; // of the saves, settings and textures: newer than the folder in use's, or missing there
    };
    Old look(const std::string &folder, const std::string &inUse);
    // Those files deleted for good, then the folders this leaves empty (the folder itself too). Refused for a folder that
    // is in use, holds it or is in it. False with error set when something could not be deleted.
    bool removeOld(const std::string &folder, const std::string &inUse, std::atomic<size_t> &deleted, std::string &error);
}
