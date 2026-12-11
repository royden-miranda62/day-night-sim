/*
 * models.c  -  Procedural models: geometry, recording, display lists, arrays
 *
 * HOW THIS FILE IS ORGANISED
 *   1. Wrappers (m_begin, m_vertex, m_push ...) that either call OpenGL
 *      directly or RECORD the vertices into arrays, using a small software
 *      matrix stack to apply the translate/rotate calls.
 *   2. Primitives (box, frustum, gable roof) built on the wrappers.
 *   3. The models themselves, tagged part by part as FIXED, TINT or GLASS.
 *   4. models_init(): runs each model once per group to record its arrays and
 *      compile its display lists.
 *   5. The three draw paths (immediate, list, arrays).
 *
 * WINDING RULE: every face lists its vertices counter-clockwise as seen from
 * OUTSIDE the solid, so the right-hand rule gives an outward normal.
 */

#include <GL/freeglut.h>
#include <string.h>
#include "models.h"

#define TWO_PI  ((float)(2.0 * M_PI))

/* Part tags: which group a piece of geometry belongs to */
#define PART_FIXED  1
#define PART_TINT   2
#define PART_GLASS  4
#define PART_ALL    7

/* Groups the geometry is stored in */
enum { G_FIXED = 0, G_TINT, G_GLASS, G_SHADOW, G_COUNT };

/* Capacity of one recorded group */
#define GEOM_MAX_VERTS  512
#define GEOM_MAX_INDEX  1024
#define MAT_STACK_MAX   8

typedef struct {
    int            nv, ni;                       /* vertex / index counts  */
    float          pos[GEOM_MAX_VERTS * 3];
    float          nrm[GEOM_MAX_VERTS * 3];
    float          col[GEOM_MAX_VERTS * 3];      /* only used by G_FIXED   */
    unsigned short idx[GEOM_MAX_INDEX];          /* triangles              */
} Geometry;

static Geometry s_geom[OBJ_TYPE_COUNT][MODEL_LOD_COUNT][G_COUNT];
static GLuint   s_list[OBJ_TYPE_COUNT][MODEL_LOD_COUNT][G_COUNT];

/* ---- Drawing state ---------------------------------------------------- */
static int   s_partMask  = PART_ALL;  /* which parts the draw functions emit */
static int   s_emitColor = 1;         /* 0 = skip glColor/emission calls     */
static float s_glow      = 0.0f;      /* glow of the object being drawn      */

/* ---- Recorder state --------------------------------------------------- */
static int       s_recording = 0;
static Geometry *s_rec       = NULL;
static int       s_primMode  = 0;
static int       s_primCount = 0;
static int       s_overflow  = 0;
static float     s_curColor[3]  = { 1.0f, 1.0f, 1.0f };
static float     s_curNormal[3] = { 0.0f, 1.0f, 0.0f };
static float     s_stack[MAT_STACK_MAX][16];
static int       s_sp = 0;

