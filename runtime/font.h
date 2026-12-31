/* REV's own font reader: TrueType and CFF outlines, variable fonts and layered
 * colour glyphs. Font files are mapped, so only the parts in use take memory.
 *
 * Fonts can come from anywhere, so every read is checked. Outside the file
 * reads as 0, and loops are bounded by the counts a font can really have. */

typedef struct { const uint8_t *d; size_t n; } rvf_blob;
typedef struct {
    rvf_blob b;
    uint32_t cmap, loca, glyf, hmtx, gsub, gpos, gdef, kern, cff, colr, cpal, fvar, gvar, avar, hvar, cblc, cbdt;
    int cmap_kind, upem, long_loca, glyphs, metrics;
    float asc, desc, gap;           /* in font units */
    float x_high, cap_high;         /* heights to line up with whole pixels; 0 to leave alone */
    float under_at, under_size;
    int axes;
    float at[8];                    /* place on each axis, -1 to 1 */
    float bold, slant;              /* made up when the family has no such face */
    /* CFF */
    uint32_t chars, gsubr, subr, fd_select, fd_array;
    /* what it was opened as */
    const uint8_t *file;
    int index, weight, optical;
} rvf_font;

static unsigned rvf_1(const rvf_font *f, size_t o) { return o < f->b.n ? f->b.d[o] : 0; }
static unsigned rvf_2(const rvf_font *f, size_t o) { return o + 2 <= f->b.n && o + 2 > o ? (unsigned)(f->b.d[o] << 8 | f->b.d[o + 1]) : 0; }
static int rvf_s2(const rvf_font *f, size_t o) { return (int16_t)rvf_2(f, o); }
static uint32_t rvf_4(const rvf_font *f, size_t o) { return (uint32_t)rvf_2(f, o) << 16 | rvf_2(f, o + 2); }

static uint32_t rvf_table(const rvf_font *f, uint32_t base, const char *tag) {
    int n = (int)rvf_2(f, base + 4);
    for (int i = 0; i < n; i++) {
        uint32_t r = base + 12 + 16 * (uint32_t)i, at = rvf_4(f, r + 8);
        if (r + 16 <= f->b.n && !memcmp(f->b.d + r, tag, 4)) return at < f->b.n ? at : 0;
    }
    return 0;
}
/* A name from the font, in lower case ASCII. */
static bool rvf_name(const rvf_font *f, uint32_t base, int id, char *out, int cap) {
    uint32_t t = rvf_table(f, base, "name");
    int n = (int)rvf_2(f, t + 2);
    for (int i = 0; t && i < n; i++) {
        uint32_t r = t + 6 + 12 * (uint32_t)i;
        if (rvf_2(f, r) != 3 || rvf_2(f, r + 6) != (unsigned)id || (rvf_2(f, r + 4) & 0x3ff) != 9) continue;
        uint32_t s = t + rvf_2(f, t + 4) + rvf_2(f, r + 10);
        int len = (int)rvf_2(f, r + 8) / 2, k = 0;
        for (int c = 0; c < len && k < cap - 1; c++) { unsigned u = rvf_2(f, s + 2 * (uint32_t)c); out[k++] = u >= 'A' && u <= 'Z' ? (char)(u + 32) : u < 128 ? (char)u : '?'; }
        out[k] = 0;
        return true;
    }
    return false;
}
static uint32_t rvf_base(const rvf_font *f, int index) { return rvf_4(f, 0) == 0x74746366 ? rvf_4(f, 12 + 4 * (size_t)index) : 0; }

/* ---- characters to glyphs ---- */
static int rvf_glyph(const rvf_font *f, uint32_t c) {
    uint32_t t = f->cmap;
    if (f->cmap_kind == 12) {
        uint32_t lo = 0, hi = rvf_4(f, t + 12);
        while (lo < hi) {
            uint32_t mid = lo + (hi - lo) / 2, r = t + 16 + 12 * mid;
            if (c < rvf_4(f, r)) hi = mid; else if (c > rvf_4(f, r + 4)) lo = mid + 1;
            else return (int)(rvf_4(f, r + 8) + c - rvf_4(f, r)) % 65536;
        }
        return 0;
    }
    if (f->cmap_kind != 4 || c > 0xffff) return 0;
    uint32_t seg = rvf_2(f, t + 6) / 2, lo = 0, hi = seg, end = t + 14, start = end + 2 * seg + 2, delta = start + 2 * seg, range = delta + 2 * seg;
    while (lo < hi) { uint32_t mid = (lo + hi) / 2; if (rvf_2(f, end + 2 * mid) < c) lo = mid + 1; else hi = mid; }
    if (lo >= seg || rvf_2(f, start + 2 * lo) > c) return 0;
    unsigned r = rvf_2(f, range + 2 * lo), g = c;
    if (r) { g = rvf_2(f, range + 2 * lo + r + 2 * (c - rvf_2(f, start + 2 * lo))); if (!g) return 0; }
    return (int)(g + rvf_2(f, delta + 2 * lo)) & 0xffff;
}

