/*
 * models.h  -  Procedural models built from sub-objects
 *
 * Every model is drawn around its LOCAL origin, standing on y = 0.
 * All faces are wound counter-clockwise when seen from outside and carry
 * glNormal3f, so lighting is correct and back-face culling works.
 *
 * THREE WAYS TO DRAW THE SAME MODEL (the project's optimization story):
 *   DRAW_IMMEDIATE  glBegin/glEnd with one call per vertex (the baseline)
 *   DRAW_LIST       replay a pre-compiled display list (glCallList)
 *   DRAW_ARRAYS     vertex arrays: glVertexPointer + glDrawElements
 *
 * Each model is split into GROUPS so per-instance colour and glow can still
 * vary even though the geometry is pre-recorded:
 *   fixed  - parts with a fixed colour (roof, chimney, door, trunk, pole)
 *   tint   - parts coloured per instance (walls, foliage, fence boards)
 *   glass  - windows / lamp bulb, coloured and made emissive per instance
 *   shadow - all geometry with no colour at all, for the shadow pass
 *
 * Two levels of detail (LOD 0 = full, LOD 1 = simplified) exist per model.
 */
#ifndef MODELS_H
#define MODELS_H

#include "common.h"

typedef enum {
    OBJ_HOUSE_A = 0,   /* cottage: gable roof + chimney            */
    OBJ_HOUSE_B,       /* two-storey house: gable roof + chimney   */
    OBJ_HOUSE_C,       /* small house with a hip (pyramid) roof    */
    OBJ_TREE,          /* trunk + three stacked foliage cones      */
    OBJ_LAMP,          /* pole + bulb + hood                       */
    OBJ_FENCE,         /* 6-unit fence segment along local X       */
    OBJ_TYPE_COUNT
} ObjType;

#define MODEL_LOD_COUNT  2

/* Draw paths */
enum { DRAW_IMMEDIATE = 0, DRAW_LIST = 1, DRAW_ARRAYS = 2 };

/* Frustum cap flags for prim_frustum() */
#define CAP_TOP     1
#define CAP_BOTTOM  2

/*
 * Record every model's geometry into arrays and compile display lists.
 * Call once after the GL context exists. Prints the triangle counts.
 */
void  models_init(void);

/*
 * Bracket a batch of model draws. For DRAW_ARRAYS this switches the client
 * state (vertex / normal arrays) on once for the whole batch instead of per
 * object. shadowPass = 1 skips the normal array (lighting is off).
 */
void  model_draw_begin(int mode, int shadowPass);
void  model_draw_end(int mode);

/*
 * Draw one object type at the local origin with the chosen path and level of
 * detail. 'color' is the tint colour (walls, foliage, fence boards).
 * 'glow' (0..1) lights up the windows or lamp bulb via GL_EMISSION.
 */
void  model_draw(ObjType type, const Color4 *color, float glow, int lod, int mode);

/* Geometry only, no colour/emission, for the shadow pass. The caller sets the
 * flat shadow colour first. */
void  model_draw_shadow(ObjType type, int lod, int mode);

/* Radius of a sphere centred on the model origin that encloses the model
 * (at scale 1). Used for frustum culling. */
float model_bounding_radius(ObjType type);

/* Exact number of triangles in the model at a given level of detail */
int   model_triangle_count(ObjType type, int lod);

/* ---- Primitives shared with scene.c ----------------------------------- */

/* Axis-aligned box centred at (cx,cy,cz) with FULL sizes sx,sy,sz */
void prim_box(float cx, float cy, float cz, float sx, float sy, float sz);

/* Cone / cylinder standing on y=0, height h, bottom radius r0, top radius r1,
 * 'slices' sides, optional caps (CAP_TOP | CAP_BOTTOM). Use r1 = 0 for a cone
 * and slices = 4 (rotated 45 deg) for a pyramid. */
void prim_frustum(float r0, float r1, float h, int slices, int caps);

/* Horizontal quad at height y spanning x0..x1, z0..z1 (needs x0<x1, z0<z1),
 * facing up */
void prim_flat_quad(float x0, float z0, float x1, float z1, float y);

#endif /* MODELS_H */
