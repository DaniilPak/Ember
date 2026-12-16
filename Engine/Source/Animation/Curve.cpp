#include "Animation/Curve.h"

#include <algorithm>

namespace ember::anim {

Curve Curve::Smooth(std::initializer_list<std::pair<float, float>> points)
{
    std::vector<CurveKey> keys;
    for (const auto& [time, value] : points) keys.push_back({time, value, 0.0f, 0.0f});
    for (size_t i = 1; i + 1 < keys.size(); ++i) {
        const CurveKey& a = keys[i - 1];
        const CurveKey& b = keys[i + 1];
        const float before = keys[i].value - a.value, after = b.value - keys[i].value;
        // A key where the curve turns around gets a flat tangent; others take the slope
        // between their neighbours (Catmull-Rom).
        const float slope = before * after <= 0.0f ? 0.0f : (b.value - a.value) / Max(b.time - a.time, 1e-6f);
        keys[i].inTangent = keys[i].outTangent = slope;
    }
    return Curve(std::move(keys));
}

float Curve::Evaluate(float time) const
{
    if (keys_.empty()) return 0.0f;
    if (time <= keys_.front().time) return keys_.front().value;
    if (time >= keys_.back().time) return keys_.back().value;
    auto next = std::upper_bound(keys_.begin(), keys_.end(), time, [](float t, const CurveKey& k) { return t < k.time; });
    const CurveKey& a = *(next - 1);
    const CurveKey& b = *next;
    const float span = b.time - a.time;
    if (span <= 0.0f) return b.value;
    const float s = (time - a.time) / span, s2 = s * s, s3 = s2 * s;
    return (2 * s3 - 3 * s2 + 1) * a.value + (s3 - 2 * s2 + s) * span * a.outTangent + (-2 * s3 + 3 * s2) * b.value +
           (s3 - s2) * span * b.inTangent;
}

} // namespace ember::anim
