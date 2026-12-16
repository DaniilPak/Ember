#include "Physics/PhysicsInternal.h"

#include <utility>

// Narrow phase: turns a pair of overlapping (or nearly touching) shapes into a contact
// manifold. Contact points are stored relative to each body so the solver can re-measure
// the gap as the bodies move, without running collision detection again.

namespace ember::physics {
namespace {

void AddPoint(Manifold& m, const Body& a, const Body& b, const Vec3& worldOnA, const Vec3& worldOnB)
{
    if (m.count >= 4) return;
    ContactPoint& point = m.points[m.count++];
    point.rA = InvRotate(a.q, worldOnA - a.x);
    point.rB = InvRotate(b.q, worldOnB - b.x);
}

bool SphereSphere(const Body& a, const Body& b, float margin, Manifold& m)
{
    Vec3 delta = a.x - b.x;
    float distance = Length(delta);
    float ra = a.shape.radius, rb = b.shape.radius;
    if (distance > ra + rb + margin) return false;
    m.normal = Normalize(delta, Vec3(0, 1, 0));
    AddPoint(m, a, b, a.x - m.normal * ra, b.x + m.normal * rb);
    return true;
}

// Closest feature of a box to a sphere. On success `normal` points from the box to the sphere.
bool SphereVsBox(const Body& sphere, const Body& box, float margin, Vec3& normal, Vec3& onSphere, Vec3& onBox)
{
    const Vec3 h = box.shape.halfExtents;
    const float r = sphere.shape.radius;
    Vec3 local = InvRotate(box.q, sphere.x - box.x);
    Vec3 closest(Clamp(local.x, -h.x, h.x), Clamp(local.y, -h.y, h.y), Clamp(local.z, -h.z, h.z));
    Vec3 diff = local - closest;
    float distSq = LengthSq(diff);

    Vec3 localNormal;
    if (distSq > 1e-12f) {
        float dist = std::sqrt(distSq);
        if (dist > r + margin) return false;
        localNormal = diff / dist;
    } else {
        // Centre is inside the box: leave through the nearest face.
        int axis = 0;
        float best = h.x - std::fabs(local.x);
        for (int i = 1; i < 3; ++i) {
            float d = h[i] - std::fabs(local[i]);
            if (d < best) {
                best = d;
                axis = i;
            }
        }
        localNormal = Vec3();
        localNormal[axis] = Sign(local[axis]);
        closest = local;
        closest[axis] = h[axis] * Sign(local[axis]);
    }

    normal = Rotate(box.q, localNormal);
    onBox = box.x + Rotate(box.q, closest);
    onSphere = sphere.x - normal * r;
    return true;
}

struct Obb {
    Vec3 centre;
    Vec3 axis[3];
    Vec3 half;
};

Obb MakeObb(const Body& body)
{
    Obb o;
    o.centre = body.x;
    o.axis[0] = Rotate(body.q, Vec3(1, 0, 0));
    o.axis[1] = Rotate(body.q, Vec3(0, 1, 0));
    o.axis[2] = Rotate(body.q, Vec3(0, 0, 1));
    o.half = body.shape.halfExtents;
    return o;
}

// How far a box reaches along a direction.
float Extent(const Obb& o, const Vec3& dir)
{
    return o.half.x * std::fabs(Dot(o.axis[0], dir)) + o.half.y * std::fabs(Dot(o.axis[1], dir)) +
           o.half.z * std::fabs(Dot(o.axis[2], dir));
}

// Keeps the part of a convex polygon where dot(p, n) <= d. `out` needs room for count + 1 points.
int ClipPolygon(const Vec3* in, int count, const Vec3& n, float d, Vec3* out)
{
    int outCount = 0;
    for (int i = 0; i < count; ++i) {
        const Vec3& p0 = in[i];
        const Vec3& p1 = in[(i + 1) % count];
        float d0 = Dot(p0, n) - d;
        float d1 = Dot(p1, n) - d;
        if (d0 <= 0.0f) out[outCount++] = p0;
        if ((d0 < 0.0f && d1 > 0.0f) || (d0 > 0.0f && d1 < 0.0f)) {
            out[outCount++] = p0 + (p1 - p0) * (d0 / (d0 - d1));
        }
    }
    return outCount;
}

// Face contact: the face of `inc` most opposed to the reference face is clipped to the
// reference face's outline; what remains below the reference plane are the contact points.
// `refNormal` points out of the reference box towards the other one.
void BuildFaceManifold(const Obb& ref, const Obb& inc, int refAxis, const Vec3& refNormal, float margin,
                       bool refIsA, const Body& a, const Body& b, Manifold& m)
{
    // Incident face: the one whose normal is most anti-parallel to the reference normal.
    int incAxis = 0;
    float bestDot = 0.0f;
    for (int i = 0; i < 3; ++i) {
        float d = std::fabs(Dot(inc.axis[i], refNormal));
        if (i == 0 || d > bestDot) {
            bestDot = d;
            incAxis = i;
        }
    }
    float incSign = Dot(inc.axis[incAxis], refNormal) > 0.0f ? -1.0f : 1.0f;
    int iu = (incAxis + 1) % 3, iv = (incAxis + 2) % 3;
    Vec3 faceCentre = inc.centre + inc.axis[incAxis] * (incSign * inc.half[incAxis]);
    Vec3 u = inc.axis[iu] * inc.half[iu];
    Vec3 v = inc.axis[iv] * inc.half[iv];

    Vec3 polyA[12], polyB[12];
    polyA[0] = faceCentre + u + v;
    polyA[1] = faceCentre - u + v;
    polyA[2] = faceCentre - u - v;
    polyA[3] = faceCentre + u - v;
    int count = 4;

    // Clip against the four side planes of the reference face.
    int ru = (refAxis + 1) % 3, rv = (refAxis + 2) % 3;
    const Vec3 sideAxes[2] = {ref.axis[ru], ref.axis[rv]};
    const float sideHalf[2] = {ref.half[ru], ref.half[rv]};
    Vec3* src = polyA;
    Vec3* dst = polyB;
    for (int s = 0; s < 2 && count > 0; ++s) {
        float centreDist = Dot(ref.centre, sideAxes[s]);
        count = ClipPolygon(src, count, sideAxes[s], centreDist + sideHalf[s], dst);
        std::swap(src, dst);
        count = ClipPolygon(src, count, -sideAxes[s], -centreDist + sideHalf[s], dst);
        std::swap(src, dst);
    }
    if (count == 0) return;

    // Keep points at or below the reference plane (within the margin).
    Vec3 refFaceCentre = ref.centre + refNormal * ref.half[refAxis];
    Vec3 points[12];
    float seps[12];
    int n = 0;
    for (int i = 0; i < count; ++i) {
        float sep = Dot(src[i] - refFaceCentre, refNormal);
        if (sep <= margin) {
            points[n] = src[i];
            seps[n] = sep;
            ++n;
        }
    }
    if (n == 0) return;

    // Reduce to at most four points that keep the contact patch as large as possible:
    // the deepest, the farthest from it, then the two that add the most area on each side.
    int keep[4];
    int keepCount = 0;
    if (n <= 4) {
        for (int i = 0; i < n; ++i) keep[keepCount++] = i;
    } else {
        int i0 = 0;
        for (int i = 1; i < n; ++i) {
            if (seps[i] < seps[i0]) i0 = i;
        }
        int i1 = i0;
        float best = -1.0f;
        for (int i = 0; i < n; ++i) {
            float d = LengthSq(points[i] - points[i0]);
            if (d > best) {
                best = d;
                i1 = i;
            }
        }
        int i2 = -1, i3 = -1;
        float maxArea = 0.0f, minArea = 0.0f;
        Vec3 edge = points[i1] - points[i0];
        for (int i = 0; i < n; ++i) {
            if (i == i0 || i == i1) continue;
            float area = Dot(Cross(edge, points[i] - points[i0]), refNormal);
            if (area > maxArea) {
                maxArea = area;
                i2 = i;
            }
            if (area < minArea) {
                minArea = area;
                i3 = i;
            }
        }
        keep[keepCount++] = i0;
        keep[keepCount++] = i1;
        if (i2 >= 0) keep[keepCount++] = i2;
        if (i3 >= 0) keep[keepCount++] = i3;
    }

    for (int k = 0; k < keepCount; ++k) {
        const Vec3& onInc = points[keep[k]];
        Vec3 onRef = onInc - refNormal * seps[keep[k]];
        if (refIsA) {
            AddPoint(m, a, b, onRef, onInc);
        } else {
            AddPoint(m, a, b, onInc, onRef);
        }
    }
}

bool BoxBox(const Body& a, const Body& b, float margin, Manifold& m)
{
    Obb A = MakeObb(a), B = MakeObb(b);
    Vec3 d = B.centre - A.centre;

    // Separating axis test. `sep` is the gap along an axis (negative = overlap); the axis
    // with the largest gap is the direction of least penetration.
    float bestFaceSep = -1e30f;
    int bestFace = 0; // 0..2: face of A, 3..5: face of B
    for (int i = 0; i < 3; ++i) {
        float sep = std::fabs(Dot(d, A.axis[i])) - (A.half[i] + Extent(B, A.axis[i]));
        if (sep > margin) return false;
        if (sep > bestFaceSep) {
            bestFaceSep = sep;
            bestFace = i;
        }
    }
    for (int j = 0; j < 3; ++j) {
        float sep = std::fabs(Dot(d, B.axis[j])) - (Extent(A, B.axis[j]) + B.half[j]);
        if (sep > margin) return false;
        if (sep > bestFaceSep) {
            bestFaceSep = sep;
            bestFace = 3 + j;
        }
    }

    float bestEdgeSep = -1e30f;
    int edgeI = 0, edgeJ = 0;
    Vec3 edgeAxis;
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            Vec3 axis = Cross(A.axis[i], B.axis[j]);
            float len = Length(axis);
            if (len < 1e-4f) continue; // parallel edges: covered by the face axes
            axis = axis / len;
            float dist = Dot(d, axis);
            float sep = std::fabs(dist) - (Extent(A, axis) + Extent(B, axis));
            if (sep > margin) return false;
            if (sep > bestEdgeSep) {
                bestEdgeSep = sep;
                edgeI = i;
                edgeJ = j;
                edgeAxis = dist < 0.0f ? -axis : axis; // from A towards B
            }
        }
    }

