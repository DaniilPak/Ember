#include "Core/Platform.h"

#include <chrono>
#include <cstdio>

extern "C" {
void* objc_autoreleasePoolPush(void);
void objc_autoreleasePoolPop(void* pool);
}

namespace ember {

double NowSeconds()
{
    using Clock = std::chrono::steady_clock;
    static const Clock::time_point start = Clock::now();
    return std::chrono::duration<double>(Clock::now() - start).count();
}

ScopedAutoreleasePool::ScopedAutoreleasePool() : pool_(objc_autoreleasePoolPush()) {}
ScopedAutoreleasePool::~ScopedAutoreleasePool() { objc_autoreleasePoolPop(pool_); }

bool ReadTextFile(const std::string& path, std::string& out)
{
    FILE* file = std::fopen(path.c_str(), "rb");
    if (!file) return false;
    std::fseek(file, 0, SEEK_END);
    long size = std::ftell(file);
    std::fseek(file, 0, SEEK_SET);
    out.resize(size > 0 ? static_cast<size_t>(size) : 0);
    size_t read = out.empty() ? 0 : std::fread(out.data(), 1, out.size(), file);
    std::fclose(file);
    return read == out.size();
}

namespace {

uint32_t Crc32(const uint8_t* data, size_t size, uint32_t crc)
{
    static uint32_t table[256];
    static bool ready = false;
    if (!ready) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        ready = true;
    }
    crc = ~crc;
    for (size_t i = 0; i < size; ++i) crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

void PushU32(std::vector<uint8_t>& out, uint32_t v)
{
    out.push_back(static_cast<uint8_t>(v >> 24));
    out.push_back(static_cast<uint8_t>(v >> 16));
    out.push_back(static_cast<uint8_t>(v >> 8));
    out.push_back(static_cast<uint8_t>(v));
}

void WriteChunk(FILE* file, const char type[4], const std::vector<uint8_t>& data)
{
    std::vector<uint8_t> header;
    PushU32(header, static_cast<uint32_t>(data.size()));
    std::fwrite(header.data(), 1, 4, file);
    std::fwrite(type, 1, 4, file);
    if (!data.empty()) std::fwrite(data.data(), 1, data.size(), file);
    uint32_t crc = Crc32(reinterpret_cast<const uint8_t*>(type), 4, 0);
    if (!data.empty()) crc = Crc32(data.data(), data.size(), crc);
    std::vector<uint8_t> tail;
    PushU32(tail, crc);
    std::fwrite(tail.data(), 1, 4, file);
}

} // namespace

bool WritePNG(const std::string& path, uint32_t width, uint32_t height, const std::vector<uint8_t>& rgba)
{
    if (rgba.size() < static_cast<size_t>(width) * height * 4) return false;

    // Raw scanlines: one filter byte (0 = none) followed by the row.
    std::vector<uint8_t> raw;
    raw.reserve(static_cast<size_t>(height) * (width * 4 + 1));
    for (uint32_t y = 0; y < height; ++y) {
        raw.push_back(0);
        const uint8_t* row = rgba.data() + static_cast<size_t>(y) * width * 4;
        raw.insert(raw.end(), row, row + width * 4);
    }

    // zlib stream made of stored (uncompressed) deflate blocks.
    std::vector<uint8_t> z;
    z.reserve(raw.size() + raw.size() / 65535 * 5 + 16);
    z.push_back(0x78);
    z.push_back(0x01);
    size_t offset = 0;
    uint32_t a = 1, b = 0;
    do {
        size_t n = raw.size() - offset < 65535 ? raw.size() - offset : 65535;
        bool last = offset + n == raw.size();
        z.push_back(last ? 1 : 0);
        z.push_back(static_cast<uint8_t>(n & 0xFF));
        z.push_back(static_cast<uint8_t>(n >> 8));
        z.push_back(static_cast<uint8_t>(~n & 0xFF));
        z.push_back(static_cast<uint8_t>((~n >> 8) & 0xFF));
        z.insert(z.end(), raw.begin() + static_cast<long>(offset), raw.begin() + static_cast<long>(offset + n));
        for (size_t i = 0; i < n; ++i) {
            a = (a + raw[offset + i]) % 65521;
            b = (b + a) % 65521;
        }
        offset += n;
    } while (offset < raw.size());
    PushU32(z, (b << 16) | a);

    FILE* file = std::fopen(path.c_str(), "wb");
    if (!file) return false;
    const uint8_t signature[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    std::fwrite(signature, 1, 8, file);

    std::vector<uint8_t> ihdr;
    PushU32(ihdr, width);
    PushU32(ihdr, height);
    ihdr.push_back(8); // bit depth
    ihdr.push_back(6); // RGBA
    ihdr.push_back(0);
    ihdr.push_back(0);
    ihdr.push_back(0);
    WriteChunk(file, "IHDR", ihdr);
    WriteChunk(file, "IDAT", z);
    WriteChunk(file, "IEND", {});
    return std::fclose(file) == 0;
}

} // namespace ember
