// The player's data folder (data_folder.h).

#include "data_folder.h"
#include "platform.h"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <vector>

namespace fs = std::filesystem;

namespace data_folder
{
    namespace
    {
        // Read once: the launcher sets the variable for the game it starts.
        const std::string &given()
        {
            static const std::string value = plat::getEnv("PS2X_USER_DIR");
            return value;
        }

        fs::path normal(const fs::path &p)
        {
            std::error_code ec;
            const fs::path absolute = fs::absolute(p, ec);
            fs::path out = (ec ? p : absolute).lexically_normal();
            if (!out.has_filename() && out.has_relative_path()) // a slash at the end
                out = out.parent_path();
            return out;
        }

        // The folder portable.txt names, "" without the file.
        std::string asked(const std::string &release)
        {
            const fs::path base = plat::path(release);
            std::ifstream in(base / "portable.txt");
            if (!in)
                return {};
            std::string folder = "user";
            for (std::string line; std::getline(in, line);)
            {
                if (line.compare(0, 3, "\xEF\xBB\xBF") == 0)
                    line.erase(0, 3);
                const size_t first = line.find_first_not_of(" \t\r\"");
                if (first == std::string::npos || line[first] == '#')
                    continue;
                folder = line.substr(first, line.find_last_not_of(" \t\r\"") - first + 1);
                break;
            }
            return plat::str(normal(base / plat::path(folder)));
        }

        bool inside(const fs::path &child, const fs::path &parent)
        {
            const fs::path relative = child.lexically_relative(parent);
            return !relative.empty() && *relative.begin() != "..";
        }
    }

    bool forced() { return !given().empty(); }

    std::string portable(const std::string &release) { return plat::str(normal(plat::path(release) / "user")); }

    bool usable(const std::string &folder, std::string &why)
    {
        const fs::path dir = plat::path(folder);
        std::error_code ec;
        fs::create_directories(dir, ec);
        if (!fs::is_directory(dir, ec))
        {
            why = "it could not be created";
            return false;
        }
        const fs::path probe = dir / ".write-test-launcher";
        const bool written = static_cast<bool>(std::ofstream(probe) << "1" << std::flush);
        fs::remove(probe, ec);
        if (!written)
            why = "nothing can be written in it";
        return written;
    }

    std::string find(const std::string &release, std::string &problem)
    {
        for (const std::string &folder : {given(), asked(release)})
        {
            std::string why;
            if (folder.empty())
                continue;
            if (usable(folder, why))
                return plat::str(normal(plat::path(folder)));
            problem += folder + ": " + why + "\n";
        }
        const std::string standard = plat::standardUserDirectory();
        std::error_code ec;
        fs::create_directories(plat::path(standard), ec);
        return standard;
    }

    bool choose(const std::string &release, const std::string &folder)
    {
        const fs::path base = normal(plat::path(release)), file = base / "portable.txt";
        std::error_code ec;
        if (folder.empty() || normal(plat::path(folder)) == normal(plat::path(plat::standardUserDirectory())))
        {
            fs::remove(file, ec);
            return !fs::exists(file, ec);
        }
        const fs::path dir = normal(plat::path(folder));
        // Inside the release: from its folder, so the whole of it can be moved.
        const std::string line = plat::str(inside(dir, base) ? dir.lexically_relative(base) : dir);
        std::ofstream out(file, std::ios::trunc);
        out << "# Shinobido's saves, settings and logs are kept in the folder named below (from this file's own folder, or a\n"
               "# full path). Without this file: in the system's folder for them.\n"
            << line << "\n";
        return static_cast<bool>(out.flush());
    }

    bool overlaps(const std::string &a, const std::string &b)
    {
        const fs::path x = normal(plat::path(a)), y = normal(plat::path(b));
        std::error_code ec;
        return x == y || inside(x, y) || inside(y, x) || fs::equivalent(x, y, ec);
    }

    namespace
    {
        // When a file, or the newest file of a folder, was written.
        fs::file_time_type written(const fs::path &p)
        {
            std::error_code ec;
            if (!fs::is_directory(p, ec))
                return fs::last_write_time(p, ec);
            fs::file_time_type newest = fs::file_time_type::min();
            for (fs::recursive_directory_iterator it(p, ec), end; !ec && it != end; it.increment(ec))
                if (std::error_code kind; it->is_regular_file(kind))
                    newest = std::max(newest, fs::last_write_time(it->path(), kind));
            return newest;
        }

        // The copies keep the time their files were written (which one is the newer, the next time).
        void keepTimes(const fs::path &from, const fs::path &to)
        {
            std::error_code ec;
            if (!fs::is_directory(from, ec))
                return fs::last_write_time(to, fs::last_write_time(from, ec), ec);
            for (fs::recursive_directory_iterator it(from, ec), end; !ec && it != end; it.increment(ec))
                if (std::error_code kind; it->is_regular_file(kind))
                    fs::last_write_time(to / it->path().lexically_relative(from), fs::last_write_time(it->path(), kind), kind);
        }

        std::string today()
        {
            const std::time_t t = std::time(nullptr);
            char text[32] = "";
            if (const std::tm *local = std::localtime(&t))
                std::strftime(text, sizeof(text), "%Y%m%d-%H%M%S", local);
            return text;
        }
    }

