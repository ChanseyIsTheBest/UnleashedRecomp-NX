#pragma once

#include <filesystem>
#include <string>

namespace rex
{
    inline std::string path_to_utf8(const std::filesystem::path& path)
    {
        const std::u8string text = path.u8string();
        return std::string(reinterpret_cast<const char*>(text.data()), text.size());
    }
}
