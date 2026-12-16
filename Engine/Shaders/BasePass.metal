// Base pass: writes surface properties into the GBuffer. No lighting happens here.
//   GBufferA: world normal (xyz), roughness (w)
//   GBufferB: base colour (rgb), metallic (a)
//   GBufferC: emitted light (rgb)

struct BaseVSOut {
    float4 position [[position]];
    float3 worldNormal;
};

struct GBufferOut {
    float4 a [[color(0)]];
    float4 b [[color(1)]];
    float4 c [[color(2)]];
};

vertex BaseVSOut BaseVS(VertexIn in [[stage_in]],
                        constant ViewUniforms& view [[buffer(1)]],
                        constant ObjectUniforms& object [[buffer(2)]])
{
    float4 worldPos = object.world * float4(in.position, 1.0);
    BaseVSOut out;
    out.position = view.viewProj * worldPos;
    // Correct for rotation and axis-aligned scale, which is all the engine produces so far.
    out.worldNormal = (object.world * float4(in.normal, 0.0)).xyz;
    return out;
}

fragment GBufferOut BaseFS(BaseVSOut in [[stage_in]], constant ObjectUniforms& object [[buffer(2)]])
{
    GBufferOut out;
    out.a = float4(normalize(in.worldNormal), object.material.x);
    out.b = float4(object.baseColor.rgb, object.material.y);
    out.c = float4(object.emissive.rgb, 1.0);
    return out;
}