    bool copyNewer(const std::string &from, const std::string &to, std::atomic<size_t> &copied, const std::atomic<bool> &cancel,
                   std::string &error)
    {
        const fs::path source = plat::path(from), target = plat::path(to), aside = target / "replaced" / today();
        // One file, or one save's folder: under another name first, then in its place, what was there set aside.
        const auto copyOne = [&](const fs::path &relative)
        {
            std::error_code ec, there;
            const fs::path old = source / relative, now = target / relative;
            const bool replaces = fs::exists(now, there);
            if (replaces && written(old) <= written(now) + std::chrono::seconds(2)) // (FAT's times are 2 seconds apart)
                return true;
            fs::create_directories(now.parent_path(), ec);
            fs::path partial = now;
            partial += ".copying";
            fs::remove_all(partial, there);
            fs::copy(old, partial, fs::copy_options::recursive, ec);
            if (!ec)
            {
                keepTimes(old, partial);
                if (replaces)
                {
                    fs::create_directories((aside / relative).parent_path(), ec);
                    if (!ec)
                        fs::rename(now, aside / relative, ec);
                }
                if (!ec)
                    fs::rename(partial, now, ec);
            }
            if (ec)
            {
                error = plat::str(old) + ": " + ec.message();
                fs::remove_all(partial, there);
                return false;
            }
            ++copied;
            return true;
        };
        std::vector<fs::path> list; // first, so nothing copied is met again
        std::error_code ec;
        for (fs::recursive_directory_iterator it(source, ec), end; !ec && it != end; it.increment(ec))
        {
            const fs::path relative = it->path().lexically_relative(source);
            const std::string top = plat::str(*relative.begin());
            const bool card = top == "mc0" || top == "mc1";
            std::error_code kind;
            if (it->is_directory(kind))
            {
                if (it.depth() == 0 && (top == "logs" || top == "crashes" || top == "replaced"))
                    it.disable_recursion_pending();
                else if (card && it.depth() == 1) // a memory card's save: its files go together
                {
                    it.disable_recursion_pending();
                    list.push_back(relative);
                }
            }
            else if (it->is_regular_file(kind))
                list.push_back(relative);
        }
        if (ec)
        {
            error = from + ": " + ec.message();
            return false;
        }
        for (const fs::path &relative : list)
            if (cancel || !copyOne(relative))
                return false;
        return true;
    }

    namespace
    {
        // What the game and the launcher write in their folder, and what the player puts there for the game.
        bool known(const std::string &name)
        {
            static const char *const kNames[] = {
                "mc0", "mc1", "states", "logs", "crashes", "screenshots", "captures", "profiles", "replaced", "texture_dump",
                "texture_pack", "launcher.ini", "video.ini", "input.ini", "imgui.ini", "settings_window.ini", "camera.ini",
                "play_as.ini", "textures_without_hd.txt", "gamecontrollerdb.txt", "migrated.txt",
            };
            for (const char *const known : kNames)
                if (name == known)
                    return true;
            return false;
        }

        // Every file of an old folder that is the game's or the launcher's, and the folders they are in (the deepest last).
        void list(const fs::path &root, std::vector<fs::path> &files, std::vector<fs::path> &folders)
        {
            std::error_code ec;
            if (plat::isLink(root))
                return;
            for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec))
            {
                std::error_code kind;
                const bool folder = it->is_directory(kind);
                if (plat::isLink(it->path()) || (it.depth() == 0 && !known(plat::str(it->path().filename()))))
                {
                    if (folder)
                        it.disable_recursion_pending();
                }
                else if (folder)
                    folders.push_back(it->path());
                else if (it->is_regular_file(kind))
                    files.push_back(it->path());
            }
        }
    }

    std::string within(const std::string &picked)
    {
        const fs::path dir = plat::path(picked);
        std::error_code ec;
        bool empty = true;
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
        {
            const std::string name = plat::str(it->path().filename());
            if (name == "launcher.ini" || name == "input.ini" || name == "mc0")
                return picked;
            empty = false;
        }
        return empty ? picked : plat::str(dir / "Shinobido");
    }

    Old look(const std::string &folder, const std::string &inUse)
    {
        Old old;
        old.folder = folder;
        if (folder.empty() || overlaps(folder, inUse))
            return old;
        const fs::path root = plat::path(folder), now = plat::path(inUse);
        std::vector<fs::path> files, folders;
        list(root, files, folders);
        for (const fs::path &file : files)
        {
            std::error_code ec;
            const uint64_t size = fs::file_size(file, ec);
            ++old.files;
            old.bytes += ec ? 0 : size;
            const fs::path relative = file.lexically_relative(root);
            const std::string top = plat::str(*relative.begin());
            // (the launcher's own settings are written at each move; the panel's layout is nothing to lose)
            if (top == "logs" || top == "crashes" || top == "profiles" || top == "replaced" || top == "launcher.ini" ||
                top == "imgui.ini" || top == "settings_window.ini" || top == "migrated.txt")
                continue;
            const fs::path same = now / relative;
            if (!fs::exists(same, ec) || fs::last_write_time(file, ec) > fs::last_write_time(same, ec) + std::chrono::seconds(2))
                ++old.only;
        }
        return old;
    }

    bool removeOld(const std::string &folder, const std::string &inUse, std::atomic<size_t> &deleted, std::string &error)
    {
        if (folder.empty() || overlaps(folder, inUse))
        {
            error = folder + ": in use";
            return false;
        }
        const fs::path root = plat::path(folder);
        std::vector<fs::path> files, folders;
        list(root, files, folders);
        for (const fs::path &file : files)
        {
            std::error_code ec;
            if (fs::remove(file, ec))
                ++deleted;
            else if (ec && error.empty())
                error = plat::str(file) + ": " + ec.message();
        }
        std::error_code ec; // (a folder with something else in it stays)
        for (auto it = folders.rbegin(); it != folders.rend(); ++it)
            fs::remove(*it, ec);
        if (!plat::isLink(root))
            fs::remove(root, ec);
        return error.empty();
    }
}
