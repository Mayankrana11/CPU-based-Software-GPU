/*
 * File: DoomBridge.cpp
 *
 * Purpose:
 * Implements the C++17 half of the DOOM-to-SoftwareGPU integration:
 * - Supplies doomgeneric's platform callbacks (DG_Init, DG_DrawFrame,
 *   DG_SleepMs, DG_GetTicksMs, DG_GetKey, DG_SetWindowTitle) via Window.
 * - Triangulates DOOM sectors (including concave rooms and interior pillar
 *   holes) once per map load using loop chaining, hole bridging, and ear clipping.
 * - Caches decoded DOOM wall textures, flats, and sprite patches in
 *   IndexedTexture objects.
 * - Renders the live 3D DOOM scene (sky, opaque walls/floors/ceilings, masked
 *   midtextures, and billboarded sprites) through sgpu::GPU on the CPU.
 * - Composites DOOM's 2D overlays (weapon, status bar, HUD, menus, wipes) into
 *   SoftwareGPU's Framebuffer and presents via SDL2.
 *
 * Responsibilities:
 * - Own the active sgpu::GPU, Window, texture caches, sector meshes, and input
 *   key queue for the DOOM runtime.
 * - Provide debug view toggles (wireframe, depth buffer, renderer comparison)
 *   and optional PPM screenshot capture for automated visual verification.
 *
 * Interfaces and dependencies:
 * - Implements functions declared in include/DoomBridge.h and doomgeneric.h.
 * - Depends on GPU.h, Window.h, Texture.h, Math.h, SDL_keycode.h (for mapping
 *   SDL keys to doomkeys.h codes).
 *
 * Implementation work belonging here:
 * - Scene submission, sector triangulation, sky backdrop, and 2D/3D compositing.
 *
 * Work belonging elsewhere:
 * - Triangle clipping and scan conversion live in GPU.cpp and Rasterizer.cpp.
 * - DOOM struct extraction lives in doom_hooks.c.
 *
 * Invariants:
 * - DOOM coordinates (X east, Y north, Z up) are mapped into right-handed camera
 *   space (+X right, +Y up, -Z forward) via Mat4::lookAt.
 * - When a 3D frame was rendered, pixels inside the viewport where DOOM's
 *   I_VideoBuffer equals SGPU_OVERLAY_SENTINEL retain the 640x400 SoftwareGPU
 *   3D colour; all other pixels show DOOM's 2D overlay.
 * - When no 3D frame was rendered (title screen, intermission, automap, wipe),
 *   DG_ScreenBuffer is drawn through GPU::drawTexturedQuad2D.
 */

// Bridge header declaring C and C++ integration interfaces and constants.
#include "DoomBridge.h"
// Core SoftwareGPU rasterizer interface (GPU, Uniforms, RasterState, Vertex).
#include "GPU.h"
// Math primitives and helpers (Vec3, Vec4, Mat4, TWO_PI, clampf, packARGB).
#include "Math.h"
// Texture container classes (IndexedTexture, RgbaTexture).
#include "Texture.h"
// SDL2 window wrapper for display presentation, timing, and event polling.
#include "Window.h"

// SDL2 virtual keycode definitions used to translate host keys to DOOM keys.
#include <SDL_keycode.h>

// Import C-linkage doomgeneric headers without C++ name mangling.
extern "C" {
// Platform callback declarations and DG_ScreenBuffer pointer.
#include "doomgeneric.h"
// DOOM key code constants (KEY_UPARROW, KEY_FIRE, KEY_USE, etc.).
#include "doomkeys.h"
}

// Standard algorithms (std::min, std::max, std::sort, std::reverse, std::copy).
#include <algorithm>
// Fixed-size array container (used for palette and circular key queue).
#include <array>
// Math routines (std::cos, std::sin, std::atan, std::atan2, std::fabs, std::pow, std::llround).
#include <cmath>
// Fixed-width integer types (uint8_t, uint16_t, int32_t, uint32_t, int64_t).
#include <cstdint>
// File output stream used to write binary PPM debug screenshots.
#include <fstream>
// Standard console streams for triangulation logs and error messages.
#include <iostream>
// Numeric limits for sentinel distances and AABB initialization.
#include <limits>
// Smart pointer ownership (std::unique_ptr) for the sgpu::GPU instance.
#include <memory>
// Standard string type for window titles and capture file paths.
#include <string>
// Hash map container for vertex welding, adjacency lists, and texture caches.
#include <unordered_map>
// Pair and move semantics utilities (std::pair, std::move).
#include <utility>
// Dynamic contiguous array container for meshes, polygons, and per-frame lists.
#include <vector>

