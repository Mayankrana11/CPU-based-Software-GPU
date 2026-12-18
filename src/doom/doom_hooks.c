/*
 * File: doom_hooks.c
 *
 * Purpose:
 * Extracts live DOOM level geometry, sectors, walls, sprites, and texture/flat
 * lumps from doomgeneric's internal C structs and submits them to SoftwareGPU
 * via the C ABI declared in include/DoomBridge.h.
 *
 * Responsibilities:
 * - Implement Sgpu_RenderPlayerView(), called from r_main.c in place of DOOM's
 *   original BSP/plane/masked drawers when SoftwareGPU is active.
 * - Clear DOOM's 320x200 I_VideoBuffer viewport to SGPU_OVERLAY_SENTINEL and
 *   invoke R_DrawPlayerSprites() after submitting 3D geometry so weapon, HUD,
 *   and menu overlays composite cleanly over the 640x400 SoftwareGPU output.
 * - Decode DOOM flats and sprite patches on demand for SoftwareGPU's cache.
 *
 * Interfaces and dependencies:
 * - Compiled as C11 against third_party/doomgeneric/doomgeneric headers.
 * - Calls Sgpu_* functions implemented in src/doom/DoomBridge.cpp and
 *   Sgpu_DecodeWallTexture() in r_data.c.
 *
 * Implementation work belonging here:
 * - DOOM fixed-point to float conversion, wall pegging math, sprite rotation
 *   selection, and patch column unpacking.
 *
 * Work belonging elsewhere:
 * - 3D transforms, sector triangulation, clipping, and rasterization live in
 *   C++ (DoomBridge.cpp, GPU.cpp, Rasterizer.cpp).
 *
 * Invariants:
 * - Wall endpoints are ordered (left, right) as seen from the wall's visible
 *   side so SoftwareGPU back-face culling (CCW front) matches DOOM's sidedefs.
 */

#include <math.h>
#include <string.h>

#include "doomdef.h"
#include "doomdata.h"
#include "doomstat.h"
#include "i_swap.h"
#include "i_video.h"
#include "m_fixed.h"
#include "p_mobj.h"
#include "r_data.h"
#include "r_defs.h"
#include "r_draw.h"
#include "r_local.h"
#include "r_main.h"
#include "r_plane.h"
#include "r_sky.h"
#include "r_state.h"
#include "r_things.h"
#include "v_patch.h"
#include "w_wad.h"
#include "z_zone.h"

#include "../../include/DoomBridge.h"

extern void R_DrawPlayerSprites(void);

#define FIXED_TO_FLOAT(x) ((float)(x) * (1.0f / 65536.0f))
#define ANGLE_TO_RAD      (6.28318530717958647692 / 4294967296.0)

static int clampLight(int l) {
    if (l < 0) return 0;
    if (l > 255) return 255;
    return l;
}

int Sgpu_GetWallTextureDims(int texnum, int* outW, int* outH) {
    return Sgpu_DecodeWallTexture(texnum, outW, outH, NULL, NULL, NULL);
}

int Sgpu_GetFlatData(int flatPic, unsigned char* out4096) {
    if (!out4096 || flatPic < 0) return 0;
    const void* data = W_CacheLumpNum(firstflat + flatPic, PU_CACHE);
    if (!data) return 0;
    memcpy(out4096, data, 4096);
    return 1;
}

int Sgpu_DecodeSpriteLump(int spriteLump, int* outW, int* outH,
                          unsigned char* outIndices, unsigned char* outOpaque) {
    if (spriteLump < 0 || spriteLump >= numspritelumps) return 0;
    patch_t* patch = (patch_t*)W_CacheLumpNum(firstspritelump + spriteLump, PU_CACHE);
    if (!patch) return 0;

    int w = SHORT(patch->width);
    int h = SHORT(patch->height);
    if (w <= 0 || h <= 0) return 0;

    if (outW) *outW = w;
    if (outH) *outH = h;
    if (!outIndices || !outOpaque) return 1;

    memset(outIndices, 0, (size_t)(w * h));
    memset(outOpaque, 0, (size_t)(w * h));

    for (int x = 0; x < w; ++x) {
        column_t* col = (column_t*)((byte*)patch + LONG(patch->columnofs[x]));
        while (col->topdelta != 0xff) {
            const byte* src = (const byte*)col + 3;
            int count = col->length;
            int top = col->topdelta;
            for (int y = 0; y < count; ++y) {
                int dy = top + y;
                if (dy >= 0 && dy < h) {
                    int idx = dy * w + x;
                    outIndices[idx] = src[y];
                    outOpaque[idx] = 1;
                }
            }
            col = (column_t*)((byte*)col + col->length + 4);
        }
    }
    return 1;
}

