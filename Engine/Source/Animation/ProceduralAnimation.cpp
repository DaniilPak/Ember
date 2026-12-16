#include "Animation/ProceduralAnimation.h"

namespace ember::anim {
namespace {

// The Unity originals run several of these lerps once per 50 Hz physics step with a fixed
// fraction (rate * 0.02). This gives the same per-second behaviour at any frame rate.
float FixedStepAlpha(float rate, float dt)
{
    constexpr float kFixedStep = 0.02f;
    const float perStep = Clamp(rate * kFixedStep, 0.0f, 1.0f);
    return 1.0f - std::pow(1.0f - perStep, dt / kFixedStep);
}

Vec3 ClampAbs(const Vec3& v, const Vec3& limit)
{
    return {Clamp(v.x, -limit.x, limit.x), Clamp(v.y, -limit.y, limit.y), Clamp(v.z, -limit.z, limit.z)};
}

} // namespace

// ---- modifiers ----------------------------------------------------------------------------

void MoveModifier::Tick(const ProceduralAnimation& animation, float)
{
    target = Lerp(from, to, animation.Progress());
}

void WaveModifier::Update(const Profile& profile, Wave& wave, float dt, float speed, float amount)
{
    if (wave.paused) return;
    wave.time += profile.speed * (dt * speed);
    for (int axis = 0; axis < 3; ++axis) {
        const float goal = profile.amount[axis] * profile.speed[axis] * std::sin(wave.time[axis]) * amount;
        wave.result[axis] = SmoothDamp(wave.result[axis], goal, wave.velocity[axis], profile.smoothTime, dt);
    }
}

void WaveModifier::Pause(Wave& wave, float dt, float speed)
{
    wave.result = ember::Lerp(wave.result, Vec3(), Clamp(dt * speed, 0.0f, 1.0f));
    wave.time = Vec3();
    wave.paused = true;
}

void WaveModifier::Tick(const ProceduralAnimation& animation, float dt)
{
    float inSync = 1.0f;
    if (syncWithAnimation) {
        inSync = animation.Progress();
        if (animation.IsPlaying()) {
            positionWave_.paused = rotationWave_.paused = false;
        } else {
            Pause(positionWave_, dt, syncSpeed);
            Pause(rotationWave_, dt, syncSpeed);
        }
    }
    Update(position, positionWave_, dt, speed, amount * inSync);
    Update(rotation, rotationWave_, dt, speed, amount * inSync);
    target = {positionWave_.result, rotationWave_.result};
}

void SwayModifier::Tick(const ProceduralAnimation&, float dt)
{
    const float x = std::isfinite(inputX) ? inputX : 0.0f;
    const float y = std::isfinite(inputY) ? inputY : 0.0f;
    PoseOffset goal = perInputX * x + perInputY * y;
    goal.position = ClampAbs(goal.position, limit.position) * amplification;
    goal.rotation = ClampAbs(goal.rotation, limit.rotation) * amplification;
    target.position = ember::Lerp(target.position, goal.position, Clamp(dt * positionSmoothness, 0.0f, 1.0f));
    target.rotation = ember::Lerp(target.rotation, goal.rotation, Clamp(dt * rotationSmoothness, 0.0f, 1.0f));
}

float KickModifier::Random(float range)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    const float unit = static_cast<float>(seed & 0xFFFFFF) / static_cast<float>(0x1000000);
    return (unit * 2.0f - 1.0f) * range;
}

void KickModifier::Trigger()
{
    current_.position += fixed.position + Vec3(Random(random.position.x), Random(random.position.y), random.position.z);
    current_.rotation += fixed.rotation + Vec3(random.rotation.x, Random(random.rotation.y), Random(random.rotation.z));
}

void KickModifier::Tick(const ProceduralAnimation&, float dt)
{
    current_ = current_ * (1.0f - FixedStepAlpha(decay, dt));
    target.position = ember::Lerp(target.position, current_.position, FixedStepAlpha(positionRoughness, dt)) * positionWeight;
    target.rotation = ember::Lerp(target.rotation, current_.rotation, FixedStepAlpha(rotationRoughness, dt)) * rotationWeight;
}

void SpringModifier::Trigger()
{
    position.Start();
    rotation.Start();
}

void SpringModifier::Tick(const ProceduralAnimation&, float dt)
{
    position.Update(dt, speed);
    rotation.Update(dt, speed);
    target = {position.result, rotation.result};
}

// ---- animation ----------------------------------------------------------------------------

bool ProceduralAnimation::HasToAvoid() const
{
    for (const auto& [type, other] : connections_) {
        if (type == Connection::AvoidWhilePlaying && other->IsPlaying()) return true;
        if (type == Connection::AvoidWhileIdle && !other->IsPlaying()) return true;
    }
    return false;
}

float ProceduralAnimation::AvoidanceFactor() const
{
    float factor = 1.0f;
    for (const auto& [type, other] : connections_) {
        factor *= type == Connection::AvoidWhilePlaying ? 1.0f - other->Progress() : other->Progress();
    }
    return factor;
}

void ProceduralAnimation::Play(float fixedProgress)
{
    if ((options & Unidirectional) && progress_ > 0.1f) return;
    if (!HasToAvoid()) playing_ = true;
    if (options & ResetOnPlay) {
        progress_ = 0.0f;
    } else if (fixedProgress >= 0.0f) {
        progress_ = fixedProgress;
    }
    for (AnimationModifier* m : onPlay_) m->Trigger();
}

void ProceduralAnimation::Stop()
{
    playing_ = false;
}

void ProceduralAnimation::Tick(float dt)
{
    if (playing_ && !wasPlaying_) {
        for (AnimationModifier* m : onStarted_) m->Trigger();
    } else if (!playing_ && wasPlaying_) {
        for (AnimationModifier* m : onStopped_) m->Trigger();
    }
    wasPlaying_ = playing_;

    const bool avoid = HasToAvoid();
    progress_ = SmoothDamp(progress_, playing_ && !avoid ? 1.0f : 0.0f, velocity_, length, dt);
    if ((options & Loop) && progress_ >= 0.999f) progress_ = 0.0f;
    if (((options & AutoStop) && progress_ >= 0.999f) || avoid) Stop();

    for (auto& modifier : modifiers_) modifier->Tick(*this, dt);
}

PoseOffset ProceduralAnimation::Target() const
{
    PoseOffset sum;
    for (const auto& modifier : modifiers_) sum += modifier->target;
    const float scale = weight * ((options & PerModifierConnections) ? AvoidanceFactor() : 1.0f);
    return sum * scale;
}

// ---- animator -----------------------------------------------------------------------------

ProceduralAnimation* ProceduralAnimator::Add(const std::string& name)
{
    animations_.push_back(std::make_unique<ProceduralAnimation>(name));
    return animations_.back().get();
}

ProceduralAnimation* ProceduralAnimator::Find(const std::string& name) const
{
    for (const auto& animation : animations_) {
        if (animation->Name() == name) return animation.get();
    }
    return nullptr;
}

void ProceduralAnimator::Tick(float dt)
{
    for (auto& animation : animations_) animation->Tick(dt);
}

PoseOffset ProceduralAnimator::Result() const
{
    PoseOffset sum;
    for (const auto& animation : animations_) sum += animation->Target();
    return sum * weight;
}

} // namespace ember::anim
