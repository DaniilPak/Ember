#pragma once

#include "Core/Math.h"
#include "Physics/PhysicsWorld.h"
#include "Renderer/RenderScene.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

// Gameplay layer: a World owns Actors, Actors own Components. Each frame the world ticks
// them in fixed groups around the physics step:
//
//   PrePhysics -> [physics steps] -> DuringPhysics -> [poses copied to actors]
//              -> PostPhysics -> PostUpdateWork -> [transforms sent to the render scene]

namespace ember {

class Actor;
class World;
class RigidBodyComponent;

enum class TickGroup : uint8_t {
    PrePhysics,     // input and forces that the coming physics step should see
    DuringPhysics,  // work that needs neither this frame's physics input nor its result
    PostPhysics,    // anything that reads where bodies ended up
    PostUpdateWork, // last word: cameras, effects that follow final positions
    Count,
};

const char* ToString(TickGroup group);

class Component {
public:
    virtual ~Component() = default;

    // Called once the component belongs to an actor that is in a world.
    virtual void OnRegister() {}
    virtual void Tick(float deltaSeconds) {}
    // Called at the end of a frame in which the owner moved.
    virtual void SendRenderTransform() {}

    Actor* GetOwner() const { return owner_; }
    World* GetWorld() const;

    bool tickEnabled = false;
    TickGroup tickGroup = TickGroup::PrePhysics;

private:
    friend class Actor;
    Actor* owner_ = nullptr;
};

class Actor {
public:
    virtual ~Actor() = default;

    virtual void BeginPlay() {}
    virtual void Tick(float deltaSeconds) {}

    template <typename T, typename... Args>
    T* AddComponent(Args&&... args)
    {
        auto component = std::make_unique<T>(std::forward<Args>(args)...);
        T* raw = component.get();
        raw->owner_ = this;
        components_.push_back(std::move(component));
        if (world_) raw->OnRegister();
        return raw;
    }

    World* GetWorld() const { return world_; }
    const Transform& GetTransform() const { return transform_; }
    void SetTransform(const Transform& transform);
    void SetPosition(const Vec3& position);
    void SetRotation(const Quat& rotation);

    std::string name;
    bool tickEnabled = false;
    TickGroup tickGroup = TickGroup::PrePhysics;

private:
    friend class World;
    World* world_ = nullptr;
    Transform transform_;
    bool renderTransformDirty_ = false;
    std::vector<std::unique_ptr<Component>> components_;
};

class World {
public:
    World();
    ~World();
    World(const World&) = delete;
    World& operator=(const World&) = delete;

    template <typename T = Actor, typename... Args>
    T* SpawnActor(const Transform& transform, Args&&... args)
    {
        auto actor = std::make_unique<T>(std::forward<Args>(args)...);
        T* raw = actor.get();
        actors_.push_back(std::move(actor));
        FinishSpawn(raw, transform);
        return raw;
    }

    // Advances the world by one frame.
    void Tick(float deltaSeconds);

    physics::PhysicsWorld& Physics() { return physics_; }
    // Game code never touches the scene directly; it queues commands.
    RenderCommandQueue& RenderCommands() { return renderCommands_; }
    // For the rendering side only: applies queued commands and returns the scene to draw.
    const RenderScene& SyncRenderScene();

    uint32_t AllocatePrimitiveId() { return nextPrimitiveId_++; }
    uint32_t AllocatePointLightId() { return nextPointLightId_++; }
    void RegisterBody(RigidBodyComponent* body) { bodies_.push_back(body); }

    double TimeSeconds() const { return time_; }
    uint64_t FrameIndex() const { return frame_; }
    size_t NumActors() const { return actors_.size(); }
    int LastPhysicsSteps() const { return lastPhysicsSteps_; }

    float fixedTimeStep = 1.0f / 60.0f;
    int maxPhysicsStepsPerFrame = 4;

private:
    void FinishSpawn(Actor* actor, const Transform& transform);
    void RunTickGroup(TickGroup group, float deltaSeconds);
    void StepPhysics(float deltaSeconds);
    void SyncPhysicsToActors();
    void SendRenderUpdates();

    std::vector<std::unique_ptr<Actor>> actors_;
    std::vector<RigidBodyComponent*> bodies_;
    physics::PhysicsWorld physics_;
    RenderScene scene_;
    RenderCommandQueue renderCommands_;
    uint32_t nextPrimitiveId_ = 0;
    uint32_t nextPointLightId_ = 0;
    double time_ = 0.0;
    uint64_t frame_ = 0;
    float physicsAccumulator_ = 0.0f;
    int lastPhysicsSteps_ = 0;
};

} // namespace ember
