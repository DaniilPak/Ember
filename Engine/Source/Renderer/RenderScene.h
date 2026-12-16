#pragma once

#include "Core/Math.h"
#include "Renderer/Mesh.h"

#include <functional>
#include <vector>

// The renderer's own copy of the world. Gameplay objects never appear here; each visible
// component owns a proxy in this scene and changes it only by queueing a command. That keeps
// one clear boundary between game state and render state (and is where a render thread
// will attach later).

namespace ember {

struct PrimitiveProxy {
    Mat4 world;
    MeshRef mesh;
    Vec3 baseColor = Vec3(0.8f);
    Vec3 emissive; // light the surface gives off, on top of what it reflects
    bool emissiveLightsScene = true; // false when a separate light already stands for this glow
    float roughness = 0.6f;
    float metallic = 0.0f;
    bool castShadow = true;
    bool alive = false;
};

struct PointLightProxy {
    Vec3 position;
    Vec3 color = Vec3(1.0f);
    float intensity = 10.0f;
    float radius = 10.0f;
    bool alive = false;
};

struct DirectionalLightProxy {
    Vec3 direction = Vec3(-0.4f, -1.0f, -0.3f); // the way the light travels
    Vec3 color = Vec3(1.0f);
    float intensity = 3.0f;
};

struct SkyProxy {
    Vec3 skyColor = Vec3(0.30f, 0.48f, 0.85f);
    Vec3 groundColor = Vec3(0.32f, 0.30f, 0.28f);
    float intensity = 1.0f;
};

class RenderScene {
public:
    void SetPrimitive(uint32_t id, const PrimitiveProxy& proxy);
    void SetPrimitiveTransform(uint32_t id, const Mat4& world);
    void RemovePrimitive(uint32_t id);

    void SetPointLight(uint32_t id, const PointLightProxy& proxy);
    void SetPointLightPosition(uint32_t id, const Vec3& position);

    std::vector<PrimitiveProxy> primitives;
    std::vector<PointLightProxy> pointLights;
    DirectionalLightProxy sun;
    SkyProxy sky;
};

// Commands recorded on the game side and applied to the scene just before rendering.
class RenderCommandQueue {
public:
    using Command = std::function<void(RenderScene&)>;

    void Enqueue(Command command) { commands_.push_back(std::move(command)); }
    void Flush(RenderScene& scene);
    size_t NumPending() const { return commands_.size(); }

private:
    std::vector<Command> commands_;
};

struct ViewInfo {
    Vec3 position;
    Vec3 target;
    Vec3 up = Vec3(0, 1, 0); // tilt it to roll the view
    float fovY = Radians(55.0f);
    float zNear = 0.1f;
    float zFar = 300.0f;
};

} // namespace ember
