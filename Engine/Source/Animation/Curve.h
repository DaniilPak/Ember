#pragma once

#include "Core/Math.h"

#include <initializer_list>
#include <utility>
#include <vector>

// Keyframed curves with Hermite tangents, as Unity's AnimationCurve: what KINEMATION's
// recoil and IK-motion layers sample to shape a motion over time.

namespace ember::anim {

struct CurveKey {
    float time = 0.0f;
    float value = 0.0f;
    float inTangent = 0.0f;
    float outTangent = 0.0f;
};

class Curve {
public:
    Curve() = default;
    explicit Curve(std::vector<CurveKey> keys) : keys_(std::move(keys)) {}

    // Keys through (time, value) points with smooth tangents (flat at the ends and at every
    // turning point, so the curve never overshoots its keys).
    static Curve Smooth(std::initializer_list<std::pair<float, float>> points);
    // Constant zero over [0, length].
    static Curve Zero(float length = 1.0f) { return Smooth({{0.0f, 0.0f}, {length, 0.0f}}); }

    // Clamped to the first and last key outside their range.
    float Evaluate(float time) const;
    float Length() const { return keys_.empty() ? 0.0f : keys_.back().time; }
    bool Valid() const { return keys_.size() >= 2; }
    const std::vector<CurveKey>& Keys() const { return keys_; }

private:
    std::vector<CurveKey> keys_;
};

struct VectorCurve {
    Curve x, y, z;

    Vec3 Evaluate(float time) const { return {x.Evaluate(time), y.Evaluate(time), z.Evaluate(time)}; }
    float Length() const { return Max(x.Length(), Max(y.Length(), z.Length())); }
    bool Valid() const { return x.Valid() && y.Valid() && z.Valid(); }

    // The same shape on all three axes.
    static VectorCurve Uniform(const Curve& c) { return {c, c, c}; }
};

} // namespace ember::anim
