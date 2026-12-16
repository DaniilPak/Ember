// The FPS range.
//
// Where the logic comes from (the Unity packages on the Desktop, rewritten for Ember):
//   movement          Akila FPS Framework, FirstPersonController: walk/crouch/sprint speeds,
//                     acceleration, jump and land reactions
//   weapon motion     Akila's procedural animations with the values of its Assault Rifle
//                     prefab (aim, sprint, walk wave, breathing, sway, jump, land, crouch, lean,
//                     show, wall avoidance), converted from Unity's axes to Ember's
//   camera motion     the same, from its Player prefab (camera kick, breath, lean, land)
//   recoil            KINEMATION's procedural recoil (semi/auto curves, progression, noise,
//                     pushback, recoil sway) and the spring-driven move sway of its sway layer
//   reload / inspect  keyframed weapon motion as KINEMATION's IK Motion layer plays it, plus
//                     the AK's own moving parts (bolt, magazine) from its Blender rig
//
// Controls: mouse look, WASD, Shift sprint, Space jump, C crouch, Q/E lean, left button
// fire, right button aim, R reload, F inspect, V fire mode (auto/semi), Esc menu.

#include "Shooter.h"

#include "Animation/Curve.h"
#include "Animation/ProceduralAnimation.h"
#include "Animation/Recoil.h"
#include "Engine/Components.h"

#include <cstdio>
#include <vector>