const unsigned char* Sgpu_GetVideoBuffer(int* outW, int* outH) {
    if (outW) *outW = SCREENWIDTH;
    if (outH) *outH = SCREENHEIGHT;
    return I_VideoBuffer;
}

static void submitSidedefWalls(const line_t* line, const side_t* side,
                               const sector_t* front, const sector_t* back,
                               float x1, float y1, float x2, float y2,
                               float len, int extraLightBonus) {
    if (!side || !front) return;

    int baseLight = front->lightlevel + extraLightBonus;
    // Authentic DOOM fake contrast for orthogonal walls.
    if (line->v1->y == line->v2->y) {
        baseLight -= 16;
    } else if (line->v1->x == line->v2->x) {
        baseLight += 16;
    }
    baseLight = clampLight(baseLight);

    const float fFloor = FIXED_TO_FLOAT(front->floorheight);
    const float fCeil  = FIXED_TO_FLOAT(front->ceilingheight);
    const float texOffX = FIXED_TO_FLOAT(side->textureoffset);
    const float texOffY = FIXED_TO_FLOAT(side->rowoffset);
    const int flags = line->flags;

    if (!back) {
        // One-sided solid wall.
        int tex = side->midtexture;
        if (tex <= 0 || fCeil <= fFloor) return;
        tex = texturetranslation[tex];
        int tw = 64, th = 128;
        if (!Sgpu_GetWallTextureDims(tex, &tw, &th) || tw <= 0 || th <= 0) return;

        float ftw = (float)tw;
        float fth = (float)th;
        float vTop, vBot;
        if (flags & ML_DONTPEGBOTTOM) {
            vBot = 1.0f + texOffY / fth;
            vTop = vBot - (fCeil - fFloor) / fth;
        } else {
            vTop = texOffY / fth;
            vBot = vTop + (fCeil - fFloor) / fth;
        }

        SgpuWallQuad q;
        q.x1 = x1; q.y1 = y1; q.x2 = x2; q.y2 = y2;
        q.botZ = fFloor; q.topZ = fCeil;
        q.u1 = texOffX / ftw;
        q.u2 = (texOffX + len) / ftw;
        q.vTop = vTop;
        q.vBot = vBot;
        q.textureNum = tex;
        q.lightLevel = baseLight;
        q.masked = 0;
        Sgpu_SubmitWall(&q);
        return;
    }

    const float bFloor = FIXED_TO_FLOAT(back->floorheight);
    const float bCeil  = FIXED_TO_FLOAT(back->ceilingheight);
    const int bothSky = (front->ceilingpic == skyflatnum && back->ceilingpic == skyflatnum);

    // Upper wall (skip between two sky ceilings, matching vanilla DOOM).
    if (!bothSky && fCeil > bCeil && side->toptexture > 0) {
        int tex = texturetranslation[side->toptexture];
        int tw = 64, th = 128;
        if (Sgpu_GetWallTextureDims(tex, &tw, &th) && tw > 0 && th > 0) {
            float ftw = (float)tw;
            float fth = (float)th;
            float vTop, vBot;
            if (flags & ML_DONTPEGTOP) {
                vTop = texOffY / fth;
                vBot = vTop + (fCeil - bCeil) / fth;
            } else {
                vBot = 1.0f + texOffY / fth;
                vTop = vBot - (fCeil - bCeil) / fth;
            }
            SgpuWallQuad q;
            q.x1 = x1; q.y1 = y1; q.x2 = x2; q.y2 = y2;
            q.botZ = bCeil; q.topZ = fCeil;
            q.u1 = texOffX / ftw;
            q.u2 = (texOffX + len) / ftw;
            q.vTop = vTop;
            q.vBot = vBot;
            q.textureNum = tex;
            q.lightLevel = baseLight;
            q.masked = 0;
            Sgpu_SubmitWall(&q);
        }
    }

    // Lower wall.
    if (bFloor > fFloor && side->bottomtexture > 0) {
        int tex = texturetranslation[side->bottomtexture];
        int tw = 64, th = 128;
        if (Sgpu_GetWallTextureDims(tex, &tw, &th) && tw > 0 && th > 0) {
            float ftw = (float)tw;
            float fth = (float)th;
            float vTop, vBot;
            if (flags & ML_DONTPEGBOTTOM) {
                vTop = (fCeil - bFloor + texOffY) / fth;
                vBot = vTop + (bFloor - fFloor) / fth;
            } else {
                vTop = texOffY / fth;
                vBot = vTop + (bFloor - fFloor) / fth;
            }
            SgpuWallQuad q;
            q.x1 = x1; q.y1 = y1; q.x2 = x2; q.y2 = y2;
            q.botZ = fFloor; q.topZ = bFloor;
            q.u1 = texOffX / ftw;
            q.u2 = (texOffX + len) / ftw;
            q.vTop = vTop;
            q.vBot = vBot;
            q.textureNum = tex;
            q.lightLevel = baseLight;
            q.masked = 0;
            Sgpu_SubmitWall(&q);
        }
    }

    // Two-sided masked middle texture (non-repeating vertically).
    if (side->midtexture > 0) {
        float openBot = (fFloor > bFloor) ? fFloor : bFloor;
        float openTop = (fCeil < bCeil) ? fCeil : bCeil;
        if (openTop > openBot) {
            int tex = texturetranslation[side->midtexture];
            int tw = 64, th = 128;
            if (Sgpu_GetWallTextureDims(tex, &tw, &th) && tw > 0 && th > 0) {
                float ftw = (float)tw;
                float fth = (float)th;
                float wallTop, wallBot;
                if (flags & ML_DONTPEGBOTTOM) {
                    wallBot = openBot + texOffY;
                    wallTop = wallBot + fth;
                } else {
                    wallTop = openTop + texOffY;
                    wallBot = wallTop - fth;
                }
                float drawTop = (wallTop < openTop) ? wallTop : openTop;
                float drawBot = (wallBot > openBot) ? wallBot : openBot;
                if (drawTop > drawBot) {
                    float vTop = (wallTop - drawTop) / fth;
                    float vBot = (wallTop - drawBot) / fth;
                    SgpuWallQuad q;
                    q.x1 = x1; q.y1 = y1; q.x2 = x2; q.y2 = y2;
                    q.botZ = drawBot; q.topZ = drawTop;
                    q.u1 = texOffX / ftw;
                    q.u2 = (texOffX + len) / ftw;
                    q.vTop = vTop;
                    q.vBot = vBot;
                    q.textureNum = tex;
                    q.lightLevel = baseLight;
                    q.masked = 1;
                    Sgpu_SubmitWall(&q);
                }
            }
        }
    }
}

