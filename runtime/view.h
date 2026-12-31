/* Runtime of `app` and `view`. See src/ui.rs for the calls it receives and
 * docs/UI.md for the language side.
 *
 * The program describes its window from scratch each time its body runs. This
 * file keeps one node per element between runs, which is what lets it animate
 * from the old look to the new one while the program itself is asleep.
 * All drawing is REV's own (paint.h, font.h, shape.h, decode.h): Windows only
 * supplies the window, the font files and the typing box. Elsewhere those come
 * from unix.h, x11.h and typing.h. */
#ifdef _WIN32
#include <wincodec.h>
#include <windowsx.h>
#else
/* REV_UNIX */
#endif

enum { IS_APP, IS_COLUMN, IS_ROW, IS_STACK, IS_GRID, IS_SCROLL, IS_TEXT, IS_BUTTON, IS_FIELD, IS_CANVAS, IS_GAP, IS_IMAGE, IS_ICON, IS_SLIDER };
enum { EV_NONE, EV_CLICK, EV_CHANGE, EV_SUBMIT, EV_KEY, EV_TICK, EV_DRAG, EV_DROP, EV_RIGHT, EV_DOUBLE };
enum { ST_NONE, ST_HOVER, ST_PRESS, ST_FOCUS, ST_ENTER, ST_LOOP, ST_LEAVE, ST_COUNT };
enum { P_W, P_H, P_GROW, P_GAP, P_PX, P_PY, P_MAXW, P_COLS, P_LINES, P_SIZE, P_WEIGHT, P_ALIGN, P_JUSTIFY,
       P_ANIM, P_DELAY, P_EASE, P_OFF, P_LIVE, P_TIME, P_BACK, P_PAD, P_FLOAT, P_DRAG,
       P_SPACING, P_LEADING, P_ITALIC, P_UNDER, P_ANGLE, P_FIT, P_ART, P_CELL, P_STROKE, P_COUNT };
/* Slots that mean something else on a slider or an image. */
enum { P_TRACK = P_STROKE, P_KNOB = P_COLS, P_FADE = P_STROKE };
/* What can move. Colours take four slots. The last four are the layout box. */
enum { L_OPACITY, L_X, L_Y, L_SCALE, L_ROTATE, L_RADIUS, L_BORDER, L_SHADOW, L_FILL,
       L_TO = 12, L_COLOR = 16, L_EDGE = 20, L_DARK = 24, L_LOOK = 28, L_BX = 28, L_BY, L_BW, L_BH, L_ALL };
#define V_BIT(i) (1u << (i))

typedef struct { float v[L_LOOK]; uint32_t set; } rvw_look;
typedef struct { int kind; float p[7]; uint32_t color; } rvw_shape;
typedef struct { float l, t, r, b; } rvw_area;
typedef struct { const char *name; const unsigned char *data, *end; } rvw_file;
/* REV_BUNDLES */
/* REV_PAINT */
typedef struct rvw_art rvw_art;
typedef struct rvw_node {
    uint64_t id;
    int kind, dups;
    uint32_t run, set, want, laid;
    struct rvw_node *chain, *all, *up, *kid, *last, *next, *ghosts;
    int gone; /* 1 while it leaves, 2 when it can be freed */
    float num[P_COUNT];
    rvw_look base, seen, *style[ST_COUNT];
    float cur[L_ALL], from[L_ALL], goal[L_ALL], aim[L_ALL], show[L_ALL];
    double start;
    float dur, loop_time;
    int ease, loop_ease;
    rvw_area area, drawn;
    int index;
    float past[P_COUNT];
    bool changed, born, moving, hot, loop_back, edited, was_off;
    wchar_t *text, *value;
    rvt_text *type;
    float type_size, type_weight, type_lines;
    float in_w, out_w, out_h;
    double at, lo, hi, step; /* slider */
    float scroll, scroll_goal, inner;
    /* `rows`: how many, how far apart, where they start, which exist and which one is being made. */
    float row_h, row_each, row_y;
    int64_t row_count, row_from, row_to, row_now;
    uint32_t row_run;
    bool looped; /* a loop moved it last time */
    rvp_mat world;
    rvw_shape *shapes;
    int shape_len, shape_cap;
    wchar_t *word[3]; /* font, letters for ASCII art, label */
    int check; /* 1 when it can be checked, 2 when it is */
    int word_set;
    uint64_t type_key, pic_key;
    rvp_pic pic;
    rvw_art *art;
    bool shown;
    int pic_w, pic_h, pic_pw, pic_ph;
#ifdef REV_INSPECT
    wchar_t *name;
#endif
} rvw_node;
typedef struct { int kind; uint64_t id; char key[32]; float x, y, dx, dy; } rvw_event;
typedef struct { uint64_t id; double due, every; uint32_t run; } rvw_ticker;

static struct {
#ifdef _WIN32
    HWND win, edit;
    WNDPROC edit_proc;
    HFONT edit_font;
    HBRUSH edit_brush;
    HDC dc;
    HBITMAP bitmap;
    HGDIOBJ blank;
    HANDLE timer;
    HRESULT(WINAPI *flush)(void);
#else
    unsigned long win;
    bool edit; /* typing in `focus` */
    int win_w, win_h;
#endif
    uint32_t *bits;
    int pw, ph;
    float dpi;
    rvw_node *bucket[1024], *all, *root, *top, *active, *focus, *bar;
    float bar_at;
    bool open, closed, started, shown, dirty, again, live, paint, instant, by_key, calm, inside, sync;
    uint32_t run, lay;
    rvw_area gone;
    bool whole;
    int style;
    rvw_event q[64], ev;
    int q_head, q_tail;
    rvw_ticker ticks[64];
    int tick_len;
    float mx, my, from_x, from_y;
    bool moved, edit_tall, edit_fonts;
    uint64_t last_click;
    double last_time;
    double begin, next_frame;
    bool frameless, maxed, away, sizing;
    rvw_node **floats;
    int float_len, float_cap, strip; /* rows the drawing buffer has */
} V;

#ifdef REV_INSPECT
static double rvw_fake;
static double rvw_now(void) { return rvw_fake; }
#elif !defined _WIN32
static double rvw_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1000.0 + (double)t.tv_nsec / 1e6;
}
#else
static double rvw_now(void) {
    static LARGE_INTEGER f;
    LARGE_INTEGER t;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart * 1000.0 / (double)f.QuadPart;
}
#endif

static void *rvw_mem(void *old, size_t n) {
    void *p = realloc(old, n);
    if (!p) rev_panic_memory();
    return p;
}
#ifndef _WIN32
static wchar_t *rvw_wide(rev_str s) {
    int n = (int)rev_str_len(s), w = rvo_wide(rev_str_ptr(&s), n, NULL);
    wchar_t *out = rvw_mem(NULL, (size_t)(w + 1) * sizeof(wchar_t));
    out[rvo_wide(rev_str_ptr(&s), n, out)] = 0;
    return out;
}
static rev_str rvw_utf8(const wchar_t *w) {
    int len = (int)wcslen(w), n = rvo_utf8(w, len, NULL);
    if (!n) return (rev_str){0};
    char *u = rvw_mem(NULL, (size_t)n);
    rvo_utf8(w, len, u);
    rev_str s = rev_copy(u, n);
    free(u);
    return s;
}
#else
static wchar_t *rvw_wide(rev_str s) {
    int n = (int)rev_str_len(s);
    int w = n ? MultiByteToWideChar(CP_UTF8, 0, rev_str_ptr(&s), n, NULL, 0) : 0;
    wchar_t *out = rvw_mem(NULL, (size_t)(w + 1) * sizeof(wchar_t));
    if (w) MultiByteToWideChar(CP_UTF8, 0, rev_str_ptr(&s), n, out, w);
    out[w] = 0;
    return out;
}
static rev_str rvw_utf8(const wchar_t *w) {
    int len = (int)wcslen(w);
    if (!len) return (rev_str){0};
    int n = WideCharToMultiByte(CP_UTF8, 0, w, len, NULL, 0, NULL, NULL);
    char *u = rvw_mem(NULL, (size_t)n);
    WideCharToMultiByte(CP_UTF8, 0, w, len, u, n, NULL, NULL);
    rev_str s = rev_copy(u, n);
    free(u);
    return s;
}
#endif
static void rvw_rgb(float *out, uint32_t c) {
    out[0] = ((c >> 16) & 255) / 255.f;
    out[1] = ((c >> 8) & 255) / 255.f;
    out[2] = (c & 255) / 255.f;
    out[3] = c > 0xffffff ? (c >> 24) / 255.f : 1.f;
}
static void rvw_push(int kind, uint64_t id, const char *key) {
    int next = (V.q_tail + 1) & 63;
    if (next == V.q_head) return;
    rvw_event *e = &V.q[V.q_tail];
    e->kind = kind; e->id = id;
    e->x = V.mx; e->y = V.my; e->dx = e->dy = 0;
    snprintf(e->key, sizeof e->key, "%s", key ? key : "");
    V.q_tail = next;
}
#define HAS(n, p) ((n)->set & V_BIT(p))

/* ---- what needs redrawing, in pixels ---- */
static void rvw_join(rvw_area *a, rvw_area b) {
    if (b.r <= b.l || b.b <= b.t) return;
    if (a->r <= a->l || a->b <= a->t) { *a = b; return; }
    a->l = fminf(a->l, b.l); a->t = fminf(a->t, b.t); a->r = fmaxf(a->r, b.r); a->b = fmaxf(a->b, b.b);
}
static rvw_area rvw_meet(rvw_area a, rvw_area b) {
    return (rvw_area){fmaxf(a.l, b.l), fmaxf(a.t, b.t), fminf(a.r, b.r), fminf(a.b, b.b)};
}

/* ---- nodes ---- */
static uint64_t rvw_mix(uint64_t h, uint64_t v) {
    h ^= v + 0x9e3779b97f4a7c15u + (h << 6) + (h >> 2);
    h ^= h >> 30; h *= 0xbf58476d1ce4e5b9u; h ^= h >> 27;
    return h;
}
static rvw_node *rvw_find(uint64_t id) {
    rvw_node *n = V.bucket[id & 1023];
    while (n && n->id != id) n = n->chain;
    return n;
}
static void rvw_picture_free(rvw_node *n);
static void rvw_edit_hide(void) {
#ifdef _WIN32
    if (V.edit) ShowWindow(V.edit, SW_HIDE);
#else
    V.edit = false;
#endif
}
static void rvw_free(rvw_node *n) {
    rvw_join(&V.gone, n->drawn);
    if (V.bar == n) V.bar = NULL;
    if (V.active == n) V.active = NULL;
    if (V.focus == n) { V.focus = NULL; rvw_edit_hide(); }
    rvt_free(n->type);
    rvw_picture_free(n);
    int left = 0;
    for (int i = 0; i < V.float_len; i++) if (V.floats[i] != n) V.floats[left++] = V.floats[i];
    V.float_len = left;
    free(n->word[0]); free(n->word[1]); free(n->word[2]);
#ifdef REV_INSPECT
    free(n->name);
#endif
    for (int i = 0; i < ST_COUNT; i++) free(n->style[i]);
    free(n->text); free(n->value); free(n->shapes); free(n);
}
/* A ghost is an element the program no longer shows but that is still leaving.
 * Its parent keeps it in a list of its own, outside of layout. */
static void rvw_mark(rvw_node *n, int gone) {
    n->run = V.run;
    if (gone > n->gone) {
        n->gone = gone;
        n->hot = false;
        if (V.active == n) V.active = NULL;
        if (V.focus == n) { V.focus = NULL; rvw_edit_hide(); }
    }
    for (rvw_node *k = n->kid; k; k = k->next) rvw_mark(k, gone);
    for (rvw_node *k = n->ghosts; k; k = k->next) rvw_mark(k, gone);
}
static void rvw_hold(rvw_node *n) {
    for (rvw_node *k = n->kid; k; k = k->next) rvw_hold(k);
    for (rvw_node *k = n->ghosts; k; k = k->next) rvw_mark(k, 1);
}
static void rvw_haunt(rvw_node *up, rvw_node *n) {
    /* The newest goes first, so it is drawn below those that are fading already. */
    n->next = up->ghosts; up->ghosts = n;
    n->changed = true;
}
static bool rvw_reap(void) {
    bool any = false;
    for (rvw_node *n = V.all; n; n = n->all) if (n->gone == 1 && !n->up->gone && !n->moving) {
        rvw_node **p = &n->up->ghosts;
        while (*p != n) p = &(*p)->next;
        *p = n->next;
        rvw_mark(n, 2);
        any = true;
    }
    if (any) for (rvw_node **p = &V.all; *p;) {
        rvw_node *n = *p;
        if (n->gone < 2) p = &n->all;
        else { *p = n->all; rvw_free(n); }
    }
    return any;
}
/* Leaves the old picture behind as a ghost on top of the new one. */
static void rvw_fade(rvw_node *n) {
    if (V.calm || (n->ghosts && n->ghosts->next)) return;
    rvw_node *g = rvw_mem(NULL, sizeof *g);
    memset(g, 0, sizeof *g);
    g->kind = IS_IMAGE; g->gone = 1; g->run = V.run; g->up = n;
    memcpy(g->num, n->num, sizeof g->num);
    g->set = (n->set | V_BIT(P_ANIM) | V_BIT(P_EASE)) & ~V_BIT(P_DELAY);
    g->num[P_ANIM] = n->num[P_FADE]; g->num[P_EASE] = 1; g->num[P_FLOAT] = 0;
    g->base = n->base;
    float *v = g->base.v;
    v[L_OPACITY] = v[L_SCALE] = 1;
    v[L_X] = v[L_Y] = v[L_ROTATE] = v[L_BORDER] = v[L_SHADOW] = 0;
    memset(v + L_FILL, 0, 8 * sizeof(float));
    memcpy(g->cur, v, sizeof g->base.v);
    g->cur[L_BW] = n->cur[L_BW]; g->cur[L_BH] = n->cur[L_BH];
    memcpy(g->goal, g->cur, sizeof g->cur); memcpy(g->aim, g->cur, sizeof g->cur); memcpy(g->show, g->cur, sizeof g->cur);
    g->seen = g->base;
    g->style[ST_LEAVE] = rvw_mem(NULL, sizeof(rvw_look));
    memset(g->style[ST_LEAVE], 0, sizeof(rvw_look));
    g->style[ST_LEAVE]->set = V_BIT(L_OPACITY);
    g->text = _wcsdup(L"");
    g->pic = n->pic; g->art = n->art; g->shown = true;
    g->pic_w = n->pic_w; g->pic_h = n->pic_h; g->pic_pw = n->pic_pw; g->pic_ph = n->pic_ph;
    n->pic = (rvp_pic){0}; n->art = NULL; n->shown = false;
    g->all = V.all; V.all = g;
    rvw_haunt(n, g);
}
static void rvw_sweep(void) {
    if (V.root && V.root->run == V.run) {
        rvw_hold(V.root);
        for (rvw_node *n = V.all; n; n = n->all)
            if (n->run != V.run && n->up && n->up->run == V.run && !n->up->gone && !n->born && !V.calm && n->style[ST_LEAVE] && n->style[ST_LEAVE]->set) {
                rvw_mark(n, 1);
                rvw_haunt(n->up, n);
            }
    }
    for (int i = 0; i < 1024; i++)
        for (rvw_node **p = &V.bucket[i]; *p;) {
            if ((*p)->run == V.run && !(*p)->gone) p = &(*p)->chain;
            else *p = (*p)->chain;
        }
    for (rvw_node **p = &V.all; *p;) {
        rvw_node *n = *p;
        if (n->run == V.run) p = &n->all;
        else { *p = n->all; rvw_free(n); }
    }
    int k = 0;
    for (int i = 0; i < V.tick_len; i++) if (V.ticks[i].run == V.run) V.ticks[k++] = V.ticks[i];
    V.tick_len = k;
}
static void rvw_enter(int kind, uint64_t id, wchar_t *text) {
    rvw_node *n = rvw_find(id);
    if (n && n->run == V.run) {
        id = rvw_mix(id, (uint64_t)++n->dups);
        n = rvw_find(id);
    }
    if (!n) {
        n = rvw_mem(NULL, sizeof *n);
        memset(n, 0, sizeof *n);
        n->id = id; n->born = true;
        n->chain = V.bucket[id & 1023]; V.bucket[id & 1023] = n;
        n->all = V.all; V.all = n;
    }
    if (kind == IS_IMAGE && n->kind == kind && n->shown && n->num[P_FADE] > 0 && wcscmp(n->text, text)) rvw_fade(n);
    n->kind = kind; n->run = V.run; n->dups = 0; n->want = 0; n->set = 0;
    n->kid = n->last = n->next = NULL;
    n->row_count = n->row_now = 0;
    n->up = V.top;
    if (n->shape_len) n->changed = true;
    n->shape_len = 0;
    memset(n->num, 0, sizeof n->num);
    n->word_set = 0; n->check = 0;
    /* The look of an app that sets nothing: flat greys and the system font. */
    n->num[P_SIZE] = kind == IS_ICON ? 20 : 15;
    n->num[P_WEIGHT] = kind == IS_BUTTON ? 500 : 400;
    n->seen = n->base;
    n->base = (rvw_look){0};
    float *v = n->base.v;
    v[L_OPACITY] = v[L_SCALE] = 1;
    rvw_rgb(v + L_COLOR, 0xececec);
    rvw_rgb(v + L_EDGE, 0x3a3a3a);
    rvw_rgb(v + L_DARK, 0x80000000);
    if (kind == IS_APP) rvw_rgb(v + L_FILL, 0x141414);
    if (kind == IS_BUTTON || kind == IS_FIELD) {
        rvw_rgb(v + L_FILL, kind == IS_BUTTON ? 0x2b2b2b : 0x1e1e1e);
        v[L_RADIUS] = 6;
        n->num[P_PX] = kind == IS_BUTTON ? 14 : 12;
        n->num[P_PY] = 8;
    }
    if (kind == IS_SLIDER) {
        rvw_rgb(v + L_FILL, 0x3a3a3a);
        v[L_RADIUS] = 99;
        n->num[P_PY] = 6; n->num[P_TRACK] = 4; n->num[P_KNOB] = 14;
    }
    if (kind == IS_SCROLL || kind == IS_GAP) n->num[P_GROW] = 1;
    for (int i = 0; i < ST_COUNT; i++) if (n->style[i]) n->style[i]->set = 0;
    if (!n->text || wcscmp(n->text, text)) {
        free(n->text);
        n->text = text;
        n->changed = true;
        rvt_free(n->type); n->type = NULL;
        n->pic_key = 0; n->pic_w = 0;
    } else free(text);
    int index = n->up && n->up->last ? n->up->last->index + 1 : 0;
    if (index != n->index) { n->index = index; n->changed = true; }
    if (n->up) {
        if (n->up->last) n->up->last->next = n; else n->up->kid = n;
        n->up->last = n;
    }
    V.top = n;
}

