#include "Animation/Recoil.h"

namespace ember::anim {

void RecoilAnimation::Init(const RecoilData* data, float roundsPerMinute, FireMode mode)
{
    const uint32_t keepSeed = seed;
    *this = RecoilAnimation(); // back to rest
    seed = keepSeed;
    data_ = data;
    roundsPerMinute_ = Max(roundsPerMinute, 1.0f);
    fireMode = mode;
}

float RecoilAnimation::Random01()
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return static_cast<float>(seed & 0xFFFFFF) / static_cast<float>(0x1000000);
}

void RecoilAnimation::Play(double now)
{
    if (!data_) return;
    const float interval = 60.0f / roundsPerMinute_;
    // A shot that comes later than the fire rate allows (plus a little slack) is a single
    // shot; anything faster is automatic fire.
    const bool single = (now - lastShot_ > interval + 0.03 && !looping_) || fireMode == FireMode::Semi;
    if (single && smoothing_ && !looping_) smoothing_ = false;
    autoState_ = !single;
    if (single) {
        SetupTransition(smoothRotation_, smoothPosition_, &data_->semiRotation, &data_->semiPosition);
    } else if (!looping_) {
        const bool autoCurves = data_->autoRotation.Valid() && data_->autoPosition.Valid();
        const VectorCurve& rotation = autoCurves ? data_->autoRotation : data_->semiRotation;
        const VectorCurve& position = autoCurves ? data_->autoPosition : data_->semiPosition;
        smoothing_ = autoCurves;
        CorrectAlpha(rotation, position, interval);
        SetupTransition(startRotation_, startPosition_, &rotation, &position);
        pushTarget_ = data_->pushAmount;
        lastFrameTime_ = interval; // loop once per round
        looping_ = true;
    }
    lastShot_ = now;
}

void RecoilAnimation::Stop()
{
    if (!data_) return;
    if (autoState_ && looping_) {
        // Let the last loop play out to rest.
        lastFrameTime_ = Max(rotationCurve_ ? rotationCurve_->Length() : 0.0f, positionCurve_ ? positionCurve_->Length() : 0.0f);
        playing_ = true;
    }
    looping_ = false;
}

void RecoilAnimation::PickTarget()
{
    const RecoilData& d = *data_;
    const float pitch = Range(d.pitch);
    const float yaw = Random01() >= 0.5f ? Range(d.yawRight) : Range(d.yawLeft);
    float roll = Random01() >= 0.5f ? Range(d.rollRight) : Range(d.rollLeft);
    if (d.alternateRoll && targetRotation_.z * roll > 0.0f) roll = -roll;
    const float back = Range(d.kickBack), right = Range(d.kickRight), up = Range(d.kickUp);

    noiseTarget_[0] += Range(d.noiseX);
    noiseTarget_[1] += Range(d.noiseY);
    if (aiming) {
        noiseTarget_[0] *= d.noiseAimScale;
        noiseTarget_[1] *= d.noiseAimScale;
    }

    const Vec3 rotationScale = aiming ? d.aimRotationScale : Vec3(1.0f);
    const Vec3 positionScale = aiming ? d.aimPositionScale : Vec3(1.0f);
    targetRotation_ = Mul(Vec3(pitch, yaw, roll), rotationScale);
    targetPosition_ = Mul(Vec3(right, up, back), positionScale);

    const float progressScale = aiming ? d.aimProgressScale : 1.0f;
    pitchProgress_[1] += d.pitchProgress.amount * progressScale;
    upProgress_[1] += d.upProgress.amount * progressScale;

    const float swayScale = aiming ? d.swayAimScale : 1.0f;
    swayPitch_[1] += Range(d.swayPitch) * swayScale;
    swayYaw_[1] += Range(d.swayYaw) * swayScale;
}

// Once the curve starts back towards rest, the motion should end at rest rather than at the
// value it started from.
float RecoilAnimation::CorrectStart(float& last, float current, bool& canRest, float& startValue) const
{
    if (std::fabs(last) > std::fabs(current) && canRest && !looping_) {
        startValue = 0.0f;
        canRest = false;
    }
    last = current;
    return startValue;
}

void RecoilAnimation::UpdateSolver(float dt)
{
    if (playback_ <= 0.0f) PickTarget();
    const float lastPlayback = Max(playback_ - dt * data_->playRate, 0.0f);

    Vec3 alpha = rotationCurve_->Evaluate(playback_), lastAlpha = rotationCurve_->Evaluate(lastPlayback);
    for (int k = 0; k < 3; ++k) {
        const float from = CorrectStart(lastAlpha[k], alpha[k], canRestRotation_[k], startRotation_[k]);
        rawRotation_[k] = from + (targetRotation_[k] - from) * alpha[k];
    }
    alpha = positionCurve_->Evaluate(playback_);
    lastAlpha = positionCurve_->Evaluate(lastPlayback);
    for (int k = 0; k < 3; ++k) {
        const float from = CorrectStart(lastAlpha[k], alpha[k], canRestPosition_[k], startPosition_[k]);
        rawPosition_[k] = from + (targetPosition_[k] - from) * alpha[k];
    }
    Smooth(dt);
}

