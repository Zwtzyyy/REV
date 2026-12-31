/* What a music file says about itself: names, length and cover. Reads MP3 (ID3),
 * FLAC, M4A and WAV straight from memory. Every size in a file may be a lie, so
 * nothing is read without checking that it is there. */
#ifndef REV_TAGS_H
#define REV_TAGS_H
typedef struct {
    char title[512], artist[512], album[512];
    int64_t track;
    double seconds;
    const uint8_t *cover;
    size_t cover_len;
} rvm_tags;

static uint32_t rvm_be(const uint8_t *p, int n) { uint32_t v = 0; while (n--) v = v << 8 | *p++; return v; }
static uint32_t rvm_le(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t rvm_syncsafe(const uint8_t *p) { return (uint32_t)(p[0] & 127) << 21 | (p[1] & 127) << 14 | (p[2] & 127) << 7 | (p[3] & 127); }
static bool rvm_same(const uint8_t *p, const char *s, size_t n) {
    for (size_t i = 0; i < n; i++) if ((p[i] | 32) != (s[i] | 32)) return false;
    return true;
}

/* enc: 0 Latin-1, 1 UTF-16 with a mark, 2 UTF-16 big endian, 3 UTF-8. */
static void rvm_text(char out[512], const uint8_t *p, size_t n, int enc) {
    size_t o = 0;
    bool big = enc == 2;
    if (*out) return;
    if (enc == 1 && n >= 2) { big = p[0] == 0xfe; if (big || p[0] == 0xff) { p += 2; n -= 2; } }
    for (size_t i = 0; i < n && o < 507;) {
        uint32_t c;
        if (enc == 1 || enc == 2) {
            if (i + 1 >= n) break;
            c = big ? p[i] << 8 | p[i + 1] : p[i + 1] << 8 | p[i];
            i += 2;
            if (c >= 0xd800 && c < 0xdc00 && i + 1 < n) {
                uint32_t d = big ? p[i] << 8 | p[i + 1] : p[i + 1] << 8 | p[i];
                if (d >= 0xdc00 && d < 0xe000) { c = 0x10000 + ((c - 0xd800) << 10) + (d - 0xdc00); i += 2; }
            }
            if (c >= 0xd800 && c < 0xe000) c = 0xfffd;
        } else c = p[i++];
        if (!c) break;
        if (enc == 3 || c < 128) out[o++] = (char)(c < 32 ? 32 : c);
        else if (c < 0x800) { out[o++] = (char)(0xc0 | c >> 6); out[o++] = (char)(0x80 | (c & 63)); }
        else if (c < 0x10000) { out[o++] = (char)(0xe0 | c >> 12); out[o++] = (char)(0x80 | (c >> 6 & 63)); out[o++] = (char)(0x80 | (c & 63)); }
        else { out[o++] = (char)(0xf0 | c >> 18); out[o++] = (char)(0x80 | (c >> 12 & 63)); out[o++] = (char)(0x80 | (c >> 6 & 63)); out[o++] = (char)(0x80 | (c & 63)); }
    }
    /* A long text may have been cut inside a letter. */
    while (o && !rev_is_utf8((unsigned char *)out, (int64_t)o)) {
        if (o < 500) { for (size_t i = 0; i < o; i++) if (out[i] & 0x80) out[i] = '?'; break; }
        o--;
    }
    while (o && out[o - 1] == ' ') o--;
    out[o] = 0;
}
static int64_t rvm_number(const uint8_t *p, size_t n) {
    int64_t v = 0;
    size_t i = 0;
    while (i < n && !(p[i] >= '0' && p[i] <= '9')) i++;
    for (; i < n && p[i] >= '0' && p[i] <= '9' && v < 100000; i++) v = v * 10 + p[i] - '0';
    return v;
}

/* The length of an MP3, from its first frame and what that says. */
static double rvm_mp3(const uint8_t *d, size_t n, size_t at) {
    static const uint16_t rates[2][16] = {{0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320}, {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160}};
    static const uint32_t hz[4] = {44100, 48000, 32000, 0};
    for (size_t end = at + 65536; at + 4 <= n && at < end; at++) {
        if (d[at] != 0xff || (d[at + 1] & 0xe6) != 0xe2) continue; /* MPEG layer 3 */
        int version = d[at + 1] >> 3 & 3, low = version != 3;
        uint32_t rate = hz[d[at + 2] >> 2 & 3], kbps = rates[low][d[at + 2] >> 4];
        if (version == 1 || !rate || !kbps) continue;
        if (version == 2) rate /= 2;
        if (version == 0) rate /= 4;
        double per = low ? 576 : 1152;
        size_t size = (size_t)(per / 8 * kbps * 1000 / rate) + (d[at + 2] >> 1 & 1), next = at + size;
        if (next + 2 <= n && (d[next] != 0xff || (d[next + 1] & 0xe6) != 0xe2)) continue;
        bool mono = d[at + 3] >> 6 == 3;
        size_t x = at + 4 + (low ? (mono ? 9 : 17) : (mono ? 17 : 32));
        if (x + 12 <= n && (!memcmp(d + x, "Xing", 4) || !memcmp(d + x, "Info", 4)) && (d[x + 7] & 1)) return rvm_be(d + x + 8, 4) * per / rate;
        if (at + 54 <= n && !memcmp(d + at + 36, "VBRI", 4)) return rvm_be(d + at + 50, 4) * per / rate;
        return (double)(n - at) * 8 / (kbps * 1000.0);
    }
    return 0;
}

/* Gives where the sound starts. */
static size_t rvm_id3(const uint8_t *d, size_t n, rvm_tags *t) {
    if (n < 10 || memcmp(d, "ID3", 3)) return 0;
    int v = d[3], flags = d[5];
    size_t end = 10 + (size_t)rvm_syncsafe(d + 6), at = 10;
    size_t total = end;
    if (end > n) end = n;
    if ((flags & 0x40) && at + 4 <= end) at += v == 4 ? rvm_syncsafe(d + at) : 4 + (size_t)rvm_be(d + at, 4);
    size_t head = v == 2 ? 6 : 10;
    bool front = false;
    while (at < end && end - at > head && d[at]) {
        const uint8_t *f = d + at;
        size_t size = v == 2 ? rvm_be(f + 3, 3) : v == 4 ? rvm_syncsafe(f + 4) : rvm_be(f + 4, 4);
        at += head;
        if (size > end - at) break;
        const uint8_t *p = d + at;
        at += size;
        int how = v == 2 ? 0 : f[9];
        /* Compressed or encrypted parts are left alone. */
        if (v == 3 && (how & 0xc0)) continue;
        if (v == 4) { if (how & 0x0c) continue; if ((how & 1) && size >= 4) { p += 4; size -= 4; } }
        if (size < 2) continue;
        const char *names[2][5] = {{"TIT2", "TPE1", "TALB", "TRCK", "APIC"}, {"TT2", "TP1", "TAL", "TRK", "PIC"}};
        int k = 0, len = v == 2 ? 3 : 4;
        while (k < 5 && memcmp(f, names[v == 2][k], (size_t)len)) k++;
        if (k < 3) rvm_text(k == 0 ? t->title : k == 1 ? t->artist : t->album, p + 1, size - 1, p[0]);
        if (k == 3) t->track = rvm_number(p + 1, size - 1);
        if (k == 4 && !(flags & 0x80) && !(v == 4 && (how & 2)) && !front) {
            size_t i = 1;
            if (v == 2) i = 4; else { while (i < size && p[i]) i++; i++; }
            if (i >= size) continue;
            int kind = p[i++];
            bool wide = p[0] == 1 || p[0] == 2;
            while (i < size && (p[i] || (wide && (i + 1 >= size || p[i + 1])))) i += wide ? 2 : 1;
            i += wide ? 2 : 1;
            if (i < size && (!t->cover || kind == 3)) { t->cover = p + i; t->cover_len = size - i; front = kind == 3; }
        }
    }
    return total;
}

static void rvm_comment(const uint8_t *p, size_t n, rvm_tags *t) {
    if (n < 8) return;
    size_t at = 4 + (size_t)rvm_le(p);
    if (at > n || n - at < 4) return;
    uint32_t count = rvm_le(p + at);
    at += 4;
    while (count-- && n - at >= 4) {
        size_t len = rvm_le(p + at);
        at += 4;
        if (len > n - at) return;
        const uint8_t *c = p + at;
        at += len;
        if (len > 6 && rvm_same(c, "title=", 6)) rvm_text(t->title, c + 6, len - 6, 3);
        if (len > 7 && rvm_same(c, "artist=", 7)) rvm_text(t->artist, c + 7, len - 7, 3);
        if (len > 6 && rvm_same(c, "album=", 6)) rvm_text(t->album, c + 6, len - 6, 3);
        if (len > 12 && rvm_same(c, "tracknumber=", 12)) t->track = rvm_number(c + 12, len - 12);
    }
}
static void rvm_flac(const uint8_t *d, size_t n, size_t at, rvm_tags *t) {
    bool last = false, front = false;
    for (at += 4; !last && at + 4 <= n;) {
        int kind = d[at] & 127;
        last = d[at] >> 7;
        size_t size = rvm_be(d + at + 1, 3);
        at += 4;
        if (size > n - at) return;
        const uint8_t *p = d + at;
        at += size;
        if (kind == 0 && size >= 18) {
            uint32_t rate = rvm_be(p + 10, 3) >> 4;
            uint64_t frames = (uint64_t)(p[13] & 15) << 32 | rvm_be(p + 14, 4);
            if (rate) t->seconds = (double)frames / rate;
        }
        if (kind == 4) rvm_comment(p, size, t);
        if (kind == 6 && size >= 32 && !front) {
            size_t i = 4, len = rvm_be(p + i, 4);
            if (len > size - 8) continue;
            i += 4 + len;
            if (size - i < 4) continue;
            len = rvm_be(p + i, 4);
            if (len > size - i - 4) continue;
            i += 4 + len;
            if (size - i < 20) continue;
            len = rvm_be(p + i + 16, 4);
            i += 20;
            if (len <= size - i && len) { t->cover = p + i; t->cover_len = len; front = rvm_be(p, 4) == 3; }
        }
    }
}

/* Finds a box inside d[0..n) and gives its content. */
static const uint8_t *rvm_box(const uint8_t *d, size_t n, const char *name, size_t *len) {
    for (size_t at = 0; n - at >= 8;) {
        uint64_t size = rvm_be(d + at, 4);
        size_t head = 8;
        if (size == 1 && n - at >= 16) { size = (uint64_t)rvm_be(d + at + 8, 4) << 32 | rvm_be(d + at + 12, 4); head = 16; }
        if (size == 0) size = n - at;
        if (size < head || size > n - at) return NULL;
        if (!memcmp(d + at + 4, name, 4)) { *len = (size_t)size - head; return d + at + head; }
        at += (size_t)size;
        if (at > n) return NULL;
    }
    return NULL;
}
static void rvm_mp4(const uint8_t *d, size_t n, rvm_tags *t) {
    size_t len, x;
    const uint8_t *moov = rvm_box(d, n, "moov", &len), *p;
    if (!moov) return;
    if ((p = rvm_box(moov, len, "mvhd", &x)) && x >= 32) {
        uint32_t scale = rvm_be(p + (p[0] ? 20 : 12), 4);
        double units = p[0] ? rvm_be(p + 24, 4) * 4294967296.0 + rvm_be(p + 28, 4) : rvm_be(p + 16, 4);
        if (scale) t->seconds = units / scale;
    }
    /* There can be more than one `udta`, and Windows writes one with an empty list. */
    const uint8_t *from = moov, *end = moov + len, *list = NULL;
    while (!list && (p = rvm_box(from, (size_t)(end - from), "udta", &x))) {
        from = p + x;
        if ((p = rvm_box(p, x, "meta", &x)) && x >= 4 && (p = rvm_box(p + 4, x - 4, "ilst", &x)) && x) list = p;
    }
    if (!(p = list)) return;
    static const char *names[] = {"\251nam", "\251ART", "\251alb", "trkn", "covr"};
    for (int k = 0; k < 5; k++) {
        size_t m;
        const uint8_t *v = rvm_box(p, x, names[k], &m);
        if (!v || !(v = rvm_box(v, m, "data", &m)) || m <= 8) continue;
        v += 8; m -= 8;
        if (k < 3) rvm_text(k == 0 ? t->title : k == 1 ? t->artist : t->album, v, m, 3);
        else if (k == 3) { if (m >= 4) t->track = rvm_be(v + 2, 2); }
        else { t->cover = v; t->cover_len = m; }
    }
}
static void rvm_wav(const uint8_t *d, size_t n, rvm_tags *t) {
    uint32_t each = 0;
    for (size_t at = 12; at < n && n - at >= 8;) {
        const uint8_t *c = d + at;
        size_t size = rvm_le(c + 4), have = size < n - at - 8 ? size : n - at - 8;
        if (!memcmp(c, "fmt ", 4) && have >= 16) each = rvm_le(c + 16);
        if (!memcmp(c, "data", 4) && each) t->seconds = (double)have / each;
        if (!memcmp(c, "id3 ", 4)) rvm_id3(c + 8, have, t);
        if (!memcmp(c, "LIST", 4) && have >= 4 && !memcmp(c + 8, "INFO", 4))
            for (size_t i = 12; i < have + 8 && have + 8 - i >= 8;) {
                size_t s = rvm_le(c + i + 4);
                if (s > have + 8 - i - 8) break;
                char *to = !memcmp(c + i, "INAM", 4) ? t->title : !memcmp(c + i, "IART", 4) ? t->artist : !memcmp(c + i, "IPRD", 4) ? t->album : NULL;
                if (to) rvm_text(to, c + i + 8, s, 3);
                i += 8 + s + (s & 1);
            }
        if (have < size) break;
        at += 8 + size + (size & 1);
    }
}

/* False if this is not a music file it knows. */
static bool rvm_read(const uint8_t *d, size_t n, rvm_tags *t) {
    memset(t, 0, sizeof *t);
    if (n < 12) return false;
    if (!memcmp(d, "RIFF", 4) && !memcmp(d + 8, "WAVE", 4)) { rvm_wav(d, n, t); return true; }
    if (!memcmp(d + 4, "ftyp", 4)) { rvm_mp4(d, n, t); return true; }
    size_t at = rvm_id3(d, n, t);
    if (at < n && n - at > 4 && !memcmp(d + at, "fLaC", 4)) { rvm_flac(d, n, at, t); return true; }
    if (n > 128 && !memcmp(d + n - 128, "TAG", 3)) {
        const uint8_t *e = d + n - 128;
        rvm_text(t->title, e + 3, 30, 0); rvm_text(t->artist, e + 33, 30, 0); rvm_text(t->album, e + 63, 30, 0);
        if (!t->track && !e[125]) t->track = e[126];
    }
    if (at < n) t->seconds = rvm_mp3(d, n, at);
    return at > 0 || t->seconds > 0;
}
#endif
