/*
 * File: DoomBridge.h
 *
 * Purpose:
 * Declares the C/C++ bridge between doomgeneric (Chocolate Doom game logic)
 * and the SoftwareGPU CPU rendering pipeline and SDL2 Window wrapper.
 *
 * Responsibilities:
 * - Provide C-linkage callbacks invoked by doom_hooks.c and patched hooks in
 *   r_main.c / i_video.c / r_data.c without exposing DOOM C headers to C++.
 * - Provide C++ lifecycle helpers called by main.cpp to run and inspect the
 *   DOOM session.
 *
 * Interfaces and dependencies:
 * - Uses only <stdint.h> so it compiles cleanly under both C11 and C++17.
 * - Implemented by src/doom/DoomBridge.cpp (C++17) and src/doom/doom_hooks.c (C11).
 *
 * Implementation work belonging here:
 * - Plain-C transfer structs and extern "C" function prototypes.
 *
 * Work belonging elsewhere:
 * - All 3D math, clipping, and rasterization belong in GPU/Rasterizer.
 * - DOOM game simulation belongs in third_party/doomgeneric.
 *
 * Invariants:
 * - SGPU_OVERLAY_SENTINEL (247) is written into DOOM's 320x200 I_VideoBuffer
 *   viewport before 2D HUD/weapon/menu overlays so DG_DrawFrame can composite
 *   only newly drawn 2D overlay pixels onto SoftwareGPU's 640x400 3D output.
 */

// Ensure this header is only included once per translation unit.
#pragma once

// Standard C fixed-width integer types (uint32_t) compatible with both C11 and C++17.
#include <stdint.h>

// Internal SoftwareGPU framebuffer width in pixels (2x DOOM's 320x200).
#define SGPU_DOOM_FB_WIDTH  640
// Internal SoftwareGPU framebuffer height in pixels (2x DOOM's 320x200).
#define SGPU_DOOM_FB_HEIGHT 400
// Sentinel palette index marking untouched viewport pixels before 2D HUD compositing.
#define SGPU_OVERLAY_SENTINEL 247

