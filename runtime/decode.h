/* PNG and JPEG, read a few rows at a time and handed on as they come, so a
 * large file never has to fit in memory. Files are not trusted: reading past
 * the end gives zeros and every table index is bounded. */

typedef struct { void (*row)(void *to, int y, const uint32_t *px); void *to; } rvd_sink;
static unsigned rvd_be2(const uint8_t *p) { return (unsigned)p[0] << 8 | p[1]; }
static uint32_t rvd_be4(const uint8_t *p) { return (uint32_t)rvd_be2(p) << 16 | rvd_be2(p + 2); }

/* ---- PNG ---- */
typedef struct { uint16_t count[16], sym[288]; } rvd_tree;
typedef struct {
    const uint8_t *d, *end, *in, *in_end;  /* the file, and the data chunk being read */
    uint32_t bits; int nbits;
    bool bad;
    uint8_t *window; uint32_t out;
    int w, h, depth, kind, bpp;
    uint8_t *line, *prev;
    size_t len, fill;
    uint32_t pal[256]; int key[3]; bool keyed;
    int y, pass;
    uint32_t *px, *whole;
    const rvd_sink *sink;
} rvd_png;
static int rvd_byte(rvd_png *z) {
    while (z->in == z->in_end) {
        const uint8_t *p = z->in_end ? z->in_end + 4 : z->d + 8;
        for (; p + 12 <= z->end; p += 12 + rvd_be4(p)) {
            if (rvd_be4(p) > (size_t)(z->end - p) - 12) { z->bad = true; return 0; }
            if (!memcmp(p + 4, "IDAT", 4)) break;
        }
        if (p + 12 > z->end) { z->bad = true; return 0; }
        z->in = p + 8; z->in_end = z->in + rvd_be4(p);
    }
    return *z->in++;
}
static uint32_t rvd_bits(rvd_png *z, int n) {
    while (z->nbits < n) { z->bits |= (uint32_t)rvd_byte(z) << z->nbits; z->nbits += 8; }
    uint32_t v = z->bits & ((1u << n) - 1);
    z->bits >>= n; z->nbits -= n;
    return v;
}
static void rvd_grow(rvd_tree *t, const uint8_t *size, int n) {
    uint16_t at[16];
    memset(t->count, 0, sizeof t->count);
    for (int i = 0; i < n; i++) t->count[size[i]]++;
    t->count[0] = 0; at[0] = at[1] = 0;
    for (int i = 1; i < 15; i++) at[i + 1] = (uint16_t)(at[i] + t->count[i]);
    for (int i = 0; i < n; i++) if (size[i]) t->sym[at[size[i]]++] = (uint16_t)i;
}
static int rvd_symbol(rvd_png *z, const rvd_tree *t) {
    int code = 0, first = 0, at = 0;
    for (int n = 1; n < 16; n++) {
        code |= (int)rvd_bits(z, 1);
        int c = t->count[n];
        if (code - c < first) return t->sym[at + code - first];
        at += c; first = (first + c) << 1; code <<= 1;
        if (z->bad) break;
    }
    z->bad = true;
    return 0;
}
static int rvd_step(int pass, int axis) { static const uint8_t s[7][2] = {{8, 8}, {8, 8}, {4, 8}, {4, 4}, {2, 4}, {2, 2}, {1, 2}}; return s[pass][axis]; }
static int rvd_from(int pass, int axis) { static const uint8_t s[7][2] = {{0, 0}, {4, 0}, {0, 4}, {2, 0}, {0, 2}, {1, 0}, {0, 1}}; return s[pass][axis]; }
static int rvd_across(const rvd_png *z) { return z->pass < 0 ? z->w : (z->w - rvd_from(z->pass, 0) + rvd_step(z->pass, 0) - 1) / rvd_step(z->pass, 0); }
static int rvd_down(const rvd_png *z) { return z->pass < 0 ? z->h : (z->h - rvd_from(z->pass, 1) + rvd_step(z->pass, 1) - 1) / rvd_step(z->pass, 1); }
static uint32_t rvd_blend(unsigned r, unsigned g, unsigned b, unsigned a) { return a == 255 ? 0xff000000u | r << 16 | g << 8 | b : a << 24 | (r * a + 127) / 255 << 16 | (g * a + 127) / 255 << 8 | (b * a + 127) / 255; }
static void rvd_line(rvd_png *z) {
    uint8_t *l = z->line + 1, *p = z->prev + 1;
    size_t n = z->len - 1, bpp = (size_t)z->bpp;
    int f = z->line[0];
    for (size_t i = 0; i < n; i++) {
        int a = i >= bpp ? l[i - bpp] : 0, b = p[i], c = i >= bpp ? p[i - bpp] : 0, v = 0;
        if (f == 1) v = a; else if (f == 2) v = b; else if (f == 3) v = (a + b) / 2;
        else if (f == 4) { int q = a + b - c, pa = abs(q - a), pb = abs(q - b), pc = abs(q - c); v = pa <= pb && pa <= pc ? a : pb <= pc ? b : c; }
        l[i] = (uint8_t)(l[i] + v);
    }
    int w = rvd_across(z), d = z->depth, top = (1 << (d > 8 ? 8 : d)) - 1;
    for (int x = 0; x < w; x++) {
        unsigned s[4], full[4];
        int many = z->kind == 2 ? 3 : z->kind == 6 ? 4 : z->kind == 4 ? 2 : 1;
        for (int k = 0; k < many; k++) {
            size_t i = (size_t)x * (size_t)many + (size_t)k;
            full[k] = d == 16 ? rvd_be2(l + 2 * i) : d == 8 ? l[i] : (unsigned)(l[i * (size_t)d / 8] >> (8 - d - (int)(i * (size_t)d % 8))) & (unsigned)top;
            s[k] = d == 16 ? full[k] >> 8 : z->kind == 3 ? full[k] : full[k] * 255 / (unsigned)top;
        }
        uint32_t c;
        if (z->kind == 3) c = z->pal[s[0] & 255];
        else if (z->kind == 0) c = rvd_blend(s[0], s[0], s[0], z->keyed && (int)full[0] == z->key[0] ? 0 : 255);
        else if (z->kind == 4) c = rvd_blend(s[0], s[0], s[0], s[1]);
        else c = rvd_blend(s[0], s[1], s[2], z->kind == 6 ? s[3] : z->keyed && (int)full[0] == z->key[0] && (int)full[1] == z->key[1] && (int)full[2] == z->key[2] ? 0 : 255);
        if (z->pass < 0) z->px[x] = c;
        else z->whole[(size_t)(z->y * rvd_step(z->pass, 1) + rvd_from(z->pass, 1)) * (size_t)z->w + (size_t)(x * rvd_step(z->pass, 0) + rvd_from(z->pass, 0))] = c;
    }
    if (z->pass < 0) z->sink->row(z->sink->to, z->y, z->px);
    uint8_t *t = z->line; z->line = z->prev; z->prev = t;
}
static void rvd_size(rvd_png *z) {
    int per = z->kind == 2 ? 3 : z->kind == 6 ? 4 : z->kind == 4 ? 2 : 1;
    z->len = ((size_t)rvd_across(z) * (size_t)(per * z->depth) + 7) / 8 + 1;
    z->bpp = per * z->depth / 8; if (z->bpp < 1) z->bpp = 1;
    memset(z->prev, 0, z->len);
    z->fill = 0; z->y = 0;
}
static bool rvd_done(const rvd_png *z) { return z->pass < 0 ? z->y >= z->h : z->pass > 6; }
static void rvd_out(rvd_png *z, uint8_t v) {
    z->window[z->out++ & 32767] = v;
    if (rvd_done(z)) return;
    z->line[z->fill++] = v;
    if (z->fill < z->len) return;
    rvd_line(z);
    z->fill = 0; z->y++;
    if (z->pass >= 0) while (z->pass <= 6 && (z->y >= rvd_down(z) || rvd_across(z) <= 0)) { if (++z->pass <= 6) rvd_size(z); }
}
static void rvd_inflate(rvd_png *z) {
    static const uint16_t len_at[] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const uint8_t len_more[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const uint16_t far_at[] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static const uint8_t order[] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    rvd_tree lit, dist;
    uint8_t size[320];
    rvd_bits(z, 16);
    for (bool last = false; !last && !z->bad && !rvd_done(z);) {
        last = rvd_bits(z, 1);
        int kind = (int)rvd_bits(z, 2);
        if (kind == 0) {
            rvd_bits(z, z->nbits & 7);
            uint32_t n = rvd_bits(z, 16); rvd_bits(z, 16);
            while (n-- && !z->bad) rvd_out(z, (uint8_t)rvd_bits(z, 8));
            continue;
        }
        if (kind == 3) { z->bad = true; return; }
        if (kind == 1) {
            for (int i = 0; i < 288; i++) size[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
            rvd_grow(&lit, size, 288);
            for (int i = 0; i < 30; i++) size[i] = 5;
            rvd_grow(&dist, size, 30);
        } else {
            int nl = (int)rvd_bits(z, 5) + 257, nd = (int)rvd_bits(z, 5) + 1, nc = (int)rvd_bits(z, 4) + 4;
            memset(size, 0, 19);
            for (int i = 0; i < nc; i++) size[order[i]] = (uint8_t)rvd_bits(z, 3);
            rvd_grow(&lit, size, 19);
            if (nl > 286 || nd > 30) { z->bad = true; return; }
            for (int i = 0; i < nl + nd && !z->bad;) {
                int s = rvd_symbol(z, &lit);
                if (s < 16) { size[i++] = (uint8_t)s; continue; }
                int n = s == 16 ? 3 + (int)rvd_bits(z, 2) : s == 17 ? 3 + (int)rvd_bits(z, 3) : 11 + (int)rvd_bits(z, 7);
                uint8_t v = s == 16 && i ? size[i - 1] : 0;
                while (n-- && i < nl + nd) size[i++] = v;
            }
            rvd_grow(&lit, size, nl);
            rvd_grow(&dist, size + nl, nd);
        }
        while (!z->bad && !rvd_done(z)) {
            int s = rvd_symbol(z, &lit);
            if (s < 256) { rvd_out(z, (uint8_t)s); continue; }
            if (s == 256) break;
            if ((s -= 257) > 28) { z->bad = true; break; }
            int n = len_at[s] + (int)rvd_bits(z, len_more[s]), d = rvd_symbol(z, &dist);
            if (d > 29) { z->bad = true; break; }
            uint32_t back = far_at[d] + rvd_bits(z, d < 4 ? 0 : d / 2 - 1);
            while (n--) rvd_out(z, z->window[(z->out - back) & 32767]);
        }
    }
}
static bool rvd_png_read(const uint8_t *d, size_t n, const rvd_sink *sink) {
    rvd_png z = {d, d + n};
    z.w = (int)rvd_be4(d + 16); z.h = (int)rvd_be4(d + 20); z.depth = d[24]; z.kind = d[25]; z.pass = d[28] ? 0 : -1; z.sink = sink;
    if (z.kind > 6 || z.kind == 1 || z.kind == 5 || !(z.depth == 1 || z.depth == 2 || z.depth == 4 || z.depth == 8 || z.depth == 16)) return false;
    for (int i = 0; i < 256; i++) z.pal[i] = 0xff000000;
    for (const uint8_t *p = d + 8; p + 12 <= z.end; p += 12 + rvd_be4(p)) {
        uint32_t len = rvd_be4(p);
        if (len > (size_t)(z.end - p) - 12 || !memcmp(p + 4, "IDAT", 4)) break;
        if (!memcmp(p + 4, "PLTE", 4)) for (uint32_t i = 0; i < len / 3 && i < 256; i++) z.pal[i] = 0xff000000u | (uint32_t)p[8 + 3 * i] << 16 | (uint32_t)p[9 + 3 * i] << 8 | p[10 + 3 * i];
        if (!memcmp(p + 4, "tRNS", 4)) {
            if (z.kind == 3) for (uint32_t i = 0; i < len && i < 256; i++) z.pal[i] = rvd_blend(z.pal[i] >> 16 & 255, z.pal[i] >> 8 & 255, z.pal[i] & 255, p[8 + i]);
            else for (uint32_t i = 0; i < 3 && 2 * i + 1 < len; i++) { z.key[i] = (int)rvd_be2(p + 8 + 2 * i); z.keyed = true; }
        }
    }
    size_t line = (size_t)z.w * 8 + 16;
    uint8_t *mem = (uint8_t *)rvw_mem(NULL, 32768 + 2 * line + (size_t)z.w * 4);
    memset(mem, 0, 32768 + 2 * line);
    z.window = mem; z.line = mem + 32768; z.prev = z.line + line; z.px = (uint32_t *)(mem + 32768 + 2 * line);
    if (z.pass == 0) { size_t all = (size_t)z.w * (size_t)z.h * 4; z.whole = (uint32_t *)rvw_mem(NULL, all); memset(z.whole, 0, all); }
    rvd_size(&z);
    rvd_inflate(&z);
    if (z.whole) { for (int y = 0; y < z.h; y++) sink->row(sink->to, y, z.whole + (size_t)y * (size_t)z.w); free(z.whole); }
    free(mem);
    return true;
}

/* ---- JPEG ---- */
typedef struct { uint8_t size[256]; uint16_t code[17]; int32_t top[18], at[17]; uint8_t sym[256]; uint16_t fast[512]; } rvd_huff;
typedef struct {
    const uint8_t *p, *end;
    int w, h, comps, mw, mh, cols, rows, hmax, vmax, restart, kind;
    struct { int id, h, v, q, dc, ac, pred, bw, bh, stride; uint8_t *px; int16_t *co; } c[3];
    uint16_t q[4][64];
    rvd_huff dc[4], ac[4];
    uint32_t bits; int nbits, eob;
    bool stop, rgb;
} rvd_jpg;
static const uint8_t rvd_zig[64] = {0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};
static void rvd_fill(rvd_jpg *j) {
    while (j->nbits <= 24) {
        uint32_t b = 0;
        if (!j->stop && j->p < j->end) {
            b = *j->p;
            if (b == 0xff) { if (j->p + 1 < j->end && j->p[1] == 0) j->p += 2; else { j->stop = true; b = 0; } }
            else j->p++;
        }
        j->bits |= b << (24 - j->nbits);
        j->nbits += 8;
    }
}
static int rvd_get(rvd_jpg *j, int n) {
    if (!n) return 0;
    if (j->nbits < n) rvd_fill(j);
    int v = (int)(j->bits >> (32 - n));
    j->bits <<= n; j->nbits -= n;
    return v;
}
static int rvd_signed(rvd_jpg *j, int n) { int v = rvd_get(j, n); return n && v < 1 << (n - 1) ? v - (1 << n) + 1 : v; }
static int rvd_code(rvd_jpg *j, const rvd_huff *h) {
    if (j->nbits < 16) rvd_fill(j);
    unsigned f = h->fast[j->bits >> 23];
    if (f) { j->bits <<= f >> 8; j->nbits -= (int)(f >> 8); return (int)(f & 255); }
    for (int n = 10; n < 17; n++) {
        int32_t c = (int32_t)(j->bits >> (32 - n));
        if (c < h->top[n]) { j->bits <<= n; j->nbits -= n; return h->sym[(h->at[n] + c) & 255]; }
    }
    j->stop = true; j->bits = 0;
    return 0;
}
static void rvd_table(rvd_huff *h, const uint8_t *count, const uint8_t *sym, int n) {
    int code = 0, k = 0;
    memset(h, 0, sizeof *h);
    memcpy(h->sym, sym, (size_t)n);
    for (int s = 1; s < 17; s++) {
        h->at[s] = k - code;
        for (int i = 0; i < count[s - 1]; i++, k++, code++)
            if (s <= 9) for (int f = 0; f < 1 << (9 - s); f++) { int at = (code << (9 - s)) + f; if (at < 512) h->fast[at] = (uint16_t)(s << 8 | sym[k]); }
        h->top[s] = count[s - 1] ? code : 0;
        code <<= 1;
    }
}
static uint8_t rvd_clamp(int v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }
/* The usual two passes of an 8-point inverse cosine transform. Unsigned, as a
 * damaged file may hold numbers that do not fit. */
static void rvd_idct(const int16_t *in, const uint16_t *q, uint8_t *out, int stride) {
    int t[64];
#define RVD_1D(s0, s1, s2, s3, s4, s5, s6, s7) \
    uint32_t p2 = s2, p3 = s6, t1 = s4, t0 = s0, p1 = (p2 + p3) * 2217, t2 = p1 - p3 * 7567, t3 = p1 + p2 * 3135; p1 = t0; t0 = (p1 + t1) * 4096; t1 = (p1 - t1) * 4096; \
    uint32_t x0 = t0 + t3, x3 = t0 - t3, x1 = t1 + t2, x2 = t1 - t2, p4, p5; \
    t0 = s7; t1 = s5; t2 = s3; t3 = s1; p3 = t0 + t2; p4 = t1 + t3; p1 = t0 + t3; p2 = t1 + t2; p5 = (p3 + p4) * 4816; \
    t0 *= 1223; t1 *= 8410; t2 *= 12586; t3 *= 6149; p1 = p5 - p1 * 3685; p2 = p5 - p2 * 10497; p3 *= -8034u; p4 *= -1597u; \
    t3 += p1 + p4; t2 += p2 + p3; t1 += p2 + p4; t0 += p1 + p3;
    for (int i = 0; i < 8; i++) {
        const int16_t *d = in + i; const uint16_t *k = q + i; int *v = t + i;
        if (!(d[8] | d[16] | d[24] | d[32] | d[40] | d[48] | d[56])) { int dc = (int)((uint32_t)(d[0] * k[0]) * 4); for (int r = 0; r < 64; r += 8) v[r] = dc; continue; }
        RVD_1D(d[0] * k[0], d[8] * k[8], d[16] * k[16], d[24] * k[24], d[32] * k[32], d[40] * k[40], d[48] * k[48], d[56] * k[56])
        x0 += 512; x1 += 512; x2 += 512; x3 += 512;
        v[0] = (int)(x0 + t3) >> 10; v[56] = (int)(x0 - t3) >> 10; v[8] = (int)(x1 + t2) >> 10; v[48] = (int)(x1 - t2) >> 10;
        v[16] = (int)(x2 + t1) >> 10; v[40] = (int)(x2 - t1) >> 10; v[24] = (int)(x3 + t0) >> 10; v[32] = (int)(x3 - t0) >> 10;
    }
    for (int i = 0; i < 8; i++, out += stride) {
        int *v = t + 8 * i;
        RVD_1D(v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7])
        uint32_t half = 65536 + (128 << 17);
        x0 += half; x1 += half; x2 += half; x3 += half;
        out[0] = rvd_clamp((int)(x0 + t3) >> 17); out[7] = rvd_clamp((int)(x0 - t3) >> 17); out[1] = rvd_clamp((int)(x1 + t2) >> 17); out[6] = rvd_clamp((int)(x1 - t2) >> 17);
        out[2] = rvd_clamp((int)(x2 + t1) >> 17); out[5] = rvd_clamp((int)(x2 - t1) >> 17); out[3] = rvd_clamp((int)(x3 + t0) >> 17); out[4] = rvd_clamp((int)(x3 - t0) >> 17);
    }
}
static void rvd_block(rvd_jpg *j, int c, int16_t *b, int from, int to, int high, int low) {
    const rvd_huff *ac = &j->ac[j->c[c].ac];
    if (j->kind != 2) {
        int n = rvd_code(j, &j->dc[j->c[c].dc]) & 15;
        b[0] = (int16_t)(j->c[c].pred = (int16_t)(j->c[c].pred + rvd_signed(j, n)));
        for (int k = 1; k < 64;) {
            int s = rvd_code(j, ac), run = s >> 4;
            s &= 15;
            if (!s) { if (run < 15) break; k += 16; continue; }
            k += run;
            int v = rvd_signed(j, s);
            if (k < 64) b[rvd_zig[k++]] = (int16_t)v;
        }
        return;
    }
    if (!from) {
        if (!high) { int n = rvd_code(j, &j->dc[j->c[c].dc]) & 15; j->c[c].pred = (int16_t)(j->c[c].pred + rvd_signed(j, n)); b[0] = (int16_t)(j->c[c].pred * (1 << low)); }
        else if (rvd_get(j, 1)) b[0] = (int16_t)(b[0] | 1 << low);
        return;
    }
    if (!high) {
        if (j->eob) { j->eob--; return; }
        for (int k = from; k <= to;) {
            int s = rvd_code(j, ac), run = s >> 4;
            s &= 15;
            if (!s) { if (run < 15) { j->eob = (1 << run) - 1 + rvd_get(j, run); break; } k += 16; continue; }
            k += run;
            int v = rvd_signed(j, s) * (1 << low);
            if (k < 64) b[rvd_zig[k++]] = (int16_t)v;
        }
        return;
    }
    int one = 1 << low, k = from;
    if (!j->eob) for (; k <= to; k++) {
        int s = rvd_code(j, ac), run = s >> 4, v = 0;
        if (s & 15) v = rvd_get(j, 1) ? one : -one;
        else if (run < 15) { j->eob = (1 << run) + rvd_get(j, run); break; }
        for (; k <= to; k++) {
            int16_t *q = &b[rvd_zig[k]];
            if (*q) { if (rvd_get(j, 1) && !(*q & one)) *q = (int16_t)(*q + (*q > 0 ? one : -one)); }
            else if (!run--) { if (v) *q = (int16_t)v; break; }
        }
        if (j->stop && !j->bits) break;
    }
    if (j->eob) {
        for (; k <= to; k++) { int16_t *q = &b[rvd_zig[k]]; if (*q && rvd_get(j, 1) && !(*q & one)) *q = (int16_t)(*q + (*q > 0 ? one : -one)); }
        j->eob--;
    }
}
static void rvd_again(rvd_jpg *j) {
    j->bits = 0; j->nbits = 0; j->eob = 0; j->stop = false;
    for (int c = 0; c < 3; c++) j->c[c].pred = 0;
    while (j->p + 1 < j->end && !(j->p[0] == 0xff && j->p[1] >= 0xd0 && j->p[1] <= 0xd9)) j->p++;
    if (j->p + 1 < j->end && j->p[1] <= 0xd7) j->p += 2; else j->stop = true;
}
/* Turns one row of blocks, already in `px`, into pixels. */
static void rvd_emit(rvd_jpg *j, int row, uint32_t *line, const rvd_sink *sink) {
    for (int y = 0; y < j->mh && row * j->mh + y < j->h; y++) {
        const uint8_t *s[3];
        for (int c = 0; c < j->comps; c++) s[c] = j->c[c].px + (size_t)(y * j->c[c].v / j->vmax) * (size_t)j->c[c].stride;
        if (j->comps == 1) for (int x = 0; x < j->w; x++) line[x] = 0xff000000u | s[0][x] * 0x10101u;
        else if (j->rgb) for (int x = 0; x < j->w; x++) line[x] = 0xff000000u | (uint32_t)s[0][x * j->c[0].h / j->hmax] << 16 | (uint32_t)s[1][x * j->c[1].h / j->hmax] << 8 | s[2][x * j->c[2].h / j->hmax];
        else if (j->c[0].h == 2 && j->hmax == 2 && j->c[1].h == 1 && j->c[2].h == 1) for (int x = 0; x < j->w; x++) line[x] = rvp_yuv(s[0][x], s[1][x >> 1], s[2][x >> 1]);
        else for (int x = 0; x < j->w; x++) line[x] = rvp_yuv(s[0][x * j->c[0].h / j->hmax], s[1][x * j->c[1].h / j->hmax], s[2][x * j->c[2].h / j->hmax]);
        sink->row(sink->to, row * j->mh + y, line);
    }
}
static bool rvd_scan(rvd_jpg *j, const uint8_t *p, int len, uint32_t *line, const rvd_sink *sink) {
    int n = len > 0 ? p[0] : 0, which[3];
    if (n < 1 || n > j->comps || len < 4 + 2 * n) return false;
    for (int i = 0; i < n; i++) {
        which[i] = -1;
        for (int c = 0; c < j->comps; c++) if (j->c[c].id == p[1 + 2 * i]) which[i] = c;
        if (which[i] < 0) return false;
        j->c[which[i]].dc = p[2 + 2 * i] >> 4 & 3; j->c[which[i]].ac = p[2 + 2 * i] & 3;
    }
    int from = p[1 + 2 * n], to = p[2 + 2 * n], high = p[3 + 2 * n] >> 4, low = p[3 + 2 * n] & 15;
    if (from > 63 || to > 63 || low > 13) return false;
    j->p = p + len;
    j->bits = 0; j->nbits = 0; j->eob = 0; j->stop = false;
    for (int c = 0; c < 3; c++) j->c[c].pred = 0;
    bool alone = n == 1 && j->comps > 1, single = n == 1;
    if (j->kind != 2 && alone) return false; /* one colour at a time: rare enough to leave to Windows */
    int c0 = which[0], cols = single && j->kind == 2 ? (j->w * j->c[c0].h + 8 * j->hmax - 1) / (8 * j->hmax) : j->cols, rows = single && j->kind == 2 ? (j->h * j->c[c0].v + 8 * j->vmax - 1) / (8 * j->vmax) : j->rows, left = j->restart;
    for (int my = 0; my < rows; my++) {
        for (int mx = 0; mx < cols; mx++) {
            if (j->restart && left-- == 0) { rvd_again(j); left = j->restart - 1; }
            if (single && j->kind == 2) { rvd_block(j, c0, j->c[c0].co + ((size_t)my * (size_t)j->c[c0].bw + (size_t)mx) * 64, from, to, high, low); continue; }
            for (int i = 0; i < n; i++) {
                int c = which[i];
                for (int v = 0; v < j->c[c].v; v++) for (int h = 0; h < j->c[c].h; h++) {
                    if (j->kind == 2) { rvd_block(j, c, j->c[c].co + ((size_t)(my * j->c[c].v + v) * (size_t)j->c[c].bw + (size_t)(mx * j->c[c].h + h)) * 64, from, to, high, low); continue; }
                    int16_t b[64] = {0};
                    rvd_block(j, c, b, 0, 63, 0, 0);
                    rvd_idct(b, j->q[j->c[c].q], j->c[c].px + (size_t)(v * 8) * (size_t)j->c[c].stride + (size_t)(mx * j->c[c].h + h) * 8, j->c[c].stride);
                }
            }
        }
        if (j->kind != 2) rvd_emit(j, my, line, sink);
    }
    return true;
}
static bool rvd_jpg_read(const uint8_t *d, size_t size, const rvd_sink *sink) {
    rvd_jpg *j = (rvd_jpg *)rvw_mem(NULL, sizeof *j);
    memset(j, 0, sizeof *j);
    const uint8_t *p = d + 2;
    uint32_t *line = NULL;
    bool ok = false, adobe_rgb = false;
    j->end = d + size;
    while (p + 4 <= j->end) {
        if (*p != 0xff) { p++; continue; }
        int m = p[1];
        if (m == 0xff || m == 0 || (m >= 0xd0 && m <= 0xd8) || m == 1) { p += m == 0xff ? 1 : 2; continue; }
        if (m == 0xd9) break;
        int len = (int)rvd_be2(p + 2) - 2;
        const uint8_t *s = p + 4;
        if (len < 0 || len > j->end - s) break;
        p = s + len;
        if (m == 0xee && len >= 12 && !memcmp(s, "Adobe", 5)) adobe_rgb = s[11] == 0;
        if (m == 0xdd && len >= 2) j->restart = (int)rvd_be2(s);
        if (m == 0xdb) while (s < p) {
            int k = *s & 3, wide = *s >> 4;
            if (p - ++s < (wide ? 128 : 64)) break;
            for (int i = 0; i < 64; i++) { j->q[k][rvd_zig[i]] = (uint16_t)(wide ? rvd_be2(s) : *s); s += wide ? 2 : 1; }
        }
        if (m == 0xc4) while (p - s >= 17) {
            int kind = *s >> 4, k = *s & 3, n = 0;
            for (int i = 0; i < 16; i++) n += s[1 + i];
            if (n > 256 || p - s < 17 + n) break;
            rvd_table(kind ? &j->ac[k] : &j->dc[k], s + 1, s + 17, n);
            s += 17 + n;
        }
        if (m >= 0xc0 && m <= 0xcf && m != 0xc4 && m != 0xc8 && m != 0xcc) {
            if (m > 0xc2 || line || len < 6 || s[0] != 8) goto out;
            j->kind = m - 0xc0; j->h = (int)rvd_be2(s + 1); j->w = (int)rvd_be2(s + 3); j->comps = s[5];
            if (!j->w || !j->h || (j->comps != 1 && j->comps != 3) || len < 6 + 3 * j->comps) goto out;
            j->hmax = j->vmax = 1;
            for (int c = 0; c < j->comps; c++) {
                j->c[c].id = s[6 + 3 * c]; j->c[c].h = s[7 + 3 * c] >> 4; j->c[c].v = s[7 + 3 * c] & 15; j->c[c].q = s[8 + 3 * c] & 3;
                if (j->comps == 1) j->c[c].h = j->c[c].v = 1;
                if (j->c[c].h < 1 || j->c[c].h > 4 || j->c[c].v < 1 || j->c[c].v > 4) goto out;
                j->hmax = j->c[c].h > j->hmax ? j->c[c].h : j->hmax; j->vmax = j->c[c].v > j->vmax ? j->c[c].v : j->vmax;
            }
            j->rgb = adobe_rgb || (j->comps == 3 && j->c[0].id == 'R' && j->c[1].id == 'G' && j->c[2].id == 'B');
            j->mw = 8 * j->hmax; j->mh = 8 * j->vmax;
            j->cols = (j->w + j->mw - 1) / j->mw; j->rows = (j->h + j->mh - 1) / j->mh;
            for (int c = 0; c < j->comps; c++) {
                j->c[c].bw = j->cols * j->c[c].h; j->c[c].bh = j->rows * j->c[c].v; j->c[c].stride = j->c[c].bw * 8;
                size_t strip = (size_t)j->c[c].stride * (size_t)(8 * j->c[c].v), co = (size_t)j->c[c].bw * (size_t)j->c[c].bh * 128;
                j->c[c].px = (uint8_t *)rvw_mem(NULL, strip);
                memset(j->c[c].px, 0, strip);
                if (j->kind == 2) { j->c[c].co = (int16_t *)rvw_mem(NULL, co); memset(j->c[c].co, 0, co); }
            }
            line = (uint32_t *)rvw_mem(NULL, (size_t)j->w * 4);
        }
        if (m == 0xda) {
            if (!line || !rvd_scan(j, s, len, line, sink)) goto out;
            ok = true;
            if (j->kind != 2) break;
            p = j->p;
        }
    }
    if (ok && j->kind == 2) for (int my = 0; my < j->rows; my++) {
        for (int c = 0; c < j->comps; c++) for (int v = 0; v < j->c[c].v; v++) for (int x = 0; x < j->c[c].bw; x++)
            rvd_idct(j->c[c].co + ((size_t)(my * j->c[c].v + v) * (size_t)j->c[c].bw + (size_t)x) * 64, j->q[j->c[c].q], j->c[c].px + (size_t)(v * 8) * (size_t)j->c[c].stride + (size_t)x * 8, j->c[c].stride);
        rvd_emit(j, my, line, sink);
    }
out:
    for (int c = 0; c < 3; c++) { free(j->c[c].px); free(j->c[c].co); }
    free(line); free(j);
    return ok;
}

/* 1 PNG, 2 JPEG, 0 something else. */
static int rvd_kind(const uint8_t *d, size_t n, int *w, int *h) {
    if (n > 40 && !memcmp(d, "\x89PNG\r\n\x1a\n", 8)) {
        uint32_t a = rvd_be4(d + 16), b = rvd_be4(d + 20);
        if (!a || !b || a > 100000 || b > 100000) return 0;
        *w = (int)a; *h = (int)b;
        return 1;
    }
    if (n < 4 || d[0] != 0xff || d[1] != 0xd8) return 0;
    for (const uint8_t *p = d + 2, *end = d + n; p + 10 <= end;) {
        if (*p != 0xff) { p++; continue; }
        int m = p[1];
        if (m == 0xff) { p++; continue; }
        if (m == 0 || m == 1 || (m >= 0xd0 && m <= 0xd8)) { p += 2; continue; }
        if (m >= 0xc0 && m <= 0xc2) { *h = (int)rvd_be2(p + 5); *w = (int)rvd_be2(p + 7); return *w && *h && p[4] == 8 && (p[9] == 1 || p[9] == 3) ? 2 : 0; }
        if (m == 0xda || (m > 0xc2 && m < 0xd0 && m != 0xc4)) return 0;
        p += 2 + rvd_be2(p + 2);
    }
    return 0;
}
