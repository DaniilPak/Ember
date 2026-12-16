#pragma once

#include "Core/Math.h"
#include "Renderer/Mesh.h"

#include <memory>
#include <string>
#include <vector>

// A model exported from a content tool (see Tools/ExportWeapon.py): several meshes, each with
// one flat material and the name of the part it belongs to, plus named points ("sockets")
// that game code attaches effects and animation to. Parts that move on their own (a gun's
// bolt, its magazine) are separate so each can be drawn at its own transform.

namespace ember {

struct MeshSection {
    std::string part;
    MeshRef mesh;
    Vec3 baseColor;
    float roughness = 0.6f;
    float metallic = 0.0f;
    uint32_t vertexCount = 0;
};

struct MeshSocket {
    std::string name;
    Vec3 position;
};

struct MeshAsset {
    std::vector<MeshSection> sections;
    std::vector<MeshSocket> sockets;

    // The socket's position, or `fallback` if the asset has none by that name.
    Vec3 Socket(const char* name, const Vec3& fallback = Vec3()) const;
    bool HasPart(const char* part) const;
};

// Reads an .emesh file and uploads its meshes. Returns null (and logs why) on failure.
std::shared_ptr<MeshAsset> LoadMeshAsset(rhi::Device& device, const std::string& path);

// Parses an .emesh file without a device, for tools and tests. Meshes are left null.
std::shared_ptr<MeshAsset> ParseMeshAsset(const std::string& bytes, std::vector<std::vector<MeshVertex>>* vertices = nullptr,
                                          std::vector<std::vector<uint32_t>>* indices = nullptr);

} // namespace ember