    // Prefer a face contact unless an edge pair is clearly the shallower one. Face contacts
    // give up to four points and are what keeps stacks steady.
    bool useEdge = bestEdgeSep > bestFaceSep * 0.95f + 0.005f;

    if (!useEdge) {
        if (bestFace < 3) {
            Vec3 refNormal = A.axis[bestFace] * Sign(Dot(d, A.axis[bestFace])); // A towards B
            m.normal = -refNormal;
            BuildFaceManifold(A, B, bestFace, refNormal, margin, true, a, b, m);
        } else {
            int axis = bestFace - 3;
            Vec3 refNormal = B.axis[axis] * Sign(-Dot(d, B.axis[axis])); // B towards A
            m.normal = refNormal;
            BuildFaceManifold(B, A, axis, refNormal, margin, false, a, b, m);
        }
        if (m.count > 0) return true;
        // Clipping left nothing (grazing contact): fall through to the edge case.
        if (bestEdgeSep <= -1e29f) return false;
    }

    // Edge-edge contact: the closest points between the two supporting edges.
    Vec3 pA = A.centre, pB = B.centre;
    for (int k = 0; k < 3; ++k) {
        if (k != edgeI) pA += A.axis[k] * (A.half[k] * Sign(Dot(A.axis[k], edgeAxis)));
        if (k != edgeJ) pB -= B.axis[k] * (B.half[k] * Sign(Dot(B.axis[k], edgeAxis)));
    }
    Vec3 dA = A.axis[edgeI], dB = B.axis[edgeJ];
    Vec3 r = pA - pB;
    float bDot = Dot(dA, dB);
    float c = Dot(dA, r);
    float f = Dot(dB, r);
    float denom = 1.0f - bDot * bDot;
    if (denom < 1e-6f) return false;
    float s = Clamp((bDot * f - c) / denom, -A.half[edgeI], A.half[edgeI]);
    float t = Clamp((f - bDot * c) / denom, -B.half[edgeJ], B.half[edgeJ]);

    m.normal = -edgeAxis;
    m.count = 0;
    AddPoint(m, a, b, pA + dA * s, pB + dB * t);
    return true;
}

} // namespace

bool Collide(const Body& a, const Body& b, float margin, Manifold& out)
{
    out.count = 0;
    ShapeType ta = a.shape.type, tb = b.shape.type;

    if (ta == ShapeType::Sphere && tb == ShapeType::Sphere) return SphereSphere(a, b, margin, out);

    if (ta == ShapeType::Sphere && tb == ShapeType::Box) {
        Vec3 normal, onSphere, onBox;
        if (!SphereVsBox(a, b, margin, normal, onSphere, onBox)) return false;
        out.normal = normal; // box (B) towards sphere (A)
        AddPoint(out, a, b, onSphere, onBox);
        return true;
    }

    if (ta == ShapeType::Box && tb == ShapeType::Sphere) {
        Vec3 normal, onSphere, onBox;
        if (!SphereVsBox(b, a, margin, normal, onSphere, onBox)) return false;
        out.normal = -normal; // sphere (B) towards box (A)
        AddPoint(out, a, b, onBox, onSphere);
        return true;
    }

    return BoxBox(a, b, margin, out);
}

} // namespace ember::physics
