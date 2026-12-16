// Ember demo.
//
//   Demo                       open a window on the lighting gallery
//   Demo --scene playground    the physics playground instead (pyramid, tower, cannon)
//   Demo --scene circus --menu start with the scene picker open
//   Demo --scene range         first person with the AK-47 (see Shooter.cpp for its controls)
//   Demo --offscreen           render without a window (use with --frames and --screenshot)
//   Demo --frames N            stop after N frames
//   Demo --keys 60:esc,90:2    press keys at the given frames (esc, enter, up, down, lmb, rmb, shift or one
//                              character); 60:+w holds W down from frame 60, 120:-w lets it go; 30:dx-200
//                              moves the mouse 200 points left (dy: down). Offscreen runs get the same
//                              input, so a range run can look around, fire, aim and reload.
//   Demo --spin                turn the camera a little every frame (to measure a moving view)
//   Demo --screenshot out.png  save the last frame (offscreen only)
//   Demo --width W --height H  offscreen image size (default 1600 x 900)
//   Demo -set name=value       set a console variable, e.g. -set r.Visualize=1
//
// Window controls (the fly camera of an editor viewport):
//   drag with either mouse button   look around
//   W A S D                         fly forward, left, back, right
//   Q / E                           fly down / up
//   Shift                           fly three times faster
//   scroll                          move forward or back; with the right button held, change fly speed
//   Space throws a ball, B drops a box, Esc opens the scene menu.
//   In the range the mouse is captured instead and drives the player's view.

#include "App/Window.h"
#include "Circus.h"
#include "Core/CVar.h"
#include "Core/Log.h"
#include "Core/Platform.h"
#include "Engine/Components.h"
#include "Engine/World.h"
#include "Renderer/DeferredRenderer.h"
#include "Renderer/MeshAsset.h"
#include "Shooter.h"

#include <cstdlib>
#include <cstring>
#include <string>

using namespace ember;

namespace {

struct DemoAssets {
    MeshRef box;
    MeshRef sphere;
};

// Small deterministic generator so every run builds the same scene.
struct Random {
    uint32_t state = 0x9E3779B9u;
    float Next()
    {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return static_cast<float>(state & 0xFFFFFF) / static_cast<float>(0x1000000);
    }
    float Range(float lo, float hi) { return lo + (hi - lo) * Next(); }
};

Vec3 Palette(int index)
{
    static const Vec3 colors[] = {
        {0.86f, 0.33f, 0.25f}, {0.93f, 0.62f, 0.22f}, {0.90f, 0.82f, 0.38f}, {0.36f, 0.66f, 0.42f},
        {0.25f, 0.55f, 0.78f}, {0.46f, 0.38f, 0.74f}, {0.82f, 0.80f, 0.76f},
    };
    return colors[static_cast<size_t>(index) % (sizeof(colors) / sizeof(colors[0]))];
}

Transform At(const Vec3& position)
{
    Transform transform;
    transform.position = position;
    return transform;
}

Actor* SpawnBox(World& world, const DemoAssets& assets, const Vec3& position, const Vec3& size, const Vec3& color,
                physics::BodyType type = physics::BodyType::Dynamic, const Quat& rotation = Quat(), float roughness = 0.65f, float metallic = 0.0f,
                const Vec3& emissive = Vec3())
{
    Transform transform;
    transform.position = position;
    transform.rotation = rotation;
    transform.scale = size;
    Actor* actor = world.SpawnActor<Actor>(transform);
    actor->AddComponent<StaticMeshComponent>(assets.box, color, roughness, metallic, emissive);

    physics::BodyDesc body;
    body.shape = physics::Shape::Box(size * 0.5f);
    body.type = type;
    body.friction = 0.6f;
    body.restitution = 0.05f;
    actor->AddComponent<RigidBodyComponent>(body);
    return actor;
}

Actor* SpawnBall(World& world, const DemoAssets& assets, const Vec3& position, float radius, const Vec3& color,
                 const Vec3& velocity = Vec3(), float metallic = 0.0f, float roughness = 0.35f, float density = 1000.0f,
                 physics::BodyType type = physics::BodyType::Dynamic)
{
    Transform transform;
    transform.position = position;
    transform.scale = Vec3(radius * 2.0f);
    Actor* actor = world.SpawnActor<Actor>(transform);
    actor->AddComponent<StaticMeshComponent>(assets.sphere, color, roughness, metallic);

    physics::BodyDesc body;
    body.shape = physics::Shape::Sphere(radius);
    body.type = type;
    body.linearVelocity = velocity;
    body.density = density;
    body.friction = 0.5f;
    body.restitution = 0.35f;
    actor->AddComponent<RigidBodyComponent>(body);
    return actor;
}

// A light that circles a point. Runs before physics like any other gameplay input.
class OrbitingLight final : public Actor {
public:
    OrbitingLight(const Vec3& centre, float radius, float speed, float phase, const Vec3& color)
        : centre_(centre), radius_(radius), speed_(speed), phase_(phase)
    {
        tickEnabled = true;
        tickGroup = TickGroup::PrePhysics;
        AddComponent<PointLightComponent>(color, 60.0f, 14.0f);
    }