/* ---- text ---- */
static const wchar_t *rvw_font(rvw_node *n) {
    for (; n; n = n->up) if ((n->word_set & 1) && *n->word[0]) return n->word[0];
    return L"Segoe UI";
}
static void rvw_type(rvw_node *n) {
    float *p = n->num;
    const wchar_t *font = rvw_font(n);
    uint64_t key = 0;
    for (const wchar_t *c = font; *c; c++) key = rvw_mix(key, *c);
    key = rvw_mix(key, (uint64_t)(int64_t)(p[P_SPACING] * 1000));
    key = rvw_mix(key, (uint64_t)(p[P_LEADING] * 1000) * 4 + (p[P_ITALIC] > 0) * 2 + (p[P_UNDER] > 0));
    if (n->type && n->type_key == key && n->type_size == p[P_SIZE] && n->type_weight == p[P_WEIGHT] && n->type_lines == p[P_LINES]) return;
    rvt_free(n->type);
    n->changed = true;
    const wchar_t *s = n->kind == IS_FIELD && n->value && *n->value ? n->value : n->text;
    n->type = rvt_make(s, font, p[P_SIZE], (int)p[P_WEIGHT], p[P_ITALIC] > 0, p[P_SPACING], p[P_LEADING], p[P_UNDER] > 0);
    n->type_key = key;
    n->type_size = p[P_SIZE]; n->type_weight = p[P_WEIGHT]; n->type_lines = p[P_LINES];
}
/* An input with several lines. */
static bool rvw_tall(rvw_node *n) { return n->kind == IS_FIELD && n->num[P_LINES] > 1; }
static bool rvw_wraps(rvw_node *n) { return rvw_tall(n) || (n->kind == IS_TEXT && n->num[P_LINES] != 1); }
/* How many lines there are to see. */
static int rvw_lines(rvw_node *n) {
    int most = n->kind == IS_TEXT ? (int)n->num[P_LINES] : 1;
    if (rvw_tall(n)) most = max(1, (int)((n->show[L_BH] - 2 * n->num[P_PY]) / n->type->high));
    return most > 0 && most < n->type->lines ? most : n->type->lines;
}
static void rvw_text_size(rvw_node *n, float room, float *w, float *h) {
    rvw_type(n);
    rvt_fit(n->type, room > 1 ? room : 1, rvw_wraps(n));
    *w = fminf(ceilf(rvt_width(n->type)) + 1, room);
    *h = ceilf(n->type->high * rvw_lines(n));
}

/* ---- layout: sizes go up, boxes come down ---- */
#define V_FREE 1e5f
static bool rvw_holds(rvw_node *n) { return n->kind <= IS_SCROLL || n->kind == IS_CANVAS; }
static bool rvw_lies(rvw_node *n) { return n->kind == IS_ROW || n->kind == IS_BUTTON; }
/* The first of these siblings that takes up room. */
static rvw_node *rvw_in(rvw_node *k) { while (k && k->num[P_FLOAT] > 0) k = k->next; return k; }
static int rvw_count(rvw_node *n) { int c = 0; for (rvw_node *k = rvw_in(n->kid); k; k = rvw_in(k->next)) c++; return c; }
static float rvw_wide_of(rvw_node *n, float room) {
    float w = HAS(n, P_W) ? n->num[P_W] : room;
    return HAS(n, P_MAXW) ? fminf(w, n->num[P_MAXW]) : w;
}
static int rvw_cols(rvw_node *n) { int c = (int)n->num[P_COLS]; return c < 1 ? 2 : c; }
static void rvw_measure(rvw_node *n, float room);
static void rvw_natural(rvw_node *n);

/* Width left for each unit of `grow` in a row. */
static float rvw_row_share(rvw_node *n, float in) {
    float used = n->num[P_GAP] * (rvw_count(n) - 1), grow = 0;
    for (rvw_node *k = rvw_in(n->kid); k; k = rvw_in(k->next)) {
        if (k->num[P_GROW] > 0 && in < V_FREE) { grow += k->num[P_GROW]; continue; }
        rvw_measure(k, fmaxf(0, in - used));
        used += k->out_w;
    }
    return grow > 0 ? fmaxf(0, in - used) / grow : 0;
}
static void rvw_measure(rvw_node *n, float room) {
    if (n->laid == V.lay && n->in_w == room) return;
    n->laid = V.lay; n->in_w = room;
    float px = 2 * n->num[P_PX], py = 2 * n->num[P_PY], gap = n->num[P_GAP];
    float in = rvw_wide_of(n, room);
    in = in >= V_FREE ? V_FREE : fmaxf(0, in - px);
    float w = 0, h = 0;
    int i = 0;
    if (n->kind == IS_TEXT || n->kind == IS_FIELD || (n->kind == IS_BUTTON && *n->text)) rvw_text_size(n, in, &w, &h);
    if (n->kind == IS_FIELD) { w = fminf(in, 220); h = ceilf(n->num[P_SIZE] * 1.45f * fmaxf(1, n->num[P_LINES])); }
    if (n->kind == IS_SLIDER) { w = fminf(in, 220); h = fmaxf(n->num[P_KNOB], n->num[P_TRACK]); }
    if (n->kind == IS_ICON) w = h = n->num[P_SIZE];
    if (n->kind == IS_IMAGE && !(HAS(n, P_W) && HAS(n, P_H)) && (HAS(n, P_W) || HAS(n, P_H) || n->up->kind != IS_STACK)) {
        rvw_natural(n);
        float shape = n->pic_h > 0 ? (float)n->pic_w / n->pic_h : 1;
        w = HAS(n, P_H) ? n->num[P_H] * shape : fminf(in, HAS(n, P_W) ? n->num[P_W] : fmaxf(0, n->pic_w));
        h = w / shape;
    }
    if (rvw_lies(n)) {
        float share = rvw_row_share(n, in), sum = 0, tall = 0;
        for (rvw_node *k = rvw_in(n->kid); k; k = rvw_in(k->next), i++) {
            bool grows = k->num[P_GROW] > 0 && in < V_FREE;
            if (grows) rvw_measure(k, share * k->num[P_GROW]);
            sum += (i ? gap : 0) + (grows ? share * k->num[P_GROW] : k->out_w);
            tall = fmaxf(tall, k->out_h);
        }
        w = fmaxf(w, sum); h = fmaxf(h, tall);
    } else if (n->kind == IS_GRID) {
        int cols = rvw_cols(n);
        float cell = in >= V_FREE ? V_FREE : fmaxf(0, (in - gap * (cols - 1)) / cols), tall = 0, widest = 0;
        for (rvw_node *k = rvw_in(n->kid); k; k = rvw_in(k->next), i++) {
            if (i % cols == 0) { h += tall + (i ? gap : 0); tall = 0; }
            rvw_measure(k, cell);
            tall = fmaxf(tall, k->out_h); widest = fmaxf(widest, k->out_w);
        }
        h += tall;
        w = in >= V_FREE ? widest * cols + gap * (cols - 1) : in;
    } else if (rvw_holds(n)) {
        for (rvw_node *k = rvw_in(n->kid); k; k = rvw_in(k->next), i++) {
            rvw_measure(k, in);
            w = fmaxf(w, k->out_w);
            h = n->kind == IS_STACK || n->kind == IS_CANVAS ? fmaxf(h, k->out_h) : h + k->out_h + (i ? gap : 0);
        }
    }
    n->out_w = HAS(n, P_W) ? n->num[P_W] : fminf(w + px, room);
    if (HAS(n, P_MAXW)) n->out_w = fminf(n->out_w, n->num[P_MAXW]);
    n->out_h = HAS(n, P_H) ? n->num[P_H] : h + py;
}
static void rvw_place(rvw_node *n, float x, float y, float w, float h);
/* Position and size across the direction children run in. */
static void rvw_cross(int align, bool fixed, float room, float *at, float *size) {
    if (align == 4 && !fixed) { *size = room; *at = 0; return; }
    *at = align == 2 ? (room - *size) / 2 : align == 3 ? room - *size : 0;
}
static float rvw_justify(int how, float left, int count, float *gap) {
    if (left <= 0) return 0;
    if (how == 4 && count > 1) { *gap += left / (count - 1); return 0; }
    return how == 2 ? left / 2 : how == 3 ? left : 0;
}
static void rvw_children(rvw_node *n, float w, float h) {
    float px = n->num[P_PX], py = n->num[P_PY], gap = n->num[P_GAP];
    float iw = fmaxf(0, w - 2 * px), ih = fmaxf(0, h - 2 * py);
    int align = (int)n->num[P_ALIGN], just = (int)n->num[P_JUSTIFY], count = rvw_count(n), i = 0;
    if (rvw_lies(n)) {
        if (n->kind == IS_BUTTON && !just) just = 2;
        float share = rvw_row_share(n, iw), sum = gap * (count - 1);
        for (rvw_node *k = rvw_in(n->kid); k; k = rvw_in(k->next)) sum += k->num[P_GROW] > 0 ? share * k->num[P_GROW] : k->out_w;
        float x = rvw_justify(just, iw - sum, count, &gap);
        for (rvw_node *k = rvw_in(n->kid); k; k = rvw_in(k->next)) {
            float kw = k->num[P_GROW] > 0 ? share * k->num[P_GROW] : k->out_w, ky;
            rvw_measure(k, kw);
            float kh = k->out_h;
            rvw_cross(align ? align : rvw_holds(k) && !HAS(k, P_H) ? 4 : 2, HAS(k, P_H), ih, &ky, &kh);
            rvw_place(k, px + x, py + ky, kw, kh);
            x += kw + gap;
        }
    } else if (n->kind == IS_GRID) {
        int cols = rvw_cols(n);
        float cell = fmaxf(0, (iw - gap * (cols - 1)) / cols), y = 0;
        for (rvw_node *k = rvw_in(n->kid); k;) {
            float tall = 0;
            rvw_node *m = k;
            for (i = 0; m && i < cols; m = rvw_in(m->next), i++) { rvw_measure(m, cell); tall = fmaxf(tall, m->out_h); }
            for (i = 0; k != m; k = rvw_in(k->next), i++) rvw_place(k, px + i * (cell + gap), py + y, cell, tall);
            y += tall + gap;
        }
    } else if (n->kind == IS_STACK || n->kind == IS_CANVAS) {
        for (rvw_node *k = rvw_in(n->kid); k; k = rvw_in(k->next)) {
            rvw_measure(k, iw);
            float kx, ky, kw = k->out_w, kh = k->out_h;
            int fill = rvw_holds(k) || k->kind == IS_IMAGE ? 4 : 2;
            rvw_cross(align ? align : fill, HAS(k, P_W) || HAS(k, P_MAXW), iw, &kx, &kw);
            rvw_cross(just ? (just == 4 ? 2 : just) : align ? 1 : fill, HAS(k, P_H), ih, &ky, &kh);
            rvw_place(k, px + kx, py + ky, kw, kh);
        }
    } else if (rvw_holds(n)) {
        bool scrolls = n->kind == IS_SCROLL;
        float sum = gap * (count - 1), grow = 0;
        for (rvw_node *k = rvw_in(n->kid); k; k = rvw_in(k->next)) {
            rvw_measure(k, iw);
            if (k->num[P_GROW] > 0 && !scrolls) grow += k->num[P_GROW]; else sum += k->out_h;
        }
        float share = grow > 0 ? fmaxf(0, ih - sum) / grow : 0;
        float y = grow > 0 || scrolls ? 0 : rvw_justify(just, ih - sum, count, &gap);
        for (rvw_node *k = rvw_in(n->kid); k; k = rvw_in(k->next)) {
            float kx, kw = k->out_w, kh = k->num[P_GROW] > 0 && !scrolls ? share * k->num[P_GROW] : k->out_h;
            rvw_cross(align ? align : 4, HAS(k, P_W) || HAS(k, P_MAXW), iw, &kx, &kw);
            rvw_place(k, px + kx, py + y, kw, kh);
            y += kh + gap;
        }
        if (scrolls) {
            for (rvw_node *k = n->kid; n->row_count > 0 && k; k = k->next) if (k->kind == IS_GAP && k->num[P_COLS] == 1) n->row_y = k->goal[L_BY];
            float inner = fmaxf(0, sum - ih);
            if (inner != n->inner) n->changed = true;
            n->inner = inner;
            n->scroll_goal = fminf(fmaxf(n->scroll_goal, 0), n->inner);
        }
    }
    for (rvw_node *k = n->kid; k; k = k->next) if (k->num[P_FLOAT] > 0) {
        rvw_measure(k, V_FREE);
        rvw_place(k, 0, 0, k->out_w, k->out_h);
    }
}
static void rvw_place(rvw_node *n, float x, float y, float w, float h) {
    /* Whole pixels keep edges sharp and leave no seam between neighbours. */
    float right = roundf((x + w) * V.dpi) / V.dpi, low = roundf((y + h) * V.dpi) / V.dpi;
    x = roundf(x * V.dpi) / V.dpi; y = roundf(y * V.dpi) / V.dpi;
    w = right - x; h = low - y;
    n->goal[L_BX] = x; n->goal[L_BY] = y; n->goal[L_BW] = w; n->goal[L_BH] = h;
    rvw_children(n, w, h);
}

