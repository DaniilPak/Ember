#pragma once

#include <cmath>
#include <cstdint>

// Conventions: right-handed, Y up, column vectors, column-major matrices,
// clip-space depth in [0, 1] (Metal / D3D style).

namespace ember {

constexpr float kPi = 3.14159265358979323846f;

inline float Radians(float degrees) { return degrees * (kPi / 180.0f); }
inline float Min(float a, float b) { return a < b ? a : b; }
inline float Max(float a, float b) { return a > b ? a : b; }
inline float Clamp(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline float Sign(float v) { return v < 0.0f ? -1.0f : 1.0f; }
inline float Lerp(float a, float b, float t) { return a + (b - a) * t; }

struct Vec3 {
    float x = 0.0f, y = 0.0f, z = 0.0f;

    constexpr Vec3() = default;
    constexpr Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}
    constexpr explicit Vec3(float s) : x(s), y(s), z(s) {}

    float& operator[](int i) { return i == 0 ? x : (i == 1 ? y : z); }
    float operator[](int i) const { return i == 0 ? x : (i == 1 ? y : z); }

    constexpr Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    constexpr Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    constexpr Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
    constexpr Vec3 operator/(float s) const { return {x / s, y / s, z / s}; }
    constexpr Vec3 operator-() const { return {-x, -y, -z}; }
    Vec3& operator+=(const Vec3& o) { x += o.x; y += o.y; z += o.z; return *this; }
    Vec3& operator-=(const Vec3& o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
    Vec3& operator*=(float s) { x *= s; y *= s; z *= s; return *this; }
};

constexpr Vec3 operator*(float s, const Vec3& v) { return v * s; }
constexpr float Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
constexpr Vec3 Cross(const Vec3& a, const Vec3& b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
constexpr Vec3 Mul(const Vec3& a, const Vec3& b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
constexpr float LengthSq(const Vec3& v) { return Dot(v, v); }
inline float Length(const Vec3& v) { return std::sqrt(Dot(v, v)); }
inline Vec3 Normalize(const Vec3& v, const Vec3& fallback = Vec3(0.0f, 1.0f, 0.0f))
{
    float len = Length(v);
    return len > 1e-12f ? v / len : fallback;
}
inline Vec3 Abs(const Vec3& v) { return {std::fabs(v.x), std::fabs(v.y), std::fabs(v.z)}; }
inline Vec3 Lerp(const Vec3& a, const Vec3& b, float t) { return a + (b - a) * t; }
inline Vec3 Min(const Vec3& a, const Vec3& b) { return {Min(a.x, b.x), Min(a.y, b.y), Min(a.z, b.z)}; }
inline Vec3 Max(const Vec3& a, const Vec3& b) { return {Max(a.x, b.x), Max(a.y, b.y), Max(a.z, b.z)}; }

struct Vec4 {
    float x = 0.0f, y = 0.0f, z = 0.0f, w = 0.0f;

    constexpr Vec4() = default;
    constexpr Vec4(float x_, float y_, float z_, float w_) : x(x_), y(y_), z(z_), w(w_) {}
    constexpr Vec4(const Vec3& v, float w_) : x(v.x), y(v.y), z(v.z), w(w_) {}
};

struct Quat {
    float x = 0.0f, y = 0.0f, z = 0.0f, w = 1.0f;

    constexpr Quat() = default;
    constexpr Quat(float x_, float y_, float z_, float w_) : x(x_), y(y_), z(z_), w(w_) {}

    static Quat FromAxisAngle(const Vec3& axis, float radians)
    {
        Vec3 a = Normalize(axis);
        float s = std::sin(radians * 0.5f);
        return {a.x * s, a.y * s, a.z * s, std::cos(radians * 0.5f)};
    }
};

// a * b rotates by b first, then by a.
constexpr Quat operator*(const Quat& a, const Quat& b)
{
    return {
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
    };
}
constexpr Quat Conjugate(const Quat& q) { return {-q.x, -q.y, -q.z, q.w}; }
inline Quat Normalize(const Quat& q)
{
    float len = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (len < 1e-12f) return {};
    float inv = 1.0f / len;
    return {q.x * inv, q.y * inv, q.z * inv, q.w * inv};
}
constexpr Vec3 Rotate(const Quat& q, const Vec3& v)
{
    Vec3 u(q.x, q.y, q.z);
    Vec3 t = Cross(u, v) * 2.0f;
    return v + t * q.w + Cross(u, t);
}
constexpr Vec3 InvRotate(const Quat& q, const Vec3& v) { return Rotate(Conjugate(q), v); }
inline Quat Nlerp(const Quat& a, const Quat& b, float t)
{
    float d = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    float s = d < 0.0f ? -1.0f : 1.0f;
    return Normalize(Quat(a.x + (b.x * s - a.x) * t, a.y + (b.y * s - a.y) * t,
                          a.z + (b.z * s - a.z) * t, a.w + (b.w * s - a.w) * t));
}

struct Mat4 {
    float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

    static Mat4 Identity() { return {}; }

    static Mat4 FromTRS(const Vec3& t, const Quat& r, const Vec3& s)
    {
        Vec3 x = Rotate(r, Vec3(1, 0, 0)) * s.x;
        Vec3 y = Rotate(r, Vec3(0, 1, 0)) * s.y;
        Vec3 z = Rotate(r, Vec3(0, 0, 1)) * s.z;
        Mat4 o;
        o.m[0] = x.x; o.m[1] = x.y; o.m[2] = x.z; o.m[3] = 0;
        o.m[4] = y.x; o.m[5] = y.y; o.m[6] = y.z; o.m[7] = 0;
        o.m[8] = z.x; o.m[9] = z.y; o.m[10] = z.z; o.m[11] = 0;
        o.m[12] = t.x; o.m[13] = t.y; o.m[14] = t.z; o.m[15] = 1;
        return o;
    }

    static Mat4 Perspective(float fovYRadians, float aspect, float zNear, float zFar)
    {
        float f = 1.0f / std::tan(fovYRadians * 0.5f);
        Mat4 o;
        for (float& v : o.m) v = 0.0f;
        o.m[0] = f / aspect;
        o.m[5] = f;
        o.m[10] = zFar / (zNear - zFar);
        o.m[11] = -1.0f;
        o.m[14] = zNear * zFar / (zNear - zFar);
        return o;
    }

    static Mat4 Ortho(float l, float r, float b, float t, float zNear, float zFar)
    {
        Mat4 o;
        o.m[0] = 2.0f / (r - l);
        o.m[5] = 2.0f / (t - b);
        o.m[10] = 1.0f / (zNear - zFar);
        o.m[12] = -(r + l) / (r - l);
        o.m[13] = -(t + b) / (t - b);
        o.m[14] = zNear / (zNear - zFar);
        return o;
    }

    static Mat4 LookAt(const Vec3& eye, const Vec3& target, const Vec3& up)
    {
        Vec3 f = Normalize(target - eye, Vec3(0, 0, -1));
        Vec3 s = Normalize(Cross(f, up), Vec3(1, 0, 0));
        Vec3 u = Cross(s, f);
        Mat4 o;
        o.m[0] = s.x; o.m[4] = s.y; o.m[8] = s.z; o.m[12] = -Dot(s, eye);
        o.m[1] = u.x; o.m[5] = u.y; o.m[9] = u.z; o.m[13] = -Dot(u, eye);
        o.m[2] = -f.x; o.m[6] = -f.y; o.m[10] = -f.z; o.m[14] = Dot(f, eye);
        o.m[3] = 0; o.m[7] = 0; o.m[11] = 0; o.m[15] = 1;
        return o;
    }

    Vec3 TransformPoint(const Vec3& p) const
    {
        float x = m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12];
        float y = m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13];
        float z = m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14];
        float w = m[3] * p.x + m[7] * p.y + m[11] * p.z + m[15];
        return Vec3(x, y, z) / w;
    }
};

inline Mat4 operator*(const Mat4& a, const Mat4& b)
{
    Mat4 o;
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) {
            float v = 0.0f;
            for (int k = 0; k < 4; ++k) v += a.m[k * 4 + r] * b.m[c * 4 + k];
            o.m[c * 4 + r] = v;
        }
    }
    return o;
}