    void Tick(float deltaSeconds) override
    {
        angle_ += speed_ * deltaSeconds;
        float a = angle_ + phase_;
        SetPosition(centre_ + Vec3(std::cos(a) * radius_, 0.0f, std::sin(a) * radius_));
    }

private:
    Vec3 centre_;
    float radius_, speed_, phase_;
    float angle_ = 0.0f;
};

// Throws a heavy ball at the pyramid a few seconds in, so the scene shows a collapse
// without anyone touching the keyboard.
class Cannon final : public Actor {
public:
    Cannon(const DemoAssets* assets, float delay) : assets_(assets), delay_(delay)
    {
        tickEnabled = true;
        tickGroup = TickGroup::PrePhysics;
    }

    void Tick(float deltaSeconds) override
    {
        if (fired_) return;
        delay_ -= deltaSeconds;
        if (delay_ > 0.0f) return;
        fired_ = true;
        SpawnBall(*GetWorld(), *assets_, GetTransform().position, 0.7f, Vec3(0.95f, 0.93f, 0.88f), Vec3(0.0f, 4.0f, -19.0f), 1.0f, 0.22f, 3000.0f);
    }

private:
    const DemoAssets* assets_;
    float delay_;
    bool fired_ = false;
};

void BuildScene(World& world, const DemoAssets& assets)
{
    Random rng;

    // Sun: the light shines along the actor's local -Y.
    {
        Transform sun;
        sun.rotation = Quat::FromAxisAngle(Vec3(0, 1, 0), Radians(-40.0f)) * Quat::FromAxisAngle(Vec3(1, 0, 0), Radians(50.0f));
        Actor* actor = world.SpawnActor<Actor>(sun);
        actor->AddComponent<DirectionalLightComponent>(Vec3(1.0f, 0.95f, 0.86f), 4.2f);
    }

    world.SpawnActor<OrbitingLight>(At(Vec3(0, 2.2f, 0)), Vec3(0, 2.2f, 0), 7.5f, 0.6f, 0.0f, Vec3(1.0f, 0.45f, 0.2f));
    world.SpawnActor<OrbitingLight>(At(Vec3(0, 3.0f, 0)), Vec3(0, 3.0f, 0), 9.0f, -0.45f, 2.4f, Vec3(0.25f, 0.5f, 1.0f));

    // Ground.
    SpawnBox(world, assets, Vec3(0, -0.5f, 0), Vec3(80, 1, 80), Vec3(0.46f, 0.47f, 0.5f), physics::BodyType::Static, Quat(), 0.85f);

    // Pyramid.
    const int base = 6;
    int colorIndex = 0;
    for (int level = 0; level < base; ++level) {
        int count = base - level;
        float y = 0.5f + static_cast<float>(level) * 1.0f;
        for (int i = 0; i < count; ++i) {
            float x = (static_cast<float>(i) - static_cast<float>(count - 1) * 0.5f) * 1.04f;
            SpawnBox(world, assets, Vec3(x, y, 0.0f), Vec3(1.0f), Palette(colorIndex++));
        }
    }

    // Tower.
    for (int i = 0; i < 7; ++i) {
        Quat twist = Quat::FromAxisAngle(Vec3(0, 1, 0), Radians(static_cast<float>(i) * 12.0f));
        SpawnBox(world, assets, Vec3(-6.5f, 0.4f + static_cast<float>(i) * 0.8f, 1.5f), Vec3(1.2f, 0.8f, 1.2f), Palette(i + 2), physics::BodyType::Dynamic, twist);
    }

    // A ramp with a few boxes resting on it.
    Quat tilt = Quat::FromAxisAngle(Vec3(0, 0, 1), Radians(-18.0f));
    SpawnBox(world, assets, Vec3(7.0f, 0.9f, 2.0f), Vec3(6.0f, 0.4f, 3.0f), Vec3(0.55f, 0.42f, 0.32f), physics::BodyType::Static, tilt, 0.8f);

    // Balls dropped over the ramp and the middle of the scene.
    for (int i = 0; i < 14; ++i) {
        float radius = rng.Range(0.28f, 0.55f);
        Vec3 position(rng.Range(3.5f, 8.5f), rng.Range(4.0f, 11.0f), rng.Range(0.8f, 3.2f));
        bool metal = i % 3 == 0;
        SpawnBall(world, assets, position, radius, metal ? Vec3(0.95f, 0.78f, 0.45f) : Palette(i), Vec3(), metal ? 1.0f : 0.0f, metal ? 0.25f : 0.4f);
    }

    // Loose boxes falling in at angles.
    for (int i = 0; i < 10; ++i) {
        Vec3 position(rng.Range(-4.0f, 3.0f), rng.Range(7.0f, 14.0f), rng.Range(3.0f, 6.5f));
        Quat rotation = Quat::FromAxisAngle(Vec3(rng.Range(-1, 1), rng.Range(-1, 1), rng.Range(-1, 1)), rng.Range(0.0f, 3.0f));
        Vec3 size(rng.Range(0.5f, 1.1f), rng.Range(0.5f, 1.1f), rng.Range(0.5f, 1.1f));
        SpawnBox(world, assets, position, size, Palette(i + 4), physics::BodyType::Dynamic, rotation);
    }

    world.SpawnActor<Cannon>(At(Vec3(0.3f, 1.6f, 16.0f)), &assets, 2.2f);
}

// A glowing bulb that circles a point: a point light with a small bright ball to show
// where it is.
class Lamp final : public Actor {
public:
    Lamp(const DemoAssets* assets, const Vec3& centre, float radius, float speed, const Vec3& color, float intensity)
        : centre_(centre), radius_(radius), speed_(speed)
    {
        tickEnabled = true;
        tickGroup = TickGroup::PrePhysics;
        AddComponent<PointLightComponent>(color, intensity, 11.0f);
        AddComponent<StaticMeshComponent>(assets->sphere, color, 0.5f, 0.0f, color * 30.0f, false); // the point light does the lighting
    }

