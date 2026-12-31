#include "stand_in.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <mutex>

#if defined(__SWITCH__)
#include <switch.h>
#endif

#include <fmt/format.h>
#include <rex/filesystem/lz4_blocks.h>
#include <rex/string.h>

#include "archive_file.h"
#include "common.h"
#include "movie_file.h"
#include "sound_file.h"

namespace media
{
    bool (*g_canPlayMovie)(uint32_t id, std::string& why) = nullptr;

    namespace
    {
        using rex::filesystem::FileAccess;
        using rex::filesystem::FileHandle;

        enum Kind : uint8_t
        {
            kPlain = 1,
            kMovie = 2,
            kSound = 4,
            kPacked = 8,
            kArchive = 16,
            kPackedMovie = 32
        };
        constexpr struct
        {
            std::string_view suffix;
            Kind kind;
        } kSuffixes[] = { { ".hevc.lz4b", kPackedMovie }, { ".hevc", kMovie }, { ".adxo", kSound }, { ".lz4a", kArchive }, { ".lz4b", kPacked } };

        Settings g_settings;
        bool g_on = false;

        // The names of one folder that have a stand-in, in small letters (the SD card's file system does not tell them apart).
        using Folder = std::map<std::string, uint8_t, std::less<>>;
        std::mutex g_mutex;
        std::map<std::string, std::shared_ptr<const Folder>, std::less<>> g_folders;

        std::string Small(std::string_view text)
        {
            std::string out(text);
            for (char& c : out)
            {
                if (c >= 'A' && c <= 'Z')
                    c = char(c - 'A' + 'a');
            }
            return out;
        }

        Kind KindOf(std::string_view name, std::string_view* stem)
        {
            for (const auto& s : kSuffixes)
            {
                if (name.size() > s.suffix.size() && Small(name.substr(name.size() - s.suffix.size())) == s.suffix)
                {
                    *stem = name.substr(0, name.size() - s.suffix.size());
                    return s.kind;
                }
            }
            *stem = name;
            return kPlain;
        }

        void ListFiles(const std::string& folder, const std::function<void(std::string_view)>& each)
        {
#if defined(__SWITCH__)
            FsFileSystem* fileSystem = nullptr;
            char fsPath[FS_MAX_PATH];
            if (fsdevTranslatePath(folder.c_str(), &fileSystem, fsPath) == -1)
                return;
            FsDir dir;
            if (R_FAILED(fsFsOpenDirectory(fileSystem, fsPath, FsDirOpenMode_ReadFiles | FsDirOpenMode_NoFileSize, &dir)))
                return;
            std::vector<FsDirectoryEntry> entries(64);
            s64 count = 0;
            while (R_SUCCEEDED(fsDirRead(&dir, &count, entries.size(), entries.data())) && count > 0)
            {
                for (s64 i = 0; i < count; ++i)
                    each(std::string_view(entries[size_t(i)].name, strnlen(entries[size_t(i)].name, sizeof(entries[0].name))));
            }
            fsDirClose(&dir);
#else
            std::error_code ec;
            for (const auto& entry : std::filesystem::directory_iterator(folder, ec))
            {
                if (!entry.is_directory(ec))
                    each(rex::path_to_utf8(entry.path().filename()));
            }
#endif
        }

        // The stand-ins of one folder, read once: nothing writes in the game's folders while it runs.
        std::shared_ptr<const Folder> FolderOf(std::string_view folder)
        {
            {
                std::lock_guard lock(g_mutex);
                const auto it = g_folders.find(folder);
                if (it != g_folders.end())
                    return it->second;
            }
            auto made = std::make_shared<Folder>();
            std::vector<std::string> plain;
            ListFiles(std::string(folder), [&](std::string_view name)
                {
                    std::string_view stem;
                    const Kind kind = KindOf(name, &stem);
                    if (kind == kPlain)
                        plain.push_back(Small(name));
                    else
                        (*made)[Small(stem)] |= kind;
                });
            if (!made->empty())
            {
                for (const std::string& name : plain)
                {
                    const auto it = made->find(name);
                    if (it != made->end())
                        it->second |= kPlain;
                }
            }
            std::lock_guard lock(g_mutex);
            return g_folders.try_emplace(std::string(folder), std::move(made)).first->second;
        }

        // What there is for the file at `path`: 0 for nothing but the file itself.
        uint8_t Look(const std::string& path)
        {
            if (!g_on)
                return 0;
            bool inside = false;
            for (const std::string& root : g_settings.roots)
                inside = inside || (path.size() > root.size() && path[root.size()] == '/' && path.compare(0, root.size(), root) == 0);
            const size_t slash = path.rfind('/');
            if (!inside || slash == std::string::npos || slash + 1 == path.size())
                return 0;
            const auto folder = FolderOf(std::string_view(path).substr(0, slash));
            if (folder->empty())
                return 0;
            const auto it = folder->find(Small(std::string_view(path).substr(slash + 1)));
            return it != folder->end() ? it->second : 0;
        }

        std::filesystem::path With(const std::string& path, Kind kind)
        {
            std::string name = path;
            for (const auto& s : kSuffixes)
            {
                if (s.kind == kind)
                    name += s.suffix;
            }
            return std::filesystem::path(std::u8string_view(reinterpret_cast<const char8_t*>(name.data()), name.size()));
        }

        std::string Text(const std::filesystem::path& path)
        {
            std::string text = rex::path_to_utf8(path);
            std::replace(text.begin(), text.end(), '\\', '/');
            return text;
        }

        // One line a file: what plays (the first time), or why not.
        void Say(const char* what, const std::filesystem::path& path, const std::string& line)
        {
            static std::mutex mutex;
            static std::map<std::string, std::string> said;
            const std::string name = rex::path_to_utf8(path.filename());
            {
                std::lock_guard lock(mutex);
                std::string& last = said[Text(path)];
                if (last == line)
                    return;
                last = line;
            }
            LogLine(fmt::format("[{}] {}: {}", what, name, line));
        }
    }