// Internal implementation helpers kept private to this translation unit.
namespace {

// ---------------------------------------------------------------------------
// 2D Sector Triangulation (edge chaining + hole bridging + ear clipping)
// ---------------------------------------------------------------------------

// Simple 2D point in DOOM's horizontal map plane (X east, Y north).
struct Pt2 {
    // Horizontal X coordinate in map units.
    float x = 0.0f;
    // Horizontal Y coordinate in map units.
    float y = 0.0f;
};

// Directed edge referencing two welded vertex indices in a vertex pool.
struct RawEdge {
    // Index of the starting vertex of the directed edge.
    int a = 0;
    // Index of the ending vertex of the directed edge.
    int b = 0;
};

// Single 2D triangle belonging to a triangulated sector floor/ceiling mesh.
struct SectorTri {
    // Three triangle corners wound counter-clockwise in the XY plane.
    Pt2 p0, p1, p2;
};

// Cached triangulated 2D mesh and bounding box for one DOOM sector.
struct SectorMesh {
    // List of counter-clockwise 2D triangles covering the sector interior.
    std::vector<SectorTri> tris;
    // Axis-aligned 2D bounding box extremes used for quick near-plane culling.
    float minX = 0.0f, minY = 0.0f, maxX = 0.0f, maxY = 0.0f;
    // True once triangulation produced at least one valid triangle.
    bool valid = false;
};

// Compute the 2D signed cross product (b - a) x (c - a); positive means CCW turn.
inline float cross2(const Pt2& a, const Pt2& b, const Pt2& c) {
    // Standard 2D determinant representing twice the signed triangle area.
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

// Compute the signed area of a closed 2D polygon using the shoelace formula.
float polygonSignedArea(const std::vector<Pt2>& poly) {
    // Accumulate in double precision to minimize cancellation on large maps.
    double area = 0.0;
    // Number of vertices (and edges) in the polygon ring.
    const size_t n = poly.size();
    // Iterate over every consecutive edge (a -> b), wrapping back to vertex 0.
    for (size_t i = 0; i < n; ++i) {
        // Current edge start vertex.
        const Pt2& a = poly[i];
        // Current edge end vertex (wraps around at the last vertex).
        const Pt2& b = poly[(i + 1) % n];
        // Add the 2D cross product term (x_a * y_b - x_b * y_a).
        area += static_cast<double>(a.x) * static_cast<double>(b.y) -
                static_cast<double>(b.x) * static_cast<double>(a.y);
    }
    // Halve the accumulated sum; positive for CCW winding, negative for CW.
    return static_cast<float>(area * 0.5);
}

// Test whether point p lies inside or on the boundary of CCW triangle (a, b, c).
bool pointInTriangle2D(const Pt2& p, const Pt2& a, const Pt2& b, const Pt2& c) {
    // Small negative tolerance so boundary points count as inside against rounding error.
    constexpr float EPS = -1e-4f;
    // Point is inside a CCW triangle when it lies to the left of all three edges.
    return cross2(a, b, p) >= EPS &&
           cross2(b, c, p) >= EPS &&
           cross2(c, a, p) >= EPS;
}

// Test whether point p is inside a simple 2D polygon via the even-odd ray-casting rule.
bool pointInPolygon2D(const Pt2& p, const std::vector<Pt2>& poly) {
    // Parity flag toggled each time a +X ray from p crosses a polygon edge.
    bool inside = false;
    // Total number of polygon vertices.
    const size_t n = poly.size();
    // Walk each edge (pj -> pi), initializing j to the final vertex for wrap-around.
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        // Current vertex of the edge.
        const Pt2& pi = poly[i];
        // Previous vertex of the edge.
        const Pt2& pj = poly[j];
        // Check if the edge straddles p.y and crosses strictly to the right of p.x.
        const bool intersect = ((pi.y > p.y) != (pj.y > p.y)) &&
                               (p.x < (pj.x - pi.x) * (p.y - pi.y) / ((pj.y - pi.y) + 1e-12f) + pi.x);
        // Flip parity on each crossing; odd count means p lies inside.
        if (intersect) inside = !inside;
    }
    // Return final inside/outside state.
    return inside;
}

// Quantize vertex coordinates to 1/16 map unit to weld identical DOOM endpoints.
int64_t vertexKey(float x, float y) {
    // Scale and round X to a fixed-point 1/16-unit integer.
    int64_t ix = static_cast<int64_t>(std::llround(x * 16.0f));
    // Scale and round Y to a fixed-point 1/16-unit integer.
    int64_t iy = static_cast<int64_t>(std::llround(y * 16.0f));
    // Pack ix into the upper 32 bits and masked iy into the lower 32 bits.
    return (ix << 32) ^ (iy & 0xFFFFFFFFLL);
}

// Strip near-duplicate and strictly collinear intermediate vertices from a polygon ring.
void removeCollinearOrDuplicate(std::vector<Pt2>& poly) {
    // Fewer than 3 vertices cannot form a valid polygon.
    if (poly.size() < 3) return;
    // Track whether the most recent cleanup pass removed at least one vertex.
    bool changed = true;
    // Safety counter capping the number of iterative cleanup passes.
    int guard = 0;
    // Repeat until stable, degenerate, or pass cap is reached.
    while (changed && poly.size() >= 3 && guard++ < 8) {
        // Reset flag for this pass.
        changed = false;
        // Build the filtered vertex list into a fresh buffer.
        std::vector<Pt2> out;
        // Reserve original size to avoid repeated reallocations.
        out.reserve(poly.size());
        // Current polygon vertex count.
        const size_t n = poly.size();
        // Inspect each vertex against its immediate predecessor and successor.
        for (size_t i = 0; i < n; ++i) {
            // Previous vertex in cyclic order.
            const Pt2& prev = poly[(i + n - 1) % n];
            // Current candidate vertex.
            const Pt2& curr = poly[i];
            // Next vertex in cyclic order.
            const Pt2& next = poly[(i + 1) % n];
            // Vector delta from prev to curr along X.
            float dx = curr.x - prev.x;
            // Vector delta from prev to curr along Y.
            float dy = curr.y - prev.y;
            // Drop curr if it is effectively coincident with prev.
            if (dx * dx + dy * dy < 1e-4f) {
                changed = true;
                continue;
            }
            // Check whether prev, curr, and next are nearly collinear.
            if (std::fabs(cross2(prev, curr, next)) < 1e-3f) {
                // Only drop if strictly between prev and next (not a 180-degree spike).
                float dot = (curr.x - prev.x) * (next.x - curr.x) + (curr.y - prev.y) * (next.y - curr.y);
                // Positive dot product confirms the two segments continue forward.
                if (dot >= 0.0f) {
                    changed = true;
                    continue;
                }
            }
            // Keep this vertex in the cleaned ring.
            out.push_back(curr);
        }
        // Replace the polygon with the compacted result of this pass.
        poly = std::move(out);
    }
}

// Merge a CW hole into a CCW outer polygon using the rightmost hole vertex.
void mergeHoleIntoOuter(std::vector<Pt2>& outer, const std::vector<Pt2>& hole) {
    // Both polygons must have at least 3 vertices to bridge cleanly.
    if (outer.size() < 3 || hole.size() < 3) return;

    // Index of the hole vertex with the largest X coordinate.
    size_t holeIdx = 0;
    // Scan the remaining hole vertices to locate the rightmost one.
    for (size_t i = 1; i < hole.size(); ++i) {
        if (hole[i].x > hole[holeIdx].x) {
            holeIdx = i;
        }
    }
    // Store the chosen rightmost hole vertex M as the ray origin.
    const Pt2 M = hole[holeIdx];

    // Shoot a ray +X from M to find the closest intersecting outer edge.
    float bestDist = std::numeric_limits<float>::max();
    // Closest intersection point found on the outer ring along the +X ray.
    Pt2 intersectPt = M;
    // Index of the outer edge producing bestDist (max size_t if none hit).
    size_t bestEdge = std::numeric_limits<size_t>::max();
    // Vertex count of the outer polygon.
    const size_t n = outer.size();

    // Test every edge of the outer ring for intersection with the horizontal +X ray.
    for (size_t i = 0; i < n; ++i) {
        // Start vertex of outer edge i.
        const Pt2& a = outer[i];
        // End vertex of outer edge i.
        const Pt2& b = outer[(i + 1) % n];
        // Only consider edges whose Y span includes M.y.
        if ((a.y <= M.y && b.y >= M.y) || (b.y <= M.y && a.y >= M.y)) {
            // Vertical delta of the outer edge.
            float dy = b.y - a.y;
            // Handle horizontal edges lying directly along y = M.y.
            if (std::fabs(dy) < 1e-6f) {
                // Closest point on a horizontal segment to the right is its leftmost endpoint.
                float minX = std::min(a.x, b.x);
                // Record if the endpoint is at or right of M and nearer than previous hits.
                if (minX >= M.x - 1e-4f && (minX - M.x) < bestDist) {
                    bestDist = minX - M.x;
                    intersectPt = {minX, M.y};
                    bestEdge = i;
                }
            } else {
                // Compute normalized interpolation parameter where the edge crosses M.y.
                float t = (M.y - a.y) / dy;
                // Interpolate the X coordinate of the crossing point.
                float ix = a.x + t * (b.x - a.x);
                // Record if the crossing is in the +X direction and closer than bestDist.
                if (ix >= M.x - 1e-4f && (ix - M.x) < bestDist) {
                    bestDist = ix - M.x;
                    intersectPt = {ix, M.y};
                    bestEdge = i;
                }
            }
        }
    }

    // Selected mutually visible outer vertex index for the bridge endpoint.
    size_t outerIdx = 0;
    if (bestEdge == std::numeric_limits<size_t>::max()) {
        // Fallback: pick nearest outer vertex.
        float minD2 = std::numeric_limits<float>::max();
        for (size_t i = 0; i < n; ++i) {
            // Horizontal offset from M to outer[i].
            float dx = outer[i].x - M.x;
            // Vertical offset from M to outer[i].
            float dy = outer[i].y - M.y;
            // Squared Euclidean distance avoids a square root.
            float d2 = dx * dx + dy * dy;
            // Update closest vertex if strictly nearer.
            if (d2 < minD2) {
                minD2 = d2;
                outerIdx = i;
            }
        }
    } else {
        // Endpoints of the closest intersected outer edge.
        const Pt2& a = outer[bestEdge];
        const Pt2& b = outer[(bestEdge + 1) % n];
        // Choose the endpoint of bestEdge with the larger X coordinate as initial candidate P.
        outerIdx = (a.x >= b.x) ? bestEdge : ((bestEdge + 1) % n);
        // Copy initial candidate vertex coordinates.
        Pt2 P = outer[outerIdx];

        // Check for reflex vertices strictly inside triangle (M, intersectPt, P).
        if (std::fabs(P.x - intersectPt.x) > 1e-3f || std::fabs(P.y - intersectPt.y) > 1e-3f) {
            // Track smallest angular slope relative to the +X ray from M.
            float bestAngle = std::numeric_limits<float>::max();
            // Tie-breaker: closest squared distance to M when two reflex vertices share an angle.
            float bestD2 = std::numeric_limits<float>::max();
            for (size_t i = 0; i < n; ++i) {
                // Skip the current candidate endpoint itself.
                if (i == outerIdx) continue;
                // Previous, current, and next vertices around outer[i].
                const Pt2& prev = outer[(i + n - 1) % n];
                const Pt2& r = outer[i];
                const Pt2& next = outer[(i + 1) % n];
                if (cross2(prev, r, next) >= 0.0f) continue; // Only reflex vertices in CCW outer
                // Ignore vertices strictly to the left of M.
                if (r.x < M.x - 1e-4f) continue;

                // Ensure triangle orientation matches before testing.
                bool inTri = (cross2(M, intersectPt, P) >= 0.0f)
                                 ? pointInTriangle2D(r, M, intersectPt, P)
                                 : pointInTriangle2D(r, M, P, intersectPt);
                if (inTri) {
                    // Offset components from M to blocking reflex vertex r.
                    float dx = r.x - M.x;
                    float dy = std::fabs(r.y - M.y);
                    // Squared distance used to break collinear angle ties.
                    float d2 = dx * dx + dy * dy;
                    // Monotonic proxy for angle |atan2(dy, dx)| against the +X axis.
                    float ang = (dx > 1e-6f) ? (dy / dx) : 1e9f;
                    // Prefer the reflex vertex with minimum angle, breaking ties by nearest distance.
                    if (ang < bestAngle - 1e-5f || (std::fabs(ang - bestAngle) <= 1e-5f && d2 < bestD2)) {
                        bestAngle = ang;
                        bestD2 = d2;
                        outerIdx = i;
                    }
                }
            }
        }
    }

    // Splice hole loop into outer loop via a zero-width bridge.
    std::vector<Pt2> merged;
    // Total size adds 2 duplicated bridge vertices (hole[holeIdx] and outer[outerIdx]).
    merged.reserve(outer.size() + hole.size() + 2);
    // Copy outer ring vertices from the start up through the bridge vertex outerIdx.
    for (size_t i = 0; i <= outerIdx; ++i) {
        merged.push_back(outer[i]);
    }
    // Walk the entire CW hole ring starting at M (holeIdx).
    for (size_t i = 0; i < hole.size(); ++i) {
        merged.push_back(hole[(holeIdx + i) % hole.size()]);
    }
    // Duplicate M to close the hole and travel back across the bridge.
    merged.push_back(hole[holeIdx]);
    // Resume the outer ring at outerIdx (duplicating it) through the remaining vertices.
    for (size_t i = outerIdx; i < outer.size(); ++i) {
        merged.push_back(outer[i]);
    }
    // Replace outer with the newly merged single-loop polygon.
    outer = std::move(merged);
}

// Triangulate a simple counter-clockwise 2D polygon using ear clipping.
void earClipCCW(const std::vector<Pt2>& poly, std::vector<SectorTri>& outTris) {
    // At least 3 vertices are required to emit a triangle.
    if (poly.size() < 3) return;
    // Work on a mutable copy of the polygon ring so clipped ears can be erased.
    std::vector<Pt2> pts = poly;
    // Normalize winding to CCW if the incoming polygon is oriented clockwise.
    if (polygonSignedArea(pts) < 0.0f) {
        std::reverse(pts.begin(), pts.end());
    }

    // Bound total loop iterations to prevent infinite loops on degenerate geometry.
    int maxIters = static_cast<int>(pts.size() * pts.size()) + 16;
    // Repeatedly slice off one valid ear triangle until only 3 vertices remain.
    while (pts.size() > 3 && maxIters-- > 0) {
        // Track whether a strict ear was found during this sweep.
        bool clipped = false;
        // Current remaining vertex count.
        const size_t n = pts.size();
        // Test each consecutive triple (prev, curr, next) as a candidate ear.
        for (size_t i = 0; i < n; ++i) {
            // Vertex preceding curr.
            const Pt2& prev = pts[(i + n - 1) % n];
            // Candidate ear tip vertex.
            const Pt2& curr = pts[i];
            // Vertex following curr.
            const Pt2& next = pts[(i + 1) % n];

            // Compute signed area proxy; must be strictly positive (convex) for a CCW ear.
            float c = cross2(prev, curr, next);
            if (c <= 1e-3f) continue; // Concave or collinear

            // Verify that no other polygon vertex lies inside the candidate ear triangle.
            bool containsOther = false;
            for (size_t j = 0; j < n; ++j) {
                // Skip the three vertices forming the candidate ear itself.
                if (j == i || j == (i + n - 1) % n || j == (i + 1) % n) continue;
                // Other vertex to test against triangle (prev, curr, next).
                const Pt2& p = pts[j];
                // Skip coincident bridge vertices.
                auto same = [](const Pt2& u, const Pt2& v) {
                    return (u.x - v.x) * (u.x - v.x) + (u.y - v.y) * (u.y - v.y) < 1e-4f;
                };
                // Ignore duplicated vertices left over from hole bridging.
                if (same(p, prev) || same(p, curr) || same(p, next)) continue;
                // Reject this ear if p lies inside or on its edges.
                if (pointInTriangle2D(p, prev, curr, next)) {
                    containsOther = true;
                    break;
                }
            }

            // If empty of other vertices, emit the ear triangle and remove curr.
            if (!containsOther) {
                outTris.push_back({prev, curr, next});
                pts.erase(pts.begin() + static_cast<std::ptrdiff_t>(i));
                clipped = true;
                break;
            }
        }
        if (!clipped) {
            // Relax ear check for near-degenerate/self-touching DOOM geometry.
            bool dropped = false;
            for (size_t i = 0; i < pts.size(); ++i) {
                // Neighboring vertices around candidate tip i.
                const Pt2& prev = pts[(i + pts.size() - 1) % pts.size()];
                const Pt2& curr = pts[i];
                const Pt2& next = pts[(i + 1) % pts.size()];
                // Clip the first strictly convex corner without testing interior points.
                if (cross2(prev, curr, next) > 0.0f) {
                    outTris.push_back({prev, curr, next});
                    pts.erase(pts.begin() + static_cast<std::ptrdiff_t>(i));
                    dropped = true;
                    break;
                }
            }
            // Abort if no convex corner remains at all.
            if (!dropped) break;
        }
    }

    // Emit the final remaining triangle if it has non-degenerate CCW area.
    if (pts.size() == 3 && cross2(pts[0], pts[1], pts[2]) > 1e-4f) {
        outTris.push_back({pts[0], pts[1], pts[2]});
    }
}

// Convert a sector's directed linedef edges into a triangulated 2D SectorMesh.
SectorMesh buildSectorMesh(const std::vector<std::pair<Pt2, Pt2>>& directedEdges) {
    // Output mesh initialized as empty and invalid.
    SectorMesh mesh;
    // A closed polygon requires at least 3 edges.
    if (directedEdges.size() < 3) return mesh;

    // Weld vertices and build adjacency list.
    std::vector<Pt2> verts;
    // Map quantized coordinate key to its deduplicated index in verts.
    std::unordered_map<int64_t, int> keyToIdx;
    // Helper lambda returning the existing or newly inserted welded vertex index.
    auto getVert = [&](const Pt2& p) {
        // Compute quantized lookup key for p.
        int64_t k = vertexKey(p.x, p.y);
        // Reuse existing vertex index if already seen.
        auto it = keyToIdx.find(k);
        if (it != keyToIdx.end()) return it->second;
        // Otherwise append p and record its index.
        int idx = static_cast<int>(verts.size());
        verts.push_back(p);
        keyToIdx[k] = idx;
        return idx;
    };

    // Deduplicated directed edges referencing indices in verts.
    std::vector<RawEdge> edges;
    // Reserve capacity up front for all input edges.
    edges.reserve(directedEdges.size());
    // Adjacency map from vertex index to all outgoing edge indices.
    std::unordered_map<int, std::vector<int>> outgoing;
    // Populate edge list and outgoing adjacency lists, skipping zero-length edges.
    for (const auto& de : directedEdges) {
        int a = getVert(de.first);
        int b = getVert(de.second);
        // Ignore degenerate edges whose endpoints welded together.
        if (a == b) continue;
        int eIdx = static_cast<int>(edges.size());
        edges.push_back({a, b});
        outgoing[a].push_back(eIdx);
    }

    // Per-edge visited flags so each edge is chained into at most one loop.
    std::vector<uint8_t> used(edges.size(), 0);
    // Collection of extracted closed polygon rings (both outers and holes).
    std::vector<std::vector<Pt2>> loops;

    // Note: in DOOM, front sector is on the RIGHT of v1->v2, so outer boundary
    // edges submitted as v1->v2 (front) and v2->v1 (back) wind CLOCKWISE
    // (negative signed area), and holes wind COUNTER-CLOCKWISE (positive area).
    for (size_t startE = 0; startE < edges.size(); ++startE) {
        // Skip edges already consumed by an earlier loop trace.
        if (used[startE]) continue;

        // Ordered vertex indices traced along the current edge chain.
        std::vector<int> loopVerts;
        // Index of the edge currently being traversed.
        int curE = static_cast<int>(startE);
        // Starting vertex we must return to in order to close the loop.
        int startV = edges[curE].a;
        // Guard counter ensuring traversal terminates even on malformed graphs.
        int safety = static_cast<int>(edges.size()) + 4;
        // Set true when traversal returns cleanly to startV.
        bool closed = false;

        // Follow directed outgoing edges until closed or dead-ended.
        while (curE >= 0 && safety-- > 0) {
            // Mark current edge as visited.
            used[static_cast<size_t>(curE)] = 1;
            // Source and destination vertex indices of curE.
            int u = edges[curE].a;
            int v = edges[curE].b;
            // Record the source vertex of this edge.
            loopVerts.push_back(u);
            // Stop once we close the cycle back at startV.
            if (v == startV) {
                closed = true;
                break;
            }

            // Look up outgoing edges leaving vertex v.
            auto it = outgoing.find(v);
            if (it == outgoing.end()) break;

            // Choose unused outgoing edge turning most tightly right (keeps CW loops tight).
            float inAng = std::atan2(verts[u].y - verts[v].y, verts[u].x - verts[v].x);
            // Best next edge index (-1 if none remain unused).
            int bestE = -1;
            // Smallest positive CCW angular sweep from the incoming backward ray.
            float bestTurn = std::numeric_limits<float>::max();
            for (int cand : it->second) {
                // Skip already traversed edges.
                if (used[static_cast<size_t>(cand)]) continue;
                // Destination vertex of the candidate outgoing edge.
                int w = edges[cand].b;
                // Angle of the candidate outgoing edge relative to v.
                float outAng = std::atan2(verts[w].y - verts[v].y, verts[w].x - verts[v].x);
                // Wrap angular difference into (0, 2*PI] so smallest value is tightest right turn.
                float diff = outAng - inAng;
                while (diff <= 0.0f) diff += sgpu::TWO_PI;
                // Keep candidate with the smallest turn angle.
                if (diff < bestTurn) {
                    bestTurn = diff;
                    bestE = cand;
                }
            }
            // Advance traversal to the chosen outgoing edge (or -1 to stop).
            curE = bestE;
        }

        // Convert closed loops of at least 3 vertices into cleaned Pt2 polygons.
        if (closed && loopVerts.size() >= 3) {
            std::vector<Pt2> poly;
            poly.reserve(loopVerts.size());
            for (int vi : loopVerts) poly.push_back(verts[vi]);
            // Remove duplicate and collinear intermediate points.
            removeCollinearOrDuplicate(poly);
            // Keep only non-degenerate loops with area larger than 1 square map unit.
            if (poly.size() >= 3 && std::fabs(polygonSignedArea(poly)) > 1.0f) {
                loops.push_back(std::move(poly));
            }
        }
    }

    // Abort early if no valid closed loops were formed.
    if (loops.empty()) return mesh;

    // Separate outers (CW in DOOM -> flip to CCW) and holes (CCW in DOOM -> flip to CW).
    struct OuterPoly {
        std::vector<Pt2> ring; // CCW
        // Unsigned area of the outer boundary for smallest-enclosing-ring assignment.
        float area = 0.0f;
        std::vector<std::vector<Pt2>> holes; // CW
    };
    // List of outer boundary rings for this sector.
    std::vector<OuterPoly> outers;
    // Temporary list of interior hole rings awaiting parent assignment.
    std::vector<std::vector<Pt2>> holes;

    // Classify each loop by its signed area in DOOM's original winding.
    for (auto& lp : loops) {
        float a = polygonSignedArea(lp);
        if (a < 0.0f) {
            // Outer boundary
            std::reverse(lp.begin(), lp.end()); // Make CCW
            outers.push_back({std::move(lp), -a, {}});
        } else {
            // Hole
            std::reverse(lp.begin(), lp.end()); // Make CW
            holes.push_back(std::move(lp));
        }
    }

    // Assign each hole to the smallest-area outer polygon containing it.
    std::sort(outers.begin(), outers.end(), [](const OuterPoly& a, const OuterPoly& b) {
        return a.area < b.area;
    });

    // Attach each hole to its innermost enclosing outer ring.
    for (auto& h : holes) {
        bool assigned = false;
        for (auto& o : outers) {
            // Testing the first vertex of h suffices for non-overlapping nested loops.
            if (pointInPolygon2D(h[0], o.ring)) {
                o.holes.push_back(std::move(h));
                assigned = true;
                break;
            }
        }
        if (!assigned && !h.empty()) {
            // Defensive: occasionally DOOM tricks invert a loop; treat as outer.
            std::reverse(h.begin(), h.end());
            float a = std::fabs(polygonSignedArea(h));
            outers.push_back({std::move(h), a, {}});
        }
    }

    // Initialize 2D bounding box bounds to inverted extremes before expanding.
    mesh.minX = mesh.minY = std::numeric_limits<float>::max();
    mesh.maxX = mesh.maxY = std::numeric_limits<float>::lowest();

    // Bridge all holes into each outer polygon, update bounds, and ear-clip to triangles.
    for (auto& o : outers) {
        // Sort holes by rightmost X descending (required by bridge-merging algorithm).
        auto maxXOf = [](const std::vector<Pt2>& p) {
            float mx = std::numeric_limits<float>::lowest();
            for (const auto& pt : p) mx = std::max(mx, pt.x);
            return mx;
        };
        // Process rightmost holes first so earlier bridges never block later +X rays.
        std::sort(o.holes.begin(), o.holes.end(), [&](const auto& a, const auto& b) {
            return maxXOf(a) > maxXOf(b);
        });
        // Splice each hole into the outer ring one by one.
        for (const auto& h : o.holes) {
            mergeHoleIntoOuter(o.ring, h);
        }
        // Expand the sector's 2D AABB to enclose every vertex of the outer ring.
        for (const auto& pt : o.ring) {
            mesh.minX = std::min(mesh.minX, pt.x);
            mesh.minY = std::min(mesh.minY, pt.y);
            mesh.maxX = std::max(mesh.maxX, pt.x);
            mesh.maxY = std::max(mesh.maxY, pt.y);
        }
        // Triangulate the merged CCW ring and append its triangles to mesh.tris.
        earClipCCW(o.ring, mesh.tris);
    }

    // Mark the sector mesh valid when at least one triangle was generated.
    mesh.valid = !mesh.tris.empty();
    // Return the completed sector mesh.
    return mesh;
}

// ---------------------------------------------------------------------------
// Bridge Runtime State
// ---------------------------------------------------------------------------

struct SectorDrawInfo {
    float floorZ = 0.0f;
    float ceilZ = 0.0f;
    int floorPic = 0;
    int ceilPic = 0;
    bool isSkyCeil = false;
    int lightLevel = 255;
};

struct DoomBridgeState {
    std::unique_ptr<sgpu::GPU> gpu;
    Window window;
    RgbaTexture screenTex2D;
    std::array<uint32_t, 256> palette{};