/* ---- motion ---- */
static float rvw_ease(float t, int how) {
    if (t <= 0) return 0;
    if (t >= 1) return 1;
    float u = 1 - t;
    switch (how) {
    case 0: return t;
    case 1: return t * t * (3 - 2 * t);
    case 3: return 1 - expf(-7 * t) * (cosf(11 * t) + 7.f / 11 * sinf(11 * t));
    case 4: {
        const float a = 7.5625f, d = 2.75f;
        if (t < 1 / d) return a * t * t;
        if (t < 2 / d) { t -= 1.5f / d; return a * t * t + .75f; }
        if (t < 2.5f / d) { t -= 2.25f / d; return a * t * t + .9375f; }
        t -= 2.625f / d; return a * t * t + .984375f;
    }
    default: return 1 - u * u * u;
    }
}
static void rvw_wear(float *goal, rvw_look *s) {
    if (!s) return;
    for (int i = 0; i < L_LOOK; i++) if (s->set & V_BIT(i)) goal[i] = s->v[i];
}
static bool rvw_clicks(rvw_node *n) {
    return (n->kind == IS_BUTTON || n->kind == IS_FIELD || n->kind == IS_SLIDER || (n->want & V_BIT(EV_CLICK))) && !(n->num[P_OFF] > 0);
}
/* ---- what it is called, for screen readers and `rev inspect` ---- */
static const wchar_t *rvw_label(rvw_node *n) { return (n->word_set & 4) && *n->word[2] ? n->word[2] : NULL; }
/* A control, also while it is disabled. */
static bool rvw_acts(rvw_node *n) {
    return n->kind == IS_BUTTON || n->kind == IS_FIELD || n->kind == IS_SLIDER || (n->kind != IS_APP && (n->want & V_BIT(EV_CLICK)));
}
static void rvw_name_add(const wchar_t *s, wchar_t *to, size_t cap) {
    size_t at = wcslen(to);
    if (at && *s && at + 1 < cap) to[at++] = ' ';
    while (*s && at + 1 < cap) to[at++] = *s++;
    to[at] = 0;
}
static void rvw_name_in(rvw_node *n, wchar_t *to, size_t cap) {
    if (rvw_label(n)) { rvw_name_add(rvw_label(n), to, cap); return; }
    if (n->kind == IS_TEXT || n->kind == IS_BUTTON) rvw_name_add(n->text, to, cap);
    for (rvw_node *k = n->kid; k; k = k->next) if (!rvw_acts(k)) rvw_name_in(k, to, cap);
}
/* Its label, else its own text and that inside it. A field uses its hint, and
 * without one it and a slider use the text right before them. */
static __attribute__((unused)) void rvw_name(rvw_node *n, wchar_t *to, size_t cap) {
    *to = 0;
    if (!rvw_label(n) && (n->kind == IS_FIELD || n->kind == IS_SLIDER)) {
        if (n->kind == IS_FIELD) rvw_name_add(n->text, to, cap);
        rvw_node *was = NULL;
        for (rvw_node *k = n->up ? n->up->kid : NULL; k && k != n; k = k->next) was = k;
        if (!*to && was && was->kind == IS_TEXT) rvw_name_add(was->text, to, cap);
        return;
    }
    if (rvw_label(n) || rvw_acts(n) || n->kind == IS_TEXT) rvw_name_in(n, to, cap);
}
/* Whether pressing the mouse on it does anything. */
static bool rvw_grabs(rvw_node *n) {
    return rvw_clicks(n) || ((n->want & (V_BIT(EV_DRAG) | V_BIT(EV_DROP) | V_BIT(EV_DOUBLE))) && !(n->num[P_OFF] > 0));
}
static rvw_node *rvw_target(rvw_node *n) {
    while (n && !rvw_grabs(n)) n = n->up;
    return n;
}
/* Decides where each node should be heading. Runs after layout and whenever
 * the pointer or focus moves. */
static void rvw_aim(void) {
    double now = rvw_now();
    for (rvw_node *n = V.all; n; n = n->all) {
        float goal[L_ALL];
        memcpy(goal, n->goal, sizeof goal);
        memcpy(goal, n->base.v, sizeof n->base.v);
        bool off = n->num[P_OFF] > 0, hot = n->hot, down = V.active == n && n->hot;
        /* Parts of a button react together with it. */
        if (!rvw_grabs(n)) {
            rvw_node *u = rvw_target(n->up);
            if (u) { hot |= u->hot; down |= u->hot && V.active == u; }
        }
        if (n->kind == IS_APP && V.maxed) goal[L_RADIUS] = goal[L_BORDER] = 0;
        if (off) goal[L_OPACITY] *= .45f;
        if (hot && !off) rvw_wear(goal, n->style[ST_HOVER]);
        if (V.focus == n) rvw_wear(goal, n->style[ST_FOCUS]);
        if (down && !off) rvw_wear(goal, n->style[ST_PRESS]);
        if (n->gone) rvw_wear(goal, n->style[ST_LEAVE]);
        if (!(n->base.set & V_BIT(L_TO)) && !(hot && n->style[ST_HOVER] && (n->style[ST_HOVER]->set & V_BIT(L_TO))))
            memcpy(goal + L_TO, goal + L_FILL, 4 * sizeof(float));
        bool styled = false;
        for (int i = ST_HOVER; i <= ST_FOCUS; i++) styled |= n->style[i] && n->style[i]->set;
        float dur = HAS(n, P_ANIM) ? n->num[P_ANIM] : n->gone ? 260 : styled ? 140 : 0;
        bool base_moved = n->born || memcmp(n->seen.v, n->base.v, sizeof n->base.v);
        if (n->born) {
            memcpy(n->cur, goal, sizeof goal);
            rvw_look *in = n->style[ST_ENTER];
            if (in && in->set) {
                rvw_wear(n->cur, in);
                if ((in->set & V_BIT(L_FILL)) && !(in->set & V_BIT(L_TO))) memcpy(n->cur + L_TO, n->cur + L_FILL, 16);
                if (!HAS(n, P_ANIM)) dur = 260;
            } else dur = 0;
            if (V.calm) memcpy(n->cur, goal, sizeof goal);
        } else if (!HAS(n, P_ANIM) || V.instant || V.calm) {
            /* The box glides only if asked to, and never while the window resizes. */
            if (memcmp(n->cur + L_BX, goal + L_BX, 4 * sizeof(float))) n->changed = true;
            memcpy(n->cur + L_BX, goal + L_BX, 4 * sizeof(float));
            memcpy(n->from + L_BX, goal + L_BX, 4 * sizeof(float));
            memcpy(n->aim + L_BX, goal + L_BX, 4 * sizeof(float));
        }
        if (n->born || memcmp(n->aim, goal, sizeof goal)) {
            memcpy(n->aim, goal, sizeof goal);
            n->changed = true;
            n->dur = dur;
            n->moving = dur > 0 && !V.calm && memcmp(n->cur, goal, sizeof goal);
            if (n->moving) {
                memcpy(n->from, n->cur, sizeof goal);
                n->start = now + (base_moved && HAS(n, P_DELAY) ? n->num[P_DELAY] : 0);
                n->ease = HAS(n, P_EASE) ? (int)n->num[P_EASE] : 2;
            } else memcpy(n->cur, goal, sizeof goal);
        }
        n->born = false;
        n->seen = n->base;
    }
    V.paint = true;
}
/* Moves everything to where it is now. True if anything is still going. */
static void rvw_rows_seen(rvw_node *n, int more, int64_t *from, int64_t *to);
static bool rvw_step(double now) {
    bool busy = false;
    for (rvw_node *n = V.all; n; n = n->all) {
        if (n->moving) {
            float t = (float)((now - n->start) / n->dur), k = rvw_ease(t, n->ease);
            for (int i = 0; i < L_ALL; i++) n->cur[i] = n->from[i] + (n->aim[i] - n->from[i]) * k;
            n->changed = true;
            if (t >= 1) { n->moving = false; memcpy(n->cur, n->aim, sizeof n->cur); }
            busy = true;
        }
        memcpy(n->show, n->cur, sizeof n->show);
        rvw_look *l = n->style[ST_LOOP];
        if (l && l->set && !V.calm) {
            float t = (float)fmod((now - V.begin) / n->loop_time, n->loop_back ? 2 : 1);
            if (t > 1) t = 2 - t;
            t = rvw_ease(t, n->loop_ease);
            for (int i = 0; i < L_LOOK; i++) if (l->set & V_BIT(i)) n->show[i] += (l->v[i] - n->show[i]) * t;
            if ((l->set & V_BIT(L_FILL)) && !(n->base.set & V_BIT(L_TO))) memcpy(n->show + L_TO, n->show + L_FILL, 16);
            busy = n->changed = n->looped = true;
        } else if (n->looped) { n->looped = false; n->changed = true; }
        if (n->scroll != n->scroll_goal) {
            n->changed = true;
            float d = n->scroll_goal - n->scroll;
            n->scroll = fabsf(d) < .5f || V.calm ? n->scroll_goal : n->scroll + d * .28f;
            busy = true;
        }
        if (n->row_count > 0) {
            int64_t from, to;
            rvw_rows_seen(n, 0, &from, &to);
            if (from < n->row_from || to > n->row_to) V.again = true;
        }
    }
    if (rvw_reap()) busy = true;
    return busy;
}

/* ---- drawing ---- */
static rvp_ink rvw_ink(const float *c, float alpha) { return (rvp_ink){0, rvp_color(c, alpha)}; }
static void rvw_box(rvw_node *n, float x, float y, float w, float h, float r, float stroke, rvp_ink k) { rvp_box(n->world, x, y, w, h, r, stroke, 0, &k); }
/* Works out where everything is on screen before any of it is drawn. */
static void rvw_locate(rvw_node *n, rvp_mat up) {
    float *s = n->show, w = s[L_BW], h = s[L_BH];
    float a = s[L_ROTATE] * 0.01745329252f, c = cosf(a) * s[L_SCALE], d = sinf(a) * s[L_SCALE];
    rvp_mat m = {c, d, -d, c, s[L_BX] + s[L_X] + w / 2 - c * w / 2 + d * h / 2,
                                         s[L_BY] + s[L_Y] + h / 2 - d * w / 2 - c * h / 2};
    n->world = m = rvp_times(m, up);
    float e = 6 + s[L_BORDER] + (s[L_SHADOW] > .5f ? 1.4f * s[L_SHADOW] : 0);
    float cx = (w * m._11 + h * m._21) / 2 + m._31, cy = (w * m._12 + h * m._22) / 2 + m._32;
    float hw = w / 2 + e, hh = h / 2 + e, ex = fabsf(m._11) * hw + fabsf(m._21) * hh, ey = fabsf(m._12) * hw + fabsf(m._22) * hh;
    n->area = (rvw_area){cx - ex, cy - ey, cx + ex, cy + ey};
    rvp_mat inner = m;
    if (n->kind == IS_SCROLL) inner = rvp_times((rvp_mat){1, 0, 0, 1, 0, -n->scroll}, m);
    for (int pass = 0; pass < 2; pass++) for (rvw_node *k = pass ? n->ghosts : n->kid; k; k = k->next) {
        if (k->num[P_FLOAT] > 0) {
            if (V.float_len == V.float_cap) V.floats = rvw_mem(V.floats, (size_t)(V.float_cap = V.float_cap * 2 + 8) * sizeof *V.floats);
            V.floats[V.float_len++] = k;
        }
        rvw_locate(k, inner);
        if (!(k->num[P_FLOAT] > 0) && n->kind != IS_SCROLL && n->kind != IS_CANVAS) rvw_join(&n->area, k->area);
    }
}
static bool rvw_meets(rvw_area a, rvw_area b) { return a.l < b.r && b.l < a.r && a.t < b.b && b.t < a.b; }
/* Text and icons without a colour of their own use the nearest one above. */
static float *rvw_color(rvw_node *n) {
    for (;; n = n->up) {
        uint32_t set = n->base.set;
        for (int i = 1; i < ST_COUNT; i++) if (n->style[i]) set |= n->style[i]->set;
        if ((set & V_BIT(L_COLOR)) || !n->up) return n->show + L_COLOR;
    }
}
/* REV_PICTURE */
/* Draws only inside this part of an element, until `rvp.clip` is put back. */
static void rvw_clip(rvw_node *n, float x, float y, float w, float h) {
    rvp_rect was = rvp.clip;
    rvp_mat *m = &n->world;
    float ex = (fabsf(m->_11) * w + fabsf(m->_21) * h) / 2, ey = (fabsf(m->_12) * w + fabsf(m->_22) * h) / 2;
    x += w / 2; y += h / 2;
    float cx = x * m->_11 + y * m->_21 + m->_31, cy = x * m->_12 + y * m->_22 + m->_32;
    rvp.clip = (rvp_rect){max(was.l, (int)roundf(cx - ex)), max(was.t, (int)roundf(cy - ey)), min(was.r, (int)roundf(cx + ex)), min(was.b, (int)roundf(cy + ey))};
}
#ifndef _WIN32
static void rvk_draw(rvw_node *n, float alpha);
#endif
static void rvw_draw(rvw_node *n, float alpha, rvw_area want) {
    if (!rvw_meets(n->area, want)) return;
    float *s = n->show, w = s[L_BW], h = s[L_BH];
    alpha *= fminf(fmaxf(s[L_OPACITY], 0), 1);
    if (alpha <= .003f) return;
    float r = s[L_RADIUS];
    if (s[L_SHADOW] > .5f && n->kind != IS_SLIDER) {
        rvp_ink k = rvw_ink(s + L_DARK, alpha * .7f);
        rvp_box(n->world, 0, s[L_SHADOW] * .3f, w, h, r, 0, s[L_SHADOW], &k);
    }
    if (n->kind == IS_SLIDER) {
        float knob = n->num[P_KNOB], track = n->num[P_TRACK], px = n->num[P_PX], iw = w - 2 * px, tr = fminf(r, track / 2);
        float part = n->hi > n->lo ? (float)((n->at - n->lo) / (n->hi - n->lo)) : 0, x = px + knob / 2 + part * fmaxf(0, iw - knob);
        rvp_ink on = rvw_ink(rvw_color(n), alpha);
        if (iw > 0) rvw_box(n, px, (h - track) / 2, iw, track, tr, 0, rvw_ink(s + L_FILL, alpha));
        if (x > px) rvw_box(n, px, (h - track) / 2, x - px, track, tr, 0, on);
        if (knob > 0) rvw_box(n, x - knob / 2, (h - knob) / 2, knob, knob, knob / 2, 0, on);
    } else if (s[L_FILL + 3] > 0 || s[L_TO + 3] > 0) {
        if (memcmp(s + L_FILL, s + L_TO, 16)) {
            /* Fading to nothing keeps the colour it fades from. */
            if (s[L_TO + 3] <= 0) memcpy(s + L_TO, s + L_FILL, 12);
            if (s[L_FILL + 3] <= 0) memcpy(s + L_FILL, s + L_TO, 12);
            float turn = (HAS(n, P_ANGLE) ? n->num[P_ANGLE] : 90) * 0.01745329252f;
            rvw_box(n, 0, 0, w, h, r, 0, rvp_gradient(n->world, w, h, turn, s + L_FILL, s + L_TO, alpha));
        } else rvw_box(n, 0, 0, w, h, r, 0, rvw_ink(s + L_FILL, alpha));
    }
    if (n->kind == IS_IMAGE) rvw_draw_picture(n, w, h, r, alpha);
    if (n->kind == IS_ICON) { rvp_ink k = rvw_ink(rvw_color(n), alpha); rvw_draw_icon(n, w, h, &k); }
    if (n->kind == IS_BUTTON && n->hot && !(n->num[P_OFF] > 0) && !(n->style[ST_HOVER] && n->style[ST_HOVER]->set)) {
        static const float white[4] = {1, 1, 1, 1};
        rvw_box(n, 0, 0, w, h, r, 0, rvw_ink(white, alpha * (V.active == n ? .04f : .09f)));
    }
    if (s[L_BORDER] > 0) rvw_box(n, 0, 0, w, h, r, s[L_BORDER], rvw_ink(s + L_EDGE, alpha));
    float px = n->num[P_PX], py = n->num[P_PY];
    if (n->kind == IS_TEXT || n->kind == IS_FIELD || (n->kind == IS_BUTTON && *n->text)) {
        rvw_type(n);
        float room = fmaxf(1, w - 2 * px);
        rvt_fit(n->type, room, rvw_wraps(n));
        int lines = rvw_lines(n);
        float top = n->kind == IS_TEXT || rvw_tall(n) ? py : (h - n->type->high * lines) / 2;
        bool hint = n->kind == IS_FIELD && !(n->value && *n->value);
#ifdef _WIN32
        bool typing = n->kind == IS_FIELD && V.focus == n && V.edit && IsWindowVisible(V.edit);
#else
        bool typing = n->kind == IS_FIELD && V.focus == n && V.edit;
#ifndef REV_INSPECT
        if (typing) rvk_draw(n, alpha);
#endif
#endif
        if (!typing) rvt_draw(n->type, px, top, room, n->kind == IS_BUTTON ? (n->num[P_JUSTIFY] == 1 || n->num[P_JUSTIFY] == 3 ? (int)n->num[P_JUSTIFY] : 2) : (int)n->num[P_ALIGN], lines, n->world, rvp_color(rvw_color(n), alpha * (hint ? .45f : 1)));
    }
    bool clips = n->kind == IS_SCROLL || n->kind == IS_CANVAS;
    rvp_rect was = rvp.clip;
    if (clips) rvw_clip(n, 0, 0, w, h);
    for (int i = 0; i < n->shape_len; i++) {
        rvw_shape *q = &n->shapes[i];
        float *p = q->p, ink[4];
        rvw_rgb(ink, q->color);
        rvp_ink b = rvw_ink(ink, alpha);
        if (q->kind == 1) { rvw_box(n, p[0] - p[2], p[1] - p[2], 2 * p[2], 2 * p[2], p[2], 0, b); continue; }
        rvp_pen pen = {n->world};
        pen.fill = true;
        if (q->kind == 0) {
            float dx = p[2] - p[0], dy = p[3] - p[1], len = sqrtf(dx * dx + dy * dy), k = len > 0 ? p[6] / 2 / len : 0, ox = -dy * k, oy = dx * k;
            rvp_move_to(&pen, p[0] + ox, p[1] + oy); rvp_line_to(&pen, p[2] + ox, p[3] + oy);
            rvp_line_to(&pen, p[2] - ox, p[3] - oy); rvp_line_to(&pen, p[0] - ox, p[1] - oy);
        } else { rvp_move_to(&pen, p[0], p[1]); rvp_line_to(&pen, p[2], p[3]); rvp_line_to(&pen, p[4], p[5]); }
        rvp_close(&pen);
        rvp_paths(0, &b);
    }
    for (rvw_node *k = n->kid; k; k = k->next) if (!(k->num[P_FLOAT] > 0)) rvw_draw(k, alpha, want);
    for (rvw_node *k = n->ghosts; k; k = k->next) if (!(k->num[P_FLOAT] > 0)) rvw_draw(k, alpha, want);
    if (n->kind == IS_SCROLL && n->inner > 1) {
        float full = h + n->inner, bar = fmaxf(28, h * h / full), at = (h - bar - 6) * n->scroll / n->inner + 3;
        rvw_box(n, w - 6, at, 4, bar, 2, 0, rvw_ink(rvw_color(n), alpha * .22f));
    }
    rvp.clip = was;
    if (V.focus == n && V.by_key && n->kind != IS_FIELD && !(n->style[ST_FOCUS] && n->style[ST_FOCUS]->set)) {
        rvw_box(n, -4, -4, w + 8, h + 8, fminf(r, h / 2) + 4, 2, rvw_ink(rvw_color(V.root), alpha));
    }
}
/* There is no copy of the window. It is drawn a strip at a time into a small
 * buffer, and each strip goes to the screen as soon as it is done. */