void Sgpu_RenderPlayerView(void) {
    // 1. Clear DOOM's 320x200 3D viewport with sentinel so newly drawn 2D
    //    overlays (weapon psprites, HUD text, pause graphic, menus) can be
    //    composited accurately on top of SoftwareGPU's 640x400 3D framebuffer.
    if (I_VideoBuffer) {
        int vx0 = viewwindowx;
        int vy0 = viewwindowy;
        int vx1 = vx0 + scaledviewwidth;
        int vy1 = vy0 + viewheight;
        if (vx0 < 0) vx0 = 0;
        if (vy0 < 0) vy0 = 0;
        if (vx1 > SCREENWIDTH) vx1 = SCREENWIDTH;
        if (vy1 > SCREENHEIGHT) vy1 = SCREENHEIGHT;
        int span = vx1 - vx0;
        if (span > 0) {
            for (int y = vy0; y < vy1; ++y) {
                memset(I_VideoBuffer + y * SCREENWIDTH + vx0, SGPU_OVERLAY_SENTINEL, (size_t)span);
            }
        }
    }

    int extraLightBonus = extralight * 16;

    SgpuFrameInfo info;
    info.viewX = FIXED_TO_FLOAT(viewx);
    info.viewY = FIXED_TO_FLOAT(viewy);
    info.viewZ = FIXED_TO_FLOAT(viewz);
    info.viewYaw = (float)((double)viewangle * ANGLE_TO_RAD);
    info.vpX = viewwindowx;
    info.vpY = viewwindowy;
    info.vpW = scaledviewwidth;
    info.vpH = viewheight;
    info.episode = gameepisode;
    info.map = gamemap;
    info.numSectors = numsectors;
    info.numLines = numlines;
    info.extraLight = extraLightBonus;
    info.fixedColormap = viewplayer ? viewplayer->fixedcolormap : 0;
    info.skyTexture = (skytexture > 0) ? texturetranslation[skytexture] : 0;
    info.skyFlatNum = skyflatnum;
    info.levelTime = leveltime;

    Sgpu_BeginFrame(&info);

    // 2. Upload static linedef topology once per map load for sector triangulation.
    if (Sgpu_NeedsMapGeometry()) {
        for (int i = 0; i < numlines; ++i) {
            const line_t* line = &lines[i];
            int fIdx = line->frontsector ? (int)(line->frontsector - sectors) : -1;
            int bIdx = line->backsector  ? (int)(line->backsector - sectors)  : -1;
            if (fIdx == bIdx) continue;
            Sgpu_AddMapEdge(
                FIXED_TO_FLOAT(line->v1->x), FIXED_TO_FLOAT(line->v1->y),
                FIXED_TO_FLOAT(line->v2->x), FIXED_TO_FLOAT(line->v2->y),
                fIdx, bIdx
            );
        }
        Sgpu_FinalizeMapGeometry();
    }

    // 3. Submit live sectors (floors & ceilings).
    for (int i = 0; i < numsectors; ++i) {
        const sector_t* sec = &sectors[i];
        int fPic = flattranslation ? flattranslation[sec->floorpic] : sec->floorpic;
        int cPic = flattranslation ? flattranslation[sec->ceilingpic] : sec->ceilingpic;
        int isSky = (sec->ceilingpic == skyflatnum) ? 1 : 0;
        int light = clampLight(sec->lightlevel + extraLightBonus);
        Sgpu_SubmitSector(i,
                          FIXED_TO_FLOAT(sec->floorheight),
                          FIXED_TO_FLOAT(sec->ceilingheight),
                          fPic, cPic, isSky, light);
    }

    // 4. Submit live linedef walls.
    for (int i = 0; i < numlines; ++i) {
        const line_t* line = &lines[i];
        float x1 = FIXED_TO_FLOAT(line->v1->x);
        float y1 = FIXED_TO_FLOAT(line->v1->y);
        float x2 = FIXED_TO_FLOAT(line->v2->x);
        float y2 = FIXED_TO_FLOAT(line->v2->y);
        float dx = x2 - x1;
        float dy = y2 - y1;
        float len = sqrtf(dx * dx + dy * dy);
        if (len < 1e-3f) continue;

        if (line->sidenum[0] != -1) {
            submitSidedefWalls(line, &sides[line->sidenum[0]],
                               line->frontsector, line->backsector,
                               x1, y1, x2, y2, len, extraLightBonus);
        }
        if ((line->flags & ML_TWOSIDED) && line->sidenum[1] != -1) {
            submitSidedefWalls(line, &sides[line->sidenum[1]],
                               line->backsector, line->frontsector,
                               x2, y2, x1, y1, len, extraLightBonus);
        }
    }

    // 5. Submit live sprites (monsters, items, decorations, projectiles).
    const mobj_t* playerMo = viewplayer ? viewplayer->mo : NULL;
    for (int s = 0; s < numsectors; ++s) {
        const sector_t* sec = &sectors[s];
        int secLight = clampLight(sec->lightlevel + extraLightBonus);
        for (const mobj_t* thing = sec->thinglist; thing != NULL; thing = thing->snext) {
            if (thing == playerMo) continue;
            if (thing->flags & MF_NOSECTOR) continue;
            if ((unsigned)thing->sprite >= (unsigned)numsprites) continue;

            const spritedef_t* sprdef = &sprites[thing->sprite];
            int frameIdx = thing->frame & FF_FRAMEMASK;
            if (frameIdx < 0 || frameIdx >= sprdef->numframes) continue;

            const spriteframe_t* sprframe = &sprdef->spriteframes[frameIdx];
            int lump, flip;
            if (sprframe->rotate) {
                angle_t ang = R_PointToAngle(thing->x, thing->y);
                unsigned rot = (unsigned)(ang - thing->angle + (unsigned)(ANG45 / 2) * 9) >> 29;
                lump = sprframe->lump[rot];
                flip = sprframe->flip[rot];
            } else {
                lump = sprframe->lump[0];
                flip = sprframe->flip[0];
            }

            if (lump < 0 || lump >= numspritelumps) continue;
            int pw = 0, ph = 0;
            if (!Sgpu_DecodeSpriteLump(lump, &pw, &ph, NULL, NULL)) continue;

            SgpuSpriteDesc sd;
            sd.x = FIXED_TO_FLOAT(thing->x);
            sd.y = FIXED_TO_FLOAT(thing->y);
            sd.z = FIXED_TO_FLOAT(thing->z);
            sd.width = (float)pw;
            sd.height = (float)ph;
            sd.leftOffset = FIXED_TO_FLOAT(spriteoffset[lump]);
            sd.topOffset = FIXED_TO_FLOAT(spritetopoffset[lump]);
            sd.spriteLump = lump;
            sd.flip = flip;
            sd.lightLevel = secLight;
            sd.fullBright = (thing->frame & FF_FULLBRIGHT) ? 1 : 0;
            sd.fuzzy = (thing->flags & MF_SHADOW) ? 1 : 0;
            Sgpu_SubmitSprite(&sd);
        }
    }

    // 6. Execute SoftwareGPU rendering passes for the 3D scene.
    Sgpu_EndFrame();

    // 7. Draw first-person weapon sprite into I_VideoBuffer over sentinel 247.
    R_DrawPlayerSprites();
}
