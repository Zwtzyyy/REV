/* Emoji fonts that hold a PNG for every character (CBDT), as most of Linux has. */
typedef struct { const rvf_font *f; int g, w, h; uint32_t *px, last; } rvj_kept;
static struct { rvj_kept kept[64]; uint32_t now; } rvj;
typedef struct { uint32_t *px; int w; } rvj_out;
static void rvj_row(void *to, int y, const uint32_t *px) { rvj_out *o = to; memcpy(o->px + (size_t)y * o->w, px, (size_t)o->w * 4); }
/* Where the PNG of a glyph is, and how it sits on the line. */
static bool rvj_find(const rvf_font *f, int g, uint32_t *at, uint32_t *len, int *left, int *top, int *ppem) {
    uint32_t t = f->cblc, sizes = rvf_4(f, t + 4), best = 0;
    *ppem = 0;
    for (uint32_t i = 0; i < sizes && i < 32; i++) {
        uint32_t s = t + 8 + 48 * i;
        if (g >= (int)rvf_2(f, s + 40) && g <= (int)rvf_2(f, s + 42) && (int)rvf_1(f, s + 45) > *ppem) { best = s; *ppem = (int)rvf_1(f, s + 45); }
    }
    if (!best) return false;
    uint32_t list = t + rvf_4(f, best), n = rvf_4(f, best + 8);
    for (uint32_t i = 0; i < n && i < 65536; i++) {
        uint32_t e = list + 8 * i, first = rvf_2(f, e), sub = list + rvf_4(f, e + 4), k = (uint32_t)g - first, metrics = 0, a;
        if ((uint32_t)g < first || (uint32_t)g > rvf_2(f, e + 2)) continue;
        unsigned kind = rvf_2(f, sub), form = rvf_2(f, sub + 2);
        if (kind == 1) a = rvf_4(f, sub + 8 + 4 * k);
        else if (kind == 3) a = rvf_2(f, sub + 8 + 2 * k);
        else if (kind == 2) { a = rvf_4(f, sub + 8) * k; metrics = sub + 12; }
        else if (kind == 4 || kind == 5) {
            uint32_t from = kind == 4 ? sub + 8 : sub + 20, count = rvf_4(f, from), step = kind == 4 ? 4 : 2, j = 0;
            while (j < count && j < 65536 && (int)rvf_2(f, from + 4 + step * j) != g) j++;
            if (j >= count || j == 65536) return false;
            if (kind == 4) a = rvf_2(f, from + 6 + 4 * j); else { a = rvf_4(f, sub + 8) * j; metrics = sub + 12; }
        } else return false;
        a += f->cbdt + rvf_4(f, sub + 4);
        if (form == 17 || form == 18) { metrics = a; a += form == 17 ? 5 : 8; }
        else if (form != 19) return false;
        *left = (int8_t)rvf_1(f, metrics + 2); *top = (int8_t)rvf_1(f, metrics + 3);
        *len = rvf_4(f, a); *at = a + 4;
        return *at < f->b.n && *len <= f->b.n - *at;
    }
    return false;
}
static void rvt_picture(const rvf_font *f, int g, float size, rvp_mat m, float x, float y, uint32_t color) {
    uint32_t at, len;
    int left, top, ppem, iw = 0, ih = 0;
    if (!rvj_find(f, g, &at, &len, &left, &top, &ppem)) return;
    float zoom = sqrtf(fabsf(m._11 * m._22 - m._12 * m._21)) * size / ppem;
    if (rvd_kind(f->b.d + at, len, &iw, &ih) != 1 || iw > 1024 || ih > 1024) return;
    int w = max(1, (int)(iw * zoom + .5f)), h = max(1, (int)(ih * zoom + .5f));
    if (w > 2048 || h > 2048) return;
    rvj_kept *k = NULL, *old = rvj.kept;
    for (int i = 0; i < 64 && !k; i++) {
        rvj_kept *o = &rvj.kept[i];
        if (o->f == f && o->g == g && o->w == w && o->h == h) k = o;
        if (o->last < old->last) old = o;
    }
    if (!k) {
        k = old;
        free(k->px);
        rvj_out all = {rvw_mem(NULL, (size_t)iw * ih * 4), iw};
        memset(all.px, 0, (size_t)iw * ih * 4);
        rvd_png_read(f->b.d + at, len, &(rvd_sink){rvj_row, &all});
        *k = (rvj_kept){f, g, w, h, rvw_mem(NULL, (size_t)w * h * 4)};
        /* Each new pixel is the average of what it covers. */
        for (int py = 0; py < h; py++) for (int px = 0; px < w; px++) {
            float x0 = (float)px * iw / w, x1 = (float)(px + 1) * iw / w, y0 = (float)py * ih / h, y1 = (float)(py + 1) * ih / h, sum[4] = {0}, area = 0;
            for (int sy = (int)y0; sy < ih && sy < y1; sy++) for (int sx = (int)x0; sx < iw && sx < x1; sx++) {
                float part = (fminf(x1, sx + 1.f) - fmaxf(x0, (float)sx)) * (fminf(y1, sy + 1.f) - fmaxf(y0, (float)sy));
                uint32_t c = all.px[(size_t)sy * iw + sx];
                for (int i = 0; i < 4; i++) sum[i] += part * (c >> 8 * i & 255);
                area += part;
            }
            uint32_t c = 0;
            for (int i = 0; i < 4; i++) c |= (uint32_t)(sum[i] / area + .5f) << 8 * i;
            k->px[(size_t)py * w + px] = c;
        }
        free(all.px);
    }
    k->last = ++rvj.now;
    int ox = (int)roundf(x * m._11 + y * m._21 + m._31 + left * zoom), oy = (int)roundf(x * m._12 + y * m._22 + m._32 - top * zoom);
    for (int py = max(rvp.clip.t, oy); py < min(rvp.clip.b, oy + h); py++) {
        uint32_t *o = rvp.px + (size_t)(py - rvp.top) * rvp.stride;
        for (int px = max(rvp.clip.l, ox); px < min(rvp.clip.r, ox + w); px++) {
            uint32_t c = rvp_scale(k->px[(size_t)(py - oy) * w + px - ox], color >> 24);
            o[px] = c + rvp_scale(o[px], 255 - (c >> 24));
        }
    }
}
static void rvj_end(void) {
    for (int i = 0; i < 64; i++) free(rvj.kept[i].px);
    memset(&rvj, 0, sizeof rvj);
}
