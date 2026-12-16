// Traced lighting: every pixel follows a few rays through the scene each frame and the
// results are averaged over time.
//
//   sun and point lights   one shadow ray each towards a random point on the light, which
//                          gives soft shadow edges
//   glowing surfaces       one shadow ray towards a random point on the surface
//   bounced light          one ray in a random direction off the surface, followed for a
//                          few bounces; whatever it finds (lit walls, glowing surfaces,
//                          sky) lights this pixel
//   reflections            one ray around the mirror direction, spread by roughness
//
// One ray per pixel is noisy, so each pixel blends its new result with what the same
// surface point had last frame (found by projecting it with last frame's camera).
//
// The scene the rays see is the list of boxes and spheres the renderer uploads, tested
// exactly; there is no triangle data here.

struct TracePrimitive {
    float4 row0, row1, row2;  // world-to-local transform, one row each
    float4 bounds;            // xyz: centre, w: radius of a sphere enclosing the shape
    float4 albedoRoughness;   // rgb: linear base colour, a: roughness
    float4 emissiveMetallic;  // rgb: emitted light, a: metallic
    float4 shape;             // x: 1 box, 2 sphere (both of size 1 in local space)
                              // y: 1 when its glow is already counted by aiming at it (see Emitter)
    float4 unused;
};

struct TraceScene {
    const device TracePrimitive* prims;
    int count;
};

struct Hit {
    float t;
    float3 normal;
    int prim; // -1 when nothing was hit
};

// ---- random numbers ----

