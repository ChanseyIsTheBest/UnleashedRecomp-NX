// pack_files: the game's files in LZ4 or ZXC, for this port (docs/SWITCH-DEKO3D.md, "Smaller game files"). It writes to a folder of its own
// and never changes the game's files. Every file it writes is read back through the port's own readers and compared with the original, byte
// for byte, before it gets its name.
//
//   pack_files GAME OUT [options]        GAME: the folder with game, update and dlc in it, or a part of it; OUT gets the same folders.
//   pack_files --check GAME OUT          compares what is in OUT with GAME again
//
//   any file, if it shrinks  -> NAME.lz4b   the same bytes in ZXC blocks, or LZ4 with --lz4 (the renut ultimate base's container)
//   --movies                 -> NAME.sfd.hevc.lz4b from sfd_hevc.py's NAME.sfd.hevc, whether it shrinks or not (GAME: the folder they are in)
//   --archives               -> NAME.lz4a   also the archives (.ar, .ar.00 ..., .pfd): their LZX data as LZ4, 26 % larger, 3 to 9 times as fast to
//                               unpack (UnleashedRecomp/media/archive_file.h); without it they are left as they are
//
//   --only TEXT       only files whose path has TEXT in it (may be given several times)
//   --no-others       only what --movies, --archives and --sounds name
//   --sounds          also .csb and .cpk (the port does not need this with tools/media/adx_opus.py's files, which are far smaller)
//   --worth 90        NAME.lz4b only when it is at most this many percent of NAME (and 16 KB smaller)
//   --lz4             NAME.lz4b with LZ4 HC in 256 KB blocks instead of ZXC 7 in 512 KB blocks
//   --block 512       the blocks' size in KB
//   --level 9         LZ4 HC's level
//   --threads 2
//   --keep-free 25    stops when less than this many GB are free on OUT's disk
//
// The blocks are packed as in the base's tools/zxcb_pack.cpp and tools/lz4b_pack.py (rr6-nx, GPL-3.0). Never share what it writes: it is the
// game's data.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <unistd.h>
#endif

#include <lz4.h>
#include <lz4hc.h>
#include <zxc.h>

#include <media/archive_file.h>
#include <media/common.h>
#include <os/switch_lzx.h>
#include <rex/filesystem/lz4_blocks.h>

#include "lzx_pieces.h"

namespace fs = std::filesystem;
using rex::filesystem::FileAccess;
using rex::filesystem::FileHandle;

namespace
{
    struct Options
    {
        fs::path game, out;
        std::vector<std::string> only;
        bool archives = false, movies = false, others = true, sounds = false, lz4 = false, check = false;
        unsigned block = 0;
        double worth = 90;
        int level = 9;
        unsigned threads = 2;
        double keepFree = 25;
    } g;

    void Put32(uint8_t* p, uint32_t v)
    {
        for (int i = 0; i < 4; ++i)
            p[i] = uint8_t(v >> (8 * i));
    }
    void Put64(uint8_t* p, uint64_t v)
    {
        Put32(p, uint32_t(v));
        Put32(p + 4, uint32_t(v >> 32));
    }

    std::string Utf8(const fs::path& path)
    {
        const std::u8string text = path.generic_u8string();
        return std::string(reinterpret_cast<const char*>(text.data()), text.size());
    }

    // `count` pieces of work on g.threads threads.
    void Each(uint32_t count, const std::function<void(uint32_t)>& work)
    {
        std::atomic<uint32_t> next{ 0 };
        const auto run = [&]
            {
                for (uint32_t i; (i = next.fetch_add(1)) < count;)
                    work(i);
            };
        std::vector<std::thread> pool;
        for (unsigned t = 1; t < std::min(g.threads, count); ++t)
            pool.emplace_back(run);
        run();
        for (std::thread& t : pool)
            t.join();
    }