static const GLfloat k_noEmission[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

/* =========================================================================
 * 1. WRAPPERS: draw immediately, or record
 * ====================================================================== */

static void mat_identity(float *m)
{
    int i;
    for (i = 0; i < 16; i++) m[i] = 0.0f;
    m[0] = m[5] = m[10] = m[15] = 1.0f;
}

/* out = a * b for column-major 4x4 matrices */
static void mat_mul(float *out, const float *a, const float *b)
{
    float t[16];
    int   c, r, k;
    for (c = 0; c < 4; c++) {
        for (r = 0; r < 4; r++) {
            float s = 0.0f;
            for (k = 0; k < 4; k++) s += a[k * 4 + r] * b[c * 4 + k];
            t[c * 4 + r] = s;
        }
    }
    memcpy(out, t, sizeof(t));
}

static void m_push(void)
{
    if (!s_recording) { glPushMatrix(); return; }
    if (s_sp < MAT_STACK_MAX - 1) {
        memcpy(s_stack[s_sp + 1], s_stack[s_sp], sizeof(s_stack[0]));
        s_sp++;
    }
}

static void m_pop(void)
{
    if (!s_recording) { glPopMatrix(); return; }
    if (s_sp > 0) s_sp--;
}

static void m_translate(float x, float y, float z)
{
    float *M;
    if (!s_recording) { glTranslatef(x, y, z); return; }
    M = s_stack[s_sp];
    M[12] += M[0] * x + M[4] * y + M[8]  * z;
    M[13] += M[1] * x + M[5] * y + M[9]  * z;
    M[14] += M[2] * x + M[6] * y + M[10] * z;
}

/* Rotation about an arbitrary axis (Rodrigues' formula) */
static void m_rotate(float deg, float x, float y, float z)
{
    float R[16], len, c, s, t;

    if (!s_recording) { glRotatef(deg, x, y, z); return; }

    len = sqrtf(x * x + y * y + z * z);
    if (len < 1e-6f) return;
    x /= len; y /= len; z /= len;
    c = cosf(DEG2RAD(deg)); s = sinf(DEG2RAD(deg)); t = 1.0f - c;

    mat_identity(R);
    R[0] = t * x * x + c;      R[4] = t * x * y - s * z;  R[8]  = t * x * z + s * y;
    R[1] = t * x * y + s * z;  R[5] = t * y * y + c;      R[9]  = t * y * z - s * x;
    R[2] = t * x * z - s * y;  R[6] = t * y * z + s * x;  R[10] = t * z * z + c;
    mat_mul(s_stack[s_sp], s_stack[s_sp], R);
}

static void m_normal(float x, float y, float z)
{
    s_curNormal[0] = x; s_curNormal[1] = y; s_curNormal[2] = z;
    if (!s_recording) glNormal3f(x, y, z);
}

static void m_begin(GLenum mode)
{
    s_primMode = (int)mode;
    s_primCount = 0;
    if (!s_recording) glBegin(mode);
}

static void m_end(void)
{
    if (!s_recording) glEnd();
}

/*
 * While recording, a vertex is transformed by the software matrix and
 * appended to the arrays. Quads become two triangles (indices 0,1,2 and
 * 0,2,3) so everything can be drawn with one glDrawElements(GL_TRIANGLES).
 */
static void m_vertex(float x, float y, float z)
{
    Geometry *g;
    const float *M;
    float nx, ny, nz, nl;
    int   v;

    if (!s_recording) { glVertex3f(x, y, z); return; }

    g = s_rec;
    M = s_stack[s_sp];
    if (g->nv >= GEOM_MAX_VERTS || g->ni + 6 > GEOM_MAX_INDEX) { s_overflow = 1; return; }

    v = g->nv * 3;
    g->pos[v]     = M[0] * x + M[4] * y + M[8]  * z + M[12];
    g->pos[v + 1] = M[1] * x + M[5] * y + M[9]  * z + M[13];
    g->pos[v + 2] = M[2] * x + M[6] * y + M[10] * z + M[14];

    nx = M[0] * s_curNormal[0] + M[4] * s_curNormal[1] + M[8]  * s_curNormal[2];
    ny = M[1] * s_curNormal[0] + M[5] * s_curNormal[1] + M[9]  * s_curNormal[2];
    nz = M[2] * s_curNormal[0] + M[6] * s_curNormal[1] + M[10] * s_curNormal[2];
    nl = sqrtf(nx * nx + ny * ny + nz * nz);
    if (nl > 1e-6f) { nx /= nl; ny /= nl; nz /= nl; }
    g->nrm[v] = nx; g->nrm[v + 1] = ny; g->nrm[v + 2] = nz;

    g->col[v] = s_curColor[0]; g->col[v + 1] = s_curColor[1]; g->col[v + 2] = s_curColor[2];

    g->nv++;
    s_primCount++;

    if (s_primMode == (int)GL_QUADS && s_primCount == 4) {
        int b = g->nv - 4;
        g->idx[g->ni++] = (unsigned short)b;       g->idx[g->ni++] = (unsigned short)(b + 1);
        g->idx[g->ni++] = (unsigned short)(b + 2); g->idx[g->ni++] = (unsigned short)b;
        g->idx[g->ni++] = (unsigned short)(b + 2); g->idx[g->ni++] = (unsigned short)(b + 3);
        s_primCount = 0;
    } else if (s_primMode == (int)GL_TRIANGLES && s_primCount == 3) {
        int b = g->nv - 3;
        g->idx[g->ni++] = (unsigned short)b;       g->idx[g->ni++] = (unsigned short)(b + 1);
        g->idx[g->ni++] = (unsigned short)(b + 2);
        s_primCount = 0;
    }
}

/* Colour: remembered for recording, sent to GL only when allowed */
static void set_color(float r, float g, float b)
{
    s_curColor[0] = r; s_curColor[1] = g; s_curColor[2] = b;
    if (!s_recording && s_emitColor) glColor3f(r, g, b);
}

/* =========================================================================
 * 2. PRIMITIVES
 * ====================================================================== */

void prim_box(float cx, float cy, float cz, float sx, float sy, float sz)
{
    float x0 = cx - sx * 0.5f, x1 = cx + sx * 0.5f;
    float y0 = cy - sy * 0.5f, y1 = cy + sy * 0.5f;
    float z0 = cz - sz * 0.5f, z1 = cz + sz * 0.5f;

    m_begin(GL_QUADS);
        m_normal(0, 1, 0);    /* top    (+Y) */
        m_vertex(x0, y1, z1); m_vertex(x1, y1, z1);
        m_vertex(x1, y1, z0); m_vertex(x0, y1, z0);

        m_normal(0, -1, 0);   /* bottom (-Y) */
        m_vertex(x0, y0, z0); m_vertex(x1, y0, z0);
        m_vertex(x1, y0, z1); m_vertex(x0, y0, z1);

        m_normal(0, 0, 1);    /* front  (+Z) */
        m_vertex(x0, y0, z1); m_vertex(x1, y0, z1);
        m_vertex(x1, y1, z1); m_vertex(x0, y1, z1);

        m_normal(0, 0, -1);   /* back   (-Z) */
        m_vertex(x1, y0, z0); m_vertex(x0, y0, z0);
        m_vertex(x0, y1, z0); m_vertex(x1, y1, z0);

        m_normal(1, 0, 0);    /* right  (+X) */
        m_vertex(x1, y0, z1); m_vertex(x1, y0, z0);
        m_vertex(x1, y1, z0); m_vertex(x1, y1, z1);

        m_normal(-1, 0, 0);   /* left   (-X) */
        m_vertex(x0, y0, z0); m_vertex(x0, y0, z1);
        m_vertex(x0, y1, z1); m_vertex(x0, y1, z0);
    m_end();
}

/*
 * Point on a circle of radius r at angle a: x = r*cos(a), z = -r*sin(a), so
 * increasing the angle runs counter-clockwise when viewed from above (+Y).
 */
void prim_frustum(float r0, float r1, float h, int slices, int caps)
{
    int   i;
    float slope = (r0 - r1) / h;   /* tilt of the side normals toward +Y */

    m_begin(GL_QUADS);
    for (i = 0; i < slices; i++) {
        float a0 = TWO_PI * (float)i / (float)slices;
        float a1 = TWO_PI * (float)(i + 1) / (float)slices;
        float c0 = cosf(a0), s0 = sinf(a0);
        float c1 = cosf(a1), s1 = sinf(a1);

        m_normal(c0, slope, -s0); m_vertex(r0 * c0, 0.0f, -r0 * s0);
        m_normal(c1, slope, -s1); m_vertex(r0 * c1, 0.0f, -r0 * s1);
        m_normal(c1, slope, -s1); m_vertex(r1 * c1, h,    -r1 * s1);
        m_normal(c0, slope, -s0); m_vertex(r1 * c0, h,    -r1 * s0);
    }
    m_end();

    if (caps & CAP_TOP) {
        m_begin(GL_TRIANGLES);
        m_normal(0, 1, 0);
        for (i = 0; i < slices; i++) {
            float a0 = TWO_PI * (float)i / (float)slices;
            float a1 = TWO_PI * (float)(i + 1) / (float)slices;
            m_vertex(0.0f, h, 0.0f);
            m_vertex(r1 * cosf(a0), h, -r1 * sinf(a0));
            m_vertex(r1 * cosf(a1), h, -r1 * sinf(a1));
        }
        m_end();
    }
    if (caps & CAP_BOTTOM) {
        m_begin(GL_TRIANGLES);
        m_normal(0, -1, 0);
        for (i = 0; i < slices; i++) {
            float a0 = TWO_PI * (float)i / (float)slices;
            float a1 = TWO_PI * (float)(i + 1) / (float)slices;
            m_vertex(0.0f, 0.0f, 0.0f);
            m_vertex(r0 * cosf(a1), 0.0f, -r0 * sinf(a1));   /* reversed */
            m_vertex(r0 * cosf(a0), 0.0f, -r0 * sinf(a0));
        }
        m_end();
    }
}

void prim_flat_quad(float x0, float z0, float x1, float z1, float y)
{
    m_begin(GL_QUADS);
        m_normal(0, 1, 0);
        m_vertex(x0, y, z0);
        m_vertex(x0, y, z1);
        m_vertex(x1, y, z1);
        m_vertex(x1, y, z0);
    m_end();
}

/*
 * Gable roof: a triangular prism sitting on y=0, ridge along X.
 * sx = ridge length, h = ridge height, sz = width across the eaves.
 */
static void prim_gable(float sx, float h, float sz)
{
    float hx = sx * 0.5f, hz = sz * 0.5f;

    m_begin(GL_QUADS);
        m_normal(0, hz, h);                 /* front slope (+Z side) */
        m_vertex(-hx, 0, hz);  m_vertex(hx, 0, hz);
        m_vertex(hx, h, 0);    m_vertex(-hx, h, 0);

        m_normal(0, hz, -h);                /* back slope (-Z side)  */
        m_vertex(hx, 0, -hz);  m_vertex(-hx, 0, -hz);
        m_vertex(-hx, h, 0);   m_vertex(hx, h, 0);
    m_end();

    m_begin(GL_TRIANGLES);
        m_normal(1, 0, 0);                  /* gable end +X */
        m_vertex(hx, 0, hz);   m_vertex(hx, 0, -hz);   m_vertex(hx, h, 0);
        m_normal(-1, 0, 0);                 /* gable end -X */
        m_vertex(-hx, 0, -hz); m_vertex(-hx, 0, hz);   m_vertex(-hx, h, 0);
    m_end();
}

/* =========================================================================
 * 3. MODELS
 * ====================================================================== */

static int on(int part) { return (s_partMask & part) != 0; }

static void set_door_color(void) { set_color(0.25f, 0.15f, 0.08f); }

/* Colours for glass parts at a given glow level: c = base colour, e = emission */
static void glass_colors(int bulb, float glow, float *c, float *e)
{
    if (bulb) {   /* lamp bulb: dull by day, warm white at night */
        c[0] = LERPF(0.80f, 1.00f, glow); c[1] = LERPF(0.78f, 0.93f, glow); c[2] = LERPF(0.60f, 0.65f, glow);
        e[0] = 1.00f * glow;              e[1] = 0.88f * glow;              e[2] = 0.50f * glow;
    } else {      /* window: pale glass by day, warm yellow at night */
        c[0] = LERPF(0.62f, 1.00f, glow); c[1] = LERPF(0.78f, 0.80f, glow); c[2] = LERPF(0.90f, 0.40f, glow);
        e[0] = 0.95f * glow;              e[1] = 0.75f * glow;              e[2] = 0.35f * glow;
    }
}

/*
 * GL_EMISSION makes a surface give off its own light regardless of the scene
 * lights. Emission is reset to black afterwards so it never leaks onto the
 * next surface. Nothing is sent to GL while recording or compiling a group
 * that must contain geometry only.
 */
static void glass_begin(int bulb)
{
    float c[3], e[3];
    glass_colors(bulb, s_glow, c, e);
    set_color(c[0], c[1], c[2]);
    if (!s_recording && s_emitColor && s_glow > 0.001f) {
        GLfloat em[4];
        em[0] = e[0]; em[1] = e[1]; em[2] = e[2]; em[3] = 1.0f;
        glMaterialfv(GL_FRONT, GL_EMISSION, em);
    }
}

static void glass_end(void)
{
    if (!s_recording && s_emitColor && s_glow > 0.001f)
        glMaterialfv(GL_FRONT, GL_EMISSION, k_noEmission);
}

/*
 * Windows. LOD 0 draws a thin box. LOD 1 draws a single flat quad on the
 * box's outer face, so EVERY wall keeps its (lit) windows for a fraction of
 * the triangles. (An earlier LOD 1 only kept the front windows, so houses
 * seen from the side or back lost their night glow.)
 */
static void window_fb(float x, float y, float z, float w, float h, int lod)
{
    glass_begin(0);
    if (lod == 0) {
        prim_box(x, y, z, w, h, 0.2f);
    } else {
        float x0 = x - w * 0.5f, x1 = x + w * 0.5f;
        float y0 = y - h * 0.5f, y1 = y + h * 0.5f;
        m_begin(GL_QUADS);
        if (z > 0.0f) {                       /* front wall, faces +Z */
            float zz = z + 0.1f;
            m_normal(0, 0, 1);
            m_vertex(x0, y0, zz); m_vertex(x1, y0, zz);
            m_vertex(x1, y1, zz); m_vertex(x0, y1, zz);
        } else {                              /* back wall, faces -Z  */
            float zz = z - 0.1f;
            m_normal(0, 0, -1);
            m_vertex(x1, y0, zz); m_vertex(x0, y0, zz);
            m_vertex(x0, y1, zz); m_vertex(x1, y1, zz);
        }
        m_end();
    }
    glass_end();
}

static void window_side(float x, float y, float z, float w, float h, int lod)
{
    glass_begin(0);
    if (lod == 0) {
        prim_box(x, y, z, 0.2f, h, w);
    } else {
        float z0 = z - w * 0.5f, z1 = z + w * 0.5f;
        float y0 = y - h * 0.5f, y1 = y + h * 0.5f;
        m_begin(GL_QUADS);
        if (x > 0.0f) {                       /* right wall, faces +X */
            float xx = x + 0.1f;
            m_normal(1, 0, 0);
            m_vertex(xx, y0, z1); m_vertex(xx, y0, z0);
            m_vertex(xx, y1, z0); m_vertex(xx, y1, z1);
        } else {                              /* left wall, faces -X  */
            float xx = x - 0.1f;
            m_normal(-1, 0, 0);
            m_vertex(xx, y0, z0); m_vertex(xx, y0, z1);
            m_vertex(xx, y1, z1); m_vertex(xx, y1, z0);
        }
        m_end();
    }
    glass_end();
}

/* ---- Houses ----------------------------------------------------------- */

static void draw_house_a(const Color4 *c, int lod)
{
    if (on(PART_TINT)) {
        set_color(c->r, c->g, c->b);                    /* walls */
        prim_box(0.0f, 3.0f, 0.0f, 10.0f, 6.0f, 8.0f);
    }
    if (on(PART_FIXED)) {
        set_color(0.55f, 0.20f, 0.15f);                 /* roof */
        m_push();
            m_translate(0.0f, 6.0f, 0.0f);
            prim_gable(11.6f, 4.0f, 9.6f);
        m_pop();
        if (lod == 0) {
            set_color(0.45f, 0.30f, 0.28f);             /* chimney */
            prim_box(3.0f, 7.5f, -1.5f, 1.2f, 5.0f, 1.2f);
            set_door_color();                           /* door */
            prim_box(0.0f, 1.5f, 4.05f, 1.8f, 3.0f, 0.2f);
        }
    }
    if (on(PART_GLASS)) {
        window_fb(-3.2f, 3.6f, 4.05f, 2.0f, 2.0f, lod);
        window_fb( 3.2f, 3.6f, 4.05f, 2.0f, 2.0f, lod);
        window_fb(-3.2f, 3.6f, -4.05f, 2.0f, 2.0f, lod);
        window_fb( 3.2f, 3.6f, -4.05f, 2.0f, 2.0f, lod);
        window_side( 5.05f, 3.6f, 0.0f, 2.0f, 2.0f, lod);
        window_side(-5.05f, 3.6f, 0.0f, 2.0f, 2.0f, lod);
    }
}

static void draw_house_b(const Color4 *c, int lod)
{
    if (on(PART_TINT)) {
        set_color(c->r, c->g, c->b);                    /* walls, two storeys */
        prim_box(0.0f, 4.5f, 0.0f, 8.0f, 9.0f, 8.0f);
    }
    if (on(PART_FIXED)) {
        set_color(0.30f, 0.30f, 0.36f);                 /* roof, ridge along Z */
        m_push();
            m_translate(0.0f, 9.0f, 0.0f);
            m_rotate(90.0f, 0.0f, 1.0f, 0.0f);
            prim_gable(9.6f, 4.5f, 9.6f);
        m_pop();
        if (lod == 0) {
            set_color(0.40f, 0.28f, 0.26f);             /* chimney */
            prim_box(-2.5f, 10.5f, -2.0f, 1.2f, 4.0f, 1.2f);
            set_door_color();
            prim_box(0.0f, 1.5f, 4.05f, 1.8f, 3.0f, 0.2f);
        }
    }
    if (on(PART_GLASS)) {
        window_fb(-2.4f, 3.2f, 4.05f, 1.6f, 1.8f, lod);      /* ground floor */
        window_fb( 2.4f, 3.2f, 4.05f, 1.6f, 1.8f, lod);
        window_fb(-2.4f, 6.8f, 4.05f, 1.6f, 1.8f, lod);      /* upper floor  */
        window_fb( 2.4f, 6.8f, 4.05f, 1.6f, 1.8f, lod);
        window_fb( 0.0f, 6.8f, 4.05f, 1.6f, 1.8f, lod);
        window_fb(-2.4f, 6.8f, -4.05f, 1.6f, 1.8f, lod);
        window_fb( 2.4f, 6.8f, -4.05f, 1.6f, 1.8f, lod);
        window_side( 4.05f, 3.2f, 0.0f, 1.6f, 1.8f, lod);
        window_side(-4.05f, 3.2f, 0.0f, 1.6f, 1.8f, lod);
        window_side( 4.05f, 6.8f, 0.0f, 1.6f, 1.8f, lod);
        window_side(-4.05f, 6.8f, 0.0f, 1.6f, 1.8f, lod);
    }
}

static void draw_house_c(const Color4 *c, int lod)
{
    if (on(PART_TINT)) {
        set_color(c->r, c->g, c->b);                    /* walls */
        prim_box(0.0f, 2.25f, 0.0f, 6.0f, 4.5f, 6.0f);
    }
    if (on(PART_FIXED)) {
        set_color(0.35f, 0.25f, 0.45f);                 /* hip roof = 4-sided cone */
        m_push();
            m_translate(0.0f, 4.5f, 0.0f);
            m_rotate(45.0f, 0.0f, 1.0f, 0.0f);          /* align corners with walls */
            prim_frustum(4.6f, 0.0f, 3.5f, 4, 0);
        m_pop();
        if (lod == 0) {
            set_door_color();
            prim_box(0.0f, 1.4f, 3.05f, 1.4f, 2.8f, 0.2f);
        }
    }
    if (on(PART_GLASS)) {
        window_fb(-2.0f, 2.6f, 3.05f, 1.1f, 1.2f, lod);
        window_fb( 2.0f, 2.6f, 3.05f, 1.1f, 1.2f, lod);
        window_fb( 0.0f, 2.6f, -3.05f, 1.1f, 1.2f, lod);
        window_side( 3.05f, 2.6f, 0.0f, 1.1f, 1.2f, lod);
        window_side(-3.05f, 2.6f, 0.0f, 1.1f, 1.2f, lod);
    }
}

/* ---- Tree, lamp, fence ------------------------------------------------ */

static void draw_tree(const Color4 *c, int lod)
{
    if (on(PART_FIXED)) {
        set_color(0.35f, 0.22f, 0.10f);                 /* trunk */
        prim_frustum(0.6f, 0.4f, 3.0f, lod == 0 ? 8 : 4, 0);
    }
    if (on(PART_TINT)) {
        set_color(c->r, c->g, c->b);
        if (lod == 0) {                                 /* three foliage layers */
            m_push(); m_translate(0.0f, 2.5f, 0.0f);
                prim_frustum(3.2f, 0.0f, 4.0f, 10, CAP_BOTTOM); m_pop();
            m_push(); m_translate(0.0f, 4.5f, 0.0f);
                prim_frustum(2.5f, 0.0f, 3.5f, 10, CAP_BOTTOM); m_pop();
            m_push(); m_translate(0.0f, 6.5f, 0.0f);
                prim_frustum(1.8f, 0.0f, 3.0f, 10, CAP_BOTTOM); m_pop();
        } else {                                        /* one simple cone */
            m_push(); m_translate(0.0f, 2.5f, 0.0f);
                prim_frustum(3.0f, 0.0f, 7.0f, 6, 0); m_pop();
        }
    }
}

static void draw_lamp(int lod)
{
    if (on(PART_FIXED)) {
        set_color(0.18f, 0.18f, 0.20f);                 /* pole */
        prim_frustum(0.25f, 0.15f, 7.0f, lod == 0 ? 8 : 4, 0);
        if (lod == 0) {
            set_color(0.18f, 0.18f, 0.20f);             /* hood */
            m_push();
                m_translate(0.0f, 7.8f, 0.0f);
                prim_frustum(0.8f, 0.2f, 0.5f, 8, CAP_TOP);
            m_pop();
        }
    }
    if (on(PART_GLASS)) {
        glass_begin(1);                                 /* bulb */
        prim_box(0.0f, 7.4f, 0.0f, 0.9f, 0.8f, 0.9f);
        glass_end();
    }
}

static void draw_fence(const Color4 *c, int lod)
{
    int i;
    if (!on(PART_TINT)) return;
    set_color(c->r, c->g, c->b);
    if (lod == 0) {
        prim_box(0.0f, 0.55f, 0.0f, 6.0f, 0.2f, 0.15f);  /* lower rail */
        prim_box(0.0f, 1.05f, 0.0f, 6.0f, 0.2f, 0.15f);  /* upper rail */
        for (i = -1; i <= 1; i++)                        /* posts */
            prim_box(3.0f * (float)i, 0.7f, 0.0f, 0.25f, 1.4f, 0.25f);
    } else {
        prim_box(0.0f, 0.7f, 0.0f, 6.0f, 1.4f, 0.15f);   /* one solid board */
    }
}

/* Draw the selected parts of one model at one level of detail */
static void draw_model(ObjType type, int lod, const Color4 *c)
{
    switch (type) {
        case OBJ_HOUSE_A: draw_house_a(c, lod); break;
        case OBJ_HOUSE_B: draw_house_b(c, lod); break;
        case OBJ_HOUSE_C: draw_house_c(c, lod); break;
        case OBJ_TREE:    draw_tree(c, lod);    break;
        case OBJ_LAMP:    draw_lamp(lod);       break;
        case OBJ_FENCE:   draw_fence(c, lod);   break;
        default:          break;
    }
}

/* =========================================================================
 * 4. INIT: record arrays and compile display lists
 * ====================================================================== */

static int group_mask(int group)
{
    switch (group) {
        case G_FIXED: return PART_FIXED;
        case G_TINT:  return PART_TINT;
        case G_GLASS: return PART_GLASS;
        default:      return PART_ALL;
    }
}

/* Run the draw functions with the recorder switched on */
static void record_group(ObjType t, int lod, int group)
{
    Color4 dummy = { 1.0f, 1.0f, 1.0f, 1.0f };
    Geometry *g = &s_geom[t][lod][group];

    g->nv = 0; g->ni = 0;
    s_rec = g;
    s_recording = 1;
    s_sp = 0;
    mat_identity(s_stack[0]);
    s_partMask = group_mask(group);
    s_glow = 0.0f;

    draw_model(t, lod, &dummy);

    s_recording = 0;
    s_partMask = PART_ALL;
}

/* Compile one group into a display list by running the immediate path inside
 * glNewList/glEndList. Only G_FIXED keeps its colour calls; the other groups
 * are pure geometry so the caller can set colour and emission per instance. */
static void compile_group(ObjType t, int lod, int group)
{
    Color4 dummy = { 1.0f, 1.0f, 1.0f, 1.0f };

    if (s_geom[t][lod][group].ni == 0) { s_list[t][lod][group] = 0; return; }

    s_list[t][lod][group] = glGenLists(1);
    glNewList(s_list[t][lod][group], GL_COMPILE);
        s_partMask  = group_mask(group);
        s_emitColor = (group == G_FIXED);
        s_glow      = 0.0f;
        draw_model(t, lod, &dummy);
    glEndList();

    s_partMask  = PART_ALL;
    s_emitColor = 1;
}

void models_init(void)
{
    int t, l, g;

    for (t = 0; t < OBJ_TYPE_COUNT; t++) {
        for (l = 0; l < MODEL_LOD_COUNT; l++) {
            for (g = 0; g < G_COUNT; g++) {
                record_group((ObjType)t, l, g);
                compile_group((ObjType)t, l, g);
            }
        }
    }
    if (s_overflow)
        fprintf(stderr, "models: geometry buffer overflow, raise GEOM_MAX_*\n");

    printf("Model triangles (LOD0 / LOD1): house A %d/%d, house B %d/%d, house C %d/%d, "
           "tree %d/%d, lamp %d/%d, fence %d/%d\n",
           model_triangle_count(OBJ_HOUSE_A, 0), model_triangle_count(OBJ_HOUSE_A, 1),
           model_triangle_count(OBJ_HOUSE_B, 0), model_triangle_count(OBJ_HOUSE_B, 1),
           model_triangle_count(OBJ_HOUSE_C, 0), model_triangle_count(OBJ_HOUSE_C, 1),
           model_triangle_count(OBJ_TREE, 0),    model_triangle_count(OBJ_TREE, 1),
           model_triangle_count(OBJ_LAMP, 0),    model_triangle_count(OBJ_LAMP, 1),
           model_triangle_count(OBJ_FENCE, 0),   model_triangle_count(OBJ_FENCE, 1));
}

/* =========================================================================
 * 5. DRAW PATHS
 * ====================================================================== */

void model_draw_begin(int mode, int shadowPass)
{
    if (mode == DRAW_ARRAYS) {
        glEnableClientState(GL_VERTEX_ARRAY);
        if (!shadowPass) glEnableClientState(GL_NORMAL_ARRAY);
    }
}

void model_draw_end(int mode)
{
    if (mode == DRAW_ARRAYS) {
        glDisableClientState(GL_VERTEX_ARRAY);
        glDisableClientState(GL_NORMAL_ARRAY);
    }
}

/* One glDrawElements call for a recorded group */
static void draw_arrays_group(const Geometry *g, int withColorArray)
{
    if (g->ni == 0) return;
    glVertexPointer(3, GL_FLOAT, 0, g->pos);
    glNormalPointer(GL_FLOAT, 0, g->nrm);
    if (withColorArray) {
        glEnableClientState(GL_COLOR_ARRAY);
        glColorPointer(3, GL_FLOAT, 0, g->col);
    }
    glDrawElements(GL_TRIANGLES, g->ni, GL_UNSIGNED_SHORT, g->idx);
    if (withColorArray) glDisableClientState(GL_COLOR_ARRAY);
}

void model_draw(ObjType type, const Color4 *color, float glow, int lod, int mode)
{
    int bulb = (type == OBJ_LAMP);

    if (lod < 0 || lod >= MODEL_LOD_COUNT) lod = 0;
    s_glow = glow;

    if (mode == DRAW_LIST) {
        if (s_list[type][lod][G_FIXED]) glCallList(s_list[type][lod][G_FIXED]);
        if (s_list[type][lod][G_TINT]) {
            glColor3f(color->r, color->g, color->b);
            glCallList(s_list[type][lod][G_TINT]);
        }
        if (s_list[type][lod][G_GLASS]) {
            glass_begin(bulb);
            glCallList(s_list[type][lod][G_GLASS]);
            glass_end();
        }
    } else if (mode == DRAW_ARRAYS) {
        draw_arrays_group(&s_geom[type][lod][G_FIXED], 1);
        if (s_geom[type][lod][G_TINT].ni) {
            glColor3f(color->r, color->g, color->b);
            draw_arrays_group(&s_geom[type][lod][G_TINT], 0);
        }
        if (s_geom[type][lod][G_GLASS].ni) {
            glass_begin(bulb);
            draw_arrays_group(&s_geom[type][lod][G_GLASS], 0);
            glass_end();
        }
    } else {
        s_partMask = PART_ALL;
        s_emitColor = 1;
        draw_model(type, lod, color);
    }
}

void model_draw_shadow(ObjType type, int lod, int mode)
{
    Color4 dummy = { 0.0f, 0.0f, 0.0f, 1.0f };

    if (lod < 0 || lod >= MODEL_LOD_COUNT) lod = 0;

    if (mode == DRAW_LIST) {
        if (s_list[type][lod][G_SHADOW]) glCallList(s_list[type][lod][G_SHADOW]);
    } else if (mode == DRAW_ARRAYS) {
        draw_arrays_group(&s_geom[type][lod][G_SHADOW], 0);
    } else {
        s_partMask = PART_ALL;
        s_emitColor = 0;          /* geometry only: keep the flat shadow colour */
        s_glow = 0.0f;
        draw_model(type, lod, &dummy);
        s_emitColor = 1;
    }
}

int model_triangle_count(ObjType type, int lod)
{
    if (lod < 0 || lod >= MODEL_LOD_COUNT) lod = 0;
    return s_geom[type][lod][G_SHADOW].ni / 3;
}

float model_bounding_radius(ObjType type)
{
    switch (type) {
        case OBJ_HOUSE_A: return 12.0f;
        case OBJ_HOUSE_B: return 15.0f;
        case OBJ_HOUSE_C: return 9.0f;
        case OBJ_TREE:    return 10.0f;   /* foliage tip is at 9.5 */
        case OBJ_LAMP:    return 8.5f;
        case OBJ_FENCE:   return 6.5f;
        default:          return 1.0f;
    }
}
