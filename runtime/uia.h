/* Screen readers and other assistive programs, through Windows' UI Automation.
 * Nothing here runs until such a program asks about the window. All calls then
 * arrive on the thread of the window, between two runs of the app.
 *
 * What they are told about is not every node, but what a person would name: text,
 * controls, scrolls and labelled groups. The typing box of a focused `input` is a
 * window of its own that Windows describes; it only gets its name from here,
 * as replacing more would take its text away from them. */
enum { U_SIMPLE, U_FRAGMENT, U_ROOT, U_INVOKE, U_TOGGLE, U_VALUE, U_RANGE, U_SHOW, U_SCROLL, U_FACES };
#define U_GONE ((HRESULT)0x80040201)
#define U_OFF ((HRESULT)0x80040200)
/* A COM object with one face per interface. It names a node, which may be gone. */
typedef struct { const void *const *vt; struct rvu_el *el; } rvu_face;
typedef struct rvu_el { rvu_face face[U_FACES]; uint64_t id; LONG refs; } rvu_el;
typedef struct { rvw_node *n; int up; } rvu_item;
typedef struct { double x, y, w, h; } rvu_box;
static struct {
    bool on, tried;
    LRESULT(WINAPI *give)(HWND, WPARAM, LPARAM, void *);
    HRESULT(WINAPI *host)(HWND, void **);
    BOOL(WINAPI *listening)(void);
    HRESULT(WINAPI *event)(void *, int);
    HRESULT(WINAPI *changed)(void *, int, VARIANT, VARIANT);
    HRESULT(WINAPI *structure)(void *, int, int *, int);
    BSTR(WINAPI *text)(const OLECHAR *);
    void(WINAPI *free_text)(BSTR);
    SAFEARRAY *(WINAPI *array)(VARTYPE, LONG, ULONG);
    HRESULT(WINAPI *put)(SAFEARRAY *, LONG *, void *);
    HRESULT(WINAPI *make)(const GUID *, void *, DWORD, const GUID *, void **);
    struct rvu_props { HRESULT(WINAPI **vt)(void *, HWND, DWORD, DWORD, GUID, const wchar_t *); } *props;
    rvu_item *list;
    int len, cap;
    uint64_t tree, focus, name, value;
} U;

static bool rvu_typing(rvw_node *n) { return V.edit && V.focus == n && n->kind == IS_FIELD; }
static bool rvu_real(rvw_node *n, bool inside) {
    if (n->kind == IS_APP || rvu_typing(n)) return false;
    if (rvw_acts(n)) return true;
    if (inside) return false;
    return n->kind == IS_SCROLL || (n->kind == IS_TEXT && *n->text) || rvw_label(n);
}
static void rvu_walk(rvw_node *n, int up, bool inside) {
    for (rvw_node *k = n->kid; k; k = k->next) {
        if (k->gone || k->aim[L_OPACITY] <= .01f) continue;
        int at = up;
        if (rvu_real(k, inside)) {
            if (U.len == U.cap) U.list = rvw_mem(U.list, (size_t)(U.cap = U.cap ? U.cap * 2 : 64) * sizeof *U.list);
            at = U.len;
            U.list[U.len++] = (rvu_item){k, up};
        }
        rvu_walk(k, at, inside || (at != up && rvw_acts(k)));
    }
}
/* All that can be named now, in reading order. The window itself is -1. */
static void rvu_look(void) {
    U.len = 0;
    if (V.open && V.root && !V.top) rvu_walk(V.root, -1, false);
}
static int rvu_at(rvw_node *n) {
    for (int i = 0; i < U.len; i++) if (U.list[i].n == n) return i;
    return -2;
}
/* The node of an object, or NULL if it is not shown any more. */
static rvw_node *rvu_node(rvu_el *e) {
    if (!V.open || V.top || !V.root) return NULL;
    return e->id == V.root->id ? V.root : rvw_find(e->id);
}
static void *rvu_make(rvw_node *n, int face);
static HRESULT rvu_give(int at, void **out) {
    *out = at < -1 ? NULL : rvu_make(at < 0 ? V.root : U.list[at].n, U_FRAGMENT);
    return S_OK;
}
#define U_NODE rvw_node *n = rvu_node(f->el); if (!n) return U_GONE