/* ---- variable fonts ---- */
static float rvf_f2(const rvf_font *f, size_t o) { return (float)rvf_s2(f, o) / 16384; }
static void rvf_axes(rvf_font *f, float weight, float optical, bool italic) {
    uint32_t t = f->fvar, list = t + rvf_2(f, t + 4);
    f->axes = t ? (int)rvf_2(f, t + 8) : 0;
    if (f->axes > 8) f->axes = 0;
    uint32_t map = f->avar + 8;
    for (int i = 0; i < f->axes; i++) {
        uint32_t a = list + (uint32_t)i * rvf_2(f, t + 10), tag = rvf_4(f, a);
        float lo = (int32_t)rvf_4(f, a + 4) / 65536.f, def = (int32_t)rvf_4(f, a + 8) / 65536.f, hi = (int32_t)rvf_4(f, a + 12) / 65536.f, v = def;
        if (tag == 0x77676874) v = weight;            /* wght */
        if (tag == 0x6f70737a) v = optical;           /* opsz */
        if (tag == 0x6974616c && italic) v = hi;      /* ital */
        v = v < lo ? lo : v > hi ? hi : v;
        v = v < def ? (def > lo ? (v - def) / (def - lo) : 0) : hi > def ? (v - def) / (hi - def) : 0;
        if (f->avar) {
            int n = (int)rvf_2(f, map);
            for (int k = 1; k < n; k++) {
                uint32_t p = map + 2 + 4 * (uint32_t)k;
                float x0 = rvf_f2(f, p - 4), x1 = rvf_f2(f, p), y0 = rvf_f2(f, p - 2), y1 = rvf_f2(f, p + 2);
                if (v <= x1) { v = x1 > x0 ? y0 + (y1 - y0) * (v - x0) / (x1 - x0) : y1; break; }
            }
            map += 2 + 4 * (uint32_t)n;
        }
        f->at[i] = v;
    }
}
static float rvf_reach(float v, float lo, float peak, float hi) {
    if (peak == 0 || v == peak) return 1;
    if (v <= lo || v >= hi) return 0;
    return v < peak ? (v - lo) / (peak - lo) : (hi - v) / (hi - peak);
}
/* Change of a glyph's width, from the table made for that. */
static float rvf_wider(const rvf_font *f, int g) {
    uint32_t t = f->hvar, store = t + rvf_4(f, t + 4), map = rvf_4(f, t + 8);
    unsigned outer = 0, inner = (unsigned)g;
    if (map) {
        map += t;
        unsigned form = rvf_1(f, map + 1), size = (form >> 4 & 3) + 1, bits = (form & 15) + 1, wide = rvf_1(f, map) != 0;
        uint32_t n = wide ? rvf_4(f, map + 2) : rvf_2(f, map + 2), k = (uint32_t)g < n ? (uint32_t)g : n ? n - 1 : 0, v = 0;
        for (unsigned i = 0; i < size; i++) v = v << 8 | rvf_1(f, map + (wide ? 6 : 4) + k * size + i);
        outer = v >> bits; inner = v & ((1u << bits) - 1);
    }
    if (outer >= rvf_2(f, store + 6)) return 0;
    uint32_t d = store + rvf_4(f, store + 8 + 4 * outer), regions = store + rvf_4(f, store + 2);
    unsigned n = rvf_2(f, d + 4), words = rvf_2(f, d + 2), axes = rvf_2(f, regions);
    bool longs = words & 0x8000;
    words &= 0x7fff;
    if (inner >= rvf_2(f, d) || axes > 8 || longs) return 0;
    uint32_t row = d + 6 + 2 * n + inner * (words * 2 + (n - words));
    float sum = 0;
    for (unsigned i = 0; i < n; i++) {
        float k = 1, v = i < words ? (float)rvf_s2(f, row + 2 * i) : (float)(int8_t)rvf_1(f, row + 2 * words + i - words);
        uint32_t r = regions + 4 + rvf_2(f, d + 6 + 2 * i) * axes * 6;
        for (unsigned a = 0; a < axes && k; a++) k *= rvf_reach(f->at[a], rvf_f2(f, r + 6 * a), rvf_f2(f, r + 6 * a + 2), rvf_f2(f, r + 6 * a + 4));
        sum += v * k;
    }
    return sum;
}
static float rvf_wide(const rvf_font *f, int g) {
    int k = g < f->metrics ? g : f->metrics - 1;
    if (k < 0) return 0;
    float w = (float)rvf_2(f, f->hmtx + 4 * (uint32_t)k);
    if (f->axes && f->hvar) w += rvf_wider(f, g);
    return w;
}

