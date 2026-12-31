// Which file answers when the game asks for NAME in its own folders (game, update, dlc): NAME, or a smaller one made from it on a PC:
//   NAME.hevc   a movie with its pictures as H.265 (movie_file.h, SwitchH265Movies); NAME.hevc.lz4b: the same in ZXC blocks, asked first
//   NAME.adxo   a file of ADX sounds with the sounds as Opus (sound_file.h, SwitchOpusSound)
//   NAME.lz4a   an archive with its LZX data as LZ4, larger and faster (archive_file.h, SwitchPackedFiles)
//   NAME.lz4b   the same bytes in LZ4 or ZXC blocks (the renut ultimate base's rex/filesystem/lz4_blocks.h)
// The game sees NAME in every case: its name, its size, its place in a folder's listing.
//
// The three that are not NAME's own bytes are used before NAME when their key is on, and NAME when they are missing or damaged. NAME.lz4b is
// only there to save room, so NAME is used when both are there. A stand-in whose key is off still answers when NAME is gone.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/rex/filesystem.h"

namespace media
{
    struct Settings
    {
        std::vector<std::string> roots; // the game's folders, '/' between, none at the end
        bool movies = true, sounds = true, packed = true;
    };
    // Before the game opens its first file. Without it every file is the game's own.
    void SetUp(Settings settings);

    // The handle that answers for the file at `path` when that is not the file itself; nullptr: open the file as always.
    std::unique_ptr<rex::filesystem::FileHandle> Open(const std::filesystem::path& path);

    // Whether some stand-in answers for a file that is not there itself.
    bool Exists(const std::filesystem::path& path);
    // Its size.
    bool Size(const std::filesystem::path& path, uint64_t* size);

    // Whether what Open gives for `path` has NAME's own bytes (NAME.lz4b).
    bool SameBytes(const std::filesystem::path& path);

    // NAME, when `name` is one of a stand-in ("evmo.sfd.hevc" -> "evmo.sfd"); empty otherwise.
    std::string_view NameOf(std::string_view name);

    // The smallest H.265 movie of the game's folders that would be played; nullptr: there is none.
    std::shared_ptr<class Movie> SomeMovie();

    // Asked before a movie is given to the game, when there is another file for it: whether this machine can play it (patches/movie_hevc_patches.cpp).
    extern bool (*g_canPlayMovie)(uint32_t id, std::string& why);
}