/* ---- every object ---- */
static const GUID rvu_ids[U_FACES] = {
    {0xd6dd68d1, 0x86fd, 0x4332, {0x86, 0x66, 0x9a, 0xbe, 0xde, 0xa2, 0xd2, 0x4c}}, {0xf7063da8, 0x8359, 0x439c, {0x92, 0x97, 0xbb, 0xc5, 0x29, 0x9a, 0x7d, 0x87}},
    {0x620ce2a5, 0xab8f, 0x40a9, {0x86, 0xcb, 0xde, 0x3c, 0x75, 0x59, 0x9b, 0x58}}, {0x54fcb24b, 0xe18e, 0x47a2, {0xb4, 0xd3, 0xec, 0xcb, 0xe7, 0x75, 0x99, 0xa2}},
    {0x56d00bd0, 0xc4f4, 0x433c, {0xa8, 0x36, 0x1a, 0x52, 0xa5, 0x7e, 0x08, 0x92}}, {0xc7935180, 0x6fb3, 0x4201, {0xb1, 0x74, 0x7d, 0xf7, 0x3a, 0xdb, 0xf6, 0x4a}},
    {0x36dc7aef, 0x33e6, 0x4691, {0xaf, 0xe1, 0x2b, 0xe7, 0x27, 0x4b, 0x3d, 0x33}}, {0x2360c714, 0x4bf1, 0x4b26, {0xba, 0x65, 0x9b, 0x21, 0x31, 0x61, 0x27, 0xeb}},
    {0xb38b8077, 0x1fc3, 0x42a5, {0x8c, 0xae, 0xd4, 0x0c, 0x22, 0x15, 0x05, 0x5a}}};