/* ---- TrueType outlines ---- */
typedef struct { float x, y; bool on, end; } rvf_dot;
typedef struct { rvf_dot *p; int len, cap; } rvf_dots;
static void rvf_put(rvf_dots *o, float x, float y, bool on, bool end) {
    if (o->len == o->cap) o->p = (rvf_dot *)rvw_mem(o->p, (size_t)(o->cap = o->cap * 2 + 64) * sizeof *o->p);
    o->p[o->len++] = (rvf_dot){x, y, on, end};
}
static uint32_t rvf_points(const rvf_font *f, uint32_t p, uint32_t end, int *list, int *count, int most) {
    int n = (int)rvf_1(f, p++), at = 0, k = 0;
    if (!n) { *count = -1; return p; }
    if (n & 0x80) n = (n & 0x7f) << 8 | (int)rvf_1(f, p++);
    while (k < n && p < end) {
        unsigned c = rvf_1(f, p++), run = (c & 0x7f) + 1;
        for (unsigned i = 0; i < run && k < n; i++, k++) {
            at += (int)(c & 0x80 ? rvf_2(f, p) : rvf_1(f, p)); p += c & 0x80 ? 2 : 1;
            if (k < most) list[k] = at;
        }
    }
    *count = k < most ? k : most;
    return p;
}
static uint32_t rvf_deltas(const rvf_font *f, uint32_t p, uint32_t end, float *out, int n) {
    for (int k = 0; k < n && p < end;) {
        unsigned c = rvf_1(f, p++), run = (c & 0x3f) + 1;
        for (unsigned i = 0; i < run; i++) {
            float v = 0;
            if (!(c & 0x80)) { if (c & 0x40) { v = (float)rvf_s2(f, p); p += 2; } else v = (float)(int8_t)rvf_1(f, p++); }
            if (k < n) out[k++] = v;
        }
    }
    return p;
}
/* Moves the n points of a glyph (plus 4 for its margins) to the chosen weight. */
static void rvf_vary(const rvf_font *f, int g, rvf_dot *pt, int n, bool whole) {
    uint32_t t = f->gvar;
    if (!f->axes || !t || g >= (int)rvf_2(f, t + 12)) return;
    bool big = rvf_2(f, t + 14) & 1;
    uint32_t at = t + 20, a = big ? rvf_4(f, at + 4 * (uint32_t)g) : 2 * rvf_2(f, at + 2 * (uint32_t)g), b = big ? rvf_4(f, at + 4 * (uint32_t)g + 4) : 2 * rvf_2(f, at + 2 * (uint32_t)g + 2);
    if (b <= a) return;
    uint32_t d = t + rvf_4(f, t + 16) + a, stop = t + rvf_4(f, t + 16) + b, shared = t + rvf_4(f, t + 8), head = d + 4, data = d + rvf_2(f, d + 2);
    int tuples = (int)rvf_2(f, d), all = n + 4, axes = f->axes, common = -1;
    size_t room = (size_t)all;
    float *mem = (float *)rvw_mem(NULL, room * (sizeof(float) * 6 + sizeof(int) * 2 + 1)), *dx = mem, *dy = mem + room, *sx = dy + room, *sy = sx + room, *ox = sy + room, *oy = ox + room;
    int *list = (int *)(oy + room), *both = list + room;
    bool *hit = (bool *)(both + room);
    for (int i = 0; i < all; i++) { ox[i] = i < n ? pt[i].x : 0; oy[i] = i < n ? pt[i].y : 0; sx[i] = sy[i] = 0; }
    if (tuples & 0x8000) data = rvf_points(f, data, stop, both, &common, all);
    tuples &= 0xfff;
    for (int i = 0; i < tuples && head < stop; i++) {
        uint32_t size = rvf_2(f, head), kind = rvf_2(f, head + 2), peak = head + 4, p = data;
        head += 4;
        if (kind & 0x8000) head += 2 * (uint32_t)axes; else peak = shared + (kind & 0xfff) * 2 * (uint32_t)axes;
        uint32_t span = head;
        if (kind & 0x4000) head += 4 * (uint32_t)axes;
        data += size;
        float k = 1;
        for (int x = 0; x < axes && k; x++) {
            float mid = rvf_f2(f, peak + 2 * (uint32_t)x), lo = fminf(mid, 0), hi = fmaxf(mid, 0);
            if (kind & 0x4000) { lo = rvf_f2(f, span + 2 * (uint32_t)x); hi = rvf_f2(f, span + 2 * (uint32_t)(x + axes)); }
            k *= rvf_reach(f->at[x], lo, mid, hi);
        }
        if (!k) continue;
        int count = common, *use = both;
        if (kind & 0x2000) { p = rvf_points(f, p, stop, list, &count, all); use = list; }
        int many = count < 0 ? all : count;
        for (int j = 0; j < many; j++) dx[j] = dy[j] = 0;
        p = rvf_deltas(f, p, stop, dx, many);
        rvf_deltas(f, p, stop, dy, many);
        if (count < 0) { for (int j = 0; j < all; j++) { sx[j] += dx[j] * k; sy[j] += dy[j] * k; } continue; }
        /* Points left out follow their neighbours on the same outline. */
        memset(hit, 0, room);
        float *fx = (float *)rvw_mem(NULL, room * 2 * sizeof(float)), *fy = fx + room;
        memset(fx, 0, room * 2 * sizeof(float));
        for (int j = 0; j < many; j++) if (use[j] < all) { hit[use[j]] = true; fx[use[j]] = dx[j]; fy[use[j]] = dy[j]; }
        for (int s = 0, e; !whole && s < n; s = e + 1) {
            for (e = s; e < n - 1 && !pt[e].end; e++) {}
            int first = s;
            while (first <= e && !hit[first]) first++;
            if (first > e) continue;
            for (int j = first, last = first, left = e - s + 1; left > 0; left--) {
                j = j == e ? s : j + 1;
                if (!hit[j]) continue;
                for (int m = last == e ? s : last + 1; m != j; m = m == e ? s : m + 1)
                    for (int axis = 0; axis < 2; axis++) {
                        float *o = axis ? oy : ox, *v = axis ? fy : fx, a0 = o[last], a1 = o[j], d0 = v[last], d1 = v[j];
                        if (a0 > a1) { float q = a0; a0 = a1; a1 = q; q = d0; d0 = d1; d1 = q; }
                        v[m] = a0 == a1 ? (d0 == d1 ? d0 : 0) : o[m] <= a0 ? d0 : o[m] >= a1 ? d1 : d0 + (d1 - d0) * (o[m] - a0) / (a1 - a0);
                    }
                last = j;
            }
        }
        for (int j = 0; j < all; j++) { sx[j] += fx[j] * k; sy[j] += fy[j] * k; }
        free(fx);
    }
    for (int i = 0; i < n; i++) { pt[i].x += sx[i]; pt[i].y += sy[i]; }
    free(mem);
}
static void rvf_load(const rvf_font *f, int g, rvf_dots *o, int deep) {
    if (g < 0 || g >= f->glyphs || deep > 6 || o->len > 60000) return;
    uint32_t a = f->long_loca ? rvf_4(f, f->loca + 4 * (uint32_t)g) : 2 * rvf_2(f, f->loca + 2 * (uint32_t)g);
    uint32_t b = f->long_loca ? rvf_4(f, f->loca + 4 * (uint32_t)g + 4) : 2 * rvf_2(f, f->loca + 2 * (uint32_t)g + 2);
    if (b <= a || !f->glyf) return;
    uint32_t p = f->glyf + a, stop = f->glyf + b;
    int lines = rvf_s2(f, p), from = o->len;
    p += 10;
    if (lines >= 0) {
        if (!lines) return;
        int n = (int)rvf_2(f, p + 2 * (uint32_t)lines - 2) + 1;
        uint32_t ends = p, q = p + 2 * (uint32_t)lines;
        q += 2 + rvf_2(f, q);
        if (q + (uint32_t)n / 256 > stop) return;
        for (int i = 0; i < n;) {
            unsigned c = rvf_1(f, q++), run = c & 8 ? rvf_1(f, q++) + 1 : 1;
            while (run-- && i < n) { rvf_put(o, (float)c, 0, c & 1, false); i++; }
        }
        for (int axis = 0, v; axis < 2; axis++) {
            v = 0;
            for (int i = 0; i < n; i++) {
                rvf_dot *d = &o->p[from + i];
                unsigned c = axis ? (unsigned)d->y : (unsigned)d->x;
                if (!axis) d->y = d->x;
                if (c & (axis ? 4 : 2)) { int s = (int)rvf_1(f, q++); v += c & (axis ? 32 : 16) ? s : -s; }
                else if (!(c & (axis ? 32 : 16))) { v += rvf_s2(f, q); q += 2; }
                if (axis) d->y = (float)v; else d->x = (float)v;
            }
        }
        for (int i = 0; i < lines; i++) { int e = (int)rvf_2(f, ends + 2 * (uint32_t)i); if (e < n) o->p[from + e].end = true; }
        rvf_vary(f, g, o->p + from, n, false);
        return;
    }
    /* Made of other glyphs. Their offsets vary as if each were a point. */
    rvf_dot off[64];
    int parts = 0;
    unsigned flags = 32;
    for (uint32_t q = p; flags & 32 && parts < 64 && q < stop; parts++) {
        flags = rvf_2(f, q);
        off[parts] = (rvf_dot){0};
        if (flags & 2) { off[parts].x = flags & 1 ? (float)rvf_s2(f, q + 4) : (float)(int8_t)rvf_1(f, q + 4); off[parts].y = flags & 1 ? (float)rvf_s2(f, q + 6) : (float)(int8_t)rvf_1(f, q + 5); }
        q += (flags & 1 ? 8 : 6) + (flags & 8 ? 2 : flags & 64 ? 4 : flags & 128 ? 8 : 0);
    }
    rvf_vary(f, g, off, parts, true);
    for (int i = 0; i < parts; i++) {
        flags = rvf_2(f, p);
        int part = (int)rvf_2(f, p + 2), start = o->len;
        float m[4] = {1, 0, 0, 1};
        uint32_t s = p + (flags & 1 ? 8 : 6);
        if (flags & 8) { m[0] = m[3] = rvf_f2(f, s); s += 2; }
        else if (flags & 64) { m[0] = rvf_f2(f, s); m[3] = rvf_f2(f, s + 2); s += 4; }
        else if (flags & 128) { for (int k = 0; k < 4; k++) m[k] = rvf_f2(f, s + 2 * (uint32_t)k); s += 8; }
        rvf_load(f, part, o, deep + 1);
        float dx = off[i].x, dy = off[i].y;
        if (!(flags & 2)) {
            int a1 = (int)(flags & 1 ? rvf_2(f, p + 4) : rvf_1(f, p + 4)) + from, a2 = (int)(flags & 1 ? rvf_2(f, p + 6) : rvf_1(f, p + 5)) + start;
            if (a1 < start && a2 < o->len) { dx = o->p[a1].x - (m[0] * o->p[a2].x + m[2] * o->p[a2].y); dy = o->p[a1].y - (m[1] * o->p[a2].x + m[3] * o->p[a2].y); }
        }
        for (int k = start; k < o->len; k++) { rvf_dot *d = &o->p[k]; float x = d->x, y = d->y; d->x = m[0] * x + m[2] * y + dx; d->y = m[1] * x + m[3] * y + dy; }
        p = s;
    }
}

