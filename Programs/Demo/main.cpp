// Ember demo.
//
//   Demo                       open a window on the lighting gallery
//   Demo --scene playground    the physics playground instead (pyramid, tower, cannon)
//   Demo --offscreen           render without a window (use with --frames and --screenshot)
//   Demo --frames N            stop after N frames
//   Demo --screenshot out.png  save the last frame (offscreen only)
//   Demo -set name=value       set a console variable, e.g. -set r.Visualize=1
//
// Window controls: drag to orbit, scroll to zoom, Space throws a ball, B drops a box, Esc quits.

#include "App/Window.h"
#include "Core/CVar.h"
#include "Core/Log.h"
#include "Core/Platform.h"
#include "Engine/Components.h"
#include "Engine/World.h"
#include "Renderer/DeferredRenderer.h"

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

struct OrbitCamera {
    Vec3 target = Vec3(0.0f, 2.2f, 0.5f);
    float yaw = Radians(32.0f);
    float pitch = Radians(17.0f);
    float distance = 18.0f;

    ViewInfo MakeView() const
    {
        ViewInfo view;
        view.target = target;
        view.position = target + Vec3(std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch)) * distance;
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

int main(int argc, char** argv)
{
    CVarRegistry::Get().ApplyCommandLine(argc, argv);

    const bool offscreen = HasArg(argc, argv, "--offscreen");
    const char* framesArg = ArgValue(argc, argv, "--frames");
    const char* screenshot = ArgValue(argc, argv, "--screenshot");
    const char* sceneArg = ArgValue(argc, argv, "--scene");
    const bool playground = sceneArg && std::strcmp(sceneArg, "playground") == 0;
    const long maxFrames = framesArg ? std::strtol(framesArg, nullptr, 10) : (offscreen ? 240 : -1);
    const uint32_t offscreenWidth = 1600, offscreenHeight = 900;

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
        window = Window::Create("Ember", 1280, 720);
        swapchain = device->CreateSwapchain(window->NativeLayer());
    }

    DemoAssets assets;
    assets.box = MakeBoxMesh(*device);
    assets.sphere = MakeSphereMesh(*device, 40);

    World world;
    OrbitCamera camera;
    if (playground) {
        BuildScene(world, assets);
    } else {
        BuildGallery(world, assets);
        camera.target = Vec3(-0.8f, 1.9f, -1.0f);
        camera.yaw = Radians(38.0f);
        camera.pitch = Radians(9.0f);
        camera.distance = 9.2f;
    }
    // Things move all the time in the playground, so its lighting averages over fewer frames.
    if (playground && !UserSet(argc, argv, "r.Traced.HistoryFrames")) CVarRegistry::Get().Exec("r.Traced.HistoryFrames 10");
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

            const InputState& input = window->Input();
            if (input.mouseDown) {
                camera.yaw -= input.mouseDeltaX * 0.006f;
                camera.pitch = Clamp(camera.pitch + input.mouseDeltaY * 0.006f, Radians(3.0f), Radians(85.0f));
            }
            camera.distance = Clamp(camera.distance - input.scroll * 0.08f, 2.0f, 70.0f);

            ViewInfo view = camera.MakeView();
            Vec3 forward = Normalize(view.target - view.position);
            if (input.keysPressed[' ']) {
                SpawnBall(world, assets, view.position + forward * 2.0f, 0.5f, Vec3(0.92f, 0.92f, 0.95f), forward * 24.0f, 1.0f, 0.2f, 2500.0f);
            }
            if (input.keysPressed['b']) {
                Vec3 size(throwRng.Range(0.6f, 1.2f), throwRng.Range(0.6f, 1.2f), throwRng.Range(0.6f, 1.2f));
                SpawnBox(world, assets, Vec3(throwRng.Range(-3, 3), 12.0f, throwRng.Range(-1, 4)), size, Palette(static_cast<int>(frame)));
            }
        }

        double cpuStart = NowSeconds();
        world.Tick(deltaSeconds);
        const RenderScene& scene = world.SyncRenderScene();
        cpuSeconds += NowSeconds() - cpuStart;

        rhi::TextureRef target = offscreenTarget;
        if (swapchain) {
            uint32_t width = 0, height = 0;
            window->DrawableSize(width, height);
            swapchain->Resize(width, height);
            if (!renderScaleChosen) {
                // High-density displays have four times the pixels; trace at half size there.
                renderScaleChosen = true;
                if (width > 2000) CVarRegistry::Get().Exec("r.ScreenPercentage 50");
            }
            target = swapchain->AcquireNextTexture();
            if (!target) continue;
        }

        cpuStart = NowSeconds(); // waiting for the display above is not engine work
        rhi::CommandList& cmd = device->BeginFrame();
        renderer.Render(cmd, scene, camera.MakeView(), target);
        cpuSeconds += NowSeconds() - cpuStart;
        device->EndFrame(swapchain ? target.get() : nullptr);

        ++frame;
        ++statFrames;
        double now = NowSeconds();
        if (window && now - statTime >= 2.0) {
            const physics::PhysicsWorld::Stats& stats = world.Physics().GetStats();
            EMBER_LOG(Demo, "%.0f fps, %.2f ms cpu/frame, %u bodies (%u awake), %u contact points", static_cast<double>(statFrames) / (now - statTime),
                      cpuSeconds / static_cast<double>(statFrames) * 1000.0, stats.bodies, stats.awakeBodies, stats.contactPoints);
            statTime = now;
            statFrames = 0;
            cpuSeconds = 0.0;
        }
    }

    const physics::PhysicsWorld::Stats& physicsStats = world.Physics().GetStats();
    const RenderGraph::Stats& graphStats = renderer.LastStats();
    std::string passes;
    for (const std::string& pass : renderer.LastPasses()) passes += (passes.empty() ? "" : " -> ") + pass;
    EMBER_LOG(Demo, "frames: %ld, actors: %zu", frame, world.NumActors());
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