// General 4x4 inverse by cofactors. Returns identity for a singular matrix.
inline Mat4 Inverse(const Mat4& a)
{
    const float* m = a.m;
    float inv[16];
    inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15] + m[9] * m[7] * m[14] + m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
    inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15] - m[8] * m[7] * m[14] - m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
    inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] + m[8] * m[7] * m[13] + m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
    inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14] - m[8] * m[6] * m[13] - m[12] * m[5] * m[10] + m[12] * m[6] * m[9];
    inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15] - m[9] * m[3] * m[14] - m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
    inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] + m[8] * m[3] * m[14] + m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
    inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] - m[8] * m[3] * m[13] - m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
    inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] + m[8] * m[2] * m[13] + m[12] * m[1] * m[10] - m[12] * m[2] * m[9];
    inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] + m[5] * m[3] * m[14] + m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
    inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] - m[4] * m[3] * m[14] - m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
    inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] + m[4] * m[3] * m[13] + m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
    inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] - m[4] * m[2] * m[13] - m[12] * m[1] * m[6] + m[12] * m[2] * m[5];
    inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] - m[5] * m[3] * m[10] - m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
    inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] + m[4] * m[3] * m[10] + m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
    inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] - m[4] * m[3] * m[9] - m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
    inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] + m[4] * m[2] * m[9] + m[8] * m[1] * m[6] - m[8] * m[2] * m[5];

    float det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
    Mat4 o;
    if (std::fabs(det) < 1e-20f) return o;
    float invDet = 1.0f / det;
    for (int i = 0; i < 16; ++i) o.m[i] = inv[i] * invDet;
    return o;
}

struct Transform {
    Vec3 position;
    Quat rotation;
    Vec3 scale = Vec3(1.0f);

    Mat4 ToMatrix() const { return Mat4::FromTRS(position, rotation, scale); }
};

} // namespace ember