void RecoilAnimation::Smooth(float dt)
{
    if (!smoothing_) {
        smoothRotation_ = rawRotation_;
        smoothPosition_ = rawPosition_;
        return;
    }
    auto interp = [dt](float current, float raw, float speed, float scale) {
        scale = scale == 0.0f ? 1.0f : scale;
        return speed == 0.0f ? raw * scale : ember::Lerp(current, raw * scale, ExpDecayAlpha(speed, dt));
    };
    for (int k = 0; k < 3; ++k) {
        smoothRotation_[k] = interp(smoothRotation_[k], rawRotation_[k], data_->smoothRotation[k], data_->extraRotation[k]);
        smoothPosition_[k] = interp(smoothPosition_[k], rawPosition_[k], data_->smoothPosition[k], data_->extraPosition[k]);
    }
}

void RecoilAnimation::UpdateTimeline(float dt)
{
    playback_ = Clamp(playback_ + dt * data_->playRate, 0.0f, lastFrameTime_);
    if (playback_ >= lastFrameTime_ - 1e-6f) {
        playing_ = looping_;
        playback_ = 0.0f;
    }
}

void RecoilAnimation::SetupTransition(const Vec3& startRotation, const Vec3& startPosition, const VectorCurve* rotation,
                                      const VectorCurve* position)
{
    if (!rotation->Valid() || !position->Valid()) return;
    startRotation_ = startRotation;
    startPosition_ = startPosition;
    for (int k = 0; k < 3; ++k) canRestRotation_[k] = canRestPosition_[k] = true;
    rotationCurve_ = rotation;
    positionCurve_ = position;
    lastFrameTime_ = Max(rotation->Length(), position->Length());
    playback_ = 0.0f;
    playing_ = true;
}

void RecoilAnimation::CorrectAlpha(const VectorCurve& rotation, const VectorCurve& position, float time)
{
    const Vec3 r = rotation.Evaluate(time), p = position.Evaluate(time);
    for (int k = 0; k < 3; ++k) {
        startRotation_[k] += (targetRotation_[k] - startRotation_[k]) * r[k];
        startPosition_[k] += (targetPosition_[k] - startPosition_[k]) * p[k];
    }
}

void RecoilAnimation::Tick(float dt)
{
    if (!data_ || dt <= 0.0f) return;
    const RecoilData& d = *data_;
    if (playing_) {
        UpdateSolver(dt);
        UpdateTimeline(dt);
    }

    Vec3 position = smoothPosition_;
    Vec3 euler = smoothRotation_;

    // Noise and pushback.
    for (int k = 0; k < 2; ++k) {
        noiseTarget_[k] = ember::Lerp(noiseTarget_[k], 0.0f, ExpDecayAlpha(d.noiseDamping[k], dt));
        noise_[k] = ember::Lerp(noise_[k], noiseTarget_[k], ExpDecayAlpha(d.noiseAcceleration[k], dt));
    }
    pushTarget_ = ember::Lerp(pushTarget_, 0.0f, ExpDecayAlpha(d.pushDamping, dt));
    push_ = ember::Lerp(push_, pushTarget_, ExpDecayAlpha(d.pushAcceleration, dt));
    position += Vec3(noise_[0], noise_[1], push_);

    // Progression.
    pitchProgress_[0] = ember::Lerp(pitchProgress_[0], pitchProgress_[1], ExpDecayAlpha(d.pitchProgress.acceleration, dt));
    upProgress_[0] = ember::Lerp(upProgress_[0], upProgress_[1], ExpDecayAlpha(d.upProgress.acceleration, dt));
    pitchProgress_[1] = ember::Lerp(pitchProgress_[1], 0.0f, ExpDecayAlpha(d.pitchProgress.damping, dt));
    upProgress_[1] = ember::Lerp(upProgress_[1], 0.0f, ExpDecayAlpha(d.upProgress.damping, dt));
    position.y += upProgress_[0];
    euler.x += pitchProgress_[0];

    // Rotate about the pivot rather than the weapon's origin.
    Quat rotation = EulerDegrees(euler);
    const Vec3 pivot = aiming ? d.aimPivotOffset : d.hipPivotOffset;
    position += Rotate(rotation, pivot) - pivot;

    // Sway.
    const float swayIn = ExpDecayAlpha(d.swayAcceleration, dt), swayOut = ExpDecayAlpha(d.swayDamping, dt);
    swayPitch_[0] = ember::Lerp(swayPitch_[0], swayPitch_[1], swayIn);
    swayYaw_[0] = ember::Lerp(swayYaw_[0], swayYaw_[1], swayIn);
    swayPitch_[1] = ember::Lerp(swayPitch_[1], 0.0f, swayOut);
    swayYaw_[1] = ember::Lerp(swayYaw_[1], 0.0f, swayOut);
    const Quat sway = EulerDegrees(Vec3(swayPitch_[0], swayYaw_[0], swayYaw_[0] * d.swayRollFromYaw));
    rotation = rotation * sway;
    position += Rotate(sway, d.swayPivotOffset) - d.swayPivotOffset;

    outRotation_ = Normalize(rotation);
    outPosition_ = position;
}

} // namespace ember::anim
