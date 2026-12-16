#include "Renderer/DeferredRenderer.h"

#include "Core/CVar.h"
#include "Core/Log.h"
#include "Core/Platform.h"

#include <algorithm>

namespace ember {

static TCVar<int> CVarShadowResolution("r.Shadow.Resolution", 2048, "Size of the sun shadow map in texels.");
static TCVar<float> CVarShadowRadius("r.Shadow.Radius", 24.0f, "Half-width in metres of the area around the view target that receives sun shadows.");
static TCVar<float> CVarExposure("r.Exposure", 1.0f, "Scale applied to scene colour before tonemapping.");
static TCVar<bool> CVarTraced("r.TracedLighting", true, "Trace rays for shadows, bounced light and reflections. Off: shadow map and flat ambient.");
static TCVar<int> CVarTraceSamples("r.Traced.SamplesPerPixel", 1, "Rays of each kind per pixel per frame.");
static TCVar<int> CVarTraceFresh("r.Traced.FreshSamples", 2, "Rays per pixel for a pixel that has just come into view and has no history yet.");
static TCVar<int> CVarTraceHistory("r.Traced.HistoryFrames", 32, "How many frames a pixel averages over. More is smoother but slower to react.");
static TCVar<float> CVarTraceClamp("r.Traced.RadianceClamp", 40.0f, "Brightest value one ray may return.");
static TCVar<int> CVarCacheTile("r.SurfaceCache.TileSize", 32, "Texels along one side of a shape in the surface cache.");
static TCVar<int> CVarCachePeriod("r.SurfaceCache.UpdatePeriod", 1, "1 refreshes every cache texel each frame, 2 a quarter of them, 4 a sixteenth.");
static TCVar<int> CVarCacheSamples("r.SurfaceCache.Samples", 2, "Rays of each kind per cache texel per refresh.");
static TCVar<int> CVarCacheHistory("r.SurfaceCache.HistoryUpdates", 16, "How many refreshes a cache texel averages over.");
static TCVar<float> CVarCacheSpread("r.SurfaceCache.Spread", 0.5f, "How much neighbouring cache texels share bounced light each refresh (0..1). More is smoother and blurrier.");
static TCVar<int> CVarDenoise("r.Traced.DenoisePasses", 4, "Clean-up passes over traced lighting (0 to 4).");
static TCVar<int> CVarScreenPercentage("r.ScreenPercentage", 100, "Size at which lighting is traced, as a percentage of the output. Shapes and edges always use the full size.");
static TCVar<float> CVarSunAngle("r.Sun.AngularRadius", 1.2f, "Half-angle of the sun disc in degrees. Larger gives softer shadow edges.");
static TCVar<float> CVarBloom("r.Bloom.Intensity", 0.06f, "How much of the blurred image is mixed in. 0 turns bloom off.");
static TCVar<float> CVarBloomSpread("r.Bloom.Spread", 0.65f, "How far bloom reaches (0..1).");
static TCVar<bool> CVarSmoothEdges("r.SmoothEdges", true, "Blend jagged edges in the finished image.");
static TCVar<int> CVarVisualize("r.Visualize", 0, "0: lit scene, 1: world normals, 2: base colour. Non-zero skips lighting and shadows.");

namespace {

constexpr uint32_t kMaxPointLights = 16;
constexpr uint32_t kMaxTracePrimitives = 128;
constexpr uint32_t kBloomLevels = 6;
constexpr uint32_t kMaxEmitters = 8;

// These mirror the structs in Engine/Shaders/Common.metal and Lighting.metal.
struct ViewUniforms {
    Mat4 viewProj;
    Mat4 invViewProj;
    Mat4 lightViewProj;
    Mat4 prevViewProj;
    Vec4 cameraPos;
    Vec4 prevCameraPos;
    Vec4 sunDirection;
    Vec4 sunColor;
    Vec4 skyColor;
    Vec4 groundColor;
    Vec4 viewportSize;
    Vec4 params;
    Vec4 traceParams;
    Vec4 postParams;
    Vec4 cacheParams;
    Vec4 cacheParams2;
};

struct ObjectUniforms {
    Mat4 world;
    Vec4 baseColor;
    Vec4 material;
    Vec4 emissive;
};

struct PointLightData {
    Vec4 positionRadius;
    Vec4 color;
};

struct EmitterData {
    Vec4 axisX, axisY, axisZ;
    Vec4 centre;
    Vec4 radiance;
};

struct LightUniforms {
    PointLightData lights[kMaxPointLights];
    EmitterData emitters[kMaxEmitters];
    Vec4 counts;
};

// Mirror TracePrimitive and TraceNode in TraceCommon.metal.
struct TracePrimitive {
    Vec4 row0, row1, row2;
    Vec4 bounds;
    Vec4 albedoRoughness;
    Vec4 emissiveMetallic;
    Vec4 shape;
    Vec4 axisX, axisY, axisZ;
    Vec4 unused0, unused1;
};

struct TraceNode {
    Vec4 minSkip;
    Vec4 maxPrim;
};

struct BloomUniforms {
    Vec4 params;
};

struct DenoiseUniforms {
    Vec4 params;
};

float ToLinear(float c) { return std::pow(std::max(c, 0.0f), 2.2f); }

// The scene as rays see it: one entry per box or sphere. Glowing shapes are also listed as
// emitters, so rays can aim at them.
uint32_t BuildTraceScene(const RenderScene& scene, std::vector<TracePrimitive>& out, LightUniforms& lights)
{
    out.clear();
    uint32_t emitterCount = 0;
    for (const PrimitiveProxy& primitive : scene.primitives) {
        if (!primitive.alive || !primitive.mesh || primitive.mesh->shape == TraceShape::None || !primitive.castShadow) continue;
        if (out.size() >= kMaxTracePrimitives) break;
        const Mat4& w = primitive.world;
        Mat4 inv = Inverse(w);
        float lenX = Length(Vec3(w.m[0], w.m[1], w.m[2]));
        float lenY = Length(Vec3(w.m[4], w.m[5], w.m[6]));
        float lenZ = Length(Vec3(w.m[8], w.m[9], w.m[10]));
        bool sphere = primitive.mesh->shape == TraceShape::Sphere;
        float radius = sphere ? 0.5f * std::max(lenX, std::max(lenY, lenZ)) : 0.5f * std::sqrt(lenX * lenX + lenY * lenY + lenZ * lenZ);

        TracePrimitive t;
        t.row0 = Vec4(inv.m[0], inv.m[4], inv.m[8], inv.m[12]);
        t.row1 = Vec4(inv.m[1], inv.m[5], inv.m[9], inv.m[13]);
        t.row2 = Vec4(inv.m[2], inv.m[6], inv.m[10], inv.m[14]);
        t.bounds = Vec4(w.m[12], w.m[13], w.m[14], radius * 1.001f);
        t.albedoRoughness = Vec4(ToLinear(primitive.baseColor.x), ToLinear(primitive.baseColor.y), ToLinear(primitive.baseColor.z), primitive.roughness);
        t.emissiveMetallic = Vec4(primitive.emissive, primitive.metallic);
        t.shape = Vec4(sphere ? 2.0f : 1.0f, 0.0f, 0.0f, 0.0f);
        t.axisX = Vec4(w.m[0], w.m[1], w.m[2], 0.0f);
        t.axisY = Vec4(w.m[4], w.m[5], w.m[6], 0.0f);
        t.axisZ = Vec4(w.m[8], w.m[9], w.m[10], 0.0f);
        t.unused0 = t.unused1 = Vec4(0.0f, 0.0f, 0.0f, 0.0f);

        if (std::max(primitive.emissive.x, std::max(primitive.emissive.y, primitive.emissive.z)) > 0.0f) {
            if (!primitive.emissiveLightsScene) {
                t.shape.y = 1.0f;
            } else if (emitterCount < kMaxEmitters) {
                EmitterData& e = lights.emitters[emitterCount++];
                e.axisX = Vec4(w.m[0], w.m[1], w.m[2], 0.0f);
                e.axisY = Vec4(w.m[4], w.m[5], w.m[6], 0.0f);
                e.axisZ = Vec4(w.m[8], w.m[9], w.m[10], 0.0f);
                e.centre = Vec4(w.m[12], w.m[13], w.m[14], sphere ? 2.0f : 1.0f);
                float area = sphere ? kPi * lenX * lenX : 2.0f * (lenX * lenY + lenY * lenZ + lenX * lenZ);
                e.radiance = Vec4(primitive.emissive, area);
                t.shape.y = 1.0f;
            }
        }
        out.push_back(t);
    }
    lights.counts = Vec4(static_cast<float>(emitterCount), 0.0f, 0.0f, 0.0f);
    return static_cast<uint32_t>(out.size());
}


// A tree of bounding boxes over the trace primitives, so a ray tests a handful of them
// instead of all. Nodes are written in depth-first order; each holds the index to jump to
// when a ray misses its box. Rebuilt every frame, which is cheap at this size.
struct TraceBounds {
    Vec3 lo, hi;
};

TraceBounds BoundsOf(const TracePrimitive& t)
{
    Vec3 centre(t.bounds.x, t.bounds.y, t.bounds.z);
    Vec3 half(0.5f * (std::fabs(t.axisX.x) + std::fabs(t.axisY.x) + std::fabs(t.axisZ.x)) + 1e-3f,
              0.5f * (std::fabs(t.axisX.y) + std::fabs(t.axisY.y) + std::fabs(t.axisZ.y)) + 1e-3f,
              0.5f * (std::fabs(t.axisX.z) + std::fabs(t.axisY.z) + std::fabs(t.axisZ.z)) + 1e-3f);
    return {centre - half, centre + half};
}

void BuildTraceNodes(const std::vector<TracePrimitive>& prims, const std::vector<TraceBounds>& bounds, uint32_t* order, uint32_t count,
                     std::vector<TraceNode>& out)
{
    Vec3 lo(1e30f, 1e30f, 1e30f), hi(-1e30f, -1e30f, -1e30f), centreLo = lo, centreHi = hi;
    for (uint32_t i = 0; i < count; ++i) {
        const TraceBounds& b = bounds[order[i]];
        const Vec4& c = prims[order[i]].bounds;
        lo = Vec3(std::min(lo.x, b.lo.x), std::min(lo.y, b.lo.y), std::min(lo.z, b.lo.z));
        hi = Vec3(std::max(hi.x, b.hi.x), std::max(hi.y, b.hi.y), std::max(hi.z, b.hi.z));
        centreLo = Vec3(std::min(centreLo.x, c.x), std::min(centreLo.y, c.y), std::min(centreLo.z, c.z));
        centreHi = Vec3(std::max(centreHi.x, c.x), std::max(centreHi.y, c.y), std::max(centreHi.z, c.z));
    }
    const size_t self = out.size();
    out.push_back({Vec4(lo, 0.0f), Vec4(hi, count == 1 ? static_cast<float>(order[0]) : -1.0f)});
    if (count > 1) {
        // Split at the median along the axis the centres spread over most.
        Vec3 spread = centreHi - centreLo;
        int axis = spread.x >= spread.y && spread.x >= spread.z ? 0 : (spread.y >= spread.z ? 1 : 2);
        auto key = [&](uint32_t i) { return axis == 0 ? prims[i].bounds.x : (axis == 1 ? prims[i].bounds.y : prims[i].bounds.z); };
        uint32_t half = count / 2;
        std::nth_element(order, order + half, order + count, [&](uint32_t a, uint32_t b) { return key(a) < key(b); });
        BuildTraceNodes(prims, bounds, order, half, out);
        BuildTraceNodes(prims, bounds, order + half, count - half, out);
    }
    out[self].minSkip.w = static_cast<float>(out.size());
}

void BuildTraceTree(const std::vector<TracePrimitive>& prims, std::vector<TraceNode>& out)
{
    out.clear();
    if (prims.empty()) return;
    std::vector<TraceBounds> bounds(prims.size());
    std::vector<uint32_t> order(prims.size());
    for (size_t i = 0; i < prims.size(); ++i) {
        bounds[i] = BoundsOf(prims[i]);
        order[i] = static_cast<uint32_t>(i);
    }
    BuildTraceNodes(prims, bounds, order.data(), static_cast<uint32_t>(order.size()), out);
}

// `tracing` adds TraceCommon.metal, for the passes that follow rays.
std::string LoadShaderSource(const char* file, bool tracing = false)
{
    std::string dir = std::string(EMBER_ROOT_DIR) + "/Engine/Shaders/";
    std::string common, trace, body;
    if (!ReadTextFile(dir + "Common.metal", common) || !ReadTextFile(dir + file, body) ||
        (tracing && !ReadTextFile(dir + "TraceCommon.metal", trace))) {
        EMBER_ERROR(Renderer, "cannot read shader %s%s", dir.c_str(), file);
        return {};
    }
    return common + "\n" + trace + "\n" + body;
}

void DrawPrimitives(rhi::CommandList& cmd, const RenderScene& scene, bool shadowPass)
{
    for (const PrimitiveProxy& primitive : scene.primitives) {
        if (!primitive.alive || !primitive.mesh) continue;
        if (shadowPass && !primitive.castShadow) continue;

        ObjectUniforms object;
        object.world = primitive.world;
        object.baseColor = Vec4(primitive.baseColor, 1.0f);
        object.material = Vec4(primitive.roughness, primitive.metallic, 0.0f, 0.0f);
        object.emissive = Vec4(primitive.emissive, 0.0f);
        cmd.SetUniforms(rhi::ShaderStage::Vertex, 1, &object, sizeof(object));
        if (!shadowPass) cmd.SetUniforms(rhi::ShaderStage::Fragment, 1, &object, sizeof(object));
        cmd.SetVertexBuffer(primitive.mesh->vertexBuffer.get());
        cmd.DrawIndexed(primitive.mesh->indexBuffer.get(), primitive.mesh->indexCount);
    }
}

} // namespace

DeferredRenderer::DeferredRenderer(rhi::Device& device) : device_(device)
{
    std::string baseSource = LoadShaderSource("BasePass.metal");
    std::string shadowSource = LoadShaderSource("ShadowDepth.metal");
    std::string lightingSource = LoadShaderSource("Lighting.metal");
    std::string tonemapSource = LoadShaderSource("Tonemap.metal");
    std::string tracedSource = LoadShaderSource("TracedLighting.metal", true);
    std::string cacheSource = LoadShaderSource("SurfaceCache.metal", true);
    rhi::ShaderRef cacheVS = device.CreateShader(cacheSource, "FullscreenVS", rhi::ShaderStage::Vertex);
    rhi::ShaderRef cacheFS = device.CreateShader(cacheSource, "SurfaceCacheFS", rhi::ShaderStage::Fragment);
    std::string bloomSource = LoadShaderSource("Bloom.metal");
    std::string denoiseSource = LoadShaderSource("Denoise.metal");
    rhi::ShaderRef denoiseVS = device.CreateShader(denoiseSource, "FullscreenVS", rhi::ShaderStage::Vertex);
    rhi::ShaderRef denoiseFS = device.CreateShader(denoiseSource, "DenoiseFS", rhi::ShaderStage::Fragment);
    std::string upsampleSource = LoadShaderSource("Upsample.metal");
    rhi::ShaderRef upsampleVS = device.CreateShader(upsampleSource, "FullscreenVS", rhi::ShaderStage::Vertex);
    rhi::ShaderRef upsampleFS = device.CreateShader(upsampleSource, "UpsampleFS", rhi::ShaderStage::Fragment);

    rhi::ShaderRef baseVS = device.CreateShader(baseSource, "BaseVS", rhi::ShaderStage::Vertex);
    rhi::ShaderRef baseFS = device.CreateShader(baseSource, "BaseFS", rhi::ShaderStage::Fragment);
    rhi::ShaderRef shadowVS = device.CreateShader(shadowSource, "ShadowVS", rhi::ShaderStage::Vertex);
    rhi::ShaderRef lightingVS = device.CreateShader(lightingSource, "FullscreenVS", rhi::ShaderStage::Vertex);
    rhi::ShaderRef lightingFS = device.CreateShader(lightingSource, "LightingFS", rhi::ShaderStage::Fragment);
    fullscreenVS_ = device.CreateShader(tonemapSource, "FullscreenVS", rhi::ShaderStage::Vertex);
    tonemapFS_ = device.CreateShader(tonemapSource, "TonemapFS", rhi::ShaderStage::Fragment);
    visualizeFS_ = device.CreateShader(tonemapSource, "VisualizeFS", rhi::ShaderStage::Fragment);
    smoothEdgesFS_ = device.CreateShader(tonemapSource, "SmoothEdgesFS", rhi::ShaderStage::Fragment);
    rhi::ShaderRef tracedVS = device.CreateShader(tracedSource, "FullscreenVS", rhi::ShaderStage::Vertex);
    rhi::ShaderRef tracedFS = device.CreateShader(tracedSource, "TracedLightingFS", rhi::ShaderStage::Fragment);
    rhi::ShaderRef bloomVS = device.CreateShader(bloomSource, "FullscreenVS", rhi::ShaderStage::Vertex);
    rhi::ShaderRef bloomDownFS = device.CreateShader(bloomSource, "BloomDownFS", rhi::ShaderStage::Fragment);
    rhi::ShaderRef bloomUpFS = device.CreateShader(bloomSource, "BloomUpFS", rhi::ShaderStage::Fragment);
    if (!baseVS || !baseFS || !shadowVS || !lightingVS || !lightingFS || !fullscreenVS_ || !tonemapFS_ || !visualizeFS_ || !smoothEdgesFS_ || !tracedVS || !tracedFS ||
        !bloomVS || !bloomDownFS || !bloomUpFS || !denoiseVS || !denoiseFS || !upsampleVS || !upsampleFS || !cacheVS || !cacheFS) {
        return;
    }

    rhi::PipelineDesc shadow;
    shadow.name = "ShadowDepth";
    shadow.vertexShader = shadowVS;
    shadow.depthFormat = rhi::Format::Depth32Float;
    shadow.depthWrite = true;
    shadow.depthCompare = rhi::CompareOp::LessEqual;
    shadow.cull = rhi::CullMode::Back;
    shadow.layout = rhi::VertexLayout::PositionNormal;
    shadow.depthBias = 2.0f;
    shadow.slopeScaledDepthBias = 2.5f;
    shadowPipeline_ = device.CreatePipeline(shadow);

    rhi::PipelineDesc base;
    base.name = "BasePass";
    base.vertexShader = baseVS;
    base.fragmentShader = baseFS;
    base.colorFormats[0] = rhi::Format::RGBA16Float;
    base.colorFormats[1] = rhi::Format::RGBA8Unorm;
    base.colorFormats[2] = rhi::Format::RGBA16Float;
    base.colorCount = 3;
    base.depthFormat = rhi::Format::Depth32Float;
    base.depthWrite = true;
    base.depthCompare = rhi::CompareOp::Less;
    base.cull = rhi::CullMode::Back;
    base.layout = rhi::VertexLayout::PositionNormal;
    basePipeline_ = device.CreatePipeline(base);

    rhi::PipelineDesc lighting;
    lighting.name = "Lighting";
    lighting.vertexShader = lightingVS;
    lighting.fragmentShader = lightingFS;
    lighting.colorFormats[0] = rhi::Format::RGBA16Float;
    lighting.colorCount = 1;
    lighting.cull = rhi::CullMode::None;
    lightingPipeline_ = device.CreatePipeline(lighting);

    rhi::PipelineDesc traced;
    traced.name = "TracedLighting";
    traced.vertexShader = tracedVS;
    traced.fragmentShader = tracedFS;
    traced.colorFormats[0] = rhi::Format::RGBA16Float;
    traced.colorFormats[1] = rhi::Format::RGBA16Float;
    traced.colorFormats[2] = rhi::Format::RGBA16Float;
    traced.colorFormats[3] = rhi::Format::RGBA16Float;
    traced.colorCount = 4;
    traced.cull = rhi::CullMode::None;
    tracedPipeline_ = device.CreatePipeline(traced);
    traced.name = "SurfaceCache";
    traced.vertexShader = cacheVS;
    traced.fragmentShader = cacheFS;
    traced.colorCount = 3;
    traced.colorFormats[3] = rhi::Format::Unknown;
    surfaceCachePipeline_ = device.CreatePipeline(traced);

    rhi::PipelineDesc denoise;
    denoise.name = "Denoise";
    denoise.vertexShader = denoiseVS;
    denoise.fragmentShader = denoiseFS;
    denoise.colorFormats[0] = rhi::Format::RGBA16Float;
    denoise.colorCount = 1;
    denoise.cull = rhi::CullMode::None;
    denoisePipeline_ = device.CreatePipeline(denoise);
    denoise.name = "Upsample";
    denoise.vertexShader = upsampleVS;
    denoise.fragmentShader = upsampleFS;
    upsamplePipeline_ = device.CreatePipeline(denoise);

    rhi::PipelineDesc bloom;
    bloom.name = "BloomDown";
    bloom.vertexShader = bloomVS;
    bloom.fragmentShader = bloomDownFS;
    bloom.colorFormats[0] = rhi::Format::RGBA16Float;
    bloom.colorCount = 1;
    bloom.cull = rhi::CullMode::None;
    bloomDownPipeline_ = device.CreatePipeline(bloom);
    bloom.name = "BloomUp";
    bloom.fragmentShader = bloomUpFS;
    bloomUpPipeline_ = device.CreatePipeline(bloom);

    for (rhi::BufferRef& buffer : traceBuffers_) buffer = device.CreateBuffer(nullptr, sizeof(TracePrimitive) * kMaxTracePrimitives);
    for (rhi::BufferRef& buffer : nodeBuffers_) buffer = device.CreateBuffer(nullptr, sizeof(TraceNode) * kMaxTracePrimitives * 2);

    valid_ = shadowPipeline_ && basePipeline_ && lightingPipeline_ && tracedPipeline_ && surfaceCachePipeline_ && denoisePipeline_ && upsamplePipeline_ && bloomDownPipeline_ && bloomUpPipeline_;
}

void DeferredRenderer::EnsureHistory(uint32_t width, uint32_t height)
{
    if (historyColor_[0] && historyColor_[0]->desc.width == width && historyColor_[0]->desc.height == height) return;
    const rhi::TextureDesc desc = {width, height, rhi::Format::RGBA16Float, rhi::Usage_RenderTarget | rhi::Usage_Sampled};
    for (int i = 0; i < 2; ++i) {
        historyColor_[i] = device_.CreateTexture(desc, "LitHistory");
        historyInfo_[i] = device_.CreateTexture(desc, "LitHistoryInfo");
        historyMatte_[i] = device_.CreateTexture(desc, "LitHistoryMatte");
        historySlow_[i] = device_.CreateTexture(desc, "LitHistorySlow");
    }
    historyValid_ = false;
}

void DeferredRenderer::EnsureSurfaceCache(uint32_t width, uint32_t height)
{
    if (cacheLight_[0] && cacheLight_[0]->desc.width == width && cacheLight_[0]->desc.height == height) return;
    const rhi::TextureDesc desc = {width, height, rhi::Format::RGBA16Float, rhi::Usage_RenderTarget | rhi::Usage_Sampled};
    for (int i = 0; i < 2; ++i) {
        cacheLight_[i] = device_.CreateTexture(desc, "SurfaceCacheLight");
        cacheSoft_[i] = device_.CreateTexture(desc, "SurfaceCacheSoft");
        cacheBounced_[i] = device_.CreateTexture(desc, "SurfaceCacheBounced");
    }
    cacheFrames_ = 0;
}

rhi::PipelineRef DeferredRenderer::OutputPipeline(rhi::Format format, OutputKind kind)
{
    auto key = std::make_pair(format, kind);
    auto it = outputPipelines_.find(key);
    if (it != outputPipelines_.end()) return it->second;

    rhi::PipelineDesc desc;
    desc.name = kind == OutputKind::Tonemap ? "Tonemap" : (kind == OutputKind::Visualize ? "Visualize" : "SmoothEdges");
    desc.vertexShader = fullscreenVS_;
    desc.fragmentShader = kind == OutputKind::Tonemap ? tonemapFS_ : (kind == OutputKind::Visualize ? visualizeFS_ : smoothEdgesFS_);
    desc.colorFormats[0] = format;
    desc.colorCount = 1;
    desc.cull = rhi::CullMode::None;
    rhi::PipelineRef pipeline = device_.CreatePipeline(desc);
    outputPipelines_[key] = pipeline;
    return pipeline;
}

void DeferredRenderer::Render(rhi::CommandList& cmd, const RenderScene& scene, const ViewInfo& view, const rhi::TextureRef& output)
{
    EMBER_CHECK(valid_ && output != nullptr);
    const uint32_t width = output->desc.width;
    const uint32_t height = output->desc.height;
    const uint32_t shadowSize = static_cast<uint32_t>(std::max(256, CVarShadowResolution.Get()));
    const int visualize = CVarVisualize.Get();
    const bool traced = CVarTraced.Get();
    const bool accumulate = traced && visualize == 0;
    // Traced lighting may run at a lower resolution than the GBuffer; Upsample brings it back.
    const float lightScale = accumulate ? static_cast<float>(Clamp(CVarScreenPercentage.Get(), 25, 100)) / 100.0f : 1.0f;
    const uint32_t lightWidth = std::max(16u, static_cast<uint32_t>(static_cast<float>(width) * lightScale + 0.5f));
    const uint32_t lightHeight = std::max(16u, static_cast<uint32_t>(static_cast<float>(height) * lightScale + 0.5f));
    const float bloomIntensity = visualize == 0 ? Clamp(CVarBloom.Get(), 0.0f, 1.0f) : 0.0f;

    // ---- per-view constants ----
    Mat4 viewMatrix = Mat4::LookAt(view.position, view.target, Vec3(0, 1, 0));
    Mat4 projection = Mat4::Perspective(view.fovY, static_cast<float>(width) / static_cast<float>(height), view.zNear, view.zFar);
    Mat4 viewProj = projection * viewMatrix;

    Vec3 toSun = Normalize(-scene.sun.direction);
    float radius = std::max(1.0f, CVarShadowRadius.Get());
    Vec3 lightUp = std::fabs(toSun.y) > 0.99f ? Vec3(1, 0, 0) : Vec3(0, 1, 0);
    Mat4 lightView = Mat4::LookAt(view.target + toSun * (radius * 2.0f), view.target, lightUp);
    Mat4 lightProj = Mat4::Ortho(-radius, radius, -radius, radius, 0.1f, radius * 4.0f);

    uint32_t lightCount = 0;
    LightUniforms lightUniforms = {};
    for (const PointLightProxy& light : scene.pointLights) {
        if (!light.alive || lightCount >= kMaxPointLights) continue;
        lightUniforms.lights[lightCount].positionRadius = Vec4(light.position, light.radius);
        lightUniforms.lights[lightCount].color = Vec4(light.color * light.intensity, 1.0f);
        ++lightCount;
    }

    uint32_t tracePrimitiveCount = 0;
    rhi::Buffer* traceBuffer = traceBuffers_[frameIndex_ % 3].get();
    rhi::Buffer* nodeBuffer = nodeBuffers_[frameIndex_ % 3].get();
    uint32_t traceNodeCount = 0;
    uint32_t cacheTile = 32;
    if (accumulate) {
        EnsureHistory(lightWidth, lightHeight);
        static std::vector<TracePrimitive> tracePrimitives;
        tracePrimitiveCount = BuildTraceScene(scene, tracePrimitives, lightUniforms);
        if (tracePrimitiveCount > 0) device_.UpdateBuffer(traceBuffer, tracePrimitives.data(), sizeof(TracePrimitive) * tracePrimitiveCount);
        static std::vector<TraceNode> traceNodes;
        BuildTraceTree(tracePrimitives, traceNodes);
        traceNodeCount = static_cast<uint32_t>(traceNodes.size());
        if (traceNodeCount > 0) device_.UpdateBuffer(nodeBuffer, traceNodes.data(), sizeof(TraceNode) * traceNodeCount);
        // One row of six tiles per shape; rows are added sixteen at a time.
        cacheTile = static_cast<uint32_t>(Clamp(CVarCacheTile.Get(), 8, 128));
        EnsureSurfaceCache(cacheTile * 6, cacheTile * std::max(16u, (tracePrimitiveCount + 15u) / 16u * 16u));
    } else {
        historyValid_ = false;
        cacheFrames_ = 0;
    }

    ViewUniforms viewUniforms;
    viewUniforms.viewProj = viewProj;
    viewUniforms.invViewProj = Inverse(viewProj);
    viewUniforms.lightViewProj = lightProj * lightView;
    viewUniforms.prevViewProj = prevViewProj_;
    viewUniforms.cameraPos = Vec4(view.position, 1.0f);
    viewUniforms.prevCameraPos = Vec4(prevCameraPos_, 1.0f);
    viewUniforms.sunDirection = Vec4(toSun, std::tan(Radians(Clamp(CVarSunAngle.Get(), 0.0f, 20.0f))));
    viewUniforms.sunColor = Vec4(scene.sun.color * scene.sun.intensity, 1.0f);
    viewUniforms.skyColor = Vec4(scene.sky.skyColor * scene.sky.intensity, 1.0f);
    viewUniforms.groundColor = Vec4(scene.sky.groundColor * scene.sky.intensity, 1.0f);
    viewUniforms.viewportSize = Vec4(static_cast<float>(lightWidth), static_cast<float>(lightHeight), 1.0f / static_cast<float>(lightWidth),
                                     1.0f / static_cast<float>(lightHeight)); // size of the lighting image
    viewUniforms.params = Vec4(static_cast<float>(lightCount), 1.0f / static_cast<float>(shadowSize), CVarExposure.Get(), static_cast<float>(visualize));
    viewUniforms.traceParams = Vec4(static_cast<float>(tracePrimitiveCount), static_cast<float>((frameIndex_ & 0xFFFFu) + 65536u * static_cast<uint32_t>(Clamp(CVarTraceFresh.Get(), 1, 8))),
                                    static_cast<float>(Clamp(CVarTraceHistory.Get(), 1, 4096)), Clamp(CVarCacheSpread.Get(), 0.0f, 1.0f));
    viewUniforms.postParams = Vec4(bloomIntensity, historyValid_ ? 1.0f : 0.0f, static_cast<float>(Clamp(CVarTraceSamples.Get(), 1, 64)),
                                   std::max(1.0f, CVarTraceClamp.Get()));

    if (accumulate) {
        viewUniforms.cacheParams = Vec4(static_cast<float>(cacheTile), 1.0f / static_cast<float>(cacheLight_[0]->desc.width),
                                        1.0f / static_cast<float>(cacheLight_[0]->desc.height), static_cast<float>(traceNodeCount));
        // A new cache refreshes everything for its first frames so it fills in quickly.
        const bool warm = cacheFrames_ >= 12;
        viewUniforms.cacheParams2 = Vec4(warm ? static_cast<float>(Clamp(CVarCachePeriod.Get(), 1, 4)) : 1.0f, static_cast<float>(Clamp(CVarCacheSamples.Get(), 1, 16)),
                                         static_cast<float>(Clamp(CVarCacheHistory.Get(), 1, 256)), cacheFrames_ > 0 ? 1.0f : 0.0f);
    } else {
        viewUniforms.cacheParams = viewUniforms.cacheParams2 = Vec4(0.0f, 0.0f, 0.0f, 0.0f);
    }

    // ---- frame graph ----
    const uint32_t kTarget = rhi::Usage_RenderTarget | rhi::Usage_Sampled;
    RenderGraph graph(device_, pool_);
    RGTexture outputTex = graph.ImportTexture(output, "Output");
    RGTexture shadowMap = graph.CreateTexture({shadowSize, shadowSize, rhi::Format::Depth32Float, kTarget}, "ShadowMap");
    RGTexture gbufferA = graph.CreateTexture({width, height, rhi::Format::RGBA16Float, kTarget}, "GBufferA");
    RGTexture gbufferB = graph.CreateTexture({width, height, rhi::Format::RGBA8Unorm, kTarget}, "GBufferB");
    RGTexture gbufferC = graph.CreateTexture({width, height, rhi::Format::RGBA16Float, kTarget}, "GBufferC");
    RGTexture sceneDepth = graph.CreateTexture({width, height, rhi::Format::Depth32Float, kTarget}, "SceneDepth");
    RGTexture sceneColor = graph.CreateTexture({width, height, rhi::Format::RGBA16Float, kTarget}, "SceneColor");

    graph.AddPass(
        "ShadowDepth",
        [&](RGPassBuilder& builder) { builder.WriteDepth(shadowMap, rhi::LoadOp::Clear, 1.0f); },
        [&](RGPassContext& context) {
            context.cmd.SetPipeline(shadowPipeline_.get());
            context.cmd.SetUniforms(rhi::ShaderStage::Vertex, 0, &viewUniforms, sizeof(viewUniforms));
            DrawPrimitives(context.cmd, scene, true);
        });

    graph.AddPass(
        "BasePass",
        [&](RGPassBuilder& builder) {
            builder.WriteColor(0, gbufferA, rhi::LoadOp::Clear, Vec4(0, 0, 0, 1));
            builder.WriteColor(1, gbufferB, rhi::LoadOp::Clear, Vec4(0, 0, 0, 0));
            builder.WriteColor(2, gbufferC, rhi::LoadOp::Clear, Vec4(0, 0, 0, 0));
            builder.WriteDepth(sceneDepth, rhi::LoadOp::Clear, 1.0f);
        },
        [&](RGPassContext& context) {
            context.cmd.SetPipeline(basePipeline_.get());
            context.cmd.SetUniforms(rhi::ShaderStage::Vertex, 0, &viewUniforms, sizeof(viewUniforms));
            DrawPrimitives(context.cmd, scene, false);
        });

    // Lit colour comes from one of two passes. With traced lighting nothing reads the
    // shadow map, so the graph drops ShadowDepth on its own.
    RGTexture lit = sceneColor;
    if (accumulate) {
        const uint32_t write = frameIndex_ & 1u;
        RGTexture newColor = graph.ImportTexture(historyColor_[write], "LitColor");
        RGTexture newInfo = graph.ImportTexture(historyInfo_[write], "LitInfo");
        RGTexture oldColor = graph.ImportTexture(historyColor_[write ^ 1u], "LitHistory");
        RGTexture oldInfo = graph.ImportTexture(historyInfo_[write ^ 1u], "LitHistoryInfo");
        RGTexture newMatte = graph.ImportTexture(historyMatte_[write], "LitMatte");
        RGTexture oldMatte = graph.ImportTexture(historyMatte_[write ^ 1u], "LitHistoryMatte");
        RGTexture newSlow = graph.ImportTexture(historySlow_[write], "LitSlow");
        RGTexture oldSlow = graph.ImportTexture(historySlow_[write ^ 1u], "LitHistorySlow");
        RGTexture newCacheLight = graph.ImportTexture(cacheLight_[write], "SurfaceCacheLight");
        RGTexture newCacheSoft = graph.ImportTexture(cacheSoft_[write], "SurfaceCacheSoft");
        RGTexture oldCacheLight = graph.ImportTexture(cacheLight_[write ^ 1u], "SurfaceCacheLightOld");
        RGTexture oldCacheSoft = graph.ImportTexture(cacheSoft_[write ^ 1u], "SurfaceCacheSoftOld");
        RGTexture newCacheBounced = graph.ImportTexture(cacheBounced_[write], "SurfaceCacheBounced");
        RGTexture oldCacheBounced = graph.ImportTexture(cacheBounced_[write ^ 1u], "SurfaceCacheBouncedOld");
        graph.AddPass(
            "SurfaceCache",
            [&](RGPassBuilder& builder) {
                builder.Read(oldCacheLight);
                builder.Read(oldCacheSoft);
                builder.Read(oldCacheBounced);
                builder.WriteColor(0, newCacheLight, rhi::LoadOp::DontCare);
                builder.WriteColor(1, newCacheSoft, rhi::LoadOp::DontCare);
                builder.WriteColor(2, newCacheBounced, rhi::LoadOp::DontCare);
            },
            [&, oldCacheLight, oldCacheSoft, oldCacheBounced](RGPassContext& context) {
                context.cmd.SetPipeline(surfaceCachePipeline_.get());
                context.cmd.SetUniforms(rhi::ShaderStage::Fragment, 0, &viewUniforms, sizeof(viewUniforms));
                context.cmd.SetUniforms(rhi::ShaderStage::Fragment, 1, &lightUniforms, sizeof(lightUniforms));
                context.cmd.SetBuffer(rhi::ShaderStage::Fragment, 2, traceBuffer);
                context.cmd.SetBuffer(rhi::ShaderStage::Fragment, 3, nodeBuffer);
                context.cmd.SetTexture(0, context.Texture(oldCacheLight));
                context.cmd.SetTexture(1, context.Texture(oldCacheSoft));
                context.cmd.SetTexture(2, context.Texture(oldCacheBounced));
                context.cmd.Draw(3);
            });
        lit = newColor;
        graph.AddPass(
            "TracedLighting",
            [&](RGPassBuilder& builder) {
                builder.Read(gbufferA);
                builder.Read(gbufferB);
                builder.Read(gbufferC);
                builder.Read(sceneDepth);
                builder.Read(oldColor);
                builder.Read(oldInfo);
                builder.Read(oldMatte);
                builder.Read(oldSlow);
                builder.Read(newCacheLight);
                builder.Read(newCacheSoft);
                builder.WriteColor(0, newColor, rhi::LoadOp::DontCare);
                builder.WriteColor(1, newInfo, rhi::LoadOp::DontCare);
                builder.WriteColor(2, newMatte, rhi::LoadOp::DontCare);
                builder.WriteColor(3, newSlow, rhi::LoadOp::DontCare);
            },
            [&, oldColor, oldInfo, oldMatte, oldSlow, newCacheLight, newCacheSoft](RGPassContext& context) {
                context.cmd.SetPipeline(tracedPipeline_.get());
                context.cmd.SetUniforms(rhi::ShaderStage::Fragment, 0, &viewUniforms, sizeof(viewUniforms));
                context.cmd.SetUniforms(rhi::ShaderStage::Fragment, 1, &lightUniforms, sizeof(lightUniforms));
                context.cmd.SetBuffer(rhi::ShaderStage::Fragment, 2, traceBuffer);
                context.cmd.SetTexture(0, context.Texture(gbufferA));
                context.cmd.SetTexture(1, context.Texture(gbufferB));
                context.cmd.SetTexture(2, context.Texture(gbufferC));
                context.cmd.SetTexture(3, context.Texture(sceneDepth));
                context.cmd.SetTexture(4, context.Texture(oldColor));
                context.cmd.SetTexture(5, context.Texture(oldInfo));
                context.cmd.SetTexture(6, context.Texture(oldMatte));
                context.cmd.SetTexture(7, context.Texture(oldSlow));
                context.cmd.SetTexture(8, context.Texture(newCacheLight));
                context.cmd.SetTexture(9, context.Texture(newCacheSoft));
                context.cmd.SetBuffer(rhi::ShaderStage::Fragment, 3, nodeBuffer);
                context.cmd.Draw(3);
            });
    } else {
        graph.AddPass(
            "Lighting",
            [&](RGPassBuilder& builder) {
                builder.Read(gbufferA);
                builder.Read(gbufferB);
                builder.Read(gbufferC);
                builder.Read(sceneDepth);
                builder.Read(shadowMap);
                builder.WriteColor(0, sceneColor, rhi::LoadOp::DontCare);
            },
            [&](RGPassContext& context) {
                context.cmd.SetPipeline(lightingPipeline_.get());
                context.cmd.SetUniforms(rhi::ShaderStage::Fragment, 0, &viewUniforms, sizeof(viewUniforms));
                context.cmd.SetUniforms(rhi::ShaderStage::Fragment, 1, &lightUniforms, sizeof(lightUniforms));
                context.cmd.SetTexture(0, context.Texture(gbufferA));
                context.cmd.SetTexture(1, context.Texture(gbufferB));
                context.cmd.SetTexture(2, context.Texture(sceneDepth));
                context.cmd.SetTexture(3, context.Texture(shadowMap));
                context.cmd.SetTexture(4, context.Texture(gbufferC));
                context.cmd.Draw(3);
            });
    }

    // Clean-up passes over the traced result. They change only what is shown; the running
    // average kept for next frame stays untouched, so it does not get blurrier over time.
    if (accumulate) {
        static const char* const kDenoiseNames[4] = {"Denoise1", "Denoise2", "Denoise3", "Denoise4"};
        static const float kTolerance[4] = {2.5f, 1.2f, 0.8f, 0.6f};
        RGTexture info = graph.ImportTexture(historyInfo_[frameIndex_ & 1u], "LitInfo");
        int passes = Clamp(CVarDenoise.Get(), 0, 4);
        for (int i = 0; i < passes; ++i) {
            RGTexture target = graph.CreateTexture({lightWidth, lightHeight, rhi::Format::RGBA16Float, kTarget}, kDenoiseNames[i]);
            RGTexture from = lit;
            DenoiseUniforms uniforms = {Vec4(static_cast<float>(1 << i), kTolerance[i], i == 0 ? 1.0f : 0.0f, 0.0f)};
            graph.AddPass(
                kDenoiseNames[i],
                [&](RGPassBuilder& builder) {
                    builder.Read(from);
                    builder.Read(gbufferA);
                    builder.Read(info);
                    builder.Read(gbufferB);
                    builder.WriteColor(0, target, rhi::LoadOp::DontCare);
                },
                [this, &viewUniforms, from, gbufferA, gbufferB, info, uniforms](RGPassContext& context) {
                    context.cmd.SetPipeline(denoisePipeline_.get());
                    context.cmd.SetUniforms(rhi::ShaderStage::Fragment, 0, &viewUniforms, sizeof(viewUniforms));
                    context.cmd.SetUniforms(rhi::ShaderStage::Fragment, 1, &uniforms, sizeof(uniforms));
                    context.cmd.SetTexture(0, context.Texture(from));
                    context.cmd.SetTexture(1, context.Texture(gbufferA));
                    context.cmd.SetTexture(2, context.Texture(info));
                    context.cmd.SetTexture(3, context.Texture(gbufferB));
                    context.cmd.Draw(3);
                });
            lit = target;
        }

        if (lightWidth != width || lightHeight != height) {
            RGTexture target = graph.CreateTexture({width, height, rhi::Format::RGBA16Float, kTarget}, "LitFullSize");
            RGTexture from = lit;
            graph.AddPass(
                "Upsample",
                [&](RGPassBuilder& builder) {
                    builder.Read(from);
                    builder.Read(info);
                    builder.Read(gbufferA);
                    builder.Read(gbufferB);
                    builder.Read(sceneDepth);
                    builder.WriteColor(0, target, rhi::LoadOp::DontCare);
                },
                [this, &viewUniforms, from, info, gbufferA, gbufferB, sceneDepth](RGPassContext& context) {
                    context.cmd.SetPipeline(upsamplePipeline_.get());
                    context.cmd.SetUniforms(rhi::ShaderStage::Fragment, 0, &viewUniforms, sizeof(viewUniforms));
                    context.cmd.SetTexture(0, context.Texture(from));
                    context.cmd.SetTexture(1, context.Texture(info));
                    context.cmd.SetTexture(2, context.Texture(gbufferA));
                    context.cmd.SetTexture(3, context.Texture(gbufferB));
                    context.cmd.SetTexture(4, context.Texture(sceneDepth));
                    context.cmd.Draw(3);
                });
            lit = target;
        }
    }

    // Bloom: shrink the lit image level by level, then grow it back, blending as it goes.
    RGTexture bloomResult = lit;
    if (bloomIntensity > 0.0f) {
        static const char* const kDownNames[kBloomLevels] = {"BloomDown1", "BloomDown2", "BloomDown3", "BloomDown4", "BloomDown5", "BloomDown6"};
        static const char* const kUpNames[kBloomLevels] = {"BloomUp1", "BloomUp2", "BloomUp3", "BloomUp4", "BloomUp5", "BloomUp6"};
        RGTexture down[kBloomLevels];
        uint32_t levels = 0;
        RGTexture previous = lit;
        for (uint32_t i = 0; i < kBloomLevels; ++i) {
            uint32_t w = width >> (i + 1), h = height >> (i + 1);
            if (w < 8 || h < 8) break;
            down[i] = graph.CreateTexture({w, h, rhi::Format::RGBA16Float, kTarget}, kDownNames[i]);
            RGTexture source = previous, target = down[i];
            BloomUniforms uniforms = {Vec4(i == 0 ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f)};
            graph.AddPass(
                kDownNames[i],
                [&](RGPassBuilder& builder) {
                    builder.Read(source);
                    builder.WriteColor(0, target, rhi::LoadOp::DontCare);
                },
                [this, source, uniforms](RGPassContext& context) {
                    context.cmd.SetPipeline(bloomDownPipeline_.get());
                    context.cmd.SetUniforms(rhi::ShaderStage::Fragment, 1, &uniforms, sizeof(uniforms));
                    context.cmd.SetTexture(0, context.Texture(source));
                    context.cmd.Draw(3);
                });
            previous = down[i];
            ++levels;
        }
        if (levels > 0) {
            RGTexture wider = down[levels - 1];
            BloomUniforms uniforms = {Vec4(0.0f, Clamp(CVarBloomSpread.Get(), 0.0f, 1.0f), 0.0f, 0.0f)};
            for (uint32_t i = levels - 1; i-- > 0;) {
                uint32_t w = width >> (i + 1), h = height >> (i + 1);
                RGTexture target = graph.CreateTexture({w, h, rhi::Format::RGBA16Float, kTarget}, kUpNames[i]);
                RGTexture same = down[i], from = wider;
                graph.AddPass(
                    kUpNames[i],
                    [&](RGPassBuilder& builder) {
                        builder.Read(from);
                        builder.Read(same);
                        builder.WriteColor(0, target, rhi::LoadOp::DontCare);
                    },
                    [this, from, same, uniforms](RGPassContext& context) {
                        context.cmd.SetPipeline(bloomUpPipeline_.get());
                        context.cmd.SetUniforms(rhi::ShaderStage::Fragment, 1, &uniforms, sizeof(uniforms));
                        context.cmd.SetTexture(0, context.Texture(from));
                        context.cmd.SetTexture(1, context.Texture(same));
                        context.cmd.Draw(3);
                    });
                wider = target;
            }
            bloomResult = wider;
        }
    }

    // Output. A GBuffer view reads one GBuffer target and nothing else, so no pass depends
    // on the lighting passes any more and the graph drops them on its own.
    if (visualize != 0) {
        RGTexture source = visualize == 1 ? gbufferA : gbufferB;
        rhi::PipelineRef pipeline = OutputPipeline(output->desc.format, OutputKind::Visualize);
        graph.AddPass(
            "Visualize",
            [&](RGPassBuilder& builder) {
                builder.Read(source);
                builder.WriteColor(0, outputTex, rhi::LoadOp::DontCare);
            },
            [&, source, pipeline](RGPassContext& context) {
                context.cmd.SetPipeline(pipeline.get());
                context.cmd.SetUniforms(rhi::ShaderStage::Fragment, 0, &viewUniforms, sizeof(viewUniforms));
                context.cmd.SetTexture(0, context.Texture(source));
                context.cmd.Draw(3);
            });
    } else {
        const bool smooth = CVarSmoothEdges.Get();
        RGTexture display = smooth ? graph.CreateTexture({width, height, rhi::Format::RGBA8Unorm, kTarget}, "DisplayColor") : outputTex;
        rhi::PipelineRef tonemapPipeline = OutputPipeline(smooth ? rhi::Format::RGBA8Unorm : output->desc.format, OutputKind::Tonemap);
        graph.AddPass(
            "Tonemap",
            [&](RGPassBuilder& builder) {
                builder.Read(lit);
                builder.Read(bloomResult);
                builder.WriteColor(0, display, rhi::LoadOp::DontCare);
            },
            [&, lit, bloomResult, tonemapPipeline](RGPassContext& context) {
                context.cmd.SetPipeline(tonemapPipeline.get());
                context.cmd.SetUniforms(rhi::ShaderStage::Fragment, 0, &viewUniforms, sizeof(viewUniforms));
                context.cmd.SetTexture(0, context.Texture(lit));
                context.cmd.SetTexture(1, context.Texture(bloomResult));
                context.cmd.Draw(3);
            });
        if (smooth) {
            rhi::PipelineRef pipeline = OutputPipeline(output->desc.format, OutputKind::SmoothEdges);
            graph.AddPass(
                "SmoothEdges",
                [&](RGPassBuilder& builder) {
                    builder.Read(display);
                    builder.WriteColor(0, outputTex, rhi::LoadOp::DontCare);
                },
                [&, display, pipeline](RGPassContext& context) {
                    context.cmd.SetPipeline(pipeline.get());
                    context.cmd.SetUniforms(rhi::ShaderStage::Fragment, 0, &viewUniforms, sizeof(viewUniforms));
                    context.cmd.SetTexture(0, context.Texture(display));
                    context.cmd.Draw(3);
                });
        }
    }

    graph.Execute(cmd);
    stats_ = graph.GetStats();
    passes_ = graph.ExecutedPasses();
    pool_.EndFrame();

    historyValid_ = accumulate;
    if (accumulate) ++cacheFrames_;
    prevViewProj_ = viewProj;
    prevCameraPos_ = view.position;
    ++frameIndex_;
}

} // namespace ember
