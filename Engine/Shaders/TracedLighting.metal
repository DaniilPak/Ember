// Traced lighting: every pixel follows a few rays through the scene each frame and the
// results are averaged over time.
//
//   sun and point lights   one shadow ray each towards a random point on the light, which
//                          gives soft shadow edges
//   glowing surfaces       one shadow ray towards a random point on the surface
//   bounced light          one ray in a random direction off the surface; where it lands
//                          it reads the surface cache, which already holds that point's
//                          lighting with every bounce in it
//   reflections            one ray around the mirror direction, spread by roughness
//
// One ray per pixel is noisy, so each pixel blends its new result with what the same
// surface point had last frame (found by projecting it with last frame's camera).
//
// Ray tracing, lights and the surface cache lookups are in TraceCommon.metal.

// When a reflection ray lands on a point the camera could see last frame, the finished
// lighting of that point is already on screen at full sharpness, which the surface cache
// cannot match. Only the matte part
// is kept for this (`historyMatte`): highlights and reflections depend on where the camera
// is, so they would be wrong from any other direction. Returns false when the point was off
// screen or hidden.
static bool ScreenRadiance(constant ViewUniforms& view, texture2d<float> historyMatte, texture2d<float> historyInfo, float3 P, float3 N,
                           thread float3& radiance)
{
    constexpr sampler pointSampler(filter::nearest, address::clamp_to_edge);
    if (view.postParams.y < 0.5) return false;
    float3 toCamera = view.prevCameraPos.xyz - P;
    if (dot(toCamera, N) <= 0.0) return false;
    float4 clip = view.prevViewProj * float4(P, 1.0);
    if (clip.w <= 0.0) return false;
    float2 uv = float2(clip.x / clip.w * 0.5 + 0.5, 0.5 - clip.y / clip.w * 0.5);
    if (any(uv <= float2(0.0)) || any(uv >= float2(1.0))) return false;
    float expected = length(toCamera);
    float4 info = historyInfo.sample(pointSampler, uv);
    if (abs(info.x - expected) > 0.004 * expected + 0.01 || info.y < 3.0) return false;
    radiance = historyMatte.sample(pointSampler, uv).rgb;
    return true;
}

// What a reflection ray sees. `sharp` says the reflecting surface is smooth enough to show
// an image, so the sun's shadows on what the ray hits are traced afresh and stay crisp; a
// blurred reflection takes the (softer) cached lighting as it is.
static float3 ReflectionRadiance(TraceScene scene, constant ViewUniforms& view, constant LightUniforms& lights, texture2d<float> cacheLight,
                                 texture2d<float> cacheSoft, texture2d<float> historyMatte, texture2d<float> historyInfo, float3 ro, float3 rd,
                                 bool sharp, thread uint& seed)
{
    float3 radiance;
    Hit hit = TraceClosest(scene, ro, rd);
    if (hit.prim < 0) {
        radiance = SkyRadiance(rd, view.skyColor.rgb, view.groundColor.rgb, view.sunDirection.xyz, float3(0.0));
    } else {
        const device TracePrimitive& p = scene.prims[hit.prim];
        float3 P = ro + rd * hit.t;
        float3 N = hit.normal;
        float3 albedo = p.albedoRoughness.rgb;
        // Glowing shapes that surfaces aim at directly are seen only in sharp reflections;
        // blurred ones already have their light from that aiming.
        float3 glow = (sharp || p.shape.y < 0.5) ? p.emissiveMetallic.rgb : float3(0.0);
        float3 seen;
        if (p.emissiveMetallic.a > 0.5 && p.albedoRoughness.a < 0.3 && sharp) {
            // A mirror seen in a mirror: follow the ray once more.
            float3 rd2 = reflect(rd, N);
            float3 ro2 = P + N * 0.003;
            Hit hit2 = TraceClosest(scene, ro2, rd2);
            float3 beyond = hit2.prim < 0 ? SkyRadiance(rd2, view.skyColor.rgb, view.groundColor.rgb, view.sunDirection.xyz, float3(0.0))
                                          : SeenAtHit(scene, view, cacheLight, hit2, ro2 + rd2 * hit2.t, true);
            radiance = glow + albedo * beyond;
        } else if (p.shape.y < 0.5 && p.emissiveMetallic.a <= 0.5 && ScreenRadiance(view, historyMatte, historyInfo, P, N, seen)) {
            radiance = seen;
        } else if (sharp && p.emissiveMetallic.a <= 0.5) {
            float3 local = LocalPoint(p, P);
            radiance = glow + albedo * (SunLight(scene, view, P, N, seed) + CachedSoft(view, cacheLight, cacheSoft, hit.prim, local));
        } else {
            radiance = glow + albedo * CachedLight(view, cacheLight, hit.prim, LocalPoint(p, P));
        }
    }
    // One very bright sample would take a long time to average out; cap it.
    float brightest = max(max(radiance.r, radiance.g), radiance.b);
    if (brightest > view.postParams.w) radiance *= view.postParams.w / brightest;
    return radiance;
}