    void Tick(float deltaSeconds) override
    {
        angle_ += speed_ * deltaSeconds;
        SetPosition(centre_ + Vec3(std::cos(angle_) * radius_, 0.25f * std::sin(angle_ * 2.0f), std::sin(angle_) * radius_));
    }

private:
    Vec3 centre_;
    float radius_, speed_;
    float angle_ = 2.2f;
};

// Rotation for a sun actor so that its light travels along `direction`.
Quat SunRotation(const Vec3& direction)
{
    Vec3 d = Normalize(direction);
    Vec3 down(0, -1, 0);
    Vec3 axis = Normalize(Cross(down, d), Vec3(1, 0, 0));
    return Quat::FromAxisAngle(axis, std::acos(Clamp(Dot(down, d), -1.0f, 1.0f)));
}

// A closed room lit only through a hole in the roof and by things that glow. Almost
// everything you see in it is light that has bounced at least once.
void BuildGallery(World& world, const DemoAssets& assets)
{
    const physics::BodyType kStatic = physics::BodyType::Static;
    const Vec3 white(0.86f, 0.85f, 0.82f);

    {
        Transform sun;
        sun.rotation = SunRotation(Vec3(-0.45f, -1.0f, -0.12f));
        Actor* actor = world.SpawnActor<Actor>(sun);
        actor->AddComponent<DirectionalLightComponent>(Vec3(1.0f, 0.93f, 0.82f), 22.0f);
    }
    world.RenderCommands().Enqueue([](RenderScene& scene) {
        scene.sky.skyColor = Vec3(0.28f, 0.46f, 0.9f);
        scene.sky.intensity = 1.6f;
    });

    // Shell: polished floor, a red and a blue side wall, white ends, roof with a skylight.
    SpawnBox(world, assets, Vec3(0, -0.25f, 0), Vec3(17, 0.5f, 15), Vec3(0.34f, 0.34f, 0.36f), kStatic, Quat(), 0.16f);
    SpawnBox(world, assets, Vec3(-8.25f, 3.2f, 0), Vec3(0.5f, 6.4f, 15), Vec3(0.80f, 0.22f, 0.16f), kStatic, Quat(), 0.9f);
    SpawnBox(world, assets, Vec3(8.25f, 3.2f, 0), Vec3(0.5f, 6.4f, 15), Vec3(0.18f, 0.42f, 0.72f), kStatic, Quat(), 0.9f);
    SpawnBox(world, assets, Vec3(0, 3.2f, -7.25f), Vec3(17, 6.4f, 0.5f), white, kStatic, Quat(), 0.9f);
    SpawnBox(world, assets, Vec3(0, 3.2f, 7.25f), Vec3(17, 6.4f, 0.5f), white, kStatic, Quat(), 0.9f);
    SpawnBox(world, assets, Vec3(-7.5f, 6.2f, 0), Vec3(2, 0.4f, 15), white, kStatic, Quat(), 0.9f);
    SpawnBox(world, assets, Vec3(3.0f, 6.2f, 0), Vec3(11, 0.4f, 15), white, kStatic, Quat(), 0.9f);
    SpawnBox(world, assets, Vec3(-4.5f, 6.2f, -5.25f), Vec3(4, 0.4f, 4.5f), white, kStatic, Quat(), 0.9f);
    SpawnBox(world, assets, Vec3(-4.5f, 6.2f, 4.25f), Vec3(4, 0.4f, 6.5f), white, kStatic, Quat(), 0.9f);

    // Columns along the back.
    for (float x : {-6.0f, -2.2f, 1.6f, 5.4f}) {
        SpawnBox(world, assets, Vec3(x, 3.0f, -5.2f), Vec3(0.7f, 6.0f, 0.7f), white, kStatic, Quat(), 0.8f);
    }

    // Glowing tubes on the back wall, between the columns.
    SpawnBox(world, assets, Vec3(3.5f, 2.6f, -6.9f), Vec3(0.16f, 4.2f, 0.16f), Vec3(0.1f, 0.8f, 1.0f), kStatic, Quat(), 0.5f, 0.0f, Vec3(0.6f, 9.0f, 14.0f));
    SpawnBox(world, assets, Vec3(7.2f, 2.6f, -6.9f), Vec3(0.16f, 4.2f, 0.16f), Vec3(1.0f, 0.1f, 0.6f), kStatic, Quat(), 0.5f, 0.0f, Vec3(16.0f, 1.2f, 8.0f));

    // Mirror ball on a plinth in the middle.
    SpawnBox(world, assets, Vec3(0.5f, 0.4f, -1.5f), Vec3(1.7f, 0.8f, 1.7f), white, kStatic, Quat(), 0.5f);
    SpawnBall(world, assets, Vec3(0.5f, 1.95f, -1.5f), 1.15f, Vec3(0.96f, 0.96f, 0.97f), Vec3(), 1.0f, 0.03f, 1000.0f, kStatic);

    // A row of gold balls, mirror-smooth at one end and dull at the other.
    SpawnBox(world, assets, Vec3(3.6f, 0.25f, 2.4f), Vec3(5.4f, 0.5f, 1.1f), Vec3(0.2f, 0.2f, 0.21f), kStatic, Quat(), 0.35f);
    const float roughnessSteps[5] = {0.05f, 0.2f, 0.38f, 0.58f, 0.85f};
    for (int i = 0; i < 5; ++i) {
        SpawnBall(world, assets, Vec3(1.6f + static_cast<float>(i) * 1.0f, 0.93f, 2.4f), 0.43f, Vec3(1.0f, 0.78f, 0.34f), Vec3(), 1.0f, roughnessSteps[i], 1000.0f,
                  kStatic);
    }

    // Plain balls: a white one standing in the sunlight, glossy coloured ones nearby.
    SpawnBall(world, assets, Vec3(-5.6f, 0.95f, -1.6f), 0.95f, Vec3(0.9f, 0.9f, 0.88f), Vec3(), 0.0f, 0.7f, 1000.0f, kStatic);
    SpawnBall(world, assets, Vec3(-2.6f, 0.7f, 1.6f), 0.7f, Vec3(0.85f, 0.12f, 0.1f), Vec3(), 0.0f, 0.1f, 1000.0f, kStatic);
    SpawnBall(world, assets, Vec3(-1.1f, 0.45f, 2.9f), 0.45f, Vec3(0.15f, 0.6f, 0.3f), Vec3(), 0.0f, 0.25f, 1000.0f, kStatic);

    // A few loose boxes, so the physics has something to do when you throw a ball.
    for (int i = 0; i < 4; ++i) {
        Quat twist = Quat::FromAxisAngle(Vec3(0, 1, 0), Radians(static_cast<float>(i) * 17.0f));
        SpawnBox(world, assets, Vec3(-4.4f, 0.35f + static_cast<float>(i) * 0.7f, 3.2f), Vec3(0.7f), Palette(i + 1), physics::BodyType::Dynamic, twist, 0.5f);
    }

    // A warm lamp drifting around the mirror ball.
    Transform lamp;
    lamp.position = Vec3(0.5f, 1.3f, -1.5f);
    lamp.scale = Vec3(0.2f);
    world.SpawnActor<Lamp>(lamp, &assets, Vec3(0.5f, 1.3f, -1.5f), 2.7f, 0.3f, Vec3(1.0f, 0.55f, 0.25f), 26.0f);
}

void BuildCircus(World& world, rhi::Device& device, bool withCast)
{
    world.RenderCommands().Enqueue([](RenderScene& scene) {
        scene.sky.skyColor = Vec3(.29f,.32f,.48f);
        scene.sky.groundColor = Vec3(.38f,.19f,.13f);
        scene.sky.intensity = .55f;
    });
    circus::Set set(withCast);
    for (auto* finish : set.finishes) {
        if (finish->indices.empty()) continue; // a colour nothing in this set uses
        auto mesh = std::make_shared<Mesh>();
        mesh->vertexBuffer = device.CreateBuffer(finish->vertices.data(), finish->vertices.size() * sizeof(MeshVertex));
        mesh->indexBuffer = device.CreateBuffer(finish->indices.data(), finish->indices.size() * sizeof(uint32_t));
        mesh->indexCount = static_cast<uint32_t>(finish->indices.size());
        world.SpawnActor<Actor>(Transform{})->AddComponent<StaticMeshComponent>(
            mesh, finish->color, finish->rough, finish->metal, finish->glow, false);
    }
    auto collider = [&](Vec3 center, Vec3 size, float yaw) {
        Transform t = At(center);
        t.rotation = Quat::FromAxisAngle({0,1,0},yaw);
        physics::BodyDesc body;
        body.type = physics::BodyType::Static;
        body.shape = physics::Shape::Box(size * .5f);
        world.SpawnActor<Actor>(t)->AddComponent<RigidBodyComponent>(body);
    };
    collider({0,-.1f,0},{40,.2f,30},0);
    collider({3.431f,.7975f,1.498f},{12.8f,1.595f,7},-.68f);
    Transform sun;
    sun.rotation = SunRotation({.48f,-1,-.64f});
    world.SpawnActor<Actor>(sun)->AddComponent<DirectionalLightComponent>(Vec3(1,.83f,.72f),3.15f);
    auto light = [&](Vec3 p, Vec3 color, float power, float radius) {
        world.SpawnActor<Actor>(At(p))->AddComponent<PointLightComponent>(color,power,radius);
    };
    light({-6,5,1},{1,.36f,.52f},55,8);
    if (withCast) light({-5.2f,1.62f,3.35f},{.68f,.82f,1},5,2.85f);
    if (withCast) {
        light({1.05f,1.55f,8.64f},{1,.89f,.80f},4.1f,2.1f);
        light({-3.68f,1.31f,2.85f},{1,.86f,.77f},3.4f,1.9f);
    }
    light({4,7,6},{1,.79f,.51f},82,10);
    light({4,6,.5f},{.45f,.44f,1},26,7);
    light({0,3,7},{1,.62f,.39f},46,10);
}

// Free-flying camera: a position and a direction to look in.
struct FlyCamera {
    float fovY = Radians(55);
    Vec3 position;
    float yaw = 0.0f;   // turn around the vertical axis; 0 looks along -Z
    float pitch = 0.0f; // positive looks up
    float speed = 6.0f; // metres per second

