#pragma once

#include "App/Window.h"
#include "Engine/World.h"
#include "Renderer/MeshAsset.h"

#include <memory>
#include <string>

// The FPS range: a first-person player holding the AK-47 from ~/Desktop/Blender, with the
// weapon animated by Ember's port of the two Unity FPS packages (see Engine/Source/Animation).

namespace shooter {

using namespace ember;

struct RangeAssets {
    MeshRef box;
    MeshRef sphere;
    std::shared_ptr<MeshAsset> rifle; // Content/Weapons/AK47.emesh
};

class Player : public Actor {
public:
    // This frame's input; call before World::Tick.
    virtual void SetInput(const InputState& input) = 0;
    // Where to render from, after World::Tick.
    virtual ViewInfo View() const = 0;
    // One line for the window title: ammunition and fire mode.
    virtual std::string Status() const = 0;
};

// Builds the range in `world` and spawns the player at the firing line.
Player* BuildRange(World& world, const RangeAssets& assets);

} // namespace shooter