/* ---- where outlines go: scaled, with letter heights on whole pixels ---- */
typedef struct { rvp_pen pen; float bold, slant; float from[3], to[3]; } rvf_pen;
static float rvf_y(const rvf_pen *p, float y) {
    if (p->to[1] <= 0) return y;
    if (y <= 0) return y > p->from[0] ? 0 : y - p->from[0];
    if (y <= p->from[1]) return y * p->to[1] / p->from[1];
    if (y <= p->from[2]) return p->to[1] + (y - p->from[1]) * (p->to[2] - p->to[1]) / (p->from[2] - p->from[1]);
    return p->to[2] + y - p->from[2];
}
static void rvf_draw_dots(rvf_pen *q, const rvf_dots *o) {
    rvp_pen *p = &q->pen;
#define RVF_X(d) ((d).x + (d).y * q->slant)
#define RVF_Y(d) rvf_y(q, (d).y)
    for (int s = 0, e; s < o->len; s = e + 1) {
        for (e = s; e < o->len - 1 && !o->p[e].end; e++) {}
        int n = e - s + 1;
        const rvf_dot *d = o->p + s;
        if (n < 2) continue;
        rvf_dot a = d[0], last = d[n - 1];
        int i = 1, left = n - 1;
        if (!a.on) { i = 0; left = n; if (last.on) { a = last; left--; } else a = (rvf_dot){(a.x + last.x) / 2, (a.y + last.y) / 2, true}; }
        rvp_move_to(p, RVF_X(a), RVF_Y(a));
        while (left > 0) {
            rvf_dot c = d[i % n];
            i++; left--;
            if (c.on) { rvp_line_to(p, RVF_X(c), RVF_Y(c)); continue; }
            rvf_dot to = left > 0 ? d[i % n] : a;
            if (left > 0 && to.on) { i++; left--; } else if (left > 0) to = (rvf_dot){(c.x + to.x) / 2, (c.y + to.y) / 2, true};
            rvp_quad_to(p, RVF_X(c), RVF_Y(c), RVF_X(to), RVF_Y(to));
        }
        rvp_close(p);
    }
}

