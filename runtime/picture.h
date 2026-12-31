/* Pictures, icons and bundled files for `app`. Included by view.h.
 *
 * A picture is decoded once, straight to the size it has on screen, and the
 * original is let go. Opaque ones keep brightness for every pixel but colour
 * only for every four, like JPEG itself: 1.5 bytes a pixel instead of 4. */

static const rvw_file *rvw_bundled(const wchar_t *name) {
    char u[1024];
#ifdef _WIN32
    if (!WideCharToMultiByte(CP_UTF8, 0, name, -1, u, sizeof u, NULL, NULL)) return NULL;
#else
    int len = (int)wcslen(name);
    if (len > 250) return NULL;
    u[rvo_utf8(name, len, u)] = 0;
#endif
    for (char *c = u; *c; c++) if (*c == '\\') *c = '/';
    for (const rvw_file *f = rvw_files; f->name; f++) if (!strcmp(f->name, u)) return f;
    return NULL;
}
typedef struct { const uint8_t *d; size_t n; const void *mapped; size_t whole; } rvw_data;
static rvw_data rvw_open(const wchar_t *src) {
    const rvw_file *f = rvw_bundled(src);
    rvw_data o = {0};
    if (f) return (rvw_data){f->data, (size_t)(f->end - f->data)};
#ifdef _WIN32
    HANDLE h = CreateFileW(src, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    LARGE_INTEGER n;
    if (h == INVALID_HANDLE_VALUE) return o;
    HANDLE m = GetFileSizeEx(h, &n) && n.QuadPart > 0 && n.QuadPart < 1 << 30 ? CreateFileMappingW(h, NULL, PAGE_READONLY, 0, 0, NULL) : NULL;
    if (m) { o.d = MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0); o.n = (size_t)n.QuadPart; o.mapped = o.d; CloseHandle(m); }
    CloseHandle(h);
#else
    int len = (int)wcslen(src);
    char *path = rvw_mem(NULL, (size_t)len * 4 + 1);
    path[rvo_utf8(src, len, path)] = 0;
    o.d = rvo_map(path, &o.n); o.mapped = o.d; o.whole = o.n;
    free(path);
#endif
    /* The picture of a song is its cover. */
    rvm_tags t;
    if (o.d && !rvd_kind(o.d, o.n, &(int){0}, &(int){0}) && rvm_read(o.d, o.n, &t)) { o.d = t.cover; o.n = t.cover_len; }
    return o;
}
static void rvw_shut(rvw_data d) {
#ifdef _WIN32
    if (d.mapped) UnmapViewOfFile(d.mapped);
#else
    if (d.mapped) munmap((void *)d.mapped, d.whole);
#endif
}