enum { STRIP = 96 };
#ifndef _WIN32
static void x_image_ready(void);
static void x_put(int x, int y, int from, int w, int h);
static void rvw_surface(void) {
#ifdef REV_INSPECT
    int rows = V.win_h;
#else
    int rows = STRIP;
#endif
    if (V.win_w < 1 || V.win_h < 1 || (V.bits && V.win_w == V.pw && V.win_h == V.ph)) return;
    V.whole = true;
    V.ph = V.win_h;
    if (V.bits && V.win_w == V.pw && rows == V.strip) return;
    V.bits = rvw_mem(V.bits, (size_t)V.win_w * (size_t)rows * 4);
    V.pw = V.win_w; V.strip = rows;
#ifndef REV_INSPECT
    x_image_ready();
#endif
    rvp_lines_ready(V.pw);
}
typedef bool rvw_screen;
#else
typedef HDC rvw_screen;
static void rvw_surface(void) {
    RECT r;
    GetClientRect(V.win, &r);
    if (r.right < 1 || r.bottom < 1 || (V.bitmap && r.right == V.pw && r.bottom == V.ph)) return;
#ifdef REV_INSPECT
    int rows = r.bottom;
#else
    int rows = STRIP;
#endif
    V.whole = true;
    V.ph = r.bottom;
    if (V.bitmap && r.right == V.pw && rows == V.strip) return;
    BITMAPINFO info = {{sizeof(BITMAPINFOHEADER), r.right, -rows, 1, 32}};
    void *bits = NULL;
    if (V.bitmap) { SelectObject(V.dc, V.blank); DeleteObject(V.bitmap); V.bitmap = NULL; }
    HBITMAP b = CreateDIBSection(NULL, &info, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!b) rev_panic_memory();
    HGDIOBJ old = SelectObject(V.dc, b);
    if (!V.blank) V.blank = old;
    V.bitmap = b; V.bits = bits; V.pw = r.right; V.strip = rows;
    rvp_lines_ready(V.pw);
}
#endif
static void rvw_edit_move(void);
/* Draws part of the window, then copies it to the screen if `dc` is one. */
static void rvw_render(rvw_area want, rvw_screen dc) {
    float *f = V.root->show + L_FILL;
    uint32_t back = V.frameless ? 0 : rvp_color(f, 1) | 0xff000000;
    rvp.stride = rvp.w = V.pw; rvp.h = V.ph;
    for (int top = (int)want.t / STRIP * STRIP; top < want.b; top += STRIP) {
        rvw_area part = {want.l, fmaxf(want.t, (float)top), want.r, fminf(want.b, (float)(top + STRIP))};
        rvp.top = V.strip == STRIP ? top : 0;
        rvp.px = V.bits;
        rvp.clip = (rvp_rect){(int)part.l, (int)part.t, (int)part.r, (int)part.b};
        for (int y = rvp.clip.t; y < rvp.clip.b; y++) {
            uint32_t *o = V.bits + (size_t)(y - rvp.top) * V.pw;
            for (int x = rvp.clip.l; x < rvp.clip.r; x++) o[x] = back;
        }
        rvw_draw(V.root, 1, part);
        /* Floating elements go over everything, in the order they were written. */
        for (int i = 0; i < V.float_len; i++) {
            float alpha = 1;
            for (rvw_node *u = V.floats[i]->up; u; u = u->up) alpha *= fminf(fmaxf(u->show[L_OPACITY], 0), 1);
            rvw_draw(V.floats[i], alpha, part);
        }
#ifndef _WIN32
#ifndef REV_INSPECT
        if (dc) x_put(rvp.clip.l, rvp.clip.t, rvp.clip.t - rvp.top, rvp.clip.r - rvp.clip.l, rvp.clip.b - rvp.clip.t);
#endif
#else
        if (dc) {
            BitBlt(dc, rvp.clip.l, rvp.clip.t, rvp.clip.r - rvp.clip.l, rvp.clip.b - rvp.clip.t, V.dc, rvp.clip.l, rvp.clip.t - rvp.top, SRCCOPY);
            GdiFlush();
        }
#endif
    }
}
/* The colour now at one pixel. */
static uint32_t rvw_peek(int x, int y) {
    if (!V.root || x < 0 || y < 0 || x >= V.pw || y >= V.ph) return 0;
    rvw_render((rvw_area){x, y, x + 1, y + 1}, 0);
    return V.bits[(size_t)(y - rvp.top) * V.pw + x];
}
static void rvw_paint(void) {
    V.paint = false;
    if (!V.root || !V.pw) return;
    V.float_len = 0;
    rvw_locate(V.root, (rvp_mat){V.dpi, 0, 0, V.dpi, 0, 0});
    rvw_area all = {0, 0, V.pw, V.ph}, want = V.gone;
    for (int i = 0; i < V.float_len; i++)
        for (rvw_node *u = V.floats[i]->up; u; u = u->up) if (u->changed) { V.floats[i]->changed = true; break; }
    for (rvw_node *n = V.all; n; n = n->all) {
        if (n->changed) {
            rvw_area now = n->area, old = n->drawn;
            /* Inside a list, only the part in view matters. */
            for (rvw_node *k = n, *u = n->up; u && !(k->num[P_FLOAT] > 0); k = u, u = u->up) if (u->kind == IS_SCROLL) { now = rvw_meet(now, u->area); old = rvw_meet(old, u->drawn); }
            rvw_join(&want, now);
            rvw_join(&want, old);
        }
        n->changed = false;
        n->drawn = n->area;
    }
    V.gone = (rvw_area){0};
    if (V.whole) want = all;
    V.whole = false;
    want = rvw_meet((rvw_area){floorf(want.l), floorf(want.t), ceilf(want.r), ceilf(want.b)}, all);
    if (want.r > want.l && want.b > want.t) {
        /* Outside of drawing, so that a replaced picture is freed before the next is loaded. */
        for (rvw_node *n = V.all; n; n = n->all)
            if (n->kind == IS_IMAGE && !n->gone && rvw_meets(n->area, want) && (!n->shown || !(n->moving || V.sizing)))
                rvw_picture(n, (int)(n->aim[L_BW] * V.dpi + .5f), (int)(n->aim[L_BH] * V.dpi + .5f));
#ifdef REV_INSPECT
        rvw_render(want, 0);
        /* Redrawing a part must give the same picture as redrawing everything. */
        if (memcmp(&want, &all, sizeof all)) {
            size_t n = (size_t)V.pw * V.ph;
            uint8_t *part = rvw_mem(NULL, n * 4), *full = (uint8_t *)V.bits;
            memcpy(part, V.bits, n * 4);
            rvw_render(all, 0);
            for (size_t i = 0; i < n * 4; i++) if (i % 4 != 3 && abs(part[i] - full[i]) > 3) {
                fprintf(stderr, "inspect: bug in Rev, stale pixel at %d,%d after redrawing %.0f,%.0f to %.0f,%.0f\n",
                    (int)(i / 4 % V.pw), (int)(i / 4 / V.pw), want.l, want.t, want.r, want.b);
                exit(3);
            }
            free(part);
        }
#elif !defined _WIN32
        rvw_render(want, true);
#else
        /* Start right after the screen updates, so it never shows half a frame. */
        if (V.flush && V.shown && (int)want.t / STRIP != (int)(want.b - 1) / STRIP) V.flush();
        HDC dc = GetDC(V.win);
        rvw_render(want, dc);
        ReleaseDC(V.win, dc);
#endif
    }
    rvw_edit_move();
}
static void rvw_layout(void) {
    if (!V.root) return;
    V.lay++;
    for (rvw_node *n = V.all; n; n = n->all)
        if (memcmp(n->past, n->num, sizeof n->past)) { memcpy(n->past, n->num, sizeof n->past); n->changed = true; }
    if (V.root->changed) V.whole = true;
    float w = V.pw / V.dpi, h = V.ph / V.dpi;
    rvw_measure(V.root, w);
    rvw_place(V.root, 0, 0, w, h);
    rvw_aim();
}

/* Which rows can be seen, and `more` on both sides, also on the way to where it is scrolling. */
static void rvw_rows_seen(rvw_node *n, int more, int64_t *from, int64_t *to) {
    float view = n->goal[L_BH] > 0 ? n->goal[L_BH] : V.ph / V.dpi;
    /* A long jump starts close to where it ends, so that the rows between are not all made. */
    float leap = view * 2;
    if (fabsf(n->scroll_goal - n->scroll) > leap) { n->scroll = n->scroll_goal + (n->scroll > n->scroll_goal ? leap : -leap); n->changed = true; }
    float lo = fminf(n->scroll, n->scroll_goal) - n->row_y, hi = fmaxf(n->scroll, n->scroll_goal) - n->row_y + view;
    int64_t a = (int64_t)floorf(lo / n->row_each) - more, b = (int64_t)ceilf(hi / n->row_each) + more;
    *from = a < 0 ? 0 : a > n->row_count ? n->row_count : a;
    *to = b < *from ? *from : b > n->row_count ? n->row_count : b;
}