/* ---- CFF outlines, as in most .otf files ---- */
typedef struct { const rvf_font *f; rvf_pen *q; float s[48], x, y; int n, hints; uint32_t subr; bool wide, open; int ops; } rvf_cff;
/* Place and size of item i of an index. Returns where the index ends. */
static uint32_t rvf_index(const rvf_font *f, uint32_t t, uint32_t i, uint32_t *at, uint32_t *size) {
    uint32_t n = rvf_2(f, t), w = rvf_1(f, t + 2), v[3] = {1, 1, 1};
    if (at) *at = *size = 0;
    if (!n || w < 1 || w > 4) return t + 2;
    uint32_t want[3] = {i, i + 1, n}, data = t + 3 + (n + 1) * w - 1;
    for (int k = 0; k < 3; k++) if (want[k] <= n) { v[k] = 0; for (uint32_t b = 0; b < w; b++) v[k] = v[k] << 8 | rvf_1(f, t + 3 + want[k] * w + b); }
    if (at && i < n && v[1] >= v[0]) { *at = data + v[0]; *size = v[1] - v[0]; }
    return data + v[2];
}
/* A value from a dictionary. */
static bool rvf_dict(const rvf_font *f, uint32_t p, uint32_t size, int op, double *out, int want) {
    double s[48];
    int n = 0;
    for (uint32_t end = p + size; p < end && p < f->b.n;) {
        unsigned b = rvf_1(f, p++);
        if (b <= 21) {
            int o = (int)b;
            if (b == 12) o = 1200 + (int)rvf_1(f, p++);
            if (o == op) { for (int i = 0; i < want; i++) out[i] = i < n ? s[i] : 0; return true; }
            n = 0;
            continue;
        }
        double v = 0;
        if (b == 28) { v = rvf_s2(f, p); p += 2; }
        else if (b == 29) { v = (int32_t)rvf_4(f, p); p += 4; }
        else if (b == 30) {
            char t[40]; int k = 0;
            for (bool more = true; more && p < end;) {
                unsigned c = rvf_1(f, p++);
                for (int h = 4; h >= 0 && more; h -= 4) {
                    unsigned d = c >> h & 15;
                    if (d == 15) more = false;
                    else if (k < 36) { if (d < 10) t[k++] = (char)('0' + d); else if (d == 10) t[k++] = '.'; else if (d == 11) t[k++] = 'e'; else if (d == 12) { t[k++] = 'e'; t[k++] = '-'; } else if (d == 14) t[k++] = '-'; }
                }
            }
            t[k] = 0; v = strtod(t, NULL);
        }
        else if (b >= 32 && b <= 246) v = (int)b - 139;
        else if (b >= 247 && b <= 250) v = ((int)b - 247) * 256 + (int)rvf_1(f, p++) + 108;
        else if (b >= 251 && b <= 254) v = -((int)b - 251) * 256 - (int)rvf_1(f, p++) - 108;
        if (n < 48) s[n++] = v;
    }
    return false;
}
static uint32_t rvf_private(const rvf_font *f, uint32_t dict, uint32_t size) {
    double v[2], s;
    if (!rvf_dict(f, dict, size, 18, v, 2)) return 0;
    return rvf_dict(f, f->cff + (uint32_t)v[1], (uint32_t)v[0], 19, &s, 1) ? f->cff + (uint32_t)v[1] + (uint32_t)s : 0;
}
static void rvf_cff_open(rvf_font *f) {
    uint32_t t = f->cff, names = t + rvf_1(f, t + 2), top = rvf_index(f, names, 0, NULL, NULL), at, size, strings = rvf_index(f, top, 0, &at, &size);
    double v;
    f->gsubr = rvf_index(f, strings, 0, NULL, NULL);
    f->chars = rvf_dict(f, at, size, 17, &v, 1) ? t + (uint32_t)v : 0;
    f->subr = rvf_private(f, at, size);
    f->fd_array = rvf_dict(f, at, size, 1236, &v, 1) ? t + (uint32_t)v : 0;
    f->fd_select = rvf_dict(f, at, size, 1237, &v, 1) ? t + (uint32_t)v : 0;
}
static void rvf_c_move(rvf_cff *c, float dx, float dy) {
    if (c->open) rvp_close(&c->q->pen);
    c->x += dx; c->y += dy; c->open = true;
    rvp_move_to(&c->q->pen, c->x + c->y * c->q->slant, rvf_y(c->q, c->y));
}
static void rvf_c_line(rvf_cff *c, float dx, float dy) { c->x += dx; c->y += dy; rvp_line_to(&c->q->pen, c->x + c->y * c->q->slant, rvf_y(c->q, c->y)); }
static void rvf_c_curve(rvf_cff *c, float a, float b, float d, float e, float g, float h) {
    float x1 = c->x + a, y1 = c->y + b, x2 = x1 + d, y2 = y1 + e, k = c->q->slant;
    c->x = x2 + g; c->y = y2 + h;
    rvp_cubic_to(&c->q->pen, x1 + y1 * k, rvf_y(c->q, y1), x2 + y2 * k, rvf_y(c->q, y2), c->x + c->y * k, rvf_y(c->q, c->y));
}
static bool rvf_run(rvf_cff *c, uint32_t p, uint32_t size, int deep) {
    const rvf_font *f = c->f;
    float *s = c->s;
    for (uint32_t end = p + size; p < end && p < f->b.n;) {
        unsigned b = rvf_1(f, p++);
        if (++c->ops > 200000) return false;
        if (b >= 32 || b == 28) {
            float v;
            if (b == 28) { v = (float)rvf_s2(f, p); p += 2; }
            else if (b <= 246) v = (float)((int)b - 139);
            else if (b <= 250) v = (float)(((int)b - 247) * 256 + (int)rvf_1(f, p++) + 108);
            else if (b <= 254) v = (float)(-((int)b - 251) * 256 - (int)rvf_1(f, p++) - 108);
            else { v = (int32_t)rvf_4(f, p) / 65536.f; p += 4; }
            if (c->n < 48) s[c->n++] = v;
            continue;
        }
        int n = c->n, i = 0;
        switch (b) {
        case 1: case 3: case 18: case 23: case 19: case 20:
            c->hints += n / 2; c->wide = true;
            if (b == 19 || b == 20) p += (uint32_t)(c->hints + 7) / 8;
            break;
        case 21: if (n >= 2) rvf_c_move(c, s[n - 2], s[n - 1]); c->wide = true; break;
        case 22: if (n >= 1) rvf_c_move(c, s[n - 1], 0); c->wide = true; break;
        case 4: if (n >= 1) rvf_c_move(c, 0, s[n - 1]); c->wide = true; break;
        case 5: for (; i + 1 < n; i += 2) rvf_c_line(c, s[i], s[i + 1]); break;
        case 6: case 7: for (; i < n; i++) if ((b == 6) == !(i & 1)) rvf_c_line(c, s[i], 0); else rvf_c_line(c, 0, s[i]); break;
        case 8: for (; i + 5 < n; i += 6) rvf_c_curve(c, s[i], s[i + 1], s[i + 2], s[i + 3], s[i + 4], s[i + 5]); break;
        case 24: for (; i + 7 < n; i += 6) rvf_c_curve(c, s[i], s[i + 1], s[i + 2], s[i + 3], s[i + 4], s[i + 5]); if (i + 1 < n) rvf_c_line(c, s[i], s[i + 1]); break;
        case 25: for (; i + 7 < n; i += 2) rvf_c_line(c, s[i], s[i + 1]); if (i + 5 < n) rvf_c_curve(c, s[i], s[i + 1], s[i + 2], s[i + 3], s[i + 4], s[i + 5]); break;
        case 26: { float d = 0; if (n & 1) d = s[i++]; for (; i + 3 < n; i += 4, d = 0) rvf_c_curve(c, d, s[i], s[i + 1], s[i + 2], 0, s[i + 3]); break; }
        case 27: { float d = 0; if (n & 1) d = s[i++]; for (; i + 3 < n; i += 4, d = 0) rvf_c_curve(c, s[i], d, s[i + 1], s[i + 2], s[i + 3], 0); break; }
        case 30: case 31:
            for (bool flat = b == 31; i + 3 < n; i += 4, flat = !flat) {
                float extra = n - i == 5 ? s[i + 4] : 0;
                if (flat) rvf_c_curve(c, s[i], 0, s[i + 1], s[i + 2], extra, s[i + 3]); else rvf_c_curve(c, 0, s[i], s[i + 1], s[i + 2], s[i + 3], extra);
            }
            break;
        case 10: case 29: {
            uint32_t t = b == 10 ? c->subr : f->gsubr, count = rvf_2(f, t), at, len;
            if (!t || !n || deep > 10) return false;
            int k = (int)s[--c->n] + (count < 1240 ? 107 : count < 33900 ? 1131 : 32768);
            rvf_index(f, t, (uint32_t)k, &at, &len);
            if (k < 0 || !at) return false;
            if (!rvf_run(c, at, len, deep + 1)) return false;
            continue;
        }
        case 11: return true;
        case 14: if (c->open) rvp_close(&c->q->pen); c->open = false; return false;
        case 12: {
            unsigned e = rvf_1(f, p++);
            if (e == 34 && n >= 7) { rvf_c_curve(c, s[0], 0, s[1], s[2], s[3], 0); rvf_c_curve(c, s[4], 0, s[5], -s[2], s[6], 0); }
            if (e == 35 && n >= 12) { rvf_c_curve(c, s[0], s[1], s[2], s[3], s[4], s[5]); rvf_c_curve(c, s[6], s[7], s[8], s[9], s[10], s[11]); }
            if (e == 36 && n >= 9) { rvf_c_curve(c, s[0], s[1], s[2], s[3], s[4], 0); rvf_c_curve(c, s[5], 0, s[6], s[7], s[8], -(s[1] + s[3] + s[7])); }
            if (e == 37 && n >= 11) {
                float dx = s[0] + s[2] + s[4] + s[6] + s[8], dy = s[1] + s[3] + s[5] + s[7] + s[9];
                rvf_c_curve(c, s[0], s[1], s[2], s[3], s[4], s[5]);
                if (fabsf(dx) > fabsf(dy)) rvf_c_curve(c, s[6], s[7], s[8], s[9], s[10], -dy); else rvf_c_curve(c, s[6], s[7], s[8], s[9], -dx, s[10]);
            }
            break;
        }
        default: break;
        }
        c->n = 0;
    }
    return true;
}
static void rvf_cff_draw(const rvf_font *f, int g, rvf_pen *q) {
    uint32_t at, size, subr = f->subr;
    if (f->fd_select) {
        uint32_t t = f->fd_select, fd = 0, da, ds;
        if (rvf_1(f, t) == 0) fd = rvf_1(f, t + 1 + (uint32_t)g);
        else {
            uint32_t lo = 0, hi = rvf_2(f, t + 1);
            while (lo + 1 < hi) { uint32_t mid = (lo + hi) / 2; if (rvf_2(f, t + 3 + 3 * mid) <= (unsigned)g) lo = mid; else hi = mid; }
            fd = rvf_1(f, t + 5 + 3 * lo);
        }
        rvf_index(f, f->fd_array, fd, &da, &ds);
        subr = rvf_private(f, da, ds);
    }
    rvf_index(f, f->chars, (uint32_t)g, &at, &size);
    rvf_cff c = {f, q};
    c.subr = subr;
    if (at) rvf_run(&c, at, size, 0);
    if (c.open) rvp_close(&q->pen);
}

