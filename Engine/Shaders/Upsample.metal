// Lighting may be traced at a lower resolution than the screen. This pass brings it up to
// full size: each screen pixel takes the nearby low-resolution results that lie on its own
// surface (same distance, facing and colour), so object edges stay as sharp as the
// full-resolution geometry.

fragment float4 UpsampleFS(FullscreenOut in [[stage_in]],
                           constant ViewUniforms& view [[buffer(1)]],
                           texture2d<float> lit [[texture(0)]],
                           texture2d<float> info [[texture(1)]],
                           texture2d<float> gbufferA [[texture(2)]],
                           texture2d<float> gbufferB [[texture(3)]],
                           depth2d<float> sceneDepth [[texture(4)]])
{
    constexpr sampler pointSampler(filter::nearest, address::clamp_to_edge);

    float depth = sceneDepth.sample(pointSampler, in.uv);
    bool sky = depth >= 1.0;

    float distance0 = 60000.0;
    float3 n0 = float3(0.0, 1.0, 0.0);
    float3 base0 = float3(0.0);
    if (!sky) {
        float2 ndc = float2(in.uv.x * 2.0 - 1.0, 1.0 - in.uv.y * 2.0);
        float4 world4 = view.invViewProj * float4(ndc, depth, 1.0);
        distance0 = length(view.cameraPos.xyz - world4.xyz / world4.w);
        n0 = normalize(gbufferA.sample(pointSampler, in.uv).xyz);
        base0 = gbufferB.sample(pointSampler, in.uv).rgb;
    }

    // The 3x3 low-resolution results around this pixel. Near a crease or an edge the
    // closest ones may all belong to the neighbouring surface, so two are not enough.
    float2 texelPos = in.uv * view.viewportSize.xy - 0.5;
    float2 nearest = floor(texelPos + 0.5);

    float3 sum = float3(0.0);
    float weightSum = 0.0;
    float3 closest = float3(0.0);
    float closestError = 1e9;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            float2 tap = nearest + float2(x, y);
            float2 uv = (tap + 0.5) * view.viewportSize.zw;
            float3 c = lit.sample(pointSampler, uv).rgb;
            float d = info.sample(pointSampler, uv).x;
            float2 offset = tap - texelPos;
            float w = exp(-dot(offset, offset) * 2.0);

            float error;
            if (sky || d > 50000.0) {
                error = (sky && d > 50000.0) ? 0.0 : 1e6;
                w *= error == 0.0 ? 1.0 : 0.0;
            } else {
                error = abs(d - distance0) / (0.02 * distance0 + 0.02);
                float3 n = normalize(gbufferA.sample(pointSampler, uv).xyz);
                float3 baseDiff = gbufferB.sample(pointSampler, uv).rgb - base0;
                w *= exp(-error) * pow(saturate(dot(n, n0)), 16.0) * exp(-dot(baseDiff, baseDiff) * 60.0);
            }
            sum += c * w;
            weightSum += w;
            if (error < closestError) {
                closestError = error;
                closest = c;
            }
        }
    }
    return float4(weightSum > 1e-4 ? sum / weightSum : closest, 1.0);
}
