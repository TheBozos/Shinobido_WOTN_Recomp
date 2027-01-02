// The garden's invasions (runtime/shino_garden.*): the default, the file and the environment. Needs no game file.
//   g++ -std=c++20 -I runtime tests/garden_test.cpp runtime/shino_garden.cpp -o garden_test
//   ./garden_test <folder>      SHINO_GARDEN_INVASIONS=0 ./garden_test <folder> off
#include "shino_garden.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace
{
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
}

int main(int argc, char **argv)
{
    namespace garden = shino::garden;
    if (argc < 2)
        return 2;
    if (argc > 2) // started with SHINO_GARDEN_INVASIONS=0
    {
        check(!garden::invasions() && garden::intruders(0xe) == 0, "the environment switches them off");
        return g_failed != 0;
    }
    const std::filesystem::path file = std::filesystem::path(argv[1]) / "garden.ini";
    std::filesystem::remove(file);

    garden::useFile(file);
    check(garden::invasions(), "without a file they are on, as in the game");
    check(!std::filesystem::exists(file), "reading writes no file");
    for (int who = 0; who < 256; ++who)
        check(garden::intruders(uint8_t(who)) == who, "on, the game is told its own");

    garden::setInvasions(false);
    for (int who = 0; who < 256; ++who)
        check(garden::intruders(uint8_t(who)) == 0, "off, the game is told of no one");
    check(read(file).find("\ninvasions = off\n") != std::string::npos, "off is saved");
    garden::setInvasions(true);
    check(read(file).find("\ninvasions = on\n") != std::string::npos, "on is saved");

    write(file, "invasions = off\r\n");
    garden::useFile(file);
    check(!garden::invasions(), "off is read, a CRLF file too");
    write(file, "invasions = maybe\n");
    garden::useFile(file);
    check(!garden::invasions(), "another word changes nothing");
    write(file, "# invasions = off\ninvasions=on\n");
    garden::useFile(file);
    check(garden::invasions(), "on is read, a comment is not");

    std::filesystem::remove(file);
    return g_failed != 0;
}