    // Input queue
    static constexpr size_t KEYQUEUE_SIZE = 64;
    std::array<uint16_t, KEYQUEUE_SIZE> keyQueue{};
    size_t keyWrite = 0;
    size_t keyRead = 0;

    // Renderer controls
    bool running = true;
    bool useSoftwareGPU = true;
    bool wireframe = false;
    bool visualizeDepth = false;
    bool has3DFrame = false;
    std::string baseTitle = "DOOM";

    // Cached map topology & triangulated sectors
    int cachedEpisode = -1;
    int cachedMap = -1;
    int cachedNumSectors = -1;
    int cachedNumLines = -1;
    bool needsMapGeo = true;
    std::vector<std::vector<std::pair<Pt2, Pt2>>> pendingSectorEdges;
    std::vector<SectorMesh> sectorMeshes;

    // Cached DOOM textures
    std::unordered_map<int, IndexedTexture> wallCache;
    std::unordered_map<int, IndexedTexture> flatCache;
    std::unordered_map<int, IndexedTexture> spriteCache;

    // Per-frame staged geometry
    SgpuFrameInfo frame{};
    std::vector<SectorDrawInfo> frameSectors;
    std::vector<SgpuWallQuad> opaqueWalls;
    std::vector<SgpuWallQuad> maskedWalls;
    std::vector<SgpuSpriteDesc> sprites;

