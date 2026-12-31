/**
 * rr6-nx (2026-11-10): reading *.lz4b files (rex/filesystem/lz4_blocks.h has the format). 2026-11-11: ZXC blocks
 * (version 2) beside the LZ4 ones, and LZ4 1.10.0's own decoder for those.
 *
 * Taken over from the renut ultimate base (sdk/src/filesystem/lz4_blocks.cpp, 30 December 2026; GPL-3.0). Changed for this port: the
 * buffers come from media::Buffer and go back when a handle closes, a buffer that has to hold a whole run holds at most kRunBytes, the
 * footer and the index are one read, the costs are counted in media::ThreadCost instead of the base's load log, several threads can read
 * one handle at once, and a file can have check sums (tools/media/pack_files.cpp makes them): the header's last u32 is then 1, and after the
 * index come u32 per block, the CRC-32 of its stored bytes, and u32 the CRC-32 of the header, the index and those.
 */
#include <rex/filesystem/lz4_blocks.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>
#include <vector>

#include <lz4.h>
#include <zxc.h>

#include <rex/filesystem.h>
#include <rex/logging.h>
#include <rex/string.h>

#include "common.h"

namespace rex::filesystem {

namespace {

constexpr char kMagic[8] = {'R', 'X', 'L', 'Z', '4', 'B', 'L', 'K'};
constexpr char kEndMagic[8] = {'R', 'X', 'L', 'Z', '4', 'E', 'N', 'D'};
constexpr size_t kHeaderSize = 32;
constexpr size_t kFooterSize = 16;
// Whole blocks are read and decoded in runs of up to this much of the file (one host read each).
constexpr uint64_t kRunBytes = 1ull << 20;

uint32_t Le32(const uint8_t* p) {
  return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
uint64_t Le64(const uint8_t* p) { return uint64_t(Le32(p)) | (uint64_t(Le32(p + 4)) << 32); }

struct Header {
  uint32_t version = 1;
  uint32_t block_size = 0;
  uint64_t size = 0;
  uint32_t block_count = 0;
  bool crcs = false;
};

// rr6-nx (2026-11-11): version 1 = LZ4 blocks, version 2 = ZXC blocks (zxc_compress_block), the container the same.
bool ParseHeader(const uint8_t* h, Header* out) {
  if (std::memcmp(h, kMagic, 8) != 0 || (Le32(h + 8) != 1 && Le32(h + 8) != 2)) return false;
  out->version = Le32(h + 8);
  out->block_size = Le32(h + 12);
  out->size = Le64(h + 16);
  out->block_count = Le32(h + 24);
  out->crcs = Le32(h + 28) == 1;
  const uint32_t bs = out->block_size;
  if (bs < 4096 || bs > (16u << 20) || (bs & (bs - 1))) return false;
  if (out->version == 2 && bs > ZXC_BLOCK_SIZE_MAX) return false;
  return out->block_count == (out->size + bs - 1) / bs;
}

// Port 1478 (host code round, 2026-12-27): not inlined, nor this file's handle's Read and destructor. GCC guesses that the FileHandle behind a
// virtual call is the one class of it that it sees here and puts a copy of its function at every call: its two block decoders, a
// timed read and the lock, though the file below an .lz4b is never an .lz4b.
[[gnu::noinline]] bool ReadExactly(FileHandle& f, uint64_t offset, void* to, size_t length) {
  size_t got = 0;
  return f.Read(size_t(offset), to, length, &got) && got == length;
}

[[gnu::cold, gnu::noinline]] void LogBad(const std::filesystem::path& path, const char* why) {
  static std::atomic<uint32_t> logged{0};
  if (logged.fetch_add(1, std::memory_order_relaxed) < 8)
    REXLOG_ERROR("[lz4b] {}: {}", rex::path_to_utf8(path), why);
}

class Lz4BlocksHandle final : public FileHandle {
 public:
  Lz4BlocksHandle(std::unique_ptr<FileHandle> packed, const Header& header, std::vector<uint64_t> offsets, std::vector<uint32_t> crcs)
      : FileHandle(packed->path()),
        version_(header.version),
        packed_(std::move(packed)),
        size_(header.size),
        block_size_(header.block_size),
        block_count_(header.block_count),
        offsets_(std::move(offsets)),
        crcs_(std::move(crcs)) {}
  [[gnu::noinline]] ~Lz4BlocksHandle() override {
    for (zxc_dctx* zxc : zxc_) zxc_free_dctx(zxc);
  }

  // Any number of threads at once: only the block kept for the next small read is behind the lock, and only while it is copied.
  [[gnu::noinline]] bool Read(size_t file_offset, void* buffer, size_t buffer_length, size_t* out_bytes_read) override {
    *out_bytes_read = 0;
    if (file_offset >= size_) return true;
    const size_t want = size_t(std::min<uint64_t>(buffer_length, size_ - file_offset));
    auto* out = static_cast<uint8_t*>(buffer);
    size_t done = 0;
    media::Buffer packed;
    while (done < want) {
      const uint64_t at = file_offset + done;
      const uint32_t b = uint32_t(at / block_size_);
      const uint32_t inside = uint32_t(at - uint64_t(b) * block_size_);
      const uint32_t length = BlockLength(b);
      if (inside == 0 && want - done >= length) {
        // A run of whole blocks: one host read, decoded straight into the caller's buffer.
        uint32_t end = b;
        uint64_t raw = 0;
        while (end < block_count_ && raw + BlockLength(end) <= want - done && (end == b || raw + BlockLength(end) <= kRunBytes)) raw += BlockLength(end++);
        const size_t packed_length = size_t(offsets_[end] - offsets_[b]);
        const uint8_t* p = packed.Need(packed_length);
        if (!ReadExactly(*packed_, offsets_[b], packed.data(), packed_length)) {
          LogBad(path_, "a read of its blocks failed");
          return false;
        }
        for (uint32_t i = b; i < end; ++i) {
          // The caller's buffer from here on: ZXC decodes straight into it when it has the decoder's tail room.
          if (!Decode(i, p, out + done, want - done)) return false;
          p += offsets_[i + 1] - offsets_[i];
          done += BlockLength(i);
        }
      } else {
        // Part of a block: the whole block decoded, kept for the reads that follow.
        const size_t take = std::min<size_t>(want - done, length - inside);
        {
          std::lock_guard<std::mutex> lock(mutex_);
          if (cached_block_ == b) {
            std::memcpy(out + done, block_buffer_.data() + inside, take);
            done += take;
            continue;
          }
        }
        const size_t stored = size_t(offsets_[b + 1] - offsets_[b]);
        media::Buffer block;
        block.Need(version_ == 2 ? zxc_decompress_block_bound(block_size_) : size_t(block_size_));
        packed.Need(stored);
        if (!ReadExactly(*packed_, offsets_[b], packed.data(), stored)) {
          LogBad(path_, "a read of a block failed");
          return false;
        }
        if (!Decode(b, packed.data(), block.data(), block.capacity())) return false;
        std::memcpy(out + done, block.data() + inside, take);
        done += take;
        std::lock_guard<std::mutex> lock(mutex_);
        std::swap(block_buffer_, block);
        cached_block_ = b;
      }
    }
    *out_bytes_read = done;
    return true;
  }

  bool Write(size_t, const void*, size_t, size_t* out_bytes_written) override {
    *out_bytes_written = 0;
    return false;
  }
  bool SetLength(size_t) override { return false; }
  void Flush() override {}
  uint64_t Size() override { return size_; }

 private:
  uint32_t BlockLength(uint32_t b) const {
    return b + 1 < block_count_ ? block_size_ : uint32_t(size_ - uint64_t(b) * block_size_);
  }

  // `room`: the bytes `to` may be written, at least the block's length. ZXC's decoder writes past a block's end on its
  // fast path (zxc_decompress_block_bound: 2,084 bytes past it); with less room it goes through its own buffer and a
  // copy (the last block of a run decoded into the caller's buffer). LZ4's writes nothing past it.
  [[gnu::noinline]] bool Decode(uint32_t b, const uint8_t* stored, uint8_t* to, size_t room) {
    const size_t stored_size = size_t(offsets_[b + 1] - offsets_[b]);
    const uint32_t length = BlockLength(b);
    const bool count = media::g_countCost.load(std::memory_order_relaxed);
    const int64_t t0 = count ? media::NowNs() : 0;
    bool ok = crcs_.empty() || media::Crc32(stored, stored_size) == crcs_[b];
    if (!ok) {
      LogBad(path_, "a block is damaged");
      return false;
    }
    if (stored_size == length) {
      std::memcpy(to, stored, length);
      ok = true;
    } else if (version_ == 2) {
      zxc_dctx* const zxc = TakeZxc();
      const size_t cap = std::min(room, zxc_decompress_block_bound(length));
      ok = zxc && zxc_decompress_block(zxc, stored, stored_size, to, cap) == int64_t(length);
      if (zxc) {
        std::lock_guard<std::mutex> lock(mutex_);
        zxc_.push_back(zxc);
      }
    } else {
      // rr6-nx (2026-11-11): LZ4 1.10.0's own decoder, 2.5x the speed of peggle2-nx's byte loop it replaces on the
      // console (590 against 234 MB/s at the handheld clocks; the same bytes out).
      ok = LZ4_decompress_safe(reinterpret_cast<const char*>(stored), reinterpret_cast<char*>(to), int(stored_size),
                               int(length)) == int(length);
    }
    if (count) {
      media::Cost& cost = media::ThreadCost();
      cost.unpackNs += media::NowNs() - t0;
      cost.unpackedBytes += length;
    }
    if (ok) return true;
    LogBad(path_, "a block does not decompress");
    return false;
  }

  zxc_dctx* TakeZxc() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (!zxc_.empty()) {
        zxc_dctx* const zxc = zxc_.back();
        zxc_.pop_back();
        return zxc;
      }
    }
    return zxc_create_dctx();
  }

