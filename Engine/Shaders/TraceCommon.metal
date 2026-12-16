// Shared by the passes that trace rays (SurfaceCache.metal, TracedLighting.metal).
//
// The scene the rays see is the list of boxes and spheres the renderer uploads, tested
// exactly; there is no triangle data here. A tree of bounding boxes over the list lets a
// ray skip most shapes.

struct TracePrimitive {
    float4 row0, row1, row2;  // world-to-local transform, one row each
    float4 bounds;            // xyz: centre, w: radius of a sphere enclosing the shape
    float4 albedoRoughness;   // rgb: linear base colour, a: roughness
    float4 emissiveMetallic;  // rgb: emitted light, a: metallic
    float4 shape;             // x: 1 box, 2 sphere (both of size 1 in local space)
                              // y: 1 when its glow is already counted by aiming at it (see Emitter)
    float4 axisX, axisY, axisZ; // xyz: the shape's full extent along each local axis, in world space
    float4 unused0, unused1;
};

// One node of the bounding-box tree, stored in the order a depth-first walk visits them.
// A ray that misses a node's box jumps to `skip`, the first node after that subtree.
struct TraceNode {
    float4 minSkip; // xyz: box minimum, w: skip index
    float4 maxPrim; // xyz: box maximum, w: primitive index for a leaf, -1 otherwise
};

struct TraceScene {
    const device TracePrimitive* prims;
    const device TraceNode* nodes;
    int count;
    int nodeCount;
};

struct Hit {
    float t;
    float3 normal;
    int prim; // -1 when nothing was hit
};

// ---- random numbers ----

