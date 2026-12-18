/*
 * File: GPU.cpp
 *
 * Purpose:
 * Implements the SoftwareGPU geometry pipeline stages: vertex shading,
 * 6-plane homogeneous clip-space clipping, perspective division, viewport
 * transformation, and hand-off to Rasterizer.
 *
 * Responsibilities:
 * - Run the vertex shader on each submitted triangle vertex.
 * - Perform trivial accept / trivial reject using clip-space outcodes.
 * - Clip straddling triangles against the 6 frustum planes using
 *   Sutherland-Hodgman polygon clipping.
 * - Convert surviving clip vertices to ScreenVertex via perspective divide
 *   and viewport transform, then fan them into Rasterizer::drawTriangle.
 * - Provide a 2D textured quad helper that runs through the same rasterizer.
 *
 * Interfaces and dependencies:
 * - Implements sgpu::GPU declared in include/GPU.h.
 *
 * Implementation work belonging here:
 * - Pipeline orchestration and clip-space math.
 *
 * Work belonging elsewhere:
 * - Barycentric pixel coverage belongs in Rasterizer.cpp.
 *
 * Invariants:
 * - Homogeneous clip volume: -w <= x <= w, -w <= y <= w, -w <= z <= w, with
 *   w >= CLIP_W_EPS enforced during near-plane clipping so perspective divide
 *   never divides by zero or projects behind-the-camera points.
 * - A triangle clipped against 6 planes can yield at most 9 vertices; we use
 *   small fixed-size stack arrays (capacity 12) to avoid heap allocations.
 */

#include "GPU.h"
#include <array>
#include <cmath>