#ifndef _WIN32
static bool rvw_other(rvw_data d, int *w, int *h, const rvd_sink *sink) { (void)d; (void)w; (void)h; (void)sink; return false; }
#else
/* Windows reads the formats REV does not. It is only loaded if one turns up. */
static bool rvw_other(rvw_data d, int *w, int *h, const rvd_sink *sink) {
    static const GUID cls = {0xcacaf262, 0x9370, 0x4615, {0xa1, 0x3b, 0x9f, 0x55, 0x39, 0xda, 0x4c, 0x0a}};
    static const GUID iid = {0xec5ec8a9, 0xc395, 0x4314, {0x9c, 0x77, 0x54, 0xd7, 0xa9, 0x35, 0xff, 0x70}};
    static const GUID pbgra = {0x6fddc324, 0x4e03, 0x4bfe, {0xb1, 0x85, 0x3d, 0x77, 0x76, 0x8d, 0xc9, 0x10}};
    static HRESULT(WINAPI *make)(REFCLSID, IUnknown *, DWORD, REFIID, void **);
    if (!make) {
        HMODULE ole = LoadLibraryW(L"ole32.dll");
        HRESULT(WINAPI *start)(void *, DWORD) = ole ? (void *)GetProcAddress(ole, "CoInitializeEx") : NULL;
        make = ole ? (void *)GetProcAddress(ole, "CoCreateInstance") : NULL;
        if (!start || !make) return false;
        start(NULL, 2);
    }
    IWICImagingFactory *wic = NULL;
    IWICStream *s = NULL;
    IWICBitmapDecoder *dec = NULL;
    IWICBitmapFrameDecode *frame = NULL;
    IWICFormatConverter *out = NULL;
    UINT iw = 0, ih = 0;
    bool ok = false;
    if (make(&cls, NULL, CLSCTX_INPROC_SERVER, &iid, (void **)&wic) != S_OK) return false;
    IWICImagingFactory_CreateStream(wic, &s);
    if (s && IWICStream_InitializeFromMemory(s, (BYTE *)d.d, (DWORD)d.n) == S_OK) IWICImagingFactory_CreateDecoderFromStream(wic, (IStream *)s, NULL, WICDecodeMetadataCacheOnDemand, &dec);
    if (dec) IWICBitmapDecoder_GetFrame(dec, 0, &frame);
    if (frame) IWICImagingFactory_CreateFormatConverter(wic, &out);
    if (out && IWICFormatConverter_Initialize(out, (IWICBitmapSource *)frame, &pbgra, WICBitmapDitherTypeNone, NULL, 0, WICBitmapPaletteTypeCustom) == S_OK &&
        IWICFormatConverter_GetSize(out, &iw, &ih) == S_OK && iw && ih && iw <= 100000 && ih <= 100000) {
        ok = true;
        *w = (int)iw; *h = (int)ih;
        uint32_t *px = sink ? rvw_mem(NULL, (size_t)iw * 16 * 4) : NULL;
        for (UINT y = 0; sink && ok && y < ih; y += 16) {
            WICRect r = {0, (INT)y, (INT)iw, (INT)min(16, ih - y)};
            ok = IWICFormatConverter_CopyPixels(out, &r, iw * 4, iw * 64, (BYTE *)px) == S_OK;
            for (int k = 0; ok && k < r.Height; k++) sink->row(sink->to, (int)y + k, px + (size_t)k * iw);
        }
        free(px);
    }
    if (out) IWICFormatConverter_Release(out);
    if (frame) IWICBitmapFrameDecode_Release(frame);
    if (dec) IWICBitmapDecoder_Release(dec);
    if (s) IWICStream_Release(s);
    IWICImagingFactory_Release(wic);
    return ok;
}
#endif
static void rvw_natural(rvw_node *n) {
    if (n->pic_w) return;
    n->pic_w = n->pic_h = -1;
    rvw_data d = rvw_open(n->text);
    int w = 0, h = 0;
    if (d.d && (rvd_kind(d.d, d.n, &w, &h) || rvw_other(d, &w, &h, NULL))) { n->pic_w = w; n->pic_h = h; }
    rvw_shut(d);
}

/* Pixels get pages of their own, zeroed, so they go straight back when done. */
#ifdef _WIN32
static void *rvw_pages(size_t n) { void *p = VirtualAlloc(NULL, n, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE); if (!p) rev_panic_memory(); return p; }
static void rvw_unpage(void *p) { if (p) VirtualFree(p, 0, MEM_RELEASE); }
#else
/* The size goes in front, as munmap wants it back. */
static void *rvw_pages(size_t n) {
    uint8_t *p = mmap(NULL, n + 64, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) rev_panic_memory();
    *(size_t *)p = n + 64;
    return p + 64;
}
static void rvw_unpage(void *p) { if (p) munmap((uint8_t *)p - 64, *(size_t *)((uint8_t *)p - 64)); }
#endif