    Bytes Lz4(const uint8_t* data, size_t length)
    {
        Bytes to(length);
        const int got = length > 1 ? LZ4_compress_HC(reinterpret_cast<const char*>(data), reinterpret_cast<char*>(to.data()), int(length), int(length - 1), g.level) : 0;
        if (got <= 0)
            to.assign(data, data + length);
        else
            to.resize(size_t(got));
        return to;
    }

    Bytes Zxc(const uint8_t* data, size_t length, size_t block)
    {
        struct Context
        {
            zxc_cctx* c = zxc_create_cctx();
            ~Context() { zxc_free_cctx(c); }
        };
        thread_local Context context;
        zxc_cctx_set_param(context.c, ZXC_C_LEVEL, 7);
        zxc_cctx_set_param(context.c, ZXC_C_BLOCK_SIZE, int64_t(block));
        Bytes to(size_t(zxc_compress_block_bound(length)));
        const int64_t got = zxc_compress_block(context.c, data, length, to.data(), to.size());
        if (got <= 0 || size_t(got) >= length)
            to.assign(data, data + length);
        else
            to.resize(size_t(got));
        return to;
    }

    bool ReadWhole(const fs::path& path, Bytes& bytes)
    {
        std::ifstream in(path, std::ios::binary);
        std::error_code ec;
        bytes.resize(size_t(fs::file_size(path, ec)));
        return !ec && in && in.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(bytes.size())) && size_t(in.gcount()) == bytes.size();
    }

    bool PackArchive(const Bytes& data, Bytes& file, std::string& why)
    {
        std::vector<Piece> pieces = ArchivePieces(data);
        // The tag needs 32 bytes and one of the LZ4 data's own; two places must not overlap.
        std::erase_if(pieces, [](const Piece& p) { return p.length <= 32; });
        for (size_t i = 1; i < pieces.size(); ++i)
        {
            if (pieces[i].offset < pieces[i - 1].offset + pieces[i - 1].length)
            {
                why = "two of its files share their data";
                return false;
            }
        }
        if (pieces.empty())
        {
            why = "no LZX data in it";
            return false;
        }

        constexpr uint32_t kBlock = 256 << 10;
        std::vector<std::vector<Bytes>> packed(pieces.size());
        std::atomic<bool> good{ true };
        Each(uint32_t(pieces.size()), [&](uint32_t i)
            {
                const Bytes raw = Unlzx(data, pieces[i]);
                if (raw.empty())
                {
                    good = false;
                    return;
                }
                for (size_t at = 0; at < raw.size(); at += kBlock)
                    packed[i].push_back(Lz4(raw.data() + at, std::min<size_t>(kBlock, raw.size() - at)));
            });
        if (!good)
        {
            why = "some of its LZX data does not unpack";
            return false;
        }

        // The bytes that are not LZX data: from the first that is not zero on, before every piece.
        Bytes kept, table, blocks;
        std::vector<uint32_t> keep(pieces.size());
        uint64_t at = 0;
        for (size_t i = 0; i < pieces.size(); ++i)
        {
            uint64_t from = at;
            while (from < pieces[i].offset && data[size_t(from)] == 0)
                ++from;
            keep[i] = uint32_t(pieces[i].offset - from);
            kept.insert(kept.end(), data.begin() + ptrdiff_t(from), data.begin() + ptrdiff_t(pieces[i].offset));
            at = pieces[i].offset + pieces[i].length;
        }
        kept.insert(kept.end(), data.begin() + ptrdiff_t(at), data.end());
        const Bytes keptPacked = kept.empty() ? Bytes() : Lz4(kept.data(), kept.size());

        uint32_t blockCount = 0;
        for (const auto& p : packed)
            blockCount += uint32_t(p.size());
        const uint32_t tables = uint32_t(pieces.size() * 40 + size_t(blockCount) * 8 + keptPacked.size());
        uint64_t to = 128 + uint64_t(tables);
        uint32_t block = 0;
        for (size_t i = 0; i < pieces.size(); ++i)
        {
            uint32_t stored = 0;
            for (const Bytes& b : packed[i])
            {
                uint8_t entry[8];
                Put32(entry, uint32_t(b.size()));
                Put32(entry + 4, media::Crc32(b.data(), b.size()));
                blocks.insert(blocks.end(), entry, entry + 8);
                stored += uint32_t(b.size());
            }
            uint8_t p[40] = {};
            Put64(p, pieces[i].offset);
            Put32(p + 8, pieces[i].length);
            Put32(p + 12, pieces[i].unpacked);
            Put64(p + 16, to);
            Put32(p + 24, stored);
            Put32(p + 28, block);
            Put32(p + 32, keep[i]);
            table.insert(table.end(), p, p + 40);
            to += stored;
            block += uint32_t(packed[i].size());
        }
        table.insert(table.end(), blocks.begin(), blocks.end());
        table.insert(table.end(), keptPacked.begin(), keptPacked.end());

        uint8_t h[128] = { 'U', 'R', 'L', 'Z', 'X', 'L', '0', '1' };
        Put32(h + 8, 1);
        Put32(h + 12, uint32_t(pieces.size()));
        Put64(h + 16, data.size());
        Put64(h + 24, to);
        Put32(h + 32, kBlock);
        Put32(h + 36, blockCount);
        Put32(h + 40, uint32_t(keptPacked.size()));
        Put32(h + 44, uint32_t(kept.size()));
        Put32(h + 48, tables);
        Put32(h + 52, media::Crc32(table.data(), table.size()));
        Put32(h + 124, media::Crc32(h, 124));

        file.clear();
        file.reserve(size_t(to));
        file.insert(file.end(), h, h + 128);
        file.insert(file.end(), table.begin(), table.end());
        for (const auto& p : packed)
        {
            for (const Bytes& b : p)
                file.insert(file.end(), b.begin(), b.end());
        }
        return true;
    }

    // As the game would: the whole of NAME from the reader, every byte outside the pieces compared, every piece unpacked and compared.
    bool CheckArchive(const Bytes& data, const fs::path& path, const fs::path& original, std::string& why)
    {
        const auto handle = media::OpenArchive(path, original, why);
        if (!handle)
            return false;
        Bytes view(data.size() + 1);
        std::vector<Piece> pieces = ArchivePieces(data);
        if (handle->Size() != data.size())
        {
            why = "another size";
            return false;
        }
        const auto same = [&](uint64_t from, uint64_t to) { return memcmp(view.data() + from, data.data() + from, size_t(to - from)) == 0; };
        uint64_t at = 0;
        size_t done = 0;
        // One read for 16 MB of pieces: what does not fit in its place is held for no more than 24 MB.
        for (size_t first = 0; first <= pieces.size();)
        {
            size_t last = first;
            uint64_t end = first < pieces.size() ? 0 : data.size();
            while (last < pieces.size() && (last == first || pieces[last].offset + pieces[last].length - at <= (16u << 20)))
            {
                end = pieces[last].offset + pieces[last].length;
                ++last;
            }
            size_t got = 0;
            if (end > at && (!handle->Read(size_t(at), view.data() + at, size_t(end - at), &got) || got != end - at))
            {
                why = "a read failed";
                return false;
            }
            for (size_t i = first; i < last; ++i)
            {
                const Piece& p = pieces[i];
                if (!same(at, p.offset))
                {
                    why = "bytes between the LZX data differ";
                    return false;
                }
                const Bytes want = Unlzx(data, p);
                Bytes have(p.unpacked);
                uint32_t size = 0;
                const media::Unpacked result = media::UnpackArchive(view.data() + p.offset, p.length, have.data(), p.unpacked, size);
                if (result == media::Unpacked::NotOurs ? (p.length > 32 || !same(p.offset, p.offset + p.length)) :
                    (result != media::Unpacked::Done || size != p.unpacked || want != have))
                {
                    why = "a piece unpacks to other bytes";
                    return false;
                }
                ++done;
                at = p.offset + p.length;
            }
            if (last == pieces.size())
            {
                if (at < data.size() && (!handle->Read(size_t(at), view.data() + at, size_t(data.size() - at) + 1, &got) || got != data.size() - at || !same(at, data.size())))
                {
                    why = "the end differs";
                    return false;
                }
                break;
            }
            first = last;
        }
        return done == pieces.size();
    }

    void PackBlocks(const Bytes& data, Bytes& file)
    {
        const size_t block = size_t(g.block ? g.block : g.lz4 ? 256 : 512) << 10;
        const uint32_t count = uint32_t((data.size() + block - 1) / block);
        std::vector<Bytes> packed(count);
        Each(count, [&](uint32_t i)
            {
                const size_t from = size_t(i) * block, length = std::min(block, data.size() - from);
                packed[i] = g.lz4 ? Lz4(data.data() + from, length) : Zxc(data.data() + from, length, block);
                // (H.265 and other packed data give a thousandth: not worth a decoder's time)
                if (packed[i].size() * 100 > length * 98)
                    packed[i].assign(data.data() + from, data.data() + from + length);
            });
        uint8_t h[32] = { 'R', 'X', 'L', 'Z', '4', 'B', 'L', 'K' };
        Put32(h + 8, g.lz4 ? 1 : 2);
        Put32(h + 12, uint32_t(block));
        Put64(h + 16, data.size());
        Put32(h + 24, count);
        Put32(h + 28, 1); // with check sums
        file.assign(h, h + 32);
        Bytes index(size_t(count) * 8 + 4 + 16);
        for (uint32_t i = 0; i < count; ++i)
        {
            Put32(index.data() + size_t(i) * 4, uint32_t(packed[i].size()));
            Put32(index.data() + size_t(count) * 4 + size_t(i) * 4, media::Crc32(packed[i].data(), packed[i].size()));
            file.insert(file.end(), packed[i].begin(), packed[i].end());
        }
        Put32(index.data() + size_t(count) * 8, media::Crc32(index.data(), size_t(count) * 8, media::Crc32(h, 32)));
        Put64(index.data() + size_t(count) * 8 + 4, file.size());
        memcpy(index.data() + size_t(count) * 8 + 12, "RXLZ4END", 8);
        file.insert(file.end(), index.begin(), index.end());
    }

    bool CheckBlocks(const Bytes& data, const fs::path& path, std::string& why)
    {
        const auto handle = rex::filesystem::OpenLz4Blocks(FileHandle::OpenExisting(path, FileAccess::kFileReadData));
        Bytes view(data.size() + 1);
        size_t got = 0;
        if (!handle || handle->Size() != data.size() || !handle->Read(0, view.data(), view.size(), &got) || got != data.size() ||
            memcmp(view.data(), data.data(), data.size()) != 0)
        {
            why = "it does not hold the original's bytes";
            return false;
        }
        return true;
    }

    enum class Kind
    {
        Archive,
        Movie,
        Sound,
        Other
    };

    Kind KindOf(const std::string& path, std::string& label)
    {
        std::string name = path.substr(path.rfind('/') + 1);
        for (char& c : name)
            c = char(tolower(uint8_t(c)));
        const bool numbered = name.size() > 3 && name[name.size() - 3] == '.' && isdigit(uint8_t(name[name.size() - 1])) && isdigit(uint8_t(name[name.size() - 2]));
        const std::string stem = numbered ? name.substr(0, name.size() - 3) : name;
        const size_t dot = stem.rfind('.');
        const std::string end = dot == std::string::npos ? "" : stem.substr(dot);
        label = (end.empty() ? "(none)" : end) + (numbered ? ".NN" : "");
        if (end == ".ar" || end == ".pfd")
            return Kind::Archive;
        return end == ".csb" || end == ".cpk" ? Kind::Sound : end == ".hevc" ? Kind::Movie : Kind::Other;
    }

    // The files the port opens on its own ways, before or beside the game's file functions; and the media with tools of their own.
    bool LeftAlone(const std::string& label)
    {
        static const char* const ends[] = { ".xex", ".xexp", ".xml", ".ini", ".toml", ".txt", ".sfd", ".adxo", ".lz4a", ".lz4b", ".part", ".arl", ".ttf" };
        return std::any_of(std::begin(ends), std::end(ends), [&](const char* e) { return label == e; });
    }

    struct Sum
    {
        uint32_t files = 0, packed = 0, bad = 0;
        uint64_t before = 0, after = 0, packedBefore = 0;
    };
    std::map<std::string, Sum> g_sums;

    int Run()
    {
        std::vector<std::pair<std::string, fs::path>> files;
        for (const auto& entry : fs::recursive_directory_iterator(g.game))
        {
            if (!entry.is_regular_file())
                continue;
            const std::string name = Utf8(entry.path().lexically_relative(g.game));
            if (!g.only.empty() && std::none_of(g.only.begin(), g.only.end(), [&](const std::string& t) { return name.find(t) != std::string::npos; }))
                continue;
            files.emplace_back(name, entry.path());
        }
        std::sort(files.begin(), files.end());
        const auto start = std::chrono::steady_clock::now();
        uint32_t bad = 0;
        for (const auto& [name, path] : files)
        {
            std::string label;
            const Kind kind = KindOf(name, label);
            std::error_code ec;
            const uint64_t size = fs::file_size(path, ec);
            Sum& sum = g_sums[label];
            ++sum.files;
            sum.before += size;
            const uint64_t otherwise = size;
            const auto leave = [&] { sum.after += otherwise; };
            if (size == 0 || LeftAlone(label) || (kind == Kind::Archive ? !g.archives : kind == Kind::Movie ? !g.movies : kind == Kind::Sound ? !g.sounds : !g.others))
            {
                leave();
                continue;
            }
            const fs::path made = fs::path(g.out / fs::path(std::u8string(name.begin(), name.end()))) += kind == Kind::Archive ? ".lz4a" : ".lz4b";
            const bool there = fs::exists(made, ec);
            if ((there && !g.check) || (!there && g.check))
            {
                if (there)
                {
                    ++sum.packed;
                    sum.packedBefore += size;
                    sum.after += fs::file_size(made, ec);
                }
                else
                {
                    leave();
                }
                continue;
            }
            Bytes data, file;
            std::string why;
            if (!ReadWhole(path, data))
            {
                printf("%s: CANNOT BE READ\n", name.c_str());
                ++bad;
                leave();
                continue;
            }
            const auto check = [&](const fs::path& p) { return kind == Kind::Archive ? CheckArchive(data, p, path, why) : CheckBlocks(data, p, why); };
            if (g.check)
            {
                if (check(made))
                {
                    ++sum.packed;
                    sum.packedBefore += size;
                }
                else
                {
                    printf("%s: BAD: %s\n", name.c_str(), why.c_str());
                    ++sum.bad;
                    ++bad;
                }
                sum.after += fs::file_size(made, ec);
                continue;
            }

            if (kind == Kind::Archive ? !PackArchive(data, file, why) : (PackBlocks(data, file), kind != Kind::Movie && (double(file.size()) * 100 > double(size) * g.worth || size - file.size() < (16u << 10))))
            {
                if (kind == Kind::Archive)
                    printf("%s: left as it is: %s\n", name.c_str(), why.c_str());
                leave();
                continue;
            }
            fs::create_directories(made.parent_path(), ec);
            const auto space = fs::space(made.parent_path(), ec);
            if (ec || double(space.available) - double(file.size()) < g.keepFree * 1e9)
            {
                printf("STOPPED: less than %.0f GB would be free on the disk of %s\n", g.keepFree, Utf8(g.out).c_str());
                return 1;
            }
            const fs::path part = fs::path(made) += ".part";
            bool good;
            {
                std::ofstream out(part, std::ios::binary | std::ios::trunc);
                out.write(reinterpret_cast<const char*>(file.data()), std::streamsize(file.size()));
                out.close();
                good = bool(out);
                if (!good)
                    why = "it could not be written";
            }
            good = good && check(part);
            if (good)
                fs::rename(part, made, ec);
            if (!good || ec)
            {
                printf("%s: NOT MADE: %s\n", name.c_str(), ec ? ec.message().c_str() : why.c_str());
                fs::remove(part, ec);
                ++sum.bad;
                ++bad;
                leave();
                continue;
            }
            ++sum.packed;
            sum.packedBefore += size;
            sum.after += file.size();
            printf("%s: %.3f MB -> %.3f MB (%.1f %%)\n", name.c_str(), double(size) / 1e6, double(file.size()) / 1e6, 100.0 * double(file.size()) / double(size));
            fflush(stdout);
        }
        printf("\n%-14s %6s %10s %10s %7s   of these packed\n", "kind", "files", "MB before", "MB after", "");
        Sum all;
        for (const auto& [label, s] : g_sums)
        {
            printf("%-14s %6u %10.1f %10.1f %6.1f%%   %u (%.1f MB)%s\n", label.c_str(), s.files, double(s.before) / 1e6, double(s.after) / 1e6,
                s.before ? 100.0 * double(s.after) / double(s.before) : 100.0, s.packed, double(s.packedBefore) / 1e6, s.bad ? ", BAD ones among them" : "");
            all.files += s.files;
            all.before += s.before;
            all.after += s.after;
        }
        printf("%-14s %6u %10.1f %10.1f; %u bad; %.0f s\n", "all", all.files, double(all.before) / 1e6, double(all.after) / 1e6, bad,
            std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
        return bad ? 1 : 0;
    }
}

