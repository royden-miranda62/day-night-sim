/*
 * scene.c  -  Village layout generation and baseline drawing
 *
 * LAYOUT (top view, x right, z down, units ~ metres):
 *   - 3 roads along X (z = -50, 0, 50) and 3 along Z (x = -50, 0, 50),
 *     each 8 wide, giving a 4 x 4 grid of blocks.
 *   - Plaza with fountain on the central crossing.
 *   - Pond in block (1,1), surrounded by trees.
 *   - Every other block: 4 houses (2 x 2 cells), trees, and a fence in
 *     front of each house.
 *   - Street lamps along the roads, alternating sides.
 *
 * Generation uses our own seeded LCG (not rand()), so every run and every
 * machine builds exactly the same village, which keeps benchmarks fair.
 */

#include <GL/freeglut.h>
#include "scene.h"
#include "camera.h"
#include "perf.h"
#include "daynight.h"

#define TWO_PI_F  ((float)(2.0 * M_PI))

/* Night glow layer */
#define LAMP_BULB_Y     7.4f     /* bulb height in the lamp model            */
#define HALO_RADIUS     4.5f     /* camera-facing glow around the bulb       */
#define POOL_RADIUS    11.0f     /* light pool on the ground                 */
#define POOL_Y          0.35f    /* above roads (0.10), plaza (0.20), pond   */
#define GLOW_SEGMENTS  16        /* sides of each glow disc                  */

/* Planar shadows */
#define SHADOW_Y            0.40f   /* plane the shadows are flattened onto:
                                       above the roads, plaza and pond decals  */
#define SHADOW_MIN_ELEV     0.03f   /* no shadows when the light is this low   */
#define SHADOW_FULL_ELEV    0.30f   /* fully dark shadows above this elevation */
#define SHADOW_MAX_STRETCH  4.0f    /* longest shadow = 4x the object height   */
#define SHADOW_ALPHA_SUN    0.45f
#define SHADOW_ALPHA_MOON   0.28f

/* Level of detail: objects farther than this from the camera use LOD 1 */
#define LOD_DISTANCE      170.0f

/* Bounding sphere of one island tile (corner distance 141 + rock below) */
#define TILE_CY           -15.0f
#define TILE_RADIUS       170.0f

/* Approximate triangles in one tile's environment: island 26, roads 12,
 * dashes 152, plaza + fountain 146, pond 32 */
#define ENV_TRIANGLES  368

/* ---- Layout constants ------------------------------------------------- */
#define ROAD_HALF_W      4.0f
#define BASE_MAX         1024        /* max objects in one village          */
#define BLOCKS_PER_SIDE  4
#define BLOCK_MARGIN     5.0f

#define SOIL_DEPTH       3.0f
#define ROCK_DEPTH      30.0f
#define ROCK_BOTTOM_R   30.0f

/* Heights of flat decals above the grass (avoids z-fighting) */
#define ROAD_Y           0.10f
#define LINE_Y           0.15f
#define PLAZA_Y          0.20f
#define POND_Y           0.30f

#define POND_CX        -25.0f
#define POND_CZ        -25.0f
#define POND_R          14.0f
#define PLAZA_HALF      12.0f

static const float k_roads[3] = { -50.0f, 0.0f, 50.0f };
static const float k_lo[BLOCKS_PER_SIDE] = { -100.0f, -46.0f,  4.0f,  54.0f };
static const float k_hi[BLOCKS_PER_SIDE] = {  -54.0f,  -4.0f, 46.0f, 100.0f };

/* Tile counts the key cycles through */
static const int k_tileSteps[] = { 1, 2, 3, 5, 7, 9 };
#define TILE_STEP_COUNT ((int)(sizeof(k_tileSteps) / sizeof(k_tileSteps[0])))

/* ---- Globals ---------------------------------------------------------- */
Object g_objects[MAX_OBJECTS];
int    g_objectCount = 0;
int    g_tiles       = 1;

static GLuint       s_envList = 0;         /* display list: island, roads, plaza, pond */
static float        s_planes[6][4];        /* view-frustum planes in world space      */
static int          s_lamps[MAX_OBJECTS];  /* indices of lamps in g_objects */
static int          s_lampCount = 0;
static Object       s_base[BASE_MAX];   /* the single-village layout */
static int          s_baseCount = 0;
static int          s_stepIdx   = 0;
static unsigned int s_rng       = 1u;

