#include "Engine/Components.h"

namespace ember {

void StaticMeshComponent::OnRegister()
{
    World* world = GetWorld();
    proxyId_ = world->AllocatePrimitiveId();

    PrimitiveProxy proxy;
    proxy.world = GetOwner()->GetTransform().ToMatrix();
    proxy.mesh = mesh_;
    proxy.baseColor = baseColor_;
    proxy.emissive = emissive_;
    proxy.emissiveLightsScene = emissiveLightsScene_;
    proxy.roughness = roughness_;
    proxy.metallic = metallic_;
    proxy.castShadow = castShadow_;
    uint32_t id = proxyId_;
    world->RenderCommands().Enqueue([id, proxy](RenderScene& scene) { scene.SetPrimitive(id, proxy); });
}

void StaticMeshComponent::SendRenderTransform()
{
    uint32_t id = proxyId_;
    Mat4 matrix = GetOwner()->GetTransform().ToMatrix();
    GetWorld()->RenderCommands().Enqueue([id, matrix](RenderScene& scene) { scene.SetPrimitiveTransform(id, matrix); });
}

void StaticMeshComponent::SetCastShadow(bool castShadow)
{
    castShadow_ = castShadow;
    if (proxyId_ == UINT32_MAX) return; // OnRegister will send it
    uint32_t id = proxyId_;
    GetWorld()->RenderCommands().Enqueue([id, castShadow](RenderScene& scene) {
        if (id < scene.primitives.size()) scene.primitives[id].castShadow = castShadow;
    });
}

void RigidBodyComponent::OnRegister()
{
    World* world = GetWorld();
    const Transform& transform = GetOwner()->GetTransform();
    desc_.position = transform.position;
    desc_.rotation = transform.rotation;
    body_ = world->Physics().CreateBody(desc_);
    world->RegisterBody(this);
}

void PointLightComponent::OnRegister()
{
    World* world = GetWorld();
    proxyId_ = world->AllocatePointLightId();

    PointLightProxy proxy;
    proxy.position = GetOwner()->GetTransform().position;
    proxy.color = color_;
    proxy.intensity = intensity_;
    proxy.radius = radius_;
    uint32_t id = proxyId_;
    world->RenderCommands().Enqueue([id, proxy](RenderScene& scene) { scene.SetPointLight(id, proxy); });
}

void PointLightComponent::SendRenderTransform()
{
    uint32_t id = proxyId_;
    Vec3 position = GetOwner()->GetTransform().position;
    GetWorld()->RenderCommands().Enqueue([id, position](RenderScene& scene) { scene.SetPointLightPosition(id, position); });
}

void DirectionalLightComponent::OnRegister()
{
    SendRenderTransform();
}

void DirectionalLightComponent::SendRenderTransform()
{
    DirectionalLightProxy proxy;
    proxy.direction = Rotate(GetOwner()->GetTransform().rotation, Vec3(0.0f, -1.0f, 0.0f));
    proxy.color = color_;
    proxy.intensity = intensity_;
    GetWorld()->RenderCommands().Enqueue([proxy](RenderScene& scene) { scene.sun = proxy; });
}

} // namespace ember