int main(int argc, char** argv)
{
#ifdef _WIN32
    SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
#else
    (void)!nice(10);
#endif
    std::vector<std::string> plain;
    for (int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        const auto next = [&]() -> const char* { return i + 1 < argc ? argv[++i] : "0"; };
        if (a == "--only") g.only.push_back(next());
        else if (a == "--archives") g.archives = true;
        else if (a == "--movies") g.movies = true;
        else if (a == "--block") { const int k = atoi(next()); g.block = k >= 64 && k <= 2048 && (k & (k - 1)) == 0 ? unsigned(k) : 0; }
        else if (a == "--no-others") g.others = false;
        else if (a == "--sounds") g.sounds = true;
        else if (a == "--lz4") g.lz4 = true;
        else if (a == "--check") g.check = true;
        else if (a == "--worth") g.worth = atof(next());
        else if (a == "--level") g.level = std::clamp(atoi(next()), 3, 12);
        else if (a == "--threads") g.threads = unsigned(std::clamp(atoi(next()), 1, 64));
        else if (a == "--keep-free") g.keepFree = atof(next());
        else plain.push_back(a);
    }
    std::error_code ec;
    if (plain.size() != 2 || plain[0].rfind("--", 0) == 0 || !fs::is_directory(plain[0], ec))
    {
        printf("pack_files [--check] GAME OUT [--only TEXT] [--movies] [--archives] [--no-others] [--sounds] [--lz4] [--block 512] [--worth 90] [--level 9] [--threads 2] [--keep-free 25]\n");
        return 2;
    }
    g.game = plain[0];
    g.out = plain[1];
    fs::create_directories(g.out, ec);
    // Never into the game's folders.
    const std::string from = Utf8(fs::weakly_canonical(g.game)) + "/", to = Utf8(fs::weakly_canonical(g.out)) + "/";
    if (to.rfind(from, 0) == 0 || from.rfind(to, 0) == 0)
    {
        printf("OUT must be a folder outside of GAME\n");
        return 2;
    }
    os::switch_lzx::SetFastDecoder(true);
    media::g_unpackLzx = nullptr; // a damaged piece must not look right here
    return Run();
}