    // Stats / optional capture
    uint32_t totalFrames = 0;
    uint32_t fpsFrames = 0;
    uint32_t fpsLastTick = 0;
    std::string capturePath;
    int captureAtFrame = -1;
    bool captured = false;

    void initPaletteDefault() {
        for (uint32_t i = 0; i < 256; ++i) {
            palette[i] = 0xFF000000u | (i << 16) | (i << 8) | i;
        }
    }

    void updateWindowTitle(int fps = -1) {
        std::string mode = !useSoftwareGPU ? "Vanilla DOOM Column Renderer"
                         : (wireframe ? "SoftwareGPU [Wireframe]"
                         : (visualizeDepth ? "SoftwareGPU [Depth Buffer]"
                                           : "SoftwareGPU 3D Rasterizer"));
        std::string title = baseTitle + " - " + mode;
        if (fps >= 0 && gpu) {
            title += " | " + std::to_string(fps) + " FPS";
            if (useSoftwareGPU) {
                title += " | " + std::to_string(gpu->getStats().trianglesRasterized) + " tris";
            }
        }
        window.setTitle(title);
    }

    void pushKey(unsigned char doomKey, bool pressed) {
        if (doomKey == 0) return;
        uint16_t packed = static_cast<uint16_t>((pressed ? 1u : 0u) << 8) | doomKey;
        keyQueue[keyWrite] = packed;
        keyWrite = (keyWrite + 1) % KEYQUEUE_SIZE;
    }