    void SetUp(Settings settings)
    {
        g_settings = std::move(settings);
        g_on = !g_settings.roots.empty();
    }

    std::shared_ptr<Movie> SomeMovie()
    {
        // With the movies switched off, only one whose original is away: that one is played all the same.
        for (const std::string& root : g_settings.roots)
        {
            std::vector<std::pair<uint64_t, std::filesystem::path>> movies;
            std::error_code ec;
            for (std::filesystem::directory_iterator it(root + "/movie", ec), end; !ec && it != end; it.increment(ec))
            {
                std::error_code none;
                const std::string name = rex::path_to_utf8(it->path().filename());
                std::string_view stem;
                const uint64_t bytes = (KindOf(name, &stem) & (kMovie | kPackedMovie)) != 0 ? it->file_size(none) : 0;
                if (!none && bytes != 0)
                    movies.emplace_back(bytes, it->path());
            }
            std::sort(movies.begin(), movies.end());
            for (const auto& [bytes, file] : movies)
            {
                std::string why;
                std::filesystem::path original = std::filesystem::path(file).replace_extension();
                if (rex::filesystem::HasLz4BlocksSuffix(rex::path_to_utf8(file.filename())))
                    original.replace_extension();
                if (!g_settings.movies && (Look(Text(original)) & kPlain) != 0)
                    continue;
                if (OpenMovie(file, original, why))
                    return FindMovieByFile(file);
            }
        }
        return nullptr;
    }

    // onlySize: nothing is going to play, so the movie player is not asked (it opens its decoder and makes a picture).
    static std::unique_ptr<FileHandle> OpenFor(const std::filesystem::path& path, bool onlySize)
    {
        const std::string text = Text(path);
        const uint8_t kinds = Look(text);
        if (kinds == 0 || kinds == kPlain)
            return nullptr;
        const bool plain = (kinds & kPlain) != 0, packed = (kinds & kPacked) != 0;
        const char* const other = plain ? "the game's own file is used" : packed ? "the packed file is used" : "and there is no other file";

        for (const Kind kind : { kPackedMovie, kMovie })
        {
            if ((kinds & kind) == 0 || (!g_settings.movies && (plain || packed)))
                continue;
            std::string why;
            auto handle = OpenMovie(With(text, kind), path, why);
            if (handle && onlySize)
                return handle;
            if (handle && g_canPlayMovie)
            {
                // The movie's number is in its tags only: the registry has it by its path.
                const auto movie = FindMovieByFile(handle->path());
                std::string no;
                if (movie && !g_canPlayMovie(movie->id, no) && (plain || packed)) // (nothing else to play: with a black picture, but with its sound)
                {
                    handle.reset();
                    why = no;
                }
            }
            if (handle)
            {
                Say("movie", path, fmt::format("H.265 pictures{}; {}", kind == kPackedMovie ? ", from its packed file" : "", why));
                return handle;
            }
            Say("movie", path, fmt::format("its {} is not used, {}: {}", kind == kPackedMovie ? "packed H.265 file" : "H.265 file", why,
                kind == kPackedMovie && (kinds & kMovie) != 0 ? "its .hevc is next" : other));
        }
        if ((kinds & kSound) != 0 && (g_settings.sounds || (!plain && !packed)))
        {
            std::string why;
            if (auto handle = OpenSound(With(text, kSound), path, why))
            {
                Say("sound", path, "Opus");
                return handle;
            }
            Say("sound", path, fmt::format("its Opus file is not used, {}: {}", why, other));
        }
        if ((kinds & kArchive) != 0 && (g_settings.packed || (!plain && !packed)))
        {
            std::string why;
            if (auto handle = OpenArchive(With(text, kArchive), path, why))
            {
                static std::atomic<uint32_t> opened{ 0 };
                if (opened.fetch_add(1, std::memory_order_relaxed) == 0)
                    LogLine(fmt::format("[archive] {}: LZ4 instead of LZX (said once, for the first one)", rex::path_to_utf8(path.filename())));
                return handle;
            }
            Say("archive", path, fmt::format("its LZ4 file is not used, {}: {}", why, other));
        }
        if (plain || !packed)
            return nullptr;
        return rex::filesystem::OpenLz4Blocks(FileHandle::OpenExisting(With(text, kPacked), FileAccess::kFileReadData));
    }

    std::unique_ptr<FileHandle> Open(const std::filesystem::path& path)
    {
        return OpenFor(path, false);
    }

    bool Exists(const std::filesystem::path& path)
    {
        return Look(Text(path)) != 0;
    }

    bool Size(const std::filesystem::path& path, uint64_t* size)
    {
        // (a folder's listing asks this for every one of its files)
        const std::string text = Text(path);
        const uint8_t kinds = Look(text);
        if ((kinds & (kMovie | kPackedMovie | kSound | kArchive)) == kArchive && (g_settings.packed || (kinds & kPlain) == 0) && ReadArchiveSize(With(text, kArchive), size))
            return true;
        // Without the original movies the game's own listing at the start would open the decoder once for each of the 36.
        const auto handle = OpenFor(path, true);
        if (handle)
            *size = handle->Size();
        return handle != nullptr;
    }

    bool SameBytes(const std::filesystem::path& path)
    {
        return (Look(Text(path)) & (kMovie | kPackedMovie | kSound | kArchive)) == 0;
    }

    std::string_view NameOf(std::string_view name)
    {
        std::string_view stem;
        return g_on && KindOf(name, &stem) != kPlain ? stem : std::string_view();
    }
}