/* ---- shrinking as it is read ---- */
typedef struct {
    int x, y, cw, ch, w, h;     /* part of the source, and the size to make it */
    uint32_t *sum, *spare, *row;
    uint32_t *way;              /* for each source column: where it goes, and how much of it */
    int at;                     /* the row being summed */
    uint32_t *px;
    uint8_t *lum, *cb, *cr;
    int *tint;
} rvw_shrink;
static void rvw_row_done(rvw_shrink *z, int y, const uint32_t *in) {
    if (y >= z->h) return;
    if (z->px) { memcpy(z->px + (size_t)y * z->w, in, (size_t)z->w * 4); return; }
    int cw = (z->w + 1) / 2;
    uint8_t *lum = z->lum + (size_t)y * z->w;
    if (!(y & 1)) memset(z->tint, 0, (size_t)cw * 4 * sizeof(int));
    for (int x = 0; x < z->w; x++) {
        int r = in[x] >> 16 & 255, g = in[x] >> 8 & 255, b = in[x] & 255, *t = z->tint + x / 2 * 4;
        lum[x] = (uint8_t)((19595 * r + 38470 * g + 7471 * b + 32768) >> 16);
        t[0] += r; t[1] += g; t[2] += b; t[3]++;
    }
    if (!(y & 1) && y < z->h - 1) return;
    for (int x = 0; x < cw; x++) {
        int *t = z->tint + x * 4, k = t[3] ? t[3] : 1, r = t[0], g = t[1], b = t[2];
        z->cb[(size_t)(y / 2) * cw + x] = (uint8_t)min(255, (((-11059 * r - 21709 * g + 32768 * b) / k) + (128 << 16) + 32767) >> 16);
        z->cr[(size_t)(y / 2) * cw + x] = (uint8_t)min(255, (((32768 * r - 27439 * g - 5329 * b) / k) + (128 << 16) + 32767) >> 16);
    }
}
static void rvw_row_in(void *to, int y, const uint32_t *px) {
    rvw_shrink *z = to;
    y -= z->y;
    if (y < 0 || y >= z->ch) return;
    px += z->x;
    if (z->w == z->cw && z->h == z->ch) { rvw_row_done(z, y, px); return; }
    /* Sums hold 8 bits of colour and 8 + 8 of area share. */
    memset(z->row, 0, ((size_t)z->w + 1) * 16);
    for (int x = 0; x < z->cw; x++) {
        uint32_t *o = z->row + (z->way[x] >> 9) * 4, k = z->way[x] & 511, c = px[x];
        for (int i = 0; i < 4; i++, c >>= 8) { o[i] += (c & 255) * k; o[4 + i] += (c & 255) * (256 - k); }
    }
    int first = (int)((int64_t)y * z->h / z->ch);
    float end = (float)((double)(y + 1) * z->h / z->ch);
    uint32_t k = end > first + 1 ? (uint32_t)(256 * (1 - (end - first - 1) * z->ch / z->h) + .5f) : 256;
    float down = (float)z->h / z->ch, across = (float)z->w / z->cw, scale = down * across / 65536;
    for (int i = 0; i < z->w * 4; i++) { z->sum[i] += z->row[i] / 16 * k; z->spare[i] += z->row[i] / 16 * (256 - k); }
    if (end >= first + 1 - 1e-4f || y == z->ch - 1) {
        uint32_t *o = z->row;
        for (int x = 0; x < z->w; x++) {
            uint32_t c = 0;
            for (int i = 0; i < 4; i++) c |= (uint32_t)min(255, (int)(z->sum[x * 4 + i] * 16.f * scale + .5f)) << i * 8;
            o[x] = c;
        }
        rvw_row_done(z, first, o);
        uint32_t *t = z->sum; z->sum = z->spare; z->spare = t;
        memset(z->spare, 0, (size_t)z->w * 16);
    }
}
/* Reads part of a picture at w by h. Opaque ones come back split into
 * brightness and colour unless `plain`. */