namespace sgpu {

namespace {

constexpr float CLIP_W_EPS = 1e-4f;
constexpr int MAX_CLIP_VERTS = 12;

enum Outcode : uint8_t {
    OUT_NONE   = 0,
    OUT_LEFT   = 1 << 0,
    OUT_RIGHT  = 1 << 1,
    OUT_BOTTOM = 1 << 2,
    OUT_TOP    = 1 << 3,
    OUT_NEAR   = 1 << 4,
    OUT_FAR    = 1 << 5
};

inline uint8_t computeOutcode(const Vec4& p) {
    uint8_t code = OUT_NONE;
    if (p.w < CLIP_W_EPS || p.z < -p.w) code |= OUT_NEAR;
    if (p.z > p.w)  code |= OUT_FAR;
    if (p.x < -p.w) code |= OUT_LEFT;
    if (p.x > p.w)  code |= OUT_RIGHT;
    if (p.y < -p.w) code |= OUT_BOTTOM;
    if (p.y > p.w)  code |= OUT_TOP;
    return code;
}

inline float planeDist(int plane, const Vec4& p) {
    switch (plane) {
        case 0: return p.w + p.z;             // Near:   z >= -w
        case 1: return p.w - CLIP_W_EPS;      // Guard:  w >= eps
        case 2: return p.w - p.z;             // Far:    z <= w
        case 3: return p.w + p.x;             // Left:   x >= -w
        case 4: return p.w - p.x;             // Right:  x <= w
        case 5: return p.w + p.y;             // Bottom: y >= -w
        case 6: return p.w - p.y;             // Top:    y <= w
        default: return 1.0f;
    }
}

int clipPolygonAgainstPlane(const ClipVertex* inVerts, int inCount,
                            ClipVertex* outVerts, int plane) {
    if (inCount < 3) return 0;
    int outCount = 0;

    ClipVertex prev = inVerts[inCount - 1];
    float prevDist = planeDist(plane, prev.clipPos);

    for (int i = 0; i < inCount; ++i) {
        const ClipVertex& curr = inVerts[i];
        float currDist = planeDist(plane, curr.clipPos);

        const bool prevInside = (prevDist >= 0.0f);
        const bool currInside = (currDist >= 0.0f);

        if (currInside != prevInside) {
            float denom = prevDist - currDist;
            if (std::fabs(denom) > 1e-8f && outCount < MAX_CLIP_VERTS) {
                float t = clampf(prevDist / denom, 0.0f, 1.0f);
                outVerts[outCount++] = ClipVertex::lerp(prev, curr, t);
            }
        }
        if (currInside && outCount < MAX_CLIP_VERTS) {
            outVerts[outCount++] = curr;
        }

        prev = curr;
        prevDist = currDist;
    }
    return outCount;
}

} // namespace

GPU::GPU(int width, int height)
    : m_framebuffer(width, height),
      m_viewport{0, 0, width, height} {}

void GPU::clear(uint32_t colour, float depth) {
    m_framebuffer.clear(colour, depth);
}

void GPU::clearRect(int x, int y, int w, int h, uint32_t colour, float depth) {
    m_framebuffer.clearRect(x, y, w, h, colour, depth);
}

void GPU::clearDepth(float depth) {
    m_framebuffer.clearDepth(depth);
}

void GPU::setViewport(int x, int y, int width, int height) {
    m_viewport = {x, y, width, height};
}

ScreenVertex GPU::toScreen(const ClipVertex& cv) const {
    const float w = (cv.clipPos.w > CLIP_W_EPS) ? cv.clipPos.w : CLIP_W_EPS;
    const float invW = 1.0f / w;
    const float ndcX = cv.clipPos.x * invW;
    const float ndcY = cv.clipPos.y * invW;
    const float ndcZ = cv.clipPos.z * invW;

    ScreenVertex sv;
    sv.x = static_cast<float>(m_viewport.x) + (ndcX + 1.0f) * 0.5f * static_cast<float>(m_viewport.width);
    sv.y = static_cast<float>(m_viewport.y) + (1.0f - ndcY) * 0.5f * static_cast<float>(m_viewport.height);
    sv.depth = clampf(ndcZ * 0.5f + 0.5f, 0.0f, 1.0f);
    sv.invW = invW;
    sv.uv = cv.uv;
    sv.color = cv.color;
    sv.light = cv.light;
    return sv;
}

void GPU::drawTriangle(const Vertex& v0, const Vertex& v1, const Vertex& v2) {
    ++m_stats.trianglesSubmitted;

    ClipVertex c0 = m_vertexShader(v0, m_uniforms);
    ClipVertex c1 = m_vertexShader(v1, m_uniforms);
    ClipVertex c2 = m_vertexShader(v2, m_uniforms);

    const uint8_t o0 = computeOutcode(c0.clipPos);
    const uint8_t o1 = computeOutcode(c1.clipPos);
    const uint8_t o2 = computeOutcode(c2.clipPos);

    // Trivial reject: all three vertices outside the same frustum plane.
    if ((o0 & o1 & o2) != 0) {
        ++m_stats.trianglesClippedOut;
        return;
    }

    // Trivial accept: all three vertices inside the frustum.
    if ((o0 | o1 | o2) == 0) {
        ScreenVertex s0 = toScreen(c0);
        ScreenVertex s1 = toScreen(c1);
        ScreenVertex s2 = toScreen(c2);
        m_rasterizer.drawTriangle(m_framebuffer, m_viewport, s0, s1, s2, m_state, m_uniforms, m_fragmentShader);
        ++m_stats.trianglesRasterized;
        return;
    }

    std::array<ClipVertex, MAX_CLIP_VERTS> bufA{};
    std::array<ClipVertex, MAX_CLIP_VERTS> bufB{};
    bufA[0] = c0;
    bufA[1] = c1;
    bufA[2] = c2;
    int count = 3;

    const uint8_t anyOut = o0 | o1 | o2;
    // Clip only against planes that at least one vertex violates (always checking near/w first).
    if (anyOut & OUT_NEAR) {
        count = clipPolygonAgainstPlane(bufA.data(), count, bufB.data(), 0);
        count = clipPolygonAgainstPlane(bufB.data(), count, bufA.data(), 1);
    }
    if (count >= 3 && (anyOut & OUT_FAR)) {
        count = clipPolygonAgainstPlane(bufA.data(), count, bufB.data(), 2);
        bufA = bufB;
    }
    if (count >= 3 && (anyOut & OUT_LEFT)) {
        count = clipPolygonAgainstPlane(bufA.data(), count, bufB.data(), 3);
        bufA = bufB;
    }
    if (count >= 3 && (anyOut & OUT_RIGHT)) {
        count = clipPolygonAgainstPlane(bufA.data(), count, bufB.data(), 4);
        bufA = bufB;
    }
    if (count >= 3 && (anyOut & OUT_BOTTOM)) {
        count = clipPolygonAgainstPlane(bufA.data(), count, bufB.data(), 5);
        bufA = bufB;
    }
    if (count >= 3 && (anyOut & OUT_TOP)) {
        count = clipPolygonAgainstPlane(bufA.data(), count, bufB.data(), 6);
        bufA = bufB;
    }

    if (count < 3) {
        ++m_stats.trianglesClippedOut;
        return;
    }

    ScreenVertex first = toScreen(bufA[0]);
    for (int i = 1; i + 1 < count; ++i) {
        ScreenVertex s1 = toScreen(bufA[i]);
        ScreenVertex s2 = toScreen(bufA[i + 1]);
        m_rasterizer.drawTriangle(m_framebuffer, m_viewport, first, s1, s2, m_state, m_uniforms, m_fragmentShader);
        ++m_stats.trianglesRasterized;
    }
}

void GPU::drawQuad(const Vertex& v0, const Vertex& v1, const Vertex& v2, const Vertex& v3) {
    drawTriangle(v0, v1, v2);
    drawTriangle(v0, v2, v3);
}

void GPU::drawTexturedQuad2D(const RgbaTexture& tex, int x, int y, int w, int h) {
    if (tex.empty() || w <= 0 || h <= 0) return;

    const float fx0 = static_cast<float>(x);
    const float fy0 = static_cast<float>(y);
    const float fx1 = static_cast<float>(x + w);
    const float fy1 = static_cast<float>(y + h);

    ScreenVertex s0{fx0, fy0, 0.0f, 1.0f, {0.0f, 0.0f}, {1, 1, 1, 1}, 1.0f};
    ScreenVertex s1{fx0, fy1, 0.0f, 1.0f, {0.0f, 1.0f}, {1, 1, 1, 1}, 1.0f};
    ScreenVertex s2{fx1, fy1, 0.0f, 1.0f, {1.0f, 1.0f}, {1, 1, 1, 1}, 1.0f};
    ScreenVertex s3{fx1, fy0, 0.0f, 1.0f, {1.0f, 0.0f}, {1, 1, 1, 1}, 1.0f};

    RasterState st;
    st.depthTest = false;
    st.depthWrite = false;
    st.cullMode = CullMode::None;
    st.wireframe = false;

    Uniforms u;
    u.rgbaTex = &tex;
    u.wrapUV = false;
    u.fullBright = true;

    Viewport fullVp{0, 0, m_framebuffer.getWidth(), m_framebuffer.getHeight()};
    m_rasterizer.drawTriangle(m_framebuffer, fullVp, s0, s1, s2, st, u, defaultFragmentShader);
    m_rasterizer.drawTriangle(m_framebuffer, fullVp, s0, s2, s3, st, u, defaultFragmentShader);
}

} // namespace sgpu