  const uint32_t version_;
  std::unique_ptr<FileHandle> packed_;
  const uint64_t size_;
  const uint32_t block_size_;
  const uint32_t block_count_;
  const std::vector<uint64_t> offsets_;  // block i at offsets_[i] .. offsets_[i + 1] of the packed file
  const std::vector<uint32_t> crcs_;     // of the stored blocks; none in a file of the base's packer
  std::mutex mutex_;
  media::Buffer block_buffer_;
  uint32_t cached_block_ = UINT32_MAX;
  std::vector<zxc_dctx*> zxc_;  // the decoders not in use
};

}  // namespace

bool HasLz4BlocksSuffix(std::string_view name) {
  if (name.size() <= kLz4BlocksSuffix.size()) return false;
  const std::string_view tail = name.substr(name.size() - kLz4BlocksSuffix.size());
  for (size_t i = 0; i < tail.size(); ++i) {
    char c = tail[i];
    if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    if (c != kLz4BlocksSuffix[i]) return false;
  }
  return true;
}

bool ReadLz4BlocksSize(const std::filesystem::path& path, uint64_t* out_size) {
  auto f = FileHandle::OpenExisting(path, FileAccess::kFileReadData);
  if (!f) return false;
  uint8_t h[kHeaderSize];
  Header header;
  if (!ReadExactly(*f, 0, h, sizeof(h)) || !ParseHeader(h, &header)) return false;
  *out_size = header.size;
  return true;
}