// Expose C linkage for shared structs and callbacks when compiled as C++.
#ifdef __cplusplus
extern "C" {
#endif

// Per-frame camera, viewport, map, and lighting state passed from DOOM to SoftwareGPU.
typedef struct SgpuFrameInfo {
    // Camera world-space X coordinate in DOOM map units.
    float viewX;
    // Camera world-space Y coordinate in DOOM map units.
    float viewY;
    // Camera world-space Z (eye height) coordinate in DOOM map units.
    float viewZ;
    // Camera horizontal facing angle.
    float viewYaw;       // Radians, 0 = +X (east), +PI/2 = +Y (north)
    // Viewport left X offset.
    int vpX;             // Viewport in 320x200 DOOM screen coordinates
    // Viewport top Y offset in 320x200 DOOM screen coordinates.
    int vpY;
    // Viewport width in 320x200 DOOM screen coordinates.
    int vpW;
    // Viewport height in 320x200 DOOM screen coordinates.
    int vpH;
    // Active DOOM episode number (e.g. 1..4).
    int episode;
    // Active DOOM map/mission number (e.g. 1..9 or 1..32).
    int map;
    // Total number of sectors in the currently loaded level.
    int numSectors;
    // Total number of linedefs in the currently loaded level.
    int numLines;
    // Additive temporary brightness boost (e.g. weapon fire).
    int extraLight;      // 0..255 bonus from muzzle flash
    // Override colormap index when a powerup alters lighting.
    int fixedColormap;   // Non-zero during invulnerability (32) or lite-amp (1)
    // DOOM texture index used to render the sky backdrop.
    int skyTexture;
    // DOOM flat lump index representing the sky flat (e.g. F_SKY1).
    int skyFlatNum;
    // Current level elapsed time in tics (35 Hz).
    int levelTime;
} SgpuFrameInfo;

// Plain-C descriptor for a vertical wall segment quad (upper, middle, or lower).
typedef struct SgpuWallQuad {
    // Start endpoint X and Y in DOOM map coordinates.
    float x1, y1;        // Left endpoint when viewed from this wall's front
    // End endpoint X and Y in DOOM map coordinates.
    float x2, y2;        // Right endpoint
    // Bottom and top vertical heights of the wall quad.
    float botZ, topZ;    // World Z bounds
    // Horizontal texture coordinates at the left and right endpoints.
    float u1, u2;        // Horizontal UVs (in texel units before dividing by texW, or already normalized)
    // Vertical texture coordinates at the top and bottom edges.
    float vTop, vBot;    // Vertical UVs (already normalized)
    // Wall texture identifier after DOOM's animation translation table.
    int textureNum;      // Translated DOOM texture index (> 0)
    // Effective sector lighting level for this wall segment.
    int lightLevel;      // 0..255 (with fake contrast and extralight applied)
    // Flag indicating whether transparent texels should be discarded.
    int masked;          // Non-zero for 2-sided midtextures with alpha cutout
} SgpuWallQuad;

// Plain-C descriptor for a camera-facing billboard sprite (mobj/thing).
typedef struct SgpuSpriteDesc {
    // Sprite anchor coordinates in DOOM world space.
    float x, y, z;       // World position (feet)
    // Sprite patch horizontal extent.
    float width;         // Patch width in world units
    // Sprite patch vertical extent.
    float height;        // Patch height in world units
    // Horizontal pivot offset from the patch's left edge.
    float leftOffset;    // Patch left offset
    // Vertical pivot offset from the patch's top edge.
    float topOffset;     // Patch top offset
    // Sprite patch lump index offset from DOOM's first sprite lump.
    int spriteLump;      // Relative to firstspritelump
    // Mirroring flag for symmetric sprite rotations.
    int flip;            // Non-zero to mirror horizontally
    // Sector lighting level at the sprite's position.
    int lightLevel;      // 0..255
    // Full-brightness flag for glowing projectiles, pickups, and muzzle flashes.
    int fullBright;      // Non-zero if FF_FULLBRIGHT
    // Fuzzy rendering flag for spectres / partial invisibility powerup.
    int fuzzy;           // Non-zero for partial invisibility (spectres)
} SgpuSpriteDesc;

// Called by r_main.c / i_video.c / doom_hooks.c -> implemented in DoomBridge.cpp
// Return non-zero if the SoftwareGPU 3D renderer hook is active.
int  Sgpu_IsRendererEnabled(void);
// Upload the active 256-entry ARGB8888 palette (from DOOM's PLAYPAL).
void Sgpu_SetPalette(const uint32_t* argb256);
// Begin a new 3D frame, configuring the camera, viewport, and map state.
void Sgpu_BeginFrame(const SgpuFrameInfo* info);
// Return non-zero if the bridge needs the current map's linedef edges uploaded.
int  Sgpu_NeedsMapGeometry(void);
// Submit a single linedef edge with its front and back sector indices (-1 if none).
void Sgpu_AddMapEdge(float x1, float y1, float x2, float y2, int frontSector, int backSector);
// Build cached sector floor/ceiling polygons after all map edges are submitted.
void Sgpu_FinalizeMapGeometry(void);
// Submit a visible sector's floor and ceiling heights, flats, sky flag, and lighting.
void Sgpu_SubmitSector(int sectorIdx, float floorZ, float ceilZ,
                       int floorPic, int ceilPic, int isSkyCeil, int lightLevel);
// Submit a visible wall quad for SoftwareGPU rasterization.
void Sgpu_SubmitWall(const SgpuWallQuad* wall);
// Submit a visible billboard sprite for SoftwareGPU rasterization.
void Sgpu_SubmitSprite(const SgpuSpriteDesc* sprite);
// Finish the 3D frame (e.g. flush deferred/masked/sprite geometry and update stats).
void Sgpu_EndFrame(void);

// Called by r_main.c -> implemented in doom_hooks.c
// Entry point invoked in place of DOOM's software R_RenderPlayerView.
void Sgpu_RenderPlayerView(void);

// Called by DoomBridge.cpp -> implemented in doom_hooks.c / r_data.c
// Decode a composite DOOM wall texture into palette indices and an opacity mask.
int  Sgpu_DecodeWallTexture(int texnum, int* outW, int* outH,
                            unsigned char* outIndices, unsigned char* outOpaque,
                            int* outHasTransparency);
// Copy the 64x64 (4096-byte) raw palette indices of a DOOM flat lump into out4096.
int  Sgpu_GetFlatData(int flatPic, unsigned char* out4096);
// Decode a DOOM sprite patch lump into palette indices and an opacity mask.
int  Sgpu_DecodeSpriteLump(int spriteLump, int* outW, int* outH,
                           unsigned char* outIndices, unsigned char* outOpaque);
// Return a pointer to DOOM's 8-bit I_VideoBuffer along with its width and height.
const unsigned char* Sgpu_GetVideoBuffer(int* outW, int* outH);
// Query the width and height in texels of a DOOM wall texture without decoding it.
int  Sgpu_GetWallTextureDims(int texnum, int* outW, int* outH);

// Close extern "C" linkage and declare C++-only host helpers.
#ifdef __cplusplus
} // extern "C"

// C++ host control helpers (implemented in DoomBridge.cpp)
// Return true while the hosted DOOM session and window remain active.
bool sgpuDoomIsRunning();
// Signal the hosted DOOM loop to exit cleanly.
void sgpuDoomRequestQuit();
// Shut down the DOOM bridge, SoftwareGPU instance, and associated window.
void sgpuDoomShutdown();
// Schedule saving a debug PPM screenshot of the framebuffer at captureAtFrame.
void sgpuDoomSetDebugCapturePath(const char* ppmPath, int captureAtFrame);
// End C++-only section.
#endif
