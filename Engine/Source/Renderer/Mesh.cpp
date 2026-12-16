#include "Renderer/Mesh.h"

#include "Core/Math.h"

#include <vector>

namespace ember {
namespace {

MeshRef Upload(rhi::Device& device, const std::vector<MeshVertex>& vertices, const std::vector<uint32_t>& indices)
{
    auto mesh = std::make_shared<Mesh>();
    mesh->vertexBuffer = device.CreateBuffer(vertices.data(), vertices.size() * sizeof(MeshVertex));
    mesh->indexBuffer = device.CreateBuffer(indices.data(), indices.size() * sizeof(uint32_t));
    mesh->indexCount = static_cast<uint32_t>(indices.size());
    return mesh;
}

} // namespace

MeshRef MakeBoxMesh(rhi::Device& device)
{
    std::vector<MeshVertex> vertices;
    std::vector<uint32_t> indices;

    // One quad per face, counter-clockwise seen from outside.
    const Vec3 normals[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (const Vec3& n : normals) {
        Vec3 u = std::fabs(n.y) > 0.5f ? Vec3(1, 0, 0) : Vec3(0, 1, 0);
        Vec3 v = Cross(n, u);
        u = Cross(v, n);
        const Vec3 corners[4] = {n - u - v, n + u - v, n + u + v, n - u + v};
        uint32_t base = static_cast<uint32_t>(vertices.size());
        for (const Vec3& c : corners) {
            Vec3 p = c * 0.5f;
            vertices.push_back({{p.x, p.y, p.z}, {n.x, n.y, n.z}});
        }
        const uint32_t quad[6] = {0, 1, 2, 0, 2, 3};
        for (uint32_t i : quad) indices.push_back(base + i);
    }
    MeshRef mesh = Upload(device, vertices, indices);
    mesh->shape = TraceShape::Box;
    return mesh;
}

MeshRef MakeSphereMesh(rhi::Device& device, uint32_t segments)
{
    std::vector<MeshVertex> vertices;
    std::vector<uint32_t> indices;
    uint32_t rings = segments / 2;

    for (uint32_t r = 0; r <= rings; ++r) {
        float phi = kPi * static_cast<float>(r) / static_cast<float>(rings); // 0 at +Y
        for (uint32_t s = 0; s <= segments; ++s) {
            float theta = 2.0f * kPi * static_cast<float>(s) / static_cast<float>(segments);
            Vec3 n(std::sin(phi) * std::cos(theta), std::cos(phi), std::sin(phi) * std::sin(theta));
            Vec3 p = n * 0.5f;
            vertices.push_back({{p.x, p.y, p.z}, {n.x, n.y, n.z}});
        }
    }
    uint32_t stride = segments + 1;
    for (uint32_t r = 0; r < rings; ++r) {
        for (uint32_t s = 0; s < segments; ++s) {
            uint32_t a = r * stride + s;
            uint32_t b = a + stride;
            indices.insert(indices.end(), {a, a + 1, b, a + 1, b + 1, b});
        }
    }
    MeshRef mesh = Upload(device, vertices, indices);
    mesh->shape = TraceShape::Sphere;
    return mesh;
}

} // namespace ember
