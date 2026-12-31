// The base's log lines, in stderr.log.
#pragma once

#include <string>
#include <string_view>

#include <fmt/format.h>

namespace media
{
    void LogLine(std::string_view line);
}

#define REXLOG_INFO(...) ::media::LogLine(::fmt::format(__VA_ARGS__))
#define REXLOG_WARN(...) ::media::LogLine(::fmt::format(__VA_ARGS__))
#define REXLOG_ERROR(...) ::media::LogLine(::fmt::format(__VA_ARGS__))