static bool rvw_read(rvw_data d, int kind, int iw, int ih, rvw_shrink *z, bool plain, rvp_pic *out) {
    int cw = (z->w + 1) / 2, chh = (z->h + 1) / 2;
    size_t all = (size_t)z->w * z->h, tint = (size_t)cw * chh;
    bool split = kind == 2 && !plain;
    if (split) { z->lum = rvw_pages(all + 2 * tint); memset(z->lum + all, 128, 2 * tint); z->cb = z->lum + all; z->cr = z->cb + tint; z->tint = rvw_mem(NULL, (size_t)cw * 4 * sizeof(int)); }
    else { z->px = rvw_pages(all * 4); }
    uint32_t *work = rvw_mem(NULL, ((size_t)z->w + 2) * 16 * 3 + (size_t)z->cw * 4);
    memset(work, 0, ((size_t)z->w + 2) * 16 * 3);
    z->sum = work; z->spare = work + ((size_t)z->w + 2) * 4; z->row = z->spare + ((size_t)z->w + 2) * 4; z->way = z->row + ((size_t)z->w + 2) * 4;
    for (int x = 0; x < z->cw; x++) {
        int64_t a = (int64_t)x * z->w / z->cw;
        double end = (double)(x + 1) * z->w / z->cw;
        uint32_t k = end > a + 1 ? (uint32_t)(256 * (1 - (end - (double)a - 1) * z->cw / z->w) + .5) : 256;
        z->way[x] = (uint32_t)a << 9 | min(k, 256);
    }
    rvd_sink sink = {rvw_row_in, z};
    bool ok = kind == 1 ? rvd_png_read(d.d, d.n, &sink) : kind == 2 && rvd_jpg_read(d.d, d.n, &sink);
    if (!ok) {
        memset(work, 0, ((size_t)z->w + 2) * 16 * 2);
        int w = 0, h = 0;
        ok = rvw_other(d, &w, &h, NULL) && w == iw && h == ih && rvw_other(d, &w, &h, &sink);
    }
    free(work);
    if (ok && z->px && !plain) {
        bool solid = true;
        for (size_t i = 0; i < all && solid; i++) solid = z->px[i] >> 24 == 255;
        if (solid) {
            uint32_t *px = z->px;
            z->px = NULL;
            z->lum = rvw_pages(all + 2 * tint); z->cb = z->lum + all; z->cr = z->cb + tint; z->tint = rvw_mem(NULL, (size_t)cw * 4 * sizeof(int));
            for (int y = 0; y < z->h; y++) rvw_row_done(z, y, px + (size_t)y * z->w);
            rvw_unpage(px);
        }
    }
    free(z->tint);
    if (!ok) { rvw_unpage(z->px); rvw_unpage(z->lum); return false; }
    *out = (rvp_pic){z->w, z->h, z->px, z->lum, z->cb, z->cr};
    return true;
}