/* ---- pointer, focus and keys ---- */
static bool rvw_back(rvw_node *n, float x, float y, float *u, float *v) {
    rvp_mat m = n->world;
    float det = m._11 * m._22 - m._12 * m._21;
    if (fabsf(det) < 1e-6f) return false;
    x -= m._31; y -= m._32;
    *u = (x * m._22 - y * m._21) / det;
    *v = (y * m._11 - x * m._12) / det;
    return *u >= 0 && *v >= 0 && *u < n->show[L_BW] && *v < n->show[L_BH];
}
static rvw_node *rvw_hit(rvw_node *n, float x, float y) {
    float u, v;
    if (!n || n->show[L_OPACITY] <= .01f) return NULL;
    bool in = rvw_back(n, x, y, &u, &v);
    if (!in && (n->kind == IS_SCROLL || n->kind == IS_CANVAS)) return NULL;
    rvw_node *found = NULL;
    for (rvw_node *k = n->kid; k; k = k->next) {
        rvw_node *f = k->num[P_FLOAT] > 0 ? NULL : rvw_hit(k, x, y);
        if (f) found = f;
    }
    return found ? found : in ? n : NULL;
}
static rvw_node *rvw_pick(float x, float y) {
    for (int i = V.float_len; i--;) {
        rvw_node *u = V.floats[i]->up;
        while (u && u->show[L_OPACITY] > .01f) u = u->up;
        rvw_node *f = u || V.floats[i]->gone ? NULL : rvw_hit(V.floats[i], x, y);
        if (f) return f;
    }
    return rvw_hit(V.root, x, y);
}
static rvw_node *rvw_hover(void) {
    rvw_node *hit = V.inside ? rvw_pick(V.mx, V.my) : NULL;
    bool change = false;
    for (rvw_node *n = V.all; n; n = n->all) { n->was_off = n->hot; n->hot = false; }
    for (rvw_node *n = hit; n; n = n->up) n->hot = true;
    for (rvw_node *n = V.all; n; n = n->all) change |= n->was_off != n->hot;
    for (rvw_node *n = V.all; n; n = n->all) if (n->was_off != n->hot && n->kind == IS_BUTTON) n->changed = true;
    if (change) rvw_aim();
    return hit;
}
#ifndef _WIN32
static void rvw_edit_move(void) {}
static void rvk_open(bool all);
static void rvw_focus(rvw_node *n, bool by_key) {
    if (n) n->changed = true;
    if (V.focus) V.focus->changed = true;
    V.by_key = by_key;
    if (V.focus == n) { V.paint = true; return; }
    V.focus = n;
#ifndef REV_INSPECT
    V.edit = n && n->kind == IS_FIELD;
    if (V.edit) rvk_open(by_key);
#endif
    rvw_aim();
}
#else
static LRESULT CALLBACK rvw_edit_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp);
static void rvw_edit_move(void) {
    rvw_node *n = V.focus;
    if (!V.edit) return;
    if (!n || n->kind != IS_FIELD) { if (IsWindowVisible(V.edit)) ShowWindow(V.edit, SW_HIDE); return; }
    float px = n->num[P_PX], hh = rvw_tall(n) ? fmaxf(1, n->show[L_BH] - 2 * n->num[P_PY]) : ceilf(n->num[P_SIZE] * 1.45f), d = V.dpi;
    int x = (int)(n->world._31 + px * d), y = (int)(n->world._32 + (n->show[L_BH] - hh) / 2 * d);
    RECT now;
    GetWindowRect(V.edit, &now);
    MapWindowPoints(NULL, V.win, (POINT *)&now, 2);
    int w = (int)((n->show[L_BW] - 2 * px) * d), h = (int)(hh * d);
    if (now.left != x || now.top != y || now.right - now.left != w || now.bottom - now.top != h)
        SetWindowPos(V.edit, NULL, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}
/* Made when the first `input` is used, as Windows loads a lot along with it. */
static void rvw_edit_open(bool tall) {
    if (V.edit && V.edit_tall == tall) return;
    /* Windows cannot turn one kind into the other. */
    HWND was = V.edit;
    V.edit = NULL;
    if (was) DestroyWindow(was);
    V.edit_tall = tall;
    for (const rvw_file *p = rvw_files; p->name && !V.edit_fonts; p++) {
        /* The typing box belongs to Windows, which needs its own copy of a bundled font. */
        const char *e = strrchr(p->name, '.');
        DWORD count = 0;
        if (e && (!_stricmp(e, ".ttf") || !_stricmp(e, ".otf") || !_stricmp(e, ".woff") || !_stricmp(e, ".woff2"))) AddFontMemResourceEx((void *)p->data, (DWORD)(p->end - p->data), NULL, &count);
    }
    V.edit_fonts = true;
    V.edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | (tall ? ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN : ES_AUTOHSCROLL), 0, 0, 10, 10, V.win, (HMENU)1, GetModuleHandleW(NULL), NULL);
    if (!V.edit) rev_panic("cannot make a typing box", 0, 0);
    SendMessageW(V.edit, EM_SETLIMITTEXT, 0, 0);
    V.edit_proc = (WNDPROC)SetWindowLongPtrW(V.edit, GWLP_WNDPROC, (LONG_PTR)rvw_edit_proc);
}
/* Windows ends lines with two characters and REV with one. */
static void rvw_edit_put(const wchar_t *s) {
    size_t len = wcslen(s), k = 0;
    wchar_t *w = rvw_mem(NULL, (len * 2 + 1) * sizeof *w);
    for (size_t i = 0; i < len; i++) {
        if (s[i] == '\n' && V.edit_tall && !(i && s[i - 1] == '\r')) w[k++] = '\r';
        w[k++] = s[i];
    }
    w[k] = 0;
    V.sync = true;
    SetWindowTextW(V.edit, w);
    V.sync = false;
    free(w);
}
#ifndef REV_INSPECT
static void rvu_tell(void);
#endif
static void rvw_focus(rvw_node *n, bool by_key) {
    if (n) n->changed = true;
    if (V.focus) V.focus->changed = true;
    V.by_key = by_key;
    if (V.focus == n) { V.paint = true; return; }
    V.focus = n;
#ifndef REV_INSPECT
    if (n && n->kind == IS_FIELD) {
        rvw_edit_open(rvw_tall(n));
        if (V.edit_font) DeleteObject(V.edit_font);
        V.edit_font = CreateFontW(-(int)(n->num[P_SIZE] * V.dpi + .5f), 0, 0, 0, (int)n->num[P_WEIGHT], 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, rvw_font(n));
        SendMessageW(V.edit, WM_SETFONT, (WPARAM)V.edit_font, TRUE);
        rvw_edit_put(n->value ? n->value : L"");
        SendMessageW(V.edit, EM_SETSEL, by_key ? 0 : 0x7fffffff, -1);
        rvw_edit_move();
        ShowWindow(V.edit, SW_SHOWNA);
        SetFocus(V.edit);
    } else if (V.edit) {
        ShowWindow(V.edit, SW_HIDE);
        if (GetFocus() == V.edit) SetFocus(V.win);
    }
    rvu_tell();
#endif
    rvw_aim();
}
#endif
static rvw_node *rvw_walk(rvw_node *n, rvw_node *from, bool back, rvw_node **prev, bool *seen) {
    if (rvw_clicks(n) && n->show[L_OPACITY] > .01f) {
        if (*seen && !back) return n;
        if (n == from) { *seen = true; if (back) return *prev ? *prev : n; }
        *prev = n;
    }
    for (rvw_node *k = n->kid; k; k = k->next) {
        rvw_node *f = rvw_walk(k, from, back, prev, seen);
        if (f) return f;
    }
    return NULL;
}
/* Scrolls to where it can be seen. */
static void rvw_reveal(rvw_node *n) {
    for (rvw_node *s = n->up; s; s = s->up) if (s->kind == IS_SCROLL) {
        float y = 0;
        for (rvw_node *k = n; k != s; k = k->up) y += k->goal[L_BY];
        if (y < s->scroll_goal) s->scroll_goal = y;
        if (y + n->goal[L_BH] > s->scroll_goal + s->goal[L_BH]) s->scroll_goal = y + n->goal[L_BH] - s->goal[L_BH];
        s->scroll_goal = fminf(fmaxf(s->scroll_goal, 0), s->inner);
    }
}
static void rvw_tab(bool back) {
    rvw_node *prev = NULL, *n;
    bool seen = !V.focus;
    if (!V.root) return;
    n = rvw_walk(V.root, V.focus, back && V.focus, &prev, &seen);
    if (!n) { seen = true; prev = NULL; n = rvw_walk(V.root, NULL, false, &prev, &seen); }
    if (!n) return;
    rvw_reveal(n);
    rvw_focus(n, true);
}
/* ---- sliders and dragging ---- */
static void rvw_slide(rvw_node *n, double to) {
    if (n->step > 0) to = n->lo + round((to - n->lo) / n->step) * n->step;
    to = fmin(fmax(to, n->lo), n->hi);
    if (to == n->at) return;
    n->at = to;
    n->changed = V.paint = true;
    if (!n->edited) { n->edited = true; rvw_push(EV_CHANGE, n->id, NULL); }
}
static void rvw_slide_here(rvw_node *n) {
    float u = 0, v, knob = n->num[P_KNOB], room = n->show[L_BW] - 2 * n->num[P_PX] - knob;
    rvw_back(n, V.mx, V.my, &u, &v);
    if (room > 0) rvw_slide(n, n->lo + (n->hi - n->lo) * fminf(fmaxf((u - n->num[P_PX] - knob / 2) / room, 0), 1));
}
/* Arrow keys move a slider that was reached with Tab. */
static bool rvw_slide_key(const char *key) {
    rvw_node *n = V.focus;
    if (!n || n->kind != IS_SLIDER || !V.by_key) return false;
    double by = n->step > 0 ? n->step : (n->hi - n->lo) / 20;
    if (!strcmp(key, "left") || !strcmp(key, "down")) rvw_slide(n, n->at - by);
    else if (!strcmp(key, "right") || !strcmp(key, "up")) rvw_slide(n, n->at + by);
    else if (!strcmp(key, "home")) rvw_slide(n, n->lo);
    else if (!strcmp(key, "end")) rvw_slide(n, n->hi);
    else return false;
    if (n->want & V_BIT(EV_DROP)) rvw_push(EV_DROP, n->id, NULL);
    return true;
}
/* Takes hold of a scroll bar, if the pointer is on one. */
static bool rvw_bar(void) {
    rvw_node *n = rvw_pick(V.mx, V.my);
    float x, y;
    while (n && !(n->kind == IS_SCROLL && n->inner > 1)) n = n->up;
    if (!n || !rvw_back(n, V.mx, V.my, &x, &y) || x < n->show[L_BW] - 12) return false;
    float h = n->show[L_BH], bar = fmaxf(28, h * h / (h + n->inner)), at = (h - bar - 6) * n->scroll / n->inner + 3;
    V.bar = n;
    V.bar_at = y >= at && y <= at + bar ? y - at : bar / 2;
    return true;
}
static void rvw_bar_move(void) {
    rvw_node *n = V.bar;
    float x, y, h = n->show[L_BH], bar = fmaxf(28, h * h / (h + n->inner));
    if (!rvw_back(n, V.mx, V.my, &x, &y) || h - bar - 6 < 1) return;
    n->scroll = n->scroll_goal = fminf(fmaxf((y - V.bar_at - 3) / (h - bar - 6), 0), 1) * n->inner;
    n->changed = V.paint = true;
}
static rvw_node *rvw_press(void) {
    rvw_node *n = rvw_target(rvw_hover());
    V.active = n;
    V.moved = false;
    V.from_x = V.mx; V.from_y = V.my;
    if (n) n->changed = true;
    rvw_focus(n && rvw_clicks(n) ? n : NULL, false);
    if (n && n->kind == IS_SLIDER) rvw_slide_here(n);
    return n;
}
static void rvw_drag(void) {
    rvw_node *n = V.active;
    if (!n) return;
    if (n->kind == IS_SLIDER) { rvw_slide_here(n); return; }
    if (!(n->want & (V_BIT(EV_DRAG) | V_BIT(EV_DROP)))) return;
    float dx = V.mx - V.from_x, dy = V.my - V.from_y;
    /* A shaky click is still a click. */
    if (!V.moved && hypotf(dx, dy) < (rvw_clicks(n) || (n->want & V_BIT(EV_DOUBLE)) ? 4 * V.dpi : 1)) return;
    V.moved = true;
    V.from_x = V.mx; V.from_y = V.my;
    if (!(n->want & V_BIT(EV_DRAG))) return;
    /* A slow program gets one long move instead of falling behind. */
    rvw_event *e = &V.q[(V.q_tail + 63) & 63];
    if (V.q_head == V.q_tail || e->kind != EV_DRAG || e->id != n->id) {
        if (((V.q_tail + 1) & 63) == V.q_head) return;
        e = &V.q[V.q_tail];
        rvw_push(EV_DRAG, n->id, NULL);
    }
    e->x = V.mx; e->y = V.my; e->dx += dx; e->dy += dy;
}
#ifdef _WIN32
#define DOUBLE_CLICK GetDoubleClickTime()
#else
#define DOUBLE_CLICK 400
#endif
static void rvw_release(rvw_node *n) {
    if (!n) return;
    n->changed = true;
    if ((V.moved || n->kind == IS_SLIDER) && (n->want & V_BIT(EV_DROP))) rvw_push(EV_DROP, n->id, NULL);
    if (V.moved || !n->hot || !rvw_grabs(n)) return;
    if (rvw_clicks(n)) rvw_push(EV_CLICK, n->id, NULL);
    double now = rvw_now();
    if (V.last_click == n->id && now - V.last_time <= DOUBLE_CLICK) {
        if (n->want & V_BIT(EV_DOUBLE)) rvw_push(EV_DOUBLE, n->id, NULL);
        V.last_click = 0;
    } else { V.last_click = n->id; V.last_time = now; }
}
static void rvw_right(void) {
    rvw_node *n = rvw_hover();
    while (n && !((n->want & V_BIT(EV_RIGHT)) && !(n->num[P_OFF] > 0))) n = n->up;
    if (n) rvw_push(EV_RIGHT, n->id, NULL);
}
static void rvw_key_named(const char *base, bool ctrl, bool alt, bool shift) {
    char full[48];
    if (!*base) return;
    snprintf(full, sizeof full, "%s%s%s%s", ctrl ? "ctrl+" : "", alt ? "alt+" : "", shift ? "shift+" : "", base);
    if (!rvw_slide_key(full)) rvw_push(EV_KEY, 0, full);
}
#ifdef _WIN32
static void rvw_key(WPARAM k) {
    static const struct { int vk; const char *name; } names[] = {
        {VK_SPACE, "space"}, {VK_RETURN, "enter"}, {VK_ESCAPE, "escape"}, {VK_LEFT, "left"}, {VK_RIGHT, "right"}, {VK_UP, "up"},
        {VK_DOWN, "down"}, {VK_DELETE, "delete"}, {VK_BACK, "backspace"}, {VK_HOME, "home"}, {VK_END, "end"},
        {VK_PRIOR, "pageup"}, {VK_NEXT, "pagedown"},
        {VK_MEDIA_PLAY_PAUSE, "media_play"}, {VK_MEDIA_NEXT_TRACK, "media_next"}, {VK_MEDIA_PREV_TRACK, "media_previous"}, {VK_MEDIA_STOP, "media_stop"}};
    char base[16] = "";
    if ((k >= 'A' && k <= 'Z') || (k >= '0' && k <= '9')) snprintf(base, sizeof base, "%c", k >= 'A' ? (char)k + 32 : (char)k);
    if (k >= VK_F1 && k <= VK_F12) snprintf(base, sizeof base, "f%d", (int)(k - VK_F1 + 1));
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) if (names[i].vk == (int)k) snprintf(base, sizeof base, "%s", names[i].name);
    rvw_key_named(base, GetKeyState(VK_CONTROL) < 0, GetKeyState(VK_MENU) < 0, GetKeyState(VK_SHIFT) < 0);
}
#ifndef REV_INSPECT
static void rvu_name_typing(void);
#endif
static LRESULT CALLBACK rvw_edit_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
#ifndef REV_INSPECT
    if (msg == WM_GETOBJECT) rvu_name_typing();