    // Starts at `distance` from `target`, looking at it.
    static FlyCamera LookingAt(const Vec3& target, float yaw, float elevation, float distance)
    {
        FlyCamera camera;
        camera.yaw = yaw;
        camera.pitch = -elevation;
        camera.position = target - camera.Forward() * distance;
        return camera;
    }

    Vec3 Forward() const { return Vec3(-std::sin(yaw) * std::cos(pitch), std::sin(pitch), -std::cos(yaw) * std::cos(pitch)); }
    Vec3 Right() const { return Vec3(std::cos(yaw), 0.0f, -std::sin(yaw)); }

    void Update(const InputState& input, float deltaSeconds)
    {
        if (input.mouseDown || input.rightMouseDown) {
            yaw -= input.mouseDeltaX * 0.005f;
            pitch = Clamp(pitch - input.mouseDeltaY * 0.005f, Radians(-88.0f), Radians(88.0f));
        }
        if (input.rightMouseDown) {
            speed = Clamp(speed * (1.0f + input.scroll * 0.01f), 0.5f, 80.0f);
        } else {
            position += Forward() * (input.scroll * 0.02f);
        }

        Vec3 move;
        if (input.keys['w']) move += Forward();
        if (input.keys['s']) move -= Forward();
        if (input.keys['d']) move += Right();
        if (input.keys['a']) move -= Right();
        if (input.keys['e']) move += Vec3(0, 1, 0);
        if (input.keys['q']) move -= Vec3(0, 1, 0);
        if (Dot(move, move) > 0.0f) position += Normalize(move) * (speed * (input.shift ? 3.0f : 1.0f) * deltaSeconds);
    }