static uint Pcg(uint v)
{
    uint state = v * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

static float Rand(thread uint& seed)
{
    seed = Pcg(seed);
    return float(seed >> 8) * (1.0 / 16777216.0);
}

static float3 RandUnitVector(thread uint& seed)
{
    float z = 1.0 - 2.0 * Rand(seed);
    float a = 2.0 * M_PI_F * Rand(seed);
    float r = sqrt(max(0.0, 1.0 - z * z));
    return float3(r * cos(a), r * sin(a), z);
}

// Random direction over the hemisphere around n, denser towards n (cosine weighted).
static float3 RandCosineDirection(float3 n, thread uint& seed)
{
    float3 d = n + RandUnitVector(seed);
    float len = length(d);
    return len > 1e-4 ? d / len : n;
}

static void Basis(float3 n, thread float3& t, thread float3& b)
{
    float3 up = abs(n.y) < 0.99 ? float3(0, 1, 0) : float3(1, 0, 0);
    t = normalize(cross(up, n));
    b = cross(n, t);
}

// ---- ray against the scene ----

static float3 LocalPoint(const device TracePrimitive& p, float3 world)
{
    return float3(dot(p.row0.xyz, world) + p.row0.w, dot(p.row1.xyz, world) + p.row1.w, dot(p.row2.xyz, world) + p.row2.w);
}

static float3 WorldNormal(const device TracePrimitive& p, float3 localNormal)
{
    return normalize(p.row0.xyz * localNormal.x + p.row1.xyz * localNormal.y + p.row2.xyz * localNormal.z);
}

// Returns the distance along the ray to the primitive's surface, or a negative number.
// A ray that starts just inside a sphere escapes it (the drawn sphere is made of flat
// triangles that dip slightly below the true surface).
static float IntersectPrimitive(const device TracePrimitive& p, float3 ro, float3 rd, thread float3& localNormal)
{
    float3 lo = LocalPoint(p, ro);
    float3 ld = float3(dot(p.row0.xyz, rd), dot(p.row1.xyz, rd), dot(p.row2.xyz, rd));

    if (p.shape.x > 1.5) {
        float a = dot(ld, ld);
        float b = dot(lo, ld);
        float c = dot(lo, lo) - 0.25;
        float disc = b * b - a * c;
        if (disc < 0.0) return -1.0;
        float t = (-b - sqrt(disc)) / a;
        localNormal = lo + ld * t;
        return t;
    }

    ld = select(ld, float3(1e-9), abs(ld) < float3(1e-9));
    float3 inv = 1.0 / ld;
    float3 t0 = (-0.5 - lo) * inv;
    float3 t1 = (0.5 - lo) * inv;
    float3 tn = min(t0, t1);
    float3 tf = max(t0, t1);
    float tNear = max(max(tn.x, tn.y), tn.z);
    float tFar = min(min(tf.x, tf.y), tf.z);
    if (tNear > tFar) return -1.0;
    if (tNear <= 0.0 && tFar > 0.0) {
        // The ray starts inside the box. That happens at corners, where rounding puts a
        // point just inside the neighbouring wall; letting the ray out would leak light
        // through the wall, so it is stopped at once.
        localNormal = -ld;
        return 2e-4;
    }
    localNormal = tn.x >= tNear ? float3(-sign(ld.x), 0, 0) : (tn.y >= tNear ? float3(0, -sign(ld.y), 0) : float3(0, 0, -sign(ld.z)));
    return tNear;
}

static bool HitsNode(const device TraceNode& node, float3 ro, float3 invRd, float tMax)
{
    float3 t0 = (node.minSkip.xyz - ro) * invRd;
    float3 t1 = (node.maxPrim.xyz - ro) * invRd;
    float3 tn = min(t0, t1);
    float3 tf = max(t0, t1);
    float tNear = max(max(tn.x, tn.y), tn.z);
    float tFar = min(min(tf.x, tf.y), tf.z);
    return tFar >= max(tNear, 0.0) && tNear < tMax;
}

static float3 InverseDirection(float3 rd)
{
    return 1.0 / select(rd, float3(1e-9), abs(rd) < float3(1e-9));
}

static Hit TraceClosest(TraceScene scene, float3 ro, float3 rd)
{
    Hit hit;
    hit.t = 1e5;
    hit.prim = -1;
    float3 bestLocalNormal = float3(0, 1, 0);
    float3 invRd = InverseDirection(rd);
    int i = 0;
    while (i < scene.nodeCount) {
        const device TraceNode& node = scene.nodes[i];
        if (!HitsNode(node, ro, invRd, hit.t)) {
            i = int(node.minSkip.w);
            continue;
        }
        int prim = int(node.maxPrim.w);
        if (prim >= 0) {
            float3 localNormal;
            float t = IntersectPrimitive(scene.prims[prim], ro, rd, localNormal);
            if (t > 1e-4 && t < hit.t) {
                hit.t = t;
                hit.prim = prim;
                bestLocalNormal = localNormal;
            }
        }
        ++i;
    }
    hit.normal = hit.prim >= 0 ? WorldNormal(scene.prims[hit.prim], bestLocalNormal) : float3(0, 1, 0);
    return hit;
}

static bool TraceAny(TraceScene scene, float3 ro, float3 rd, float tMax)
{
    float3 invRd = InverseDirection(rd);
    int i = 0;
    while (i < scene.nodeCount) {
        const device TraceNode& node = scene.nodes[i];
        if (!HitsNode(node, ro, invRd, tMax)) {
            i = int(node.minSkip.w);
            continue;
        }
        int prim = int(node.maxPrim.w);
        if (prim >= 0) {
            float3 localNormal;
            float t = IntersectPrimitive(scene.prims[prim], ro, rd, localNormal);
            if (t > 1e-4 && t < tMax) return true;
        }
        ++i;
    }
    return false;
}

// True when the point lies inside a shape other than `except`.
static bool InsideAny(TraceScene scene, float3 point, int except)
{
    int i = 0;
    while (i < scene.nodeCount) {
        const device TraceNode& node = scene.nodes[i];
        if (any(point < node.minSkip.xyz) || any(point > node.maxPrim.xyz)) {
            i = int(node.minSkip.w);
            continue;
        }
        int prim = int(node.maxPrim.w);
        if (prim >= 0 && prim != except) {
            float3 local = LocalPoint(scene.prims[prim], point);
            if (scene.prims[prim].shape.x > 1.5 ? dot(local, local) < 0.25 : all(abs(local) < float3(0.5))) return true;
        }
        ++i;
    }
    return false;
}

// ---- lights ----

static float3 SampleSunDirection(constant ViewUniforms& view, thread uint& seed)
{
    float3 t, b;
    Basis(view.sunDirection.xyz, t, b);
    float r = sqrt(Rand(seed)) * view.sunDirection.w;
    float a = 2.0 * M_PI_F * Rand(seed);
    return normalize(view.sunDirection.xyz + (t * cos(a) + b * sin(a)) * r);
}

constant float kLightBulbRadius = 0.12; // point lights are treated as small glowing balls

static float PointLightFalloff(float d, float radius)
{
    float falloff = saturate(1.0 - pow(d / radius, 4.0));
    return falloff * falloff / (d * d + 1.0);
}

// Light reaching P from one glowing shape, before the surface's own colour is applied.
// Picks a random point on the shape and checks that nothing is in the way.
static float3 EmitterIrradiance(TraceScene scene, constant LightUniforms& lights, int index, float3 P, float3 N, float3 origin, thread uint& seed)
{
    Emitter e = lights.emitters[index];
    float3 point, normal;
    if (e.centre.w > 1.5) {
        normal = RandUnitVector(seed);
        point = e.centre.xyz + normal * (0.5 * length(e.axisX.xyz));
    } else {
        float lx = length(e.axisX.xyz), ly = length(e.axisY.xyz), lz = length(e.axisZ.xyz);
        float3 areas = float3(ly * lz, lx * lz, lx * ly);
        float pick = Rand(seed) * (areas.x + areas.y + areas.z);
        float side = Rand(seed) < 0.5 ? -0.5 : 0.5;
        float u = Rand(seed) - 0.5, v = Rand(seed) - 0.5;
        if (pick < areas.x) {
            point = e.centre.xyz + e.axisX.xyz * side + e.axisY.xyz * u + e.axisZ.xyz * v;
            normal = e.axisX.xyz * (sign(side) / lx);
        } else if (pick < areas.x + areas.y) {
            point = e.centre.xyz + e.axisY.xyz * side + e.axisX.xyz * u + e.axisZ.xyz * v;
            normal = e.axisY.xyz * (sign(side) / ly);
        } else {
            point = e.centre.xyz + e.axisZ.xyz * side + e.axisX.xyz * u + e.axisY.xyz * v;
            normal = e.axisZ.xyz * (sign(side) / lz);
        }
    }
    float3 toLight = point - P;
    float d2 = dot(toLight, toLight);
    float d = sqrt(d2);
    toLight /= d;
    float NoL = dot(N, toLight);
    float facing = -dot(normal, toLight);
    if (NoL <= 0.0 || facing <= 0.0) return float3(0.0);
    if (TraceAny(scene, origin, toLight, d - 0.03)) return float3(0.0);
    return e.radiance.rgb * (NoL * facing * e.radiance.w / max(d2, 0.05));
}

// Sunlight arriving at a matte surface point, divided by pi (multiply by the surface
// colour to get what it sends on). One shadow ray towards a random point on the sun's disc.
static float3 SunLight(TraceScene scene, constant ViewUniforms& view, float3 P, float3 N, thread uint& seed)
{
    float3 L = SampleSunDirection(view, seed);
    float NoL = dot(N, L);
    if (NoL <= 0.0 || TraceAny(scene, P + N * 0.003, L, 1e5)) return float3(0.0);
    return view.sunColor.rgb * (NoL / M_PI_F);
}

// The same for the point lights and the glowing shapes: one randomly chosen light of each
// kind, with a shadow ray towards a random point on it.
static float3 LocalLight(TraceScene scene, constant ViewUniforms& view, constant LightUniforms& lights, float3 P, float3 N, thread uint& seed)
{
    float3 sum = float3(0.0);
    float3 origin = P + N * 0.003;

    int lightCount = int(view.params.x);
    if (lightCount > 0) {
        int i = min(int(Rand(seed) * float(lightCount)), lightCount - 1);
        float3 toLight = lights.lights[i].positionRadius.xyz + RandUnitVector(seed) * kLightBulbRadius - P;
        float d = length(toLight);
        float radius = lights.lights[i].positionRadius.w;
        toLight /= d;
        float NoP = dot(N, toLight);
        if (d < radius && NoP > 0.0 && !TraceAny(scene, origin, toLight, d - kLightBulbRadius * 2.0)) {
            sum += lights.lights[i].color.rgb * (PointLightFalloff(d, radius) * NoP * float(lightCount));
        }
    }

    int emitterCount = int(lights.counts.x);
    if (emitterCount > 0) {
        int i = min(int(Rand(seed) * float(emitterCount)), emitterCount - 1);
        float3 glow = EmitterIrradiance(scene, lights, i, P, N, origin, seed) * float(emitterCount);
        float brightest = max(max(glow.r, glow.g), glow.b);
        if (brightest > view.postParams.w) glow *= view.postParams.w / brightest;
        sum += glow;
    }
    return sum / M_PI_F;
}

// ---- surface cache ----
//
// Lighting stored on the surfaces themselves, in a texture atlas: every shape owns a row of
// six square tiles, one per side of its local cube (a sphere is projected onto that cube).
// SurfaceCache.metal keeps it up to date; anything that needs to know how bright a surface
// point is, from any direction and whether or not it is on screen, reads it here.

// Where in the atlas a point on a shape's surface is stored, in texels.
static float2 CacheTexel(constant ViewUniforms& view, int prim, float3 local)
{
    float3 a = abs(local);
    int axis = (a.x >= a.y && a.x >= a.z) ? 0 : (a.y >= a.z ? 1 : 2);
    float major = axis == 0 ? local.x : (axis == 1 ? local.y : local.z);
    float2 other = axis == 0 ? local.yz : (axis == 1 ? local.xz : local.xy);
    float tile = view.cacheParams.x;
    float2 inTile = clamp((other / (2.0 * max(abs(major), 1e-5)) + 0.5) * tile, float2(0.5), float2(tile - 0.5));
    return float2(float(axis * 2 + (major < 0.0 ? 1 : 0)), float(prim)) * tile + inTile;
}

// Light arriving at a surface point, divided by pi, as last stored. `cacheLight` holds all
// of it; `cacheSoft` all but direct sunlight, for callers that want to add the sun's sharp
// shadows themselves. Texels that
// lie inside another shape hold nothing and are left out of the blend.
static float3 CachedLight(constant ViewUniforms& view, texture2d<float> cacheLight, int prim, float3 local)
{
    constexpr sampler linearSampler(filter::linear, address::clamp_to_edge);
    float4 s = cacheLight.sample(linearSampler, CacheTexel(view, prim, local) * view.cacheParams.yz);
    return s.a > 0.02 ? s.rgb / s.a : float3(0.0);
}

static float3 CachedSoft(constant ViewUniforms& view, texture2d<float> cacheLight, texture2d<float> cacheSoft, int prim, float3 local)
{
    constexpr sampler linearSampler(filter::linear, address::clamp_to_edge);
    float2 uv = CacheTexel(view, prim, local) * view.cacheParams.yz;
    float valid = cacheLight.sample(linearSampler, uv).a;
    return valid > 0.02 ? cacheSoft.sample(linearSampler, uv).rgb / valid : float3(0.0);
}

// What a ray sees where it lands: the surface's own glow plus the cached light it passes on.
// `countGlow` is false for rays whose origin already aims at glowing shapes directly.
static float3 SeenAtHit(TraceScene scene, constant ViewUniforms& view, texture2d<float> cacheLight, Hit hit, float3 P, bool countGlow)
{
    const device TracePrimitive& p = scene.prims[hit.prim];
    float3 seen = p.albedoRoughness.rgb * CachedLight(view, cacheLight, hit.prim, LocalPoint(p, P));
    if (countGlow || p.shape.y < 0.5) seen += p.emissiveMetallic.rgb;
    return seen;
}