    const IndexedTexture* getWallTex(int texNum) {
        if (texNum <= 0) return nullptr;
        auto it = wallCache.find(texNum);
        if (it != wallCache.end()) {
            return it->second.empty() ? nullptr : &it->second;
        }
        int w = 0, h = 0, hasTrans = 0;
        IndexedTexture tex;
        if (Sgpu_DecodeWallTexture(texNum, &w, &h, nullptr, nullptr, nullptr) && w > 0 && h > 0) {
            std::vector<uint8_t> idx(static_cast<size_t>(w * h));
            std::vector<uint8_t> opq(static_cast<size_t>(w * h));
            if (Sgpu_DecodeWallTexture(texNum, &w, &h, idx.data(), opq.data(), &hasTrans)) {
                if (hasTrans) {
                    tex.setData(w, h, std::move(idx), std::move(opq));
                } else {
                    tex.setData(w, h, std::move(idx));
                }
            }
        }
        auto [ins, ok] = wallCache.emplace(texNum, std::move(tex));
        return ins->second.empty() ? nullptr : &ins->second;
    }

    const IndexedTexture* getFlatTex(int flatPic) {
        if (flatPic < 0) return nullptr;
        auto it = flatCache.find(flatPic);
        if (it != flatCache.end()) {
            return it->second.empty() ? nullptr : &it->second;
        }
        IndexedTexture tex;
        std::vector<uint8_t> idx(4096);
        if (Sgpu_GetFlatData(flatPic, idx.data())) {
            tex.setData(64, 64, std::move(idx));
        }
        auto [ins, ok] = flatCache.emplace(flatPic, std::move(tex));
        return ins->second.empty() ? nullptr : &ins->second;
    }

    const IndexedTexture* getSpriteTex(int spriteLump) {
        if (spriteLump < 0) return nullptr;
        auto it = spriteCache.find(spriteLump);
        if (it != spriteCache.end()) {
            return it->second.empty() ? nullptr : &it->second;
        }
        int w = 0, h = 0;
        IndexedTexture tex;
        if (Sgpu_DecodeSpriteLump(spriteLump, &w, &h, nullptr, nullptr) && w > 0 && h > 0) {
            std::vector<uint8_t> idx(static_cast<size_t>(w * h));
            std::vector<uint8_t> opq(static_cast<size_t>(w * h));
            if (Sgpu_DecodeSpriteLump(spriteLump, &w, &h, idx.data(), opq.data())) {
                tex.setData(w, h, std::move(idx), std::move(opq));
            }
        }
        auto [ins, ok] = spriteCache.emplace(spriteLump, std::move(tex));
        return ins->second.empty() ? nullptr : &ins->second;
    }
};

DoomBridgeState& state() {
    static DoomBridgeState s;
    return s;
}

unsigned char sdlToDoomKey(int32_t sym) {
    switch (sym) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER: return KEY_ENTER;
        case SDLK_ESCAPE:   return KEY_ESCAPE;
        case SDLK_LEFT:     return KEY_LEFTARROW;
        case SDLK_RIGHT:    return KEY_RIGHTARROW;
        case SDLK_UP:
        case SDLK_w:        return KEY_UPARROW;
        case SDLK_DOWN:
        case SDLK_s:        return KEY_DOWNARROW;
        case SDLK_a:        return KEY_STRAFE_L;
        case SDLK_d:        return KEY_STRAFE_R;
        case SDLK_LCTRL:
        case SDLK_RCTRL:
        case SDLK_f:        return KEY_FIRE;
        case SDLK_SPACE:
        case SDLK_e:        return KEY_USE;
        case SDLK_LSHIFT:
        case SDLK_RSHIFT:   return KEY_RSHIFT;
        case SDLK_LALT:
        case SDLK_RALT:     return KEY_LALT;
        case SDLK_TAB:      return KEY_TAB;
        case SDLK_BACKSPACE: return KEY_BACKSPACE;
        case SDLK_PAUSE:    return KEY_PAUSE;
        case SDLK_EQUALS:
        case SDLK_PLUS:     return KEY_EQUALS;
        case SDLK_MINUS:    return KEY_MINUS;
        case SDLK_F1:       return KEY_F1;
        case SDLK_F2:       return KEY_F2;
        case SDLK_F3:       return KEY_F3;
        case SDLK_F4:       return KEY_F4;
        case SDLK_F5:       return KEY_F5;
        case SDLK_F6:       return KEY_F6;
        case SDLK_F7:       return KEY_F7;
        case SDLK_F8:       return KEY_F8;
        case SDLK_F9:       return KEY_F9;
        case SDLK_F10:      return KEY_F10;
        case SDLK_F11:      return KEY_F11;
        case SDLK_F12:      return KEY_F12;
        default:
            if (sym >= 'a' && sym <= 'z') return static_cast<unsigned char>(sym);
            if (sym >= '0' && sym <= '9') return static_cast<unsigned char>(sym);
            if (sym == 'y' || sym == 'n' || sym == ',' || sym == '.') {
                return static_cast<unsigned char>(sym);
            }
            return 0;
    }
}

void drawSkyBackdrop(DoomBridgeState& st, int vpX, int vpY, int vpW, int vpH) {
    Framebuffer& fb = st.gpu->getFramebuffer();
    if (st.wireframe) {
        fb.clearRect(vpX, vpY, vpW, vpH, 0xFF0A0D10u, 1.0f);
        return;
    }
    if (st.visualizeDepth) {
        fb.clearRect(vpX, vpY, vpW, vpH, 0xFF000000u, 1.0f);
        return;
    }

    const IndexedTexture* sky = st.getWallTex(st.frame.skyTexture);
    if (!sky) {
        fb.clearRect(vpX, vpY, vpW, vpH, 0xFF283040u, 1.0f);
        return;
    }

    const int fbW = fb.getWidth();
    const int fbH = fb.getHeight();
    const int x0 = std::max(0, vpX);
    const int y0 = std::max(0, vpY);
    const int x1 = std::min(fbW, vpX + vpW);
    const int y1 = std::min(fbH, vpY + vpH);
    if (x0 >= x1 || y0 >= y1) return;

    uint32_t* pixels = fb.getMutableData();
    float* depth = fb.getMutableDepthData();
    const float invW = 1.0f / static_cast<float>(std::max(1, vpW));
    const float invH = 1.0f / static_cast<float>(std::max(1, vpH));
    // DOOM's sky wraps 4 times around 360 degrees (90 deg per 256-px tile).
    const float yawTurn = -st.frame.viewYaw * (4.0f / sgpu::TWO_PI);

    for (int y = y0; y < y1; ++y) {
        float v = static_cast<float>(y - vpY) * invH * 1.15f;
        size_t row = static_cast<size_t>(y) * static_cast<size_t>(fbW);
        for (int x = x0; x < x1; ++x) {
            float u = yawTurn + static_cast<float>(x - vpX) * invW;
            uint8_t idx = 0;
            sky->sampleIndexed(u, v, idx, true);
            uint32_t col = st.palette[idx];
            if (st.frame.fixedColormap == 32) {
                float r = static_cast<float>((col >> 16) & 0xFFu);
                float g = static_cast<float>((col >> 8) & 0xFFu);
                float b = static_cast<float>(col & 0xFFu);
                uint8_t lum = static_cast<uint8_t>(sgpu::clampf(255.0f - (0.299f * r + 0.587f * g + 0.114f * b), 0.0f, 255.0f));
                col = sgpu::packARGB(0xFF, lum, lum, lum);
            }
            pixels[row + static_cast<size_t>(x)] = col;
            depth[row + static_cast<size_t>(x)] = 1.0f;
        }
    }
}