/* Wall colour palette for houses */
static const Color4 k_wallColors[6] = {
    { 0.93f, 0.88f, 0.75f, 1 }, { 0.70f, 0.82f, 0.90f, 1 },
    { 0.90f, 0.72f, 0.72f, 1 }, { 0.94f, 0.85f, 0.50f, 1 },
    { 0.80f, 0.80f, 0.82f, 1 }, { 0.78f, 0.65f, 0.48f, 1 }
};

/* =========================================================================
 * Deterministic random numbers
 * ====================================================================== */

/* Linear congruential generator; returns a float in [0, 1) */
static float rnd(void)
{
    s_rng = s_rng * 1664525u + 1013904223u;
    return (float)((s_rng >> 8) & 0xFFFFFFu) / 16777216.0f;
}

/* =========================================================================
 * Layout generation
 * ====================================================================== */

static void base_add(ObjType t, float x, float z, float rotY, float scale,
                     Color4 col)
{
    Object *o;
    if (s_baseCount >= BASE_MAX) return;
    o = &s_base[s_baseCount++];
    o->type  = t;
    o->pos.x = x; o->pos.y = 0.0f; o->pos.z = z;
    o->rotY  = rotY;
    o->scale = scale;
    o->color = col;
    o->radius = model_bounding_radius(t) * scale;
    o->glowBias = 0.0f;
}

static Color4 tree_color(void)
{
    Color4 c;
    c.r = 0.10f + rnd() * 0.12f;
    c.g = 0.35f + rnd() * 0.25f;
    c.b = 0.10f + rnd() * 0.10f;
    c.a = 1.0f;
    return c;
}

/* Four houses, fences and trees inside one block */
static void place_block(int bx, int bz)
{
    float xlo = k_lo[bx] + BLOCK_MARGIN, xhi = k_hi[bx] - BLOCK_MARGIN;
    float zlo = k_lo[bz] + BLOCK_MARGIN, zhi = k_hi[bz] - BLOCK_MARGIN;
    float midx = 0.5f * (xlo + xhi), midz = 0.5f * (zlo + zhi);
    float cellW = (xhi - xlo) * 0.5f, cellH = (zhi - zlo) * 0.5f;
    float hx[4], hz[4];
    int   cx, cz, n = 0, i, tries, treeCount;
    Color4 white = { 0.92f, 0.90f, 0.85f, 1.0f };

    for (cz = 0; cz < 2; cz++) {
        for (cx = 0; cx < 2; cx++) {
            float x = xlo + cellW * ((float)cx + 0.5f) + (rnd() - 0.5f) * 3.0f;
            float z = zlo + cellH * ((float)cz + 0.5f) + (rnd() - 0.5f) * 3.0f;
            float rot, dirx, dirz, latx, latz, scale;
            int   type = (int)(rnd() * 3.0f);
            Color4 wall = k_wallColors[(int)(rnd() * 6.0f)];
            if (type > 2) type = 2;

            /* Face outward toward the nearest road, alternating axis */
            if (((cx + cz) & 1) == 0) rot = (x > midx) ? 90.0f : 270.0f;
            else                      rot = (z > midz) ? 0.0f  : 180.0f;

            scale = 0.9f + rnd() * 0.2f;
            base_add((ObjType)(OBJ_HOUSE_A + type), x, z, rot, scale, wall);
            hx[n] = x; hz[n] = z; n++;

            /* Fence in front (two segments, gap in the middle for a gate) */
            dirx = sinf(DEG2RAD(rot));  dirz = cosf(DEG2RAD(rot));
            latx = cosf(DEG2RAD(rot));  latz = -sinf(DEG2RAD(rot));
            base_add(OBJ_FENCE, x + dirx * 6.5f - latx * 6.0f,
                                z + dirz * 6.5f - latz * 6.0f, rot, 1.0f, white);
            base_add(OBJ_FENCE, x + dirx * 6.5f + latx * 6.0f,
                                z + dirz * 6.5f + latz * 6.0f, rot, 1.0f, white);
        }
    }

    /* Trees: random spots that keep clear of the houses */
    treeCount = 5;
    for (i = 0; i < treeCount; i++) {
        for (tries = 0; tries < 20; tries++) {
            float x = xlo - 2.0f + rnd() * (xhi - xlo + 4.0f);
            float z = zlo - 2.0f + rnd() * (zhi - zlo + 4.0f);
            int   ok = 1, h;
            for (h = 0; h < n; h++) {
                float dx = x - hx[h], dz = z - hz[h];
                if (dx * dx + dz * dz < 9.0f * 9.0f) { ok = 0; break; }
            }
            if (ok) {
                base_add(OBJ_TREE, x, z, rnd() * 360.0f,
                         0.8f + rnd() * 0.6f, tree_color());
                break;
            }
        }
    }
}

