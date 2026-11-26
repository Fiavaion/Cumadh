#pragma once

// A 4x4 float matrix and a 4-component vector, for cameras and GPU transforms.
//
// Storage is column-major, the layout GLSL expects: element (row r, column c) lives at
// m[c * 4 + r], so the matrix can be copied into a shader push constant unchanged.
// Vectors are columns and are multiplied on the right: clip = projection * view * point.

#include "core/math/vec.h"

namespace cumadh {

struct Vec4 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 0.0f;

    friend bool operator==(const Vec4&, const Vec4&) = default;
};

struct Mat4 {
    float m[16] = {}; // column-major

    static constexpr Mat4 identity() {
        Mat4 r;
        r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
        return r;
    }

    constexpr float at(int row, int column) const { return m[column * 4 + row]; }
    constexpr float& at(int row, int column) { return m[column * 4 + row]; }

    friend bool operator==(const Mat4&, const Mat4&) = default;
};

constexpr Mat4 operator*(const Mat4& a, const Mat4& b) {
    Mat4 r;
    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < 4; ++column) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) {
                sum += a.at(row, k) * b.at(k, column);
            }
            r.at(row, column) = sum;
        }
    }
    return r;
}

constexpr Vec4 operator*(const Mat4& a, Vec4 v) {
    return {a.at(0, 0) * v.x + a.at(0, 1) * v.y + a.at(0, 2) * v.z + a.at(0, 3) * v.w,
            a.at(1, 0) * v.x + a.at(1, 1) * v.y + a.at(1, 2) * v.z + a.at(1, 3) * v.w,
            a.at(2, 0) * v.x + a.at(2, 1) * v.y + a.at(2, 2) * v.z + a.at(2, 3) * v.w,
            a.at(3, 0) * v.x + a.at(3, 1) * v.y + a.at(3, 2) * v.z + a.at(3, 3) * v.w};
}

// Transforms a point (w = 1) and divides by the resulting w.
inline Vec3 transformPoint(const Mat4& a, Vec3 p) {
    const Vec4 r = a * Vec4{p.x, p.y, p.z, 1.0f};
    return Vec3{r.x, r.y, r.z} / r.w;
}

} // namespace cumadh