void saveFramebufferPPM(const Framebuffer& fb, const std::string& path) {
    std::ofstream out(path, std::ios::binary);
    if (!out) return;
    const int w = fb.getWidth();
    const int h = fb.getHeight();
    out << "P6\n" << w << " " << h << "\n255\n";
    const uint32_t* data = fb.getData();
    std::vector<uint8_t> row(static_cast<size_t>(w) * 3);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            uint32_t c = data[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)];
            row[static_cast<size_t>(x) * 3 + 0] = static_cast<uint8_t>((c >> 16) & 0xFFu);
            row[static_cast<size_t>(x) * 3 + 1] = static_cast<uint8_t>((c >> 8) & 0xFFu);
            row[static_cast<size_t>(x) * 3 + 2] = static_cast<uint8_t>(c & 0xFFu);
        }
        out.write(reinterpret_cast<const char*>(row.data()), static_cast<std::streamsize>(row.size()));
    }
}

void pollPlatformEvents(DoomBridgeState& st) {
    st.window.pollEvents([&st](int32_t sym, bool pressed) {
        if (pressed) {
            if (sym == SDLK_BACKQUOTE) {
                st.wireframe = !st.wireframe;
                if (st.wireframe) st.visualizeDepth = false;
                st.updateWindowTitle();
                return;
            }
            if (sym == SDLK_v) {
                st.visualizeDepth = !st.visualizeDepth;
                if (st.visualizeDepth) st.wireframe = false;
                st.updateWindowTitle();
                return;
            }
            if (sym == SDLK_b) {
                st.useSoftwareGPU = !st.useSoftwareGPU;
                st.updateWindowTitle();
                return;
            }
        }
        unsigned char dk = sdlToDoomKey(sym);
        st.pushKey(dk, pressed);
    });
    if (!st.window.isOpen()) {
        st.running = false;
    }
}

inline float lightByteToFloat(int lightLevel) {
    // Match DOOM's readable indoor brightness (light 144 ~ 0.60, 255 = 1.0).
    float t = sgpu::clampf(static_cast<float>(lightLevel) / 255.0f, 0.0f, 1.0f);
    return 0.08f + 0.92f * std::pow(t, 1.15f);
}

} // namespace

// ---------------------------------------------------------------------------
// doomgeneric platform callbacks
// ---------------------------------------------------------------------------

