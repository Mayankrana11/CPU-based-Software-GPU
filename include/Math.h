/*
 * File: Math.h
 *
 * Purpose:
 * Declares CPU-side linear algebra types and transformation helpers used by
 * the SoftwareGPU rendering pipeline.
 *
 * Responsibilities:
 * - Provide Vec2, Vec3, Vec4, and Mat4 value types with standard arithmetic.
 * - Provide vector dot/cross products, length, normalization, and lerp.
 * - Provide translation, rotation, scaling, look-at, and perspective matrices.
 * - Provide scalar clamp and angle conversion helpers.
 *
 * Interfaces and dependencies:
 * - Depends only on standard C++ headers (<cmath>, <cstddef>).
 * - Independent of SDL2 and DOOM engine headers.
 *
 * Implementation work belonging here:
 * - Lightweight inline vector arithmetic and declarations for matrix builders.
 * - Non-trivial matrix math lives in src/math/Math.cpp.
 *
 * Work belonging elsewhere:
 * - Clipping, viewport mapping, and rasterization belong in GPU/Rasterizer.
 *
 * Invariants and conventions:
 * - Coordinate system: right-handed (+X right, +Y up, -Z forward in view space).
 * - Matrix storage: column-major (m[col * 4 + row]), multiplying column vectors
 *   on the right: v_out = M * v_in.
 * - Perspective projection maps camera-space [-near, -far] to clip-space NDC
 *   depth z in [-1, 1] (z_ndc = -1 at near plane, +1 at far plane).
 */

// Ensure this header is only included once per translation unit.
#pragma once

// Standard math functions such as std::sqrt.
#include <cmath>
// Standard size_t and pointer-difference types.
#include <cstddef>

// SoftwareGPU core namespace.
namespace sgpu {

// Mathematical constant pi in single-precision float.
constexpr float PI = 3.14159265358979323846f;
// Full circle constant 2 * pi in radians.
constexpr float TWO_PI = 6.28318530717958647692f;
// Multiplier that converts degrees to radians.
constexpr float DEG_TO_RAD = PI / 180.0f;

// Restricts scalar v to the inclusive range [lo, hi].
inline float clampf(float v, float lo, float hi) {
    // Return lo if below minimum, hi if above maximum, otherwise v unchanged.
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

// Linearly interpolates between a (at t = 0) and b (at t = 1).
inline float lerpf(float a, float b, float t) {
    // Compute a + t * (b - a) to blend from a toward b.
    return a + (b - a) * t;
}

// Two-component 2D floating-point vector (positions, UVs, screen coords).
struct Vec2 {
    // Horizontal (X) component, defaulting to 0.
    float x = 0.0f;
    // Vertical (Y) component, defaulting to 0.
    float y = 0.0f;

    // Default constructor yielding the zero vector (0, 0).
    constexpr Vec2() = default;
    // Construct a 2D vector from explicit x and y components.
    constexpr Vec2(float x_, float y_) : x(x_), y(y_) {}

    // Component-wise vector addition.
    Vec2 operator+(const Vec2& o) const { return {x + o.x, y + o.y}; }
    // Component-wise vector subtraction.
    Vec2 operator-(const Vec2& o) const { return {x - o.x, y - o.y}; }
    // Uniform scaling by a scalar multiplier.
    Vec2 operator*(float s) const { return {x * s, y * s}; }
    // Uniform division by a scalar divisor.
    Vec2 operator/(float s) const { return {x / s, y / s}; }
    // In-place component-wise addition, returning a reference to this vector.
    Vec2& operator+=(const Vec2& o) { x += o.x; y += o.y; return *this; }
    // In-place component-wise subtraction, returning a reference to this vector.
    Vec2& operator-=(const Vec2& o) { x -= o.x; y -= o.y; return *this; }

    // 2D dot (inner) product.
    float dot(const Vec2& o) const { return x * o.x + y * o.y; }
    // 2D scalar cross product (signed area of the parallelogram formed with o).
    float cross(const Vec2& o) const { return x * o.y - y * o.x; }
    // Squared Euclidean length (avoids the square root cost).
    float lengthSq() const { return x * x + y * y; }
    // Euclidean length (magnitude) of the vector.
    float length() const { return std::sqrt(lengthSq()); }
}; // struct Vec2

// Three-component 3D floating-point vector (positions, directions, normals).
struct Vec3 {
    // X axis component, defaulting to 0.
    float x = 0.0f;
    // Y axis component, defaulting to 0.
    float y = 0.0f;
    // Z axis component, defaulting to 0.
    float z = 0.0f;

    // Default constructor yielding the zero vector (0, 0, 0).
    constexpr Vec3() = default;
    // Construct a 3D vector from explicit x, y, and z components.
    constexpr Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}

    // Component-wise vector addition.
    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    // Component-wise vector subtraction.
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    // Unary negation reversing the vector direction.
    Vec3 operator-() const { return {-x, -y, -z}; }
    // Uniform scaling by a scalar multiplier.
    Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
    // Uniform division by a scalar divisor.
    Vec3 operator/(float s) const { return {x / s, y / s, z / s}; }
    // In-place component-wise addition, returning a reference to this vector.
    Vec3& operator+=(const Vec3& o) { x += o.x; y += o.y; z += o.z; return *this; }
    // In-place component-wise subtraction, returning a reference to this vector.
    Vec3& operator-=(const Vec3& o) { x -= o.x; y -= o.y; z -= o.z; return *this; }

    // 3D dot (inner) product.
    float dot(const Vec3& o) const { return x * o.x + y * o.y + z * o.z; }
    // Right-handed 3D cross product perpendicular to both this vector and o.
    Vec3 cross(const Vec3& o) const {
        // Compute each orthogonal component from the 2x2 sub-determinants.
        return {
            // Resulting X component.
            y * o.z - z * o.y,
            // Resulting Y component.
            z * o.x - x * o.z,
            // Resulting Z component.
            x * o.y - y * o.x
        };
    }
    // Squared Euclidean length (avoids the square root cost).
    float lengthSq() const { return x * x + y * y + z * z; }
    // Euclidean length (magnitude) of the vector.
    float length() const { return std::sqrt(lengthSq()); }
    // Returns a unit-length copy of this vector, or zero if degenerate.
    Vec3 normalized() const {
        // Compute current magnitude.
        float len = length();
        // Guard against division by zero for near-zero vectors.
        if (len <= 1e-8f) return {0.0f, 0.0f, 0.0f};
        // Divide each component by the length to normalize.
        return {x / len, y / len, z / len};
    }
}; // struct Vec3

// Four-component homogeneous vector (clip positions, RGBA colors).
struct Vec4 {
    // X (or red) component, defaulting to 0.
    float x = 0.0f;
    // Y (or green) component, defaulting to 0.
    float y = 0.0f;
    // Z (or blue) component, defaulting to 0.
    float z = 0.0f;
    // W (or alpha) component, defaulting to 1 for a homogeneous point.
    float w = 1.0f;