/* Collects the edges of a glyph into `rvp.seg`. (x, y) is where its baseline
 * starts and `size` is in pixels. `snap` lines letter heights up with pixels. */
static void rvf_outline(const rvf_font *f, int g, rvp_mat m, bool snap) {
    static rvf_dots dots;
    float k = 1.f / f->upem;
    /* `m` maps one em, y down. Here y goes up, in font units. */
    rvf_pen q = {{.m = {m._11 * k, m._12 * k, -m._21 * k, -m._22 * k, m._31, m._32}, .fill = true}};
    q.slant = f->slant;
    if (snap && f->x_high > 0) {
        float s = m._22 * k, x = roundf(f->x_high * s), c = roundf(f->cap_high * s);
        if (x >= 3 && x <= 40 && c > x) {
            q.from[0] = -f->upem * .022f; q.from[1] = f->x_high; q.from[2] = f->cap_high;
            q.to[1] = x / s; q.to[2] = c / s;
        }
    }
    dots.len = 0;
    if (!f->cff) rvf_load(f, g, &dots, 0);
    int copies = f->bold > 0 ? 3 : 1;
    for (int i = 0; i < copies; i++) {
        float d = f->bold * f->upem * (float)i / 2;
        q.pen.m._31 = m._31 + m._11 * k * d; q.pen.m._32 = m._32 + m._12 * k * d;
        if (f->cff) rvf_cff_draw(f, g, &q); else rvf_draw_dots(&q, &dots);
    }
}