    ViewInfo MakeView() const
    {
        ViewInfo view;
        view.fovY = fovY;
        view.position = position;
        view.target = position + Forward();
        return view;
    }
};

const char* ArgValue(int argc, char** argv, const char* name)
{
    for (int i = 1; i + 1 < argc; ++i) {
        if (std::strcmp(argv[i], name) == 0) return argv[i + 1];
    }
    return nullptr;
}

// True when the command line sets this console variable, so the demo leaves it alone.
bool UserSet(int argc, char** argv, const char* cvar)
{
    for (int i = 1; i + 1 < argc; ++i) {
        if (std::strcmp(argv[i], "-set") == 0 && std::strncmp(argv[i + 1], cvar, std::strlen(cvar)) == 0) return true;
    }
    return false;
}

bool HasArg(int argc, char** argv, const char* name)
{
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], name) == 0) return true;
    }
    return false;
}

} // namespace

// The scenes the Esc menu offers. `historyFrames` is how long lighting averages for:
// things move all the time in the playground, so it uses fewer frames.
enum class SetType { Gallery, Playground, Circus, EmptyStage, Range };
enum class Framing { Wide, Square, Portrait };

struct DemoScene {
    const char* name;
    const char* title;
    SetType set;
    Vec3 lookAt;
    float yaw, elevation, distance; // radians, radians, metres
    float fovDegrees;
    Framing framing = Framing::Wide;
    const char* circusFlag = nullptr; // legacy --scene circus launch options
};

const Vec3 kStageTarget = Vec3(0, .62f, 14) + Vec3(0, std::sin(Radians(9.35f)), -std::cos(Radians(9.35f))) * 12;
const DemoScene kScenes[] = {
    {"gallery", "Lighting gallery", SetType::Gallery, {-.8f, 1.9f, -1}, Radians(38), Radians(9), 9.2f, 55},
    {"playground", "Physics playground", SetType::Playground, {0, 2.2f, .5f}, Radians(32), Radians(17), 18, 55},
    {"circus", "Circus · Full cast", SetType::Circus, kStageTarget, 0, Radians(-9.35f), 12, 39},
    {"circus-empty", "Circus · Empty stage", SetType::EmptyStage, kStageTarget, 0, Radians(-9.35f), 12, 39, Framing::Wide, "--no-cast"},
    {"pomni", "Circus · Pomni", SetType::Circus, {1.46f, 1.056f, 7.25f}, -.48f, 0, 5.71f, 24, Framing::Portrait, "--pomni"},
    {"ragatha", "Circus · Ragatha", SetType::Circus, {-4.12f, .79f, 1.54f}, .34f, 0, 4.17f, 24, Framing::Portrait, "--ragatha"},
    {"jax", "Circus · Jax", SetType::Circus, {-6.72f, 1.59f, 1.67f}, .53f, 0, 3.36f, 14, Framing::Square, "--jax"},
    {"zooble", "Circus · Zooble", SetType::Circus, {-5.78f, 1.47f, 1.73f}, .51f, 0, 4.12f, 18, Framing::Wide, "--zooble"},
    {"range", "FPS · AK-47 range", SetType::Range, {0, 1.6f, -10}, 0, 0, 12, 70},
};
constexpr int kSceneCount = static_cast<int>(sizeof(kScenes) / sizeof(kScenes[0]));