/* Ring of trees around the pond */
static void place_pond_trees(void)
{
    int k;
    for (k = 0; k < 10; k++) {
        float a = TWO_PI_F * ((float)k + rnd() * 0.5f) / 10.0f;
        float r = POND_R + 5.0f + rnd() * 4.0f;
        base_add(OBJ_TREE, POND_CX + r * cosf(a), POND_CZ - r * sinf(a),
                 rnd() * 360.0f, 0.9f + rnd() * 0.5f, tree_color());
    }
}

/* True if v lies within 'dist' of any road coordinate */
static int near_road(float v, float dist)
{
    int i;
    for (i = 0; i < 3; i++)
        if (fabsf(v - k_roads[i]) < dist) return 1;
    return 0;
}

/* Street lamps along every road, alternating sides, skipping intersections
 * and the plaza */
static void place_lamps(void)
{
    Color4 none = { 1, 1, 1, 1 };
    int r, i;

    for (r = 0; r < 3; r++) {
        for (i = 0; i < 10; i++) {
            float t    = -90.0f + 20.0f * (float)i;
            float side = (i & 1) ? 5.5f : -5.5f;

            if (near_road(t, 7.0f)) continue;                 /* intersection */
            if (fabsf(k_roads[r]) < 1.0f && fabsf(t) < 16.0f) /* plaza        */
                continue;

            base_add(OBJ_LAMP, t, k_roads[r] + side, 0.0f, 1.0f, none);  /* road along X */
            base_add(OBJ_LAMP, k_roads[r] + side, t, 0.0f, 1.0f, none);  /* road along Z */
        }
    }
}

static void generate_base(void)
{
    int bx, bz;
    s_baseCount = 0;
    s_rng = 12345u;                      /* fixed seed -> identical village */

    for (bz = 0; bz < BLOCKS_PER_SIDE; bz++) {
        for (bx = 0; bx < BLOCKS_PER_SIDE; bx++) {
            if (bx == 1 && bz == 1) place_pond_trees();   /* pond block */
            else                    place_block(bx, bz);
        }
    }
    place_lamps();
}

/* Offset of tile (ix, iz) from the origin so the grid is centred */
static void tile_offset(int ix, int iz, float *ox, float *oz)
{
    float c = 0.5f * (float)(g_tiles - 1);
    *ox = ((float)ix - c) * TILE_SPACING;
    *oz = ((float)iz - c) * TILE_SPACING;
}

/*
 * Position-based hash in [0, 1). Gives every house its own "bedtime" without
 * touching the layout random sequence, and is identical on every run.
 */
static float hash01(float x, float z)
{
    unsigned int h = ((unsigned int)(int)(x * 7.0f)) * 73856093u
                   ^ ((unsigned int)(int)(z * 7.0f)) * 19349663u;
    h ^= h >> 13;
    h *= 0x5bd1e995u;
    h ^= h >> 15;
    return (float)(h & 0xFFFFu) / 65536.0f;
}

/* Copy the base village into g_objects once per tile */
static void build_tiles(void)
{
    int ix, iz, i;
    g_objectCount = 0;
    s_lampCount   = 0;
    for (iz = 0; iz < g_tiles; iz++) {
        for (ix = 0; ix < g_tiles; ix++) {
            float ox, oz;
            tile_offset(ix, iz, &ox, &oz);
            for (i = 0; i < s_baseCount && g_objectCount < MAX_OBJECTS; i++) {
                Object o = s_base[i];
                o.pos.x += ox;
                o.pos.z += oz;
                o.glowBias = hash01(o.pos.x, o.pos.z);
                if (o.type == OBJ_LAMP) s_lamps[s_lampCount++] = g_objectCount;
                g_objects[g_objectCount++] = o;
            }
        }
    }
}

/*
 * How lit an object's windows/bulb are right now (0..1).
 * Lamps follow the lamp factor directly. Houses switch on one by one:
 * a house with glowBias 0 lights as soon as dusk begins, one with bias 1
 * only once it is properly dark.
 */
static float object_glow(const Object *o, float lamp)
{
    if (lamp < 0.001f) return 0.0f;
    if (o->type == OBJ_LAMP) return lamp;
    if (o->type == OBJ_HOUSE_A || o->type == OBJ_HOUSE_B || o->type == OBJ_HOUSE_C)
        return CLAMPF((lamp - 0.6f * o->glowBias) / 0.4f, 0.0f, 1.0f);
    return 0.0f;
}