namespace shooter {

using namespace ember::anim;

namespace {

constexpr float kGravity = 9.81f;

struct Rng {
    uint32_t state = 0x1234567u;
    float Next()
    {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return static_cast<float>(state & 0xFFFFFF) / static_cast<float>(0x1000000);
    }
    float Range(float lo, float hi) { return lo + (hi - lo) * Next(); }
    float Signed(float r) { return Range(-r, r); }
};

Transform At(const Vec3& position, const Quat& rotation = Quat(), const Vec3& scale = Vec3(1.0f))
{
    Transform t;
    t.position = position;
    t.rotation = rotation;
    t.scale = scale;
    return t;
}

Quat SunRotation(const Vec3& direction)
{
    Vec3 d = Normalize(direction), down(0, -1, 0);
    Vec3 axis = Normalize(Cross(down, d), Vec3(1, 0, 0));
    return Quat::FromAxisAngle(axis, std::acos(Clamp(Dot(down, d), -1.0f, 1.0f)));
}

float Ease(float t)
{
    t = Clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// 0 before `a`, 1 after `b`, eased in between.
float Between(float t, float a, float b) { return Ease((t - a) / (b - a)); }

// An axis-aligned box the player cannot walk through.
struct Solid {
    Vec3 lo, hi;
};

// A keyframed pose offset over time, in the weapon's space (KINEMATION's IK Motion layer).
struct MotionClip {
    VectorCurve rotation; // degrees
    VectorCurve position; // metres
    Vec3 pivot;           // weapon-space point the rotation turns about
    float length = 0.0f;
};

Curve Keys(std::initializer_list<std::pair<float, float>> points) { return Curve::Smooth(points); }

// ---- level ------------------------------------------------------------------------------

struct Builder {
    World& world;
    const RangeAssets& assets;
    std::vector<Solid>& solids;

    Actor* Block(const Vec3& centre, const Vec3& size, const Vec3& color, float rough = 0.85f, float metal = 0.0f, const Vec3& glow = Vec3(),
                 bool solid = true)
    {
        Actor* actor = world.SpawnActor<Actor>(At(centre, Quat(), size));
        actor->AddComponent<StaticMeshComponent>(assets.box, color, rough, metal, glow);
        physics::BodyDesc body;
        body.type = physics::BodyType::Static;
        body.shape = physics::Shape::Box(size * 0.5f);
        actor->AddComponent<RigidBodyComponent>(body);
        if (solid) solids.push_back({centre - size * 0.5f, centre + size * 0.5f});
        return actor;
    }

    Actor* Crate(const Vec3& centre, const Vec3& size, const Vec3& color, float density, float yawDegrees = 0.0f)
    {
        Actor* actor = world.SpawnActor<Actor>(At(centre, Quat::FromAxisAngle(Vec3(0, 1, 0), Radians(yawDegrees)), size));
        actor->AddComponent<StaticMeshComponent>(assets.box, color, 0.75f, 0.0f);
        physics::BodyDesc body;
        body.shape = physics::Shape::Box(size * 0.5f);
        body.density = density;
        body.friction = 0.7f;
        body.restitution = 0.05f;
        actor->AddComponent<RigidBodyComponent>(body);
        return actor;
    }

    Actor* Ball(const Vec3& centre, float radius, const Vec3& color, float density, float rough, float metal)
    {
        Actor* actor = world.SpawnActor<Actor>(At(centre, Quat(), Vec3(radius * 2.0f)));
        actor->AddComponent<StaticMeshComponent>(assets.sphere, color, rough, metal);
        physics::BodyDesc body;
        body.shape = physics::Shape::Sphere(radius);
        body.density = density;
        body.restitution = 0.3f;
        actor->AddComponent<RigidBodyComponent>(body);
        return actor;
    }

    void Light(const Vec3& position, const Vec3& color, float intensity, float radius)
    {
        world.SpawnActor<Actor>(At(position))->AddComponent<PointLightComponent>(color, intensity, radius);
    }
};

// ---- player -----------------------------------------------------------------------------

class RangePlayer final : public Player {
public:
    RangePlayer(const RangeAssets& assets, std::vector<Solid> solids) : assets_(assets), solids_(std::move(solids))
    {
        tickEnabled = true;
        tickGroup = TickGroup::PrePhysics; // shots push bodies before this frame's physics step
    }

    void BeginPlay() override;
    void Tick(float dt) override;
    void SetInput(const InputState& input) override { input_ = input; }
    ViewInfo View() const override { return view_; }
    std::string Status() const override;

private:
    enum class Action { None, Equip, Reload, ReloadEmpty, Inspect };

    struct Casing {
        Actor* actor = nullptr;
        Vec3 position, velocity, spin;
        Quat rotation;
        float age = 1e9f;
    };
    struct Spark {
        Actor* actor = nullptr;
        float age = 1e9f;
    };

    void BuildWeaponAnimations();
    void BuildCameraAnimations();
    void BuildRecoil();
    void BuildClips();
    void SpawnWeapon();
    Actor* SpawnPart(const char* part);

    void Look();
    void Move(float dt);
    void UpdateWeapon(float dt);
    void Fire();
    void StartAction(Action action);
    void UpdateAction(float dt);
    void UpdateEffects(float dt);
    void Pose();
    void PlaceHit(const physics::RayHit& hit, const Vec3& direction);

    float GroundBelow(const Vec3& feet, float reach) const;
    Transform CameraTransform() const;

    RangeAssets assets_;
    std::vector<Solid> solids_;
    InputState input_, previous_;
    Rng rng_;
    float time_ = 0.0f;

    // Body.
    Vec3 feet_;
    Vec3 velocity_;
    float yaw_ = 0.0f, pitch_ = 0.0f;
    bool grounded_ = true;
    bool crouched_ = false;
    float eyeHeight_ = 1.65f, eyeVelocity_ = 0.0f;
    Vec3 hSmoothVelocity_; // SmoothDamp state for horizontal speed
    Vec3 moveInput_;       // -1..1: x strafe, y forward
    bool sprinting_ = false;
    bool aiming_ = false;
    float lookX_ = 0.0f, lookY_ = 0.0f; // this frame's mouse movement in points

    // Weapon animation.
    ProceduralAnimator weaponAnim_, cameraAnim_;
    ProceduralAnimation *aim_ = nullptr, *sprint_ = nullptr, *walk_ = nullptr, *crouch_ = nullptr, *leanLeft_ = nullptr,
                        *leanRight_ = nullptr, *jump_ = nullptr, *land_ = nullptr, *show_ = nullptr, *wall_ = nullptr,
                        *selector_ = nullptr, *dryFire_ = nullptr;
    ProceduralAnimation *cameraKick_ = nullptr, *cameraLand_ = nullptr, *cameraLeanLeft_ = nullptr, *cameraLeanRight_ = nullptr;
    WaveModifier* walkWave_ = nullptr;
    SwayModifier *sway_ = nullptr, *swayAim_ = nullptr;
    VectorSpring moveSwayPositionSpring_, moveSwayRotationSpring_;
    VectorSpringState moveSwayPositionState_, moveSwayRotationState_;
    Vec3 moveSwayTarget_, moveSwayPosition_, moveSwayRotation_;
    RecoilData recoilData_;
    RecoilAnimation recoil_;
    MotionClip equipClip_, reloadClip_, reloadEmptyClip_, inspectClip_;

    // Weapon state.
    int ammo_ = 30, reserve_ = 90;
    static constexpr int kMagazine = 30;
    static constexpr float kRoundsPerMinute = 600.0f;
    bool automatic_ = true;
    float nextShot_ = 0.0f;
    float lastShot_ = -10.0f;
    int burst_ = 0;
    Action action_ = Action::None;
    float actionTime_ = 0.0f;
    bool magazineSwapped_ = false;
    float boltPull_ = 0.0f;      // 0..1 of the bolt's travel, from the charging handle in a reload
    float magazineRock_ = 0.0f;  // degrees the magazine is rocked forward
    float magazineDrop_ = 0.0f;  // metres below its seat
    float wallDistance_ = 1e9f;
    Transform weaponWorld_;
    Transform cameraWorld_;
    ViewInfo view_;

    // Sockets (weapon space) and the hip pose.
    Vec3 muzzle_, ejectionPort_, magazinePivot_, sightRear_, sightFront_;
    const Vec3 hipPosition_ = Vec3(0.105f, -0.148f, -0.17f);
    float boltTravel_ = 0.075f;

    // Actors the weapon is drawn with.
    Actor *body_ = nullptr, *bolt_ = nullptr, *magazine_ = nullptr;
    Actor *flash_ = nullptr, *flashLight_ = nullptr;
    float flashAge_ = 1e9f;
    std::vector<Casing> casings_;
    size_t nextCasing_ = 0;
    std::vector<Actor*> marks_;
    size_t nextMark_ = 0;
    std::vector<Spark> sparks_;
    size_t nextSpark_ = 0;
};

void RangePlayer::BeginPlay()
{
    feet_ = GetTransform().position;
    muzzle_ = assets_.rifle->Socket("muzzle", Vec3(0, 0.05f, -0.62f));
    ejectionPort_ = assets_.rifle->Socket("ejection_port", Vec3(0.023f, 0.074f, -0.165f));
    magazinePivot_ = assets_.rifle->Socket("magazine_pivot", Vec3(0, 0.046f, -0.254f));
    sightRear_ = assets_.rifle->Socket("sight_rear", Vec3(0, 0.108f, -0.202f));
    sightFront_ = assets_.rifle->Socket("sight_front", Vec3(0, 0.105f, -0.586f));

    BuildWeaponAnimations();
    BuildCameraAnimations();
    BuildRecoil();
    BuildClips();
    SpawnWeapon();
    StartAction(Action::Equip);
    Pose();
}

// Akila's Assault Rifle prefab, animation by animation. Positions and Euler angles go
// through FromUnity*, which turns Unity's left-handed +Z-forward axes into Ember's.
void RangePlayer::BuildWeaponAnimations()
{
    using C = ProceduralAnimation::Connection;
    auto spring = [](Vec3 value, float speed, float fade, float weight = 1.0f) {
        SpringPulse s;
        s.value = value;
        s.speed = speed;
        s.fadeOutTime = fade;
        s.weight = weight;
        return s;
    };
    auto unitySpring = [&](Vec3 position, float positionSpeed, float positionFade, Vec3 rotation, float rotationSpeed, float rotationFade) {
        return std::make_pair(spring(FromUnityPosition(position), positionSpeed, positionFade), spring(FromUnityEuler(rotation), rotationSpeed, rotationFade));
    };

    // Aiming: the Move pose brings the rear sight onto the line of sight. Our sights come from
    // the model, so this pose is computed instead of copied; the springs are the prefab's.
    aim_ = weaponAnim_.Add("Aiming");
    aim_->length = 0.2f;
    {
        const float eyeRelief = 0.16f; // eye to rear sight
        const Vec3 line = sightFront_ - sightRear_;
        const float pitch = std::atan(line.y / line.z) * (180.0f / kPi); // tilts the sight line level
        const Vec3 aimPosition = Vec3(0, 0, -eyeRelief) - Rotate(EulerDegrees(Vec3(pitch, 0, 0)), sightRear_);
        aim_->Add<MoveModifier>(PoseOffset{aimPosition - hipPosition_, Vec3(pitch, 0, 0)});
        auto [p, r] = unitySpring({0, 0.005f, 0}, 10, 1, {0, 0, 2}, 20, 1);
        aim_->OnStarted(aim_->Add<SpringModifier>(p, r));
        auto [p2, r2] = unitySpring({0, 0.005f, 0}, 10, 1, {0, 0, 2}, 15, 1);
        aim_->OnStopped(aim_->Add<SpringModifier>(p2, r2));
    }

    sprint_ = weaponAnim_.Add("Sprinting");
    sprint_->length = 0.25f;
    sprint_->Add<MoveModifier>(PoseOffset{FromUnityPosition({-0.05f, -0.06f, -0.05f}), FromUnityEuler({11.1f, -16.49f, 28.2f})});
    {
        auto [p, r] = unitySpring({0, 0.015f, 0.01f}, 10, 1, {0, 0, 5}, 10, 1);
        sprint_->OnStarted(sprint_->Add<SpringModifier>(p, r));
        auto [p2, r2] = unitySpring({0, 0.01f, 0.005f}, 10, 0.87f, {0, 0, 3}, 10, 1);
        sprint_->OnStopped(sprint_->Add<SpringModifier>(p2, r2));
    }
    sprint_->Connect(C::AvoidWhilePlaying, aim_);

    // Walking: a figure-eight whose speed and size follow how fast the player moves.
    walk_ = weaponAnim_.Add("Walking");
    walkWave_ = walk_->Add<WaveModifier>(WaveModifier::Profile{Vec3(0.00065f), Vec3(1, 2, 2)},
                                         WaveModifier::Profile{FromUnityEuler({0.0455f, 0, -0.39f}), Vec3(2, 1, 1)});

    // Breathing, at the hip and (smaller) aiming.
    auto* breathing = weaponAnim_.Add("Breathing");
    breathing->options = ProceduralAnimation::PerModifierConnections;
    breathing->Add<WaveModifier>(WaveModifier::Profile{Vec3(0.0008f, 0.0025f, 0), Vec3(1.1f, 1.4f, 1)},
                                 WaveModifier::Profile{Vec3(0.35f, 0.2f, 0.3f), Vec3(1.2f, 0.7f, 0.9f)});
    breathing->Connect(C::AvoidWhilePlaying, aim_);
    auto* breathingAim = weaponAnim_.Add("Breathing Aim");
    breathingAim->options = ProceduralAnimation::PerModifierConnections;
    breathingAim->Add<WaveModifier>(WaveModifier::Profile{FromUnityPosition({0.0005f, 0.001f, 0}), Vec3(1.21f, 1, 1)},
                                    WaveModifier::Profile{FromUnityEuler({-0.1f, 0, 0}), Vec3(1, 0, 0)});
    breathingAim->Connect(C::AvoidWhileIdle, aim_);

    // Sway: the weapon lags behind the view. Inputs are mouse points per second (see Tick).
    auto makeSway = [&](const char* name, float scale, C connection) {
        auto* animation = weaponAnim_.Add(name);
        animation->options = ProceduralAnimation::PerModifierConnections;
        animation->Connect(connection, aim_);
        auto* sway = animation->Add<SwayModifier>();
        sway->amplification = 0.5f * scale;
        sway->positionSmoothness = 5.0f;
        sway->rotationSmoothness = 5.0f;
        sway->perInputX = {Vec3(-0.0005f, 0, 0), Vec3(0, 0.2f, 0.1f)};
        sway->perInputY = {Vec3(0, -0.0005f, 0), Vec3(-0.2f, 0, 0)};
        sway->limit = {Vec3(1.0f), Vec3(20.0f)};
        return sway;
    };
    sway_ = makeSway("Sway", 1.0f, C::AvoidWhilePlaying);
    swayAim_ = makeSway("Sway Aiming", 0.35f, C::AvoidWhileIdle);

    jump_ = weaponAnim_.Add("Jump");
    jump_->weight = 0.718f;
    jump_->options = ProceduralAnimation::AutoStop | ProceduralAnimation::PerModifierConnections;
    {
        auto [p, r] = unitySpring({0, -0.04f, 0}, 10, 1, {4, 0, 0}, 10, 1);
        jump_->OnPlay(jump_->Add<SpringModifier>(p, r));
    }

    land_ = weaponAnim_.Add("Land");
    land_->weight = 0.54f;
    land_->options = ProceduralAnimation::AutoStop;
    {
        auto* kick = land_->Add<KickModifier>();
        kick->fixed = {FromUnityPosition({0, -0.35f, 0}), FromUnityEuler({7, 0, 0})};
        kick->positionRoughness = kick->rotationRoughness = 5.0f;
        land_->OnPlay(kick);
        auto [p, r] = unitySpring({0, -0.02f, 0}, 10, 1, {4, 0, 0}, 10, 1);
        land_->OnPlay(land_->Add<SpringModifier>(p, r));
    }

    crouch_ = weaponAnim_.Add("Crouch");
    crouch_->length = 0.12f;
    crouch_->options = ProceduralAnimation::PerModifierConnections;
    crouch_->Add<MoveModifier>(PoseOffset{FromUnityPosition({0, 0, -0.04f}), FromUnityEuler({0, 0, 11.49f})});
    crouch_->Connect(C::AvoidWhilePlaying, aim_);

    leanRight_ = weaponAnim_.Add("Lean Right");
    leanRight_->options = ProceduralAnimation::PerModifierConnections;
    leanRight_->Add<MoveModifier>(PoseOffset{FromUnityPosition({0.01f, -0.02f, 0}), FromUnityEuler({0, 0, -15})});
    leanRight_->Connect(C::AvoidWhilePlaying, aim_);
    leanLeft_ = weaponAnim_.Add("Lean Left");
    leanLeft_->options = ProceduralAnimation::PerModifierConnections;
    leanLeft_->Add<MoveModifier>(PoseOffset{FromUnityPosition({-0.13f, -0.02f, 0}), FromUnityEuler({0, 0, 15})});
    leanLeft_->Connect(C::AvoidWhilePlaying, aim_);

    // Show: the wobble as the weapon comes up.
    show_ = weaponAnim_.Add("Show");
    show_->options = ProceduralAnimation::AutoStop | ProceduralAnimation::PerModifierConnections | ProceduralAnimation::ResetOnPlay;
    {
        auto [p, r] = unitySpring({0, 0.01f, -0.1f}, 10, 1, {1, 0, -11}, 12, 1);
        show_->OnPlay(show_->Add<SpringModifier>(p, r));
    }

    // Wall avoidance: the prefab raises the muzzle almost straight up 1.3 m from a wall; this
    // rifle is shorter, so it starts at 0.8 m and lifts less.
    wall_ = weaponAnim_.Add("Wall Avoidance");
    wall_->length = 0.15f;
    wall_->Add<MoveModifier>(PoseOffset{Vec3(-0.02f, 0.03f, 0.16f), Vec3(48.0f, 12.0f, -8.0f)});

    selector_ = weaponAnim_.Add("Fire Selector");
    selector_->options = ProceduralAnimation::AutoStop;
    selector_->OnPlay(selector_->Add<SpringModifier>(spring(Vec3(0, 0.004f, 0), 18, 0.5f), spring(Vec3(0, 0, -3.0f), 18, 0.5f)));

    dryFire_ = weaponAnim_.Add("Dry Fire");
    dryFire_->options = ProceduralAnimation::AutoStop;
    dryFire_->OnPlay(dryFire_->Add<SpringModifier>(spring(Vec3(0, 0, 0.004f), 20, 0.4f), spring(Vec3(0.8f, 0, 0), 20, 0.4f)));

    // Move sway from KINEMATION's sway layer: springs towards a pose that follows the
    // movement keys, so strafing tilts the weapon and stopping lets it settle.
    moveSwayPositionSpring_ = {Vec3(0.45f), Vec3(1.0f), Vec3(12.0f), Vec3(-1.2f, -0.5f, 1.2f)};
    moveSwayRotationSpring_ = {Vec3(0.4f), Vec3(1.0f), Vec3(10.0f), Vec3(-1.5f, 2.0f, -4.5f)};
}

// Akila's Player prefab: the camera's own procedural animations.
void RangePlayer::BuildCameraAnimations()
{
    cameraKick_ = cameraAnim_.Add("Camera Kick");
    cameraKick_->options = ProceduralAnimation::PerModifierConnections;
    {
        auto* kick = cameraKick_->Add<KickModifier>();
        kick->fixed = {Vec3(), FromUnityEuler({-3, 0, 1})};
        kick->random = {Vec3(), Vec3(0, 0, 5)};
        cameraKick_->OnPlay(kick);
        SpringPulse p, r;
        r.value = FromUnityEuler({-2, 0, 0});
        r.speed = 15.0f;
        r.fadeOutTime = 0.5f;
        r.weight = 0.35f;
        cameraKick_->OnPlay(cameraKick_->Add<SpringModifier>(p, r));
    }

    auto* breath = cameraAnim_.Add("Breath");
    breath->weight = 0.5f;
    auto* breathWave = breath->Add<WaveModifier>(WaveModifier::Profile{}, WaveModifier::Profile{FromUnityEuler({1, 0.2f, 0}), Vec3(1, 2, 0)});
    breathWave->speed = 0.4f;

    cameraLeanRight_ = cameraAnim_.Add("Lean Right");
    cameraLeanRight_->Add<MoveModifier>(PoseOffset{FromUnityPosition({0.3f, 0, 0}), FromUnityEuler({0, 0, -4})});
    cameraLeanLeft_ = cameraAnim_.Add("Lean Left");
    cameraLeanLeft_->Add<MoveModifier>(PoseOffset{FromUnityPosition({-0.3f, 0, 0}), FromUnityEuler({0, 0, 4})});

    cameraLand_ = cameraAnim_.Add("Land");
    cameraLand_->weight = 0.155f;
    cameraLand_->options = ProceduralAnimation::AutoStop | ProceduralAnimation::PerModifierConnections;
    {
        auto* kick = cameraLand_->Add<KickModifier>();
        kick->fixed = {FromUnityPosition({0, -1, 0}), Vec3()};
        cameraLand_->OnPlay(kick);
        SpringPulse p, r;
        p.value = FromUnityPosition({0, -1, 0});
        p.fadeOutTime = 0.4f;
        r.value = FromUnityEuler({2, 0, 0});
        cameraLand_->OnPlay(cameraLand_->Add<SpringModifier>(p, r));
    }
}

// KINEMATION's recoil asset for an AK: a strong climb with a sideways wander, much calmer
// when aimed. Rotation in degrees (positive pitch lifts the muzzle), position in metres
// (+Z pushes back into the shoulder).
void RangePlayer::BuildRecoil()
{
    RecoilData& d = recoilData_;
    d.pitch = {1.6f, 2.5f};
    d.yawLeft = {-0.9f, -0.3f};
    d.yawRight = {0.3f, 0.9f};
    d.rollLeft = {-3.0f, -1.2f};
    d.rollRight = {1.2f, 3.0f};
    d.kickBack = {0.022f, 0.032f};
    d.kickUp = {0.002f, 0.005f};
    d.kickRight = {-0.002f, 0.002f};
    d.aimRotationScale = Vec3(0.45f, 0.35f, 0.25f);
    d.aimPositionScale = Vec3(0.4f, 0.4f, 0.55f);
    d.smoothRotation = Vec3(28.0f);
    d.smoothPosition = Vec3(30.0f);
    d.extraRotation = Vec3(1.0f);
    d.extraPosition = Vec3(1.0f);
    d.noiseX = {-0.0016f, 0.0016f};
    d.noiseY = {-0.0012f, 0.0016f};
    d.noiseAcceleration[0] = d.noiseAcceleration[1] = 22.0f;
    d.noiseDamping[0] = d.noiseDamping[1] = 10.0f;
    d.noiseAimScale = 0.4f;
    d.pushAmount = 0.014f;
    d.pushAcceleration = 18.0f;
    d.pushDamping = 6.0f;
    d.swayPitch = {0.2f, 0.6f};
    d.swayYaw = {-0.7f, 0.7f};
    d.swayRollFromYaw = 1.4f;
    d.swayDamping = 6.0f;
    d.swayAcceleration = 12.0f;
    d.swayAimScale = 0.3f;
    d.swayPivotOffset = Vec3(0, 0.02f, -0.3f);
    d.pitchProgress = {10.0f, 4.0f, 0.45f};
    d.upProgress = {10.0f, 4.0f, 0.0012f};
    d.aimProgressScale = 0.6f;
    d.hipPivotOffset = Vec3(0, 0.02f, 0.18f);
    d.aimPivotOffset = Vec3(0, 0.1f, 0.2f);
    d.alternateRoll = true;
    d.playRate = 1.0f;
    d.semiRotation = VectorCurve::Uniform(Keys({{0, 0}, {0.045f, 1}, {0.13f, 0.35f}, {0.26f, 0}}));
    d.semiPosition = VectorCurve::Uniform(Keys({{0, 0}, {0.03f, 1}, {0.11f, 0.3f}, {0.22f, 0}}));
    d.autoRotation = VectorCurve::Uniform(Keys({{0, 0}, {0.04f, 1}, {0.1f, 0.45f}, {0.24f, 0}}));
    d.autoPosition = VectorCurve::Uniform(Keys({{0, 0}, {0.03f, 1}, {0.1f, 0.35f}, {0.2f, 0}}));
    recoil_.Init(&recoilData_, kRoundsPerMinute, FireMode::Auto);
}

// Reload, inspect and equip as keyframed weapon motion (degrees: +X lifts the muzzle,
// +Y turns it left, +Z rolls the top left; metres: +X right, +Y up, +Z back).
void RangePlayer::BuildClips()
{
    equipClip_.length = 0.6f;
    equipClip_.pivot = Vec3(0, 0, 0.1f);
    equipClip_.rotation = {Keys({{0, -38}, {0.6f, 0}}), Keys({{0, 16}, {0.6f, 0}}), Keys({{0, -10}, {0.6f, 0}})};
    equipClip_.position = {Keys({{0, 0.02f}, {0.6f, 0}}), Keys({{0, -0.24f}, {0.6f, 0}}), Keys({{0, 0.06f}, {0.6f, 0}})};

    // Tactical reload: tilt the magazine well towards the camera, swap the magazine (see
    // UpdateAction for its own motion), knock it home at 1.45 s, come back.
    reloadClip_.length = 2.2f;
    reloadClip_.pivot = magazinePivot_;
    reloadClip_.rotation = {
        Keys({{0, 0}, {0.35f, 9}, {0.9f, 11}, {1.38f, 7}, {1.5f, 11}, {1.85f, 3}, {2.2f, 0}}),
        Keys({{0, 0}, {0.35f, 10}, {1.6f, 9}, {2.2f, 0}}),
        Keys({{0, 0}, {0.35f, 26}, {1.38f, 24}, {1.5f, 29}, {2.0f, 4}, {2.2f, 0}}),
    };
    reloadClip_.position = {
        Keys({{0, 0}, {0.35f, -0.045f}, {1.6f, -0.04f}, {2.2f, 0}}),
        Keys({{0, 0}, {0.35f, -0.03f}, {1.38f, -0.026f}, {1.48f, -0.012f}, {1.62f, -0.028f}, {2.2f, 0}}),
        Keys({{0, 0}, {0.35f, 0.03f}, {1.8f, 0.022f}, {2.2f, 0}}),
    };

    // Empty reload: the same, then roll further to reach the charging handle and work it.
    reloadEmptyClip_.length = 2.9f;
    reloadEmptyClip_.pivot = magazinePivot_;
    reloadEmptyClip_.rotation = {
        Keys({{0, 0}, {0.35f, 9}, {0.9f, 11}, {1.38f, 7}, {1.5f, 11}, {1.8f, 6}, {2.05f, 9}, {2.6f, 2}, {2.9f, 0}}),
        Keys({{0, 0}, {0.35f, 10}, {1.6f, 9}, {1.85f, 16}, {2.25f, 14}, {2.9f, 0}}),
        Keys({{0, 0}, {0.35f, 26}, {1.38f, 24}, {1.5f, 29}, {1.8f, 40}, {2.25f, 37}, {2.65f, 5}, {2.9f, 0}}),
    };
    reloadEmptyClip_.position = {
        Keys({{0, 0}, {0.35f, -0.045f}, {1.6f, -0.04f}, {1.85f, -0.055f}, {2.25f, -0.05f}, {2.9f, 0}}),
        Keys({{0, 0}, {0.35f, -0.03f}, {1.38f, -0.026f}, {1.48f, -0.012f}, {1.62f, -0.028f}, {2.06f, -0.02f}, {2.2f, -0.034f}, {2.9f, 0}}),
        Keys({{0, 0}, {0.35f, 0.03f}, {1.85f, 0.03f}, {2.06f, 0.042f}, {2.2f, 0.026f}, {2.9f, 0}}),
    };

    // Inspect: show the left side, then the right side with the ejection port.
    inspectClip_.length = 3.6f;
    inspectClip_.pivot = Vec3(0, 0.03f, -0.18f);
    inspectClip_.rotation = {
        Keys({{0, 0}, {0.55f, 12}, {1.5f, 15}, {2.1f, 6}, {3.0f, 8}, {3.6f, 0}}),
        Keys({{0, 0}, {0.55f, 34}, {1.5f, 30}, {2.1f, -22}, {3.0f, -26}, {3.6f, 0}}),
        Keys({{0, 0}, {0.55f, 48}, {1.5f, 52}, {2.1f, -38}, {3.0f, -42}, {3.6f, 0}}),
    };
    inspectClip_.position = {
        Keys({{0, 0}, {0.55f, -0.08f}, {1.5f, -0.075f}, {2.1f, -0.05f}, {3.0f, -0.05f}, {3.6f, 0}}),
        Keys({{0, 0}, {0.55f, 0.035f}, {3.0f, 0.03f}, {3.6f, 0}}),
        Keys({{0, 0}, {0.55f, 0.07f}, {3.0f, 0.065f}, {3.6f, 0}}),
    };
}

Actor* RangePlayer::SpawnPart(const char* part)
{
    Actor* actor = GetWorld()->SpawnActor<Actor>(Transform{});
    actor->name = std::string("AK-47 ") + part;
    for (const MeshSection& section : assets_.rifle->sections) {
        if (section.part != part) continue;
        auto* mesh = actor->AddComponent<StaticMeshComponent>(section.mesh, section.baseColor, section.roughness, section.metallic);
        mesh->SetCastShadow(false); // a weapon with no one holding it would cast a floating shadow
    }
    return actor;
}

void RangePlayer::SpawnWeapon()
{
    World& world = *GetWorld();
    body_ = SpawnPart("body");
    bolt_ = SpawnPart("bolt");
    magazine_ = SpawnPart("magazine");

    flash_ = world.SpawnActor<Actor>(At(Vec3(), Quat(), Vec3(0.0f)));
    flash_->AddComponent<StaticMeshComponent>(assets_.sphere, Vec3(1.0f, 0.62f, 0.3f), 0.5f, 0.0f, Vec3(60.0f, 26.0f, 7.0f), false)->SetCastShadow(false);
    flashLight_ = world.SpawnActor<Actor>(At(Vec3(0, -500, 0)));
    flashLight_->AddComponent<PointLightComponent>(Vec3(1.0f, 0.62f, 0.3f), 40.0f, 6.0f);

    for (int i = 0; i < 40; ++i) {
        Casing casing;
        casing.actor = world.SpawnActor<Actor>(At(Vec3(0, -500, 0), Quat(), Vec3(0.0f)));
        casing.actor->AddComponent<StaticMeshComponent>(assets_.box, Vec3(0.86f, 0.64f, 0.3f), 0.32f, 1.0f)->SetCastShadow(false);
        casings_.push_back(casing);
    }
    for (int i = 0; i < 80; ++i) {
        Actor* mark = world.SpawnActor<Actor>(At(Vec3(0, -500, 0), Quat(), Vec3(0.0f)));
        mark->AddComponent<StaticMeshComponent>(assets_.sphere, Vec3(0.04f, 0.035f, 0.03f), 0.9f, 0.0f)->SetCastShadow(false);
        marks_.push_back(mark);
    }
    for (int i = 0; i < 10; ++i) {
        Spark spark;
        spark.actor = world.SpawnActor<Actor>(At(Vec3(0, -500, 0), Quat(), Vec3(0.0f)));
        spark.actor->AddComponent<StaticMeshComponent>(assets_.sphere, Vec3(1.0f, 0.8f, 0.5f), 0.5f, 0.0f, Vec3(40.0f, 26.0f, 10.0f), false)->SetCastShadow(false);
        sparks_.push_back(spark);
    }
}

// ---- per frame ----------------------------------------------------------------------------

void RangePlayer::Tick(float dt)
{
    if (dt <= 0.0f) return;
    time_ += dt;

    Look();
    Move(dt);
    UpdateWeapon(dt);
    UpdateAction(dt);

    // Feed the procedural animations.
    const float speed = Length(Vec3(velocity_.x, 0, velocity_.z));
    const float aimWeight = aim_->Progress();
    walkWave_->speed = speed;
    walkWave_->amount = (grounded_ ? speed : 0.0f) * (1.0f - 0.75f * aimWeight);
    // Mouse points per second, scaled so a brisk turn gives a few degrees of lag.
    const float swayX = lookX_ / dt * 0.05f, swayY = -lookY_ / dt * 0.05f;
    sway_->inputX = swayAim_->inputX = swayX;
    sway_->inputY = swayAim_->inputY = swayY;
    aim_->Hold(aiming_);
    sprint_->Hold(sprinting_);
    crouch_->Hold(crouched_);
    leanLeft_->Hold(input_.keys['q'] && !sprinting_);
    leanRight_->Hold(input_.keys['e'] && !sprinting_);
    cameraLeanLeft_->Hold(input_.keys['q'] && !sprinting_);
    cameraLeanRight_->Hold(input_.keys['e'] && !sprinting_);
    wall_->Hold(wallDistance_ < 0.8f && action_ != Action::Inspect);
    weaponAnim_.Tick(dt);
    cameraAnim_.Tick(dt);

    // KINEMATION move sway.
    const Vec3 sway(moveInput_.y, moveInput_.x, moveInput_.x); // rotation targets: pitch, yaw, roll
    moveSwayTarget_ = Lerp(moveSwayTarget_, Vec3(moveInput_.x, moveInput_.y, moveInput_.y), ExpDecayAlpha(8.0f, dt));
    const float moveSwayScale = 1.0f - 0.7f * aimWeight;
    moveSwayPosition_ = VectorSpringInterp(moveSwayPosition_, moveSwayTarget_ * (moveSwayScale / 100.0f), moveSwayPositionSpring_, moveSwayPositionState_, dt);
    moveSwayRotation_ = VectorSpringInterp(moveSwayRotation_, sway * moveSwayScale, moveSwayRotationSpring_, moveSwayRotationState_, dt);

    recoil_.aiming = aimWeight > 0.5f;
    recoil_.Tick(dt);

    Pose();
    UpdateEffects(dt);
    previous_ = input_;
}

void RangePlayer::Look()
{
    const float sensitivity = 0.0022f * (aiming_ ? 0.6f : 1.0f); // radians per point
    lookX_ = input_.mouseDeltaX;
    lookY_ = input_.mouseDeltaY;
    yaw_ -= lookX_ * sensitivity;
    pitch_ = Clamp(pitch_ - lookY_ * sensitivity, Radians(-88.0f), Radians(88.0f));
}

// The highest walkable top under the player's feet, at most `reach` above them.
float RangePlayer::GroundBelow(const Vec3& feet, float reach) const
{
    constexpr float kRadius = 0.3f;
    float ground = -1e9f;
    for (const Solid& s : solids_) {
        if (feet.x < s.lo.x - kRadius || feet.x > s.hi.x + kRadius || feet.z < s.lo.z - kRadius || feet.z > s.hi.z + kRadius) continue;
        if (s.hi.y <= feet.y + reach) ground = Max(ground, s.hi.y);
    }
    return ground;
}

// FirstPersonController: SmoothDamped acceleration towards the wanted speed, gravity, jumps,
// crouching, against the level's boxes.
void RangePlayer::Move(float dt)
{
    constexpr float kWalk = 5.0f, kCrouch = 3.0f, kSprint = 8.0f, kAimFactor = 0.5f; // m/s; aimWalkPlayerSpeed
    constexpr float kAcceleration = 0.1f, kRadius = 0.35f, kStep = 0.36f, kJumpHeight = 1.15f;

    const InputState& in = input_;
    if (in.keysPressed['c']) crouched_ = !crouched_;
    moveInput_ = Vec3(static_cast<float>(in.keys['d']) - static_cast<float>(in.keys['a']), static_cast<float>(in.keys['w']) - static_cast<float>(in.keys['s']), 0.0f);

    const bool wantsAim = in.rightMouseDown && action_ != Action::Inspect && action_ != Action::Equip;
    sprinting_ = in.shift && moveInput_.y > 0.0f && grounded_ && !wantsAim && !in.mouseDown;
    if (sprinting_) crouched_ = false;
    aiming_ = wantsAim && action_ != Action::Reload && action_ != Action::ReloadEmpty;

    const Vec3 forward(-std::sin(yaw_), 0.0f, -std::cos(yaw_));
    const Vec3 right(std::cos(yaw_), 0.0f, -std::sin(yaw_));
    Vec3 wish = forward * moveInput_.y + right * moveInput_.x;
    if (LengthSq(wish) > 1.0f) wish = Normalize(wish);
    float speed = sprinting_ ? kSprint : (crouched_ ? kCrouch : kWalk);
    if (aiming_) speed *= kAimFactor;
    const Vec3 wanted = wish * speed;
    const float smoothing = grounded_ ? kAcceleration : 0.6f; // little air control
    velocity_.x = SmoothDamp(velocity_.x, wanted.x, hSmoothVelocity_.x, smoothing, dt);
    velocity_.z = SmoothDamp(velocity_.z, wanted.z, hSmoothVelocity_.z, smoothing, dt);

    if (grounded_ && in.keysPressed[' ']) {
        velocity_.y = std::sqrt(2.0f * kGravity * kJumpHeight);
        grounded_ = false;
        crouched_ = false;
        jump_->Play(0.0f);
    }

    // Eye height eases between standing and crouching (crouchTime 0.1 s).
    eyeHeight_ = SmoothDamp(eyeHeight_, crouched_ ? 1.12f : 1.65f, eyeVelocity_, 0.1f, dt);
    const float height = eyeHeight_ + 0.12f;

    // Horizontal: move, then push out of every box the body overlaps. On the ground the player
    // steps up small ledges; in the air only what the feet have already cleared.
    const float step = grounded_ ? kStep : 0.05f;
    feet_.x += velocity_.x * dt;
    feet_.z += velocity_.z * dt;
    for (const Solid& s : solids_) {
        if (feet_.y >= s.hi.y - step || feet_.y + height <= s.lo.y) continue; // can step onto it, or it is overhead
        const float cx = Clamp(feet_.x, s.lo.x, s.hi.x), cz = Clamp(feet_.z, s.lo.z, s.hi.z);
        float dx = feet_.x - cx, dz = feet_.z - cz;
        const float d2 = dx * dx + dz * dz;
        if (d2 >= kRadius * kRadius) continue;
        if (d2 > 1e-10f) {
            const float d = std::sqrt(d2), push = kRadius - d;
            feet_.x += dx / d * push;
            feet_.z += dz / d * push;
        } else { // centre inside the box: leave by the nearest side
            const float out[4] = {feet_.x - s.lo.x, s.hi.x - feet_.x, feet_.z - s.lo.z, s.hi.z - feet_.z};
            int side = 0;
            for (int k = 1; k < 4; ++k) side = out[k] < out[side] ? k : side;
            if (side == 0) feet_.x = s.lo.x - kRadius;
            if (side == 1) feet_.x = s.hi.x + kRadius;
            if (side == 2) feet_.z = s.lo.z - kRadius;
            if (side == 3) feet_.z = s.hi.z + kRadius;
        }
        // Stop pushing into the wall.
        const Vec3 normal = Normalize(Vec3(feet_.x - cx, 0, feet_.z - cz), Vec3());
        const float into = Dot(Vec3(velocity_.x, 0, velocity_.z), normal);
        if (into < 0.0f) velocity_ -= normal * into;
    }

    // Vertical: gravity, landing, stepping up small ledges.
    const float ground = GroundBelow(feet_, step);
    if (!grounded_) velocity_.y -= kGravity * dt;
    float nextY = feet_.y + velocity_.y * dt;
    for (const Solid& s : solids_) { // head against a ceiling
        if (velocity_.y > 0.0f && feet_.x > s.lo.x && feet_.x < s.hi.x && feet_.z > s.lo.z && feet_.z < s.hi.z && feet_.y + height <= s.lo.y &&
            nextY + height > s.lo.y) {
            nextY = s.lo.y - height;
            velocity_.y = 0.0f;
        }
    }
    if (velocity_.y <= 0.0f && nextY <= ground) {
        if (!grounded_) {
            const float impact = Clamp(-velocity_.y / 6.0f, 0.3f, 1.5f);
            land_->weight = 0.54f * impact;
            cameraLand_->weight = 0.155f * impact;
            land_->Play(0.0f);
            cameraLand_->Play(0.0f);
        }
        feet_.y = ground;
        velocity_.y = 0.0f;
        grounded_ = true;
    } else {
        feet_.y = nextY;
        grounded_ = false;
    }
    if (feet_.y < -20.0f) { // fell out of the world
        feet_ = Vec3(0, 0, 2.2f);
        velocity_ = Vec3();
    }
}

// The firearm: fire rate, modes, magazine and reserve, spread, hits.
void RangePlayer::UpdateWeapon(float)
{
    const InputState& in = input_;
    const bool trigger = in.mouseDown, pulled = trigger && !previous_.mouseDown, released = !trigger && previous_.mouseDown;
    const bool busy = action_ == Action::Reload || action_ == Action::ReloadEmpty || action_ == Action::Inspect;

    if (in.keysPressed['v'] && !busy) {
        automatic_ = !automatic_;
        recoil_.fireMode = automatic_ ? FireMode::Auto : FireMode::Semi;
        selector_->Play(0.0f);
    }
    if (in.keysPressed['r'] && ammo_ < kMagazine && reserve_ > 0 && !busy) StartAction(ammo_ == 0 ? Action::ReloadEmpty : Action::Reload);
    if (in.keysPressed['f'] && action_ == Action::None) StartAction(Action::Inspect);

    if (action_ == Action::Inspect && pulled) action_ = Action::None; // firing cancels inspecting
    const bool ready = action_ == Action::None || (action_ == Action::Equip && actionTime_ > 0.35f);
    const bool canFire = ready && sprint_->Progress() < 0.35f && wallDistance_ >= 0.8f;

    if (pulled && ammo_ == 0 && ready) {
        dryFire_->Play(0.0f);
        if (reserve_ > 0) StartAction(Action::ReloadEmpty);
    }
    const float interval = 60.0f / kRoundsPerMinute;
    if (canFire && ammo_ > 0 && trigger && (automatic_ || pulled)) {
        if (time_ - nextShot_ > interval) nextShot_ = time_; // the trigger rested: no catching up
        while (ammo_ > 0 && nextShot_ <= time_ + 1e-4f) {
            Fire();
            nextShot_ += interval;
            if (!automatic_) break;
        }
    }
    if (released || (trigger && ammo_ == 0)) recoil_.Stop();
    if (!trigger && time_ - lastShot_ > 0.25f) burst_ = 0;
}

void RangePlayer::Fire()
{
    --ammo_;
    ++burst_;
    lastShot_ = time_;
    recoil_.aiming = aim_->Progress() > 0.5f;
    recoil_.Play(time_);
    cameraKick_->weight = aiming_ ? 0.6f : 1.0f;
    cameraKick_->Play(0.0f);
    flashAge_ = 0.0f;

    // The view climbs (the part of recoil the player has to pull back down).
    const float aimScale = aiming_ ? 0.6f : 1.0f;
    pitch_ = Clamp(pitch_ + Radians(rng_.Range(0.3f, 0.5f) * aimScale), Radians(-88.0f), Radians(88.0f));
    yaw_ += Radians(rng_.Signed(0.22f) * aimScale);

    // Spread grows with movement and with each round of a burst.
    const float moving = Clamp(Length(Vec3(velocity_.x, 0, velocity_.z)) / 5.0f, 0.0f, 1.5f);
    const float spreadDegrees = (aiming_ ? 0.12f : 1.4f) + moving * (aiming_ ? 0.6f : 2.0f) + Min(static_cast<float>(burst_), 12.0f) * 0.12f;
    const float angle = rng_.Next() * 2.0f * kPi, radius = Radians(spreadDegrees) * std::sqrt(rng_.Next());
    const Transform camera = CameraTransform();
    const Vec3 direction = Normalize(Rotate(camera.rotation, Vec3(std::cos(angle) * radius, std::sin(angle) * radius, -1.0f)));

    physics::RayHit hit;
    if (GetWorld()->Physics().RayCast(camera.position, direction, 400.0f, hit)) PlaceHit(hit, direction);

    // A casing out of the ejection port: right, up, a little back, spinning.
    Casing& c = casings_[nextCasing_++ % casings_.size()];
    const Quat gun = weaponWorld_.rotation;
    c.position = weaponWorld_.position + Rotate(gun, ejectionPort_);
    c.velocity = Rotate(gun, Vec3(rng_.Range(2.4f, 3.4f), rng_.Range(1.3f, 2.1f), rng_.Range(0.1f, 0.6f))) + velocity_;
    c.rotation = gun * Quat::FromAxisAngle(Vec3(0, 1, 0), kPi * 0.5f);
    c.spin = Vec3(rng_.Signed(25.0f), rng_.Signed(25.0f), rng_.Range(15.0f, 35.0f));
    c.age = 0.0f;
}

void RangePlayer::PlaceHit(const physics::RayHit& hit, const Vec3& direction)
{
    physics::PhysicsWorld& physics = GetWorld()->Physics();
    const float mass = physics.GetMass(hit.body);
    if (mass > 0.0f) {
        // A real 7.62x39 round carries about 6 N s, which barely nudges a crate; this is a game,
        // so hits push harder, capped so light props fly rather than vanish.
        physics.ApplyImpulseAtPoint(hit.body, direction * Min(30.0f, mass * 6.0f), hit.point);
    } else {
        Actor* mark = marks_[nextMark_++ % marks_.size()];
        mark->SetTransform(At(hit.point + hit.normal * 0.002f, Quat(), Vec3(0.032f, 0.032f, 0.032f)));
    }
    Spark& spark = sparks_[nextSpark_++ % sparks_.size()];
    spark.age = 0.0f;
    spark.actor->SetTransform(At(hit.point + hit.normal * 0.02f, Quat(), Vec3(0.07f)));
}

void RangePlayer::StartAction(Action action)
{
    action_ = action;
    actionTime_ = 0.0f;
    magazineSwapped_ = false;
    if (action == Action::Equip) show_->Play(0.0f);
    if (action == Action::Reload || action == Action::ReloadEmpty) recoil_.Stop();
}

// Timeline of the current action, including the magazine's and bolt's own motion.
void RangePlayer::UpdateAction(float dt)
{
    magazineRock_ = magazineDrop_ = boltPull_ = 0.0f;
    if (action_ == Action::None) return;
    actionTime_ += dt;
    const float t = actionTime_;

    if (action_ == Action::Reload || action_ == Action::ReloadEmpty) {
        // Old magazine: rock forward off its catch, then fall away.
        if (t < 0.9f) {
            magazineRock_ = 18.0f * Between(t, 0.4f, 0.55f);
            const float fall = Clamp((t - 0.5f) / 0.4f, 0.0f, 1.0f);
            magazineDrop_ = 0.5f * fall * fall;
        } else {
            // New one: up from below with its front tilted in, then rocked home.
            magazineDrop_ = 0.42f * (1.0f - Between(t, 0.95f, 1.32f));
            magazineRock_ = 18.0f * (1.0f - Between(t, 1.32f, 1.45f));
        }
        if (!magazineSwapped_ && t >= 1.45f) {
            magazineSwapped_ = true;
            const int take = Min(kMagazine - ammo_, reserve_);
            ammo_ += take;
            reserve_ -= take;
        }
        if (action_ == Action::ReloadEmpty) boltPull_ = Between(t, 1.92f, 2.06f) * (1.0f - Between(t, 2.16f, 2.2f));
    }

    const MotionClip* clip = action_ == Action::Equip ? &equipClip_
                           : action_ == Action::Reload ? &reloadClip_
                           : action_ == Action::ReloadEmpty ? &reloadEmptyClip_
                           : &inspectClip_;
    if (t >= clip->length) action_ = Action::None;
}

void RangePlayer::UpdateEffects(float dt)
{
    // Muzzle flash: two frames or so, a random roll and size each shot.
    flashAge_ += dt;
    const bool flashing = flashAge_ < 0.035f;
    if (flashing) {
        const Vec3 at = weaponWorld_.position + Rotate(weaponWorld_.rotation, muzzle_ + Vec3(0, 0, -0.07f));
        const float size = rng_.Range(0.8f, 1.2f);
        const Quat roll = Quat::FromAxisAngle(Vec3(0, 0, 1), rng_.Range(0.0f, kPi));
        flash_->SetTransform(At(at, weaponWorld_.rotation * roll, Vec3(0.07f, 0.07f, 0.17f) * size));
        flashLight_->SetPosition(at + Rotate(weaponWorld_.rotation, Vec3(0, 0.05f, -0.2f)));
    } else if (flash_->GetTransform().scale.x > 0.0f) {
        flash_->SetTransform(At(Vec3(0, -500, 0), Quat(), Vec3(0.0f)));
        flashLight_->SetPosition(Vec3(0, -500, 0));
    }

    // Casings: thrown, spinning, bouncing on whatever they land on, gone after a while.
    for (Casing& c : casings_) {
        if (c.age > 6.0f) continue;
        c.age += dt;
        if (c.age > 6.0f) {
            c.actor->SetTransform(At(Vec3(0, -500, 0), Quat(), Vec3(0.0f)));
            continue;
        }
        c.velocity.y -= kGravity * dt;
        c.position += c.velocity * dt;
        const float floor = GroundBelow(c.position, 0.05f) + 0.006f;
        if (c.position.y < floor && c.velocity.y < 0.0f) {
            c.position.y = floor;
            c.velocity = Vec3(c.velocity.x * 0.55f, -c.velocity.y * 0.3f, c.velocity.z * 0.55f);
            c.spin = c.spin * 0.5f;
            if (std::fabs(c.velocity.y) < 0.3f) c.velocity.y = 0.0f;
        }
        const float spin = Length(c.spin);
        if (spin > 1e-3f) c.rotation = Normalize(Quat::FromAxisAngle(c.spin / spin, spin * dt) * c.rotation);
        c.actor->SetTransform(At(c.position, c.rotation, Vec3(0.0115f, 0.0115f, 0.039f)));
    }

    for (Spark& s : sparks_) {
        if (s.age > 1.0f) continue;
        s.age += dt;
        const float size = s.age < 0.08f ? 0.07f * (1.0f - s.age / 0.08f) : 0.0f;
        Transform t = s.actor->GetTransform();
        t.scale = Vec3(size);
        s.actor->SetTransform(t);
        if (size == 0.0f) s.age = 2.0f;
    }
}

Transform RangePlayer::CameraTransform() const
{
    const PoseOffset camera = cameraAnim_.Result();
    const Quat yaw = Quat::FromAxisAngle(Vec3(0, 1, 0), yaw_);
    Transform t;
    t.rotation = Normalize(yaw * Quat::FromAxisAngle(Vec3(1, 0, 0), pitch_) * EulerDegrees(camera.rotation));
    t.position = feet_ + Vec3(0, eyeHeight_, 0) + Rotate(yaw, camera.position);
    return t;
}

// Puts the camera, then the weapon and its parts, where this frame's animation says.
void RangePlayer::Pose()
{
    cameraWorld_ = CameraTransform();
    const Quat camera = cameraWorld_.rotation;

    // How close is the nearest wall straight ahead?
    physics::RayHit hit;
    const Vec3 ahead = Rotate(camera, Vec3(0, 0, -1));
    wallDistance_ = GetWorld()->Physics().RayCast(cameraWorld_.position, ahead, 2.0f, hit) ? hit.distance : 1e9f;

    // Weapon in camera space: hip pose plus every procedural offset (Akila), move sway
    // (KINEMATION), recoil (KINEMATION) and the current keyframed motion.
    const PoseOffset offset = weaponAnim_.Result();
    Vec3 position = hipPosition_ + offset.position + moveSwayPosition_;
    Quat rotation = EulerDegrees(offset.rotation + moveSwayRotation_);
    position += Rotate(rotation, recoil_.OutPosition());
    rotation = rotation * recoil_.OutRotation();

    if (action_ != Action::None) {
        const MotionClip& clip = action_ == Action::Equip ? equipClip_
                               : action_ == Action::Reload ? reloadClip_
                               : action_ == Action::ReloadEmpty ? reloadEmptyClip_
                               : inspectClip_;
        const Quat turn = EulerDegrees(clip.rotation.Evaluate(actionTime_));
        position += Rotate(rotation, clip.position.Evaluate(actionTime_) + clip.pivot - Rotate(turn, clip.pivot));
        rotation = rotation * turn;
    }

    weaponWorld_.rotation = Normalize(camera * rotation);
    weaponWorld_.position = cameraWorld_.position + Rotate(camera, position);
    body_->SetTransform(weaponWorld_);

    // The bolt carrier cycles back and forward with every round, or is worked by hand.
    const float sinceShot = time_ - lastShot_;
    const float cycle = sinceShot < 0.07f ? (sinceShot < 0.025f ? sinceShot / 0.025f : 1.0f - (sinceShot - 0.025f) / 0.045f) : 0.0f;
    Transform bolt = weaponWorld_;
    bolt.position += Rotate(weaponWorld_.rotation, Vec3(0, 0, boltTravel_ * Max(cycle, boltPull_)));
    bolt_->SetTransform(bolt);

    // The magazine rocks about its front lug and drops straight down out of the well.
    const Quat rock = Quat::FromAxisAngle(Vec3(1, 0, 0), Radians(magazineRock_));
    const Vec3 local = magazinePivot_ - Rotate(rock, magazinePivot_) + Vec3(0, -magazineDrop_, 0);
    Transform magazine;
    magazine.rotation = Normalize(weaponWorld_.rotation * rock);
    magazine.position = weaponWorld_.position + Rotate(weaponWorld_.rotation, local);
    magazine_->SetTransform(magazine);

    const float aimWeight = aim_->Progress();
    view_.position = cameraWorld_.position;
    view_.target = cameraWorld_.position + ahead;
    view_.up = Rotate(camera, Vec3(0, 1, 0));
    view_.fovY = Radians(Lerp(70.0f, 55.0f, aimWeight));
    view_.zNear = 0.02f; // the weapon sits a hand's width from the eye
    view_.zFar = 300.0f;
}

std::string RangePlayer::Status() const
{
    const char* doing = action_ == Action::Reload || action_ == Action::ReloadEmpty ? "  ·  reloading"
                      : action_ == Action::Inspect ? "  ·  inspecting"
                      : "";
    char line[128];
    std::snprintf(line, sizeof(line), "Ember  ·  AK-47  %d / %d  ·  %s%s", ammo_, reserve_, automatic_ ? "AUTO" : "SEMI", doing);
    return line;
}

} // namespace

// ---- the range ------------------------------------------------------------------------------

Player* BuildRange(World& world, const RangeAssets& assets)
{
    world.RenderCommands().Enqueue([](RenderScene& scene) {
        scene.sky.skyColor = Vec3(0.42f, 0.58f, 0.92f);
        scene.sky.groundColor = Vec3(0.36f, 0.31f, 0.26f);
        scene.sky.intensity = 1.0f;
    });
    world.SpawnActor<Actor>(At(Vec3(), SunRotation(Vec3(0.42f, -1.0f, 0.55f))))->AddComponent<DirectionalLightComponent>(Vec3(1.0f, 0.93f, 0.82f), 3.6f);

    std::vector<Solid> solids;
    Builder b{world, assets, solids};
    const Vec3 concrete(0.5f, 0.49f, 0.46f), wall(0.62f, 0.58f, 0.5f), wood(0.48f, 0.32f, 0.19f), steel(0.32f, 0.33f, 0.35f);
    const Vec3 paint(0.92f, 0.45f, 0.12f), white(0.86f, 0.85f, 0.82f);

    // Floor, side walls, the berm at the far end and the wall behind the firing line.
    b.Block(Vec3(0, -0.5f, -20), Vec3(31, 1, 71), concrete, 0.92f);
    b.Block(Vec3(-15.25f, 2.5f, -20), Vec3(0.5f, 5, 71), wall);
    b.Block(Vec3(15.25f, 2.5f, -20), Vec3(0.5f, 5, 71), wall);
    b.Block(Vec3(0, 3.5f, -55.25f), Vec3(31, 7, 0.5f), Vec3(0.38f, 0.29f, 0.2f), 0.95f);
    b.Block(Vec3(0, 2.5f, 15.25f), Vec3(31, 5, 0.5f), wall);

    // A roof over the firing line, on four posts, with lamps under it.
    b.Block(Vec3(0, 3.6f, 7.5f), Vec3(31, 0.25f, 11), Vec3(0.3f, 0.3f, 0.32f), 0.7f, 0.0f, Vec3(), false);
    for (float x : {-9.0f, -3.0f, 3.0f, 9.0f}) b.Block(Vec3(x, 1.75f, 2.2f), Vec3(0.25f, 3.5f, 0.25f), steel, 0.5f, 0.8f);
    b.Light(Vec3(-5, 3.2f, 5), Vec3(1.0f, 0.86f, 0.7f), 10.0f, 7.0f);
    b.Light(Vec3(5, 3.2f, 5), Vec3(1.0f, 0.86f, 0.7f), 10.0f, 7.0f);

    // Firing benches with gaps to walk down range, and lane lines on the floor.
    for (float x : {-8.0f, 0.0f, 8.0f}) b.Block(Vec3(x, 0.45f, 1.0f), Vec3(x == 0.0f ? 3.0f : 5.0f, 0.9f, 0.7f), wood, 0.7f);
    for (float x : {-10.0f, -5.0f, 5.0f, 10.0f}) b.Block(Vec3(x, 0.004f, -24), Vec3(0.08f, 0.01f, 48), white, 0.8f, 0.0f, Vec3(), false);

    // Distance boards: 10, 20, 30 and 45 metres.
    for (float z : {-10.0f, -20.0f, -30.0f, -45.0f}) {
        for (float x : {-14.6f, 14.6f}) b.Block(Vec3(x, 1.5f, z), Vec3(0.6f, 0.8f, 0.08f), white, 0.6f, 0.0f, Vec3(0.6f, 0.55f, 0.45f), false);
    }

    // Steel plates on posts at 20 m and 45 m; bullets leave marks and sparks on them.
    for (float x : {-6.0f, 0.0f, 6.0f}) {
        b.Block(Vec3(x, 0.6f, -20), Vec3(0.08f, 1.2f, 0.08f), steel, 0.5f, 0.8f);
        b.Block(Vec3(x, 1.5f, -20), Vec3(0.5f, 0.65f, 0.04f), paint, 0.45f, 0.6f, Vec3(), false);
    }
    for (float x : {-4.0f, 4.0f}) {
        b.Block(Vec3(x, 0.9f, -45), Vec3(0.1f, 1.8f, 0.1f), steel, 0.5f, 0.8f);
        b.Block(Vec3(x, 2.1f, -45), Vec3(0.9f, 1.1f, 0.05f), white, 0.5f, 0.5f, Vec3(), false);
    }

    // Things to knock over: a crate pyramid, cans on a shelf, balls on pedestals.
    const float crate = 0.5f;
    for (int row = 0; row < 3; ++row) {
        for (int i = 0; i < 3 - row; ++i) {
            const float x = -7.0f + (static_cast<float>(i) - static_cast<float>(2 - row) * 0.5f) * (crate + 0.02f);
            b.Crate(Vec3(x, crate * 0.5f + static_cast<float>(row) * crate, -12), Vec3(crate), wood, 90.0f, static_cast<float>(row * 7));
        }
    }
    b.Block(Vec3(5, 0.5f, -9), Vec3(2.6f, 1.0f, 0.5f), wood, 0.75f);
    for (int i = 0; i < 8; ++i) {
        const Vec3 color = i % 2 ? Vec3(0.75f, 0.12f, 0.1f) : Vec3(0.2f, 0.45f, 0.75f);
        b.Crate(Vec3(3.95f + static_cast<float>(i) * 0.3f, 1.07f, -9), Vec3(0.08f, 0.14f, 0.08f), color, 280.0f);
    }
    for (float x : {-2.5f, 2.5f}) {
        b.Block(Vec3(x, 0.55f, -16), Vec3(0.3f, 1.1f, 0.3f), white, 0.8f);
        b.Ball(Vec3(x, 1.29f, -16), 0.18f, Vec3(0.95f, 0.8f, 0.2f), 120.0f, 0.3f, 0.0f);
    }

    // Cover to move between, low enough to jump onto.
    b.Block(Vec3(-9, 0.5f, -5), Vec3(2.2f, 1.0f, 0.6f), concrete, 0.9f);
    b.Block(Vec3(9, 0.5f, -5), Vec3(2.2f, 1.0f, 0.6f), concrete, 0.9f);
    b.Block(Vec3(-11.5f, 0.3f, -26), Vec3(3, 0.6f, 3), concrete, 0.9f);

    return world.SpawnActor<RangePlayer>(At(Vec3(0, 0, 2.2f)), assets, std::move(solids));
}

} // namespace shooter
