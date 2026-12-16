#include "Engine/World.h"

#include "Engine/Components.h"

#include <algorithm>

namespace ember {

const char* ToString(TickGroup group)
{
    switch (group) {
    case TickGroup::PrePhysics: return "PrePhysics";
    case TickGroup::DuringPhysics: return "DuringPhysics";
    case TickGroup::PostPhysics: return "PostPhysics";
    case TickGroup::PostUpdateWork: return "PostUpdateWork";
    case TickGroup::Count: break;
    }
    return "?";
}

World* Component::GetWorld() const
{
    return owner_ ? owner_->GetWorld() : nullptr;
}

void Actor::SetTransform(const Transform& transform)
{
    transform_ = transform;
    renderTransformDirty_ = true;
}

void Actor::SetPosition(const Vec3& position)
{
    transform_.position = position;
    renderTransformDirty_ = true;
}

void Actor::SetRotation(const Quat& rotation)
{
    transform_.rotation = rotation;
    renderTransformDirty_ = true;
}

World::World() = default;
World::~World() = default;

void World::FinishSpawn(Actor* actor, const Transform& transform)
{
    actor->world_ = this;
    actor->transform_ = transform;
    // Components created in the actor's constructor could not register then: the actor had
    // no world yet. Index loop because registering may add more components.
    for (size_t i = 0; i < actor->components_.size(); ++i) actor->components_[i]->OnRegister();
    actor->BeginPlay();
}

void World::Tick(float deltaSeconds)
{
    time_ += deltaSeconds;
    ++frame_;

    RunTickGroup(TickGroup::PrePhysics, deltaSeconds);
    StepPhysics(deltaSeconds);
    RunTickGroup(TickGroup::DuringPhysics, deltaSeconds);
    SyncPhysicsToActors();
    RunTickGroup(TickGroup::PostPhysics, deltaSeconds);
    RunTickGroup(TickGroup::PostUpdateWork, deltaSeconds);
    SendRenderUpdates();
}

void World::RunTickGroup(TickGroup group, float deltaSeconds)
{
    // Actors spawned while a group runs are not ticked in that group; they join from the
    // next group on. Indices, not iterators: ticking may spawn actors or add components.
    const size_t actorCount = actors_.size();
    for (size_t i = 0; i < actorCount; ++i) {
        Actor* actor = actors_[i].get();
        if (actor->tickEnabled && actor->tickGroup == group) actor->Tick(deltaSeconds);

        const size_t componentCount = actor->components_.size();
        for (size_t c = 0; c < componentCount; ++c) {
            Component* component = actor->components_[c].get();
            if (component->tickEnabled && component->tickGroup == group) component->Tick(deltaSeconds);
        }
    }
}

// Physics always advances in fixed steps. Whatever time is left over is kept and used to
// blend between the last two physics poses, so motion stays smooth at any frame rate.
void World::StepPhysics(float deltaSeconds)
{
    physicsAccumulator_ += std::min(deltaSeconds, 0.25f);
    lastPhysicsSteps_ = 0;
    while (physicsAccumulator_ >= fixedTimeStep && lastPhysicsSteps_ < maxPhysicsStepsPerFrame) {
        physics_.Step(fixedTimeStep);
        physicsAccumulator_ -= fixedTimeStep;
        ++lastPhysicsSteps_;
    }
    // If the frame was too slow to catch up, drop the backlog instead of spiralling.
    if (physicsAccumulator_ >= fixedTimeStep) physicsAccumulator_ = 0.0f;
}

void World::SyncPhysicsToActors()
{
    float alpha = Clamp(physicsAccumulator_ / fixedTimeStep, 0.0f, 1.0f);
    for (RigidBodyComponent* body : bodies_) {
        if (!body->IsDynamic()) continue;
        physics::Pose pose = physics_.GetInterpolatedPose(body->Body(), alpha);
        Actor* owner = body->GetOwner();
        const Transform& current = owner->GetTransform();
        bool moved = LengthSq(pose.position - current.position) > 1e-12f ||
                     std::fabs(pose.rotation.x - current.rotation.x) + std::fabs(pose.rotation.y - current.rotation.y) +
                             std::fabs(pose.rotation.z - current.rotation.z) + std::fabs(pose.rotation.w - current.rotation.w) > 1e-7f;
        if (!moved) continue; // sleeping bodies cost nothing on the render side
        Transform t = current;
        t.position = pose.position;
        t.rotation = pose.rotation;
        owner->SetTransform(t);
    }
}

void World::SendRenderUpdates()
{
    for (auto& actor : actors_) {
        if (!actor->renderTransformDirty_) continue;
        actor->renderTransformDirty_ = false;
        for (auto& component : actor->components_) component->SendRenderTransform();
    }
}

const RenderScene& World::SyncRenderScene()
{
    renderCommands_.Flush(scene_);
    return scene_;
}

} // namespace ember
