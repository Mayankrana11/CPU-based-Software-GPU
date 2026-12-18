/*
 * File: Rasterizer.cpp
 *
 * Purpose:
 * Implements CPU-side triangle and line rasterization for SoftwareGPU.
 *
 * Responsibilities:
 * - Compute triangle signed area, reject degenerate and culled triangles.
 * - Clamp the triangle bounding box to the intersection of the active viewport
 *   and the framebuffer dimensions.
 * - Evaluate edge functions incrementally across the bounding box at pixel
 *   centers (x + 0.5, y + 0.5).
 * - Perform early-Z depth testing before fragment shading.
 * - Interpolate vertex attributes with perspective correction via 1/w.
 * - Write surviving pixels and depths into the framebuffer.
 * - Render Bresenham wireframe lines for debug visualization.
 *
 * Interfaces and dependencies:
 * - Implements sgpu::Rasterizer declared in include/Rasterizer.h.
 *
 * Implementation work belonging here:
 * - Pure CPU scan conversion algorithms.
 *
 * Work belonging elsewhere:
 * - Clip-space clipping and viewport projection live in src/gpu/GPU.cpp.
 *
 * Invariants:
 * - Screen space is Y-down: edge(a, b, c) = (b.x - a.x)*(c.y - a.y) -
 *   (b.y - a.y)*(c.x - a.x). CCW front-facing triangles have negative area.
 * - If area is negative, edge signs are normalized by swapping v1/v2 so all
 *   interior coverage tests use w >= 0 uniformly.
 * - Degenerate triangles (|area| < 1e-5) are safely skipped with no division
 *   by zero.
 */

#include "Rasterizer.h"
#include <algorithm>
#include <cmath>
#include <cstddef>

