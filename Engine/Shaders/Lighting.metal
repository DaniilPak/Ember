// Deferred lighting: one fullscreen pass that reads the GBuffer and writes lit HDR colour.

fragment float4 LightingFS(FullscreenOut in [[stage_in]],
                           constant ViewUniforms& view [[buffer(1)]],
                           constant LightUniforms& lights [[buffer(2)]],
                           texture2d<float> gbufferA [[texture(0)]],
                           texture2d<float> gbufferB [[texture(1)]],
                           depth2d<float> sceneDepth [[texture(2)]],
                           depth2d<float> shadowMap [[texture(3)]],
                           texture2d<float> gbufferC [[texture(4)]])
{
    constexpr sampler pointSampler(filter::nearest, address::clamp_to_edge);
    constexpr sampler shadowSampler(filter::linear, address::clamp_to_edge, compare_func::less_equal);

    float depth = sceneDepth.sample(pointSampler, in.uv);

    // Rebuild the world position of this pixel from its depth.
    float2 ndc = float2(in.uv.x * 2.0 - 1.0, 1.0 - in.uv.y * 2.0);
    float4 world4 = view.invViewProj * float4(ndc, depth, 1.0);
    float3 worldPos = world4.xyz / world4.w;
    float3 toCamera = view.cameraPos.xyz - worldPos;
    float viewDistance = length(toCamera);
    float3 V = toCamera / max(viewDistance, 1e-4);

    float3 sunDir = view.sunDirection.xyz;
    float3 sunColor = view.sunColor.rgb;
    float3 skyColor = view.skyColor.rgb;
    float3 groundColor = view.groundColor.rgb;

    if (depth >= 1.0) {
        return float4(SkyRadiance(-V, skyColor, groundColor, sunDir, sunColor), 1.0);
    }

    float4 a = gbufferA.sample(pointSampler, in.uv);
    float4 b = gbufferB.sample(pointSampler, in.uv);
    float3 N = normalize(a.xyz);
    float roughness = a.w;
    float3 albedo = pow(b.rgb, float3(2.2)); // base colours are authored in display space
    float metallic = b.a;

    // Sun shadow: 3x3 filtered lookups around the pixel's position in the shadow map.
    float shadow = 1.0;
    {
        float texel = view.params.y;
        float3 biased = worldPos + N * 0.04;
        float4 lightClip = view.lightViewProj * float4(biased, 1.0);
        float3 l = lightClip.xyz / lightClip.w;
        float2 uv = float2(l.x * 0.5 + 0.5, 0.5 - l.y * 0.5);
        if (uv.x > 0.0 && uv.x < 1.0 && uv.y > 0.0 && uv.y < 1.0 && l.z < 1.0) {
            float sum = 0.0;
            for (int y = -1; y <= 1; ++y) {
                for (int x = -1; x <= 1; ++x) {
                    sum += shadowMap.sample_compare(shadowSampler, uv + float2(x, y) * texel, l.z - 0.0008);
                }
            }
            shadow = sum / 9.0;
        }
    }

    float3 color = SurfaceBRDF(N, V, sunDir, albedo, roughness, metallic) * sunColor * shadow;

    int lightCount = int(view.params.x);
    for (int i = 0; i < lightCount; ++i) {
        float3 toLight = lights.lights[i].positionRadius.xyz - worldPos;
        float d = length(toLight);
        float radius = lights.lights[i].positionRadius.w;
        if (d >= radius) continue;
        float falloff = saturate(1.0 - pow(d / radius, 4.0));
        float attenuation = falloff * falloff / (d * d + 1.0);
        color += SurfaceBRDF(N, V, toLight / d, albedo, roughness, metallic) * lights.lights[i].color.rgb * attenuation;
    }

    // Ambient: sky above, ground bounce below, plus a rough sky reflection so metals aren't black.
    float3 f0 = mix(float3(0.04), albedo, metallic);
    float3 ambient = mix(groundColor, skyColor, N.y * 0.5 + 0.5) * albedo * (1.0 - metallic);
    float3 R = reflect(-V, N);
    float3 reflection = SkyRadiance(R, skyColor, groundColor, sunDir, float3(0.0));
    float fresnel = pow(1.0 - max(dot(N, V), 0.0), 5.0);
    float3 specularAmbient = reflection * (f0 + (max(float3(1.0 - roughness), f0) - f0) * fresnel) * (1.0 - roughness * 0.7);
    color += ambient * 0.5 + specularAmbient * 0.45;

    // Distance haze towards the horizon colour.
    float haze = 1.0 - exp(-viewDistance * 0.0022);
    float3 horizon = mix(skyColor, float3(1.0), 0.4);
    color = mix(color, horizon, haze);

    color += gbufferC.sample(pointSampler, in.uv).rgb;
    return float4(color, 1.0);
}
