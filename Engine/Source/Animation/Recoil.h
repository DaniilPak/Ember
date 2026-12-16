#pragma once

#include "Animation/Curve.h"
#include "Animation/Spring.h"

#include <cstdint>

// Procedural weapon recoil, rewritten for Ember from KINEMATION's Procedural Recoil Animation
// System (RecoilAnimation and RecoilAnimData).
//
// Each shot picks a random target (pitch, yaw, roll, kick back/up/right) and a curve carries
// the weapon from where it is to that target and back. Single shots use the semi curves;
// shots fired at the full fire rate switch to the auto curves, which loop once per shot
// interval and blend into each other, so a burst settles into a steady shake instead of
// restarting every round. On top come slow layers that build up over a burst: noise, a push
// back into the shoulder, a climb of the muzzle (progression) and a sway around a pivot.
//
// Space: the weapon's, in metres and degrees. +X right, +Y up, +Z back towards the shooter;
// positive pitch lifts the muzzle.

namespace ember::anim {

enum class FireMode : uint8_t { Semi, Burst, Auto };

struct FloatRange {
    float min = 0.0f, max = 0.0f;
};

struct RecoilData {
    // Per-shot targets. Yaw and roll pick a side at random, then a value in that side's range.
    FloatRange pitch;
    FloatRange yawLeft, yawRight;
    FloatRange rollLeft, rollRight;
    FloatRange kickBack, kickUp, kickRight;
    Vec3 aimRotationScale = Vec3(1.0f); // pitch, yaw, roll while aiming
    Vec3 aimPositionScale = Vec3(1.0f); // right, up, back while aiming

    // Smoothing of the auto curves: speed 0 means no smoothing; extra scales the target.
    Vec3 smoothRotation, smoothPosition;
    Vec3 extraRotation, extraPosition;

    // Noise: a random drift in X/Y that grows with each shot and fades.
    FloatRange noiseX, noiseY;
    float noiseAcceleration[2] = {0, 0}, noiseDamping[2] = {0, 0};
    float noiseAimScale = 1.0f;

    // Pushback: the gun sinks into the shoulder during automatic fire.
    float pushAmount = 0.0f, pushAcceleration = 0.0f, pushDamping = 0.0f;

    // Sway: rotation about `pivotOffset` that builds over a burst.
    FloatRange swayPitch, swayYaw;
    float swayRollFromYaw = 0.0f, swayDamping = 0.0f, swayAcceleration = 0.0f, swayAimScale = 1.0f;
    Vec3 swayPivotOffset;

    // Progression: the muzzle climbs and the gun rises the longer you hold the trigger.
    struct Progression {
        float acceleration = 0.0f, damping = 0.0f, amount = 0.0f;
    } pitchProgress, upProgress;
    float aimProgressScale = 1.0f;

    Vec3 hipPivotOffset, aimPivotOffset; // rotation happens about this point
    bool alternateRoll = false;          // each shot rolls the other way
    float playRate = 1.0f;

    // Normalised 0..1 (0 = rest, 1 = target) over time in seconds.
    VectorCurve semiRotation, semiPosition, autoRotation, autoPosition;
};

class RecoilAnimation {
public:
    void Init(const RecoilData* data, float roundsPerMinute, FireMode mode);
    // Once per round fired. `now` is the game time in seconds.
    void Play(double now);
    // When the trigger is released.
    void Stop();
    void Tick(float dt);

    Vec3 OutPosition() const { return outPosition_; }
    Quat OutRotation() const { return outRotation_; }

    bool aiming = false;
    FireMode fireMode = FireMode::Auto;
    uint32_t seed = 0x6C078965u;

private:
    float Random01();
    float Range(const FloatRange& r) { return r.min + (r.max - r.min) * Random01(); }
    float CorrectStart(float& last, float current, bool& canRest, float& startValue) const;
    void PickTarget();
    void UpdateSolver(float dt);
    void UpdateTimeline(float dt);
    void Smooth(float dt);
    void SetupTransition(const Vec3& startRotation, const Vec3& startPosition, const VectorCurve* rotation, const VectorCurve* position);
    void CorrectAlpha(const VectorCurve& rotation, const VectorCurve& position, float time);

    const RecoilData* data_ = nullptr;
    float roundsPerMinute_ = 600.0f;
    double lastShot_ = -1e9;
    bool autoState_ = false;

    Vec3 targetRotation_, targetPosition_;
    const VectorCurve* rotationCurve_ = nullptr;
    const VectorCurve* positionCurve_ = nullptr;
    Vec3 startRotation_, startPosition_;
    bool canRestRotation_[3] = {}, canRestPosition_[3] = {};
    Vec3 rawRotation_, rawPosition_;
    Vec3 smoothRotation_, smoothPosition_;
    float noiseTarget_[2] = {}, noise_[2] = {};
    float pushTarget_ = 0.0f, push_ = 0.0f;
    float pitchProgress_[2] = {}, upProgress_[2] = {}; // current, target
    float swayPitch_[2] = {}, swayYaw_[2] = {};
    float lastFrameTime_ = 0.0f;
    float playback_ = 0.0f;
    bool playing_ = false, looping_ = false, smoothing_ = false;

    Vec3 outPosition_;
    Quat outRotation_;
};

} // namespace ember::anim