#endif
    if (msg == WM_KEYDOWN && wp == VK_TAB) { rvw_tab(GetKeyState(VK_SHIFT) < 0); return 0; }
    if (msg == WM_KEYDOWN && wp == VK_ESCAPE) { rvw_focus(NULL, false); return 0; }
    if (msg == WM_KEYDOWN && wp == VK_RETURN && V.focus && (!V.edit_tall || GetKeyState(VK_CONTROL) < 0)) { rvw_push(EV_SUBMIT, V.focus->id, NULL); return 0; }
    if (msg == WM_KEYDOWN && wp == 'A' && GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0) { SendMessageW(w, EM_SETSEL, 0, -1); return 0; }
    /* Shortcuts the typing box has no use for belong to the app. */
    if (msg == WM_KEYDOWN && ((wp >= VK_F1 && wp <= VK_F12) || (GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0 &&
        ((wp >= '0' && wp <= '9') || (wp >= 'A' && wp <= 'Z' && !strchr("ACVXYZ", (int)wp)))))) { rvw_key(wp); return 0; }
    if (msg == WM_CHAR && (wp < 32 && wp != 3 && wp != 8 && wp != 22 && wp != 24 && wp != 25 && wp != 26 && wp != '\r')) return 0;
    if (msg == WM_CHAR && (wp == '\t' || (wp == '\r' && !V.edit_tall) || wp == '\n' || wp == 1 || wp == 27)) return 0;
    if (msg == WM_MOUSEWHEEL) {
        /* Scrolls its own lines first, then whatever it is in. */
        LRESULT was = SendMessageW(w, EM_GETFIRSTVISIBLELINE, 0, 0);
        if (V.edit_tall) SendMessageW(w, EM_LINESCROLL, 0, -GET_WHEEL_DELTA_WPARAM(wp) / 40);
        return V.edit_tall && was != SendMessageW(w, EM_GETFIRSTVISIBLELINE, 0, 0) ? 0 : SendMessageW(V.win, msg, wp, lp);
    }
    if (!V.frameless) return CallWindowProcW(V.edit_proc, w, msg, wp, lp);
    /* A frameless window has see-through pixels, and Windows' own text drawing
     * leaves such pixels behind. Paint off screen and make them solid. */
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        RECT r;
        uint32_t *bits = NULL;
        HDC dc = BeginPaint(w, &ps), mem = CreateCompatibleDC(NULL);
        GetClientRect(w, &r);
        BITMAPINFO info = {{sizeof(BITMAPINFOHEADER), max(1, r.right), -max(1, r.bottom), 1, 32}};
        HBITMAP b = CreateDIBSection(NULL, &info, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
        if (b) {
            HGDIOBJ old = SelectObject(mem, b);
            CallWindowProcW(V.edit_proc, w, WM_PRINTCLIENT, (WPARAM)mem, PRF_CLIENT | PRF_ERASEBKGND);
            GdiFlush();
            for (int i = 0; i < r.right * r.bottom; i++) bits[i] |= 0xff000000;
            BitBlt(dc, 0, 0, r.right, r.bottom, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old);
            DeleteObject(b);
        }
        DeleteDC(mem);
        EndPaint(w, &ps);
        return 0;
    }
    LRESULT out = CallWindowProcW(V.edit_proc, w, msg, wp, lp);
    if (msg == WM_CHAR || msg == WM_KEYDOWN || msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP || (msg == WM_MOUSEMOVE && (wp & MK_LBUTTON)) ||
        msg == WM_LBUTTONDBLCLK || msg == WM_SETFOCUS || msg == WM_KILLFOCUS || msg == WM_SETTEXT || msg == EM_SETSEL || msg == WM_PASTE || msg == WM_CUT || msg == WM_UNDO ||
        msg == EM_LINESCROLL || msg == WM_TIMER)
        RedrawWindow(w, NULL, NULL, RDW_INVALIDATE | RDW_UPDATENOW);
    return out;
}
#ifndef REV_INSPECT
/* REV_UIA */
#endif
#ifdef REV_LIVE
static void rvl_ask(void);
#endif
static LRESULT CALLBACK rvw_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (w != V.win) return DefWindowProcW(w, msg, wp, lp);
    switch (msg) {
#ifdef REV_LIVE
    case WM_APP + 77: rvl_ask(); return 0;
    case WM_APP + 78: fflush(stdout); TerminateProcess(GetCurrentProcess(), 0); return 0;
#endif
#ifndef REV_INSPECT
    case WM_GETOBJECT: if ((LONG)lp == -25) return rvu_asked(wp, lp); break;
#endif
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(w, &ps);
        RECT *q = &ps.rcPaint;
        if (V.root && V.root->area.r > 0 && V.bitmap && q->right > q->left && q->bottom > q->top) rvw_render(rvw_meet((rvw_area){q->left, q->top, q->right, q->bottom}, (rvw_area){0, 0, V.pw, V.ph}), dc);
        EndPaint(w, &ps);
        return 0;
    }
    case WM_DPICHANGED: {
        RECT *r = (RECT *)lp;
        V.dpi = LOWORD(wp) / 96.f;
        SetWindowPos(w, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_SIZE:
        if (wp == SIZE_MINIMIZED) return 0;
        V.maxed = wp == SIZE_MAXIMIZED;
        if (!V.shown) return 0;
        rvw_surface();
        V.instant = true;
        rvw_layout();
        V.instant = false;
        rvw_step(rvw_now());
        rvw_paint();
        V.again = true;
        return 0;
    case WM_GETMINMAXINFO:
        ((MINMAXINFO *)lp)->ptMinTrackSize = (POINT){(LONG)(320 * V.dpi), (LONG)(240 * V.dpi)};
        if (V.frameless) {
            /* Without this a maximized window would cover the taskbar. */
            MONITORINFO m = {sizeof m};
            GetMonitorInfoW(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST), &m);
            ((MINMAXINFO *)lp)->ptMaxPosition = (POINT){m.rcWork.left - m.rcMonitor.left, m.rcWork.top - m.rcMonitor.top};
            ((MINMAXINFO *)lp)->ptMaxSize = (POINT){m.rcWork.right - m.rcWork.left, m.rcWork.bottom - m.rcWork.top};
        }
        return 0;
    /* Windows runs its own message loop while the user drags the window. */
    case WM_ENTERSIZEMOVE: V.sizing = true; SetTimer(w, 1, 15, NULL); return 0;
    case WM_EXITSIZEMOVE: V.sizing = false; V.whole = V.again = true; KillTimer(w, 1); return 0;
    case WM_ACTIVATE: V.away = !LOWORD(wp); V.again = true; break;
    case WM_NCCALCSIZE: if (V.frameless && wp) return 0; break;
    case WM_NCPAINT: if (V.frameless) return 0; break;
    case WM_NCACTIVATE: if (V.frameless) return TRUE; break;
    case WM_NCHITTEST: {
        LRESULT at = DefWindowProcW(w, msg, wp, lp);
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ScreenToClient(w, &p);
        if (V.frameless && !V.maxed) {
            int e = (int)(6 * V.dpi), x = p.x < e ? 0 : p.x >= V.pw - e ? 2 : 1, y = p.y < e ? 0 : p.y >= V.ph - e ? 2 : 1;
            static const int edge[9] = {HTTOPLEFT, HTTOP, HTTOPRIGHT, HTLEFT, 0, HTRIGHT, HTBOTTOMLEFT, HTBOTTOM, HTBOTTOMRIGHT};
            if (edge[y * 3 + x]) return edge[y * 3 + x];
        }
        if ((at != HTCLIENT && !V.frameless) || !V.root) return at;
        for (rvw_node *n = rvw_pick((float)p.x, (float)p.y); n && !rvw_grabs(n); n = n->up) if (n->num[P_DRAG] > 0) return HTCAPTION;
        return HTCLIENT;
    }
    case WM_TIMER: if (rvw_step(rvw_now())) rvw_paint(); return 0;
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT track = {sizeof track, TME_LEAVE, w, 0};
        if (!V.inside) TrackMouseEvent(&track);
        V.inside = true;
        V.mx = (float)GET_X_LPARAM(lp); V.my = (float)GET_Y_LPARAM(lp);
        if (V.bar) { rvw_bar_move(); return 0; }
        rvw_hover();
        rvw_drag();
        return 0;
    }
    case WM_RBUTTONDOWN:
        V.inside = true;
        V.mx = (float)GET_X_LPARAM(lp); V.my = (float)GET_Y_LPARAM(lp);
        rvw_right();
        return 0;
    case WM_MOUSELEAVE: V.inside = false; rvw_hover(); return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT && (HWND)wp == w) {
            rvw_node *n = V.inside ? rvw_target(rvw_pick(V.mx, V.my)) : NULL;
            SetCursor(LoadCursorW(NULL, (LPCWSTR)(!n || !rvw_clicks(n) ? IDC_ARROW : n->kind == IS_FIELD ? IDC_IBEAM : IDC_HAND)));
            return TRUE;
        }
        break;
    case WM_LBUTTONDOWN: {
        V.inside = true;
        V.mx = (float)GET_X_LPARAM(lp); V.my = (float)GET_Y_LPARAM(lp);
        SetCapture(w);
        if (rvw_bar()) { rvw_bar_move(); return 0; }
        rvw_node *n = rvw_press();
        if (n && n->kind == IS_FIELD && V.edit) {
            POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            MapWindowPoints(w, V.edit, &p, 1);
            LRESULT at = SendMessageW(V.edit, EM_CHARFROMPOS, 0, MAKELPARAM(p.x, V.edit_tall ? p.y : 2));
            SendMessageW(V.edit, EM_SETSEL, LOWORD(at), LOWORD(at));
            V.active = NULL;
            ReleaseCapture();
        }
        rvw_aim();
        return 0;
    }
    case WM_LBUTTONUP: {
        if (V.bar) { V.bar = NULL; ReleaseCapture(); return 0; }
        rvw_node *n = V.active;
        V.active = NULL;
        ReleaseCapture();
        rvw_hover();
        rvw_release(n);
        rvw_aim();
        return 0;
    }
    case WM_CAPTURECHANGED:
        V.bar = NULL;
        if (V.active) {
            rvw_node *n = V.active;
            V.active = NULL;
            n->hot = false; /* it was taken away, so this is no click */
            rvw_release(n);
            rvw_aim();
        }
        return 0;
    case WM_MOUSEWHEEL: {
        rvw_node *n = rvw_pick(V.mx, V.my);
        while (n && !(n->kind == IS_SCROLL && n->inner > 0)) n = n->up;
        if (n) {
            n->scroll_goal = fminf(fmaxf(n->scroll_goal - GET_WHEEL_DELTA_WPARAM(wp) * .8f, 0), n->inner);
            n->changed = V.paint = true;
        }
        return 0;
    }
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        if (msg == WM_SYSKEYDOWN && (wp == VK_F4 || wp == VK_SPACE || wp == VK_MENU)) break;
        if (wp == VK_TAB) { rvw_tab(GetKeyState(VK_SHIFT) < 0); return 0; }
        if ((wp == VK_SPACE || wp == VK_RETURN) && V.focus && V.by_key && V.focus->kind != IS_SLIDER) {
            if (!(lp & 0x40000000)) rvw_push(EV_CLICK, V.focus->id, NULL);
            return 0;
        }
        rvw_key(wp);
        return 0;
    case WM_COMMAND:
        if (HIWORD(wp) == EN_CHANGE && V.focus && V.focus->kind == IS_FIELD && !V.sync) {
            rvw_node *n = V.focus;
            int len = GetWindowTextLengthW(V.edit);
            n->value = rvw_mem(n->value, (size_t)(len + 1) * sizeof(wchar_t));
            GetWindowTextW(V.edit, n->value, len + 1);
            wchar_t *o = n->value;
            for (wchar_t *c = o; *c; c++) if (*c != '\r') *o++ = *c;
            *o = 0;
            n->type_size = 0; n->changed = true;
            if (!n->edited) { n->edited = true; rvw_push(EV_CHANGE, n->id, NULL); }
        }
        return 0;
    case WM_CTLCOLOREDIT:
        if (V.focus) {
            /* Match what is already drawn beside the text, as the fill may be see-through. */
            float *s = rvw_color(V.focus);
            POINT p = {-2, 1};
            MapWindowPoints(V.edit, w, &p, 1);
            uint32_t c = rvw_peek(p.x, p.y);
            COLORREF bg = RGB(c >> 16 & 255, c >> 8 & 255, c & 255);
            SetTextColor((HDC)wp, RGB((int)(s[0] * 255), (int)(s[1] * 255), (int)(s[2] * 255)));
            SetBkColor((HDC)wp, bg);
            if (V.edit_brush) DeleteObject(V.edit_brush);
            V.edit_brush = CreateSolidBrush(bg);
            return (LRESULT)V.edit_brush;
        }
        break;
    case WM_CLOSE: V.closed = true; return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}
#elif !defined REV_INSPECT
/* REV_X11 */
#endif

#ifdef REV_INSPECT
/* `rev inspect`: no window appears and time is simulated, so the same steps
 * always give the same result. */
