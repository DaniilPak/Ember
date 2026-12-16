// Shadow depth pass: the scene seen from the sun, depth only.

struct ShadowVSOut {
    float4 position [[position]];
};

vertex ShadowVSOut ShadowVS(VertexIn in [[stage_in]],
                            constant ViewUniforms& view [[buffer(1)]],
                            constant ObjectUniforms& object [[buffer(2)]])
{
    ShadowVSOut out;
    out.position = view.lightViewProj * (object.world * float4(in.position, 1.0));
    return out;
}
