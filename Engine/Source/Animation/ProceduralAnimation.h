#pragma once

#include "Animation/Spring.h"

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// Procedural animation in the style of Akila's FPS Framework (ProceduralAnimation and
// ProceduralAnimator), rewritten for Ember.
//
// An animation is a named pose offset with a progress value that eases towards 1 while it
// plays and back to 0 when it stops. Modifiers turn that progress, and input such as mouse
// movement, into an offset: a fixed pose (Move), a looping wave (Wave), lag behind the mouse
// (Sway), a sharp knock that settles (Kick) or a dying wobble (Spring). Connections let one
// animation give way to another, so sprinting fades out while aiming. An animator sums all
// of its animations into one offset that the game applies to the camera or the weapon.
//
// Offsets are in the space of whatever they move (camera or weapon): position in metres,
// rotation as Euler degrees applied roll, pitch, yaw (see EulerDegrees).

namespace ember::anim {

struct PoseOffset {
    Vec3 position;
    Vec3 rotation; // degrees

    PoseOffset operator+(const PoseOffset& o) const { return {position + o.position, rotation + o.rotation}; }
    PoseOffset operator*(float s) const { return {position * s, rotation * s}; }
    PoseOffset& operator+=(const PoseOffset& o) { position += o.position, rotation += o.rotation; return *this; }
};

inline PoseOffset Lerp(const PoseOffset& a, const PoseOffset& b, float t)
{
    return {ember::Lerp(a.position, b.position, t), ember::Lerp(a.rotation, b.rotation, t)};
}

class ProceduralAnimation;

class AnimationModifier {
public:
    virtual ~AnimationModifier() = default;
    virtual void Tick(const ProceduralAnimation& animation, float dt) = 0;
    // Events (play, start, stop) fire this; what it does depends on the modifier.
    virtual void Trigger() {}

    PoseOffset target; // this modifier's share of the animation's offset
};

// Eases from `from` to `to` as the animation's progress goes from 0 to 1.
class MoveModifier final : public AnimationModifier {
public:
    MoveModifier(const PoseOffset& to, const PoseOffset& from = {}) : to(to), from(from) {}
    void Tick(const ProceduralAnimation& animation, float dt) override;

    PoseOffset to, from;
};

// Independent sine waves per axis: walking bob, breathing. `speed` and `amount` scale the
// whole modifier and are what game code drives (with movement speed, for instance).
class WaveModifier final : public AnimationModifier {
public:
    struct Profile {
        Vec3 amount;
        Vec3 speed = Vec3(1.0f);
        float smoothTime = 0.0f;
    };

    WaveModifier(const Profile& position, const Profile& rotation) : position(position), rotation(rotation) {}
    void Tick(const ProceduralAnimation& animation, float dt) override;

    Profile position, rotation;
    float speed = 1.0f;
    float amount = 1.0f;
    bool syncWithAnimation = false; // fade with the animation's progress and pause with it
    float syncSpeed = 5.0f;

private:
    struct Wave {
        Vec3 time, result, velocity;
        bool paused = false;
    };
    static void Update(const Profile& profile, Wave& wave, float dt, float speed, float amount);
    static void Pause(Wave& wave, float dt, float speed);
    Wave positionWave_, rotationWave_;
};

// Lags behind look input: set inputX/inputY every frame (mouse movement per second).
class SwayModifier final : public AnimationModifier {
public:
    void Tick(const ProceduralAnimation& animation, float dt) override;

    float inputX = 0.0f, inputY = 0.0f;
    float amplification = 1.0f;
    float positionSmoothness = 5.0f;
    float rotationSmoothness = 10.0f;
    PoseOffset perInputX, perInputY; // offset per unit of input along each axis
    PoseOffset limit = {Vec3(1.0f), Vec3(20.0f)};
};

// Trigger() adds a fixed knock plus a random part; it decays quickly and the offset follows
// it with some roughness. Recoil and landing use it.
class KickModifier final : public AnimationModifier {
public:
    void Tick(const ProceduralAnimation& animation, float dt) override;
    void Trigger() override;