static char *rvw_script;
static double rvw_rest;
static bool rvw_labelled(rvw_node *n, const wchar_t *want) { return rvw_label(n) && !wcscmp(rvw_label(n), want); }
static int rvw_part(rvw_node *n, const wchar_t *want) {
    if (!wcscmp(n->text, want) || rvw_labelled(n, want) || (n->name && !wcscmp(n->name, want))) return 1;
    for (rvw_node *k = n->kid; k; k = k->next) if (rvw_part(k, want)) return 1;
    return 0;
}
static rvw_node *rvw_named(rvw_node *n, const wchar_t *want, bool click) {
    if (n->show[L_OPACITY] <= .01f) return NULL;
    for (rvw_node *k = n->kid; k; k = k->next) { rvw_node *f = rvw_named(k, want, click); if (f) return f; }
    return (click ? rvw_clicks(n) && rvw_part(n, want) : !wcscmp(n->text, want) || rvw_labelled(n, want) || (n->name && !wcscmp(n->name, want))) ? n : NULL;
}
static void rvw_print(rvw_node *n, int deep, float x, float y) {
    static const char *kinds[] = {"app", "column", "row", "stack", "grid", "scroll", "text", "button", "input", "canvas", "space", "image", "icon", "slider"};
    float *s = n->show, w = s[L_BW], h = s[L_BH];
    x += s[L_BX] + s[L_X]; y += s[L_BY] + s[L_Y];
    fprintf(stderr, "%*s%s", deep * 2, "", kinds[n->kind]);
    if (*n->text && n->kind && n->kind != IS_ICON) { rev_str u = rvw_utf8(n->text); fprintf(stderr, " \"%.*s\"", (int)rev_str_len(u), rev_str_ptr(&u)); rev_drop_str(&u); }
    if (n->value && *n->value) { rev_str u = rvw_utf8(n->value); fprintf(stderr, " = \"%.*s\"", (int)rev_str_len(u), rev_str_ptr(&u)); rev_drop_str(&u); }
    if (n->kind == IS_SLIDER) fprintf(stderr, " = %g", n->at);
    if (rvw_label(n)) { rev_str u = rvw_utf8(rvw_label(n)); fprintf(stderr, " label \"%.*s\"", (int)rev_str_len(u), rev_str_ptr(&u)); rev_drop_str(&u); }
    if (n->check) fprintf(stderr, n->check == 2 ? " checked" : " unchecked");
    fprintf(stderr, " at %.0f,%.0f size %.0fx%.0f", x, y, w, h);
    if (s[L_OPACITY] < .995f) fprintf(stderr, " opacity %.2f", s[L_OPACITY]);
    if (fabsf(s[L_SCALE] - 1) > .005f) fprintf(stderr, " scale %.2f", s[L_SCALE]);
    if (fabsf(s[L_ROTATE]) > .05f) fprintf(stderr, " rotate %.1f", s[L_ROTATE]);
    if (n->kind == IS_SCROLL && n->inner > 0) fprintf(stderr, " scrolls %.0f", n->inner);
    if (n->num[P_OFF] > 0) fprintf(stderr, " disabled");
    if (V.focus == n) fprintf(stderr, " focused");
    if (n->moving) fprintf(stderr, n->gone ? " leaving" : " moving");
    rvw_node *up = n->up;
    if (up && up->kind != IS_SCROLL && !(n->num[P_FLOAT] > 0) && (s[L_BX] < -.5f || s[L_BY] < -.5f || s[L_BX] + w > up->show[L_BW] + .5f || s[L_BY] + h > up->show[L_BH] + .5f))
        fprintf(stderr, " OVERFLOWS");
    if (rvw_acts(n)) { wchar_t name[16]; rvw_name(n, name, 16); if (!*name) fprintf(stderr, " UNNAMED"); }
    fprintf(stderr, "\n");
    for (rvw_node *k = n->kid; k; k = k->next) rvw_print(k, deep + 1, x, y - n->scroll);
    for (rvw_node *k = n->ghosts; k; k = k->next) rvw_print(k, deep + 1, x, y - n->scroll);
}
static void rvw_be32(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static void rvw_chunk(FILE *f, const char *tag, const uint8_t *data, uint32_t n) {
    uint8_t b[4];
    uint32_t crc = ~0u;
    rvw_be32(b, n); fwrite(b, 1, 4, f); fwrite(tag, 1, 4, f); fwrite(data, 1, n, f);
    for (uint32_t i = 0; i < n + 4; i++) {
        crc ^= i < 4 ? (uint8_t)tag[i] : data[i - 4];
        for (int k = 0; k < 8; k++) crc = crc >> 1 ^ (crc & 1 ? 0xedb88320u : 0);
    }
    rvw_be32(b, ~crc); fwrite(b, 1, 4, f);
}
static void rvw_shot(const char *path) {
    uint32_t row = (uint32_t)V.pw * 3 + 1, raw = row * (uint32_t)V.ph, a = 1, b = 0;
    uint8_t *z = rvw_mem(NULL, raw + (raw / 65535 + 1) * 5 + 6), *p = z, *line = rvw_mem(NULL, raw), head[13] = {0};
    for (int y = 0; y < V.ph; y++) {
        uint8_t *o = line + (size_t)row * y;
        *o++ = 0;
        for (int x = 0; x < V.pw; x++) { uint32_t c = V.bits[y * V.pw + x]; *o++ = c >> 16; *o++ = c >> 8; *o++ = c; }
    }
    *p++ = 0x78; *p++ = 1;
    for (uint32_t i = 0; i < raw;) {
        uint32_t n = raw - i > 65535 ? 65535 : raw - i;
        *p++ = i + n == raw; *p++ = n; *p++ = n >> 8; *p++ = ~n; *p++ = ~n >> 8;
        memcpy(p, line + i, n); p += n; i += n;
    }
    for (uint32_t i = 0; i < raw; i++) { a = (a + line[i]) % 65521; b = (b + a) % 65521; }
    rvw_be32(p, b << 16 | a); p += 4;
#ifdef _WIN32
    wchar_t wide[1024];
    MultiByteToWideChar(CP_UTF8, 0, path, -1, wide, 1024);
    FILE *f = _wfopen(wide, L"wb");
#else
    FILE *f = fopen(path, "wb");
#endif
    if (!f) { fprintf(stderr, "inspect: cannot write %s\n", path); exit(2); }
    rvw_be32(head, V.pw); rvw_be32(head + 4, V.ph); head[8] = 8; head[9] = 2;
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    rvw_chunk(f, "IHDR", head, 13); rvw_chunk(f, "IDAT", z, (uint32_t)(p - z)); rvw_chunk(f, "IEND", head, 0);
    fclose(f); free(z); free(line);
}
/* Runs the next step. False when there are none left. */
static bool rvw_next_step(void) {
    if (!rvw_script) { rvw_script = rev_env_text("REV_INSPECT_STEPS"); if (!rvw_script) rvw_script = _strdup(""); }
    static char *at;
    if (!at) at = rvw_script;
    if (!*at) return false;
    static int settle;
    if (!strncmp(at, "click", 5) || !strncmp(at, "hover", 5) || !strncmp(at, "right", 5) || !strncmp(at, "double", 6) || !strncmp(at, "drag", 4)) {
        /* Like a person, wait for things to stop moving before aiming at them. */
        for (rvw_node *n = V.all; n; n = n->all) if (n->moving && settle < 200) { settle++; rvw_rest = 16; return true; }
        settle = 0;
    }
    char *end = strchr(at, '\n');
    if (end) *end = 0;
    char *arg = strchr(at, ' ');
    if (arg) *arg++ = 0; else arg = "";
    wchar_t want[512];
#ifdef _WIN32
    MultiByteToWideChar(CP_UTF8, 0, arg, -1, want, 512);
#else
    want[rvo_wide(arg, (int)min(strlen(arg), 511), want)] = 0;
#endif
    rvw_rest = 0;
    if (!strcmp(at, "wait")) rvw_rest = atof(arg);
    if (!strcmp(at, "key") && !rvw_slide_key(arg)) rvw_push(EV_KEY, 0, arg);
    if (!strcmp(at, "tab")) rvw_tab(false);
    if (!strcmp(at, "click") || !strcmp(at, "hover")) {
        rvw_node *n = rvw_named(V.root, want, *at == 'c');
        if (!n) { fprintf(stderr, "inspect: nothing to %s is called \"%s\"\n", at, arg); rvw_print(V.root, 0, 0, 0); exit(2); }
        V.inside = true;
        V.mx = n->world._31 + (n->show[L_BW] * n->world._11 + n->show[L_BH] * n->world._21) / 2;
        V.my = n->world._32 + (n->show[L_BW] * n->world._12 + n->show[L_BH] * n->world._22) / 2;
        rvw_node *hit = rvw_hover();
        if (*at == 'c' ? rvw_target(hit) != n : !n->hot) { fprintf(stderr, "inspect: \"%s\" is covered or out of view\n", arg); exit(2); }
        if (*at == 'c') { rvw_focus(n, false); if (n->kind != IS_FIELD) rvw_push(EV_CLICK, n->id, NULL); }
    }
    if (!strcmp(at, "scroll")) {
        wchar_t *by = wcsrchr(want, '=');
        rvw_node *n = by ? (*by = 0, rvw_named(V.root, want, false)) : NULL;
        while (n && n->kind != IS_SCROLL) n = n->up;
        if (!n) { fprintf(stderr, "inspect: scrolling is written as name=distance, with something in a `scroll`\n"); exit(2); }
        n->scroll_goal = fminf(fmaxf(n->scroll_goal + (float)wcstod(by + 1, NULL), 0), n->inner);
        rvw_rest = 600;
    }
    bool right = !strcmp(at, "right-click"), twice = !strcmp(at, "double-click");
    if (right || twice || !strcmp(at, "drag")) {
        float dx = 0, dy = 0;
        wchar_t *by = right || twice ? NULL : wcsrchr(want, '=');
        if (by) { *by = 0; if (swscanf(by + 1, L"%f,%f", &dx, &dy) != 2) by = NULL; }
        if (!by && !right && !twice) { fprintf(stderr, "inspect: a drag is written as name=x,y\n"); exit(2); }
        rvw_node *n = rvw_named(V.root, want, false);
        if (!n) { fprintf(stderr, "inspect: nothing to %s is called \"%ls\"\n", at, want); rvw_print(V.root, 0, 0, 0); exit(2); }
        float w = n->show[L_BW], h = n->show[L_BH], x = w / 2;
        if (n->kind == IS_SLIDER && n->hi > n->lo) x = n->num[P_PX] + n->num[P_KNOB] / 2 + (float)((n->at - n->lo) / (n->hi - n->lo)) * (w - 2 * n->num[P_PX] - n->num[P_KNOB]);
        V.inside = true;
        V.mx = n->world._31 + x * n->world._11 + h / 2 * n->world._21;
        V.my = n->world._32 + x * n->world._12 + h / 2 * n->world._22;
        if (right) rvw_right();
        for (int i = 0; i < (right ? 0 : twice ? 2 : 1); i++) {
            rvw_node *held = rvw_press();
            V.mx += dx; V.my += dy;
            if (by) rvw_drag();
            V.active = NULL;
            rvw_hover();
            rvw_release(held);
        }
        rvw_aim();
    }
    if (!strcmp(at, "type")) {
        rvw_node *n = V.focus;
        if (!n || n->kind != IS_FIELD) { fprintf(stderr, "inspect: click an input before typing\n"); exit(2); }
        free(n->value);
        n->value = _wcsdup(want);
        for (wchar_t *c; rvw_tall(n) && (c = wcsstr(n->value, L"\\n"));) { *c = '\n'; memmove(c + 1, c + 2, (wcslen(c + 2) + 1) * sizeof *c); }
        n->type_size = 0; n->changed = true; n->edited = true;
        rvw_push(EV_CHANGE, n->id, NULL);
    }
    at = end ? end + 1 : at + strlen(at) + 1 + strlen(arg);
    if (!end) at = "";
    return true;
}
#endif

#ifdef REV_LIVE
/* REV_LIVE_IMPL */
#endif

/* ---- what the compiler calls ---- */
REV_API void rev_view_shut(int line, int col) {
    (void)line; (void)col;
    if (!V.open) return;
    V.run++;
    rvw_sweep();
#ifndef _WIN32
#ifndef REV_INSPECT
    x_shut();
    rvk_forget();
    free(K.past); free(K.cell);
    memset(&K, 0, sizeof K);
#endif
    free(V.floats);
    free(V.bits);
    rvt_end();
    rvp_end();
#else
#ifndef REV_INSPECT
    rvu_shut();
#endif
    if (V.edit) DestroyWindow(V.edit);
    HWND w = V.win;
    V.win = NULL;
    DestroyWindow(w);
    if (V.edit_font) DeleteObject(V.edit_font);
    if (V.edit_brush) DeleteObject(V.edit_brush);
    free(V.floats);
    rvt_end();
    rvp_end();
    if (V.dc) DeleteDC(V.dc);
    if (V.bitmap) DeleteObject(V.bitmap);
    if (V.timer) CloseHandle(V.timer);
#endif
    memset(&V, 0, sizeof V);
}
REV_API void rev_view_open(rev_str title, double w, double h, bool frame, int line, int col) {
    if (!(w >= 100 && w <= 16384 && h >= 100 && h <= 16384)) rev_panic("an app must be 100 to 16384 wide and high", line, col);
    rev_view_shut(line, col);
    V.dpi = 1;
    V.frameless = !frame;
#ifndef _WIN32
#ifdef REV_INSPECT
    const char *size = getenv("REV_INSPECT_SIZE");
    int iw, ih;
    if (size && sscanf(size, "%dx%d", &iw, &ih) == 2) { w = iw; h = ih; }
    V.win_w = (int)w; V.win_h = (int)h;
#else
    x_open(title, w, h, frame, line, col);
#endif
#else
#ifndef REV_INSPECT
    typedef BOOL(WINAPI *aware_fn)(HANDLE);
    typedef UINT(WINAPI *dpi_fn)(HWND);
    HMODULE user = GetModuleHandleW(L"user32.dll");
    aware_fn aware = (aware_fn)(void *)GetProcAddress(user, "SetProcessDpiAwarenessContext");
    dpi_fn dpi = (dpi_fn)(void *)GetProcAddress(user, "GetDpiForWindow");
    if (aware) aware((HANDLE)-4);
    BOOL moves = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &moves, 0);
    V.calm = !moves;
#endif
#if !defined REV_TYPES && !defined REV_INSPECT
    /* An app with nowhere to type has no use for Windows' text input service. */
    BOOL(WINAPI *still)(DWORD) = NULL;
    HMODULE imm = LoadLibraryW(L"imm32.dll");
    if (imm) still = (void *)GetProcAddress(imm, "ImmDisableIME");
    if (still) still(0);
#endif
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = rvw_proc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = L"REV_VIEW";
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    RegisterClassW(&wc);
    wchar_t *t = rvw_wide(title);
#ifdef REV_INSPECT
    const char *size = getenv("REV_INSPECT_SIZE");
    int iw, ih;
    if (size && sscanf(size, "%dx%d", &iw, &ih) == 2) { w = iw; h = ih; }
    V.win = CreateWindowExW(0, L"REV_VIEW", t, WS_POPUP, 0, 0, (int)w, (int)h, NULL, NULL, wc.hInstance, NULL);
#else
    DWORD kind = frame ? WS_OVERLAPPEDWINDOW : WS_POPUP | WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX;
    V.win = CreateWindowExW(0, L"REV_VIEW", t, kind | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, 400, 300, NULL, NULL, wc.hInstance, NULL);
#endif
    free(t);
    if (!V.win) rev_panic("window creation failed", line, col);
#ifndef REV_INSPECT
    if (dpi) V.dpi = dpi(V.win) / 96.f;
    RECT r = {0, 0, (LONG)(w * V.dpi), (LONG)(h * V.dpi)}, area;
    if (frame) AdjustWindowRectEx(&r, WS_OVERLAPPEDWINDOW, FALSE, 0);
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0);
    int ww = min(r.right - r.left, area.right - area.left), wh = min(r.bottom - r.top, area.bottom - area.top);
    SetWindowPos(V.win, NULL, (area.left + area.right - ww) / 2, (area.top + area.bottom - wh) / 2, ww, wh, SWP_NOZORDER | SWP_FRAMECHANGED);
    HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    typedef HRESULT(WINAPI *attr_fn)(HWND, DWORD, const void *, DWORD);
    attr_fn attr = dwm ? (attr_fn)(void *)GetProcAddress(dwm, "DwmSetWindowAttribute") : NULL;
    BOOL dark = TRUE;
    if (attr) attr(V.win, 20, &dark, sizeof dark);
    V.flush = dwm ? (void *)GetProcAddress(dwm, "DwmFlush") : NULL;
    if (!frame) {
        /* The app draws its own edge, so Windows should add neither corners, line nor shadow,
         * and should blend the window by its alpha channel. */
        struct { DWORD flags; BOOL on; HRGN area; BOOL max; } glass = {3, TRUE, CreateRectRgn(0, 0, -1, -1), FALSE};
        HRESULT(WINAPI *blur)(HWND, const void *) = dwm ? (void *)GetProcAddress(dwm, "DwmEnableBlurBehindWindow") : NULL;
        DWORD off = 1, none = 0xfffffffe;
        if (attr) { attr(V.win, 2, &off, 4); attr(V.win, 33, &off, 4); attr(V.win, 34, &none, 4); }
        if (blur) blur(V.win, &glass);
        DeleteObject(glass.area);
    }
    V.timer = CreateWaitableTimerExW(NULL, NULL, 2, TIMER_ALL_ACCESS);
    if (!V.timer) V.timer = CreateWaitableTimerW(NULL, FALSE, NULL);
    if (!V.timer) rev_panic("window creation failed", line, col);
#endif
    V.dc = CreateCompatibleDC(NULL);
#endif
    rvw_surface();
    V.begin = rvw_now();
    V.open = true;
#ifdef REV_LIVE
    L.ask_w = (float)w; L.ask_h = (float)h;