/* ---- opening ---- */
static bool rvf_open(rvf_font *f, const uint8_t *data, size_t size, int index, float weight, float optical, bool italic) {
    memset(f, 0, sizeof *f);
    f->b = (rvf_blob){data, size};
    f->file = data; f->index = index; f->weight = (int)weight; f->optical = (int)optical;
    uint32_t base = rvf_base(f, index), head = rvf_table(f, base, "head"), hhea = rvf_table(f, base, "hhea"), maxp = rvf_table(f, base, "maxp"), os2 = rvf_table(f, base, "OS/2"), post = rvf_table(f, base, "post");
    if (!head || !hhea || !maxp) return false;
    f->upem = (int)rvf_2(f, head + 18);
    f->long_loca = rvf_2(f, head + 50) != 0;
    f->glyphs = (int)rvf_2(f, maxp + 4);
    f->metrics = (int)rvf_2(f, hhea + 34);
    if (f->upem < 16) return false;
    f->loca = rvf_table(f, base, "loca"); f->glyf = rvf_table(f, base, "glyf"); f->hmtx = rvf_table(f, base, "hmtx");
    f->gsub = rvf_table(f, base, "GSUB"); f->gpos = rvf_table(f, base, "GPOS"); f->gdef = rvf_table(f, base, "GDEF"); f->kern = rvf_table(f, base, "kern");
    f->cff = rvf_table(f, base, "CFF "); f->colr = rvf_table(f, base, "COLR"); f->cpal = rvf_table(f, base, "CPAL");
    f->fvar = rvf_table(f, base, "fvar"); f->gvar = rvf_table(f, base, "gvar"); f->avar = rvf_table(f, base, "avar"); f->hvar = rvf_table(f, base, "HVAR");
    if (f->cff) rvf_cff_open(f);
#ifndef _WIN32
    f->cblc = rvf_table(f, base, "CBLC"); f->cbdt = rvf_table(f, base, "CBDT");
    if (!f->cblc || !f->cbdt)
#endif
    if (!f->glyf && !f->chars) return false;
    float asc = (float)rvf_s2(f, hhea + 4), desc = (float)-rvf_s2(f, hhea + 6), gap = (float)rvf_s2(f, hhea + 8);
    if (os2 && (rvf_2(f, os2 + 62) & 128)) { asc = (float)rvf_s2(f, os2 + 68); desc = (float)-rvf_s2(f, os2 + 70); gap = (float)rvf_s2(f, os2 + 72); }
    else if (os2 && rvf_2(f, os2 + 74)) {
        float a = (float)rvf_2(f, os2 + 74), d = (float)rvf_2(f, os2 + 76);
        gap = fmaxf(0, asc + desc + gap - a - d); asc = a; desc = d;
    }
    f->asc = asc; f->desc = desc; f->gap = gap;
    f->under_at = post ? (float)-rvf_s2(f, post + 8) : f->upem * .1f;
    f->under_size = post && rvf_s2(f, post + 10) > 0 ? (float)rvf_s2(f, post + 10) : f->upem * .05f;
    uint32_t cmap = rvf_table(f, base, "cmap");
    int n = (int)rvf_2(f, cmap + 2), best = 0;
    for (int i = 0; cmap && i < n; i++) {
        uint32_t r = cmap + 4 + 8 * (uint32_t)i, t = cmap + rvf_4(f, r + 4);
        int p = (int)rvf_2(f, r), e = (int)rvf_2(f, r + 2), kind = (int)rvf_2(f, t);
        int score = kind == 12 ? 3 : kind == 4 && (p == 0 || (p == 3 && e == 1)) ? 2 : kind == 4 && p == 3 ? 1 : 0;
        if (score > best) { best = score; f->cmap = t; f->cmap_kind = kind; }
    }
    if (f->fvar) rvf_axes(f, weight, optical, italic);
    /* Chinese, Japanese and Korean faces look best left alone. */
    if (rvf_glyph(f, 'x') && f->glyphs < 12000 && !f->colr) {
        int kind = os2 ? (int)rvf_2(f, os2) : 0;
        f->x_high = kind >= 2 ? (float)rvf_s2(f, os2 + 86) : 0;
        f->cap_high = kind >= 2 ? (float)rvf_s2(f, os2 + 88) : 0;
        if (f->x_high <= 0 || f->cap_high <= f->x_high) f->x_high = 0;
    }
    return true;
}
static int rvf_layers(const rvf_font *f, int g, uint32_t *first) {
    uint32_t t = f->colr, lo = 0, hi = t ? rvf_2(f, t + 2) : 0, base = t + rvf_4(f, t + 4);
    while (lo < hi) {
        uint32_t mid = (lo + hi) / 2, r = base + 6 * mid, v = rvf_2(f, r);
        if (v == (unsigned)g) { *first = t + rvf_4(f, t + 8) + 4 * rvf_2(f, r + 2); return (int)rvf_2(f, r + 4); }
        if (v < (unsigned)g) lo = mid + 1; else hi = mid;
    }
    return 0;
}