/* ---- pictures as blocks or letters ---- */
struct rvw_art {
    int kind, cols, rows, cw, count, lo, hi, w, h, gh;
    float size;
    bool filled, inked;
    uint32_t ink;
    uint32_t *cell;
    uint8_t *mask;
};
static int rvw_light(uint32_t c) { return (int)(((c >> 16 & 255) * 77 + (c >> 8 & 255) * 151 + (c & 255) * 28) >> 8); }
static int rvw_byte(float v) { return v < 0 ? 0 : v > 255 ? 255 : (int)v; }
/* Coverage of each letter, side by side. */
static uint8_t *rvw_letters(const wchar_t *ramp, int count, int gw, int gh, float ch) {
    size_t row = (size_t)gw * count;
    uint8_t *mask = rvw_mem(NULL, row * gh);
    int font = rvt_base_font(L"Consolas", 700, false, ch);
    const rvf_font *f = rvf.list[font];
    for (int i = 0; i < count; i++) {
        int g = rvf_glyph(f, ramp[i]), at = font;
        if (!g) { at = rvt_try(L"Segoe UI|Segoe UI Symbol|*", ramp[i], 600, false, ch, 0); if (at < 0) at = font; g = rvf_glyph(rvf.list[at], ramp[i]); }
        const rvf_font *q = rvf.list[at];
        float wide = rvf_wide(q, g) / q->upem, k = fminf(ch, gw / fmaxf(wide, .1f) * 1.1f);
        rvp.seg_len = 0;
        rvf_outline(q, g, (rvp_mat){k, 0, 0, k, (gw - wide * k) / 2, ch * .77f}, false);
        float *acc = rvp_grid((size_t)(gw + 2) * gh);
        for (int e = 0; e < rvp.seg_len; e++) rvp_edge(acc, gw, gh, rvp.seg[e].x0, rvp.seg[e].y0, rvp.seg[e].x1, rvp.seg[e].y1);
        for (int y = 0; y < gh; y++) { float sum = 0; for (int x = 0; x < gw; x++) { sum += acc[(size_t)y * (gw + 2) + x]; mask[y * row + (size_t)i * gw + x] = rvp_cov(fabsf(sum)); } }
    }
    rvp.seg_len = 0;
    return mask;
}
/* Part of one row of pixels, worked out from the cells each time it is needed. */
static void rvw_art_row(const rvw_art *a, int y, int x0, int n, uint32_t *out) {
    y = max(0, min(y, a->h - 1));
    int cy = min((int)(y / a->size), a->rows - 1);
    if (a->kind == 1) {
        /* Few colours per channel and an ordered dither, like an old print. */
        static const uint8_t bayer[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
        const float step = 255.f / 7;
        int was = -1;
        uint32_t v = 0;
        for (int i = 0; i < n; i++) {
            int x = max(0, min(x0 + i, a->w - 1)), cx = min((int)(x / a->size), a->cols - 1);
            if (cx != was) {
                uint32_t c = a->cell[cy * a->cols + cx], al = c >> 24;
                float t = (bayer[cy % 4 * 4 + cx % 4] + .5f) / 16 * .7f - .35f;
                v = al << 24; was = cx;
                for (int k = 0; k < 24; k += 8) v |= (uint32_t)min((int)al, rvw_byte(floorf((c >> k & 255) / step + t + .5f) * step)) << k;
            }
            out[i] = v;
        }
        return;
    }
    /* Letters picked by brightness, over a soft, dark version of the picture. */
    float v = fminf(fmaxf((y + .5f) / a->size - .5f, 0), a->rows - 1.f);
    int y0 = (int)v, y1 = min(y0 + 1, a->rows - 1), fy = (int)((v - y0) * 256), gy = min(y - (int)(cy * a->size), a->gh - 1), was = -1, p[3] = {0};
    const uint32_t *r0 = a->cell + (size_t)y0 * a->cols, *r1 = a->cell + (size_t)y1 * a->cols, *in = a->cell + (size_t)cy * a->cols;
    const uint8_t *mask = a->mask + (size_t)gy * a->cw * a->count, *letter = mask;
    for (int i = 0; i < n; i++) {
        int x = max(0, min(x0 + i, a->w - 1)), cx = x / a->cw;
        uint32_t o = 0;
        if (cx != was) {
            uint32_t c = in[cx];
            was = cx;
            letter = mask + (int)((float)(rvw_light(c) - a->lo) / max(1, a->hi - a->lo) * (a->count - 1) + .5f) * a->cw;
            for (int k = 0; k < 3; k++) p[k] = a->inked ? (int)(a->ink >> k * 8 & 255) : rvw_byte((c >> k * 8 & 255) * 1.15f + 14);
        }
        if (!a->filled) {
            int u = max(0, min(((2 * x + 1) * 128) / a->cw - 128, (a->cols - 1) * 256)), c0 = u >> 8, c1 = min(c0 + 1, a->cols - 1), fx = u & 255;
            for (int k = 0; k < 32; k += 8) {
                uint32_t q = ((r0[c0] >> k & 255) * (256 - fx) + (r0[c1] >> k & 255) * fx) * (256 - fy) + ((r1[c0] >> k & 255) * (256 - fx) + (r1[c1] >> k & 255) * fx) * fy;
                o |= (k == 24 ? q >> 16 : q >> 18) << k;
            }
        }
        uint32_t m = letter[x - cx * a->cw], w = 0;
        if (m) {
            for (int k = 0; k < 3; k++) w |= ((o >> k * 8 & 255) * (255 - m) + (uint32_t)p[k] * m) / 255 << k * 8;
            o = w | ((o >> 24) * (255 - m) + 255 * m) / 255 << 24;
        }
        out[i] = o;
    }
}
static void rvw_art_ink(const rvp_ink *k, int y, int x, int n, uint32_t *out) {
    const rvw_art *a = k->of;
    if (k->ux == 1 && k->uy == 0 && k->vx == 0) { rvw_art_row(a, (int)floorf((y + .5f) * k->vy + k->v0), (int)floorf(x + .5f + k->u0), n, out); return; }
    for (int i = 0; i < n; i++) {
        float px = x + i + .5f, py = y + .5f;
        rvw_art_row(a, (int)floorf(px * k->vx + py * k->vy + k->v0), (int)floorf(px * k->ux + py * k->uy + k->u0), 1, out + i);
    }
}
static void rvw_picture_free(rvw_node *n) {
    rvw_unpage(n->pic.px); rvw_unpage(n->pic.y);
    if (n->art) { rvw_unpage(n->art->cell); free(n->art->mask); free(n->art); }
    n->pic = (rvp_pic){0}; n->art = NULL; n->shown = false;
}
static void rvw_picture(rvw_node *n, int w, int h) {
    int fit = (int)n->num[P_FIT], art = (int)n->num[P_ART], iw = 0, ih = 0;
    bool filled = n->base.set & V_BIT(L_FILL), inked = n->base.set & V_BIT(L_COLOR);
    float size = fmaxf(2, (HAS(n, P_CELL) ? n->num[P_CELL] : 10) * V.dpi);
    const wchar_t *ramp = (n->word_set & 2) && *n->word[1] ? n->word[1] : L" .,:;-=+*xoahkXO#%@";
    uint64_t key = rvw_mix(rvw_mix((uint64_t)w << 32 | (uint32_t)h, (uint64_t)(fit * 16 + art * 4 + filled * 2 + inked)), art ? (uint64_t)(size * 64) : 0);
    if (art == 2) {
        for (const wchar_t *c = ramp; *c; c++) key = rvw_mix(key, *c);
        if (inked) for (int i = 0; i < 3; i++) key = rvw_mix(key, (uint64_t)(n->base.v[L_COLOR + i] * 255));
    }
    if (n->pic_key == key) return;
    n->pic_key = key;
    rvw_picture_free(n);
    if (w < 1 || h < 1 || (int64_t)w * h > 1 << 26) return;
    rvw_data d = rvw_open(n->text);
    int kind = d.d ? rvd_kind(d.d, d.n, &iw, &ih) : 0;
    bool ok = kind || (d.d && rvw_other(d, &iw, &ih, NULL));
    rvw_shrink z = {0, 0, iw, ih};
    if (ok && fit == 0) {
        float k = fminf((float)iw / w, (float)ih / h);
        z.cw = max(1, min(iw, (int)(w * k + .5f))); z.ch = max(1, min(ih, (int)(h * k + .5f)));
        z.x = (iw - z.cw) / 2; z.y = (ih - z.ch) / 2;
    }
    if (ok && fit == 1) {
        float k = fminf((float)w / iw, (float)h / ih);
        w = max(1, min(w, (int)(iw * k + .5f))); h = max(1, min(h, (int)(ih * k + .5f)));
    }
    n->pic_pw = w; n->pic_ph = h;
    if (ok && !art) {
        /* Never more than the file has. Drawing makes up the difference. */
        z.w = min(w, z.cw); z.h = min(h, z.ch);
        ok = rvw_read(d, kind, iw, ih, &z, false, &n->pic);
    } else if (ok) {
        rvw_art *a = rvw_mem(NULL, sizeof *a);
        memset(a, 0, sizeof *a);
        a->kind = art; a->size = size; a->w = w; a->h = h; a->filled = filled; a->inked = inked;
        a->cw = art == 2 ? max(1, (int)(size * .6f + .5f)) : 1; a->gh = (int)ceilf(size);
        a->cols = art == 2 ? (w + a->cw - 1) / a->cw : (int)ceilf(w / size); a->rows = (int)ceilf(h / size);
        z.w = min(a->cols, z.cw); z.h = min(a->rows, z.ch);
        a->cols = z.w; a->rows = z.h;
        /* A tiny picture has fewer pixels than there are cells: stretch the cells. */
        if (art == 2) a->cw = max(a->cw, (w + a->cols - 1) / a->cols);
        rvp_pic in = {0};
        ok = rvw_read(d, kind, iw, ih, &z, true, &in);
        a->cell = in.px; a->lo = 255;
        for (int i = 0; ok && i < a->cols * a->rows; i++) { int l = rvw_light(a->cell[i]); a->lo = min(a->lo, l); a->hi = max(a->hi, l); }
        if (ok && a->rows * a->size < h) a->size = (float)h / a->rows;
        if (ok && art == 2) {
            a->count = (int)wcslen(ramp); a->gh = (int)ceilf(a->size);
            a->mask = rvw_letters(ramp, a->count, a->cw, a->gh, size);
            a->ink = rvp_color(n->base.v + L_COLOR, 1);
        }
        if (ok) n->art = a; else free(a);
    }
    rvw_shut(d);
    n->shown = ok;
    if (!ok && *n->text) { rev_str u = rvw_utf8(n->text); fprintf(stderr, "cannot open the picture %.*s\n", (int)rev_str_len(u), rev_str_ptr(&u)); rev_drop_str(&u); }
}
static void rvw_draw_picture(rvw_node *n, float w, float h, float r, float alpha) {
    if (w <= 0 || h <= 0 || !n->shown) return;
    /* While the box is changing size, what is there gets stretched. */
    float kx = w / n->pic_pw, ky = h / n->pic_ph, x = 0, y = 0;
    if ((int)n->num[P_FIT] == 0) kx = ky = fmaxf(kx, ky);
    if ((int)n->num[P_FIT] == 1) {
        kx = ky = fminf(kx, ky);
        x = (w - n->pic_pw * kx) / 2; y = (h - n->pic_ph * ky) / 2;
    }
    float pw = n->art ? n->pic_pw : n->pic.w, ph = n->art ? n->pic_ph : n->pic.h;
    float sx = n->pic_pw * kx / pw, sy = n->pic_ph * ky / ph;
    rvp_mat in, place = rvp_times((rvp_mat){sx, 0, 0, sy, (w - n->pic_pw * kx) / 2, (h - n->pic_ph * ky) / 2}, n->world);
    if (!rvp_invert(place, &in)) return;
    if (fabsf(in._11 - 1) < 1e-3f && fabsf(in._22 - 1) < 1e-3f) { in._11 = in._22 = 1; in._31 = roundf(in._31); in._32 = roundf(in._32); }
    rvp_ink k = {n->art ? 3 : 2};
    k.pic = &n->pic; k.row = rvw_art_ink; k.of = n->art;
    k.ux = in._11; k.uy = in._21; k.u0 = in._31; k.vx = in._12; k.vy = in._22; k.v0 = in._32;
    k.alpha = (uint32_t)(rvp_unit(alpha) * 255 + .5f);
    rvp_box(n->world, x, y, w - 2 * x, h - 2 * y, r, 0, 0, &k);
}

/* ---- icons: the path language of SVG ---- */
static bool rvw_path_num(const wchar_t **s, float *out, bool flag) {
    const wchar_t *p = *s;
    while (*p == ' ' || *p == ',' || *p == '\n' || *p == '\t' || *p == '\r') p++;
    if (flag) {
        if (*p != '0' && *p != '1') return false;
        *out = (float)(*p - '0'); *s = p + 1;
        return true;
    }
    if (!wcschr(L"+-.0123456789", *p) || !*p) return false;
    wchar_t *end;
    double v = wcstod(p, &end);
    if (end == p || !(fabs(v) < 1e6)) return false;
    *out = (float)v; *s = end;
    return true;
}
/* Follows a path, drawing as it reads. False if it is not one. */
static bool rvw_path(const wchar_t *s, rvp_pen *p) {
    float x = 0, y = 0, sx = 0, sy = 0, cx = 0, cy = 0, a[7];
    wchar_t cmd = 0, last = 0;
    bool open = false;
    while (true) {
        while (*s == ' ' || *s == ',' || *s == '\n' || *s == '\t' || *s == '\r') s++;
        if (!*s) break;
        bool fresh = iswalpha(*s);
        if (fresh) cmd = *s++;
        bool rel = cmd >= 'a';
        wchar_t c = rel ? cmd - 32 : cmd;
        int need = c == 'M' || c == 'L' || c == 'T' ? 2 : c == 'H' || c == 'V' ? 1 : c == 'C' ? 6 : c == 'S' || c == 'Q' ? 4 : c == 'A' ? 7 : c == 'Z' ? 0 : -1;
        if (need < 0 || (!need && !fresh) || (!last && c != 'M')) return false;
        for (int i = 0; i < need; i++) if (!rvw_path_num(&s, &a[i], c == 'A' && (i == 3 || i == 4))) return false;
        if (c == 'Z') {
            if (open) rvp_close(p);
            open = false; x = sx; y = sy; last = c;
            continue;
        }
        if (rel && c != 'A' && c != 'H' && c != 'V') for (int i = 0; i < need; i += 2) { a[i] += x; a[i + 1] += y; }
        if (c == 'M') {
            open = false;
            x = sx = a[0]; y = sy = a[1];
            cmd = rel ? 'l' : 'L'; last = c;
            continue;
        }
        if (!open) { rvp_move_to(p, x, y); open = true; }
        float tx = x, ty = y;
        if (c == 'H') tx = a[0] + (rel ? x : 0);
        if (c == 'V') ty = a[0] + (rel ? y : 0);
        if (c == 'L') { tx = a[0]; ty = a[1]; }
        if (c == 'H' || c == 'V' || c == 'L') rvp_line_to(p, tx, ty);
        if (c == 'C' || c == 'S') {
            bool smooth = last == 'C' || last == 'S';
            float *b = c == 'C' ? a + 2 : a, ax = c == 'C' ? a[0] : smooth ? 2 * x - cx : x, ay = c == 'C' ? a[1] : smooth ? 2 * y - cy : y;
            rvp_cubic_to(p, ax, ay, b[0], b[1], b[2], b[3]);
            cx = b[0]; cy = b[1]; tx = b[2]; ty = b[3];
        }
        if (c == 'Q' || c == 'T') {
            bool smooth = last == 'Q' || last == 'T';
            float *b = c == 'Q' ? a + 2 : a, ax = c == 'Q' ? a[0] : smooth ? 2 * x - cx : x, ay = c == 'Q' ? a[1] : smooth ? 2 * y - cy : y;
            rvp_quad_to(p, ax, ay, b[0], b[1]);
            cx = ax; cy = ay; tx = b[0]; ty = b[1];
        }
        if (c == 'A') {
            tx = a[5] + (rel ? x : 0); ty = a[6] + (rel ? y : 0);
            rvp_arc_to(p, x, y, fabsf(a[0]), fabsf(a[1]), a[2], a[3] > 0, a[4] > 0, tx, ty);
        }
        x = tx; y = ty; last = c;
    }
    if (p->fill) rvp_close(p);
    return true;
}
static void rvw_draw_icon(rvw_node *n, float w, float h, const rvp_ink *ink) {
    float size = n->num[P_SIZE], k = size / (HAS(n, P_COLS) && n->num[P_COLS] > 0 ? n->num[P_COLS] : 24);
    float stroke = HAS(n, P_STROKE) ? n->num[P_STROKE] : 1.5f;
    rvp_pen p = {rvp_times((rvp_mat){k, 0, 0, k, (w - size) / 2, (h - size) / 2}, n->world)};
    p.fill = stroke <= 0;
    rvp.seg_len = 0;
    if (!rvw_path(n->text, &p) && !n->pic_key) {
        n->pic_key = 1;
        rev_str u = rvw_utf8(n->text); fprintf(stderr, "not an SVG path: %.*s\n", (int)rev_str_len(u), rev_str_ptr(&u)); rev_drop_str(&u);
    }
    rvp_paths(stroke * sqrtf(fabsf(p.m._11 * p.m._22 - p.m._12 * p.m._21)), ink);
}