/* =========================================================================
 * Environment drawing (one tile)
 * ====================================================================== */

/* Floating island: grass top, soil band, tapering rock underside */
static void draw_island(void)
{
    float H = VILLAGE_HALF;

    glColor3f(0.25f, 0.45f, 0.20f);                       /* grass */
    prim_flat_quad(-H, -H, H, H, 0.0f);

    glColor3f(0.40f, 0.28f, 0.16f);                       /* soil band */
    prim_box(0.0f, -0.5f * SOIL_DEPTH - 0.02f, 0.0f, 2.0f * H, SOIL_DEPTH, 2.0f * H);

    glColor3f(0.36f, 0.31f, 0.27f);                       /* rock underside */
    glPushMatrix();
        glTranslatef(0.0f, -SOIL_DEPTH - 0.02f - ROCK_DEPTH, 0.0f);
        glRotatef(45.0f, 0.0f, 1.0f, 0.0f);   /* square corners onto the box */
        prim_frustum(ROCK_BOTTOM_R, H * 1.41421356f, ROCK_DEPTH, 4, CAP_BOTTOM);
    glPopMatrix();
}

/* Asphalt roads with dashed centre lines */
static void draw_roads(void)
{
    float H = VILLAGE_HALF;
    int   r;
    float t;

    glColor3f(0.20f, 0.20f, 0.22f);
    for (r = 0; r < 3; r++) {
        prim_flat_quad(-H, k_roads[r] - ROAD_HALF_W, H, k_roads[r] + ROAD_HALF_W, ROAD_Y);
        prim_flat_quad(k_roads[r] - ROAD_HALF_W, -H, k_roads[r] + ROAD_HALF_W, H, ROAD_Y);
    }

    glColor3f(0.90f, 0.80f, 0.25f);
    for (r = 0; r < 3; r++) {
        for (t = -H + 5.0f; t < H - 5.0f; t += 10.0f) {
            if (near_road(t + 2.5f, 8.0f)) continue;      /* skip junctions */
            if (fabsf(k_roads[r]) < 1.0f && fabsf(t + 2.5f) < 16.0f) continue;
            prim_flat_quad(t, k_roads[r] - 0.25f, t + 5.0f, k_roads[r] + 0.25f, LINE_Y);
            prim_flat_quad(k_roads[r] - 0.25f, t, k_roads[r] + 0.25f, t + 5.0f, LINE_Y);
        }
    }
}

/* Stone plaza with a three-part fountain */
static void draw_plaza(void)
{
    glColor3f(0.72f, 0.70f, 0.66f);
    prim_flat_quad(-PLAZA_HALF, -PLAZA_HALF, PLAZA_HALF, PLAZA_HALF, PLAZA_Y);

    glColor3f(0.60f, 0.60f, 0.62f);                       /* basin */
    glPushMatrix(); glTranslatef(0.0f, PLAZA_Y, 0.0f);
        prim_frustum(4.0f, 4.0f, 1.0f, 20, CAP_TOP);
    glPopMatrix();

    glColor3f(0.20f, 0.45f, 0.75f);                       /* water */
    glPushMatrix(); glTranslatef(0.0f, PLAZA_Y + 0.95f, 0.0f);
        prim_frustum(3.4f, 3.4f, 0.15f, 20, CAP_TOP);
    glPopMatrix();

    glColor3f(0.60f, 0.60f, 0.62f);                       /* spout */
    glPushMatrix(); glTranslatef(0.0f, PLAZA_Y, 0.0f);
        prim_frustum(0.5f, 0.3f, 3.2f, 8, CAP_TOP);
    glPopMatrix();
}

/* Circular pond (triangle fan, counter-clockwise from above) */
static void draw_pond(void)
{
    int i, seg = 32;
    glColor3f(0.15f, 0.38f, 0.65f);
    glNormal3f(0, 1, 0);
    glBegin(GL_TRIANGLES);
    for (i = 0; i < seg; i++) {
        float a0 = TWO_PI_F * (float)i / (float)seg;
        float a1 = TWO_PI_F * (float)(i + 1) / (float)seg;
        glVertex3f(POND_CX, POND_Y, POND_CZ);
        glVertex3f(POND_CX + POND_R * cosf(a0), POND_Y, POND_CZ - POND_R * sinf(a0));
        glVertex3f(POND_CX + POND_R * cosf(a1), POND_Y, POND_CZ - POND_R * sinf(a1));
    }
    glEnd();
}