    // Default constructor yielding (0, 0, 0, 1).
    constexpr Vec4() = default;
    // Construct a 4D vector from explicit x, y, z, and w components.
    constexpr Vec4(float x_, float y_, float z_, float w_)
        : x(x_), y(y_), z(z_), w(w_) {} // Initialize all four lanes directly.
    // Promote a 3D vector to 4D by appending an explicit w component.
    constexpr Vec4(const Vec3& v, float w_) : x(v.x), y(v.y), z(v.z), w(w_) {}

    // Component-wise vector addition.
    Vec4 operator+(const Vec4& o) const { return {x + o.x, y + o.y, z + o.z, w + o.w}; }
    // Component-wise vector subtraction.
    Vec4 operator-(const Vec4& o) const { return {x - o.x, y - o.y, z - o.z, w - o.w}; }
    // Uniform scaling by a scalar multiplier.
    Vec4 operator*(float s) const { return {x * s, y * s, z * s, w * s}; }

    // Swizzle helper extracting the leading (x, y, z) components as a Vec3.
    Vec3 xyz() const { return {x, y, z}; }
}; // struct Vec4

// Column-major 4x4 transformation matrix (defaults to identity).
struct Mat4 {
    // Column-major: element at (row, col) is m[col * 4 + row].
    float m[16] = {
        1, 0, 0, 0, // Column 0 (X basis vector)
        0, 1, 0, 0, // Column 1 (Y basis vector)
        0, 0, 1, 0, // Column 2 (Z basis vector)
        0, 0, 0, 1  // Column 3 (translation / homogeneous column)
    };

    // Mutable element accessor by (row, col) using column-major indexing.
    float& at(int row, int col) { return m[col * 4 + row]; }
    // Read-only element accessor by (row, col) using column-major indexing.
    float at(int row, int col) const { return m[col * 4 + row]; }

    // Returns the 4x4 identity matrix.
    static Mat4 identity();
    // Builds a translation matrix shifting points by offset t.
    static Mat4 translate(const Vec3& t);
    // Builds a non-uniform scaling matrix with per-axis factors s.
    static Mat4 scale(const Vec3& s);
    // Builds a rotation matrix around the X axis by radians.
    static Mat4 rotateX(float radians);
    // Builds a rotation matrix around the Y axis by radians.
    static Mat4 rotateY(float radians);
    // Builds a rotation matrix around the Z axis by radians.
    static Mat4 rotateZ(float radians);
    // Builds a right-handed view matrix looking from eye toward target with up vector.
    static Mat4 lookAt(const Vec3& eye, const Vec3& target, const Vec3& up);
    // Builds a right-handed perspective projection matrix mapping depth to [-1, 1].
    static Mat4 perspective(float fovYRadians, float aspect, float nearZ, float farZ);

    // Matrix-matrix multiplication returning (*this) * rhs.
    Mat4 operator*(const Mat4& rhs) const;
    // Matrix-column-vector multiplication transforming v by (*this).
    Vec4 operator*(const Vec4& v) const;
}; // struct Mat4

} // namespace sgpu
