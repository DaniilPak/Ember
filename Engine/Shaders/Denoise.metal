// Cleans up the grain left in traced lighting. Each pixel is averaged with nearby pixels
// that lie on the same surface: same facing, same distance, similar roughness and not
// wildly different brightness. Run a few times with a growing step, so a wide area is
// covered with few samples per pass.

struct DenoiseUniforms {
    float4 params; // x: step between samples in pixels, y: how much brightness difference is tolerated,
                   // z: 1 on the first pass, which also removes lone bright specks
};

fragment float4 DenoiseFS(FullscreenOut in [[stage_in]],
                          constant ViewUniforms& view [[buffer(1)]],
                          constant DenoiseUniforms& denoise [[buffer(2)]],
                          texture2d<float> color [[texture(0)]],
                          texture2d<float> gbufferA [[texture(1)]],
                          texture2d<float> info [[texture(2)]])
{
    constexpr sampler pointSampler(filter::nearest, address::clamp_to_edge);
    const float3 kLuma = float3(0.2126, 0.7152, 0.0722);
    const float tapWeight[5] = {1.0, 4.0, 6.0, 4.0, 1.0};

    float3 c0 = color.sample(pointSampler, in.uv).rgb;
    float4 a0 = gbufferA.sample(pointSampler, in.uv);
    float d0 = info.sample(pointSampler, in.uv).x;
    if (d0 > 50000.0) return float4(c0, 1.0); // sky has nothing to clean

    float3 n0 = normalize(a0.xyz);
    float l0 = dot(c0, kLuma);

    // A pixel far brighter than everything around it is one unlucky ray, not a feature.
    if (denoise.params.z > 0.5) {
        float brightestNear = 0.0;
        for (int y = -1; y <= 1; ++y) {
            for (int x = -1; x <= 1; ++x) {
                if (x == 0 && y == 0) continue;
                brightestNear = max(brightestNear, dot(color.sample(pointSampler, in.uv + float2(x, y) * view.viewportSize.zw).rgb, kLuma));
            }
        }
        float limit = brightestNear * 1.25 + 0.02;
        if (l0 > limit) {
            c0 *= limit / l0;
            l0 = limit;
        }
    }

    // Shiny surfaces show sharp reflections, so they accept much smaller differences.
    float tolerance = denoise.params.y * mix(0.06, 1.0, saturate((a0.w - 0.05) / 0.3));
    float stride = denoise.params.x;

    float3 sum = float3(0.0);
    float weightSum = 0.0;
    for (int y = -2; y <= 2; ++y) {
        for (int x = -2; x <= 2; ++x) {
            float2 uv = in.uv + float2(x, y) * stride * view.viewportSize.zw;
            if (any(uv < float2(0.0)) || any(uv > float2(1.0))) continue;
            float4 a = gbufferA.sample(pointSampler, uv);
            float d = info.sample(pointSampler, uv).x;
            float3 c = color.sample(pointSampler, uv).rgb;

            float w = tapWeight[x + 2] * tapWeight[y + 2];
            w *= pow(saturate(dot(n0, normalize(a.xyz))), 48.0);
            w *= exp(-abs(d - d0) / (0.03 * d0 * stride + 0.02));
            w *= abs(a.w - a0.w) < 0.1 ? 1.0 : 0.0;
            float l = dot(c, kLuma);
            float lumaDiff = (l - l0) / (tolerance * min(l, l0) + 0.04);
            w *= exp(-lumaDiff * lumaDiff);
            sum += c * w;
            weightSum += w;
        }
    }
    return float4(weightSum > 0.0 ? sum / weightSum : c0, 1.0);
}
