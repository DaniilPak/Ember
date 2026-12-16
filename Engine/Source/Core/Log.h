#pragma once

namespace ember {

enum class LogLevel { Info, Warning, Error };

void LogMessage(LogLevel level, const char* category, const char* format, ...) __attribute__((format(printf, 3, 4)));
[[noreturn]] void CheckFailed(const char* expression, const char* file, int line);

} // namespace ember

#define EMBER_LOG(category, ...) ::ember::LogMessage(::ember::LogLevel::Info, #category, __VA_ARGS__)
#define EMBER_WARN(category, ...) ::ember::LogMessage(::ember::LogLevel::Warning, #category, __VA_ARGS__)
#define EMBER_ERROR(category, ...) ::ember::LogMessage(::ember::LogLevel::Error, #category, __VA_ARGS__)

// Always-on invariant check.
#define EMBER_CHECK(expression) \
    do { \
        if (!(expression)) ::ember::CheckFailed(#expression, __FILE__, __LINE__); \
    } while (0)