#endif
}
static void rvw_begin_run(void) {
    V.run++;
    V.live = V.again = false;
    V.top = NULL; V.style = 0;
    V.started = true;
    rvw_enter(IS_APP, 1, _wcsdup(L""));
    V.root = V.top;
}
REV_API bool rev_view_frame(int line, int col) {
    if (!V.open) rev_panic("the app is closed", line, col);
    V.top = NULL;
    if (V.started) {
        if (!V.dirty) rvw_sweep();
        if (V.dirty) {
            /* A handler changed something: describe the window again before showing it. */
            V.dirty = false;
            V.ev = (rvw_event){0};
            rvw_begin_run();
            return true;
        }
        rvw_layout();
#ifdef REV_LIVE
        rvl_scroll_back();
#endif
        rvw_step(rvw_now());
        rvw_hover();
        rvw_paint();
#ifndef REV_INSPECT
#ifdef _WIN32
        rvu_tell();
#endif
        if (!V.shown) {
            V.shown = true;
#ifdef REV_LIVE
            rvl_show();
#elif !defined _WIN32
            X.MapWindow(X.d, V.win);
#else
            ShowWindow(V.win, SW_SHOWDEFAULT);
            V.again = false;
#endif
        }
#endif
    }
    V.ev = (rvw_event){0};
    while (V.started) {
#if !defined _WIN32 && !defined REV_INSPECT
        x_events();
#elif !defined REV_INSPECT
        MSG msg;
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) V.closed = true;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
#endif
        if (V.closed) return false;
#if defined REV_LIVE && !defined REV_INSPECT
        if (rvl_waits()) continue;
#endif
        if (V.q_head != V.q_tail) {
            V.ev = V.q[V.q_head];
            V.q_head = (V.q_head + 1) & 63;
            break;
        }
        double now = rvw_now(), due = 1e300;
        bool fired = false;
        for (int i = 0; i < V.tick_len; i++) {
            rvw_ticker *t = &V.ticks[i];
            if (now >= t->due) {
                t->due = fmax(t->due + t->every, now);
                V.ev.kind = EV_TICK; V.ev.id = t->id;
                fired = true;
                break;
            }
            due = fmin(due, t->due);
        }
        if (fired || V.again) break;
#ifdef REV_INSPECT
        if (rvw_rest <= 0 && !rvw_next_step()) {
            char *shot = rev_env_text("REV_INSPECT_SHOT");
            rvw_step(now);
            rvw_paint();
            fflush(stdout);
#ifdef REV_LIVE
            rvl_save(L"");
#endif
            rvw_print(V.root, 0, 0, 0);
            if (shot) rvw_shot(shot);
            return false;
        }
        rvw_fake += 16;
        rvw_rest -= 16;
        rvw_step(rvw_fake);
        rvw_paint();
        if (V.live) break;
#else
#ifdef _WIN32
        bool hidden = IsIconic(V.win) || !IsWindowVisible(V.win);
#else
        bool hidden = X.hidden || !X.mapped;
        if (V.edit && !V.away && !hidden) {
            if (now >= K.blink) { K.dim = !K.dim; K.blink = now + 530; V.focus->changed = V.paint = true; V.next_frame = fmin(V.next_frame, now); }
            due = fmin(due, K.blink);
        }
#endif
        if (now >= V.next_frame && !hidden) {
            bool busy = rvw_step(now);
            if (busy || V.paint) rvw_paint();
            if (busy || V.live) {
                V.next_frame = fmax(V.next_frame + 1000.0 / 60, now + 4);
                if (V.live) break;
            }
        }
        if (V.next_frame > now && !hidden) due = fmin(due, V.next_frame);
#ifndef _WIN32
        x_wait(due < 1e299 ? fmax(due - now, 0) : -1);
#else
        if (due < 1e299) {
            LARGE_INTEGER t;
            t.QuadPart = -(LONGLONG)(fmax(due - now, 0) * 10000) - 1;
            SetWaitableTimer(V.timer, &t, 0, NULL, NULL, FALSE);
        }
        MsgWaitForMultipleObjectsEx(due < 1e299 ? 1 : 0, &V.timer, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
#endif
#endif
    }
    rvw_begin_run();
    return true;
}
static rvw_node *rvw_here(int line, int col) {
    if (!V.top) rev_panic("this view is not being shown by an app", line, col);
    return V.top;
}
REV_API int64_t rev_view_rows(int64_t count, double height, int line, int col) {
    rvw_node *n = rvw_here(line, col);
    if (n->kind != IS_SCROLL) rev_panic("`rows` belongs directly inside a `scroll`", line, col);
    if (n->row_run == V.run) rev_panic("a `scroll` can have one `rows`", line, col);
    if (count < 0 || count > 10000000 || !(height >= 1 && height <= 10000)) rev_panic("`rows` needs a count from 0 and a height from 1", line, col);
    n->row_run = V.run;
    n->row_count = count; n->row_h = (float)height; n->row_each = (float)height + n->num[P_GAP];
    /* A few more than can be seen, so that a short scroll needs nothing new. */
    rvw_rows_seen(n, 4, &n->row_from, &n->row_to);
    /* Stands for the rows before. It has one gap after it that is not part of them. */
    rvw_enter(IS_GAP, rvw_mix(n->id, 0x7230), _wcsdup(L""));
    V.top->num[P_GROW] = 0; V.top->num[P_COLS] = 1;
    V.top->num[P_H] = n->row_from * n->row_each - n->num[P_GAP]; V.top->set |= V_BIT(P_H);
    V.top = n;
    return n->row_from;
}
REV_API int64_t rev_view_rows_to(int line, int col) { return rvw_here(line, col)->row_to; }
REV_API void rev_view_row(int64_t i, int line, int col) { rvw_here(line, col)->row_now = i + 1; }
REV_API void rev_view_rows_end(int line, int col) {
    rvw_node *n = rvw_here(line, col);
    n->row_now = 0;
    rvw_enter(IS_GAP, rvw_mix(n->id, 0x7231), _wcsdup(L""));
    V.top->num[P_GROW] = 0;
    V.top->num[P_H] = (n->row_count - n->row_to) * n->row_each - n->num[P_GAP]; V.top->set |= V_BIT(P_H);
    V.top = n;
}
REV_API void rev_view_begin(int64_t kind, int64_t site, rev_str key, rev_str text, int line, int col) {
    uint64_t id = rvw_mix(rvw_here(line, col)->id, (uint64_t)site + 2);
    float tall = V.top->row_now ? V.top->row_h : 0;
    if (tall) id = rvw_mix(id, (uint64_t)V.top->row_now + 0x100000);
    const char *k = rev_str_ptr(&key);
    for (int64_t i = 0; i < rev_str_len(key); i++) id = rvw_mix(id, (uint8_t)k[i] + 300u);
    rvw_enter((int)kind, id, rvw_wide(text));
    if (tall) { V.top->num[P_H] = tall; V.top->set |= V_BIT(P_H); }
#ifdef REV_INSPECT
    free(V.top->name);
    V.top->name = rev_str_len(key) ? rvw_wide(key) : NULL;
#endif
}
REV_API void rev_view_end(int line, int col) { V.top = rvw_here(line, col)->up; }
REV_API void rev_view_style(int64_t s, int line, int col) {
    rvw_node *n = rvw_here(line, col);
    V.style = (int)s;
    if (s && !n->style[s]) { n->style[s] = rvw_mem(NULL, sizeof(rvw_look)); n->style[s]->set = 0; }
    if (s == ST_LOOP) { n->loop_time = 1000; n->loop_ease = 1; n->loop_back = true; }
}
static rvw_look *rvw_look_of(rvw_node *n) { return V.style ? n->style[V.style] : &n->base; }
REV_API void rev_view_num(int64_t p, double x, int line, int col) {
    rvw_node *n = rvw_here(line, col);
    if (!isfinite(x) || fabs(x) > 1e6) rev_panic("a UI property must be a normal number", line, col);
    float v = (float)x;
    if (p >= 32) {
        if (p == 32 + L_BORDER || p == 32 + L_SHADOW || p == 32 + L_RADIUS) v = fmaxf(v, 0);
        rvw_look *l = rvw_look_of(n);
        l->v[p - 32] = v;
        l->set |= V_BIT(p - 32);
        return;
    }
    if (V.style == ST_LOOP) {
        if (p == P_TIME) { if (v < 1) rev_panic("a loop needs a time of at least 1", line, col); n->loop_time = v; }
        if (p == P_EASE) n->loop_ease = (int)v;
        return;
    }
    if (p != P_DELAY && p != P_SPACING && p != P_ANGLE && v < 0) rev_panic("a size or time cannot be negative", line, col);
    if (p == P_SIZE && (v < 1 || v > 1000)) rev_panic("text size must be 1 to 1000", line, col);
    if (p == P_WEIGHT && (v < 1 || v > 999)) rev_panic("text weight must be 1 to 999", line, col);
    if (p == P_PAD) { n->num[P_PX] = n->num[P_PY] = v; return; }
    n->num[p] = v;
    n->set |= V_BIT(p);
}
REV_API void rev_view_color(int64_t p, int64_t c, int line, int col) {
    static const int slot[] = {L_FILL, L_TO, L_COLOR, L_EDGE, L_DARK};
    if (c < -1 || c > 0xffffffffLL) rev_panic("a color is 0xRRGGBB, 0xAARRGGBB or -1 for none", line, col);
    rvw_look *l = rvw_look_of(rvw_here(line, col));
    if (c < 0) memset(l->v + slot[p - 40], 0, 16);
    else rvw_rgb(l->v + slot[p - 40], (uint32_t)c);
    l->set |= 15u << slot[p - 40];
}
REV_API void rev_view_flag(int64_t p, bool on, int line, int col) {
    rvw_node *n = rvw_here(line, col);
    if (p == 99) n->check = 1 + on;
    else if (p == P_BACK) n->loop_back = on;
    else n->num[p] = on;
    if (p == P_LIVE && on) V.live = true;
}
REV_API void rev_view_word(int64_t which, rev_str s, int line, int col) {
    rvw_node *n = rvw_here(line, col);
    wchar_t *w = rvw_wide(s);
    n->word_set |= 1 << which;
    if (n->word[which] && !wcscmp(n->word[which], w)) { free(w); return; }
    free(n->word[which]);
    n->word[which] = w;
    n->changed = true;
}
REV_API bool rev_view_event(int64_t kind, rev_str key, int line, int col) {
    rvw_node *n = rvw_here(line, col);
    n->want |= V_BIT(kind);
    if (V.ev.kind != kind) return false;
    if (kind == EV_KEY ? (int64_t)strlen(V.ev.key) != rev_str_len(key) || memcmp(V.ev.key, rev_str_ptr(&key), strlen(V.ev.key)) : V.ev.id != n->id) return false;
    V.dirty = true;
    return true;
}
REV_API bool rev_view_tick(int64_t site, double ms, int line, int col) {
    uint64_t id = rvw_mix(rvw_here(line, col)->id, (uint64_t)site + 7);
    if (!(ms >= 1 && ms <= 1e9)) rev_panic("a tick needs at least 1 millisecond", line, col);
    rvw_ticker *t = NULL;
    for (int i = 0; i < V.tick_len; i++) if (V.ticks[i].id == id) t = &V.ticks[i];
    if (!t) {
        if (V.tick_len == 64) rev_panic("too many ticks at once", line, col);
        t = &V.ticks[V.tick_len++];
        t->id = id; t->due = rvw_now() + ms;
    }
    t->run = V.run; t->every = ms;
    if (V.ev.kind != EV_TICK || V.ev.id != id) return false;
    V.dirty = true;
    return true;
}
/* The typed text if the user changed it, else what the program holds. */
REV_API rev_str rev_view_input(rev_str now, int line, int col) {
    rvw_node *n = rvw_here(line, col);
    if (n->edited) {
        n->edited = false;
        V.dirty = true;
        return rvw_utf8(n->value);
    }
    wchar_t *w = rvw_wide(now);
    if (!n->value || wcscmp(w, n->value)) {
        free(n->value);
        n->value = w;
        n->type_size = 0; n->changed = true;
#ifndef _WIN32
#ifndef REV_INSPECT
        if (V.focus == n && V.edit) { rvk_forget(); rvk_go((int)wcslen(w), false); }
#endif
#else
        if (V.focus == n && V.edit) {
            rvw_edit_put(w);
            SendMessageW(V.edit, EM_SETSEL, 0x7fffffff, -1);
        }
#endif
    } else free(w);
    return rev_copy(rev_str_ptr(&now), rev_str_len(now));
}
static double rvw_slider(double now, double lo, double hi, double step, int line, int col) {
    rvw_node *n = rvw_here(line, col);
    if (!isfinite(lo) || !isfinite(hi) || !(lo <= hi)) rev_panic("a slider needs a `min` that is not above its `max`", line, col);
    if (!(step >= 0)) rev_panic("a slider's step cannot be negative", line, col);
    n->lo = lo; n->hi = hi; n->step = step;
    if (n->edited) { n->edited = false; V.dirty = true; return fmin(fmax(n->at, lo), hi); }
    /* While it is held the user decides, whatever the program does meanwhile. */
    double at = V.active == n ? n->at : isfinite(now) ? now : lo;
    at = fmin(fmax(at, lo), hi);
    if (at != n->at) { n->at = at; n->changed = true; }
    return V.active == n ? at : now;
}
REV_API double rev_view_slide(double now, double lo, double hi, double step, int line, int col) { return rvw_slider(now, lo, hi, step, line, col); }
REV_API int64_t rev_view_slide_int(int64_t now, double lo, double hi, double step, int line, int col) {
    if (fabs(lo) > 9e15 || fabs(hi) > 9e15) rev_panic("a slider's range is too large", line, col);
    double v = rvw_slider((double)now, lo, hi, step > 0 ? step : 1, line, col);
    return v == (double)now ? now : llround(v);
}
/* Where the pointer is, or was when the event being handled happened. */
static double rvw_pointer(bool down, int line, int col) {
    rvw_node *n = rvw_here(line, col);
    float u = 0, v = 0;
    bool past = V.ev.kind && V.ev.kind != EV_TICK;
    rvw_back(n, past ? V.ev.x : V.mx, past ? V.ev.y : V.my, &u, &v);
    return down ? v : u;
}
REV_API double rev_pointer_x(int line, int col) { return rvw_pointer(false, line, col); }
REV_API double rev_pointer_y(int line, int col) { return rvw_pointer(true, line, col); }
REV_API double rev_app_pointer_x(int line, int col) { (void)line; (void)col; return V.open ? (V.ev.kind && V.ev.kind != EV_TICK ? V.ev.x : V.mx) / V.dpi : 0; }
REV_API double rev_app_pointer_y(int line, int col) { (void)line; (void)col; return V.open ? (V.ev.kind && V.ev.kind != EV_TICK ? V.ev.y : V.my) / V.dpi : 0; }
REV_API double rev_drag_x(int line, int col) { (void)line; (void)col; return V.open ? V.ev.dx / V.dpi : 0; }
REV_API double rev_drag_y(int line, int col) { (void)line; (void)col; return V.open ? V.ev.dy / V.dpi : 0; }
REV_API void rev_view_draw(int64_t kind, double a, double b, double c, double d, double e, double f, double width, int64_t color, int line, int col) {
    rvw_node *n = rvw_here(line, col);
    double p[7] = {a, b, c, d, e, f, width};
    if (n->shape_len == n->shape_cap) {
        n->shape_cap = n->shape_cap ? n->shape_cap * 2 : 32;
        n->shapes = rvw_mem(n->shapes, (size_t)n->shape_cap * sizeof *n->shapes);
    }
    rvw_shape *s = &n->shapes[n->shape_len++];
    n->changed = true;
    s->kind = (int)kind;
    for (int i = 0; i < 7; i++) {
        if (!isfinite(p[i]) || fabs(p[i]) > 1e6) rev_panic("invalid drawing coordinate", line, col);
        s->p[i] = (float)p[i];
    }
    if (color < 0 || color > 0xffffffffLL) rev_panic("a color is 0xRRGGBB or 0xAARRGGBB", line, col);
    s->color = (uint32_t)color;
}
REV_API double rev_app_width(int line, int col) { (void)line; (void)col; return V.open ? V.pw / V.dpi : 0; }
REV_API double rev_app_height(int line, int col) { (void)line; (void)col; return V.open ? V.ph / V.dpi : 0; }
REV_API double rev_app_time(int line, int col) { (void)line; (void)col; return V.open ? (rvw_now() - V.begin) / 1000 : 0; }
REV_API void rev_app_close(int line, int col) { (void)line; (void)col; V.closed = true; }
REV_API bool rev_app_maximized(int line, int col) { (void)line; (void)col; return V.maxed; }
REV_API bool rev_app_focused(int line, int col) { (void)line; (void)col; return !V.away; }
REV_API void rev_app_minimize(int line, int col) {
    (void)line; (void)col;
#if !defined _WIN32 && !defined REV_INSPECT
    if (V.open) X.IconifyWindow(X.d, V.win, X.screen);
#elif !defined REV_INSPECT
    if (V.open) ShowWindow(V.win, SW_MINIMIZE);
#endif
}
REV_API void rev_app_maximize(int line, int col) {
    (void)line; (void)col;
#if !defined _WIN32 && !defined REV_INSPECT
    if (V.open) x_maximize();
#elif !defined REV_INSPECT
    if (V.open) ShowWindow(V.win, IsZoomed(V.win) ? SW_RESTORE : SW_MAXIMIZE);
#endif
}
