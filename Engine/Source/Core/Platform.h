#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ember {

// Seconds from a monotonic clock.
double NowSeconds();

// Drains Objective-C autoreleased objects created inside its scope. The engine loop is plain
// C++, so each frame wraps itself in one of these on Apple platforms.
class ScopedAutoreleasePool {
public:
    ScopedAutoreleasePool();
    ~ScopedAutoreleasePool();
    ScopedAutoreleasePool(const ScopedAutoreleasePool&) = delete;
    ScopedAutoreleasePool& operator=(const ScopedAutoreleasePool&) = delete;

private:
    void* pool_;
};

bool ReadTextFile(const std::string& path, std::string& out);

// Writes an 8-bit RGBA image as an uncompressed PNG.
bool WritePNG(const std::string& path, uint32_t width, uint32_t height, const std::vector<uint8_t>& rgba);

} // namespace ember
