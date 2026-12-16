#pragma once

#include "RHI/RHI.h"

#include <memory>

namespace ember {

struct MeshVertex {
    float position[3];
    float normal[3];
};

// The exact shape a mesh stands for, so rays can be traced against it analytically.
enum class TraceShape : uint8_t { None, Box, Sphere };

struct Mesh {
    rhi::BufferRef vertexBuffer;
    rhi::BufferRef indexBuffer;
    uint32_t indexCount = 0;
    TraceShape shape = TraceShape::None;
};

using MeshRef = std::shared_ptr<Mesh>;

// Unit cube centred on the origin (side length 1).
MeshRef MakeBoxMesh(rhi::Device& device);
// Sphere of diameter 1 centred on the origin.
MeshRef MakeSphereMesh(rhi::Device& device, uint32_t segments = 32);

} // namespace ember