// One "frame:key" entry of --keys. Keys past the ASCII range stand for the mouse buttons.
constexpr int kScriptLeftMouse = 256, kScriptRightMouse = 257, kScriptShift = 258, kScriptMouseX = 259, kScriptMouseY = 260;
struct ScriptedKey {
    long frame;
    int key;
    bool down, up;
    float amount = 0.0f; // mouse movement in points
};

std::vector<ScriptedKey> ParseKeys(const char* text)
{
    std::vector<ScriptedKey> keys;
    while (text && *text) {
        char* end = nullptr;
        long frame = std::strtol(text, &end, 10);
        if (end == text || *end != ':') break;
        const char* name = end + 1;
        const char* stop = std::strchr(name, ',');
        std::string word = stop ? std::string(name, stop) : std::string(name);
        const bool hold = word.size() > 1 && word[0] == '+', release = word.size() > 1 && word[0] == '-';
        if (hold || release) word.erase(0, 1);
        int key = word == "esc" ? 27 : (word == "enter" ? 13 : (word == "up" ? 1 : (word == "down" ? 2 : (word.size() == 1 ? word[0] : 0))));
        if (word == "lmb") key = kScriptLeftMouse;
        if (word == "rmb") key = kScriptRightMouse;
        if (word == "shift") key = kScriptShift;
        float amount = 0.0f;
        if (word.size() > 2 && word[0] == 'd' && (word[1] == 'x' || word[1] == 'y')) {
            key = word[1] == 'x' ? kScriptMouseX : kScriptMouseY;
            amount = std::strtof(word.c_str() + 2, nullptr);
        }
        if (key != 0) keys.push_back({frame, key, !release, !hold, amount});
        text = stop ? stop + 1 : nullptr;
    }
    return keys;
}

