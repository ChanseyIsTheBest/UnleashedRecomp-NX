#pragma once

struct FileSystem
{
    static std::filesystem::path ResolvePath(const std::string_view& path, bool checkForMods);

    // The files the game could not open, the last eight names of them with how often and the error ("" when there is none): a loader that asks for
    // the same file again and again shows here (the stall report prints it).
    static std::string DescribeFailedOpens();
};
