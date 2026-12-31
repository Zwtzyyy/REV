/* REV's own 2D drawing: boxes, gradients, shadows, paths and pictures, straight
 * into 32-bit pixels. Plain C with no Windows in it.
 *
 * The caller owns a strip of the window (`rvp`) and draws the same scene once
 * per strip. Every pixel is computed from its position in the window alone, so
 * redrawing any part gives exactly what drawing all of it would. */

typedef struct { float _11, _12, _21, _22, _31, _32; } rvp_mat;
typedef struct { float x0, y0, x1, y1; } rvp_seg;
typedef struct { int l, t, r, b; } rvp_rect;

static struct {
    uint32_t *px;       /* first pixel of row `top` */
    int stride, w, h;   /* size of the whole window */
    int top;
    rvp_rect clip;      /* in window pixels, always inside the strip */
    rvp_seg *seg;
    int seg_len, seg_cap;
    float *acc;
    size_t acc_cap;
    uint8_t *cov;
    uint32_t *row;
    int line_cap;
} rvp;

static void *rvw_mem(void *old, size_t n);

/* ---- colour ---- */
static inline uint32_t rvp_scale(uint32_t c, uint32_t a) {
    uint32_t x = (c & 0xff00ff) * a + 0x800080, y = (c >> 8 & 0xff00ff) * a + 0x800080;
    x = (x + (x >> 8 & 0xff00ff)) >> 8 & 0xff00ff;
    y = (y + (y >> 8 & 0xff00ff)) & 0xff00ff00;
    return x | y;
}
static float rvp_unit(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
/* Colour channels multiplied by alpha, as the pixels hold them. */
static uint32_t rvp_color(const float *c, float alpha) {
    float a = rvp_unit(c[3] * alpha) * 255;
    return (uint32_t)(a + .5f) << 24 | (uint32_t)(rvp_unit(c[0]) * a + .5f) << 16 | (uint32_t)(rvp_unit(c[1]) * a + .5f) << 8 | (uint32_t)(rvp_unit(c[2]) * a + .5f);
}

/* ---- what to fill with ---- */
typedef struct {
    int w, h;
    uint32_t *px;           /* with alpha, or */
    uint8_t *y, *cb, *cr;   /* opaque: brightness per pixel, colour per 2 by 2 */
} rvp_pic;
typedef struct rvp_ink {
    int kind;               /* 0 one colour, 1 gradient, 2 picture, 3 whatever `row` makes */
    uint32_t color;
    int32_t at[4], dx[4], dy[4]; /* gradient channels in 16.16, by window position */
    const rvp_pic *pic;
    float ux, uy, u0, vx, vy, v0;  /* window to picture */
    uint32_t alpha;
    void (*row)(const struct rvp_ink *, int y, int x, int n, uint32_t *out);
    const void *of;
} rvp_ink;

static inline uint32_t rvp_yuv(int y, int cb, int cr) {
    cb -= 128; cr -= 128;
    int r = y + ((91881 * cr + 32768) >> 16), g = y - ((22554 * cb + 46802 * cr + 32768) >> 16), b = y + ((116130 * cb + 32768) >> 16);
    r = r < 0 ? 0 : r > 255 ? 255 : r; g = g < 0 ? 0 : g > 255 ? 255 : g; b = b < 0 ? 0 : b > 255 ? 255 : b;
    return 0xff000000u | (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b;
}
/* A value between four neighbours. fx and fy are 0 to 256. */
static inline int rvp_mix4(int a, int b, int c, int d, int fx, int fy) {
    return ((a * (256 - fx) + b * fx) * (256 - fy) + (c * (256 - fx) + d * fx) * fy + 32768) >> 16;
}
static inline int rvp_plane(const uint8_t *p, int w, int h, int u, int v) {
    /* u and v are 24.8 positions, already moved to the pixel's corner. */
    int x = u >> 8, y = v >> 8, fx = u & 255, fy = v & 255;
    if (x < 0) x = fx = 0;
    if (y < 0) y = fy = 0;
    if (x >= w - 1) { x = w - 1; fx = 0; }
    if (y >= h - 1) { y = h - 1; fy = 0; }
    const uint8_t *a = p + (size_t)y * w + x, *b = fy ? a + w : a;
    return rvp_mix4(a[0], a[fx != 0], b[0], b[fx != 0], fx, fy);
}
static void rvp_sample(const rvp_ink *k, int y, int x, int n, uint32_t *out) {
    const rvp_pic *p = k->pic;
    int cw = (p->w + 1) / 2, ch = (p->h + 1) / 2;
    for (int i = 0; i < n; i++) {
        float px = x + i + .5f, py = y + .5f;
        int u = (int)floorf((px * k->ux + py * k->uy + k->u0) * 256 + .5f) - 128, v = (int)floorf((px * k->vx + py * k->vy + k->v0) * 256 + .5f) - 128;
        if (p->px) {
            int ix = u >> 8, iy = v >> 8, fx = u & 255, fy = v & 255;
            if (ix < 0) ix = fx = 0;
            if (iy < 0) iy = fy = 0;
            if (ix >= p->w - 1) { ix = p->w - 1; fx = 0; }
            if (iy >= p->h - 1) { iy = p->h - 1; fy = 0; }
            const uint32_t *a = p->px + (size_t)iy * p->w + ix, *b = fy ? a + p->w : a;
            uint32_t c = 0;
            if (!fx && !fy) c = *a;
            else for (int s = 0; s < 32; s += 8)
                c |= (uint32_t)rvp_mix4(a[0] >> s & 255, a[fx != 0] >> s & 255, b[0] >> s & 255, b[fx != 0] >> s & 255, fx, fy) << s;
            out[i] = c;
        } else {
            /* Colour samples sit between pairs of pixels. */
            int cu = (u + 128) / 2 - 128, cv = (v + 128) / 2 - 128;
            out[i] = rvp_yuv(rvp_plane(p->y, p->w, p->h, u, v), rvp_plane(p->cb, cw, ch, cu, cv), rvp_plane(p->cr, cw, ch, cu, cv));
        }
    }
}
/* Slow gradients show steps on 8-bit screens. A fixed pattern hides them. */
static const uint8_t rvp_bayer[8][8] = {
    {0, 32, 8, 40, 2, 34, 10, 42}, {48, 16, 56, 24, 50, 18, 58, 26}, {12, 44, 4, 36, 14, 46, 6, 38}, {60, 28, 52, 20, 62, 30, 54, 22},
    {3, 35, 11, 43, 1, 33, 9, 41}, {51, 19, 59, 27, 49, 17, 57, 25}, {15, 47, 7, 39, 13, 45, 5, 37}, {63, 31, 55, 23, 61, 29, 53, 21}};
static void rvp_shade(const rvp_ink *k, int y, int x, int n, uint32_t *out) {
    int32_t c[4];
    for (int i = 0; i < 4; i++) c[i] = (int32_t)(k->at[i] + (int64_t)k->dx[i] * x + (int64_t)k->dy[i] * y);
    const uint8_t *d = rvp_bayer[y & 7];
    for (int i = 0; i < n; i++) {
        int32_t t = d[(x + i) & 7] << 10 | 512;
        uint32_t v = 0;
        for (int j = 0; j < 4; j++) {
            int32_t q = (c[j] + t) >> 16;
            v |= (uint32_t)(q < 0 ? 0 : q > 255 ? 255 : q) << (24 - j * 8);
            c[j] += k->dx[j];
        }
        out[i] = v;
    }
}
/* Colours a run of pixels. `cov` is how much of each is covered, or NULL for `flat`. */
static void rvp_run(const rvp_ink *k, int y, int x, int n, const uint8_t *cov, uint32_t flat) {
    if (x < rvp.clip.l) { if (cov) cov += rvp.clip.l - x; n -= rvp.clip.l - x; x = rvp.clip.l; }
    if (x + n > rvp.clip.r) n = rvp.clip.r - x;
    if (n <= 0 || y < rvp.clip.t || y >= rvp.clip.b || (!cov && !flat)) return;
    uint32_t *o = rvp.px + (size_t)(y - rvp.top) * rvp.stride + x;
    if (!k->kind) {
        uint32_t c = k->color;
        if (!cov) {
            if (flat < 255) c = rvp_scale(c, flat);
            uint32_t left = 255 - (c >> 24);
            if (!left) for (int i = 0; i < n; i++) o[i] = c;
            else for (int i = 0; i < n; i++) o[i] = c + rvp_scale(o[i], left);
        } else for (int i = 0; i < n; i++) if (cov[i]) {
            uint32_t s = cov[i] == 255 ? c : rvp_scale(c, cov[i]);
            o[i] = s + rvp_scale(o[i], 255 - (s >> 24));
        }
        return;
    }
    uint32_t *c = rvp.row;
    if (k->kind == 1) rvp_shade(k, y, x, n, c); else if (k->kind == 3) k->row(k, y, x, n, c); else rvp_sample(k, y, x, n, c);
    for (int i = 0; i < n; i++) {
        uint32_t a = cov ? cov[i] : flat;
        if (k->kind >= 2 && k->alpha < 255) a = (a * k->alpha + 127) / 255;
        uint32_t s = a == 255 ? c[i] : rvp_scale(c[i], a);
        o[i] = s >> 24 == 255 ? s : s + rvp_scale(o[i], 255 - (s >> 24));
    }
}

/* ---- boxes ---- */
static rvp_mat rvp_times(rvp_mat a, rvp_mat b) {
    return (rvp_mat){a._11 * b._11 + a._12 * b._21, a._11 * b._12 + a._12 * b._22,
        a._21 * b._11 + a._22 * b._21, a._21 * b._12 + a._22 * b._22,
        a._31 * b._11 + a._32 * b._21 + b._31, a._31 * b._12 + a._32 * b._22 + b._32};
}
static bool rvp_invert(rvp_mat m, rvp_mat *o) {
    float d = m._11 * m._22 - m._12 * m._21;
    if (fabsf(d) < 1e-9f) return false;
    *o = (rvp_mat){m._22 / d, -m._12 / d, -m._21 / d, m._11 / d, 0, 0};
    o->_31 = -(m._31 * o->_11 + m._32 * o->_21);
    o->_32 = -(m._31 * o->_12 + m._32 * o->_22);
    return true;
}
static uint8_t rvp_cov(float v) { return v <= 0 ? 0 : v >= 1 ? 255 : (uint8_t)(v * 255 + .5f); }
/* Distance from the edge of a rounded box centred on 0, negative inside. */
static float rvp_far(float x, float y, float hw, float hh, float r) {
    float dx = fabsf(x) - hw + r, dy = fabsf(y) - hh + r;
    float ox = fmaxf(dx, 0), oy = fmaxf(dy, 0);
    return fminf(fmaxf(dx, dy), 0) + (ox > 0 && oy > 0 ? sqrtf(ox * ox + oy * oy) : ox + oy) - r;
}
/* How much of the pixel run from x is inside an upright rounded box. */
static float rvp_inside(float x, float y, float l, float t, float r, float b, float rad) {
    float cx = x < l + rad ? l + rad : x > r - rad ? r - rad : x, cy = y < t + rad ? t + rad : y > b - rad ? b - rad : y;
    if (rad > .01f && cx != x && cy != y) return rvp_unit(.5f + rad - sqrtf((x - cx) * (x - cx) + (y - cy) * (y - cy)));
    return rvp_unit(fminf(x + .5f, r) - fmaxf(x - .5f, l)) * rvp_unit(fminf(y + .5f, b) - fmaxf(y - .5f, t));
}
static bool rvp_upright(rvp_mat m) { return fabsf(m._12) < 1e-5f && fabsf(m._21) < 1e-5f && m._11 > 0 && m._22 > 0; }

/* A rounded box. `stroke` draws only its edge, inside the box. `soft` fades
 * outwards over that distance, for shadows. */
static void rvp_box(rvp_mat m, float x, float y, float w, float h, float rad, float stroke, float soft, const rvp_ink *k) {
    if (w <= 0 || h <= 0) return;
    rad = fmaxf(0, fminf(rad, fminf(w, h) / 2));
    float grow = soft + 1;
    float cx = x + w / 2, cy = y + h / 2, sx = cx * m._11 + cy * m._21 + m._31, sy = cx * m._12 + cy * m._22 + m._32;
    float ex = fabsf(m._11) * (w / 2 + grow) + fabsf(m._21) * (h / 2 + grow) + 1, ey = fabsf(m._12) * (w / 2 + grow) + fabsf(m._22) * (h / 2 + grow) + 1;
    int x0 = (int)fmaxf(floorf(sx - ex), rvp.clip.l), x1 = (int)fminf(ceilf(sx + ex), rvp.clip.r);
    int y0 = (int)fmaxf(floorf(sy - ey), rvp.clip.t), y1 = (int)fminf(ceilf(sy + ey), rvp.clip.b);
    if (x0 >= x1 || y0 >= y1) return;
    if (rvp_upright(m) && soft <= 0) {
        float s = m._11, l = x * s + m._31, t = y * m._22 + m._32, r = l + w * s, b = t + h * m._22, d = stroke * s, q = rad * s;
        /* Between lo and hi every pixel of a row is covered the same. */
        float side = fmaxf(q, d) + 1;
        int lo = (int)ceilf(l + side), hi = (int)floorf(r - side);
        lo = lo < x0 ? x0 : lo > x1 ? x1 : lo;
        hi = hi < lo ? lo : hi > x1 ? x1 : hi;
        float mid = (l + r) / 2;
        for (int py = y0; py < y1; py++) {
            float fy = py + .5f;
            bool straight = fy > t + q + 1 && fy < b - q - 1;
            for (int px = x0; px < x1; px++) {
                if (px == lo && hi > lo) {
                    float c = rvp_inside(mid, fy, mid - 9, t, mid + 9, b, 0);
                    if (stroke > 0) c -= rvp_inside(mid, fy, mid - 9, t + d, mid + 9, b - d, 0);
                    rvp_run(k, py, x0, lo - x0, rvp.cov + x0, 0);
                    rvp_run(k, py, lo, hi - lo, NULL, rvp_cov(c));
                    px = hi;
                    if (px >= x1) break;
                }
                float fx = px + .5f, c = rvp_inside(fx, fy, l, t, r, b, straight ? 0 : q);
                if (stroke > 0 && c > 0 && w > 2 * stroke && h > 2 * stroke) c -= rvp_inside(fx, fy, l + d, t + d, r - d, b - d, straight ? 0 : fmaxf(0, q - d));
                rvp.cov[px] = rvp_cov(c);
            }
            if (hi > lo) rvp_run(k, py, hi, x1 - hi, rvp.cov + hi, 0);
            else rvp_run(k, py, x0, x1 - x0, rvp.cov + x0, 0);
        }
        return;
    }
    rvp_mat in;
    if (!rvp_invert(m, &in)) return;
    float scale = sqrtf(fabsf(m._11 * m._22 - m._12 * m._21));
    for (int py = y0; py < y1; py++) {
        for (int px = x0; px < x1; px++) {
            float fx = px + .5f, fy = py + .5f, u = fx * in._11 + fy * in._21 + in._31 - cx, v = fx * in._12 + fy * in._22 + in._32 - cy;
            float d = rvp_far(u, v, w / 2, h / 2, rad), c;
            if (soft > 0) { c = d <= 0 ? 1 : rvp_unit(1 - d / soft); c *= c; }
            else {
                c = rvp_unit(.5f - d * scale);
                if (stroke > 0) c -= rvp_unit(.5f - (d + stroke) * scale);
            }
            rvp.cov[px] = rvp_cov(c);
        }
        rvp_run(k, py, x0, x1 - x0, rvp.cov + x0, 0);
    }
}
/* From one colour to another across a box, in the direction of `turn`. */
static rvp_ink rvp_gradient(rvp_mat m, float w, float h, float turn, const float *from, const float *to, float alpha) {
    rvp_ink k = {1};
    rvp_mat in;
    float gx = cosf(turn), gy = sinf(turn), len = fabsf(w * gx) + fabsf(h * gy);
    if (!rvp_invert(m, &in) || len <= 0) { k.kind = 0; k.color = rvp_color(from, alpha); return k; }
    /* t = 0 at one end and 1 at the other, as a function of window position. */
    float tx = (in._11 * gx + in._12 * gy) / len, ty = (in._21 * gx + in._22 * gy) / len;
    float t0 = ((in._31 - w / 2) * gx + (in._32 - h / 2) * gy) / len + .5f + (tx + ty) / 2;
    for (int i = 0; i < 4; i++) {
        float a = rvp_unit(from[3] * alpha), b = rvp_unit(to[3] * alpha);
        if (i) { a *= rvp_unit(from[i - 1]); b *= rvp_unit(to[i - 1]); }
        a *= 255 * 65536.f; b *= 255 * 65536.f;
        k.at[i] = (int32_t)fmaxf(-1e9f, fminf(1e9f, a + (b - a) * t0));
        k.dx[i] = (int32_t)((b - a) * tx); k.dy[i] = (int32_t)((b - a) * ty);
    }
    return k;
}

/* ---- paths ---- */
static void rvp_add(float x0, float y0, float x1, float y1) {
    if (rvp.seg_len == rvp.seg_cap) rvp.seg = (rvp_seg *)rvw_mem(rvp.seg, (size_t)(rvp.seg_cap = rvp.seg_cap * 2 + 64) * sizeof *rvp.seg);
    rvp.seg[rvp.seg_len++] = (rvp_seg){x0, y0, x1, y1};
}
/* Adds one edge to a grid of signed areas. Summing a row from the left turns
 * them into how much of each pixel is inside. Rows are w + 2 long. */
static void rvp_edge(float *acc, int w, int h, float x0, float y0, float x1, float y1) {
    if (y0 == y1) return;
    float dir = 1;
    if (y0 > y1) { float t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; dir = -1; }
    if (y1 <= 0 || y0 >= h) return;
    float slope = (x1 - x0) / (y1 - y0), wide = (float)w;
    int end = y1 >= h ? h : (int)ceilf(y1);
    for (int y = y0 > 0 ? (int)y0 : 0; y < end; y++) {
        float *a = acc + (size_t)y * (w + 2), top = fmaxf((float)y, y0), low = fminf(y + 1.f, y1), d = (low - top) * dir;
        float p = x0 + (top - y0) * slope, q = x0 + (low - y0) * slope;
        if (p > q) { float t = p; p = q; q = t; }
        p = p < 0 ? 0 : p > wide ? wide : p; q = q < 0 ? 0 : q > wide ? wide : q;
        int i = (int)p, j = (int)ceilf(q);
        float f = p - i;
        if (j <= i + 1) {
            float mid = (p + q) / 2 - i;
            a[i] += d - d * mid; a[i + 1] += d * mid;
            continue;
        }
        float s = 1 / (q - p), g = q - j + 1, first = .5f * s * (1 - f) * (1 - f), last = .5f * s * g * g;
        a[i] += d * first;
        if (j == i + 2) a[i + 1] += d * (1 - first - last);
        else {
            float second = s * (1.5f - f);
            a[i + 1] += d * (second - first);
            for (int c = i + 2; c < j - 1; c++) a[c] += d * s;
            a[j - 1] += d * (1 - (second + (j - i - 3) * s) - last);
        }
        a[j] += d * last;
    }
}
static float *rvp_grid(size_t n) {
    if (n > rvp.acc_cap) rvp.acc = (float *)rvw_mem(rvp.acc, (rvp.acc_cap = n) * sizeof(float));
    memset(rvp.acc, 0, n * sizeof(float));
    return rvp.acc;
}
/* Fills what the collected edges enclose, or draws them as round-ended lines
 * `line` pixels wide. Leaves the list empty. */
static void rvp_paths(float line, const rvp_ink *k) {
    enum { ROWS = 16 };
    float l = 1e9f, t = 1e9f, r = -1e9f, b = -1e9f, e = line > 0 ? line / 2 + 1 : 0;
    int n = rvp.seg_len;
    rvp.seg_len = 0;
    for (int i = 0; i < n; i++) {
        rvp_seg *s = &rvp.seg[i];
        l = fminf(l, fminf(s->x0, s->x1)); r = fmaxf(r, fmaxf(s->x0, s->x1));
        t = fminf(t, fminf(s->y0, s->y1)); b = fmaxf(b, fmaxf(s->y0, s->y1));
    }
    int x0 = (int)fmaxf(0, floorf(l - e)), x1 = (int)fminf(rvp.w, ceilf(r + e) + 1), w = x1 - x0;
    int y0 = (int)fmaxf(rvp.clip.t, floorf(t - e)), y1 = (int)fminf(rvp.clip.b, ceilf(b + e));
    if (!n || w <= 0 || y0 >= y1 || x0 >= rvp.clip.r || x1 <= rvp.clip.l) return;
    y0 = y0 / ROWS * ROWS;
    for (int y = y0; y < y1; y += ROWS) {
        float *acc = rvp_grid((size_t)(w + 2) * ROWS);
        for (int i = 0; i < n; i++) {
            rvp_seg *s = &rvp.seg[i];
            if (line <= 0) { rvp_edge(acc, w, ROWS, s->x0 - x0, s->y0 - y, s->x1 - x0, s->y1 - y); continue; }
            float dx = s->x1 - s->x0, dy = s->y1 - s->y0, len = dx * dx + dy * dy, half = line / 2 + .5f;
            int px0 = (int)fmaxf(x0, floorf(fminf(s->x0, s->x1) - e)), px1 = (int)fminf(x1, ceilf(fmaxf(s->x0, s->x1) + e));
            int py0 = (int)fmaxf(y, floorf(fminf(s->y0, s->y1) - e)), py1 = (int)fminf(y + ROWS, ceilf(fmaxf(s->y0, s->y1) + e));
            for (int py = py0; py < py1; py++) for (int px = px0; px < px1; px++) {
                float vx = px + .5f - s->x0, vy = py + .5f - s->y0, u = len > 0 ? rvp_unit((vx * dx + vy * dy) / len) : 0;
                vx -= u * dx; vy -= u * dy;
                float d = vx * vx + vy * vy, *a = &acc[(size_t)(py - y) * (w + 2) + px - x0];
                if (d < half * half) *a = fmaxf(*a, half - sqrtf(d));
            }
        }
        for (int py = y > rvp.clip.t ? y : rvp.clip.t; py < y + ROWS && py < rvp.clip.b; py++) {
            float *a = acc + (size_t)(py - y) * (w + 2), sum = 0;
            for (int i = 0; i < w; i++) {
                if (line > 0) sum = a[i] * fminf(1, line); else sum += a[i];
                rvp.cov[x0 + i] = rvp_cov(fabsf(sum) + (line > 0 ? 0 : .001f));
            }
            rvp_run(k, py, x0, w, rvp.cov + x0, 0);
        }
    }
}
typedef struct { rvp_mat m; float x, y, sx, sy, tol; bool open, fill; } rvp_pen;
static void rvp_dot(rvp_pen *p, float x, float y, float *ox, float *oy) { *ox = x * p->m._11 + y * p->m._21 + p->m._31; *oy = x * p->m._12 + y * p->m._22 + p->m._32; }
static void rvp_line_to(rvp_pen *p, float x, float y) {
    float a, b;
    rvp_dot(p, x, y, &a, &b);
    rvp_add(p->x, p->y, a, b);
    p->x = a; p->y = b;
}
static void rvp_close(rvp_pen *p) {
    if (p->open && (p->x != p->sx || p->y != p->sy)) rvp_add(p->x, p->y, p->sx, p->sy);
    p->x = p->sx; p->y = p->sy; p->open = false;
}
static void rvp_move_to(rvp_pen *p, float x, float y) {
    if (p->fill) rvp_close(p);
    rvp_dot(p, x, y, &p->x, &p->y);
    p->sx = p->x; p->sy = p->y; p->open = true;
}
static void rvp_cubic_to(rvp_pen *p, float ax, float ay, float bx, float by, float x, float y) {
    float x0 = p->x, y0 = p->y, x1, y1, x2, y2, x3, y3;
    rvp_dot(p, ax, ay, &x1, &y1); rvp_dot(p, bx, by, &x2, &y2); rvp_dot(p, x, y, &x3, &y3);
    float bend = fmaxf(hypotf(x0 - 2 * x1 + x2, y0 - 2 * y1 + y2), hypotf(x1 - 2 * x2 + x3, y1 - 2 * y2 + y3));
    int n = (int)ceilf(sqrtf(bend * .75f / .08f));
    n = n < 1 ? 1 : n > 64 ? 64 : n;
    for (int i = 1; i <= n; i++) {
        float t = (float)i / n, u = 1 - t, a = u * u * u, b = 3 * u * u * t, c = 3 * u * t * t, d = t * t * t;
        float qx = i == n ? x3 : a * x0 + b * x1 + c * x2 + d * x3, qy = i == n ? y3 : a * y0 + b * y1 + c * y2 + d * y3;
        rvp_add(p->x, p->y, qx, qy);
        p->x = qx; p->y = qy;
    }
}
static void rvp_quad_to(rvp_pen *p, float ax, float ay, float x, float y) {
    float x0 = p->x, y0 = p->y, x1, y1, x2, y2;
    rvp_dot(p, ax, ay, &x1, &y1); rvp_dot(p, x, y, &x2, &y2);
    int n = (int)ceilf(sqrtf(hypotf(x0 - 2 * x1 + x2, y0 - 2 * y1 + y2) * .25f / .08f));
    n = n < 1 ? 1 : n > 64 ? 64 : n;
    for (int i = 1; i <= n; i++) {
        float t = (float)i / n, u = 1 - t;
        float qx = i == n ? x2 : u * u * x0 + 2 * u * t * x1 + t * t * x2, qy = i == n ? y2 : u * u * y0 + 2 * u * t * y1 + t * t * y2;
        rvp_add(p->x, p->y, qx, qy);
        p->x = qx; p->y = qy;
    }
}
/* An arc the way SVG describes it, as a few cubics. (px, py) is where it starts. */
static void rvp_arc_to(rvp_pen *p, float px, float py, float rx, float ry, float turn, bool large, bool sweep, float x, float y) {
    if (rx == 0 || ry == 0 || (px == x && py == y)) { rvp_line_to(p, x, y); return; }
    float a = turn * 0.01745329252f, c = cosf(a), s = sinf(a), dx = (px - x) / 2, dy = (py - y) / 2;
    float u = c * dx + s * dy, v = c * dy - s * dx, big = u * u / (rx * rx) + v * v / (ry * ry);
    rx = fabsf(rx); ry = fabsf(ry);
    if (big > 1) { rx *= sqrtf(big); ry *= sqrtf(big); }
    float q = rx * rx * v * v + ry * ry * u * u, k = sqrtf(fmaxf(0, (rx * rx * ry * ry - q) / q)) * (large == sweep ? -1 : 1);
    float mx = k * rx * v / ry, my = -k * ry * u / rx, ox = c * mx - s * my + (px + x) / 2, oy = s * mx + c * my + (py + y) / 2;
    float from = atan2f((v - my) / ry, (u - mx) / rx), to = atan2f((-v - my) / ry, (-u - mx) / rx), all = to - from;
    if (sweep && all < 0) all += 6.283185307f;
    if (!sweep && all > 0) all -= 6.283185307f;
    int n = (int)ceilf(fabsf(all) / 1.5708f - .001f);
    if (n < 1) n = 1;
    float step = all / n, h = 4.f / 3 * tanf(step / 4);
    for (int i = 0; i < n; i++) {
        float t0 = from + i * step, t1 = t0 + step, c0 = cosf(t0), s0 = sinf(t0), c1 = cosf(t1), s1 = sinf(t1);
        float ax = rx * (c0 - h * s0), ay = ry * (s0 + h * c0), bx = rx * (c1 + h * s1), by = ry * (s1 - h * c1), ex = rx * c1, ey = ry * s1;
        rvp_cubic_to(p, c * ax - s * ay + ox, s * ax + c * ay + oy, c * bx - s * by + ox, s * bx + c * by + oy,
                     i == n - 1 ? x : c * ex - s * ey + ox, i == n - 1 ? y : s * ex + c * ey + oy);
    }
}
static void rvp_lines_ready(int w) {
    if (w <= rvp.line_cap) return;
    rvp.cov = (uint8_t *)rvw_mem(rvp.cov, (size_t)w + 4);
    rvp.row = (uint32_t *)rvw_mem(rvp.row, ((size_t)w + 4) * 4);
    rvp.line_cap = w;
}
static void rvp_end(void) {
    free(rvp.seg); free(rvp.acc); free(rvp.cov); free(rvp.row);
    memset(&rvp, 0, sizeof rvp);
}
