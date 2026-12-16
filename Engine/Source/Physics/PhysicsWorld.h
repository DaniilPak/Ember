#pragma once

#include "Core/Math.h"

#include <cstdint>
#include <utility>
#include <vector>

// Rigid body simulation. One Step() follows the same order as the solver it was modelled on:
// predict positions, find contacts at the predicted positions, correct positions, derive
// velocities from the correction, fix up velocities, then decide what can sleep.

namespace ember::physics {

enum class ShapeType : uint8_t { Sphere, Box };

struct Shape {
    ShapeType type = ShapeType::Box;
    Vec3 halfExtents = Vec3(0.5f); // box
    float radius = 0.5f;           // sphere

    static Shape Box(const Vec3& halfExtents)
    {
        Shape s;
        s.type = ShapeType::Box;
        s.halfExtents = halfExtents;
        return s;
    }
    static Shape Sphere(float radius)
    {
        Shape s;
        s.type = ShapeType::Sphere;
        s.radius = radius;
        return s;
    }
};

enum class BodyType : uint8_t { Static, Dynamic };

struct BodyDesc {
    Shape shape;
    BodyType type = BodyType::Dynamic;
    Vec3 position;
    Quat rotation;
    Vec3 linearVelocity;
    Vec3 angularVelocity;
    float density = 1000.0f; // kg per cubic metre; mass and inertia come from the shape
    float friction = 0.6f;
    float restitution = 0.1f;
};

struct BodyId {
    uint32_t index = UINT32_MAX;
    bool IsValid() const { return index != UINT32_MAX; }
};

struct Pose {
    Vec3 position;
    Quat rotation;
};

struct RayHit {
    BodyId body;
    Vec3 point;
    Vec3 normal;    // surface normal at the hit, facing the ray
    float distance = 0.0f;
};

struct Body;     // internal
struct Manifold; // internal

class PhysicsWorld {
public:
    struct Stats {
        uint32_t bodies = 0;
        uint32_t awakeBodies = 0;
        uint32_t manifolds = 0;
        uint32_t contactPoints = 0;
    };

    PhysicsWorld();
    ~PhysicsWorld();
    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;

    BodyId CreateBody(const BodyDesc& desc);
    size_t NumBodies() const;

    // Advances the simulation by one fixed step.
    void Step(float dt);

    Pose GetPose(BodyId id) const;
    // Blend between the pose before the last Step (alpha 0) and after it (alpha 1).
    Pose GetInterpolatedPose(BodyId id, float alpha) const;
    Vec3 GetLinearVelocity(BodyId id) const;
    Vec3 GetAngularVelocity(BodyId id) const;
    float GetMass(BodyId id) const;
    bool IsAsleep(BodyId id) const;

    void SetLinearVelocity(BodyId id, const Vec3& velocity);
    void ApplyImpulse(BodyId id, const Vec3& impulse); // through the centre of mass
    // An impulse at a world-space point, so it also spins the body (a bullet hitting a box).
    void ApplyImpulseAtPoint(BodyId id, const Vec3& impulse, const Vec3& point);
    void WakeUp(BodyId id);

    // Closest body the ray meets within `maxDistance`, from the current poses. `direction`
    // must be unit length. A ray starting inside a shape does not hit that shape.
    bool RayCast(const Vec3& origin, const Vec3& direction, float maxDistance, RayHit& hit) const;

    const Stats& GetStats() const { return stats_; }

    Vec3 gravity = Vec3(0.0f, -9.81f, 0.0f);

private:
    void SubStep(float h);
    void FindPairs();
    void ComputeLevels();
    void SolvePositions(Manifold& manifold, bool solveFriction, bool shockPropagation);
    void SolveVelocities(Manifold& manifold, float h);
    void UpdateSleeping(float dt);

    std::vector<Body> bodies_;
    std::vector<Manifold> manifolds_;
    std::vector<uint32_t> sortedByMinX_;
    std::vector<std::pair<uint32_t, uint32_t>> pairs_;
    std::vector<uint32_t> islandParent_;
    std::vector<uint32_t> levels_;
    Stats stats_;
};

} // namespace ember::physics
