#pragma once

// Where the player's own files are kept: memory cards, save states, settings, logs, texture packs. The system's folder
// for them (plat::standardUserDirectory) unless a portable.txt stands in the release's folder: then the folder it names,
// or "user" beside it. The game reads the same file when it is started without the launcher (BozoEngine's
// bozo/app/app.h, userDirectory); started by the launcher it is told the folder.

#include <atomic>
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
}
