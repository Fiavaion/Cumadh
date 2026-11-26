#include "bake/vector_displacement.h"

#include "core/multires/tangent_frame.h"

#include <cmath>

namespace cumadh::bake {

namespace {

// The relative frame's three columns (U, s N, V).
void relativeBasis(const TargetSample& sample, Vec3& u, Vec3& n, Vec3& v) {
    u = sample.dPdu;
    v = sample.dPdv;
    const float s = std::sqrt(length(cross(u, v)));
    n = normalize(sample.frame.normal) * s;
}

double determinant(Vec3 a, Vec3 b, Vec3 c) {
    return double(a.x) * (double(b.y) * c.z - double(b.z) * c.y) -
           double(b.x) * (double(a.y) * c.z - double(a.z) * c.y) +
           double(c.x) * (double(a.y) * b.z - double(a.z) * b.y);
}

} // namespace

OrthonormalFrame absoluteTangentFrame(const InterpolatedFrame& frame) {
    OrthonormalFrame out;
    out.normal = normalize(frame.normal);
    if (out.normal == Vec3{}) {
        out.normal = {0, 0, 1};
    }
    out.tangent = normalize(frame.tangent - out.normal * dot(out.normal, frame.tangent));
    if (out.tangent == Vec3{}) {
        out.tangent = anyPerpendicular(out.normal);
    }
    out.bitangent = cross(out.normal, out.tangent) * frame.sign;
    return out;
}

Vec3 encodeVectorDisplacement(VectorSpace space, Vec3 d, const TargetSample& sample,
                              const Mat3& objectToWorld) {
    switch (space) {
    case VectorSpace::AbsoluteTangent: {
        const OrthonormalFrame f = absoluteTangentFrame(sample.frame);
        return {dot(d, f.tangent), dot(d, f.normal), dot(d, f.bitangent)};
    }
    case VectorSpace::RelativeTangent: {
        Vec3 u, n, v;
        relativeBasis(sample, u, n, v);
        const double det = determinant(u, n, v);
        if (det == 0.0) {
            return {};
        }
        // Cramer's rule for d = R u + G n + B v.
        return {float(determinant(d, n, v) / det), float(determinant(u, d, v) / det),
                float(determinant(u, n, d) / det)};
    }
    case VectorSpace::Object: return d;
    case VectorSpace::World: return apply(objectToWorld, d);
    }
    return {};
}

Vec3 decodeVectorDisplacement(VectorSpace space, Vec3 value, const TargetSample& sample,
                              const Mat3& objectToWorld) {
    switch (space) {
    case VectorSpace::AbsoluteTangent: {
        const OrthonormalFrame f = absoluteTangentFrame(sample.frame);
        return f.tangent * value.x + f.normal * value.y + f.bitangent * value.z;
    }
    case VectorSpace::RelativeTangent: {
        Vec3 u, n, v;
        relativeBasis(sample, u, n, v);
        return u * value.x + n * value.y + v * value.z;
    }
    case VectorSpace::Object: return value;
    case VectorSpace::World: {
        // Inverse of the linear part, by its adjugate.
        const Mat3& m = objectToWorld;
        const Vec3 c0{m[0], m[3], m[6]};
        const Vec3 c1{m[1], m[4], m[7]};
        const Vec3 c2{m[2], m[5], m[8]};
        const double det = determinant(c0, c1, c2);
        if (det == 0.0) {
            return {};
        }
        return {float(determinant(value, c1, c2) / det), float(determinant(c0, value, c2) / det),
                float(determinant(c0, c1, value) / det)};
    }
    }
    return {};
}

Vec3 decodeCyclesTangent(Vec3 value, const InterpolatedFrame& frame) {
    const Vec3 normal = normalize(frame.normal);
    const Vec3 tangent = frame.tangent;
    const Vec3 bitangent = normalize(cross(normal, tangent)) * frame.sign;
    return tangent * value.x + normal * value.y + bitangent * value.z;
}

} // namespace cumadh::bake
