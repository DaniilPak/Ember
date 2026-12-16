#include "Renderer/MeshAsset.h"

#include "Core/Log.h"
#include "Core/Platform.h"

#include <cstring>

namespace ember {
namespace {

// Bounds-checked little-endian reader over the file's bytes.
struct Reader {
    const std::string& bytes;
    size_t at = 0;
    bool ok = true;

    bool Take(void* out, size_t size)
    {
        if (!ok || at + size > bytes.size()) return ok = false;
        std::memcpy(out, bytes.data() + at, size);
        at += size;
        return true;
    }
    uint32_t U32()
    {
        uint32_t v = 0;
        Take(&v, sizeof(v));
        return v;
    }
    float F32()
    {
        float v = 0.0f;
        Take(&v, sizeof(v));
        return v;
    }
    Vec3 V3()
    {
        float x = F32(), y = F32(), z = F32();
        return Vec3(x, y, z);
    }
    std::string Str()
    {
        uint8_t length = 0;
        Take(&length, 1);
        std::string s(length, '\0');
        if (length) Take(s.data(), length);
        return s;
    }
};

constexpr uint32_t kVersion = 1;

} // namespace

Vec3 MeshAsset::Socket(const char* name, const Vec3& fallback) const
{
    for (const MeshSocket& socket : sockets) {
        if (socket.name == name) return socket.position;
    }
    return fallback;
}

bool MeshAsset::HasPart(const char* part) const
{
    for (const MeshSection& section : sections) {
        if (section.part == part) return true;
    }
    return false;
}

std::shared_ptr<MeshAsset> ParseMeshAsset(const std::string& bytes, std::vector<std::vector<MeshVertex>>* vertices,
                                          std::vector<std::vector<uint32_t>>* indices)
{
    Reader in{bytes};
    char magic[4] = {};
    in.Take(magic, 4);
    if (!in.ok || std::memcmp(magic, "EMSH", 4) != 0 || in.U32() != kVersion) return nullptr;

    auto asset = std::make_shared<MeshAsset>();
    const uint32_t sectionCount = in.U32();
    for (uint32_t s = 0; s < sectionCount && in.ok; ++s) {
        MeshSection section;
        section.part = in.Str();
        section.baseColor = in.V3();
        section.roughness = in.F32();
        section.metallic = in.F32();
        const uint32_t vertexCount = in.U32();
        const uint32_t indexCount = in.U32();
        // Reject counts the remaining bytes cannot hold before allocating for them.
        const size_t need = static_cast<size_t>(vertexCount) * sizeof(MeshVertex) + static_cast<size_t>(indexCount) * sizeof(uint32_t);
        if (!in.ok || need > bytes.size() - in.at || indexCount % 3 != 0) return nullptr;
        std::vector<MeshVertex> v(vertexCount);
        std::vector<uint32_t> i(indexCount);
        in.Take(v.data(), v.size() * sizeof(MeshVertex));
        in.Take(i.data(), i.size() * sizeof(uint32_t));
        for (uint32_t index : i) {
            if (index >= vertexCount) return nullptr;
        }
        section.vertexCount = vertexCount;
        asset->sections.push_back(std::move(section));
        if (vertices) vertices->push_back(std::move(v));
        if (indices) indices->push_back(std::move(i));
    }
    const uint32_t socketCount = in.U32();
    for (uint32_t s = 0; s < socketCount && in.ok; ++s) {
        MeshSocket socket;
        socket.name = in.Str();
        socket.position = in.V3();
        asset->sockets.push_back(std::move(socket));
    }
    return in.ok ? asset : nullptr;
}

std::shared_ptr<MeshAsset> LoadMeshAsset(rhi::Device& device, const std::string& path)
{
    std::string bytes;
    if (!ReadTextFile(path, bytes)) {
        EMBER_ERROR(Renderer, "cannot read %s", path.c_str());
        return nullptr;
    }
    std::vector<std::vector<MeshVertex>> vertices;
    std::vector<std::vector<uint32_t>> indices;
    std::shared_ptr<MeshAsset> asset = ParseMeshAsset(bytes, &vertices, &indices);
    if (!asset) {
        EMBER_ERROR(Renderer, "%s is not a valid mesh file", path.c_str());
        return nullptr;
    }
    for (size_t s = 0; s < asset->sections.size(); ++s) {
        auto mesh = std::make_shared<Mesh>();
        mesh->vertexBuffer = device.CreateBuffer(vertices[s].data(), vertices[s].size() * sizeof(MeshVertex));
        mesh->indexBuffer = device.CreateBuffer(indices[s].data(), indices[s].size() * sizeof(uint32_t));
        mesh->indexCount = static_cast<uint32_t>(indices[s].size());
        asset->sections[s].mesh = std::move(mesh);
    }
    return asset;
}

} // namespace ember