    PoseOffset fixed;
    PoseOffset random; // position x/y and rotation y/z are +/- ranges; position z and rotation x are added as is
    float positionRoughness = 10.0f, rotationRoughness = 10.0f;
    float positionWeight = 1.0f, rotationWeight = 1.0f;
    float decay = 35.0f; // how fast the knock itself dies away, per second
    uint32_t seed = 0x2545F491u;

private:
    float Random(float range); // uniform in [-range, range]
    PoseOffset current_;
};

// Trigger() starts a wobble on position and rotation that dies away.
class SpringModifier final : public AnimationModifier {
public:
    SpringModifier(const SpringPulse& position, const SpringPulse& rotation) : position(position), rotation(rotation) {}
    void Tick(const ProceduralAnimation& animation, float dt) override;
    void Trigger() override;

    SpringPulse position, rotation;
    float speed = 1.0f;
};

class ProceduralAnimation {
public:
    enum Option : uint32_t {
        Loop = 1u << 0,                   // progress wraps to 0 at the end
        AutoStop = 1u << 1,               // stops itself once progress reaches 1
        PerModifierConnections = 1u << 2, // connections also fade the offset, not just the play state
        Unidirectional = 1u << 4,         // Play() is ignored once progress is under way
        ResetOnPlay = 1u << 5,            // Play() restarts progress from 0
    };

    enum class Connection : uint8_t {
        AvoidWhilePlaying, // this one stops (and fades) while the other plays
        AvoidWhileIdle,    // this one stops (and fades) while the other does not play
    };

    explicit ProceduralAnimation(std::string name) : name_(std::move(name)) {}

    template <typename T, typename... Args>
    T* Add(Args&&... args)
    {
        auto modifier = std::make_unique<T>(std::forward<Args>(args)...);
        T* raw = modifier.get();
        modifiers_.push_back(std::move(modifier));
        return raw;
    }

    void Connect(Connection type, const ProceduralAnimation* other) { connections_.push_back({type, other}); }
    // Modifiers to Trigger() on every Play() call / when playing starts / when it stops.
    void OnPlay(AnimationModifier* m) { onPlay_.push_back(m); }
    void OnStarted(AnimationModifier* m) { onStarted_.push_back(m); }
    void OnStopped(AnimationModifier* m) { onStopped_.push_back(m); }

    // `fixedProgress` >= 0 jumps progress there (0 restarts a one-shot).
    void Play(float fixedProgress = -1.0f);
    void Stop();
    // Play while `on`, stop otherwise; for held inputs such as aim or sprint.
    void Hold(bool on)
    {
        if (on) Play();
        else Stop();
    }

    void Tick(float dt);

    PoseOffset Target() const;
    const std::string& Name() const { return name_; }
    bool IsPlaying() const { return playing_; }
    float Progress() const { return progress_; }

    float length = 0.15f; // seconds progress takes to ease to 1 or back to 0
    float weight = 1.0f;
    uint32_t options = 0;

private:
    bool HasToAvoid() const;
    float AvoidanceFactor() const;

    std::string name_;
    std::vector<std::unique_ptr<AnimationModifier>> modifiers_;
    std::vector<std::pair<Connection, const ProceduralAnimation*>> connections_;
    std::vector<AnimationModifier*> onPlay_, onStarted_, onStopped_;
    float progress_ = 0.0f;
    float velocity_ = 0.0f;
    bool playing_ = false;
    bool wasPlaying_ = false;
};

class ProceduralAnimator {
public:
    ProceduralAnimation* Add(const std::string& name);
    ProceduralAnimation* Find(const std::string& name) const;

    void Tick(float dt);
    // Sum of every animation's offset, scaled by `weight`.
    PoseOffset Result() const;

    float weight = 1.0f;

private:
    std::vector<std::unique_ptr<ProceduralAnimation>> animations_;
};

} // namespace ember::anim
