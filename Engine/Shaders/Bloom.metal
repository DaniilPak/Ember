// Bloom: the lit image is shrunk step by step, then grown back while each step is blended
// with the one below it. Bright pixels end up spread over a wide, soft area.

struct BloomUniforms {
    float4 params; // x: 1 on the first shrink step, y: blend towards the wider level
};

fragment float4 BloomDownFS(FullscreenOut in [[stage_in]],
                            constant BloomUniforms& bloom [[buffer(2)]],
                            texture2d<float> source [[texture(0)]])
{
    constexpr sampler linearSampler(filter::linear, address::clamp_to_edge);
    float2 texel = 1.0 / float2(source.get_width(), source.get_height());

    float3 sum = float3(0.0);
    float weightSum = 0.0;
    const float2 offsets[4] = {float2(-1, -1), float2(1, -1), float2(-1, 1), float2(1, 1)};
    for (int i = 0; i < 4; ++i) {
        float3 c = source.sample(linearSampler, in.uv + offsets[i] * texel).rgb;
        // On the first step, very bright samples count for less, so one hot pixel does not
        // turn into a flickering blob.
        float w = bloom.params.x > 0.5 ? 1.0 / (1.0 + dot(c, float3(0.2126, 0.7152, 0.0722))) : 1.0;
        sum += c * w;
        weightSum += w;
    }
    return float4(sum / weightSum, 1.0);
}

fragment float4 BloomUpFS(FullscreenOut in [[stage_in]],
                          constant BloomUniforms& bloom [[buffer(2)]],
                          texture2d<float> wider [[texture(0)]],
                          texture2d<float> same [[texture(1)]])
{
    constexpr sampler linearSampler(filter::linear, address::clamp_to_edge);
    float2 texel = 1.0 / float2(wider.get_width(), wider.get_height());

    float3 blur = wider.sample(linearSampler, in.uv).rgb * 4.0;
    blur += wider.sample(linearSampler, in.uv + float2(texel.x, 0)).rgb * 2.0;
    blur += wider.sample(linearSampler, in.uv - float2(texel.x, 0)).rgb * 2.0;
    blur += wider.sample(linearSampler, in.uv + float2(0, texel.y)).rgb * 2.0;
    blur += wider.sample(linearSampler, in.uv - float2(0, texel.y)).rgb * 2.0;
    blur += wider.sample(linearSampler, in.uv + texel).rgb;
    blur += wider.sample(linearSampler, in.uv - texel).rgb;
    blur += wider.sample(linearSampler, in.uv + float2(texel.x, -texel.y)).rgb;
    blur += wider.sample(linearSampler, in.uv + float2(-texel.x, texel.y)).rgb;
    blur /= 16.0;

    float3 sharp = same.sample(linearSampler, in.uv).rgb;
    return float4(mix(sharp, blur, bloom.params.y), 1.0);
}
