// The texture dump for texture packs (docs/TEXTURE_PACKS.md): with SHINO_TEXTURE_DUMP set, every texture the GS
// translator decodes as the game's art is written once as a PNG named by its identity (the name a pack's file takes),
// with a line in index.tsv saying where it came from. Off by default; nothing changes in what the game or the renderer
// sees. The files are the player's, made from their own disc: never part of the repository or a release.
#pragma once

#include "bozo/render/texture.h"

#include <cstdint>
#include <string>

namespace shino::texdump
{
    // SHINO_TEXTURE_DUMP: unset, empty or "0" off; "1" into the user folder's texture_dump (the current folder's without
    // one); anything else is the folder itself.
    bool enabled();

    // Writes the texture (once per identity and run; an existing file is kept) and its index line: TEX0 and TEXA as the
    // game set them.
    void note(const bozo::render::Texture &texture, uint64_t tex0, uint64_t texa, const std::string &pcsx2);

    // Files written this run.
    uint64_t files();
}
