#pragma once

#include "Engine/World.h"

namespace ember {

// Draws a mesh at the owner's transform.
class StaticMeshComponent final : public Component {
public:
    StaticMeshComponent(MeshRef mesh, const Vec3& baseColor, float roughness = 0.6f, float metallic = 0.0f, const Vec3& emissive = Vec3(),
                        bool emissiveLightsScene = true)
        : mesh_(std::move(mesh)), baseColor_(baseColor), emissive_(emissive), roughness_(roughness), metallic_(metallic), emissiveLightsScene_(emissiveLightsScene) {}

    void OnRegister() override;
    void SendRenderTransform() override;

    // Off for things that should not darken the world, such as a first-person weapon.
    void SetCastShadow(bool castShadow);

private:
    MeshRef mesh_;
    Vec3 baseColor_;
    Vec3 emissive_;
    float roughness_;
    float metallic_;
    bool emissiveLightsScene_;
    bool castShadow_ = true;
    uint32_t proxyId_ = UINT32_MAX;
};

// Simulates the owner as a rigid body. The body starts at the owner's transform; after each
// physics update the owner is moved to the body's pose.
class RigidBodyComponent final : public Component {
public:
    explicit RigidBodyComponent(const physics::BodyDesc& desc) : desc_(desc) {}

    void OnRegister() override;

    physics::BodyId Body() const { return body_; }
    bool IsDynamic() const { return desc_.type == physics::BodyType::Dynamic; }

private:
    physics::BodyDesc desc_;
    physics::BodyId body_;
};

class PointLightComponent final : public Component {
public:
    PointLightComponent(const Vec3& color, float intensity, float radius)
        : color_(color), intensity_(intensity), radius_(radius) {}

    void OnRegister() override;
    void SendRenderTransform() override;

private:
    Vec3 color_;
    float intensity_;
    float radius_;
    uint32_t proxyId_ = UINT32_MAX;
};

// The sun. Shines along the owner's local -Y axis.
class DirectionalLightComponent final : public Component {
public:
    DirectionalLightComponent(const Vec3& color, float intensity) : color_(color), intensity_(intensity) {}

    void OnRegister() override;
    void SendRenderTransform() override;

private:
    Vec3 color_;
    float intensity_;
};

} // namespace ember