// ---- the pass ----

struct TracedOut {
    float4 color [[color(0)]]; // rgb: lit colour averaged over time
    float4 info [[color(1)]];  // x: distance from the camera, y: how many frames are in the average
    float4 matte [[color(2)]]; // rgb: the same average without highlights and reflections
    float4 slow [[color(3)]];  // rgb: the part of `color` that is averaged over the full history
};

fragment TracedOut TracedLightingFS(FullscreenOut in [[stage_in]],
                                    constant ViewUniforms& view [[buffer(1)]],
                                    constant LightUniforms& lights [[buffer(2)]],
                                    const device TracePrimitive* prims [[buffer(3)]],
                                    const device TraceNode* nodes [[buffer(4)]],
                                    texture2d<float> gbufferA [[texture(0)]],
                                    texture2d<float> gbufferB [[texture(1)]],
                                    texture2d<float> gbufferC [[texture(2)]],
                                    depth2d<float> sceneDepth [[texture(3)]],
                                    texture2d<float> historyColor [[texture(4)]],
                                    texture2d<float> historyInfo [[texture(5)]],
                                    texture2d<float> historyMatte [[texture(6)]],
                                    texture2d<float> historySlow [[texture(7)]],
                                    texture2d<float> cacheLight [[texture(8)]],
                                    texture2d<float> cacheSoft [[texture(9)]])
{
    constexpr sampler pointSampler(filter::nearest, address::clamp_to_edge);

    TraceScene scene;
    scene.prims = prims;
    scene.nodes = nodes;
    scene.count = int(view.traceParams.x);
    scene.nodeCount = int(view.cacheParams.w);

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
        out.matte = out.color;
        out.slow = out.color;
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

    // Find what this surface point had last frame, to blend with below. The point is looked up between
    // four pixels of the old image; each of the four counts only if last frame saw a
    // surface at about the same distance there, otherwise it showed something else.
    float frames = 0.0;
    float3 history = float3(0.0);
    float3 oldMatte = float3(0.0);
    float3 oldSlow = float3(0.0);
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
                    oldMatte += historyMatte.sample(pointSampler, uv).rgb * w;
                    oldSlow += historySlow.sample(pointSampler, uv).rgb * w;
                    frameSum += info.y * w;
                    weightSum += w;
                }
            }
            if (weightSum > 0.01) {
                history /= weightSum;
                oldMatte /= weightSum;
                oldSlow /= weightSum;
                frames = frameSum / weightSum;
            } else {
                history = float3(0.0);
                oldMatte = float3(0.0);
                oldSlow = float3(0.0);
            }
        }
    }
    uint2 pixel = uint2(in.position.xy);
    uint seed = Pcg(pixel.x + Pcg(pixel.y + Pcg(uint(view.traceParams.y))));

    // A pixel with little or no history (just came into view) would show raw noise, so it
    // traces extra rays until it has some.
    int samples = max(1, int(view.postParams.z)) * (frames < 2.0 ? int(view.traceParams.y) >> 16 : 1);
    int lightCount = int(view.params.x);
    int emitterCount = int(lights.counts.x);
    float3 lit = float3(0.0);
    float3 matteSum = float3(0.0);
    float3 quick = float3(0.0); // part of `lit` that reacts fast on shiny surfaces
    for (int s = 0; s < samples; ++s) {
        // Sun, with a shadow ray towards a random point on its disc.
        float3 L = SampleSunDirection(view, seed);
        if (dot(N, L) > 0.0 && !TraceAny(scene, origin, L, 1e5)) {
            float3 whole = SurfaceBRDF(N, V, L, albedo, roughness, metallic) * view.sunColor.rgb;
            float3 matteOnly = diffuseColor * view.sunColor.rgb * (dot(N, L) / M_PI_F);
            lit += whole;
            matteSum += matteOnly;
            quick += max(whole - matteOnly, float3(0.0)); // the highlight
        }

        // Point lights, each with a shadow ray towards a random point on its bulb.
        for (int i = 0; i < lightCount; ++i) {
            float3 toLight = lights.lights[i].positionRadius.xyz + RandUnitVector(seed) * kLightBulbRadius - worldPos;
            float d = length(toLight);
            float radius = lights.lights[i].positionRadius.w;
            if (d >= radius) continue;
            toLight /= d;
            if (dot(N, toLight) <= 0.0 || TraceAny(scene, origin, toLight, d - kLightBulbRadius * 2.0)) continue;
            float3 arriving = lights.lights[i].color.rgb * PointLightFalloff(d, radius);
            float3 whole = SurfaceBRDF(N, V, toLight, albedo, roughness, metallic) * arriving;
            float3 matteOnly = diffuseColor * arriving * (dot(N, toLight) / M_PI_F);
            lit += whole;
            matteSum += matteOnly;
            quick += max(whole - matteOnly, float3(0.0));
        }

        float3 arriving = float3(0.0); // what the bounced-light ray saw
        bool isMatte = max(max(diffuseColor.r, diffuseColor.g), diffuseColor.b) > 0.002;
        if (isMatte) {
            // Glowing shapes, each with a shadow ray towards a random point on it. Only the
            // matte response; their reflection comes from the reflection ray below.
            float3 glow = float3(0.0);
            for (int i = 0; i < emitterCount; ++i) glow += EmitterIrradiance(scene, lights, i, worldPos, N, origin, seed);
            float brightest = max(max(glow.r, glow.g), glow.b);
            if (brightest > view.postParams.w) glow *= view.postParams.w / brightest;

            // Bounced light: one ray, answered by the surface cache where it lands.
            float3 rd = RandCosineDirection(N, seed);
            Hit hit = TraceClosest(scene, origin, rd);
            arriving = hit.prim < 0 ? SkyRadiance(rd, view.skyColor.rgb, view.groundColor.rgb, view.sunDirection.xyz, float3(0.0))
                                    : SeenAtHit(scene, view, cacheLight, hit, origin + rd * hit.t, false);
            brightest = max(max(arriving.r, arriving.g), arriving.b);
            if (brightest > view.postParams.w) arriving *= view.postParams.w / brightest;

            float3 both = diffuseColor * (glow / M_PI_F + arriving);
            lit += both;
            matteSum += both;
        }

        if (isMatte && roughness > 0.6) {
            // A dull surface's reflection is so blurred that the bounced-light ray stands
            // in for it; no ray of its own.
            lit += envSpecular * arriving;
        } else {
            // Reflection. Surfaces that reflect little trace this ray only some of the
            // time and count it for more when they do.
            float strongest = max(max(envSpecular.r, envSpecular.g), envSpecular.b);
            float chance = clamp(strongest * 6.0, 0.25, 1.0);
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
                float3 seen = envSpecular * ReflectionRadiance(scene, view, lights, cacheLight, cacheSoft, historyMatte, historyInfo, origin, R,
                                                               roughness < 0.35, seed) / chance;
                lit += seen;
                quick += seen;
            }
        }
    }
    lit = lit / float(samples) + emissive;
    float3 matte = matteSum / float(samples) + emissive;
    quick /= float(samples);
    if (any(isnan(quick)) || any(isinf(quick))) quick = float3(0.0);
    float3 slow = max(lit - quick, float3(0.0));
    if (any(isnan(lit)) || any(isinf(lit))) lit = float3(0.0);
    if (any(isnan(matte)) || any(isinf(matte))) matte = float3(0.0);

    // Shiny surfaces show moving things as sharp images, so highlights and what the
    // reflection ray sees are averaged over only a few frames; otherwise a moving light
    // leaves a smear in every mirror. The matte part is noisier and keeps the full history.
    float longest = max(view.traceParams.z, 1.0);
    float quickLongest = mix(min(longest, 5.0), longest, saturate((roughness - 0.05) / 0.4));
    float quickFrames = min(frames + 1.0, quickLongest);
    frames = min(frames + 1.0, longest);
    float3 newSlow = mix(oldSlow, slow, 1.0 / frames);
    float3 newQuick = mix(max(history - oldSlow, float3(0.0)), quick, 1.0 / quickFrames);
    out.color = float4(newSlow + newQuick, 1.0);
    out.slow = float4(newSlow, 1.0);
    out.matte = float4(mix(oldMatte, matte, 1.0 / frames), 1.0);
    out.info = float4(viewDistance, frames, 0.0, 0.0);
    return out;
}
