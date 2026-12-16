#pragma once

#include "Physics/PhysicsWorld.h"

namespace ember::physics {

struct Body {
    Vec3 x;      // centre of mass
    Quat q;
    Vec3 v;      // linear velocity
    Vec3 w;      // angular velocity, world space

    Vec3 x0;     // pose at the start of the current substep
    Quat q0;
    Vec3 xPrev;  // pose at the start of the current Step (for render interpolation)
    Quat qPrev;

    float invMass = 0.0f;
    Vec3 invInertia; // diagonal of the inverse inertia tensor in body space
    Shape shape;
    float friction = 0.6f;
    float restitution = 0.1f;

    bool isStatic = false;
    bool asleep = false;
    float sleepTimer = 0.0f;

    Vec3 aabbMin;
    Vec3 aabbMax;

    // Static and sleeping bodies behave as if they had infinite mass.
    bool Movable() const { return !isStatic && !asleep; }
};

struct ContactPoint {
    Vec3 rA;             // contact point on body A, in A's local space
    Vec3 rB;             // contact point on body B, in B's local space
    float lambdaN = 0.0f; // total push applied along the normal this substep
    Vec3 lambdaT;         // total sideways (friction) push this substep, world space
    float vnPre = 0.0f;   // normal speed before solving (negative = approaching)
};

struct Manifold {
    uint32_t a = 0;
    uint32_t b = 0;
    Vec3 normal;         // world space, points from B towards A
    ContactPoint points[4];
    int count = 0;
    float friction = 0.0f;
    float restitution = 0.0f;
};

// Fills normal and contact points (not a, b or materials). Contacts are reported while the
// shapes are closer than `margin`, so nearly-touching pairs are known to the solver.
bool Collide(const Body& a, const Body& b, float margin, Manifold& out);

} // namespace ember::physics