static void draw_environment(void)
{
    draw_island();
    draw_roads();
    draw_plaza();
    draw_pond();
}

/* =========================================================================
 * VIEW-FRUSTUM CULLING
 *
 * The camera sees a truncated pyramid (the frustum) bounded by six planes:
 * left, right, bottom, top, near, far. Anything wholly outside one plane can
 * be skipped. The planes are read straight out of the combined
 * projection x modelview matrix (Gribb/Hartmann method): each plane is the
 * 4th row of the matrix plus or minus one of the other three rows.
 *
 * Each plane is stored as (a,b,c,d) with a unit normal pointing INTO the
 * frustum, so a point's signed distance is a*x + b*y + c*z + d (positive =
 * inside). A sphere is outside a plane if its centre is more than 'radius'
 * behind it. Call extract_frustum() once per frame, after the camera
 * transform is applied.
 * ====================================================================== */

static void extract_frustum(void)
{
    static const int   rowSel[6] = { 0, 0, 1, 1, 2, 2 };
    static const float sign[6]   = { 1.0f, -1.0f, 1.0f, -1.0f, 1.0f, -1.0f };
    GLfloat p[16], mv[16], c[16];
    int     col, row, k, i, j;

    glGetFloatv(GL_PROJECTION_MATRIX, p);
    glGetFloatv(GL_MODELVIEW_MATRIX, mv);

    /* c = projection * modelview (column-major) */
    for (col = 0; col < 4; col++) {
        for (row = 0; row < 4; row++) {
            float sum = 0.0f;
            for (k = 0; k < 4; k++) sum += p[k * 4 + row] * mv[col * 4 + k];
            c[col * 4 + row] = sum;
        }
    }

    /* Row r of c is (c[r], c[4+r], c[8+r], c[12+r]).
     * left = row3+row0, right = row3-row0, bottom = row3+row1,
     * top = row3-row1, near = row3+row2, far = row3-row2. */
    for (i = 0; i < 6; i++) {
        float len;
        for (j = 0; j < 4; j++)
            s_planes[i][j] = c[j * 4 + 3] + sign[i] * c[j * 4 + rowSel[i]];
        len = sqrtf(s_planes[i][0] * s_planes[i][0] +
                    s_planes[i][1] * s_planes[i][1] +
                    s_planes[i][2] * s_planes[i][2]);
        if (len > 0.0f)
            for (j = 0; j < 4; j++) s_planes[i][j] /= len;
    }
}

/* Is a sphere at least partly inside the frustum? (conservative) */
static int sphere_visible(float x, float y, float z, float r)
{
    int i;
    for (i = 0; i < 6; i++) {
        float d = s_planes[i][0] * x + s_planes[i][1] * y + s_planes[i][2] * z + s_planes[i][3];
        if (d < -r) return 0;
    }
    return 1;
}

/*
 * Which draw path the toggles select for the MODELS.
 *
 * If both are on, vertex arrays win. Measured on the development machine,
 * vertex arrays were clearly faster than display lists (about 3x at 5x5
 * villages), so combining them this way gives the fastest "all on" result.
 * The environment (island, roads, plaza, pond) still uses its own display
 * list whenever the display-list toggle is on, so with both toggles on the
 * models use arrays and the environment uses a list.
 */
static int current_mode(void)
{
    if (g_cfg.useVertexArrays) return DRAW_ARRAYS;
    if (g_cfg.useDisplayLists) return DRAW_LIST;
    return DRAW_IMMEDIATE;
}

/* Level of detail by distance to the camera */
static int lod_for(const Object *o)
{
    float dx, dy, dz;
    if (!g_cfg.useLOD) return 0;
    dx = o->pos.x - g_camera.pos.x;
    dy = o->pos.y - g_camera.pos.y;
    dz = o->pos.z - g_camera.pos.z;
    return (dx * dx + dy * dy + dz * dz > LOD_DISTANCE * LOD_DISTANCE) ? 1 : 0;
}

/* =========================================================================
 * PUBLIC API
 * ====================================================================== */

void scene_init(void)
{
    /* Objects are scaled with glScalef, which also scales normals.
     * GL_NORMALIZE renormalises them so lighting stays correct. */
    glEnable(GL_NORMALIZE);

    models_init();                      /* record arrays + compile model lists */

    /* The environment never changes, so it is compiled into one display list */
    s_envList = glGenLists(1);
    glNewList(s_envList, GL_COMPILE);
        draw_environment();
    glEndList();

    generate_base();
    scene_set_tiles(1);
}

