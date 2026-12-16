// Engine tests. No framework: each test is a function, CHECK records failures.

#include "Animation/Curve.h"
#include "Animation/ProceduralAnimation.h"
#include "Animation/Recoil.h"
#include "Core/CVar.h"
#include "Core/Math.h"
#include "Core/Platform.h"
#include "Engine/Components.h"
#include "Engine/World.h"
#include "Physics/PhysicsWorld.h"
#include "RenderGraph/RenderGraph.h"
#include "Renderer/MeshAsset.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace ember;

namespace {

int g_checks = 0;
int g_failures = 0;

#define CHECK(expression) \
    do { \
        ++g_checks; \
        if (!(expression)) { \
            ++g_failures; \
            std::printf("    FAILED %s:%d: %s\n", __FILE__, __LINE__, #expression); \
        } \
    } while (0)

#define CHECK_NEAR(a, b, tolerance) \
    do { \
        ++g_checks; \
        double va = static_cast<double>(a), vb = static_cast<double>(b); \
        if (!(std::fabs(va - vb) <= static_cast<double>(tolerance))) { \
            ++g_failures; \
            std::printf("    FAILED %s:%d: %s = %g, expected %g (+/- %g)\n", __FILE__, __LINE__, #a, va, vb, static_cast<double>(tolerance)); \
        } \
    } while (0)

// ---- Core -----------------------------------------------------------------------------------

void TestMath()
{
    Quat q = Quat::FromAxisAngle(Vec3(0, 1, 0), Radians(90.0f));
    Vec3 r = Rotate(q, Vec3(1, 0, 0));
    CHECK_NEAR(r.x, 0.0f, 1e-5f);
    CHECK_NEAR(r.z, -1.0f, 1e-5f);
    Vec3 back = InvRotate(q, r);
    CHECK_NEAR(back.x, 1.0f, 1e-5f);

    Mat4 m = Mat4::Perspective(Radians(60.0f), 1.5f, 0.1f, 100.0f) * Mat4::LookAt(Vec3(3, 4, 5), Vec3(0, 1, 0), Vec3(0, 1, 0)) *
             Mat4::FromTRS(Vec3(1, 2, 3), q, Vec3(2, 1, 0.5f));
    Mat4 identity = m * Inverse(m);
    for (int i = 0; i < 16; ++i) CHECK_NEAR(identity.m[i], (i % 5 == 0) ? 1.0f : 0.0f, 1e-3f);

    // A point at the near plane maps to depth 0, at the far plane to depth 1.
    Mat4 p = Mat4::Perspective(Radians(60.0f), 1.0f, 0.5f, 50.0f);
    CHECK_NEAR(p.TransformPoint(Vec3(0, 0, -0.5f)).z, 0.0f, 1e-5f);
    CHECK_NEAR(p.TransformPoint(Vec3(0, 0, -50.0f)).z, 1.0f, 1e-4f);
}

TCVar<int> CVarTestInt("test.Int", 3, "test variable");
TCVar<float> CVarTestFloat("test.Float", 1.5f, "test variable");

void TestCVars()
{
    CVarRegistry& registry = CVarRegistry::Get();
    CHECK(CVarTestInt.Get() == 3);
    CHECK(registry.Exec("test.Int 7"));
    CHECK(CVarTestInt.Get() == 7);
    CHECK(registry.Exec("test.Float=2.25"));
    CHECK_NEAR(CVarTestFloat.Get(), 2.25f, 1e-6f);
    CHECK(!registry.Exec("test.Int banana"));
    CHECK(CVarTestInt.Get() == 7);
    CHECK(!registry.Exec("test.Missing 1"));
    std::string out;
    CHECK(registry.Exec("test.Int", &out));
    CHECK(out.find("test.Int = 7") == 0);
    CHECK(registry.Find("p.SubSteps") != nullptr); // declared in the physics module
}

// ---- Frame graph ------------------------------------------------------------------------------

rhi::TextureDesc ColorDesc(uint32_t size = 64)
{
    return {size, size, rhi::Format::RGBA8Unorm, rhi::Usage_RenderTarget | rhi::Usage_Sampled};
}

bool Contains(const std::vector<std::string>& list, const std::string& value)
{
    for (const std::string& item : list) {
        if (item == value) return true;
    }
    return false;
}

void TestGraphCulling()
{
    auto device = rhi::Device::CreateNull();
    RGTexturePool pool;
    rhi::TextureRef backbuffer = device->CreateTexture(ColorDesc(), "Backbuffer");

    RenderGraph graph(*device, pool);
    RGTexture out = graph.ImportTexture(backbuffer, "Backbuffer");
    RGTexture a = graph.CreateTexture(ColorDesc(), "A");
    RGTexture unused = graph.CreateTexture(ColorDesc(), "Unused");
    RGTexture debug = graph.CreateTexture(ColorDesc(), "Debug");

    int ran = 0;
    graph.AddPass("ProduceA", [&](RGPassBuilder& b) { b.WriteColor(0, a); }, [&](RGPassContext&) { ++ran; });
    graph.AddPass("Wasted", [&](RGPassBuilder& b) { b.WriteColor(0, unused); }, [&](RGPassContext&) { ran += 100; });
    graph.AddPass(
        "WastedReader",
        [&](RGPassBuilder& b) {
            b.Read(unused);
            b.WriteColor(0, debug);
        },
        [&](RGPassContext&) { ran += 100; });
    graph.AddPass(
        "Final",
        [&](RGPassBuilder& b) {
            b.Read(a);
            b.WriteColor(0, out);
        },
        [&](RGPassContext& context) {
            ++ran;
            CHECK(context.Texture(a) != nullptr);
            CHECK(context.Texture(out) == backbuffer.get());
        });

    rhi::CommandList& cmd = device->BeginFrame();
    graph.Execute(cmd);

    CHECK(ran == 2); // the two wasted passes never ran
    CHECK(graph.GetStats().passes == 4);
    CHECK(graph.GetStats().culledPasses == 2);
    CHECK(graph.GetStats().graphTextures == 1); // only A was ever backed by memory
    CHECK(pool.NumCreated() == 1);
    CHECK(graph.ExecutedPasses().size() == 2);
    CHECK(graph.ExecutedPasses()[0] == "ProduceA");
    CHECK(graph.ExecutedPasses()[1] == "Final");

    const std::vector<std::string>& commands = *device->DebugCommands();
    CHECK(Contains(commands, "BeginRenderPass ProduceA"));
    CHECK(Contains(commands, "BeginRenderPass Final"));
    CHECK(!Contains(commands, "BeginRenderPass Wasted"));
}

void TestGraphNeverCullAndLoad()
{
    auto device = rhi::Device::CreateNull();
    RGTexturePool pool;
    rhi::TextureRef backbuffer = device->CreateTexture(ColorDesc(), "Backbuffer");

    RenderGraph graph(*device, pool);
    RGTexture out = graph.ImportTexture(backbuffer, "Backbuffer");
    RGTexture side = graph.CreateTexture(ColorDesc(), "Side");

    std::vector<std::string> order;
    // Two passes draw into the output; the second keeps what the first drew, so both survive.
    graph.AddPass("Background", [&](RGPassBuilder& b) { b.WriteColor(0, out, rhi::LoadOp::Clear); }, [&](RGPassContext&) { order.push_back("Background"); });
    graph.AddPass("Overlay", [&](RGPassBuilder& b) { b.WriteColor(0, out, rhi::LoadOp::Load); }, [&](RGPassContext&) { order.push_back("Overlay"); });
    // Writes something nobody reads, but asks to be kept.
    graph.AddPass(
        "Readback",
        [&](RGPassBuilder& b) {
            b.WriteColor(0, side);
            b.NeverCull();
        },
        [&](RGPassContext&) { order.push_back("Readback"); });

    graph.Execute(device->BeginFrame());
    CHECK(graph.GetStats().culledPasses == 0);
    CHECK(order.size() == 3);
    CHECK(order[0] == "Background" && order[1] == "Overlay" && order[2] == "Readback");
}

void TestGraphOverwriteCullsEarlierWriter()
{
    auto device = rhi::Device::CreateNull();
    RGTexturePool pool;
    rhi::TextureRef backbuffer = device->CreateTexture(ColorDesc(), "Backbuffer");

    RenderGraph graph(*device, pool);
    RGTexture out = graph.ImportTexture(backbuffer, "Backbuffer");
    int ran = 0;
    // The second pass clears the output, so the first one's work can never be seen.
    graph.AddPass("Hidden", [&](RGPassBuilder& b) { b.WriteColor(0, out, rhi::LoadOp::Clear); }, [&](RGPassContext&) { ran += 100; });
    graph.AddPass("Visible", [&](RGPassBuilder& b) { b.WriteColor(0, out, rhi::LoadOp::Clear); }, [&](RGPassContext&) { ++ran; });
    graph.Execute(device->BeginFrame());
    CHECK(ran == 1);
    CHECK(graph.GetStats().culledPasses == 1);
}

void TestGraphTextureReuse()
{
    auto device = rhi::Device::CreateNull();
    RGTexturePool pool;
    rhi::TextureRef backbuffer = device->CreateTexture(ColorDesc(), "Backbuffer");

    // A chain of four same-sized textures: A -> B -> C -> D -> output. A is free by the time
    // C is needed, so two GPU textures are enough for all four.
    for (int frame = 0; frame < 3; ++frame) {
        RenderGraph graph(*device, pool);
        RGTexture out = graph.ImportTexture(backbuffer, "Backbuffer");
        RGTexture chain[4];
        const char* names[4] = {"A", "B", "C", "D"};
        for (int i = 0; i < 4; ++i) chain[i] = graph.CreateTexture(ColorDesc(), names[i]);

        std::vector<rhi::Texture*> seen;
        graph.AddPass("P0", [&](RGPassBuilder& b) { b.WriteColor(0, chain[0]); }, [&](RGPassContext& c) { seen.push_back(c.Texture(chain[0])); });
        for (int i = 1; i < 4; ++i) {
            graph.AddPass(
                "Pn",
                [&, i](RGPassBuilder& b) {
                    b.Read(chain[i - 1]);
                    b.WriteColor(0, chain[i]);
                },
                [&, i](RGPassContext& c) {
                    CHECK(c.Texture(chain[i - 1]) != c.Texture(chain[i])); // never read and write the same memory
                    seen.push_back(c.Texture(chain[i]));
                });
        }
        graph.AddPass(
            "Final",
            [&](RGPassBuilder& b) {
                b.Read(chain[3]);
                b.WriteColor(0, out);
            },
            [](RGPassContext&) {});
        graph.Execute(device->BeginFrame());
        pool.EndFrame();

        CHECK(graph.GetStats().graphTextures == 4);
        CHECK(graph.GetStats().physicalTextures == 2);
        CHECK(seen.size() == 4);
        CHECK(seen[0] == seen[2]);
        CHECK(seen[1] == seen[3]);
    }
    CHECK(pool.NumCreated() == 2); // and later frames reuse the same two
}

// ---- Physics ----------------------------------------------------------------------------------

physics::BodyId AddGround(physics::PhysicsWorld& world, const Quat& rotation = Quat())
{
    physics::BodyDesc ground;
    ground.shape = physics::Shape::Box(Vec3(50.0f, 0.5f, 50.0f));
    ground.type = physics::BodyType::Static;
    ground.position = Rotate(rotation, Vec3(0, -0.5f, 0)); // top surface passes through the origin
    ground.rotation = rotation;
    return world.CreateBody(ground);
}

void Simulate(physics::PhysicsWorld& world, float seconds)
{
    int steps = static_cast<int>(seconds * 60.0f + 0.5f);
    for (int i = 0; i < steps; ++i) world.Step(1.0f / 60.0f);
}

void TestBoxRestsOnGround()
{
    physics::PhysicsWorld world;
    AddGround(world);
    physics::BodyDesc box;
    box.shape = physics::Shape::Box(Vec3(0.5f));
    box.position = Vec3(0, 3.0f, 0);
    box.rotation = Quat::FromAxisAngle(Vec3(1, 0.3f, 0.2f), 0.4f);
    physics::BodyId id = world.CreateBody(box);

    Simulate(world, 4.0f);
    physics::Pose pose = world.GetPose(id);
    CHECK_NEAR(pose.position.y, 0.5f, 0.02f);
    CHECK(Length(world.GetLinearVelocity(id)) < 0.05f);
    CHECK(Length(world.GetAngularVelocity(id)) < 0.05f);
    CHECK(world.IsAsleep(id));

    // A resting cube has one face flat on the ground: some local axis points straight up.
    float best = 0.0f;
    for (const Vec3& axis : {Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1)}) best = Max(best, std::fabs(Rotate(pose.rotation, axis).y));
    CHECK_NEAR(best, 1.0f, 1e-3f);
}

void TestSphereBouncesAndSettles()
{
    physics::PhysicsWorld world;
    AddGround(world);
    physics::BodyDesc ball;
    ball.shape = physics::Shape::Sphere(0.5f);
    ball.position = Vec3(0, 4.0f, 0);
    ball.restitution = 0.5f;
    physics::BodyId id = world.CreateBody(ball);

    // After the first impact the ball must be travelling upwards again.
    bool bounced = false;
    float lowest = 100.0f;
    for (int i = 0; i < 120; ++i) {
        world.Step(1.0f / 60.0f);
        lowest = Min(lowest, world.GetPose(id).position.y);
        if (world.GetLinearVelocity(id).y > 1.0f) bounced = true;
    }
    CHECK(bounced);
    CHECK(lowest > 0.45f); // never sank into the ground

    Simulate(world, 8.0f);
    CHECK_NEAR(world.GetPose(id).position.y, 0.5f, 0.02f);
    CHECK(Length(world.GetLinearVelocity(id)) < 0.05f);
}

void TestStackStaysStanding()
{
    physics::PhysicsWorld world;
    AddGround(world);
    const int count = 6;
    std::vector<physics::BodyId> ids;
    for (int i = 0; i < count; ++i) {
        physics::BodyDesc box;
        box.shape = physics::Shape::Box(Vec3(0.5f));
        box.position = Vec3(0, 0.5f + static_cast<float>(i) * 1.0f, 0);
        ids.push_back(world.CreateBody(box));
    }

    float maxSpeed = 0.0f;
    for (int i = 0; i < 360; ++i) {
        world.Step(1.0f / 60.0f);
        for (physics::BodyId id : ids) maxSpeed = Max(maxSpeed, Length(world.GetLinearVelocity(id)));
    }
    CHECK(maxSpeed < 0.5f); // nothing got kicked
    for (int i = 0; i < count; ++i) {
        physics::Pose pose = world.GetPose(ids[static_cast<size_t>(i)]);
        CHECK_NEAR(pose.position.y, 0.5f + static_cast<float>(i), 0.05f);
        CHECK_NEAR(pose.position.x, 0.0f, 0.03f);
        CHECK_NEAR(pose.position.z, 0.0f, 0.03f);
    }
    CHECK(world.IsAsleep(ids.back()));
    CHECK(world.GetStats().awakeBodies == 0);
}

// On a slope of angle t a box stays put when friction > tan(t) and slides when it is lower.
float SlideDistance(float friction)
{
    physics::PhysicsWorld world;
    Quat tilt = Quat::FromAxisAngle(Vec3(0, 0, 1), Radians(20.0f)); // tan(20 deg) = 0.364
    physics::BodyDesc ground;
    ground.shape = physics::Shape::Box(Vec3(50.0f, 0.5f, 50.0f));
    ground.type = physics::BodyType::Static;
    ground.position = Rotate(tilt, Vec3(0, -0.5f, 0));
    ground.rotation = tilt;
    ground.friction = friction;
    world.CreateBody(ground);

    physics::BodyDesc box;
    box.shape = physics::Shape::Box(Vec3(0.5f, 0.25f, 0.5f));
    box.position = Rotate(tilt, Vec3(0, 0.25f, 0));
    box.rotation = tilt;
    box.friction = friction;
    physics::BodyId id = world.CreateBody(box);

    Vec3 start = world.GetPose(id).position;
    Simulate(world, 2.0f);
    return Length(world.GetPose(id).position - start);
}

void TestFriction()
{
    CHECK(SlideDistance(0.8f) < 0.02f);
    float slid = SlideDistance(0.1f);
    // Frictionless distance would be 0.5 * g * sin(20) * t^2 = 6.7 m; with friction 0.1 about 4.9 m.
    CHECK(slid > 3.5f && slid < 6.0f);
}

void TestSleepAndWake()
{
    physics::PhysicsWorld world;
    AddGround(world);
    physics::BodyDesc box;
    box.shape = physics::Shape::Box(Vec3(0.5f));
    box.position = Vec3(0, 0.5f, 0);
    physics::BodyId resting = world.CreateBody(box);
    Simulate(world, 2.0f);
    CHECK(world.IsAsleep(resting));
    CHECK(world.GetStats().awakeBodies == 0);

    // A ball dropped on top must wake it up.
    physics::BodyDesc ball;
    ball.shape = physics::Shape::Sphere(0.4f);
    ball.position = Vec3(0.1f, 3.0f, 0);
    world.CreateBody(ball);
    bool woke = false;
    for (int i = 0; i < 120 && !woke; ++i) {
        world.Step(1.0f / 60.0f);
        woke = !world.IsAsleep(resting);
    }
    CHECK(woke);
    Simulate(world, 6.0f);
    CHECK(world.GetStats().awakeBodies == 0); // and everything settles again
}

void TestHeadOnMomentum()
{
    // Two equal spheres collide head-on in zero gravity: total momentum stays zero.
    physics::PhysicsWorld world;
    world.gravity = Vec3();
    physics::BodyDesc ball;
    ball.shape = physics::Shape::Sphere(0.5f);
    ball.restitution = 0.8f;
    ball.position = Vec3(-2, 0, 0);
    ball.linearVelocity = Vec3(3, 0, 0);
    physics::BodyId left = world.CreateBody(ball);
    ball.position = Vec3(2, 0, 0);
    ball.linearVelocity = Vec3(-3, 0, 0);
    physics::BodyId right = world.CreateBody(ball);

    Simulate(world, 1.5f);
    Vec3 vl = world.GetLinearVelocity(left), vr = world.GetLinearVelocity(right);
    CHECK_NEAR(vl.x + vr.x, 0.0f, 0.02f);
    CHECK(vl.x < -1.0f && vr.x > 1.0f); // they bounced apart
    CHECK(world.GetPose(left).position.x < world.GetPose(right).position.x - 1.0f);
}

void TestInterpolatedPose()
{
    physics::PhysicsWorld world;
    world.gravity = Vec3();
    physics::BodyDesc ball;
    ball.shape = physics::Shape::Sphere(0.5f);
    ball.linearVelocity = Vec3(6, 0, 0);
    physics::BodyId id = world.CreateBody(ball);
    world.Step(1.0f / 60.0f);
    float end = world.GetPose(id).position.x;
    CHECK(end > 0.09f);
    CHECK_NEAR(world.GetInterpolatedPose(id, 0.0f).position.x, 0.0f, 1e-6f);
    CHECK_NEAR(world.GetInterpolatedPose(id, 0.5f).position.x, end * 0.5f, 1e-5f);
    CHECK_NEAR(world.GetInterpolatedPose(id, 1.0f).position.x, end, 1e-6f);
}

// ---- World ------------------------------------------------------------------------------------

std::vector<std::string>* g_tickLog = nullptr;

class LoggingActor final : public Actor {
public:
    LoggingActor(TickGroup group, const char* label) : label_(label)
    {
        tickEnabled = true;
        tickGroup = group;
    }
    void Tick(float) override { g_tickLog->push_back(label_); }

private:
    std::string label_;
};

class HeightProbe final : public Component {
public:
    HeightProbe()
    {
        tickEnabled = true;
        tickGroup = TickGroup::PostPhysics;
    }
    void Tick(float) override { lastHeight = GetOwner()->GetTransform().position.y; }
    float lastHeight = 0.0f;
};

void TestTickOrder()
{
    std::vector<std::string> log;
    g_tickLog = &log;
    World world;
    // Spawned in the opposite order to prove groups decide the order, not spawn order.
    world.SpawnActor<LoggingActor>(Transform(), TickGroup::PostUpdateWork, "PostUpdateWork");
    world.SpawnActor<LoggingActor>(Transform(), TickGroup::PostPhysics, "PostPhysics");
    world.SpawnActor<LoggingActor>(Transform(), TickGroup::DuringPhysics, "DuringPhysics");
    world.SpawnActor<LoggingActor>(Transform(), TickGroup::PrePhysics, "PrePhysics");
    world.Tick(1.0f / 60.0f);
    CHECK(log.size() == 4);
    CHECK(log[0] == "PrePhysics" && log[1] == "DuringPhysics" && log[2] == "PostPhysics" && log[3] == "PostUpdateWork");
    g_tickLog = nullptr;
}

void TestWorldPhysicsAndRenderSync()
{
    World world;
    Transform ground;
    ground.position = Vec3(0, -0.5f, 0);
    Actor* groundActor = world.SpawnActor<Actor>(ground);
    physics::BodyDesc groundBody;
    groundBody.shape = physics::Shape::Box(Vec3(20, 0.5f, 20));
    groundBody.type = physics::BodyType::Static;
    groundActor->AddComponent<RigidBodyComponent>(groundBody);

    Transform start;
    start.position = Vec3(0, 5, 0);
    Actor* box = world.SpawnActor<Actor>(start);
    box->AddComponent<StaticMeshComponent>(nullptr, Vec3(1, 0, 0));
    physics::BodyDesc body;
    body.shape = physics::Shape::Box(Vec3(0.5f));
    box->AddComponent<RigidBodyComponent>(body);
    HeightProbe* probe = box->AddComponent<HeightProbe>();

    // An uneven frame time still produces whole fixed steps plus a blend.
    world.Tick(0.026f); // 1.56 fixed steps: one step, the rest is left over
    CHECK(world.LastPhysicsSteps() == 1);
    world.Tick(0.026f); // 3.12 steps in total: two more
    CHECK(world.LastPhysicsSteps() == 2);

    for (int i = 0; i < 300; ++i) world.Tick(1.0f / 60.0f);
    CHECK_NEAR(box->GetTransform().position.y, 0.5f, 0.02f);
    // PostPhysics components see the position the physics step produced this frame.
    CHECK_NEAR(probe->lastHeight, box->GetTransform().position.y, 1e-6f);

    // The render scene only learns about the world through queued commands.
    CHECK(world.RenderCommands().NumPending() > 0);
    const RenderScene& scene = world.SyncRenderScene();
    CHECK(world.RenderCommands().NumPending() == 0);
    CHECK(scene.primitives.size() == 1 && scene.primitives[0].alive);
    CHECK_NEAR(scene.primitives[0].world.m[13], box->GetTransform().position.y, 1e-6f);

    // Once the box is asleep it stops generating render updates.
    world.Tick(1.0f / 60.0f);
    CHECK(world.RenderCommands().NumPending() == 0);
}


void TestRayCast()
{
    physics::PhysicsWorld world;
    AddGround(world);
    physics::BodyDesc box;
    box.shape = physics::Shape::Box(Vec3(0.5f));
    box.type = physics::BodyType::Static;
    box.position = Vec3(0, 1, -5);
    box.rotation = Quat::FromAxisAngle(Vec3(0, 1, 0), Radians(45.0f)); // an edge faces the ray
    physics::BodyId boxId = world.CreateBody(box);
    physics::BodyDesc ball;
    ball.shape = physics::Shape::Sphere(0.5f);
    ball.position = Vec3(3, 1, -5);
    physics::BodyId ballId = world.CreateBody(ball);

    physics::RayHit hit;
    CHECK(world.RayCast(Vec3(0, 1, 0), Vec3(0, 0, -1), 100.0f, hit));
    CHECK(hit.body.index == boxId.index);
    CHECK_NEAR(hit.distance, 5.0f - 0.5f * std::sqrt(2.0f), 1e-3f);
    CHECK(Dot(hit.normal, Vec3(0, 0, -1)) < 0.0f);

    CHECK(world.RayCast(Vec3(3, 1, 0), Vec3(0, 0, -1), 100.0f, hit));
    CHECK(hit.body.index == ballId.index);
    CHECK_NEAR(hit.distance, 4.5f, 1e-4f);
    CHECK_NEAR(hit.normal.z, 1.0f, 1e-4f);

    CHECK(world.RayCast(Vec3(10, 5, 10), Vec3(0, -1, 0), 100.0f, hit)); // the ground
    CHECK_NEAR(hit.distance, 5.0f, 1e-4f);
    CHECK_NEAR(hit.normal.y, 1.0f, 1e-4f);
    CHECK_NEAR(hit.point.y, 0.0f, 1e-4f);

    CHECK(!world.RayCast(Vec3(3, 1, 0), Vec3(0, 0, -1), 4.0f, hit));   // too short
    CHECK(!world.RayCast(Vec3(0, 1, 0), Vec3(0, 0, 1), 100.0f, hit));   // nothing behind
    CHECK(!world.RayCast(Vec3(0, -0.2f, 0), Vec3(0, -1, 0), 100.0f, hit)); // starts inside the ground
}

void TestImpulseAtPoint()
{
    physics::PhysicsWorld world;
    world.gravity = Vec3();
    physics::BodyDesc box;
    box.shape = physics::Shape::Box(Vec3(0.5f));
    physics::BodyId a = world.CreateBody(box);
    box.position = Vec3(5, 0, 0);
    physics::BodyId b = world.CreateBody(box);
    const float mass = world.GetMass(a);

    world.ApplyImpulseAtPoint(a, Vec3(0, 0, -mass), Vec3(0.5f, 0, 0)); // off centre: spins about +Y
    world.ApplyImpulseAtPoint(b, Vec3(0, 0, -mass), Vec3(5, 0, 0));    // through the centre: no spin
    CHECK_NEAR(world.GetLinearVelocity(a).z, -1.0f, 1e-5f);
    CHECK(world.GetAngularVelocity(a).y > 0.5f);
    CHECK_NEAR(world.GetAngularVelocity(a).x, 0.0f, 1e-5f);
    CHECK_NEAR(Length(world.GetAngularVelocity(b)), 0.0f, 1e-6f);
}

// ---- Animation ------------------------------------------------------------------------------

void TestCurve()
{
    using namespace anim;
    Curve c = Curve::Smooth({{0.0f, 0.0f}, {0.1f, 1.0f}, {0.3f, 0.5f}, {0.5f, 0.0f}});
    CHECK_NEAR(c.Length(), 0.5f, 1e-6f);
    CHECK_NEAR(c.Evaluate(0.1f), 1.0f, 1e-6f);
    CHECK_NEAR(c.Evaluate(0.3f), 0.5f, 1e-6f);
    CHECK_NEAR(c.Evaluate(-1.0f), 0.0f, 1e-6f); // clamped
    CHECK_NEAR(c.Evaluate(9.0f), 0.0f, 1e-6f);
    // The peak key has a flat tangent, so the curve does not rise past it.
    float highest = 0.0f;
    for (int i = 0; i <= 500; ++i) highest = Max(highest, c.Evaluate(static_cast<float>(i) * 0.001f));
    CHECK_NEAR(highest, 1.0f, 1e-4f);
    // Falling keys in a row keep falling between them.
    CHECK(c.Evaluate(0.2f) < 1.0f && c.Evaluate(0.2f) > 0.5f);
    CHECK(!Curve().Valid() && c.Valid());
}

void TestSprings()
{
    using namespace anim;
    float value = 0.0f, velocity = 0.0f, highest = 0.0f;
    for (int i = 0; i < 60; ++i) {
        value = SmoothDamp(value, 1.0f, velocity, 0.15f, 1.0f / 60.0f);
        highest = Max(highest, value);
    }
    CHECK_NEAR(value, 1.0f, 1e-3f);
    CHECK(highest <= 1.0f); // never overshoots

    FloatSpringState state;
    float spring = 0.0f;
    for (int i = 0; i < 240; ++i) spring = FloatSpringInterp(spring, 1.0f, 10.0f, 0.5f, 1.0f, 2.0f, state, 1.0f / 60.0f);
    CHECK_NEAR(spring, 2.0f, 1e-3f); // settles on target * scale

    SpringPulse pulse;
    pulse.value = Vec3(0, 0, 2);
    pulse.Start();
    float biggest = 0.0f;
    for (int i = 0; i < 180; ++i) {
        pulse.Update(1.0f / 60.0f);
        biggest = Max(biggest, std::fabs(pulse.result.z));
    }
    CHECK(biggest > 0.3f);
    CHECK(std::fabs(pulse.result.z) < 0.02f); // and it has died away

    // Unity's Euler order: roll, then pitch, then yaw; and the mirror into Ember's axes.
    Quat q = EulerDegrees(Vec3(0, 90, 0));
    CHECK_NEAR(Rotate(q, Vec3(0, 0, -1)).x, -1.0f, 1e-5f); // +yaw turns forward to the left
    Vec3 e = FromUnityEuler(Vec3(10, 20, 30));
    CHECK(e.x == -10 && e.y == -20 && e.z == 30);
    CHECK(FromUnityPosition(Vec3(1, 2, 3)).z == -3);
}

void TestProceduralAnimation()
{
    using namespace anim;
    const float dt = 1.0f / 60.0f;
    ProceduralAnimator animator;
    ProceduralAnimation* aim = animator.Add("Aim");
    aim->Add<MoveModifier>(PoseOffset{Vec3(-0.1f, 0.02f, 0), Vec3()});
    ProceduralAnimation* sprint = animator.Add("Sprint");
    sprint->options = ProceduralAnimation::PerModifierConnections;
    sprint->Add<MoveModifier>(PoseOffset{Vec3(), Vec3(10, 20, 30)});
    sprint->Connect(ProceduralAnimation::Connection::AvoidWhilePlaying, aim);
    CHECK(animator.Find("Sprint") == sprint && animator.Find("Walk") == nullptr);

    sprint->Hold(true);
    for (int i = 0; i < 60; ++i) animator.Tick(dt);
    CHECK(sprint->IsPlaying());
    CHECK_NEAR(sprint->Progress(), 1.0f, 1e-3f);
    CHECK_NEAR(animator.Result().rotation.z, 30.0f, 0.05f);

    // Aiming wins: sprint stops and its pose fades while aim's comes in.
    aim->Hold(true);
    sprint->Hold(true);
    for (int i = 0; i < 60; ++i) {
        sprint->Hold(true); // the player keeps holding shift
        animator.Tick(dt);
    }
    CHECK(!sprint->IsPlaying());
    CHECK_NEAR(animator.Result().rotation.z, 0.0f, 0.05f);
    CHECK_NEAR(animator.Result().position.x, -0.1f, 1e-3f);

    // A one-shot kick: knocks, then settles back to nothing.
    ProceduralAnimation* recoil = animator.Add("Recoil");
    recoil->options = ProceduralAnimation::AutoStop | ProceduralAnimation::ResetOnPlay;
    KickModifier* kick = recoil->Add<KickModifier>();
    kick->fixed = {Vec3(0, 0, 0.4f), Vec3(5, 0, 0)};
    recoil->OnPlay(kick);
    recoil->Play();
    float peak = 0.0f;
    for (int i = 0; i < 60; ++i) {
        animator.Tick(dt);
        peak = Max(peak, recoil->Target().rotation.x);
    }
    CHECK(peak > 0.1f);
    CHECK_NEAR(recoil->Target().rotation.x, 0.0f, 1e-3f);
    CHECK(!recoil->IsPlaying());
}

void TestRecoil()
{
    using namespace anim;
    RecoilData data;
    data.pitch = {2.0f, 2.0f};
    data.yawLeft = data.yawRight = {0.0f, 0.0f};
    data.kickBack = {0.03f, 0.03f};
    data.pitchProgress = {10.0f, 4.0f, 0.5f};
    data.semiRotation = VectorCurve::Uniform(Curve::Smooth({{0, 0}, {0.05f, 1}, {0.25f, 0}}));
    data.semiPosition = data.semiRotation;
    data.autoRotation = VectorCurve::Uniform(Curve::Smooth({{0, 0}, {0.04f, 1}, {0.1f, 0.4f}, {0.25f, 0}}));
    data.autoPosition = data.autoRotation;
    const float dt = 1.0f / 60.0f;

    RecoilAnimation recoil;
    recoil.Init(&data, 600.0f, FireMode::Auto);
    double now = 0.0;
    recoil.Play(now);
    float highest = 0.0f, furthestBack = 0.0f;
    for (int i = 0; i < 6; ++i) {
        recoil.Tick(dt);
        now += dt;
        highest = Max(highest, Rotate(recoil.OutRotation(), Vec3(0, 0, -1)).y);
        furthestBack = Max(furthestBack, recoil.OutPosition().z);
    }
    CHECK(highest > 0.02f);       // the muzzle rose
    CHECK(furthestBack > 0.02f);  // and the weapon came back
    for (int i = 0; i < 120; ++i) recoil.Tick(dt);
    CHECK_NEAR(Rotate(recoil.OutRotation(), Vec3(0, 0, -1)).y, 0.0f, 2e-3f);
    CHECK_NEAR(recoil.OutPosition().z, 0.0f, 1e-3f);

    // A held trigger: one round per 0.1 s, then release. Everything returns to rest.
    now = 10.0;
    for (int round = 0; round < 10; ++round) {
        recoil.Play(now);
        for (int i = 0; i < 6; ++i) {
            recoil.Tick(dt);
            now += dt;
        }
    }
    CHECK(Rotate(recoil.OutRotation(), Vec3(0, 0, -1)).y > 0.01f);
    recoil.Stop();
    for (int i = 0; i < 180; ++i) recoil.Tick(dt);
    CHECK_NEAR(Rotate(recoil.OutRotation(), Vec3(0, 0, -1)).y, 0.0f, 2e-3f);
    CHECK_NEAR(Length(recoil.OutPosition()), 0.0f, 1e-3f);
}

// ---- Content ----------------------------------------------------------------------------------

void TestMeshAsset()
{
    // One triangle and one socket, written the way Tools/ExportWeapon.py writes them.
    std::string bytes = "EMSH";
    auto u32 = [&](uint32_t v) { bytes.append(reinterpret_cast<const char*>(&v), 4); };
    auto f32 = [&](float v) { bytes.append(reinterpret_cast<const char*>(&v), 4); };
    auto str = [&](const char* s) { bytes.push_back(static_cast<char>(std::strlen(s))); bytes += s; };
    u32(1);
    u32(1);
    str("body");
    for (float v : {0.5f, 0.25f, 0.125f, 0.4f, 0.9f}) f32(v);
    u32(3);
    u32(3);
    for (int i = 0; i < 3; ++i) for (float v : {static_cast<float>(i), 0.0f, 0.0f, 0.0f, 0.0f, 1.0f}) f32(v);
    for (uint32_t i : {0u, 1u, 2u}) u32(i);
    u32(1);
    str("muzzle");
    for (float v : {0.0f, 0.05f, -0.6f}) f32(v);

    std::vector<std::vector<MeshVertex>> vertices;
    std::vector<std::vector<uint32_t>> indices;
    std::shared_ptr<MeshAsset> asset = ParseMeshAsset(bytes, &vertices, &indices);
    CHECK(asset != nullptr);
    if (asset) {
        CHECK(asset->sections.size() == 1 && asset->sections[0].part == "body" && asset->HasPart("body"));
        CHECK_NEAR(asset->sections[0].metallic, 0.9f, 1e-6f);
        CHECK(vertices[0].size() == 3 && vertices[0][2].position[0] == 2.0f && indices[0][2] == 2);
        CHECK_NEAR(asset->Socket("muzzle").z, -0.6f, 1e-6f);
        CHECK_NEAR(asset->Socket("missing", Vec3(7, 7, 7)).x, 7.0f, 1e-6f);
    }
    CHECK(ParseMeshAsset(bytes.substr(0, bytes.size() - 3)) == nullptr); // cut short
    std::string badIndex = bytes;
    const uint32_t outOfRange = 9;
    std::memcpy(badIndex.data() + 4 + 4 + 4 + 5 + 20 + 8 + 3 * 24 + 8, &outOfRange, 4);
    CHECK(ParseMeshAsset(badIndex) == nullptr);
    CHECK(ParseMeshAsset("not a mesh") == nullptr);

    // The exported rifle: its moving parts and the points the game relies on.
    std::string rifle;
    CHECK(ReadTextFile(std::string(EMBER_ROOT_DIR) + "/Content/Weapons/AK47.emesh", rifle));
    std::shared_ptr<MeshAsset> ak = ParseMeshAsset(rifle);
    CHECK(ak != nullptr);
    if (ak) {
        CHECK(ak->HasPart("body") && ak->HasPart("bolt") && ak->HasPart("magazine"));
        const Vec3 muzzle = ak->Socket("muzzle"), rear = ak->Socket("sight_rear"), front = ak->Socket("sight_front");
        CHECK(muzzle.z < -0.5f && muzzle.z > -0.7f);          // about 60 cm ahead of the grip
        CHECK(front.z < rear.z && rear.y > muzzle.y);          // sights along the top, front ahead of rear
        CHECK(std::fabs(front.y - rear.y) < 0.01f);            // and nearly level
    }
}

struct TestCase {
    const char* name;
    void (*run)();
};

} // namespace

int main()
{
    const TestCase tests[] = {
        {"Math", TestMath},
        {"CVars", TestCVars},
        {"Graph: culling", TestGraphCulling},
        {"Graph: never-cull and load", TestGraphNeverCullAndLoad},
        {"Graph: overwritten pass is culled", TestGraphOverwriteCullsEarlierWriter},
        {"Graph: texture reuse", TestGraphTextureReuse},
        {"Physics: box rests on ground", TestBoxRestsOnGround},
        {"Physics: sphere bounces and settles", TestSphereBouncesAndSettles},
        {"Physics: stack stays standing", TestStackStaysStanding},
        {"Physics: friction on a slope", TestFriction},
        {"Physics: sleep and wake", TestSleepAndWake},
        {"Physics: head-on momentum", TestHeadOnMomentum},
        {"Physics: interpolated pose", TestInterpolatedPose},
        {"World: tick order", TestTickOrder},
        {"World: physics and render sync", TestWorldPhysicsAndRenderSync},
        {"Physics: ray cast", TestRayCast},
        {"Physics: impulse at a point", TestImpulseAtPoint},
        {"Animation: curves", TestCurve},
        {"Animation: springs", TestSprings},
        {"Animation: procedural animator", TestProceduralAnimation},
        {"Animation: recoil", TestRecoil},
        {"Content: mesh asset", TestMeshAsset},
    };

    int failedTests = 0;
    for (const TestCase& test : tests) {
        int before = g_failures;
        test.run();
        bool ok = g_failures == before;
        if (!ok) ++failedTests;
        std::printf("%s  %s\n", ok ? "PASS" : "FAIL", test.name);
    }
    std::printf("\n%d checks, %d failed, %d of %zu tests passed\n", g_checks, g_failures, static_cast<int>(sizeof(tests) / sizeof(tests[0])) - failedTests,
                sizeof(tests) / sizeof(tests[0]));
    return g_failures == 0 ? 0 : 1;
}