static bool rvu_has(rvu_el *e, int face) {
    if (face == U_SIMPLE || face == U_FRAGMENT) return true;
    if (e->id == 1 || face == U_ROOT) return e->id == 1 && face == U_ROOT;
    rvw_node *n = rvu_node(e);
    if (!n) return false;
    if (face == U_SHOW) return true;
    if (face == U_SCROLL) return n->kind == IS_SCROLL;
    if (face == U_RANGE) return n->kind == IS_SLIDER;
    if (face == U_VALUE) return n->kind == IS_FIELD;
    bool press = rvw_acts(n) && n->kind != IS_SLIDER && n->kind != IS_FIELD;
    return press && (face == U_TOGGLE) == (n->check > 0);
}
static HRESULT WINAPI rvu_query(rvu_face *f, const GUID *id, void **out) {
    static const GUID unknown = {0, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
    *out = NULL;
    int face = memcmp(id, &unknown, sizeof unknown) ? -1 : U_SIMPLE;
    for (int i = 0; i < U_FACES; i++) if (!memcmp(id, &rvu_ids[i], sizeof *id)) face = i;
    if (face < 0 || !rvu_has(f->el, face)) return E_NOINTERFACE;
    InterlockedIncrement(&f->el->refs);
    *out = &f->el->face[face];
    return S_OK;
}
static ULONG WINAPI rvu_keep(rvu_face *f) { return (ULONG)InterlockedIncrement(&f->el->refs); }
static ULONG WINAPI rvu_drop(rvu_face *f) {
    LONG left = InterlockedDecrement(&f->el->refs);
    if (!left) free(f->el);
    return (ULONG)left;
}

/* ---- what it is ---- */
static HRESULT WINAPI rvu_options(rvu_face *f, int *out) { (void)f; *out = 0x22; return S_OK; }
static HRESULT WINAPI rvu_pattern(rvu_face *f, int id, void **out) {
    static const struct { int id, face; } all[] = {{10000, U_INVOKE}, {10015, U_TOGGLE}, {10002, U_VALUE}, {10003, U_RANGE}, {10017, U_SHOW}, {10004, U_SCROLL}};
    *out = NULL;
    for (size_t i = 0; i < sizeof all / sizeof *all; i++) if (all[i].id == id && rvu_has(f->el, all[i].face)) {
        InterlockedIncrement(&f->el->refs);
        *out = &f->el->face[all[i].face];
    }
    return S_OK;
}
static rvu_box rvu_rect(rvw_node *n) {
    float l = 1e9f, t = 1e9f, r = -1e9f, b = -1e9f;
    rvp_mat m = n->world;
    for (int i = 0; i < 4; i++) {
        float x = i & 1 ? n->show[L_BW] : 0, y = i & 2 ? n->show[L_BH] : 0;
        float px = x * m._11 + y * m._21 + m._31, py = x * m._12 + y * m._22 + m._32;
        l = fminf(l, px); r = fmaxf(r, px); t = fminf(t, py); b = fmaxf(b, py);
    }
    return (rvu_box){l, t, r - l, b - t};
}
static bool rvu_hidden(rvw_node *n) {
    rvu_box a = rvu_rect(n);
    rvw_area now = rvw_meet((rvw_area){(float)a.x, (float)a.y, (float)(a.x + a.w), (float)(a.y + a.h)}, (rvw_area){0, 0, (float)V.pw, (float)V.ph});
    for (rvw_node *k = n, *u = n->up; u && !(k->num[P_FLOAT] > 0); k = u, u = u->up) if (u->kind == IS_SCROLL) {
        a = rvu_rect(u);
        now = rvw_meet(now, (rvw_area){(float)a.x, (float)a.y, (float)(a.x + a.w), (float)(a.y + a.h)});
    }
    return now.r <= now.l || now.b <= now.t;
}
static int rvu_type(rvw_node *n) {
    if (n->kind == IS_FIELD) return 50004;
    if (n->kind == IS_SLIDER) return 50015;
    if (rvw_acts(n)) return n->check ? 50002 : 50000;
    if (n->kind == IS_TEXT) return 50020;
    if (n->kind == IS_IMAGE || n->kind == IS_ICON || n->kind == IS_CANVAS) return 50006;
    return n->kind == IS_SCROLL ? 50033 : 50026;
}
static HRESULT WINAPI rvu_property(rvu_face *f, int id, VARIANT *out) {
    memset(out, 0, sizeof *out);
    U_NODE;
    if (id == 30024) { out->vt = VT_BSTR; out->bstrVal = U.text(L"REV"); return S_OK; }
    if (n == V.root) return S_OK; /* Windows knows about the window. */
    if (id == 30005) {
        wchar_t name[512];
        rvw_name(n, name, 512);
        if (*name) { out->vt = VT_BSTR; out->bstrVal = U.text(name); }
        return S_OK;
    }
    if (id == 30013 && n->kind == IS_FIELD && rvw_label(n) && *n->text) { out->vt = VT_BSTR; out->bstrVal = U.text(n->text); return S_OK; }
    if (id == 30003) { out->vt = VT_I4; out->lVal = rvu_type(n); return S_OK; }
    bool yes;
    if (id == 30008) yes = V.focus == n && !V.away;
    else if (id == 30009) yes = rvw_clicks(n);
    else if (id == 30010) yes = !(n->num[P_OFF] > 0);
    else if (id == 30016 || id == 30017) yes = true;
    else if (id == 30022) yes = rvu_hidden(n);
    else return S_OK;
    out->vt = VT_BOOL; out->boolVal = yes ? VARIANT_TRUE : VARIANT_FALSE;
    return S_OK;
}
static HRESULT WINAPI rvu_window(rvu_face *f, void **out) {
    *out = NULL;
    if (!V.open) return U_GONE;
    return f->el->id == 1 ? U.host(V.win, out) : S_OK;
}

/* ---- where it is ---- */
static HRESULT WINAPI rvu_go(rvu_face *f, int where, void **out) {
    *out = NULL;
    U_NODE;
    rvu_look();
    int me = n == V.root ? -1 : rvu_at(n), found = -2;
    if (me == -2) return S_OK;
    if (where == 0) return me < 0 ? S_OK : rvu_give(U.list[me].up, out);
    int up = where > 2 ? me : me < 0 ? -2 : U.list[me].up;
    for (int i = 0; i < U.len; i++) if (U.list[i].up == up) {
        if (where == 1 && i <= me) continue;
        if (where == 2 && i >= me) break;
        found = i;
        if (where == 1 || where == 3) break;
    }
    return rvu_give(found, out);
}
static HRESULT WINAPI rvu_runtime(rvu_face *f, SAFEARRAY **out) {
    *out = NULL;
    if (f->el->id == 1) return S_OK;
    int id[3] = {3, (int)(uint32_t)f->el->id, (int)(uint32_t)(f->el->id >> 32)};
    if (!(*out = U.array(VT_I4, 0, 3))) return E_OUTOFMEMORY;
    for (LONG i = 0; i < 3; i++) U.put(*out, &i, &id[i]);
    return S_OK;
}
static HRESULT WINAPI rvu_bounds(rvu_face *f, rvu_box *out) {
    *out = (rvu_box){0};
    U_NODE;
    POINT p = {0, 0};
    ClientToScreen(V.win, &p);
    if (n == V.root) return S_OK;
    *out = rvu_rect(n);
    out->x += p.x; out->y += p.y;
    return S_OK;
}
static HRESULT WINAPI rvu_none(rvu_face *f, void **out) { (void)f; *out = NULL; return S_OK; }
static HRESULT WINAPI rvu_take(rvu_face *f) {
    U_NODE;
    if (n == V.root || !rvw_clicks(n)) return S_OK;
    SetFocus(V.win);
    rvw_reveal(n);
    rvw_focus(n, true);
    return S_OK;
}
static HRESULT WINAPI rvu_top(rvu_face *f, void **out) {
    (void)f;
    *out = V.open && V.root ? rvu_make(V.root, U_ROOT) : NULL;
    return *out ? S_OK : U_GONE;
}
static HRESULT WINAPI rvu_point(rvu_face *f, double x, double y, void **out) {
    *out = NULL;
    U_NODE;
    POINT p = {(LONG)x, (LONG)y};
    ScreenToClient(V.win, &p);
    rvu_look();
    int at = -2;
    for (n = rvw_pick((float)p.x, (float)p.y); n && at < 0; n = n->up) at = rvu_at(n);
    return rvu_give(at < 0 ? -1 : at, out);
}
static HRESULT WINAPI rvu_focused(rvu_face *f, void **out) {
    *out = NULL;
    U_NODE;
    (void)n;
    rvu_look();
    return V.focus ? rvu_give(rvu_at(V.focus), out) : S_OK;
}

/* ---- what it does ---- */
static HRESULT WINAPI rvu_click(rvu_face *f) {
    U_NODE;
    if (n->num[P_OFF] > 0) return U_OFF;
    rvw_push(EV_CLICK, n->id, NULL);
    return S_OK;
}
static HRESULT WINAPI rvu_checked(rvu_face *f, int *out) { *out = 0; U_NODE; *out = n->check == 2; return S_OK; }
static HRESULT WINAPI rvu_write(rvu_face *f, const wchar_t *text) {
    U_NODE;
    if (n->num[P_OFF] > 0) return U_OFF;
    free(n->value);
    n->value = _wcsdup(text ? text : L"");
    n->type_size = 0; n->changed = true;
    if (V.edit && V.focus == n) rvw_edit_put(n->value);
    if (!n->edited) { n->edited = true; rvw_push(EV_CHANGE, n->id, NULL); }
    return S_OK;
}
static HRESULT WINAPI rvu_read(rvu_face *f, BSTR *out) { *out = NULL; U_NODE; *out = U.text(n->value ? n->value : L""); return S_OK; }
static HRESULT WINAPI rvu_fixed(rvu_face *f, BOOL *out) { *out = TRUE; U_NODE; *out = n->num[P_OFF] > 0; return S_OK; }
static HRESULT WINAPI rvu_slide(rvu_face *f, double to) {
    U_NODE;
    if (n->num[P_OFF] > 0) return U_OFF;
    if (!(to >= n->lo && to <= n->hi)) return E_INVALIDARG;
    rvw_slide(n, to);
    if (n->want & V_BIT(EV_DROP)) rvw_push(EV_DROP, n->id, NULL);
    return S_OK;
}
static HRESULT WINAPI rvu_now(rvu_face *f, double *out) { *out = 0; U_NODE; *out = n->at; return S_OK; }
static HRESULT WINAPI rvu_most(rvu_face *f, double *out) { *out = 0; U_NODE; *out = n->hi; return S_OK; }
static HRESULT WINAPI rvu_least(rvu_face *f, double *out) { *out = 0; U_NODE; *out = n->lo; return S_OK; }
static HRESULT WINAPI rvu_leap(rvu_face *f, double *out) { *out = 0; U_NODE; *out = (n->hi - n->lo) / 5; return S_OK; }
static HRESULT WINAPI rvu_nudge(rvu_face *f, double *out) { *out = 0; U_NODE; *out = n->step > 0 ? n->step : (n->hi - n->lo) / 20; return S_OK; }
static HRESULT WINAPI rvu_show(rvu_face *f) { U_NODE; rvw_reveal(n); V.paint = true; return S_OK; }
static void rvu_scroll_to(rvw_node *n, float to) {
    n->scroll_goal = fminf(fmaxf(to, 0), n->inner);
    n->changed = V.paint = true;
}
static HRESULT WINAPI rvu_scroll(rvu_face *f, int across, int down) {
    U_NODE;
    static const float by[] = {-.9f, -.1f, 0, .9f, .1f};
    if (across != 2 || down < 0 || down > 4) return E_INVALIDARG;
    rvu_scroll_to(n, n->scroll_goal + by[down] * n->show[L_BH]);
    return S_OK;
}
static HRESULT WINAPI rvu_scroll_part(rvu_face *f, double across, double down) {
    U_NODE;
    if (across != -1 || (down != -1 && !(down >= 0 && down <= 100))) return E_INVALIDARG;
    if (down >= 0) rvu_scroll_to(n, (float)(down / 100) * n->inner);
    return S_OK;
}
static HRESULT WINAPI rvu_across(rvu_face *f, double *out) { (void)f; *out = -1; return S_OK; }
static HRESULT WINAPI rvu_down(rvu_face *f, double *out) { *out = -1; U_NODE; if (n->inner > 0) *out = 100.0 * n->scroll_goal / n->inner; return S_OK; }
static HRESULT WINAPI rvu_wide(rvu_face *f, double *out) { (void)f; *out = 100; return S_OK; }
static HRESULT WINAPI rvu_high(rvu_face *f, double *out) { *out = 100; U_NODE; if (n->inner > 0) *out = 100.0 * n->show[L_BH] / (n->show[L_BH] + n->inner); return S_OK; }
static HRESULT WINAPI rvu_never(rvu_face *f, BOOL *out) { (void)f; *out = FALSE; return S_OK; }
static HRESULT WINAPI rvu_scrolls(rvu_face *f, BOOL *out) { *out = FALSE; U_NODE; *out = n->inner > 0; return S_OK; }

static void *rvu_make(rvw_node *n, int face) {
#define U_COM (void *)rvu_query, (void *)rvu_keep, (void *)rvu_drop
    static const void *const vt[U_FACES][11] = {
        {U_COM, (void *)rvu_options, (void *)rvu_pattern, (void *)rvu_property, (void *)rvu_window},
        {U_COM, (void *)rvu_go, (void *)rvu_runtime, (void *)rvu_bounds, (void *)rvu_none, (void *)rvu_take, (void *)rvu_top},
        {U_COM, (void *)rvu_point, (void *)rvu_focused}, {U_COM, (void *)rvu_click}, {U_COM, (void *)rvu_click, (void *)rvu_checked},
        {U_COM, (void *)rvu_write, (void *)rvu_read, (void *)rvu_fixed},
        {U_COM, (void *)rvu_slide, (void *)rvu_now, (void *)rvu_fixed, (void *)rvu_most, (void *)rvu_least, (void *)rvu_leap, (void *)rvu_nudge},
        {U_COM, (void *)rvu_show},
        {U_COM, (void *)rvu_scroll, (void *)rvu_scroll_part, (void *)rvu_across, (void *)rvu_down, (void *)rvu_wide, (void *)rvu_high, (void *)rvu_never, (void *)rvu_scrolls}};
    rvu_el *e = rvw_mem(NULL, sizeof *e);
    for (int i = 0; i < U_FACES; i++) e->face[i] = (rvu_face){vt[i], e};
    e->id = n->id; e->refs = 1;
    return &e->face[face];
}

static bool rvu_start(void) {
    if (U.tried) return U.on;
    U.tried = true;
    HMODULE core = LoadLibraryW(L"uiautomationcore.dll"), ole = LoadLibraryW(L"ole32.dll"), aut = LoadLibraryW(L"oleaut32.dll");
    if (!core || !ole || !aut) return false;
    HRESULT(WINAPI *start)(void *, DWORD) = (void *)GetProcAddress(ole, "CoInitializeEx");
    U.give = (void *)GetProcAddress(core, "UiaReturnRawElementProvider");
    U.host = (void *)GetProcAddress(core, "UiaHostProviderFromHwnd");
    U.listening = (void *)GetProcAddress(core, "UiaClientsAreListening");
    U.event = (void *)GetProcAddress(core, "UiaRaiseAutomationEvent");
    U.changed = (void *)GetProcAddress(core, "UiaRaiseAutomationPropertyChangedEvent");
    U.structure = (void *)GetProcAddress(core, "UiaRaiseStructureChangedEvent");
    U.text = (void *)GetProcAddress(aut, "SysAllocString");
    U.free_text = (void *)GetProcAddress(aut, "SysFreeString");
    U.array = (void *)GetProcAddress(aut, "SafeArrayCreateVector");
    U.put = (void *)GetProcAddress(aut, "SafeArrayPutElement");
    /* Calls only stay on this thread if it is one that COM may interrupt. */
    U.make = (void *)GetProcAddress(ole, "CoCreateInstance");
    U.on = start && U.make && SUCCEEDED(start(NULL, 2)) && U.give && U.host && U.listening && U.event && U.changed && U.structure && U.text && U.free_text && U.array && U.put;
    return U.on;
}
/* Gives the typing box the name of its field. */
static void rvu_name_typing(void) {
    static const GUID maker = {0xb5f8350b, 0x0548, 0x48b1, {0xa6, 0xee, 0x88, 0xbd, 0x00, 0xb4, 0xa5, 0xe7}};
    static const GUID props = {0x6e26e776, 0x04f0, 0x495d, {0x80, 0xe4, 0x33, 0x30, 0x35, 0x2e, 0x31, 0x69}};
    static const GUID name = {0x608d3df8, 0x8128, 0x4aa7, {0xa4, 0x28, 0xf5, 0x5e, 0x49, 0x26, 0x72, 0x91}};
    if (!V.focus || !rvu_typing(V.focus) || !rvu_start()) return;
    if (!U.props && FAILED(U.make(&maker, NULL, 1, &props, (void **)&U.props))) return;
    wchar_t text[512];
    rvw_name(V.focus, text, 512);
    U.props->vt[7](U.props, V.edit, (DWORD)-4, 0, name, text); /* SetHwndPropStr */
}
static LRESULT rvu_asked(WPARAM wp, LPARAM lp) {
    if (!V.root || !rvu_start()) return 0;
    rvu_face *f = rvu_make(V.root, U_SIMPLE);
    LRESULT r = U.give(V.win, wp, lp, f);
    rvu_drop(f);
    return r;
}
static uint64_t rvu_hash(const wchar_t *s) {
    uint64_t h = 1;
    for (; s && *s; s++) h = rvw_mix(h, *s);
    return h;
}
/* Says what is different since last time, if anybody listens. */
static void rvu_tell(void) {
    if (!U.on || !V.open || V.top || !V.root || !U.listening()) return;
    uint64_t tree = 1;
    rvu_look();
    for (int i = 0; i < U.len; i++) tree = rvw_mix(rvw_mix(tree, U.list[i].n->id), (uint64_t)U.list[i].up);
    if (tree != U.tree) {
        U.tree = tree;
        rvu_face *f = rvu_make(V.root, U_SIMPLE);
        U.structure(f, 2, NULL, 0);
        rvu_drop(f);
    }
    rvw_node *n = V.focus;
    uint64_t id = n ? n->id : 0;
    /* The typing box speaks for itself. */
    if (!n) { U.focus = id; return; }
    if (rvu_typing(n)) { if (id != U.focus) rvu_name_typing(); U.focus = id; return; }
    wchar_t text[512];
    rvw_name(n, text, 512);
    uint64_t name = rvu_hash(text), value = n->kind == IS_SLIDER ? rvw_mix(3, (uint64_t)(int64_t)(n->at * 1e6)) : (uint64_t)n->check;
    rvu_face *f = rvu_make(n, U_SIMPLE);
    if (id != U.focus) { U.focus = id; U.event(f, 20005); }
    else {
        VARIANT was = {0}, now = {0};
        if (name != U.name) {
            now.vt = VT_BSTR; now.bstrVal = U.text(text);
            U.changed(f, 30005, was, now);
            U.free_text(now.bstrVal);
            memset(&now, 0, sizeof now);
        }
        if (value != U.value && n->kind == IS_SLIDER) { now.vt = VT_R8; now.dblVal = n->at; U.changed(f, 30047, was, now); }
        else if (value != U.value && n->check) { now.vt = VT_I4; now.lVal = n->check == 2; U.changed(f, 30086, was, now); }
    }
    U.name = name; U.value = value;
    rvu_drop(f);
}
static void rvu_shut(void) {
    if (U.on) U.give(V.win, 0, 0, NULL);
    free(U.list);
    U.list = NULL;
    U.len = U.cap = 0;
    U.tree = U.focus = 0;
}
