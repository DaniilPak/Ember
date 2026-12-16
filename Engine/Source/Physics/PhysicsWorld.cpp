#include "Physics/PhysicsWorld.h"

#include "Core/CVar.h"
#include "Core/Log.h"
#include "Physics/PhysicsInternal.h"

#include <algorithm>

namespace ember::physics {

static TCVar<int> CVarSubSteps("p.SubSteps", 2, "Substeps per fixed physics step.");
static TCVar<int> CVarPositionIterations("p.PositionIterations", 8, "Position solver passes per substep.");
static TCVar<int> CVarFrictionIterations("p.FrictionIterations", 4, "How many of the last position passes also solve friction.");
static TCVar<float> CVarFrictionStiffness("p.FrictionStiffness", 0.5f, "Fraction of the remaining slip that one friction pass removes.");
static TCVar<int> CVarShockIterations("p.ShockPropagationIterations", 3, "How many of the last position passes treat supporting bodies as heavier.");
static TCVar<float> CVarShockInvMassScale("p.ShockPropagationInvMassScale", 0.25f, "Inverse-mass scale given to the supporting body during shock propagation passes.");
static TCVar<int> CVarVelocityIterations("p.VelocityIterations", 1, "Velocity solver passes per substep.");
static TCVar<float> CVarContactMargin("p.ContactMargin", 0.01f, "Shapes closer than this (metres) already produce contacts.");
static TCVar<float> CVarLinearDamping("p.LinearDamping", 0.02f, "Fraction of linear velocity lost per second.");
static TCVar<float> CVarAngularDamping("p.AngularDamping", 0.05f, "Fraction of angular velocity lost per second.");
static TCVar<bool> CVarAllowSleep("p.AllowSleep", true, "Let resting groups of bodies stop simulating.");
static TCVar<float> CVarSleepTime("p.SleepTime", 0.5f, "Seconds a group must stay slow before it sleeps.");
static TCVar<float> CVarSleepLinear("p.SleepLinearThreshold", 0.08f, "Linear speed (m/s) below which a body counts as resting.");
static TCVar<float> CVarSleepAngular("p.SleepAngularThreshold", 0.12f, "Angular speed (rad/s) below which a body counts as resting.");

namespace {

inline Vec3 InvInertiaMul(const Body& b, const Vec3& v)
{
    return Rotate(b.q, Mul(InvRotate(b.q, v), b.invInertia));
}

// Inverse mass a body presents to a push at offset r along direction n.
// `scale` multiplies the body's inverse mass and inertia (1 = unchanged, 0 = immovable).
inline float EffectiveInvMass(const Body& b, const Vec3& r, const Vec3& n, float scale = 1.0f)
{
    if (!b.Movable()) return 0.0f;
    Vec3 rn = Cross(r, n);
    return (b.invMass + Dot(rn, InvInertiaMul(b, rn))) * scale;
}

inline void ApplyPositionImpulse(Body& b, const Vec3& r, const Vec3& p, float scale = 1.0f)
{
    if (!b.Movable()) return;
    b.x += p * (b.invMass * scale);
    Vec3 dTheta = InvInertiaMul(b, Cross(r, p)) * scale;
    Quat dq = Quat(dTheta.x, dTheta.y, dTheta.z, 0.0f) * b.q;
    b.q = Normalize(Quat(b.q.x + 0.5f * dq.x, b.q.y + 0.5f * dq.y, b.q.z + 0.5f * dq.z, b.q.w + 0.5f * dq.w));
}

inline void ApplyVelocityImpulse(Body& b, const Vec3& r, const Vec3& j)
{
    if (!b.Movable()) return;
    b.v += j * b.invMass;
    b.w += InvInertiaMul(b, Cross(r, j));
}

inline Vec3 PointVelocity(const Body& b, const Vec3& r)
{
    return b.v + Cross(b.w, r);
}

void UpdateAabb(Body& b, float margin)
{
    Vec3 extent;
    if (b.shape.type == ShapeType::Sphere) {
        extent = Vec3(b.shape.radius);
    } else {
        Vec3 ax = Abs(Rotate(b.q, Vec3(1, 0, 0))) * b.shape.halfExtents.x;
        Vec3 ay = Abs(Rotate(b.q, Vec3(0, 1, 0))) * b.shape.halfExtents.y;
        Vec3 az = Abs(Rotate(b.q, Vec3(0, 0, 1))) * b.shape.halfExtents.z;
        extent = ax + ay + az;
    }
    extent += Vec3(margin);
    b.aabbMin = b.x - extent;
    b.aabbMax = b.x + extent;
}

uint32_t FindRoot(std::vector<uint32_t>& parent, uint32_t i)
{
    while (parent[i] != i) {
        parent[i] = parent[parent[i]];
        i = parent[i];
    }
    return i;
}

} // namespace

PhysicsWorld::PhysicsWorld() = default;
PhysicsWorld::~PhysicsWorld() = default;

size_t PhysicsWorld::NumBodies() const { return bodies_.size(); }

BodyId PhysicsWorld::CreateBody(const BodyDesc& desc)
{
    Body b;
    b.x = b.x0 = b.xPrev = desc.position;
    b.q = b.q0 = b.qPrev = Normalize(desc.rotation);
    b.shape = desc.shape;
    b.friction = desc.friction;
    b.restitution = desc.restitution;
    b.isStatic = desc.type == BodyType::Static;

    if (!b.isStatic) {
        b.v = desc.linearVelocity;
        b.w = desc.angularVelocity;
        float mass;
        Vec3 inertia;
        if (desc.shape.type == ShapeType::Sphere) {
            float r = desc.shape.radius;
            mass = desc.density * (4.0f / 3.0f) * kPi * r * r * r;
            inertia = Vec3(0.4f * mass * r * r);
        } else {
            Vec3 h = desc.shape.halfExtents;
            mass = desc.density * 8.0f * h.x * h.y * h.z;
            inertia = Vec3(h.y * h.y + h.z * h.z, h.x * h.x + h.z * h.z, h.x * h.x + h.y * h.y) * (mass / 3.0f);
        }
        EMBER_CHECK(mass > 0.0f);
        b.invMass = 1.0f / mass;
        b.invInertia = Vec3(1.0f / inertia.x, 1.0f / inertia.y, 1.0f / inertia.z);
    }

    UpdateAabb(b, CVarContactMargin.Get());
    bodies_.push_back(b);
    return BodyId{static_cast<uint32_t>(bodies_.size() - 1)};
}

Pose PhysicsWorld::GetPose(BodyId id) const
{
    const Body& b = bodies_[id.index];
    return {b.x, b.q};
}

Pose PhysicsWorld::GetInterpolatedPose(BodyId id, float alpha) const
{
    const Body& b = bodies_[id.index];
    return {Lerp(b.xPrev, b.x, alpha), Nlerp(b.qPrev, b.q, alpha)};
}

Vec3 PhysicsWorld::GetLinearVelocity(BodyId id) const { return bodies_[id.index].v; }
Vec3 PhysicsWorld::GetAngularVelocity(BodyId id) const { return bodies_[id.index].w; }
bool PhysicsWorld::IsAsleep(BodyId id) const { return bodies_[id.index].asleep; }

float PhysicsWorld::GetMass(BodyId id) const
{
    const Body& b = bodies_[id.index];
    return b.invMass > 0.0f ? 1.0f / b.invMass : 0.0f;
}

void PhysicsWorld::WakeUp(BodyId id)
{
    Body& b = bodies_[id.index];
    b.asleep = false;
    b.sleepTimer = 0.0f;
}

void PhysicsWorld::SetLinearVelocity(BodyId id, const Vec3& velocity)
{
    Body& b = bodies_[id.index];
    if (b.isStatic) return;
    b.v = velocity;
    WakeUp(id);
}

void PhysicsWorld::ApplyImpulse(BodyId id, const Vec3& impulse)
{
    Body& b = bodies_[id.index];
    if (b.isStatic) return;
    b.v += impulse * b.invMass;
    WakeUp(id);
}

void PhysicsWorld::ApplyImpulseAtPoint(BodyId id, const Vec3& impulse, const Vec3& point)
{
    Body& b = bodies_[id.index];
    if (b.isStatic) return;
    b.v += impulse * b.invMass;
    b.w += InvInertiaMul(b, Cross(point - b.x, impulse));
    WakeUp(id);
}

bool PhysicsWorld::RayCast(const Vec3& origin, const Vec3& direction, float maxDistance, RayHit& hit) const
{
    bool found = false;
    float best = maxDistance;
    for (uint32_t i = 0; i < bodies_.size(); ++i) {
        const Body& b = bodies_[i];
        float t = 0.0f;
        Vec3 normal;
        if (b.shape.type == ShapeType::Sphere) {
            Vec3 m = origin - b.x;
            float c = Dot(m, m) - b.shape.radius * b.shape.radius;
            float half = Dot(m, direction);
            if (c <= 0.0f || half > 0.0f) continue; // starts inside, or points away
            float disc = half * half - c;
            if (disc < 0.0f) continue;
            t = -half - std::sqrt(disc);
            normal = Normalize(m + direction * t);
        } else {
            // Slab test in the box's own frame; the last slab entered gives the face hit.
            Vec3 o = InvRotate(b.q, origin - b.x), d = InvRotate(b.q, direction);
            float tNear = -1e30f, tFar = 1e30f;
            int axis = -1;
            float side = 1.0f;
            bool miss = false;
            for (int k = 0; k < 3 && !miss; ++k) {
                const float h = b.shape.halfExtents[k];
                if (std::fabs(d[k]) < 1e-9f) {
                    miss = o[k] < -h || o[k] > h;
                    continue;
                }
                float t0 = (-h - o[k]) / d[k], t1 = (h - o[k]) / d[k];
                float enterSide = -1.0f; // through the face at -h
                if (t0 > t1) {
                    std::swap(t0, t1);
                    enterSide = 1.0f;
                }
                if (t0 > tNear) {
                    tNear = t0;
                    axis = k;
                    side = enterSide;
                }
                tFar = Min(tFar, t1);
                miss = tNear > tFar;
            }
            if (miss || axis < 0 || tNear < 0.0f) continue;
            t = tNear;
            Vec3 local;
            local[axis] = side;
            normal = Rotate(b.q, local);
        }
        if (t < best) {
            best = t;
            found = true;
            hit.body = BodyId{i};
            hit.distance = t;
            hit.point = origin + direction * t;
            hit.normal = normal;
        }
    }
    return found;
}

void PhysicsWorld::Step(float dt)
{
    for (Body& b : bodies_) {
        b.xPrev = b.x;
        b.qPrev = b.q;
    }

    int subSteps = std::max(1, CVarSubSteps.Get());
    float h = dt / static_cast<float>(subSteps);
    for (int i = 0; i < subSteps; ++i) SubStep(h);

    UpdateSleeping(dt);

    stats_ = Stats();
    stats_.bodies = static_cast<uint32_t>(bodies_.size());
    for (const Body& b : bodies_) {
        if (b.Movable()) ++stats_.awakeBodies;
    }
    stats_.manifolds = static_cast<uint32_t>(manifolds_.size());
    for (const Manifold& m : manifolds_) stats_.contactPoints += static_cast<uint32_t>(m.count);
}

void PhysicsWorld::SubStep(float h)
{
    const float margin = CVarContactMargin.Get();
    const float linearDamp = 1.0f / (1.0f + h * CVarLinearDamping.Get());
    const float angularDamp = 1.0f / (1.0f + h * CVarAngularDamping.Get());

    // 1. Predict: apply gravity, then move every awake body to where its velocity takes it.
    for (Body& b : bodies_) {
        b.x0 = b.x;
        b.q0 = b.q;
        if (!b.Movable()) continue;
        b.v = (b.v + gravity * h) * linearDamp;
        b.w = b.w * angularDamp;
        b.x += b.v * h;
        Quat dq = Quat(b.w.x, b.w.y, b.w.z, 0.0f) * b.q;
        float k = 0.5f * h;
        b.q = Normalize(Quat(b.q.x + k * dq.x, b.q.y + k * dq.y, b.q.z + k * dq.z, b.q.w + k * dq.w));
        UpdateAabb(b, margin);
    }

    // 2. Detect contacts at the predicted poses.
    FindPairs();
    manifolds_.clear();
    for (const auto& pair : pairs_) {
        Manifold m;
        const Body& a = bodies_[pair.first];
        const Body& b = bodies_[pair.second];
        if (!Collide(a, b, margin, m) || m.count == 0) continue;
        m.a = pair.first;
        m.b = pair.second;
        m.friction = 0.5f * (a.friction + b.friction);
        m.restitution = std::max(a.restitution, b.restitution);
        for (int i = 0; i < m.count; ++i) {
            Vec3 rA = Rotate(a.q, m.points[i].rA);
            Vec3 rB = Rotate(b.q, m.points[i].rB);
            m.points[i].vnPre = Dot(m.normal, PointVelocity(a, rA) - PointVelocity(b, rB));
        }
        manifolds_.push_back(m);
    }

    // 3. Solve positions: push penetrating contact points apart and hold them with static friction.
    //    The last few passes also solve friction, and the very last ones use shock
    //    propagation: the body nearer the ground is made heavier so corrections travel up a
    //    stack instead of sloshing back and forth inside it.
    ComputeLevels();
    int positionIterations = std::max(1, CVarPositionIterations.Get());
    for (int it = 0; it < positionIterations; ++it) {
        bool friction = it >= positionIterations - CVarFrictionIterations.Get();
        bool shock = it >= positionIterations - CVarShockIterations.Get();
        for (Manifold& m : manifolds_) SolvePositions(m, friction, shock);
    }

    // 4. Velocities are whatever moved each body from its start pose to its solved pose.
    for (Body& b : bodies_) {
        if (!b.Movable()) continue;
        b.v = (b.x - b.x0) / h;
        Quat dq = b.q * Conjugate(b.q0);
        Vec3 w = Vec3(dq.x, dq.y, dq.z) * (2.0f / h);
        b.w = dq.w >= 0.0f ? w : -w;
    }

    // 5. Solve velocities: sliding friction and bounce.
    int velocityIterations = std::max(1, CVarVelocityIterations.Get());
    for (int it = 0; it < velocityIterations; ++it) {
        for (Manifold& m : manifolds_) SolveVelocities(m, h);
    }
}

// Sweep and prune along X: sort by the low edge of each bounding box, then only compare
// boxes whose X ranges overlap.
void PhysicsWorld::FindPairs()
{
    sortedByMinX_.resize(bodies_.size());
    for (uint32_t i = 0; i < bodies_.size(); ++i) sortedByMinX_[i] = i;
    std::sort(sortedByMinX_.begin(), sortedByMinX_.end(), [this](uint32_t l, uint32_t r) {
        float lx = bodies_[l].aabbMin.x, rx = bodies_[r].aabbMin.x;
        return lx < rx || (lx == rx && l < r);
    });

    pairs_.clear();
    for (size_t i = 0; i < sortedByMinX_.size(); ++i) {
        uint32_t ia = sortedByMinX_[i];
        const Body& a = bodies_[ia];
        for (size_t j = i + 1; j < sortedByMinX_.size(); ++j) {
            uint32_t ib = sortedByMinX_[j];
            const Body& b = bodies_[ib];
            if (b.aabbMin.x > a.aabbMax.x) break;
            if (!a.Movable() && !b.Movable()) continue;
            if (a.aabbMin.y > b.aabbMax.y || b.aabbMin.y > a.aabbMax.y) continue;
            if (a.aabbMin.z > b.aabbMax.z || b.aabbMin.z > a.aabbMax.z) continue;
            pairs_.emplace_back(std::min(ia, ib), std::max(ia, ib));
        }
    }
    // Stable order keeps the simulation deterministic from run to run.
    std::sort(pairs_.begin(), pairs_.end());
}

// Level = how many contacts away a body is from something immovable (0 for static or
// sleeping bodies). Shock propagation uses it to tell which body of a pair is the support.
void PhysicsWorld::ComputeLevels()
{
    constexpr uint32_t kUnreached = UINT32_MAX;
    levels_.resize(bodies_.size());
    for (size_t i = 0; i < bodies_.size(); ++i) levels_[i] = bodies_[i].Movable() ? kUnreached : 0;

    bool changed = true;
    while (changed) {
        changed = false;
        for (const Manifold& m : manifolds_) {
            uint32_t& la = levels_[m.a];
            uint32_t& lb = levels_[m.b];
            if (la != kUnreached && la + 1 < lb) {
                lb = la + 1;
                changed = true;
            }
            if (lb != kUnreached && lb + 1 < la) {
                la = lb + 1;
                changed = true;
            }
        }
    }
}

void PhysicsWorld::SolvePositions(Manifold& m, bool solveFriction, bool shockPropagation)
{
    Body& a = bodies_[m.a];
    Body& b = bodies_[m.b];
    const Vec3 n = m.normal;

    float scaleA = 1.0f, scaleB = 1.0f;
    if (shockPropagation && levels_[m.a] != levels_[m.b]) {
        (levels_[m.a] < levels_[m.b] ? scaleA : scaleB) = Clamp(CVarShockInvMassScale.Get(), 0.0f, 1.0f);
    }
    const float frictionStiffness = Clamp(CVarFrictionStiffness.Get(), 0.0f, 1.0f);

    for (int i = 0; i < m.count; ++i) {
        ContactPoint& point = m.points[i];

        // Normal: remove penetration. The running total may shrink again but never goes
        // negative, so contacts can only push.
        Vec3 rA = Rotate(a.q, point.rA);
        Vec3 rB = Rotate(b.q, point.rB);
        float gap = Dot((a.x + rA) - (b.x + rB), n);
        float w = EffectiveInvMass(a, rA, n, scaleA) + EffectiveInvMass(b, rB, n, scaleB);
        if (w <= 0.0f) continue;

        float lambda = std::max(point.lambdaN - gap / w, 0.0f);
        float delta = lambda - point.lambdaN;
        point.lambdaN = lambda;
        if (delta != 0.0f) {
            Vec3 p = n * delta;
            ApplyPositionImpulse(a, rA, p, scaleA);
            ApplyPositionImpulse(b, rB, -p, scaleB);
        }

        // Friction: undo the sideways slip of the contact point since the start of the
        // substep. The running total of friction push is kept inside the friction cone
        // (at most friction * normal push), so a contact that needs more than that slides.
        if (!solveFriction) continue;
        float maxFriction = m.friction * point.lambdaN;
        if (maxFriction <= 0.0f) continue;
        rA = Rotate(a.q, point.rA);
        rB = Rotate(b.q, point.rB);
        Vec3 slip = ((a.x + rA) - (a.x0 + Rotate(a.q0, point.rA))) - ((b.x + rB) - (b.x0 + Rotate(b.q0, point.rB)));
        Vec3 slipT = slip - n * Dot(slip, n);
        float slipLen = Length(slipT);
        if (slipLen < 1e-9f) continue;
        Vec3 t = slipT / slipLen;
        float wt = EffectiveInvMass(a, rA, t, scaleA) + EffectiveInvMass(b, rB, t, scaleB);
        if (wt <= 0.0f) continue;

        Vec3 total = point.lambdaT - t * (frictionStiffness * slipLen / wt);
        float totalLen = Length(total);
        if (totalLen > maxFriction) total = total * (maxFriction / totalLen);
        Vec3 p = total - point.lambdaT;
        point.lambdaT = total;
        ApplyPositionImpulse(a, rA, p, scaleA);
        ApplyPositionImpulse(b, rB, -p, scaleB);
    }
}

void PhysicsWorld::SolveVelocities(Manifold& m, float h)
{
    Body& a = bodies_[m.a];
    Body& b = bodies_[m.b];
    const Vec3 n = m.normal;
    const float bounceThreshold = 2.0f * Length(gravity) * h;

    for (int i = 0; i < m.count; ++i) {
        const ContactPoint& point = m.points[i];
        if (point.lambdaN <= 0.0f) continue; // the contact never pushed, so it is not touching

        Vec3 rA = Rotate(a.q, point.rA);
        Vec3 rB = Rotate(b.q, point.rB);

        // Sliding friction: oppose tangential motion with whatever part of the friction
        // limit the position solve did not already use.
        Vec3 vRel = PointVelocity(a, rA) - PointVelocity(b, rB);
        Vec3 vT = vRel - n * Dot(vRel, n);
        float vtLen = Length(vT);
        if (vtLen > 1e-6f && m.friction > 0.0f) {
            Vec3 t = vT / vtLen;
            float wt = EffectiveInvMass(a, rA, t) + EffectiveInvMass(b, rB, t);
            if (wt > 0.0f) {
                float budget = std::max(m.friction * point.lambdaN - Length(point.lambdaT), 0.0f) / h;
                float impulse = std::min(budget, vtLen / wt);
                ApplyVelocityImpulse(a, rA, t * -impulse);
                ApplyVelocityImpulse(b, rB, t * impulse);
            }
        }

        // Normal: a fast approach bounces, anything else ends with no motion along the
        // normal. This also removes the speed that the position push added.
        vRel = PointVelocity(a, rA) - PointVelocity(b, rB);
        float vn = Dot(vRel, n);
        float target = point.vnPre < -bounceThreshold ? -m.restitution * point.vnPre : 0.0f;
        float wn = EffectiveInvMass(a, rA, n) + EffectiveInvMass(b, rB, n);
        if (wn > 0.0f) {
            float impulse = (target - vn) / wn;
            ApplyVelocityImpulse(a, rA, n * impulse);
            ApplyVelocityImpulse(b, rB, n * -impulse);
        }
    }
}

// Bodies connected by contacts form an island. An island sleeps when every body in it has
// been slow for long enough, and wakes as a whole when any body in it is disturbed.
void PhysicsWorld::UpdateSleeping(float dt)
{
    if (!CVarAllowSleep.Get()) {
        for (Body& b : bodies_) {
            b.asleep = false;
            b.sleepTimer = 0.0f;
        }
        return;
    }

    const float linSq = CVarSleepLinear.Get() * CVarSleepLinear.Get();
    const float angSq = CVarSleepAngular.Get() * CVarSleepAngular.Get();
    const float sleepTime = CVarSleepTime.Get();
    const uint32_t count = static_cast<uint32_t>(bodies_.size());

    islandParent_.resize(count);
    for (uint32_t i = 0; i < count; ++i) islandParent_[i] = i;
    for (const Manifold& m : manifolds_) {
        if (bodies_[m.a].isStatic || bodies_[m.b].isStatic) continue;
        uint32_t ra = FindRoot(islandParent_, m.a);
        uint32_t rb = FindRoot(islandParent_, m.b);
        if (ra != rb) islandParent_[ra] = rb;
    }

    for (Body& b : bodies_) {
        if (!b.Movable()) continue;
        bool slow = LengthSq(b.v) < linSq && LengthSq(b.w) < angSq;
        b.sleepTimer = slow ? b.sleepTimer + dt : 0.0f;
    }

    // Per island: the shortest rest time among its awake bodies (negative = none awake).
    std::vector<float> minTimer(count, -1.0f);
    for (uint32_t i = 0; i < count; ++i) {
        const Body& b = bodies_[i];
        if (!b.Movable()) continue;
        uint32_t root = FindRoot(islandParent_, i);
        minTimer[root] = minTimer[root] < 0.0f ? b.sleepTimer : std::min(minTimer[root], b.sleepTimer);
    }

    for (uint32_t i = 0; i < count; ++i) {
        Body& b = bodies_[i];
        if (b.isStatic) continue;
        float timer = minTimer[FindRoot(islandParent_, i)];
        if (timer < 0.0f) continue; // nothing awake in this island: leave it as it is
        if (timer >= sleepTime) {
            b.asleep = true;
            b.v = Vec3();
            b.w = Vec3();
        } else if (b.asleep) {
            b.asleep = false;
            b.sleepTimer = 0.0f;
        }
    }
}

} // namespace ember::physics