void scene_set_tiles(int n)
{
    int maxTiles = (int)sqrtf((float)MAX_OBJECTS / (float)(s_baseCount > 0 ? s_baseCount : 1));
    float extent;

    if (n < 1) n = 1;
    if (n > maxTiles) n = maxTiles;
    g_tiles = n;

    build_tiles();

    /* Let the camera roam over the whole tiled area */
    extent = 0.5f * (float)n * TILE_SPACING + 300.0f;
    g_camBoundXZ = (extent > CAM_BOUND_XZ) ? extent : CAM_BOUND_XZ;

    printf("Scene: %d x %d villages, %d objects\n", g_tiles, g_tiles, g_objectCount);
}

void scene_tiles_step(int dir)
{
    s_stepIdx += (dir > 0) ? 1 : -1;
    if (s_stepIdx < 0) s_stepIdx = 0;
    if (s_stepIdx >= TILE_STEP_COUNT) s_stepIdx = TILE_STEP_COUNT - 1;
    scene_set_tiles(k_tileSteps[s_stepIdx]);
}

void scene_draw(void)
{
    int   ix, iz, i;
    int   mode  = current_mode();
    int   cull  = g_cfg.frustumCull;
    int   drawn = 0, tilesDrawn = 0;
    long  tris  = 0;
    float lamp  = daynight_lamp_factor();   /* 0 day .. 1 night */

    if (cull) extract_frustum();

    /* ---- Environment, once per tile (skipping tiles outside the view) -- */
    for (iz = 0; iz < g_tiles; iz++) {
        for (ix = 0; ix < g_tiles; ix++) {
            float ox, oz;
            tile_offset(ix, iz, &ox, &oz);
            if (cull && !sphere_visible(ox, TILE_CY, oz, TILE_RADIUS)) continue;
            tilesDrawn++;
            glPushMatrix();
                glTranslatef(ox, 0.0f, oz);
                if (g_cfg.useDisplayLists && s_envList) glCallList(s_envList);
                else                                    draw_environment();
            glPopMatrix();
        }
    }

    /* ---- Objects ------------------------------------------------------- */
    model_draw_begin(mode, 0);
    for (i = 0; i < g_objectCount; i++) {
        const Object *o = &g_objects[i];
        int lod;

        /* Frustum culling: skip objects whose bounding sphere is off screen */
        if (cull && !sphere_visible(o->pos.x, o->pos.y, o->pos.z, o->radius))
            continue;

        lod = lod_for(o);
        glPushMatrix();
            glTranslatef(o->pos.x, o->pos.y, o->pos.z);
            glRotatef(o->rotY, 0.0f, 1.0f, 0.0f);
            glScalef(o->scale, o->scale, o->scale);
            model_draw(o->type, &o->color, object_glow(o, lamp), lod, mode);
        glPopMatrix();
        tris += model_triangle_count(o->type, lod);
        drawn++;
    }
    model_draw_end(mode);

    /* Numbers for the HUD */
    g_stats.objectsTotal  = g_objectCount;
    g_stats.objectsDrawn  = drawn;
    g_stats.objectsCulled = g_objectCount - drawn;
    g_stats.triangles     = tris + (long)tilesDrawn * ENV_TRIANGLES;
}

/* =========================================================================
 * NIGHT GLOW LAYER (halos + light pools)
 *
 * Fixed-function OpenGL has only 8 real lights, and the sun and moon already
 * use some, so we cannot give every lamp a true light. Instead we fake it:
 *   - a HALO: a camera-facing disc around the bulb that fades to transparent
 *   - a POOL: a flat disc on the ground under the lamp, also fading out
 * Both are drawn with ADDITIVE blending (new colour is added to what is
 * already on screen), so they brighten whatever is behind them, which looks
 * like light. They never write to the depth buffer, so they don't hide
 * anything, but they are still hidden by geometry in front of them.
 * ====================================================================== */

/*
 * Draw a soft disc centred at (cx,cy,cz). (rx,ry,rz) and (ux,uy,uz) are two
 * perpendicular unit vectors spanning the disc's plane. The centre vertex has
 * alpha aCenter and the rim has alpha 0; OpenGL interpolates between them,
 * giving a smooth falloff for free.
 */
