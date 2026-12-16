// Final pass: HDR scene colour plus bloom to the display.

static float3 TonemapFilmic(float3 x)
{
    return saturate((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14));
}

fragment float4 TonemapFS(FullscreenOut in [[stage_in]],
                          constant ViewUniforms& view [[buffer(1)]],
                          texture2d<float> source [[texture(0)]],
                          texture2d<float> bloom [[texture(1)]])
{
    constexpr sampler linearSampler(filter::linear, address::clamp_to_edge);
    float3 hdr = source.sample(linearSampler, in.uv).rgb;
    hdr = mix(hdr, bloom.sample(linearSampler, in.uv).rgb, view.postParams.x);

    float3 color = TonemapFilmic(hdr * view.params.z);
    color = pow(color, float3(1.0 / 2.2));

    // A little noise hides banding in smooth gradients on an 8-bit target.
    float noise = fract(52.9829189 * fract(dot(in.position.xy, float2(0.06711056, 0.00583715))));
    return float4(color + (noise - 0.5) / 255.0, 1.0);
}

// Raw view of one GBuffer target.
fragment float4 VisualizeFS(FullscreenOut in [[stage_in]],
                            constant ViewUniforms& view [[buffer(1)]],
                            texture2d<float> source [[texture(0)]])
{
    constexpr sampler pointSampler(filter::nearest, address::clamp_to_edge);
    float4 texel = source.sample(pointSampler, in.uv);
    if (int(view.params.w) == 1) return float4(texel.xyz * 0.5 + 0.5, 1.0); // world normals
    return float4(texel.rgb, 1.0);                                          // base colour
}

// Edge smoothing on the finished image: where neighbouring pixels differ sharply, blend
// along the direction of the edge. (The idea behind FXAA.)
fragment float4 SmoothEdgesFS(FullscreenOut in [[stage_in]],
                              constant ViewUniforms& view [[buffer(1)]],
                              texture2d<float> source [[texture(0)]])
{
    constexpr sampler linearSampler(filter::linear, address::clamp_to_edge);
    const float3 kLuma = float3(0.299, 0.587, 0.114);
    float2 texel = 1.0 / float2(source.get_width(), source.get_height());

    float3 middle = source.sample(linearSampler, in.uv).rgb;
    float lumaNW = dot(source.sample(linearSampler, in.uv + float2(-0.5, -0.5) * texel).rgb, kLuma);
    float lumaNE = dot(source.sample(linearSampler, in.uv + float2(0.5, -0.5) * texel).rgb, kLuma);
    float lumaSW = dot(source.sample(linearSampler, in.uv + float2(-0.5, 0.5) * texel).rgb, kLuma);
    float lumaSE = dot(source.sample(linearSampler, in.uv + float2(0.5, 0.5) * texel).rgb, kLuma);
    float lumaM = dot(middle, kLuma);
    float lumaMin = min(lumaM, min(min(lumaNW, lumaNE), min(lumaSW, lumaSE)));
    float lumaMax = max(lumaM, max(max(lumaNW, lumaNE), max(lumaSW, lumaSE)));
    if (lumaMax - lumaMin < max(0.03, lumaMax * 0.1)) return float4(middle, 1.0);

    // The edge runs at right angles to the direction in which brightness changes.
    float2 dir = float2(-((lumaNW + lumaNE) - (lumaSW + lumaSE)), (lumaNW + lumaSW) - (lumaNE + lumaSE));
    float reduce = max((lumaNW + lumaNE + lumaSW + lumaSE) * 0.03125, 1.0 / 128.0);
    float scale = 1.0 / (min(abs(dir.x), abs(dir.y)) + reduce);
    dir = clamp(dir * scale, float2(-8.0), float2(8.0)) * texel;

    float3 narrow = 0.5 * (source.sample(linearSampler, in.uv + dir * (1.0 / 3.0 - 0.5)).rgb + source.sample(linearSampler, in.uv + dir * (2.0 / 3.0 - 0.5)).rgb);
    float3 wide = narrow * 0.5 + 0.25 * (source.sample(linearSampler, in.uv - dir * 0.5).rgb + source.sample(linearSampler, in.uv + dir * 0.5).rgb);
    float lumaWide = dot(wide, kLuma);
    return float4((lumaWide < lumaMin || lumaWide > lumaMax) ? narrow : wide, 1.0);
}
