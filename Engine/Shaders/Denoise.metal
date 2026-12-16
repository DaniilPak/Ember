// Cleans up the grain left in traced lighting. Each pixel is averaged with nearby pixels
// that lie on the same surface: same facing, distance and colour, similar roughness and not
// wildly different brightness. Run a few times with a step that doubles each time, so a
// wide area is covered with nine samples per pass.

struct DenoiseUniforms {
    float4 params; // x: step between samples in pixels, y: how much brightness difference is tolerated,
                   // z: 1 on the first pass, which also removes lone bright specks
};

fragment float4 DenoiseFS(FullscreenOut in [[stage_in]],
                          constant ViewUniforms& view [[buffer(1)]],
                          constant DenoiseUniforms& denoise [[buffer(2)]],
                          texture2d<float> color [[texture(0)]],
                          texture2d<float> gbufferA [[texture(1)]],
                          texture2d<float> info [[texture(2)]],
                          texture2d<float> gbufferB [[texture(3)]])
{
    constexpr sampler pointSampler(filter::nearest, address::clamp_to_edge);
    const float3 kLuma = float3(0.2126, 0.7152, 0.0722);
    const float tapWeight[3] = {1.0, 2.0, 1.0};

    float3 c0 = color.sample(pointSampler, in.uv).rgb;
    float4 a0 = gbufferA.sample(pointSampler, in.uv);
    float4 info0 = info.sample(pointSampler, in.uv);
    float d0 = info0.x;
    // 0 for a pixel that has just appeared, 1 once it has a settled average behind it.
    float settled = saturate(info0.y / 16.0);
    if (d0 > 50000.0) return float4(c0, 1.0); // sky has nothing to clean

    float3 n0 = normalize(a0.xyz);
    float3 base0 = gbufferB.sample(pointSampler, in.uv).rgb;
    float l0 = dot(c0, kLuma);

    // A pixel far brighter than everything around it is one unlucky ray, not a feature.
    if (denoise.params.z > 0.5) {
        float brightestNear = 0.0;
        float averageNear = 0.0;
        float counted = 0.0;
        for (int y = -1; y <= 1; ++y) {
            for (int x = -1; x <= 1; ++x) {
                float2 uv = in.uv + float2(x, y) * view.viewportSize.zw;
                if ((x == 0 && y == 0) || any(uv < float2(0.0)) || any(uv > float2(1.0))) continue;
                float l = dot(color.sample(pointSampler, uv).rgb, kLuma);
                brightestNear = max(brightestNear, l);
                averageNear += l;
                counted += 1.0;
            }
        }
        averageNear /= max(counted, 1.0);
        // Fresh pixels are held closer to their surroundings than settled ones.
        float limit = min(brightestNear * 1.25, averageNear * mix(2.0, 8.0, settled)) + 0.02;
        if (l0 > limit) {
            c0 *= limit / l0;
            l0 = limit;
        }
    }

    // Shiny surfaces show sharp reflections, so they accept much smaller differences.
    float tolerance = denoise.params.y * mix(0.06, 1.0, saturate((a0.w - 0.05) / 0.3));
    // A fresh pixel's own brightness is mostly noise, so it is not allowed to veto its neighbours.
    tolerance = mix(max(tolerance, 6.0), tolerance, settled);
    float stride = denoise.params.x;

    float3 sum = float3(0.0);
    float weightSum = 0.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            float2 uv = in.uv + float2(x, y) * stride * view.viewportSize.zw;
            if (any(uv < float2(0.0)) || any(uv > float2(1.0))) continue;
            float4 a = gbufferA.sample(pointSampler, uv);
            float d = info.sample(pointSampler, uv).x;
            float3 c = color.sample(pointSampler, uv).rgb;

            float w = tapWeight[x + 1] * tapWeight[y + 1];
            w *= pow(saturate(dot(n0, normalize(a.xyz))), 48.0);
            w *= exp(-abs(d - d0) / (0.03 * d0 * stride + 0.02));
            w *= abs(a.w - a0.w) < 0.1 ? 1.0 : 0.0;
            float3 baseDiff = gbufferB.sample(pointSampler, uv).rgb - base0;
            w *= exp(-dot(baseDiff, baseDiff) * 60.0); // differently coloured surfaces don't mix
            float l = dot(c, kLuma);
            float lumaDiff = (l - l0) / (tolerance * min(l, l0) + 0.04);
            w *= exp(-lumaDiff * lumaDiff);
            sum += c * w;
            weightSum += w;
        }
    }
    return float4(weightSum > 0.0 ? sum / weightSum : c0, 1.0);
}