static void glow_disc(float cx, float cy, float cz,
                      float rx, float ry, float rz,
                      float ux, float uy, float uz,
                      float radius, float r, float g, float b, float aCenter)
{
    int i;

    glBegin(GL_TRIANGLE_FAN);
        glColor4f(r, g, b, aCenter);
        glVertex3f(cx, cy, cz);
        glColor4f(r, g, b, 0.0f);
        for (i = 0; i <= GLOW_SEGMENTS; i++) {
            float a = TWO_PI_F * (float)i / (float)GLOW_SEGMENTS;
            float c = cosf(a) * radius;
            float s = sinf(a) * radius;
            glVertex3f(cx + rx * c + ux * s,
                       cy + ry * c + uy * s,
                       cz + rz * c + uz * s);
        }
    glEnd();
}

void scene_draw_glow(void)
{
    float    lamp = daynight_lamp_factor();
    GLfloat  m[16];
    float    rx, ry, rz, ux, uy, uz;
    int      i, drawnLamps = 0;

    if (lamp < 0.01f || s_lampCount == 0) return;   /* daytime: nothing to do */

    /*
     * The camera's right and up directions in world space are rows of the
     * modelview matrix (stored column-major). Using them as the disc axes
     * makes the halo always face the camera (a "billboard").
     */
    glGetFloatv(GL_MODELVIEW_MATRIX, m);
    rx = m[0]; ry = m[4]; rz = m[8];
    ux = m[1]; uy = m[5]; uz = m[9];

    /* Save everything we change so the HUD and next frame start clean */
    glPushAttrib(GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glDisable(GL_LIGHTING);       /* glow is self-luminous               */
    glDisable(GL_CULL_FACE);      /* billboards: winding doesn't matter  */
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);   /* additive blending            */
    glDepthMask(GL_FALSE);               /* don't write depth            */

    for (i = 0; i < s_lampCount; i++) {
        const Object *o = &g_objects[s_lamps[i]];

        if (g_cfg.frustumCull &&
            !sphere_visible(o->pos.x, 4.0f, o->pos.z, POOL_RADIUS * o->scale))
            continue;
        drawnLamps++;

        /* Light pool on the ground (disc in the XZ plane) */
        glow_disc(o->pos.x, POOL_Y, o->pos.z,
                  1.0f, 0.0f, 0.0f,   0.0f, 0.0f, -1.0f,
                  POOL_RADIUS * o->scale,
                  1.0f, 0.78f, 0.40f, 0.50f * lamp);

        /* Halo around the bulb (camera-facing disc) */
        glow_disc(o->pos.x, LAMP_BULB_Y * o->scale, o->pos.z,
                  rx, ry, rz,   ux, uy, uz,
                  HALO_RADIUS * o->scale,
                  1.0f, 0.85f, 0.50f, 0.85f * lamp);
    }

    glPopAttrib();

    /* Two discs per lit lamp, GLOW_SEGMENTS triangles each */
    g_stats.triangles += (long)drawnLamps * 2L * GLOW_SEGMENTS;
}

/* =========================================================================
 * PLANAR SHADOWS
 *
 * IDEA: a shadow on flat ground is just the object squashed flat along the
 * light direction. We build a matrix that does exactly that (a "shadow
 * projection matrix"), multiply it onto the modelview matrix, and draw every
 * object again, now flattened, in translucent black.
 *
 * For a light pointing from the world toward direction L (L.y > 0), a point
 * P lands on the plane y = H at
 *      P' = P - L * (P.y - H) / L.y
 * which is a linear map, so it fits in a 4x4 matrix.
 *
 * TWO PROBLEMS and their fixes:
 *   1. Overlapping shadows (two flattened roofs on top of each other) would
 *      blend twice and look darker. The STENCIL buffer fixes this: each pixel
 *      may be shadowed once, then its stencil value changes so later shadow
 *      triangles are rejected.
 *   2. Shadows must not fall into empty sky past the island edge. We first
 *      write 1 into the stencil buffer over the island's top, and only draw
 *      shadows where the stencil is 1.
 * ====================================================================== */