namespace sgpu {

namespace {

inline float edgeFunction(float ax, float ay, float bx, float by, float cx, float cy) {
    return (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
}

} // namespace

void Rasterizer::drawTriangle(Framebuffer& fb,
                              const Viewport& vp,
                              const ScreenVertex& in0,
                              const ScreenVertex& in1,
                              const ScreenVertex& in2,
                              const RasterState& state,
                              const Uniforms& uniforms,
                              FragmentShaderFn fragmentShader) const {
    const int fbW = fb.getWidth();
    const int fbH = fb.getHeight();
    if (fbW <= 0 || fbH <= 0 || !fragmentShader) return;

    const int clipX0 = std::max(0, vp.x);
    const int clipY0 = std::max(0, vp.y);
    const int clipX1 = std::min(fbW, vp.x + vp.width);
    const int clipY1 = std::min(fbH, vp.y + vp.height);
    if (clipX0 >= clipX1 || clipY0 >= clipY1) return;

    ScreenVertex v0 = in0;
    ScreenVertex v1 = in1;
    ScreenVertex v2 = in2;

    float area = edgeFunction(v0.x, v0.y, v1.x, v1.y, v2.x, v2.y);
    if (std::fabs(area) < 1e-5f) {
        return; // Degenerate triangle
    }

    // In Y-down screen space, CCW (front-facing) produces area < 0.
    if (state.cullMode == CullMode::Back && area > 0.0f) {
        return;
    }
    if (state.cullMode == CullMode::Front && area < 0.0f) {
        return;
    }

    if (area < 0.0f) {
        std::swap(v1, v2);
        area = -area;
    }

    if (state.wireframe) {
        drawLine(fb, vp, static_cast<int>(std::lround(v0.x)), static_cast<int>(std::lround(v0.y)),
                 static_cast<int>(std::lround(v1.x)), static_cast<int>(std::lround(v1.y)), state.wireframeColor);
        drawLine(fb, vp, static_cast<int>(std::lround(v1.x)), static_cast<int>(std::lround(v1.y)),
                 static_cast<int>(std::lround(v2.x)), static_cast<int>(std::lround(v2.y)), state.wireframeColor);
        drawLine(fb, vp, static_cast<int>(std::lround(v2.x)), static_cast<int>(std::lround(v2.y)),
                 static_cast<int>(std::lround(v0.x)), static_cast<int>(std::lround(v0.y)), state.wireframeColor);
        return;
    }

    int minX = static_cast<int>(std::floor(std::min({v0.x, v1.x, v2.x})));
    int minY = static_cast<int>(std::floor(std::min({v0.y, v1.y, v2.y})));
    int maxX = static_cast<int>(std::ceil(std::max({v0.x, v1.x, v2.x})));
    int maxY = static_cast<int>(std::ceil(std::max({v0.y, v1.y, v2.y})));

    minX = std::max(minX, clipX0);
    minY = std::max(minY, clipY0);
    maxX = std::min(maxX, clipX1 - 1);
    maxY = std::min(maxY, clipY1 - 1);

    if (minX > maxX || minY > maxY) return;

    const float invArea = 1.0f / area;

    // Edge equation increments for stepping +1 in X and +1 in Y.
    const float a01 = v1.y - v2.y;
    const float b01 = v2.x - v1.x;
    const float a12 = v2.y - v0.y;
    const float b12 = v0.x - v2.x;
    const float a20 = v0.y - v1.y;
    const float b20 = v1.x - v0.x;

    // Notice: edgeFunction(a, b, p) = (b.x - a.x)*(p.y - a.y) - (b.y - a.y)*(p.x - a.x)
    // dE/dx = -(b.y - a.y) = a.y - b.y; dE/dy = (b.x - a.x).
    const float startX = static_cast<float>(minX) + 0.5f;
    const float startY = static_cast<float>(minY) + 0.5f;

    float w0Row = edgeFunction(v1.x, v1.y, v2.x, v2.y, startX, startY);
    float w1Row = edgeFunction(v2.x, v2.y, v0.x, v0.y, startX, startY);
    float w2Row = edgeFunction(v0.x, v0.y, v1.x, v1.y, startX, startY);

    // Pre-multiply attributes by 1/w for perspective-correct interpolation.
    const float u0 = v0.uv.x * v0.invW, v0t = v0.uv.y * v0.invW;
    const float u1 = v1.uv.x * v1.invW, v1t = v1.uv.y * v1.invW;
    const float u2 = v2.uv.x * v2.invW, v2t = v2.uv.y * v2.invW;

    const float r0 = v0.color.x * v0.invW, g0 = v0.color.y * v0.invW, b0 = v0.color.z * v0.invW, al0 = v0.color.w * v0.invW;
    const float r1 = v1.color.x * v1.invW, g1 = v1.color.y * v1.invW, b1 = v1.color.z * v1.invW, al1 = v1.color.w * v1.invW;
    const float r2 = v2.color.x * v2.invW, g2 = v2.color.y * v2.invW, b2 = v2.color.z * v2.invW, al2 = v2.color.w * v2.invW;

    const float l0 = v0.light * v0.invW;
    const float l1 = v1.light * v1.invW;
    const float l2 = v2.light * v2.invW;

    // Normalize steps by invArea once to get barycentric deltas directly.
    const float dx0 = a01 * invArea, dy0 = b01 * invArea;
    const float dx1 = a12 * invArea, dy1 = b12 * invArea;
    const float dx2 = a20 * invArea, dy2 = b20 * invArea;

    w0Row *= invArea;
    w1Row *= invArea;
    w2Row *= invArea;

    // Slight positive epsilon avoids hairline cracks between adjacent DOOM quads.
    constexpr float EDGE_EPS = -1e-5f;

    uint32_t* colorBuf = fb.getMutableData();
    float* depthBuf = fb.getMutableDepthData();

    for (int y = minY; y <= maxY; ++y) {
        float w0 = w0Row;
        float w1 = w1Row;
        float w2 = w2Row;
        size_t rowOffset = static_cast<size_t>(y) * static_cast<size_t>(fbW) + static_cast<size_t>(minX);

        for (int x = minX; x <= maxX; ++x, ++rowOffset) {
            if (w0 >= EDGE_EPS && w1 >= EDGE_EPS && w2 >= EDGE_EPS) {
                const float depth = w0 * v0.depth + w1 * v1.depth + w2 * v2.depth;

                if (state.depthTest && depth >= depthBuf[rowOffset]) {
                    w0 += dx0;
                    w1 += dx1;
                    w2 += dx2;
                    continue;
                }

                const float invW = w0 * v0.invW + w1 * v1.invW + w2 * v2.invW;
                if (invW > 1e-8f) {
                    const float w = 1.0f / invW;

                    Fragment frag;
                    frag.x = x;
                    frag.y = y;
                    frag.depth = depth;
                    frag.viewDist = w;
                    frag.uv.x = (w0 * u0 + w1 * u1 + w2 * u2) * w;
                    frag.uv.y = (w0 * v0t + w1 * v1t + w2 * v2t) * w;
                    frag.color.x = (w0 * r0 + w1 * r1 + w2 * r2) * w;
                    frag.color.y = (w0 * g0 + w1 * g1 + w2 * g2) * w;
                    frag.color.z = (w0 * b0 + w1 * b1 + w2 * b2) * w;
                    frag.color.w = (w0 * al0 + w1 * al1 + w2 * al2) * w;
                    frag.light = (w0 * l0 + w1 * l1 + w2 * l2) * w;

                    uint32_t outColor = 0;
                    if (fragmentShader(frag, uniforms, outColor)) {
                        colorBuf[rowOffset] = outColor;
                        if (state.depthWrite) {
                            depthBuf[rowOffset] = depth;
                        }
                    }
                }
            }
            w0 += dx0;
            w1 += dx1;
            w2 += dx2;
        }
        w0Row += dy0;
        w1Row += dy1;
        w2Row += dy2;
    }
}

void Rasterizer::drawLine(Framebuffer& fb,
                          const Viewport& vp,
                          int x0, int y0,
                          int x1, int y1,
                          uint32_t colour) const {
    const int clipX0 = std::max(0, vp.x);
    const int clipY0 = std::max(0, vp.y);
    const int clipX1 = std::min(fb.getWidth(), vp.x + vp.width);
    const int clipY1 = std::min(fb.getHeight(), vp.y + vp.height);
    if (clipX0 >= clipX1 || clipY0 >= clipY1) return;

    int dx = std::abs(x1 - x0);
    int sx = (x0 < x1) ? 1 : -1;
    int dy = -std::abs(y1 - y0);
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;

    uint32_t* data = fb.getMutableData();
    const int fbW = fb.getWidth();

    for (;;) {
        if (x0 >= clipX0 && x0 < clipX1 && y0 >= clipY0 && y0 < clipY1) {
            data[static_cast<size_t>(y0) * static_cast<size_t>(fbW) + static_cast<size_t>(x0)] = colour;
        }
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

} // namespace sgpu
