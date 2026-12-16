// Keeps the surface cache up to date (see TraceCommon.metal for its layout).
//
// Each frame a share of the atlas texels is refreshed: the texel finds its point on its
// shape, aims at the lights, and sends one ray off in a random direction. Where that ray
// lands it reads the cache again, so light that has bounced any number of times builds up
// over a few frames at the cost of a single ray. Results are blended with what the texel
// held before, and the bounced part is also shared between neighbouring texels of the same
// side: a few rays per texel are far too few on their own (most miss the small bright
// areas that matter), but neighbours see nearly the same surroundings.

struct CacheOut {
    float4 light [[color(0)]];   // rgb: all light arriving, divided by pi; a: 1, or 0 for a texel inside another shape
    float4 soft [[color(1)]];    // rgb: the same without direct sunlight; a: how many updates are in the average
    float4 bounced [[color(2)]]; // rgb: only the part that came by way of other surfaces
};

fragment CacheOut SurfaceCacheFS(FullscreenOut in [[stage_in]],
                                 constant ViewUniforms& view [[buffer(1)]],
                                 constant LightUniforms& lights [[buffer(2)]],
                                 const device TracePrimitive* prims [[buffer(3)]],
                                 const device TraceNode* nodes [[buffer(4)]],
                                 texture2d<float> oldLight [[texture(0)]],
                                 texture2d<float> oldSoft [[texture(1)]],
                                 texture2d<float> oldBounced [[texture(2)]])
{
    TraceScene scene;
    scene.prims = prims;
    scene.nodes = nodes;
    scene.count = int(view.traceParams.x);
    scene.nodeCount = int(view.cacheParams.w);

    uint2 pixel = uint2(in.position.xy);
    uint tile = uint(view.cacheParams.x);
    int prim = int(pixel.y / tile);
    uint face = pixel.x / tile;

    CacheOut out;
    out.light = float4(0.0);
    out.soft = float4(0.0);
    out.bounced = float4(0.0);
    if (prim >= scene.count) return out;

    bool usable = view.cacheParams2.w > 0.5;
    float4 heldLight = usable ? oldLight.read(pixel) : float4(0.0);
    float4 heldSoft = usable ? oldSoft.read(pixel) : float4(0.0);
    float4 heldBounced = usable ? oldBounced.read(pixel) : float4(0.0);

    // Only one texel in each `period` x `period` block is refreshed per frame.
    uint period = uint(max(view.cacheParams2.x, 1.0));
    uint frame = uint(view.traceParams.y) & 0xFFFFu;
    if (period > 1u && (pixel.x % period) + (pixel.y % period) * period != (frame * 7u) % (period * period)) {
        out.light = heldLight;
        out.soft = heldSoft;
        out.bounced = heldBounced;
        return out;
    }

    const device TracePrimitive& p = prims[prim];
    bool sphere = p.shape.x > 1.5;
    uint axis = face / 2u;
    float side = (face & 1u) == 0u ? 0.5 : -0.5;
    uint seed = Pcg(pixel.x + Pcg(pixel.y + Pcg(frame + 977u)));

    int samples = max(1, int(view.cacheParams2.y));
    float3 sun = float3(0.0);
    float3 nearby = float3(0.0);  // point lights and glowing shapes
    float3 bounced = float3(0.0);
    int counted = 0;
    for (int s = 0; s < samples; ++s) {
        // A random point inside the texel, so edges of shadows average out over time.
        float2 inTile = (float2(pixel % tile) + float2(Rand(seed), Rand(seed))) / float(tile) - 0.5;
        float3 local = axis == 0u ? float3(side, inTile.x, inTile.y) : (axis == 1u ? float3(inTile.x, side, inTile.y) : float3(inTile.x, inTile.y, side));
        float3 localNormal = axis == 0u ? float3(sign(side), 0, 0) : (axis == 1u ? float3(0, sign(side), 0) : float3(0, 0, sign(side)));
        if (sphere) {
            local = normalize(local) * 0.5;
            localNormal = local;
        }
        float3 P = p.bounds.xyz + p.axisX.xyz * local.x + p.axisY.xyz * local.y + p.axisZ.xyz * local.z;
        float3 N = WorldNormal(p, localNormal);
        if (InsideAny(scene, P + N * 0.02, prim)) continue;
        ++counted;

        sun += SunLight(scene, view, P, N, seed);
        nearby += LocalLight(scene, view, lights, P, N, seed);

        float3 rd = RandCosineDirection(N, seed);
        float3 origin = P + N * 0.003;
        Hit hit = TraceClosest(scene, origin, rd);
        float3 seen = hit.prim < 0 ? SkyRadiance(rd, view.skyColor.rgb, view.groundColor.rgb, view.sunDirection.xyz, float3(0.0))
                                   : (usable ? SeenAtHit(scene, view, oldLight, hit, origin + rd * hit.t, false) : float3(0.0));
        float brightest = max(max(seen.r, seen.g), seen.b);
        if (brightest > view.postParams.w) seen *= view.postParams.w / brightest;
        bounced += seen;
    }
    if (counted == 0) {
        // Every point tried was inside another shape. A texel on the edge of one may have
        // been luckier before; it keeps what it had instead of starting over.
        out.light = heldLight;
        out.soft = heldSoft;
        out.bounced = heldBounced;
        return out;
    }

    sun /= float(counted);
    nearby /= float(counted);
    bounced /= float(counted);
    if (any(isnan(sun)) || any(isinf(sun))) sun = float3(0.0);
    if (any(isnan(nearby)) || any(isinf(nearby))) nearby = float3(0.0);
    if (any(isnan(bounced)) || any(isinf(bounced))) bounced = float3(0.0);

    float updates = heldLight.a > 0.5 ? heldSoft.a : 0.0;
    updates = min(updates + 1.0, max(view.cacheParams2.z, 1.0));
    float blend = 1.0 / updates;

    // What the texel held, split back into its parts.
    float3 heldSun = max(heldLight.rgb - heldSoft.rgb, float3(0.0));
    float3 heldNearby = max(heldSoft.rgb - heldBounced.rgb, float3(0.0));
    float3 sharedBounced = heldBounced.rgb;
    if (heldLight.a > 0.5) {
        // Average of the 3x3 texels around this one, within its tile.
        uint2 inTile = pixel % tile;
        float3 sum = float3(0.0);
        float weightSum = 0.0;
        for (int y = -1; y <= 1; ++y) {
            for (int x = -1; x <= 1; ++x) {
                int2 q = int2(inTile) + int2(x, y);
                if (any(q < int2(0)) || any(q >= int2(int(tile)))) continue;
                uint2 at = uint2(int2(pixel) + int2(x, y));
                float w = (x == 0 ? 2.0 : 1.0) * (y == 0 ? 2.0 : 1.0) * oldLight.read(at).a;
                sum += oldBounced.read(at).rgb * w;
                weightSum += w;
            }
        }
        if (weightSum > 0.0) sharedBounced = mix(heldBounced.rgb, sum / weightSum, saturate(view.traceParams.w));
    }

    float3 newSun = mix(heldSun, sun, blend);
    float3 newNearby = mix(heldNearby, nearby, blend);
    float3 newBounced = mix(sharedBounced, bounced, blend);
    out.light = float4(newSun + newNearby + newBounced, 1.0);
    out.soft = float4(newNearby + newBounced, updates);
    out.bounced = float4(newBounced, 1.0);
    return out;
}