std::unique_ptr<FileHandle> OpenLz4Blocks(std::unique_ptr<FileHandle> packed) {
  if (!packed) return nullptr;
  const std::filesystem::path path = packed->path();
  const uint64_t total_size = packed->Size();
  if (total_size < kHeaderSize + kFooterSize) {
    LogBad(path, "too short to be an .lz4b file");
    return nullptr;
  }
  uint8_t h[kHeaderSize];
  Header header;
  if (!ReadExactly(*packed, 0, h, sizeof(h)) || !ParseHeader(h, &header)) {
    LogBad(path, "not an .lz4b file (header)");
    return nullptr;
  }
  // The index, the check sums and the footer: the file's last bytes, in one read.
  const uint64_t index_length = uint64_t(header.block_count) * 4;
  const uint64_t tail_length = index_length * (header.crcs ? 2 : 1) + (header.crcs ? 4 : 0) + kFooterSize;
  if (total_size < kHeaderSize + tail_length) {
    LogBad(path, "too short for its index: cut short?");
    return nullptr;
  }
  std::vector<uint8_t> index(static_cast<size_t>(tail_length));
  const uint8_t* const f = index.data() + (tail_length - kFooterSize);
  if (!ReadExactly(*packed, total_size - index.size(), index.data(), index.size()) || std::memcmp(f + 8, kEndMagic, 8) != 0) {
    LogBad(path, "not an .lz4b file (footer): cut short?");
    return nullptr;
  }
  const uint64_t index_offset = Le64(f);
  if (index_offset + tail_length != total_size || index_offset < kHeaderSize) {
    LogBad(path, "its index is not where the footer says");
    return nullptr;
  }
  std::vector<uint32_t> crcs;
  if (header.crcs) {
    if (media::Crc32(index.data(), size_t(index_length * 2), media::Crc32(h, sizeof(h))) != Le32(f - 4)) {
      LogBad(path, "its header or its index is damaged");
      return nullptr;
    }
    crcs.resize(header.block_count);
    for (uint32_t i = 0; i < header.block_count; ++i) crcs[i] = Le32(index.data() + size_t(index_length) + size_t(i) * 4);
  }
  std::vector<uint64_t> offsets(size_t(header.block_count) + 1);
  offsets[0] = kHeaderSize;
  for (uint32_t i = 0; i < header.block_count; ++i) {
    const uint32_t stored = Le32(index.data() + size_t(i) * 4);
    const uint64_t length =
        i + 1 < header.block_count ? header.block_size : header.size - uint64_t(i) * header.block_size;
    if (stored == 0 || stored > length) {
      LogBad(path, "a block's stored size is not what the format allows");
      return nullptr;
    }
    offsets[i + 1] = offsets[i] + stored;
  }
  if (offsets.back() != index_offset) {
    LogBad(path, "its blocks do not end where the index starts");
    return nullptr;
  }
  static std::atomic<uint32_t> opened{0};
  if (opened.fetch_add(1, std::memory_order_relaxed) < 16)
    REXLOG_INFO("[lz4b] {}: {} bytes in {} blocks of {} KB ({}), {} packed ({:.1f} %)", rex::path_to_utf8(path),
                header.size, header.block_count, header.block_size >> 10,
                header.version == 2 ? "ZXC" : "LZ4",
                total_size,
                header.size ? double(total_size) * 100.0 / double(header.size) : 0.0);
  return std::make_unique<Lz4BlocksHandle>(std::move(packed), header, std::move(offsets), std::move(crcs));
}

}  // namespace rex::filesystem
