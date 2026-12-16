#include "Core/Log.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>

namespace ember {

void LogMessage(LogLevel level, const char* category, const char* format, ...)
{
    const char* prefix = level == LogLevel::Info ? "" : (level == LogLevel::Warning ? "Warning: " : "Error: ");
    FILE* out = level == LogLevel::Info ? stdout : stderr;
    std::fprintf(out, "[%s] %s", category, prefix);
    va_list args;
    va_start(args, format);
    std::vfprintf(out, format, args);
    va_end(args);
    std::fputc('\n', out);
    std::fflush(out);
}

void CheckFailed(const char* expression, const char* file, int line)
{
    std::fprintf(stderr, "Check failed: %s (%s:%d)\n", expression, file, line);
    std::fflush(stderr);
    std::abort();
}

} // namespace ember