int main(int argc, char** argv)
{
    CVarRegistry::Get().ApplyCommandLine(argc, argv);

    const bool offscreen = HasArg(argc, argv, "--offscreen");
    const char* framesArg = ArgValue(argc, argv, "--frames");
    const char* screenshot = ArgValue(argc, argv, "--screenshot");
    const char* sceneArg = ArgValue(argc, argv, "--scene");
    const bool spin = HasArg(argc, argv, "--spin");
    int sceneIndex = 0;
    for (int i = 0; i < kSceneCount; ++i) {
        const DemoScene& scene = kScenes[i];
        if (sceneArg && std::strcmp(sceneArg, scene.name) == 0) sceneIndex = i;
        if (sceneArg && std::strcmp(sceneArg, "circus") == 0 && scene.circusFlag && HasArg(argc, argv, scene.circusFlag)) {
            sceneIndex = i;
            break;
        }
    }
    const bool tall = kScenes[sceneIndex].framing == Framing::Portrait;
    const bool square = kScenes[sceneIndex].framing == Framing::Square;
    const std::vector<ScriptedKey> scriptedKeys = ParseKeys(ArgValue(argc, argv, "--keys"));
    const long maxFrames = framesArg ? std::strtol(framesArg, nullptr, 10) : (offscreen ? 240 : -1);
    const char* widthArg = ArgValue(argc, argv, "--width");
    const char* heightArg = ArgValue(argc, argv, "--height");
    const uint32_t offscreenWidth = widthArg ? static_cast<uint32_t>(std::strtol(widthArg, nullptr, 10)) : (tall ? 1080 : 1600);
    const uint32_t offscreenHeight = heightArg ? static_cast<uint32_t>(std::strtol(heightArg, nullptr, 10)) : (tall ? offscreenWidth * 4 / 3 : square ? offscreenWidth : 900);

    ScopedAutoreleasePool startupPool;

    std::unique_ptr<rhi::Device> device = rhi::Device::CreateMetal();
    DeferredRenderer renderer(*device);
    if (!renderer.IsValid()) {
        EMBER_ERROR(Demo, "renderer failed to initialise");
        return 1;
    }

    std::unique_ptr<Window> window;
    std::unique_ptr<rhi::Swapchain> swapchain;
    rhi::TextureRef offscreenTarget;
    if (offscreen) {
        offscreenTarget = device->CreateTexture({offscreenWidth, offscreenHeight, rhi::Format::RGBA8Unorm, rhi::Usage_RenderTarget | rhi::Usage_Sampled}, "Offscreen");
    } else {
        window = Window::Create("Ember", tall ? 540 : square ? 720 : 1280, 720);
        swapchain = device->CreateSwapchain(window->NativeLayer());
    }

    DemoAssets assets;
    assets.box = MakeBoxMesh(*device);
    assets.sphere = MakeSphereMesh(*device, 40);
    shooter::RangeAssets rangeAssets{assets.box, assets.sphere, nullptr};

    std::unique_ptr<World> world;
    FlyCamera camera;
    shooter::Player* player = nullptr; // set while the range is loaded
    std::string playerStatus;
    const bool historyChosen = UserSet(argc, argv, "r.Traced.HistoryFrames");
    auto loadScene = [&](int index) {
        const DemoScene& scene = kScenes[index];
        if (scene.set == SetType::Range && !rangeAssets.rifle) {
            rangeAssets.rifle = LoadMeshAsset(*device, std::string(EMBER_ROOT_DIR) + "/Content/Weapons/AK47.emesh");
            if (!rangeAssets.rifle) return false;
        }
        sceneIndex = index;
        player = nullptr;
        playerStatus.clear();
        world = std::make_unique<World>();
        // Traced lighting needs boxes and spheres; the circus and the rifle are meshes.
        const bool meshes = scene.set == SetType::Circus || scene.set == SetType::EmptyStage || scene.set == SetType::Range;
        if (!UserSet(argc, argv, "r.TracedLighting"))
            CVarRegistry::Get().Exec(meshes ? "r.TracedLighting 0" : "r.TracedLighting 1");
        switch (scene.set) {
        case SetType::Gallery: BuildGallery(*world, assets); break;
        case SetType::Playground: BuildScene(*world, assets); break;
        case SetType::EmptyStage:
        case SetType::Circus: BuildCircus(*world, *device, scene.set == SetType::Circus); break;
        case SetType::Range: player = shooter::BuildRange(*world, rangeAssets); break;
        }
        camera = FlyCamera::LookingAt(scene.lookAt, scene.yaw, scene.elevation, scene.distance);
        camera.fovY = Radians(scene.fovDegrees);
        renderer.ResetHistory();
        if (!historyChosen)
            CVarRegistry::Get().Exec(scene.set == SetType::Playground ? "r.Traced.HistoryFrames 10" : "r.Traced.HistoryFrames 32");
        EMBER_LOG(Demo, "scene: %s", scene.title);
        return true;
    };
    auto openSceneMenu = [&]() {
        std::vector<std::string> items;
        for (const DemoScene& scene : kScenes) items.push_back(scene.title);
        items.push_back("Quit");
        window->OpenMenu("Scenes", items, sceneIndex);
    };
    if (!loadScene(sceneIndex)) return 1;
    if (window && HasArg(argc, argv, "--menu")) openSceneMenu();
    InputState script;          // what --keys holds down: all input offscreen, the mouse buttons in a window
    bool releaseMouse[2] = {}; // a mouse "tap" lasts one frame
    bool renderScaleChosen = offscreen || UserSet(argc, argv, "r.ScreenPercentage");
    const double runStart = NowSeconds();
    Random throwRng;
    double lastTime = NowSeconds();
    double statTime = lastTime;
    double cpuSeconds = 0.0;
    long frame = 0;
    long statFrames = 0;

    while (maxFrames < 0 || frame < maxFrames) {
        ScopedAutoreleasePool framePool;

        float deltaSeconds = 1.0f / 60.0f; // offscreen runs are deterministic
        if (window) {
            if (!window->PumpEvents()) break;
            double now = NowSeconds();
            deltaSeconds = static_cast<float>(Clamp(static_cast<float>(now - lastTime), 0.0f, 0.1f));
            lastTime = now;
        }

        // Scripted input for this frame. Keys go through the window when there is one, so
        // the menu sees them; offscreen, and for the mouse buttons, they land in `script`.
        for (bool& pressed : script.keysPressed) pressed = false;
        script.mouseDeltaX = script.mouseDeltaY = 0.0f;
        for (int b = 0; b < 2; ++b) {
            if (!releaseMouse[b]) continue;
            (b == 0 ? script.mouseDown : script.rightMouseDown) = false;
            releaseMouse[b] = false;
        }
        for (const ScriptedKey& key : scriptedKeys) {
            if (key.frame != frame) continue;
            if (key.key == kScriptLeftMouse || key.key == kScriptRightMouse) {
                const int b = key.key == kScriptLeftMouse ? 0 : 1;
                if (key.down) (b == 0 ? script.mouseDown : script.rightMouseDown) = true;
                if (key.up) {
                    if (key.down) releaseMouse[b] = true;
                    else (b == 0 ? script.mouseDown : script.rightMouseDown) = false;
                }
            } else if (key.key == kScriptMouseX || key.key == kScriptMouseY) {
                (key.key == kScriptMouseX ? script.mouseDeltaX : script.mouseDeltaY) += key.amount;
            } else if (key.key == kScriptShift) {
                script.shift = key.down && !key.up ? true : (key.up && !key.down ? false : script.shift);
            } else if (window) {
                if (key.down) window->InjectKey(key.key, true);
                if (key.up) window->InjectKey(key.key, false);
            } else {
                if (key.down) script.keys[key.key] = script.keysPressed[key.key] = true;
                if (key.up) script.keys[key.key] = false;
            }
        }

        if (window) {
            // Esc opens the menu (and closes it again, which the window handles itself).
            const int choice = window->TakeMenuChoice();
            if (choice >= 0 && choice < kSceneCount) {
                if (!loadScene(choice)) break;
            } else if (choice == kSceneCount) {
                window->RequestClose();
            }
            if (window->Input().keysPressed[27] && !window->MenuOpen()) openSceneMenu();
            window->SetMouseCaptured(player != nullptr);
        }
        InputState input = window ? window->Input() : script;
        if (!window || !window->MenuOpen()) {
            input.mouseDown |= script.mouseDown;
            input.rightMouseDown |= script.rightMouseDown;
            input.shift |= script.shift;
            if (window) {
                input.mouseDeltaX += script.mouseDeltaX;
                input.mouseDeltaY += script.mouseDeltaY;
            }
        }
        if (spin && player) input.mouseDeltaX += 6.0f;

        if (player) {
            player->SetInput(input);
        } else if (window) {
            camera.Update(input, deltaSeconds);

            ViewInfo view = camera.MakeView();
            Vec3 forward = Normalize(view.target - view.position);
            if (input.keysPressed[' ']) {
                SpawnBall(*world, assets, view.position + forward * 2.0f, 0.5f, Vec3(0.92f, 0.92f, 0.95f), forward * 24.0f, 1.0f, 0.2f, 2500.0f);
            }
            if (input.keysPressed['b']) {
                Vec3 size(throwRng.Range(0.6f, 1.2f), throwRng.Range(0.6f, 1.2f), throwRng.Range(0.6f, 1.2f));
                SpawnBox(*world, assets, Vec3(throwRng.Range(-3, 3), 12.0f, throwRng.Range(-1, 4)), size, Palette(static_cast<int>(frame)));
            }
        }

        if (spin && !player) camera.yaw += 0.012f;

        double cpuStart = NowSeconds();
        world->Tick(deltaSeconds);
        const RenderScene& scene = world->SyncRenderScene();
        cpuSeconds += NowSeconds() - cpuStart;

        rhi::TextureRef target = offscreenTarget;
        if (swapchain) {
            uint32_t width = 0, height = 0;
            window->DrawableSize(width, height);
            swapchain->Resize(width, height);
            if (!renderScaleChosen) {
                // High-density displays have four times the pixels; trace lighting at reduced size there.
                renderScaleChosen = true;
                if (width > 2000) CVarRegistry::Get().Exec("r.ScreenPercentage 50");
            }
            target = swapchain->AcquireNextTexture();
            if (!target) continue;
        }

        cpuStart = NowSeconds(); // waiting for the display above is not engine work
        rhi::CommandList& cmd = device->BeginFrame();
        ViewInfo view = player ? player->View() : camera.MakeView();
        if (window && player && player->Status() != playerStatus) {
            playerStatus = player->Status();
            window->SetTitle(playerStatus.c_str());
        } else if (window && !player && !playerStatus.empty()) {
            playerStatus.clear();
            window->SetTitle("Ember");
        }
        // Keep the stage in frame when switching out of a portrait window.
        if (window && !player) {
            uint32_t width, height;
            window->DrawableSize(width, height);
            const Framing framing = kScenes[sceneIndex].framing;
            const float aspect = framing == Framing::Wide ? 16.f / 9.f : framing == Framing::Square ? 1.f : .75f;
            if (width && height && width < aspect * height)
                view.fovY = 2 * std::atan(std::tan(view.fovY * .5f) * aspect * height / width);
        }
        renderer.Render(cmd, scene, view, target);
        cpuSeconds += NowSeconds() - cpuStart;
        device->EndFrame(swapchain ? target.get() : nullptr);

        ++frame;
        ++statFrames;
        double now = NowSeconds();
        if (window && now - statTime >= 2.0) {
            const physics::PhysicsWorld::Stats& stats = world->Physics().GetStats();
            EMBER_LOG(Demo, "%.0f fps, %.2f ms cpu/frame, %u bodies (%u awake), %u contact points", static_cast<double>(statFrames) / (now - statTime),
                      cpuSeconds / static_cast<double>(statFrames) * 1000.0, stats.bodies, stats.awakeBodies, stats.contactPoints);
            statTime = now;
            statFrames = 0;
            cpuSeconds = 0.0;
        }
    }

    const physics::PhysicsWorld::Stats& physicsStats = world->Physics().GetStats();
    const RenderGraph::Stats& graphStats = renderer.LastStats();
    std::string passes;
    for (const std::string& pass : renderer.LastPasses()) passes += (passes.empty() ? "" : " -> ") + pass;
    EMBER_LOG(Demo, "frames: %ld, actors: %zu", frame, world->NumActors());
    const Vec3 eye = player ? player->View().position : camera.position;
    EMBER_LOG(Demo, "camera: %.2f %.2f %.2f", eye.x, eye.y, eye.z);
    if (player) EMBER_LOG(Demo, "player: %s", player->Status().c_str());
    EMBER_LOG(Demo, "physics: %u bodies, %u awake, %u manifolds, %u contact points", physicsStats.bodies, physicsStats.awakeBodies, physicsStats.manifolds,
              physicsStats.contactPoints);
    EMBER_LOG(Demo, "frame graph: %u passes (%u culled), %u graph textures on %u GPU textures", graphStats.passes, graphStats.culledPasses,
              graphStats.graphTextures, graphStats.physicalTextures);
    EMBER_LOG(Demo, "passes run: %s", passes.c_str());
    if (offscreen && frame > 0) {
        EMBER_LOG(Demo, "per frame: %.2f ms cpu, %.2f ms in total with the GPU", cpuSeconds / static_cast<double>(frame) * 1000.0,
                  (NowSeconds() - runStart) / static_cast<double>(frame) * 1000.0);
    }

    if (offscreen && screenshot) {
        std::vector<uint8_t> pixels;
        if (!device->ReadTextureRGBA8(offscreenTarget.get(), pixels) || !WritePNG(screenshot, offscreenWidth, offscreenHeight, pixels)) {
            EMBER_ERROR(Demo, "could not write %s", screenshot);
            return 1;
        }
        EMBER_LOG(Demo, "wrote %s", screenshot);
    }
    return 0;
}