extern "C" {

void DG_Init(void) {
    auto& st = state();
    st.initPaletteDefault();
    st.gpu = std::make_unique<sgpu::GPU>(SGPU_DOOM_FB_WIDTH, SGPU_DOOM_FB_HEIGHT);
    st.running = st.window.init(
        "DOOM - SoftwareGPU 3D Rasterizer",
        SGPU_DOOM_FB_WIDTH * 2,
        SGPU_DOOM_FB_HEIGHT * 2,
        SGPU_DOOM_FB_WIDTH,
        SGPU_DOOM_FB_HEIGHT,
        true
    );
    st.fpsLastTick = Window::getTicksMs();
    st.updateWindowTitle();

    if (!st.running) {
        std::cerr << "DoomBridge: failed to initialize SDL2 window.\n";
    }
}

void DG_SetWindowTitle(const char* title) {
    auto& st = state();
    if (title && title[0] != '\0') {
        st.baseTitle = title;
        st.updateWindowTitle();
    }
}

void DG_SleepMs(uint32_t ms) {
    Window::sleepMs(ms);
}

uint32_t DG_GetTicksMs(void) {
    return Window::getTicksMs();
}

int DG_GetKey(int* pressed, unsigned char* key) {
    auto& st = state();
    pollPlatformEvents(st);
    if (st.keyRead == st.keyWrite) {
        return 0;
    }
    uint16_t packed = st.keyQueue[st.keyRead];
    st.keyRead = (st.keyRead + 1) % DoomBridgeState::KEYQUEUE_SIZE;
    *pressed = (packed >> 8) & 1;
    *key = static_cast<unsigned char>(packed & 0xFFu);
    return 1;
}

void DG_DrawFrame(void) {
    auto& st = state();
    pollPlatformEvents(st);
    if (!st.running || !st.gpu || !DG_ScreenBuffer) return;

    Framebuffer& fb = st.gpu->getFramebuffer();
    const int fbW = fb.getWidth();
    const int fbH = fb.getHeight();
    uint32_t* dst = fb.getMutableData();

    if (st.has3DFrame && st.useSoftwareGPU) {
        int rawW = 0, rawH = 0;
        const uint8_t* raw = Sgpu_GetVideoBuffer(&rawW, &rawH);
        const int scaleX = (rawW > 0) ? (fbW / rawW) : 2;
        const int scaleY = (rawH > 0) ? (fbH / rawH) : 2;
        const int vpX0 = st.frame.vpX * scaleX;
        const int vpY0 = st.frame.vpY * scaleY;
        const int vpX1 = (st.frame.vpX + st.frame.vpW) * scaleX;
        const int vpY1 = (st.frame.vpY + st.frame.vpH) * scaleY;

        for (int y = 0; y < fbH; ++y) {
            const int sy = (scaleY > 0) ? (y / scaleY) : y;
            const bool inY = (y >= vpY0 && y < vpY1);
            const size_t row = static_cast<size_t>(y) * static_cast<size_t>(fbW);
            const uint8_t* rawRow = (raw && sy >= 0 && sy < rawH)
                                        ? (raw + static_cast<size_t>(sy) * static_cast<size_t>(rawW))
                                        : nullptr;
            for (int x = 0; x < fbW; ++x) {
                const bool inVp = inY && (x >= vpX0 && x < vpX1);
                if (!inVp) {
                    dst[row + static_cast<size_t>(x)] = DG_ScreenBuffer[row + static_cast<size_t>(x)] | 0xFF000000u;
                } else if (rawRow) {
                    const int sx = (scaleX > 0) ? (x / scaleX) : x;
                    if (sx >= 0 && sx < rawW && rawRow[sx] != SGPU_OVERLAY_SENTINEL) {
                        dst[row + static_cast<size_t>(x)] = DG_ScreenBuffer[row + static_cast<size_t>(x)] | 0xFF000000u;
                    }
                }
            }
        }
        st.has3DFrame = false;
    } else {
        // 2D screen (titlepic, menu, intermission, automap, wipe, or comparison mode):
        // rasterize as a fullscreen textured quad through SoftwareGPU.
        std::vector<uint32_t> pixels(static_cast<size_t>(fbW * fbH));
        for (size_t i = 0; i < pixels.size(); ++i) {
            pixels[i] = DG_ScreenBuffer[i] | 0xFF000000u;
        }
        st.screenTex2D.setData(fbW, fbH, std::move(pixels));
        st.gpu->drawTexturedQuad2D(st.screenTex2D, 0, 0, fbW, fbH);
    }

    ++st.totalFrames;
    if (!st.captured && st.captureAtFrame >= 0 && static_cast<int>(st.totalFrames) >= st.captureAtFrame) {
        saveFramebufferPPM(fb, st.capturePath);
        st.captured = true;
    }

    st.window.present(fb);

    ++st.fpsFrames;
    uint32_t now = Window::getTicksMs();
    if (now - st.fpsLastTick >= 1000) {
        int fps = static_cast<int>((st.fpsFrames * 1000u) / std::max(1u, now - st.fpsLastTick));
        st.updateWindowTitle(fps);
        st.fpsFrames = 0;
        st.fpsLastTick = now;
    }
}

// ---------------------------------------------------------------------------
// SoftwareGPU 3D hook callbacks (called from doom_hooks.c / r_main.c / i_video.c)
// ---------------------------------------------------------------------------

int Sgpu_IsRendererEnabled(void) {
    return state().useSoftwareGPU ? 1 : 0;
}

void Sgpu_SetPalette(const uint32_t* argb256) {
    if (!argb256) return;
    auto& st = state();
    std::copy(argb256, argb256 + 256, st.palette.begin());
}

void Sgpu_BeginFrame(const SgpuFrameInfo* info) {
    if (!info) return;
    auto& st = state();
    st.frame = *info;

    st.needsMapGeo = (info->episode != st.cachedEpisode ||
                      info->map != st.cachedMap ||
                      info->numSectors != st.cachedNumSectors ||
                      info->numLines != st.cachedNumLines);

    if (st.needsMapGeo) {
        st.cachedEpisode = info->episode;
        st.cachedMap = info->map;
        st.cachedNumSectors = info->numSectors;
        st.cachedNumLines = info->numLines;
        st.pendingSectorEdges.assign(static_cast<size_t>(std::max(0, info->numSectors)), {});
        st.sectorMeshes.clear();
    }

    st.frameSectors.assign(static_cast<size_t>(std::max(0, info->numSectors)), {});
    st.opaqueWalls.clear();
    st.maskedWalls.clear();
    st.sprites.clear();
}

int Sgpu_NeedsMapGeometry(void) {
    return state().needsMapGeo ? 1 : 0;
}

void Sgpu_AddMapEdge(float x1, float y1, float x2, float y2, int frontSector, int backSector) {
    auto& st = state();
    if (frontSector >= 0 && static_cast<size_t>(frontSector) < st.pendingSectorEdges.size()) {
        st.pendingSectorEdges[static_cast<size_t>(frontSector)].push_back({{x1, y1}, {x2, y2}});
    }
    if (backSector >= 0 && static_cast<size_t>(backSector) < st.pendingSectorEdges.size()) {
        st.pendingSectorEdges[static_cast<size_t>(backSector)].push_back({{x2, y2}, {x1, y1}});
    }
}

void Sgpu_FinalizeMapGeometry(void) {
    auto& st = state();
    st.sectorMeshes.resize(st.pendingSectorEdges.size());
    size_t totalTris = 0;
    for (size_t i = 0; i < st.pendingSectorEdges.size(); ++i) {
        st.sectorMeshes[i] = buildSectorMesh(st.pendingSectorEdges[i]);
        totalTris += st.sectorMeshes[i].tris.size();
    }
    st.pendingSectorEdges.clear();
    st.needsMapGeo = false;
    std::cout << "SoftwareGPU: triangulated E" << st.cachedEpisode << "M" << st.cachedMap
              << " (" << st.sectorMeshes.size() << " sectors, " << totalTris << " floor/ceiling tris)\n";
}

void Sgpu_SubmitSector(int sectorIdx, float floorZ, float ceilZ,
                       int floorPic, int ceilPic, int isSkyCeil, int lightLevel) {
    auto& st = state();
    if (sectorIdx < 0 || static_cast<size_t>(sectorIdx) >= st.frameSectors.size()) return;
    st.frameSectors[static_cast<size_t>(sectorIdx)] = {
        floorZ, ceilZ, floorPic, ceilPic, isSkyCeil != 0, lightLevel
    };
}

void Sgpu_SubmitWall(const SgpuWallQuad* wall) {
    if (!wall) return;
    auto& st = state();
    if (wall->masked) {
        st.maskedWalls.push_back(*wall);
    } else {
        st.opaqueWalls.push_back(*wall);
    }
}

void Sgpu_SubmitSprite(const SgpuSpriteDesc* sprite) {
    if (!sprite) return;
    state().sprites.push_back(*sprite);
}

void Sgpu_EndFrame(void) {
    auto& st = state();
    if (!st.gpu) return;

    int rawW = 0, rawH = 0;
    Sgpu_GetVideoBuffer(&rawW, &rawH);
    const int scaleX = (rawW > 0) ? (SGPU_DOOM_FB_WIDTH / rawW) : 2;
    const int scaleY = (rawH > 0) ? (SGPU_DOOM_FB_HEIGHT / rawH) : 2;
    const int vpX = st.frame.vpX * scaleX;
    const int vpY = st.frame.vpY * scaleY;
    const int vpW = st.frame.vpW * scaleX;
    const int vpH = st.frame.vpH * scaleY;

    if (vpW <= 0 || vpH <= 0) return;

    sgpu::GPU& gpu = *st.gpu;
    gpu.resetStats();
    gpu.setViewport(vpX, vpY, vpW, vpH);

    // Clear depth and paint DOOM sky backdrop inside the viewport.
    drawSkyBackdrop(st, vpX, vpY, vpW, vpH);

    // Build view and projection matrices in DOOM world space (X east, Y north, Z up).
    const float cosY = std::cos(st.frame.viewYaw);
    const float sinY = std::sin(st.frame.viewYaw);
    const sgpu::Vec3 eye{st.frame.viewX, st.frame.viewY, st.frame.viewZ};
    const sgpu::Vec3 forward{cosY, sinY, 0.0f};
    const sgpu::Vec3 right{sinY, -cosY, 0.0f};
    const sgpu::Vec3 up{0.0f, 0.0f, 1.0f};

    // Classic DOOM uses 90 deg horizontal FOV and 1.2 vertical pixel stretch.
    // Scaling aspect by viewport (vpW/vpH) / 1.2 keeps exact vanilla proportions
    // whether the status bar is visible (320x168) or hidden (320x200).
    const float aspect = (static_cast<float>(vpW) / static_cast<float>(std::max(1, vpH))) / 1.2f;
    const float vFov = 2.0f * std::atan(1.0f / std::max(0.5f, aspect));
    constexpr float NEAR_Z = 4.0f;
    constexpr float FAR_Z = 8192.0f;

    sgpu::Mat4 view = sgpu::Mat4::lookAt(eye, eye + forward, up);
    sgpu::Mat4 proj = sgpu::Mat4::perspective(vFov, aspect, NEAR_Z, FAR_Z);
    sgpu::Mat4 mvp = proj * view;

    sgpu::Uniforms u;
    u.mvp = mvp;
    u.palette = st.palette.data();
    u.wrapUV = true;
    u.alphaTest = false;
    u.distanceDimming = true;
    u.dimStart = 128.0f;
    u.dimRange = 2200.0f;
    u.minLight = 0.22f;
    u.visualizeDepth = st.visualizeDepth;
    u.fullBright = (st.frame.fixedColormap > 0);
    u.invertColors = (st.frame.fixedColormap == 32);

    sgpu::RasterState rs;
    rs.depthTest = true;
    rs.depthWrite = true;
    rs.cullMode = sgpu::CullMode::Back;
    rs.wireframe = st.wireframe;
    rs.wireframeColor = 0xFF33FF77u;

    gpu.setRasterState(rs);

    // Helper for quick 2D front-facing / behind-camera rejection in DOOM XY plane.
    auto isBehindNear = [&](float x, float y) {
        return ((x - eye.x) * cosY + (y - eye.y) * sinY) < NEAR_Z;
    };

    // Pass 1: Opaque walls (front-to-back? Sort skipped for simplicity; early-Z still helps).
    for (const auto& w : st.opaqueWalls) {
        if (isBehindNear(w.x1, w.y1) && isBehindNear(w.x2, w.y2)) continue;
        // 2D backface cull: front side is on the right of (x1,y1)->(x2,y2).
        float sideCheck = (w.x2 - w.x1) * (eye.y - w.y1) - (w.y2 - w.y1) * (eye.x - w.x1);
        if (sideCheck >= 0.0f) continue;

        const IndexedTexture* tex = st.getWallTex(w.textureNum);
        if (!tex) continue;

        u.indexedTex = tex;
        u.alphaTest = false;
        u.wrapUV = true;
        gpu.setUniforms(u);

        float light = lightByteToFloat(w.lightLevel);
        sgpu::Vertex v0{{w.x1, w.y1, w.botZ}, {w.u1, w.vBot}, {1, 1, 1, 1}, light};
        sgpu::Vertex v1{{w.x2, w.y2, w.botZ}, {w.u2, w.vBot}, {1, 1, 1, 1}, light};
        sgpu::Vertex v2{{w.x2, w.y2, w.topZ}, {w.u2, w.vTop}, {1, 1, 1, 1}, light};
        sgpu::Vertex v3{{w.x1, w.y1, w.topZ}, {w.u1, w.vTop}, {1, 1, 1, 1}, light};
        gpu.drawQuad(v0, v1, v2, v3);
    }

    // Pass 2: Floors and ceilings.
    for (size_t s = 0; s < st.sectorMeshes.size() && s < st.frameSectors.size(); ++s) {
        const SectorMesh& mesh = st.sectorMeshes[s];
        if (!mesh.valid) continue;

        // Quick 2D AABB near-plane cull.
        float maxDot = std::max(
            std::max((mesh.minX - eye.x) * cosY + (mesh.minY - eye.y) * sinY,
                     (mesh.maxX - eye.x) * cosY + (mesh.minY - eye.y) * sinY),
            std::max((mesh.minX - eye.x) * cosY + (mesh.maxY - eye.y) * sinY,
                     (mesh.maxX - eye.x) * cosY + (mesh.maxY - eye.y) * sinY)
        );
        if (maxDot < NEAR_Z) continue;

        const SectorDrawInfo& sec = st.frameSectors[s];
        const float light = lightByteToFloat(sec.lightLevel);
        constexpr float INV_64 = 1.0f / 64.0f;

        if (sec.floorZ < eye.z) {
            const IndexedTexture* fTex = st.getFlatTex(sec.floorPic);
            if (fTex) {
                u.indexedTex = fTex;
                u.alphaTest = false;
                u.wrapUV = true;
                gpu.setUniforms(u);
                for (const auto& t : mesh.tris) {
                    sgpu::Vertex v0{{t.p0.x, t.p0.y, sec.floorZ}, {t.p0.x * INV_64, -t.p0.y * INV_64}, {1, 1, 1, 1}, light};
                    sgpu::Vertex v1{{t.p1.x, t.p1.y, sec.floorZ}, {t.p1.x * INV_64, -t.p1.y * INV_64}, {1, 1, 1, 1}, light};
                    sgpu::Vertex v2{{t.p2.x, t.p2.y, sec.floorZ}, {t.p2.x * INV_64, -t.p2.y * INV_64}, {1, 1, 1, 1}, light};
                    gpu.drawTriangle(v0, v1, v2);
                }
            }
        }

        if (!sec.isSkyCeil && sec.ceilZ > eye.z) {
            const IndexedTexture* cTex = st.getFlatTex(sec.ceilPic);
            if (cTex) {
                u.indexedTex = cTex;
                u.alphaTest = false;
                u.wrapUV = true;
                gpu.setUniforms(u);
                for (const auto& t : mesh.tris) {
                    // Reverse winding so ceiling faces downward (-Z).
                    sgpu::Vertex v0{{t.p0.x, t.p0.y, sec.ceilZ}, {t.p0.x * INV_64, -t.p0.y * INV_64}, {1, 1, 1, 1}, light};
                    sgpu::Vertex v1{{t.p2.x, t.p2.y, sec.ceilZ}, {t.p2.x * INV_64, -t.p2.y * INV_64}, {1, 1, 1, 1}, light};
                    sgpu::Vertex v2{{t.p1.x, t.p1.y, sec.ceilZ}, {t.p1.x * INV_64, -t.p1.y * INV_64}, {1, 1, 1, 1}, light};
                    gpu.drawTriangle(v0, v1, v2);
                }
            }
        }
    }

    // Pass 3: Masked 2-sided midtextures (bars, grates).
    for (const auto& w : st.maskedWalls) {
        if (isBehindNear(w.x1, w.y1) && isBehindNear(w.x2, w.y2)) continue;
        float sideCheck = (w.x2 - w.x1) * (eye.y - w.y1) - (w.y2 - w.y1) * (eye.x - w.x1);
        if (sideCheck >= 0.0f) continue;

        const IndexedTexture* tex = st.getWallTex(w.textureNum);
        if (!tex) continue;

        u.indexedTex = tex;
        u.alphaTest = tex->hasTransparency();
        u.wrapUV = true;
        gpu.setUniforms(u);

        float light = lightByteToFloat(w.lightLevel);
        sgpu::Vertex v0{{w.x1, w.y1, w.botZ}, {w.u1, w.vBot}, {1, 1, 1, 1}, light};
        sgpu::Vertex v1{{w.x2, w.y2, w.botZ}, {w.u2, w.vBot}, {1, 1, 1, 1}, light};
        sgpu::Vertex v2{{w.x2, w.y2, w.topZ}, {w.u2, w.vTop}, {1, 1, 1, 1}, light};
        sgpu::Vertex v3{{w.x1, w.y1, w.topZ}, {w.u1, w.vTop}, {1, 1, 1, 1}, light};
        gpu.drawQuad(v0, v1, v2, v3);
    }

    // Pass 4: Billboarded sprites (monsters, pickups, barrels, projectiles).
    rs.wireframeColor = 0xFFFFAA33u;
    gpu.setRasterState(rs);
    for (const auto& sp : st.sprites) {
        float fwdDist = (sp.x - eye.x) * cosY + (sp.y - eye.y) * sinY;
        if (fwdDist < NEAR_Z || fwdDist > FAR_Z) continue;

        const IndexedTexture* tex = st.getSpriteTex(sp.spriteLump);
        if (!tex) continue;

        float leftDist = sp.flip ? (sp.width - sp.leftOffset) : sp.leftOffset;
        float rightDist = sp.width - leftDist;
        float topZ = sp.z + sp.topOffset;
        float botZ = topZ - sp.height;

        sgpu::Vec3 base{sp.x, sp.y, 0.0f};
        sgpu::Vec3 pLeft = base - right * leftDist;
        sgpu::Vec3 pRight = base + right * rightDist;

        float uL = sp.flip ? 1.0f : 0.0f;
        float uR = sp.flip ? 0.0f : 1.0f;
        float light = (sp.fullBright || st.frame.fixedColormap > 0)
                          ? 1.0f
                          : lightByteToFloat(sp.lightLevel);
        sgpu::Vec4 tint = sp.fuzzy ? sgpu::Vec4{0.35f, 0.35f, 0.35f, 1.0f}
                                   : sgpu::Vec4{1.0f, 1.0f, 1.0f, 1.0f};

        u.indexedTex = tex;
        u.alphaTest = true;
        u.wrapUV = false;
        u.fullBright = (sp.fullBright != 0 || st.frame.fixedColormap > 0);
        gpu.setUniforms(u);

        sgpu::Vertex v0{{pLeft.x,  pLeft.y,  botZ}, {uL, 1.0f}, tint, light};
        sgpu::Vertex v1{{pRight.x, pRight.y, botZ}, {uR, 1.0f}, tint, light};
        sgpu::Vertex v2{{pRight.x, pRight.y, topZ}, {uR, 0.0f}, tint, light};
        sgpu::Vertex v3{{pLeft.x,  pLeft.y,  topZ}, {uL, 0.0f}, tint, light};
        gpu.drawQuad(v0, v1, v2, v3);
    }

    st.has3DFrame = true;
}

} // extern "C"

bool sgpuDoomIsRunning() {
    return state().running;
}

void sgpuDoomRequestQuit() {
    state().running = false;
}

void sgpuDoomShutdown() {
    auto& st = state();
    st.window.shutdown();
    st.gpu.reset();
    st.wallCache.clear();
    st.flatCache.clear();
    st.spriteCache.clear();
    st.sectorMeshes.clear();
}

void sgpuDoomSetDebugCapturePath(const char* ppmPath, int captureAtFrame) {
    auto& st = state();
    st.capturePath = ppmPath ? ppmPath : "";
    st.captureAtFrame = captureAtFrame;
    st.captured = false;
}
