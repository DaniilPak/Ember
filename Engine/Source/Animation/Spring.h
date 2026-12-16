#pragma once

#include "Core/Math.h"

#include <cmath>

// Time-based smoothing shared by the procedural animation code. Each routine is a port of the
// one the two Unity FPS packages use, so values tuned there carry over unchanged:
//   ExpDecayAlpha, FloatSpringInterp    KINEMATION FPS Animation Framework (KMath, KSpringMath)
//   SmoothDamp                          Unity's Mathf.SmoothDamp, used throughout Akila FPS Framework
//   SpringPulse                         Akila FPS Framework's SpringVector3

namespace ember::anim {

// Share of the remaining distance an exponential approach at `speed` covers in `dt`.
inline float ExpDecayAlpha(float speed, float dt) { return 1.0f - std::exp(-speed * dt); }

// Critically damped approach of `target` that takes about `smoothTime` seconds and never
// overshoots. `velocity` carries over between calls.
inline float SmoothDamp(float current, float target, float& velocity, float smoothTime, float dt)
{
    if (dt <= 0.0f) return current;
    smoothTime = Max(0.0001f, smoothTime);
    const float omega = 2.0f / smoothTime;
    const float x = omega * dt;
    const float decay = 1.0f / (1.0f + x + 0.48f * x * x + 0.235f * x * x * x);
    const float change = current - target;
    const float temp = (velocity + omega * change) * dt;
    velocity = (velocity - omega * temp) * decay;
    float output = target + (change + temp) * decay;
    if ((target - current > 0.0f) == (output > target)) { // went past the target
        output = target;
        velocity = 0.0f;
    }
    return output;
}

// A damped spring towards `target * scale`. `speed` scales time, `criticalDamping` 1 is
// critical damping. Stable for speed * dt up to 1.
struct FloatSpringState {
    float velocity = 0.0f;
    float error = 0.0f;
};

inline float FloatSpringInterp(float current, float target, float speed, float criticalDamping, float stiffness, float scale,
                               FloatSpringState& state, float dt)
{
    const float step = Min(dt * speed, 1.0f);
    if (step <= 0.0f) return current;
    const float damping = 2.0f * std::sqrt(stiffness) * criticalDamping;
    const float error = target * scale - current;
    state.velocity += error * stiffness * step + (error - state.error) * damping;
    state.error = error;
    return current + state.velocity * step;
}

// Per-axis spring settings (KINEMATION's VectorSpring).
struct VectorSpring {
    Vec3 damping = Vec3(1.0f);
    Vec3 stiffness = Vec3(1.0f);
    Vec3 speed = Vec3(1.0f);
    Vec3 scale = Vec3(1.0f);
};

struct VectorSpringState {
    FloatSpringState x, y, z;
};

inline Vec3 VectorSpringInterp(const Vec3& current, const Vec3& target, const VectorSpring& s, VectorSpringState& state, float dt)
{
    return {FloatSpringInterp(current.x, target.x, s.speed.x, s.damping.x, s.stiffness.x, s.scale.x, state.x, dt),
            FloatSpringInterp(current.y, target.y, s.speed.y, s.damping.y, s.stiffness.y, s.scale.y, state.y, dt),
            FloatSpringInterp(current.z, target.z, s.speed.z, s.damping.z, s.stiffness.z, s.scale.z, state.z, dt)};
}

// A wobble that starts at full strength and dies away: sin(time * speed) shaped by an
// envelope that SmoothDamps to zero over about `fadeOutTime`.
struct SpringPulse {
    Vec3 value;
    float speed = 10.0f;
    float fadeOutTime = 1.0f;
    float weight = 1.0f;

    Vec3 result;

    void Start() { envelope_ = weight, time_ = 0.0f; }
    void Update(float dt, float globalSpeed = 1.0f)
    {
        time_ += dt * speed * globalSpeed;
        const float wave = std::sin(time_) * envelope_;
        envelope_ = SmoothDamp(envelope_, 0.0f, velocity_, fadeOutTime / globalSpeed, dt);
        result = value * (wave * envelope_);
    }

private:
    float time_ = 0.0f;
    float envelope_ = 0.0f;
    float velocity_ = 0.0f;
};

// Rotation from Euler angles in degrees, applied roll (Z), then pitch (X), then yaw (Y): the
// order Unity uses, so poses tuned there keep their look.
inline Quat EulerDegrees(const Vec3& e)
{
    return Quat::FromAxisAngle(Vec3(0, 1, 0), Radians(e.y)) * Quat::FromAxisAngle(Vec3(1, 0, 0), Radians(e.x)) *
           Quat::FromAxisAngle(Vec3(0, 0, 1), Radians(e.z));
}

// Unity is left-handed with +Z forward; Ember is right-handed with -Z forward. Mirroring Z
// flips translation along Z and the sense of rotation about X and Y.
constexpr Vec3 FromUnityPosition(const Vec3& p) { return {p.x, p.y, -p.z}; }
constexpr Vec3 FromUnityEuler(const Vec3& e) { return {-e.x, -e.y, e.z}; }

} // namespace ember::anim
