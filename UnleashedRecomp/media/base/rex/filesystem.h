// What the renut ultimate base's file readers (rex/filesystem/*.h, taken over as they are) ask of its SDK, in this port's terms: a file read
// at any place, by any thread. The readers are GPL-3.0, credits in their own files.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>

namespace rex::filesystem
{
    enum class FileAccess
    {
        kFileReadData
    };

    class FileHandle
    {
    public:
        // The file on the disk or the SD card, or nullptr.
        static std::unique_ptr<FileHandle> OpenExisting(const std::filesystem::path& path, FileAccess access);

        explicit FileHandle(std::filesystem::path path) : path_(std::move(path)) {}
        virtual ~FileHandle() = default;

        // The bytes at `file_offset`; fewer than asked for only at the file's end.
        virtual bool Read(size_t file_offset, void* buffer, size_t buffer_length, size_t* out_bytes_read) = 0;
        virtual bool Write(size_t file_offset, const void* buffer, size_t buffer_length, size_t* out_bytes_written) = 0;
        virtual bool SetLength(size_t length) = 0;
        virtual void Flush() = 0;

        // This port's: the length of what Read gives, from the open file.
        virtual uint64_t Size() = 0;

        const std::filesystem::path& path() const { return path_; }

    protected:
        std::filesystem::path path_;
    };
}
