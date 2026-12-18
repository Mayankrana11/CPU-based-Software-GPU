/*
 * File: Math.cpp
 *
 * Purpose:
 * Implements matrix construction and multiplication declared in Math.h.
 *
 * Responsibilities:
 * - Construct identity, translation, scaling, Euler rotation, look-at, and
 *   right-handed perspective projection matrices.
 * - Multiply Mat4 * Mat4 and Mat4 * Vec4 in column-major order.
 *
 * Interfaces and dependencies:
 * - Implements sgpu::Mat4 methods declared in include/Math.h.
 *
 * Implementation work belonging here:
 * - Pure CPU floating-point math routines.
 *
 * Work belonging elsewhere:
 * - Vertex attribute interpolation and clipping belong in GPU/Rasterizer.
 *
 * Invariants and conventions:
 * - Column-major layout: m[col * 4 + row].
 * - Right-handed look-at looks down -Z in view space.
 * - perspective() requires fovYRadians > 0, aspect > 0, 0 < nearZ < farZ;
 *   invalid parameters safely fall back to identity to avoid NaN/Inf.
 */

#include "Math.h" // Declares Mat4, Vec3, Vec4, and math helpers.
#include <cstring> // Provides std::memset for zero-initializing matrix storage.

namespace sgpu { // Begin software GPU namespace.

// Construct a 4x4 identity matrix with 1s on the main diagonal.
Mat4 Mat4::identity() {
    Mat4 r{}; // Declare the result matrix.
    std::memset(r.m, 0, sizeof(r.m)); // Zero-fill all 16 float elements.
    r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f; // Set diagonal entries (0,0), (1,1), (2,2), (3,3) to 1.
    return r; // Return the initialized identity matrix.
}

// Construct a 4x4 translation matrix that shifts points by vector t.
Mat4 Mat4::translate(const Vec3& t) {
    Mat4 r = identity(); // Start from the identity matrix so rotation/scale stay unchanged.
    r.at(0, 3) = t.x; // Store X translation offset in column 3, row 0.
    r.at(1, 3) = t.y; // Store Y translation offset in column 3, row 1.
    r.at(2, 3) = t.z; // Store Z translation offset in column 3, row 2.
    return r; // Return the translation matrix.
}

// Construct a 4x4 non-uniform scaling matrix using factors in vector s.
Mat4 Mat4::scale(const Vec3& s) {
    Mat4 r = identity(); // Start from the identity matrix.
    r.at(0, 0) = s.x; // Set X-axis scale factor on the diagonal.
    r.at(1, 1) = s.y; // Set Y-axis scale factor on the diagonal.
    r.at(2, 2) = s.z; // Set Z-axis scale factor on the diagonal.
    return r; // Return the scaling matrix.
}

// Construct a right-handed rotation matrix around the X axis by the given angle in radians.
Mat4 Mat4::rotateX(float radians) {
    Mat4 r = identity(); // Start from identity (X coordinate remains unchanged).
    float c = std::cos(radians); // Precompute cosine of the rotation angle.
    float s = std::sin(radians); // Precompute sine of the rotation angle.
    r.at(1, 1) = c; // Set (row 1, col 1) to cos(theta) for Y-to-Y contribution.
    r.at(1, 2) = -s; // Set (row 1, col 2) to -sin(theta) for Z-to-Y contribution.
    r.at(2, 1) = s; // Set (row 2, col 1) to sin(theta) for Y-to-Z contribution.
    r.at(2, 2) = c; // Set (row 2, col 2) to cos(theta) for Z-to-Z contribution.
    return r; // Return the X-axis rotation matrix.
}

// Construct a right-handed rotation matrix around the Y axis by the given angle in radians.
Mat4 Mat4::rotateY(float radians) {
    Mat4 r = identity(); // Start from identity (Y coordinate remains unchanged).
    float c = std::cos(radians); // Precompute cosine of the rotation angle.
    float s = std::sin(radians); // Precompute sine of the rotation angle.
    r.at(0, 0) = c; // Set (row 0, col 0) to cos(theta) for X-to-X contribution.
    r.at(0, 2) = s; // Set (row 0, col 2) to sin(theta) for Z-to-X contribution.
    r.at(2, 0) = -s; // Set (row 2, col 0) to -sin(theta) for X-to-Z contribution.
    r.at(2, 2) = c; // Set (row 2, col 2) to cos(theta) for Z-to-Z contribution.
    return r; // Return the Y-axis rotation matrix.
}

// Construct a right-handed rotation matrix around the Z axis by the given angle in radians.
Mat4 Mat4::rotateZ(float radians) {
    Mat4 r = identity(); // Start from identity (Z coordinate remains unchanged).
    float c = std::cos(radians); // Precompute cosine of the rotation angle.
    float s = std::sin(radians); // Precompute sine of the rotation angle.
    r.at(0, 0) = c; // Set (row 0, col 0) to cos(theta) for X-to-X contribution.
    r.at(0, 1) = -s; // Set (row 0, col 1) to -sin(theta) for Y-to-X contribution.
    r.at(1, 0) = s; // Set (row 1, col 0) to sin(theta) for X-to-Y contribution.
    r.at(1, 1) = c; // Set (row 1, col 1) to cos(theta) for Y-to-Y contribution.
    return r; // Return the Z-axis rotation matrix.
}

// Construct a right-handed view matrix looking from eye toward target with a world up reference.
Mat4 Mat4::lookAt(const Vec3& eye, const Vec3& target, const Vec3& up) {
    Vec3 f = (target - eye).normalized(); // Compute unit forward vector pointing from eye to target.
    if (f.lengthSq() <= 1e-12f) { // Guard against degenerate input where eye equals target.
        return identity(); // Fall back to identity matrix to avoid undefined basis vectors.
    }
    Vec3 s = f.cross(up).normalized(); // Compute unit right ("side") vector perpendicular to forward and up.
    Vec3 u = s.cross(f); // Recompute orthonormal true camera up vector perpendicular to side and forward.

    Mat4 r = identity(); // Start from identity so bottom row stays [0, 0, 0, 1].
    r.at(0, 0) = s.x;  r.at(0, 1) = s.y;  r.at(0, 2) = s.z;  r.at(0, 3) = -s.dot(eye); // Row 0: camera +X (right) axis and projected eye translation.
    r.at(1, 0) = u.x;  r.at(1, 1) = u.y;  r.at(1, 2) = u.z;  r.at(1, 3) = -u.dot(eye); // Row 1: camera +Y (up) axis and projected eye translation.
    r.at(2, 0) = -f.x; r.at(2, 1) = -f.y; r.at(2, 2) = -f.z; r.at(2, 3) = f.dot(eye); // Row 2: camera +Z (-forward) axis and projected eye translation.
    return r; // Return the completed view matrix.
}

// Construct a right-handed perspective projection matrix mapping view depth [-nearZ, -farZ] to NDC [-1, 1].
Mat4 Mat4::perspective(float fovYRadians, float aspect, float nearZ, float farZ) {
    if (fovYRadians <= 0.0f || aspect <= 0.0f || nearZ <= 0.0f || farZ <= nearZ) { // Validate all projection parameters are strictly valid.
        return identity(); // Fall back to identity to prevent division by zero or NaN/Inf.
    }
    float tanHalfFov = std::tan(fovYRadians * 0.5f); // Compute tangent of half the vertical field of view.
    if (tanHalfFov <= 1e-8f) { // Guard against near-zero FOV causing overflow when inverting.
        return identity(); // Fall back to identity for degenerate FOV angles.
    }

    Mat4 r{}; // Declare the projection matrix.
    std::memset(r.m, 0, sizeof(r.m)); // Zero-fill all 16 entries (including bottom-right m[15]).
    r.at(0, 0) = 1.0f / (aspect * tanHalfFov); // Scale X by inverse aspect ratio and vertical FOV tangent.
    r.at(1, 1) = 1.0f / tanHalfFov; // Scale Y by inverse vertical FOV tangent.
    r.at(2, 2) = -(farZ + nearZ) / (farZ - nearZ); // Set Z scale term for OpenGL-style [-1, 1] NDC depth.
    r.at(2, 3) = -(2.0f * farZ * nearZ) / (farZ - nearZ); // Set Z translation term for non-linear depth mapping.
    r.at(3, 2) = -1.0f; // Copy -z_view into clip-space w for perspective division.
    return r; // Return the perspective projection matrix.
}

// Multiply this 4x4 matrix by rhs in column-major order (r = this * rhs).
Mat4 Mat4::operator*(const Mat4& rhs) const {
    Mat4 r{}; // Declare the product matrix.
    for (int col = 0; col < 4; ++col) { // Iterate over each output column.
        for (int row = 0; row < 4; ++row) { // Iterate over each output row.
            r.m[col * 4 + row] = // Compute dot product of this matrix's row with rhs's column.
                m[0 * 4 + row] * rhs.m[col * 4 + 0] + // Term k = 0.
                m[1 * 4 + row] * rhs.m[col * 4 + 1] + // Term k = 1.
                m[2 * 4 + row] * rhs.m[col * 4 + 2] + // Term k = 2.
                m[3 * 4 + row] * rhs.m[col * 4 + 3]; // Term k = 3.
        }
    }
    return r; // Return the resulting matrix product.
}

// Transform a 4D column vector v by this column-major 4x4 matrix (r = this * v).
Vec4 Mat4::operator*(const Vec4& v) const {
    return { // Return the four dot-product components of the transformed vector.
        m[0] * v.x + m[4] * v.y + m[8]  * v.z + m[12] * v.w, // Row 0 dot v -> output X.
        m[1] * v.x + m[5] * v.y + m[9]  * v.z + m[13] * v.w, // Row 1 dot v -> output Y.
        m[2] * v.x + m[6] * v.y + m[10] * v.z + m[14] * v.w, // Row 2 dot v -> output Z.
        m[3] * v.x + m[7] * v.y + m[11] * v.z + m[15] * v.w // Row 3 dot v -> output W.
    };
}

} // namespace sgpu