/* 0 below lo, 1 above hi, smooth in between */
static float shadow_fade(float lo, float hi, float x)
{
    float t = CLAMPF((x - lo) / (hi - lo), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

/*
 * Fill m (column-major, as glMultMatrixf expects) with the matrix that
 * flattens geometry onto y = H along direction L. The sideways slope
 * (L.x/L.y, L.z/L.y) is clamped so that a low sun does not produce
 * enormous streaks.
 */
static void shadow_matrix(Vec3 L, float H, GLfloat m[16])
{
    float lx  = L.x / L.y;
    float lz  = L.z / L.y;
    float len = sqrtf(lx * lx + lz * lz);
    int   i;

    if (len > SHADOW_MAX_STRETCH) {
        lx *= SHADOW_MAX_STRETCH / len;
        lz *= SHADOW_MAX_STRETCH / len;
    }

    for (i = 0; i < 16; i++) m[i] = 0.0f;
    m[0]  = 1.0f;                     /* x' = x ...                */
    m[4]  = -lx;                      /*      ... - (L.x/L.y) * y  */
    m[12] = lx * H;                   /*      ... + (L.x/L.y) * H  */
    m[13] = H;                        /* y' = H                    */
    m[10] = 1.0f;                     /* z' = z ...                */
    m[6]  = -lz;                      /*      ... - (L.z/L.y) * y  */
    m[14] = lz * H;                   /*      ... + (L.z/L.y) * H  */
    m[15] = 1.0f;
}

void scene_draw_shadows(void)
{
    Vec3    sun = daynight_sun_dir();
    Vec3    L;
    float   elev, alpha;
    GLfloat m[16];
    long    tris = 0;
    int     ix, iz, i;
    int     mode = current_mode();
    int     cull = g_cfg.frustumCull;
    int     tilesMarked = 0;

    if (!g_cfg.shadows) return;

    /* Sun by day, moon by night. Near the horizon (neither above
     * SHADOW_MIN_ELEV) shadows fade out completely. */
    if (sun.y > SHADOW_MIN_ELEV) {
        L = sun;
        elev  = sun.y;
        alpha = SHADOW_ALPHA_SUN;
    } else if (-sun.y > SHADOW_MIN_ELEV) {
        L.x = -sun.x; L.y = -sun.y; L.z = -sun.z;
        elev  = L.y;
        alpha = SHADOW_ALPHA_MOON;
    } else {
        return;
    }
    alpha *= shadow_fade(SHADOW_MIN_ELEV, SHADOW_FULL_ELEV, elev);
    if (alpha < 0.01f) return;

    shadow_matrix(L, SHADOW_Y, m);

    glPushAttrib(GL_ALL_ATTRIB_BITS);   /* restore everything afterwards */
    glDisable(GL_LIGHTING);
    glDisable(GL_CULL_FACE);            /* flattened triangles flip winding */

    /* ---- Step 1: mark the island tops in the stencil buffer ------------ */
    glEnable(GL_STENCIL_TEST);
    glStencilFunc(GL_ALWAYS, 1, 0xFF);
    glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);   /* stencil only */
    glDepthMask(GL_FALSE);
    glDisable(GL_DEPTH_TEST);   /* roads sit above the grass; mark regardless */

    for (iz = 0; iz < g_tiles; iz++) {
        for (ix = 0; ix < g_tiles; ix++) {
            float ox, oz;
            tile_offset(ix, iz, &ox, &oz);
            if (cull && !sphere_visible(ox, TILE_CY, oz, TILE_RADIUS)) continue;
            prim_flat_quad(ox - VILLAGE_HALF, oz - VILLAGE_HALF,
                           ox + VILLAGE_HALF, oz + VILLAGE_HALF, 0.0f);
            tilesMarked++;
        }
    }

    /* ---- Step 2: draw flattened objects where stencil == 1 ------------- */
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glEnable(GL_DEPTH_TEST);            /* walls still hide shadows behind them */
    glStencilFunc(GL_EQUAL, 1, 0xFF);   /* only on the island, only once...   */
    glStencilOp(GL_KEEP, GL_KEEP, GL_INCR);   /* ...then bump to 2 to block repeats */
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(0.0f, 0.0f, 0.0f, alpha);

    glPushMatrix();
    glMultMatrixf(m);                   /* flatten everything drawn below */
    model_draw_begin(mode, 1);
    for (i = 0; i < g_objectCount; i++) {
        const Object *o = &g_objects[i];
        int lod;

        /* A shadow can reach into view from an object that is off screen, so
         * test a sphere inflated by the longest possible shadow. */
        if (cull && !sphere_visible(o->pos.x, o->pos.y, o->pos.z,
                                    o->radius * (1.0f + SHADOW_MAX_STRETCH)))
            continue;

        lod = lod_for(o);
        glPushMatrix();
            glTranslatef(o->pos.x, o->pos.y, o->pos.z);
            glRotatef(o->rotY, 0.0f, 1.0f, 0.0f);
            glScalef(o->scale, o->scale, o->scale);
            model_draw_shadow(o->type, lod, mode);
        glPopMatrix();
        tris += model_triangle_count(o->type, lod);
    }
    model_draw_end(mode);
    glPopMatrix();

    glPopAttrib();

    g_stats.triangles += tris + (long)tilesMarked * 2L;
}
