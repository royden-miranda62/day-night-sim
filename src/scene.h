/*
 * scene.h  -  The village: deterministic layout + drawing
 *
 * The village is a 200 x 200 square "island" floating in the sky: grass top,
 * soil band, tapering rock underside, a road grid, a central plaza with a
 * fountain, a pond, and objects (houses, trees, lamps, fences) stored in a
 * flat Object array.
 *
 * Stress mode: the village can be tiled into an N x N grid of copies
 * (same models, same layout) to create thousands of objects for the
 * benchmark. Use scene_set_tiles() or scene_tiles_step().
 */
#ifndef SCENE_H
#define SCENE_H

#include "common.h"
#include "models.h"

#define VILLAGE_HALF   100.0f   /* village spans -100..+100 on X and Z */
#define TILE_SPACING   240.0f   /* distance between tile centres       */

typedef struct {
    ObjType type;
    Vec3    pos;        /* world position (base of the model)            */
    float   rotY;       /* rotation about Y, degrees                     */
    float   scale;      /* uniform scale                                 */
    Color4  color;      /* main body colour                              */
    float   radius;     /* bounding-sphere radius in world units         */
    float   glowBias;   /* 0..1, how late this house lights up at dusk   */
} Object;

extern Object g_objects[MAX_OBJECTS];
extern int    g_objectCount;
extern int    g_tiles;          /* tiles per side (1 = single village)   */

/* Enable GL_NORMALIZE and generate the single-village scene */
void scene_init(void);

/* Rebuild the scene as an n x n grid of villages (clamped to fit
 * MAX_OBJECTS). Also widens the camera bounds. */
void scene_set_tiles(int n);

/* Step through the preset tile counts: dir > 0 more, dir < 0 fewer */
void scene_tiles_step(int dir);

/* Draw environment (island, roads, plaza, pond) and all objects */
void scene_draw(void);

/*
 * Night glow layer: additive halos around lit lamp bulbs and soft light pools
 * on the ground beneath them. Call AFTER scene_draw() and before the HUD.
 * Does nothing in daylight.
 */
void scene_draw_glow(void);

/*
 * Planar shadows: every object is flattened onto the ground along the current
 * sun (or moon) direction and drawn as translucent black. A stencil mask keeps
 * them on the island and stops overlapping shadows darkening twice. Call after
 * scene_draw() and before scene_draw_glow(). Toggled by g_cfg.shadows.
 */
void scene_draw_shadows(void);

#endif /* SCENE_H */
