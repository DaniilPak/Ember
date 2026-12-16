// Prepended to every shader file. Layouts here mirror the structs in
// Engine/Source/Renderer/DeferredRenderer.cpp.
//
// Buffer slots: vertex data is buffer 0, per-view uniforms buffer 1, per-pass or
// per-object uniforms buffer 2.

#include <metal_stdlib>
using namespace metal;

struct ViewUniforms {
    float4x4 viewProj;
    float4x4 invViewProj;
    float4x4 lightViewProj;
    float4x4 prevViewProj;
    float4 cameraPos;
    float4 prevCameraPos;
    float4 sunDirection;  // xyz: unit vector towards the sun, w: tangent of the sun disc's angular radius
    float4 sunColor;      // rgb: colour times intensity
    float4 skyColor;
    float4 groundColor;
    float4 viewportSize;  // xy: size in pixels, zw: 1 / size
    float4 params;        // x: point light count, y: shadow texel size, z: exposure, w: visualize mode
    float4 traceParams;   // x: traced primitive count, y: frame index + 65536 * rays for a fresh pixel, z: history length,
                          // w: how much surface cache texels share bounced light with neighbours
    float4 postParams;    // x: bloom intensity, y: 1 when last frame's history is usable, z: samples per pixel, w: radiance clamp
    float4 cacheParams;   // x: surface cache tile size in texels, yz: 1 / atlas size, w: node count of the ray tree
    float4 cacheParams2;  // x: update period, y: samples per update, z: updates averaged, w: 1 when the cache holds data
};

struct ObjectUniforms {
    float4x4 world;
    float4 baseColor;
    float4 material;      // x: roughness, y: metallic
    float4 emissive;      // rgb: emitted light
};

struct PointLight {
    float4 positionRadius; // xyz: position, w: radius
    float4 color;          // rgb: colour times intensity
};

// A glowing box or sphere that rays aim at on purpose instead of finding it by luck.
struct Emitter {
    float4 axisX;    // xyz: the shape's full extent along its local x axis, in world space
    float4 axisY;
    float4 axisZ;
    float4 centre;   // xyz: centre, w: 1 box, 2 sphere
    float4 radiance; // rgb: emitted light, w: surface area
};

struct LightUniforms {
    PointLight lights[16];
    Emitter emitters[8];
    float4 counts;   // x: number of emitters
};

struct VertexIn {
    float3 position [[attribute(0)]];
    float3 normal [[attribute(1)]];
};

struct FullscreenOut {
    float4 position [[position]];
    float2 uv;
};

// One triangle that covers the screen; no vertex buffer needed.
vertex FullscreenOut FullscreenVS(uint vertexId [[vertex_id]])
{
    float2 p = float2((vertexId << 1) & 2, vertexId & 2);
    FullscreenOut out;
    out.position = float4(p * 2.0 - 1.0, 0.0, 1.0);
    out.uv = float2(p.x, 1.0 - p.y);
    return out;
}

static float3 SkyRadiance(float3 dir, float3 skyColor, float3 groundColor, float3 sunDir, float3 sunColor)
{
    float3 horizon = mix(skyColor, float3(1.0), 0.4);
    float3 color = dir.y >= 0.0
        ? mix(horizon, skyColor, pow(saturate(dir.y), 0.45))
        : mix(horizon, groundColor, saturate(-dir.y * 6.0));
    float sun = saturate(dot(dir, sunDir));
    color += sunColor * (pow(sun, 900.0) * 4.0 + pow(sun, 24.0) * 0.06);
    return color;
}

static float DistributionGGX(float NoH, float a)
{
    float a2 = a * a;
    float d = NoH * NoH * (a2 - 1.0) + 1.0;
    return a2 / (M_PI_F * d * d);
}

// Smith visibility with the Schlick approximation, already divided by 4 NoV NoL.
static float VisibilitySmith(float NoV, float NoL, float a)
{
    float k = a * 0.5;
    float gv = NoV * (1.0 - k) + k;
    float gl = NoL * (1.0 - k) + k;
    return 0.25 / max(gv * gl, 1e-4);
}

static float3 FresnelSchlick(float VoH, float3 f0)
{
    float f = pow(1.0 - VoH, 5.0);
    return f0 + (1.0 - f0) * f;
}

// Outgoing radiance for unit incoming radiance from direction L.
static float3 SurfaceBRDF(float3 N, float3 V, float3 L, float3 albedo, float roughness, float metallic)
{
    float NoL = saturate(dot(N, L));
    if (NoL <= 0.0) return float3(0.0);
    float3 H = normalize(V + L);
    float NoV = max(dot(N, V), 1e-3);
    float NoH = saturate(dot(N, H));
    float VoH = saturate(dot(V, H));
    float a = max(roughness * roughness, 0.02);

    float3 f0 = mix(float3(0.04), albedo, metallic);
    float3 specular = DistributionGGX(NoH, a) * VisibilitySmith(NoV, NoL, a) * FresnelSchlick(VoH, f0);
    float3 diffuse = albedo * (1.0 - metallic) / M_PI_F;
    return (diffuse + specular) * NoL;
}

// Fitted stand-in for the pre-integrated specular response (Karis, "Real Shading in Unreal
// Engine 4" course notes, mobile variant): how much of the light arriving around the
// reflection direction a surface sends to the eye.
static float3 EnvBRDFApprox(float3 f0, float roughness, float NoV)
{
    const float4 c0 = float4(-1.0, -0.0275, -0.572, 0.022);
    const float4 c1 = float4(1.0, 0.0425, 1.04, -0.04);
    float4 r = roughness * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28 * NoV)) * r.x + r.y;
    float2 ab = float2(-1.04, 1.04) * a004 + r.zw;
    return f0 * ab.x + ab.y;
}