/* ---- finding fonts ---- */
#ifdef _WIN32
typedef wchar_t rvf_path;
#else
typedef char rvf_path;
#endif
static struct { rvf_font *list[64]; int len; struct { rvf_path path[260]; const uint8_t *d; size_t n; } file[48]; int files; } rvf;
#ifdef _WIN32
static int rvf_words(const wchar_t *s, int *weight, bool *italic) {
    static const struct { const wchar_t *w; int v; } known[] = {
        {L"thin", 100}, {L"extralight", 200}, {L"ultralight", 200}, {L"semilight", 350}, {L"light", 300}, {L"regular", 400}, {L"normal", 400}, {L"book", 400}, {L"medium", 500},
        {L"semibold", 600}, {L"demibold", 600}, {L"demi", 600}, {L"extrabold", 800}, {L"ultrabold", 800}, {L"bold", 700}, {L"black", 900}, {L"heavy", 900}, {L"italic", -1}, {L"oblique", -1}};
    *weight = 400; *italic = false;
    while (*s) {
        while (*s == ' ') s++;
        if (!*s) break;
        size_t n = wcscspn(s, L" "), i = 0;
        for (; i < sizeof known / sizeof *known; i++) if (wcslen(known[i].w) == n && !_wcsnicmp(s, known[i].w, n)) break;
        if (i == sizeof known / sizeof *known) return 0;
        if (known[i].v < 0) *italic = true; else *weight = known[i].v;
        s += n;
    }
    return 1;
}
/* Looks through the list Windows keeps, where names read "Family Style & Family Style (TrueType)". */
static bool rvf_search(const wchar_t *family, int weight, bool italic, wchar_t *path, int *index, int *got, bool *leans) {
    int best = 1 << 30;
    size_t len = wcslen(family);
    for (int hive = 0; hive < 2; hive++) {
        HKEY key;
        if (RegOpenKeyExW(hive ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Fonts", 0, KEY_READ, &key)) continue;
        for (DWORD i = 0;; i++) {
            wchar_t name[512], file[260];
            DWORD nn = 512, fn = sizeof file - 2, type;
            LONG r = RegEnumValueW(key, i, name, &nn, NULL, &type, (BYTE *)file, &fn);
            if (r == ERROR_MORE_DATA) continue;
            if (r) break;
            if (type != REG_SZ) continue;
            file[fn / 2] = 0;
            wchar_t *tail = wcsrchr(name, '(');
            if (tail) { while (tail > name && tail[-1] == ' ') tail--; *tail = 0; }
            int at = 0;
            for (wchar_t *p = name; p; at++) {
                wchar_t *next = wcsstr(p, L" & ");
                if (next) { *next = 0; next += 3; }
                int w; bool it;
                if (!_wcsnicmp(p, family, len) && (!p[len] || p[len] == ' ') && rvf_words(p + len, &w, &it)) {
                    int score = abs(w - weight) * 2 + ((w < weight) != (weight >= 500)) + (it != italic) * 4000;
                    if (score < best) { best = score; *index = at; *got = w; *leans = it; wcscpy(path, file); }
                }
                p = next;
            }
        }
        RegCloseKey(key);
    }
    if (best == 1 << 30) return false;
    if (!wcschr(path, ':')) {
        wchar_t full[260];
        UINT n = GetWindowsDirectoryW(full, 200);
        if (!n || n + wcslen(path) + 8 > 260) return false;
        wcscpy(full + n, L"\\Fonts\\"); wcscat(full, path); wcscpy(path, full);
    }
    return true;
}
static const uint8_t *rvf_map(const wchar_t *path, size_t *size) {
    for (int i = 0; i < rvf.files; i++) if (!_wcsicmp(rvf.file[i].path, path)) { *size = rvf.file[i].n; return rvf.file[i].d; }
    if (rvf.files == 48) return NULL;
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    LARGE_INTEGER n;
    const uint8_t *d = NULL;
    if (f == INVALID_HANDLE_VALUE) return NULL;
    if (GetFileSizeEx(f, &n) && n.QuadPart > 12 && n.QuadPart < 1 << 30) {
        HANDLE m = CreateFileMappingW(f, NULL, PAGE_READONLY, 0, 0, NULL);
        if (m) { d = (const uint8_t *)MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0); CloseHandle(m); }
    }
    CloseHandle(f);
    if (!d) return NULL;
    wcscpy(rvf.file[rvf.files].path, path);
    rvf.file[rvf.files].d = d; rvf.file[rvf.files++].n = *size = (size_t)n.QuadPart;
    return d;
}
#else
static const uint8_t *rvf_map(const char *path, size_t *size) {
    for (int i = 0; i < rvf.files; i++) if (!strcmp(rvf.file[i].path, path)) { *size = rvf.file[i].n; return rvf.file[i].d; }
    if (rvf.files == 48 || strlen(path) > 259) return NULL;
    const uint8_t *d = rvo_map(path, size);
    if (!d) return NULL;
    strcpy(rvf.file[rvf.files].path, path);
    rvf.file[rvf.files].d = d; rvf.file[rvf.files++].n = *size;
    return d;
}
#endif
static int rvf_keep(const uint8_t *d, size_t n, int index, int weight, int got, float size, bool italic, bool leans) {
    rvf_font f;
    /* An app that uses very many sizes of a variable font shares the last few. */
    if (!rvf_open(&f, d, n, index, (float)weight, roundf(size), italic)) return -1;
    if (!f.fvar) { f.weight = got; f.optical = 0; }
    f.bold = !f.fvar && weight >= 600 && got < 550 ? 1.f / 36 : 0;
    f.slant = italic && !leans && !f.fvar ? .2f : 0;
    for (int i = 0; i < rvf.len; i++) {
        rvf_font *o = rvf.list[i];
        if (o->file == d && o->index == index && o->weight == f.weight && o->optical == f.optical && o->bold == f.bold && o->slant == f.slant) return i;
    }
    if (rvf.len == 64) return -1;
    rvf.list[rvf.len] = (rvf_font *)rvw_mem(NULL, sizeof f);
    *rvf.list[rvf.len] = f;
    return rvf.len++;
}
/* The font to use for a family, or -1. Bundled fonts win over installed ones. */
static int rvf_find(const wchar_t *family, int weight, bool italic, float size) {
    char want[64];
    int n = 0, best = 1 << 30, got = 400;
    bool leans = false;
    const rvw_file *pick = NULL;
    for (const wchar_t *c = family; *c && n < 63; c++) want[n++] = *c >= 'A' && *c <= 'Z' ? (char)(*c + 32) : *c < 128 ? (char)*c : '?';
    want[n] = 0;
    for (const rvw_file *p = rvw_files; p->name; p++) {
        size_t l = strlen(p->name);
        const char *e = l > 4 ? p->name + l - 4 : "";
        if (_stricmp(e, ".ttf") && _stricmp(e, ".otf") && _stricmp(e, "woff") && _stricmp(e, "off2") && _stricmp(e, ".ttc")) continue;
        rvf_font f = {{p->data, (size_t)(p->end - p->data)}};
        uint32_t base = rvf_base(&f, 0), os2 = rvf_table(&f, base, "OS/2");
        char name[2][96] = {"", ""};
        rvf_name(&f, base, 1, name[0], 96); rvf_name(&f, base, 16, name[1], 96);
        /* Fonts drawn for one size may add it to their name: "Newsreader 16pt". */
        bool same = false;
        for (int i = 0; i < 2; i++) same |= !strncmp(name[i], want, (size_t)n) && (!name[i][n] || name[i][n] == ' ');
        if (!same) continue;
        int w = (int)rvf_2(&f, os2 + 4);
        bool it = rvf_2(&f, os2 + 62) & 1, vary = rvf_table(&f, base, "fvar") != 0;
        int score = (vary ? 0 : abs(w - weight) * 2) + (it != italic) * 4000;
        if (score < best) { best = score; pick = p; got = w; leans = it; }
    }
    if (pick) return rvf_keep(pick->data, (size_t)(pick->end - pick->data), 0, weight, got, size, italic, leans);
#ifndef _WIN32
    char path[1024];
    int index = 0;
    size_t bytes;
    const char *like = rvc_like(want);
    bool ok = rvc_ask(want, 0, NULL, weight, italic, true, path, &index, &got, &leans) || (like && rvc_ask(like, 0, NULL, weight, italic, false, path, &index, &got, &leans));
#else
    /* The names every system has for its usual fonts. */
    if (!strcmp(want, "sans-serif")) family = L"Segoe UI";
    if (!strcmp(want, "monospace")) family = L"Consolas";
    if (!strcmp(want, "serif")) family = L"Georgia";
    wchar_t path[260];
    int index = 0;
    size_t bytes;
    bool ok = rvf_search(family, weight, italic, path, &index, &got, &leans);
    if (!ok) {
        /* "Segoe UI Variable Text" is a size of "Segoe UI Variable". */
        wchar_t cut[128];
        wcsncpy(cut, family, 127); cut[127] = 0;
        wchar_t *sp = wcsrchr(cut, ' ');
        if (sp && wcsstr(cut, L"Variable")) { *sp = 0; ok = rvf_search(cut, weight, italic, path, &index, &got, &leans); }
    }
#endif
    const uint8_t *d = ok ? rvf_map(path, &bytes) : NULL;
    return d ? rvf_keep(d, bytes, index, weight, got, size, italic, leans) : -1;
}
static void rvf_end(void) {
    for (int i = 0; i < rvf.len; i++) free(rvf.list[i]);
    for (int i = 0; i < rvf.files; i++) 
#ifdef _WIN32
        UnmapViewOfFile(rvf.file[i].d);
#else
        munmap((void *)rvf.file[i].d, rvf.file[i].n);
#endif
    memset(&rvf, 0, sizeof rvf);
}
