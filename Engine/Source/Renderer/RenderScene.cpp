#include "Renderer/RenderScene.h"

namespace ember {

void RenderScene::SetPrimitive(uint32_t id, const PrimitiveProxy& proxy)
{
    if (id >= primitives.size()) primitives.resize(id + 1);
    primitives[id] = proxy;
    primitives[id].alive = true;
}

void RenderScene::SetPrimitiveTransform(uint32_t id, const Mat4& world)
{
    if (id < primitives.size() && primitives[id].alive) primitives[id].world = world;
}

void RenderScene::RemovePrimitive(uint32_t id)
{
    if (id < primitives.size()) primitives[id] = PrimitiveProxy();
}

void RenderScene::SetPointLight(uint32_t id, const PointLightProxy& proxy)
{
    if (id >= pointLights.size()) pointLights.resize(id + 1);
    pointLights[id] = proxy;
    pointLights[id].alive = true;
}

void RenderScene::SetPointLightPosition(uint32_t id, const Vec3& position)
{
    if (id < pointLights.size() && pointLights[id].alive) pointLights[id].position = position;
}

void RenderCommandQueue::Flush(RenderScene& scene)
{
    // Commands may queue further commands; those run in the same flush.
    for (size_t i = 0; i < commands_.size(); ++i) {
        Command command = std::move(commands_[i]);
        command(scene);
    }
    commands_.clear();
}

} // namespace ember