static uint Pcg(uint v)
{
    uint state = v * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

static float Rand(thread uint& seed)
{
    seed = Pcg(seed);
    return float(seed >> 8) * (1.0 / 16777216.0);
}

static float3 RandUnitVector(thread uint& seed)
{
    float z = 1.0 - 2.0 * Rand(seed);
    float a = 2.0 * M_PI_F * Rand(seed);
    float r = sqrt(max(0.0, 1.0 - z * z));
    return float3(r * cos(a), r * sin(a), z);
}

// Random direction over the hemisphere around n, denser towards n (cosine weighted).
static float3 RandCosineDirection(float3 n, thread uint& seed)
{
    float3 d = n + RandUnitVector(seed);
    float len = length(d);
    return len > 1e-4 ? d / len : n;
}

static void Basis(float3 n, thread float3& t, thread float3& b)
{
    float3 up = abs(n.y) < 0.99 ? float3(0, 1, 0) : float3(1, 0, 0);
    t = normalize(cross(up, n));
    b = cross(n, t);
}

// ---- ray against the scene ----

// Returns the distance along the ray to the primitive's surface, or a negative number.
// Only hits from outside count, so a ray that starts just inside a shape escapes it.
static float IntersectPrimitive(const device TracePrimitive& p, float3 ro, float3 rd, thread float3& localNormal)
{
    float3 lo = float3(dot(p.row0.xyz, ro) + p.row0.w, dot(p.row1.xyz, ro) + p.row1.w, dot(p.row2.xyz, ro) + p.row2.w);
    float3 ld = float3(dot(p.row0.xyz, rd), dot(p.row1.xyz, rd), dot(p.row2.xyz, rd));

    if (p.shape.x > 1.5) {
        float a = dot(ld, ld);
        float b = dot(lo, ld);
        float c = dot(lo, lo) - 0.25;
        float disc = b * b - a * c;
        if (disc < 0.0) return -1.0;
        float t = (-b - sqrt(disc)) / a;
        localNormal = lo + ld * t;
        return t;
    }

    ld = select(ld, float3(1e-9), abs(ld) < float3(1e-9));
    float3 inv = 1.0 / ld;
    float3 t0 = (-0.5 - lo) * inv;
    float3 t1 = (0.5 - lo) * inv;
    float3 tn = min(t0, t1);
    float3 tf = max(t0, t1);
    float tNear = max(max(tn.x, tn.y), tn.z);
    float tFar = min(min(tf.x, tf.y), tf.z);
    if (tNear > tFar) return -1.0;
    localNormal = tn.x >= tNear ? float3(-sign(ld.x), 0, 0) : (tn.y >= tNear ? float3(0, -sign(ld.y), 0) : float3(0, 0, -sign(ld.z)));
    return tNear;
}

// Cheap test against the enclosing sphere before the exact one.
static bool MayHit(float4 bounds, float3 ro, float3 rd, float tMax)
{
    float3 oc = bounds.xyz - ro;
    float along = dot(oc, rd);
    if (along < -bounds.w || along - bounds.w > tMax) return false;
    return dot(oc, oc) - along * along <= bounds.w * bounds.w;
}

static Hit TraceClosest(TraceScene scene, float3 ro, float3 rd)
{
    Hit hit;
    hit.t = 1e5;
    hit.prim = -1;
    float3 bestLocalNormal = float3(0, 1, 0);
    for (int i = 0; i < scene.count; ++i) {
        if (!MayHit(scene.prims[i].bounds, ro, rd, hit.t)) continue;
        float3 localNormal;
        float t = IntersectPrimitive(scene.prims[i], ro, rd, localNormal);
        if (t > 1e-4 && t < hit.t) {
            hit.t = t;
            hit.prim = i;
            bestLocalNormal = localNormal;
        }
    }
    if (hit.prim >= 0) {
        const device TracePrimitive& p = scene.prims[hit.prim];
        hit.normal = normalize(p.row0.xyz * bestLocalNormal.x + p.row1.xyz * bestLocalNormal.y + p.row2.xyz * bestLocalNormal.z);
    } else {
        hit.normal = float3(0, 1, 0);
    }
    return hit;
}

static bool TraceAny(TraceScene scene, float3 ro, float3 rd, float tMax)
{
    for (int i = 0; i < scene.count; ++i) {
        if (!MayHit(scene.prims[i].bounds, ro, rd, tMax)) continue;
        float3 localNormal;
        float t = IntersectPrimitive(scene.prims[i], ro, rd, localNormal);
        if (t > 1e-4 && t < tMax) return true;
    }
    return false;
}

// ---- lights ----

static float3 SampleSunDirection(constant ViewUniforms& view, thread uint& seed)
{
    float3 t, b;
    Basis(view.sunDirection.xyz, t, b);
    float r = sqrt(Rand(seed)) * view.sunDirection.w;
    float a = 2.0 * M_PI_F * Rand(seed);
    return normalize(view.sunDirection.xyz + (t * cos(a) + b * sin(a)) * r);
}

constant float kLightBulbRadius = 0.12; // point lights are treated as small glowing balls

static float PointLightFalloff(float d, float radius)
{
    float falloff = saturate(1.0 - pow(d / radius, 4.0));
    return falloff * falloff / (d * d + 1.0);
}

// Light reaching P from one glowing shape, before the surface's own colour is applied.
// Picks a random point on the shape and checks that nothing is in the way.
static float3 EmitterIrradiance(TraceScene scene, constant LightUniforms& lights, int index, float3 P, float3 N, float3 origin, thread uint& seed)
{
    Emitter e = lights.emitters[index];
    float3 point, normal;
    if (e.centre.w > 1.5) {
        normal = RandUnitVector(seed);
        point = e.centre.xyz + normal * (0.5 * length(e.axisX.xyz));
    } else {
        float lx = length(e.axisX.xyz), ly = length(e.axisY.xyz), lz = length(e.axisZ.xyz);
        float3 areas = float3(ly * lz, lx * lz, lx * ly);
        float pick = Rand(seed) * (areas.x + areas.y + areas.z);
        float side = Rand(seed) < 0.5 ? -0.5 : 0.5;
        float u = Rand(seed) - 0.5, v = Rand(seed) - 0.5;
        if (pick < areas.x) {
            point = e.centre.xyz + e.axisX.xyz * side + e.axisY.xyz * u + e.axisZ.xyz * v;
            normal = e.axisX.xyz * (sign(side) / lx);
        } else if (pick < areas.x + areas.y) {
            point = e.centre.xyz + e.axisY.xyz * side + e.axisX.xyz * u + e.axisZ.xyz * v;
            normal = e.axisY.xyz * (sign(side) / ly);
        } else {
            point = e.centre.xyz + e.axisZ.xyz * side + e.axisX.xyz * u + e.axisY.xyz * v;
            normal = e.axisZ.xyz * (sign(side) / lz);
        }
    }
    float3 toLight = point - P;
    float d2 = dot(toLight, toLight);
    float d = sqrt(d2);
    toLight /= d;
    float NoL = dot(N, toLight);
    float facing = -dot(normal, toLight);
    if (NoL <= 0.0 || facing <= 0.0) return float3(0.0);
    if (TraceAny(scene, origin, toLight, d - 0.03)) return float3(0.0);
    return e.radiance.rgb * (NoL * facing * e.radiance.w / max(d2, 0.05));
}

// Light arriving straight from the sun, from one randomly chosen point light and from one
// randomly chosen glowing shape, bounced off a matte surface. Used for surfaces that rays
// hit, not for the pixel itself.
static float3 MatteDirect(TraceScene scene, constant ViewUniforms& view, constant LightUniforms& lights, float3 P, float3 N, float3 albedo,
                          thread uint& seed)
{
    float3 sum = float3(0.0);
    float3 origin = P + N * 0.003;

    float3 L = SampleSunDirection(view, seed);
    float NoL = dot(N, L);
    if (NoL > 0.0 && !TraceAny(scene, origin, L, 1e5)) sum += view.sunColor.rgb * NoL;

    int lightCount = int(view.params.x);
    if (lightCount > 0) {
        int i = min(int(Rand(seed) * float(lightCount)), lightCount - 1);
        float3 toLight = lights.lights[i].positionRadius.xyz + RandUnitVector(seed) * kLightBulbRadius - P;
        float d = length(toLight);
        float radius = lights.lights[i].positionRadius.w;
        toLight /= d;
        float NoP = dot(N, toLight);
        if (d < radius && NoP > 0.0 && !TraceAny(scene, origin, toLight, d - kLightBulbRadius * 2.0)) {
            sum += lights.lights[i].color.rgb * (PointLightFalloff(d, radius) * NoP * float(lightCount));
        }
    }

    int emitterCount = int(lights.counts.x);
    if (emitterCount > 0) {
        int i = min(int(Rand(seed) * float(emitterCount)), emitterCount - 1);
        sum += EmitterIrradiance(scene, lights, i, P, N, origin, seed) * float(emitterCount);
    }
    return sum * albedo / M_PI_F;
}

// Light arriving along a ray: follows it from surface to surface, collecting what each
// surface emits and what the lights put on it. `mirrorPath` says the ray left a surface as
// a reflection; only such rays see the glow of shapes that are otherwise aimed at directly,
// so that glow is never counted twice.
static float3 PathRadiance(TraceScene scene, constant ViewUniforms& view, constant LightUniforms& lights, float3 ro, float3 rd, bool mirrorPath,
                           thread uint& seed)
{
    float3 radiance = float3(0.0);
    float3 throughput = float3(1.0);
    int bounces = int(view.traceParams.w);

    for (int bounce = 0; bounce < bounces; ++bounce) {
        Hit hit = TraceClosest(scene, ro, rd);
        if (hit.prim < 0) {
            radiance += throughput * SkyRadiance(rd, view.skyColor.rgb, view.groundColor.rgb, view.sunDirection.xyz, float3(0.0));
            break;
        }
        const device TracePrimitive& p = scene.prims[hit.prim];
        float3 P = ro + rd * hit.t;
        float3 N = hit.normal;
        float3 albedo = p.albedoRoughness.rgb;
        float roughness = p.albedoRoughness.a;

        if (mirrorPath || p.shape.y < 0.5) radiance += throughput * p.emissiveMetallic.rgb;
        if (p.emissiveMetallic.a > 0.5) {
            // Metal: no matte response, the ray carries on as a (blurred) mirror bounce.
            rd = normalize(reflect(rd, N) + RandUnitVector(seed) * (roughness * roughness));
            if (dot(rd, N) <= 0.0) rd = reflect(rd, N);
            if (roughness > 0.3) mirrorPath = false; // too blurred to show a small glowing shape
        } else {
            radiance += throughput * MatteDirect(scene, view, lights, P, N, albedo, seed);
            rd = RandCosineDirection(N, seed);
            mirrorPath = false;
        }
        throughput *= albedo;
        ro = P + N * 0.003;
    }

    // One very bright sample would take a long time to average out; cap it.
    float brightest = max(max(radiance.r, radiance.g), radiance.b);
    float cap = view.postParams.w;
    if (brightest > cap) radiance *= cap / brightest;
    return radiance;
}

// ---- the pass ----

struct TracedOut {
    float4 color [[color(0)]]; // rgb: lit colour averaged over time
    float4 info [[color(1)]];  // x: distance from the camera, y: how many frames are in the average
};

fragment TracedOut TracedLightingFS(FullscreenOut in [[stage_in]],
                                    constant ViewUniforms& view [[buffer(1)]],
                                    constant LightUniforms& lights [[buffer(2)]],
                                    const device TracePrimitive* prims [[buffer(3)]],
                                    texture2d<float> gbufferA [[texture(0)]],
                                    texture2d<float> gbufferB [[texture(1)]],
                                    texture2d<float> gbufferC [[texture(2)]],
                                    depth2d<float> sceneDepth [[texture(3)]],
                                    texture2d<float> historyColor [[texture(4)]],
                                    texture2d<float> historyInfo [[texture(5)]])
{
    constexpr sampler pointSampler(filter::nearest, address::clamp_to_edge);

    TraceScene scene;
    scene.prims = prims;
    scene.count = int(view.traceParams.x);

    float depth = sceneDepth.sample(pointSampler, in.uv);
    float2 ndc = float2(in.uv.x * 2.0 - 1.0, 1.0 - in.uv.y * 2.0);
    float4 world4 = view.invViewProj * float4(ndc, min(depth, 0.9999999), 1.0);
    float3 worldPos = world4.xyz / world4.w;
    float3 toCamera = view.cameraPos.xyz - worldPos;
    float viewDistance = length(toCamera);
    float3 V = toCamera / max(viewDistance, 1e-4);

    TracedOut out;
    if (depth >= 1.0) {
        out.color = float4(SkyRadiance(-V, view.skyColor.rgb, view.groundColor.rgb, view.sunDirection.xyz, view.sunColor.rgb), 1.0);
        out.info = float4(60000.0, 1.0, 0.0, 0.0);
        return out;
    }

    float4 a = gbufferA.sample(pointSampler, in.uv);
    float4 b = gbufferB.sample(pointSampler, in.uv);
    float3 N = normalize(a.xyz);
    float roughness = a.w;
    float3 albedo = pow(b.rgb, float3(2.2)); // base colours are authored in display space
    float metallic = b.a;
    float3 emissive = gbufferC.sample(pointSampler, in.uv).rgb;

    float NoV = max(dot(N, V), 1e-3);
    float3 f0 = mix(float3(0.04), albedo, metallic);
    float3 diffuseColor = albedo * (1.0 - metallic);
    float3 envSpecular = EnvBRDFApprox(f0, roughness, NoV);
    float3 origin = worldPos + N * (0.004 + viewDistance * 0.0006);

    uint2 pixel = uint2(in.position.xy);
    uint seed = Pcg(pixel.x + Pcg(pixel.y + Pcg(uint(view.traceParams.y))));

    int samples = max(1, int(view.postParams.z));
    int lightCount = int(view.params.x);
    int emitterCount = int(lights.counts.x);
    float3 lit = float3(0.0);
    for (int s = 0; s < samples; ++s) {
        // Sun, with a shadow ray towards a random point on its disc.
        float3 L = SampleSunDirection(view, seed);
        if (dot(N, L) > 0.0 && !TraceAny(scene, origin, L, 1e5)) {
            lit += SurfaceBRDF(N, V, L, albedo, roughness, metallic) * view.sunColor.rgb;
        }

        // Point lights, each with a shadow ray towards a random point on its bulb.
        for (int i = 0; i < lightCount; ++i) {
            float3 toLight = lights.lights[i].positionRadius.xyz + RandUnitVector(seed) * kLightBulbRadius - worldPos;
            float d = length(toLight);
            float radius = lights.lights[i].positionRadius.w;
            if (d >= radius) continue;
            toLight /= d;
            if (dot(N, toLight) <= 0.0 || TraceAny(scene, origin, toLight, d - kLightBulbRadius * 2.0)) continue;
            lit += SurfaceBRDF(N, V, toLight, albedo, roughness, metallic) * lights.lights[i].color.rgb * PointLightFalloff(d, radius);
        }

        if (max(max(diffuseColor.r, diffuseColor.g), diffuseColor.b) > 0.002) {
            // Glowing shapes, each with a shadow ray towards a random point on it. Only the
            // matte response; their reflection comes from the reflection ray below.
            float3 glow = float3(0.0);
            for (int i = 0; i < emitterCount; ++i) glow += EmitterIrradiance(scene, lights, i, worldPos, N, origin, seed);
            float brightest = max(max(glow.r, glow.g), glow.b);
            if (brightest > view.postParams.w) glow *= view.postParams.w / brightest;
            lit += diffuseColor * glow / M_PI_F;

            // Bounced light.
            lit += diffuseColor * PathRadiance(scene, view, lights, origin, RandCosineDirection(N, seed), false, seed);
        }

        // Reflection. Dull surfaces reflect little, so they trace this ray only some of
        // the time and count it for more when they do.
        float strongest = max(max(envSpecular.r, envSpecular.g), envSpecular.b);
        float chance = clamp(strongest * 6.0, 0.2, 1.0);
        if (Rand(seed) < chance) {
            float alpha = max(roughness * roughness, 0.001);
            float u = Rand(seed);
            float cosTheta = sqrt((1.0 - u) / (1.0 + (alpha * alpha - 1.0) * u));
            float sinTheta = sqrt(max(0.0, 1.0 - cosTheta * cosTheta));
            float phi = 2.0 * M_PI_F * Rand(seed);
            float3 t, bt;
            Basis(N, t, bt);
            float3 H = normalize(t * (sinTheta * cos(phi)) + bt * (sinTheta * sin(phi)) + N * cosTheta);
            float3 R = reflect(-V, H);
            if (dot(R, N) <= 0.0) R = reflect(R, N); // fold directions that point into the surface back out
            lit += envSpecular * PathRadiance(scene, view, lights, origin, R, roughness < 0.5, seed) / chance;
        }
    }
    lit = lit / float(samples) + emissive;
    if (any(isnan(lit)) || any(isinf(lit))) lit = float3(0.0);

    // Blend with what this surface point had last frame. The point is looked up between
    // four pixels of the old image; each of the four counts only if last frame saw a
    // surface at about the same distance there, otherwise it showed something else.
    float frames = 0.0;
    float3 history = float3(0.0);
    if (view.postParams.y > 0.5) {
        float4 cur = view.viewProj * float4(worldPos, 1.0);
        float4 prev = view.prevViewProj * float4(worldPos, 1.0);
        float2 motion = (prev.xy / prev.w - cur.xy / cur.w) * float2(0.5, -0.5);
        float2 historyUV = in.uv + motion;
        if (prev.w > 0.0 && all(historyUV > float2(0.0)) && all(historyUV < float2(1.0))) {
            float expected = length(view.prevCameraPos.xyz - worldPos);
            float slack = 0.02 * expected + 0.01;
            float2 texelPos = historyUV * view.viewportSize.xy - 0.5;
            float2 base = floor(texelPos);
            float2 f = texelPos - base;
            float weightSum = 0.0;
            float frameSum = 0.0;
            for (int y = 0; y <= 1; ++y) {
                for (int x = 0; x <= 1; ++x) {
                    float2 uv = (base + float2(x, y) + 0.5) * view.viewportSize.zw;
                    float4 info = historyInfo.sample(pointSampler, uv);
                    float w = (x == 0 ? 1.0 - f.x : f.x) * (y == 0 ? 1.0 - f.y : f.y);
                    if (abs(info.x - expected) > slack || w <= 0.0) continue;
                    history += historyColor.sample(pointSampler, uv).rgb * w;
                    frameSum += info.y * w;
                    weightSum += w;
                }
            }
            if (weightSum > 0.01) {
                history /= weightSum;
                frames = frameSum / weightSum;
            } else {
                history = float3(0.0);
            }
        }
    }
    frames = min(frames + 1.0, max(view.traceParams.z, 1.0));
    out.color = float4(mix(history, lit, 1.0 / frames), 1.0);
    out.info = float4(viewDistance, frames, 0.0, 0.0);
    return out;
}
