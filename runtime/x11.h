/* The window of an `app` on Linux and the BSDs, spoken to through Xlib. It also
 * runs on Wayland desktops, which all come with XWayland. libX11 is loaded when
 * the window opens, so building needs no extra packages. These declarations
 * match <X11/Xlib.h>, whose layout has not changed since 1987. */
typedef unsigned long XID;
typedef struct { int type; unsigned long serial; int sent; void *d; XID window; } x_any;
typedef struct { x_any a; XID root, sub; unsigned long time; int x, y, rx, ry; unsigned state, code; int same; } x_key; /* also buttons */
typedef struct { x_any a; XID root, sub; unsigned long time; int x, y, rx, ry; unsigned state; char hint; int same; } x_motion;
typedef struct { x_any a; int x, y, w, h, count; } x_expose;
typedef struct { x_any a; XID window; int x, y, w, h, border; XID above; int alone; } x_configure;
typedef struct { x_any a; XID atom; unsigned long time; int state; } x_property;
typedef struct { x_any a; XID from, selection, target, property; unsigned long time; } x_ask;
typedef struct { x_any a; XID selection, target, property; unsigned long time; } x_answer;
typedef struct { x_any a; XID kind; int format; long l[5]; } x_message;
typedef union { int type; x_any any; x_key key; x_motion motion; x_expose expose; x_configure size; x_property property; x_ask ask; x_answer answer; x_message message; long pad[24]; } x_event;
typedef struct { XID back_map; unsigned long back; XID border_map; unsigned long border; int bits, win, store; unsigned long planes, pixel; int save; long events, skip; int override; XID colors, cursor; } x_attributes;
typedef struct { void *visual; unsigned long id; int screen, depth, kind; unsigned long r, g, b; int colors, bits; } x_visual;
typedef struct { long flags; int x, y, w, h, min_w, min_h, max_w, max_h, inc_w, inc_h, ax, ay, bx, by, base_w, base_h, gravity; } x_hints;
typedef struct { char *name, *kind; } x_class;
typedef struct { int width, height, xoffset, format; char *data; int order, unit, bit_order, pad, depth, stride, bpp; } x_image;
#define X_CALLS \
    X(void *, OpenDisplay, (const char *)) X(int, CloseDisplay, (void *)) X(int, DefaultScreen, (void *)) X(XID, RootWindow, (void *, int)) \
    X(int, MatchVisualInfo, (void *, int, int, int, x_visual *)) X(XID, CreateColormap, (void *, XID, void *, int)) X(int, ConnectionNumber, (void *)) \
    X(XID, CreateWindow, (void *, XID, int, int, unsigned, unsigned, unsigned, int, unsigned, void *, unsigned long, x_attributes *)) \
    X(int, DestroyWindow, (void *, XID)) X(int, MapWindow, (void *, XID)) X(int, IconifyWindow, (void *, XID, int)) \
    X(XID, InternAtom, (void *, const char *, int)) X(int, ChangeProperty, (void *, XID, XID, XID, int, int, const void *, int)) \
    X(int, GetWindowProperty, (void *, XID, XID, long, long, int, XID, XID *, int *, unsigned long *, unsigned long *, unsigned char **)) \
    X(int, DeleteProperty, (void *, XID, XID)) X(int, SetWMProtocols, (void *, XID, XID *, int)) X(void, SetWMNormalHints, (void *, XID, x_hints *)) \
    X(int, SetClassHint, (void *, XID, x_class *)) X(void *, CreateGC, (void *, XID, unsigned long, void *)) X(int, FreeGC, (void *, void *)) \
    X(x_image *, CreateImage, (void *, void *, unsigned, int, int, char *, unsigned, unsigned, int, int)) \
    X(int, PutImage, (void *, XID, void *, x_image *, int, int, int, int, unsigned, unsigned)) X(int, Free, (void *)) X(int, Flush, (void *)) \
    X(int, Pending, (void *)) X(int, NextEvent, (void *, x_event *)) X(int, FilterEvent, (x_event *, XID)) X(int, SendEvent, (void *, XID, int, long, x_event *)) \
    X(XID, CreateFontCursor, (void *, unsigned)) X(int, DefineCursor, (void *, XID, XID)) X(int, UngrabPointer, (void *, unsigned long)) \
    X(char *, ResourceManagerString, (void *)) X(XID, GetSelectionOwner, (void *, XID)) X(int, SetSelectionOwner, (void *, XID, XID, unsigned long)) \
    X(int, ConvertSelection, (void *, XID, XID, XID, XID, unsigned long)) X(long, MaxRequestSize, (void *)) X(long, ExtendedMaxRequestSize, (void *)) \
    X(char *, SetLocaleModifiers, (const char *)) X(void *, OpenIM, (void *, void *, char *, char *)) X(int, CloseIM, (void *)) X(void *, CreateIC, (void *, ...)) \
    X(void, DestroyIC, (void *)) X(void, SetICFocus, (void *)) X(void, UnsetICFocus, (void *)) X(int, LookupString, (x_key *, char *, int, XID *, void *)) \
    X(XID, kbKeycodeToKeysym, (void *, unsigned char, int, int)) X(int, kbSetDetectableAutoRepeat, (void *, int, int *)) X(int, DisplayWidth, (void *, int)) X(int, DisplayHeight, (void *, int)) \
    X(void *, SetErrorHandler, (int (*)(void *, void *)))
static struct {
#define X(type, name, args) type (*name) args;
    X_CALLS
#undef X
    int (*utf8)(void *, x_key *, char *, int, XID *, int *);
    void *lib, *d, *gc, *im, *ic;
    x_visual look;
    x_image *image;
    XID root, cursor[3];
    int worn, screen;
    XID a_utf8, a_clip, a_targets, a_paste, a_incr, a_state, a_wide, a_tall, a_hidden, a_close, a_protocols, a_ping, a_drag;
    bool mapped, hidden, sized, incoming;
    rvw_area torn; /* parts the desktop asked to see again */
    char *copied, *pasted;
    size_t copied_len, pasted_len;
    unsigned held;
    unsigned long time, press_time;
    int presses;
} X;
static int x_error(void *d, void *e) { (void)d; (void)e; return 0; }
static void x_load(void) {
    if (X.lib) return;
    X.lib = dlopen("libX11.so.6", RTLD_LAZY | RTLD_LOCAL);
    if (!X.lib) X.lib = dlopen("libX11.so", RTLD_LAZY | RTLD_LOCAL);
    if (!X.lib) rev_panic("an app needs libX11, which is not installed", 0, 0);
#define X(type, name, args) if (!(*(void **)&X.name = dlsym(X.lib, "X" #name))) rev_panic("this libX11 is too old, it has no X" #name, 0, 0);
    X_CALLS
#undef X
    *(void **)&X.utf8 = dlsym(X.lib, "Xutf8LookupString");
}
static XID x_atom(const char *name) { return X.InternAtom(X.d, name, 0); }
static void x_tell(const char *what, long a, long b, long c, long d, long e) {
    x_event m = {.message = {.a = {33, .window = V.win}, .kind = x_atom(what), .format = 32, .l = {a, b, c, d, e}}};
    X.SendEvent(X.d, X.root, 0, 0x180000, &m);
    X.Flush(X.d);
}
static void x_maximize(void) { x_tell("_NET_WM_STATE", 2, (long)X.a_wide, (long)X.a_tall, 1, 0); }
/* Lets the desktop move or resize the window with the pointer that is down. */
static void x_carry(x_key *e, int way) {
    X.UngrabPointer(X.d, e->time);
    x_tell("_NET_WM_MOVERESIZE", e->rx, e->ry, way, 1, 1);
}
static void x_image_ready(void) {
    if (!X.d) return;
    if (X.image) { X.image->data = NULL; X.Free(X.image); }
    X.image = X.CreateImage(X.d, X.look.visual, (unsigned)X.look.depth, 2, 0, (char *)V.bits, (unsigned)V.pw, (unsigned)V.strip, 32, V.pw * 4);
    if (!X.image) rev_panic_memory();
}
static void x_put(int x, int y, int from, int w, int h) {
    if (X.mapped) X.PutImage(X.d, V.win, X.gc, X.image, x, from, x, y, (unsigned)w, (unsigned)h);
}
static float x_dpi(void) {
    const char *s = X.ResourceManagerString(X.d), *at = s ? strstr(s, "Xft.dpi:") : NULL;
    double v = at ? atof(at + 8) : 0;
    return v >= 48 && v <= 960 ? (float)(v / 96) : 1;
}
static void x_open(rev_str title, double w, double h, bool frame, int line, int col) {
    x_load();
    X.d = X.OpenDisplay(NULL);
    if (!X.d) rev_panic("an app needs a desktop to show its window on, and there is none (DISPLAY is not set or does not answer)", line, col);
    X.SetErrorHandler(x_error);
    X.screen = X.DefaultScreen(X.d);
    X.root = X.RootWindow(X.d, X.screen);
    V.dpi = x_dpi();
    char name[32];
    snprintf(name, sizeof name, "_NET_WM_CM_S%d", X.screen);
    /* Only a window with an alpha channel can have round corners of its own. */
    bool clear = !frame && X.GetSelectionOwner(X.d, x_atom(name)) && X.MatchVisualInfo(X.d, X.screen, 32, 4, &X.look);
    if (!clear && !X.MatchVisualInfo(X.d, X.screen, 24, 4, &X.look)) rev_panic("an app needs a screen with 24 bits of colour", line, col);
    V.win_w = (int)min(w * V.dpi, X.DisplayWidth(X.d, X.screen) * .95);
    V.win_h = (int)min(h * V.dpi, X.DisplayHeight(X.d, X.screen) * .9);
    x_attributes a = {.bits = 1, .events = 0x1 | 0x2 | 0x4 | 0x8 | 0x10 | 0x20 | 0x40 | 0x8000 | 0x20000 | 0x200000 | 0x400000};
    a.colors = X.CreateColormap(X.d, X.root, X.look.visual, 0);
    V.win = X.CreateWindow(X.d, X.root, 0, 0, (unsigned)V.win_w, (unsigned)V.win_h, 0, X.look.depth, 1, X.look.visual, 1 | 8 | 0x10 | 0x800 | 0x2000, &a);
    if (!V.win) rev_panic("window creation failed", line, col);
    X.gc = X.CreateGC(X.d, V.win, 0, NULL);
    X.a_utf8 = x_atom("UTF8_STRING"); X.a_clip = x_atom("CLIPBOARD"); X.a_targets = x_atom("TARGETS"); X.a_paste = x_atom("REV_PASTE"); X.a_incr = x_atom("INCR");
    X.a_state = x_atom("_NET_WM_STATE"); X.a_wide = x_atom("_NET_WM_STATE_MAXIMIZED_HORZ"); X.a_tall = x_atom("_NET_WM_STATE_MAXIMIZED_VERT"); X.a_hidden = x_atom("_NET_WM_STATE_HIDDEN");
    X.a_close = x_atom("WM_DELETE_WINDOW"); X.a_protocols = x_atom("WM_PROTOCOLS"); X.a_ping = x_atom("_NET_WM_PING");
    XID ways[2] = {X.a_close, X.a_ping};
    X.SetWMProtocols(X.d, V.win, ways, 2);
    char *t = rev_path(title);
    X.ChangeProperty(X.d, V.win, x_atom("_NET_WM_NAME"), X.a_utf8, 8, 0, t ? t : "", t ? (int)strlen(t) : 0);
    X.ChangeProperty(X.d, V.win, 39 /* WM_NAME */, X.a_utf8, 8, 0, t ? t : "", t ? (int)strlen(t) : 0);
    char exe[1024] = "rev-app", *base = exe;
    ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (n > 0) { exe[n] = 0; base = strrchr(exe, '/') ? strrchr(exe, '/') + 1 : exe; }
    X.SetClassHint(X.d, V.win, &(x_class){base, base});
    long pid = getpid(), kind = (long)x_atom("_NET_WM_WINDOW_TYPE_NORMAL");
    X.ChangeProperty(X.d, V.win, x_atom("_NET_WM_PID"), 6, 32, 0, &pid, 1);
    X.ChangeProperty(X.d, V.win, x_atom("_NET_WM_WINDOW_TYPE"), 4, 32, 0, &kind, 1);
    x_hints size = {.flags = 16 | 8, .w = V.win_w, .h = V.win_h, .min_w = (int)(min(320, w) * V.dpi), .min_h = (int)(min(240, h) * V.dpi)};
    X.SetWMNormalHints(X.d, V.win, &size);
    if (!frame) {
        long plain[5] = {2, 0, 0, 0, 0};
        XID motif = x_atom("_MOTIF_WM_HINTS");
        X.ChangeProperty(X.d, V.win, motif, motif, 32, 0, plain, 5);
    }
    static const unsigned shape[3] = {68, 60, 152}; /* arrow, hand, text */
    for (int i = 0; i < 3; i++) X.cursor[i] = X.CreateFontCursor(X.d, shape[i]);
    X.worn = -1;
    X.kbSetDetectableAutoRepeat(X.d, 1, NULL);
    free(t);
}
static void x_shut(void) {
    if (!X.d) return;
    if (X.image) { X.image->data = NULL; X.Free(X.image); }
    if (X.ic) X.DestroyIC(X.ic);
    if (X.im) X.CloseIM(X.im);
    X.FreeGC(X.d, X.gc);
    X.DestroyWindow(X.d, V.win);
    X.CloseDisplay(X.d);
    free(X.copied); free(X.pasted);
    memset(&X, 0, sizeof X);
}

/* ---- copying and pasting ---- */
static void x_copy(const wchar_t *s, int n) {
    int len = rvo_utf8(s, n, NULL);
    X.copied = rvw_mem(X.copied, (size_t)len + 1);
    X.copied_len = (size_t)rvo_utf8(s, n, X.copied);
    X.SetSelectionOwner(X.d, X.a_clip, V.win, X.time);
}
static void x_ask_paste(void) {
    X.incoming = false;
    X.ConvertSelection(X.d, X.a_clip, X.a_utf8, X.a_paste, V.win, X.time);
}
static void x_serve(x_ask *q) {
    x_event o = {.answer = {.a = {31, .window = q->from}, .selection = q->selection, .target = q->target, .time = q->time}};
    XID to = q->property ? q->property : q->target;
    long most = X.ExtendedMaxRequestSize(X.d);
    if (!most) most = X.MaxRequestSize(X.d);
    if (q->target == X.a_targets) {
        long list[3] = {(long)X.a_targets, (long)X.a_utf8, 31 /* STRING */};
        X.ChangeProperty(X.d, q->from, to, 4, 32, 0, list, 3);
        o.answer.property = to;
    } else if ((q->target == X.a_utf8 || q->target == 31) && X.copied && X.copied_len / 4 + 64 < (size_t)most) {
        X.ChangeProperty(X.d, q->from, to, q->target, 8, 0, X.copied, (int)X.copied_len);
        o.answer.property = to;
    }
    X.SendEvent(X.d, q->from, 0, 0, &o);
}
/* Takes what arrived. True once all of it is there. */
static bool x_take(void) {
    XID type = 0;
    int format = 0;
    unsigned long n = 0, left = 0;
    unsigned char *p = NULL;
    if (X.GetWindowProperty(X.d, V.win, X.a_paste, 0, 1 << 26, 1, 0, &type, &format, &n, &left, &p)) return false;
    if (type == X.a_incr) { X.incoming = true; X.pasted_len = 0; X.Free(p); return false; }
    if (!X.incoming) X.pasted_len = 0;
    if (p && format == 8 && n && X.pasted_len + n < 1 << 28) {
        X.pasted = rvw_mem(X.pasted, X.pasted_len + n);
        memcpy(X.pasted + X.pasted_len, p, n);
        X.pasted_len += n;
    }
    if (p) X.Free(p);
    if (X.incoming && n) return false;
    X.incoming = false;
    return X.pasted_len > 0;
}
/* REV_TYPING */

/* ---- what the desktop reports ---- */
static bool x_state(void) {
    XID type = 0, *p = NULL;
    int format = 0;
    unsigned long n = 0, left = 0;
    int wide = 0;
    X.hidden = false;
    if (!X.GetWindowProperty(X.d, V.win, X.a_state, 0, 64, 0, 4, &type, &format, &n, &left, (unsigned char **)&p) && p) {
        for (unsigned long i = 0; i < n; i++) { wide |= p[i] == X.a_wide ? 1 : p[i] == X.a_tall ? 2 : 0; X.hidden |= p[i] == X.a_hidden; }
        X.Free(p);
    }
    bool was = V.maxed;
    V.maxed = wide == 3;
    return was != V.maxed;
}
static void x_point(int x, int y) { V.inside = true; V.mx = (float)x; V.my = (float)y; }
static void x_cursor(void) {
    rvw_node *n = V.inside ? rvw_target(rvw_pick(V.mx, V.my)) : NULL;
    int want = !n || !rvw_clicks(n) ? 0 : n->kind == IS_FIELD ? 2 : 1;
    if (X.worn == want) return;
    X.worn = want;
    X.DefineCursor(X.d, V.win, X.cursor[want]);
}
static int x_edge(int x, int y) {
    if (!V.frameless || V.maxed) return -1;
    int e = (int)(6 * V.dpi), h = x < e ? 0 : x >= V.pw - e ? 2 : 1, v = y < e ? 0 : y >= V.ph - e ? 2 : 1;
    static const int way[9] = {0, 1, 2, 7, -1, 3, 6, 5, 4};
    return way[v * 3 + h];
}
/* Letters as they are on a Latin keyboard, so that ctrl+c works on any. */
static XID x_latin(x_key *e, XID sym) {
    for (int g = 0; g < 4 && sym > 0x7f && sym < 0xfe00; g++) { XID o = X.kbKeycodeToKeysym(X.d, (unsigned char)e->code, g, 0); if (o && o < 0x80) return o; }
    return sym;
}
static void x_press_key(x_key *e) {
    static const struct { XID sym; const char *name; } names[] = {
        {0x20, "space"}, {0xff0d, "enter"}, {0xff8d, "enter"}, {0xff1b, "escape"}, {0xff51, "left"}, {0xff53, "right"}, {0xff52, "up"}, {0xff54, "down"}, {0xffff, "delete"}, {0xff08, "backspace"},
        {0xff50, "home"}, {0xff57, "end"}, {0xff55, "pageup"}, {0xff56, "pagedown"}, {0xff96, "left"}, {0xff98, "right"}, {0xff97, "up"}, {0xff99, "down"}, {0xff9f, "delete"},
        {0xff95, "home"}, {0xff9c, "end"}, {0xff9a, "pageup"}, {0xff9b, "pagedown"}, {0x1008ff14, "media_play"}, {0x1008ff31, "media_play"}, {0x1008ff17, "media_next"}, {0x1008ff16, "media_previous"}, {0x1008ff15, "media_stop"}};
    bool again = X.held == e->code, shift = e->state & 1, ctrl = e->state & 4, alt = e->state & 8;
    X.held = e->code;
    char text[512], base[16] = "";
    XID sym = 0;
    int status = 0, n = X.ic && X.utf8 ? X.utf8(X.ic, e, text, sizeof text - 1, &sym, &status) : X.LookupString(e, text, sizeof text - 1, &sym, NULL);
    if (n < 0 || n >= (int)sizeof text || status == -1) n = 0;
    if (!sym) sym = X.kbKeycodeToKeysym(X.d, (unsigned char)e->code, 0, 0);
    sym = x_latin(e, sym);
    if (sym == 0xff09 || sym == 0xfe20) { rvw_tab(shift || sym == 0xfe20); return; }
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) if (names[i].sym == sym) snprintf(base, sizeof base, "%s", names[i].name);
    if ((sym | 32) >= 'a' && (sym | 32) <= 'z') snprintf(base, sizeof base, "%c", (char)(sym | 32));
    if (sym >= '0' && sym <= '9') snprintf(base, sizeof base, "%c", (char)sym);
    if (sym >= 0xffb0 && sym <= 0xffb9) snprintf(base, sizeof base, "%c", (char)('0' + sym - 0xffb0));
    if (sym >= 0xffbe && sym <= 0xffc9) snprintf(base, sizeof base, "f%d", (int)(sym - 0xffbe + 1));
    if (V.edit) {
        if (rvk_key(base, ctrl, shift, alt)) return;
        if (!ctrl && !alt && n > 0 && (unsigned char)*text >= 32 && *text != 127) {
            wchar_t w[512];
            int k = rvo_wide(text, n, w);
            rvk_insert(w, k, true);
            return;
        }
        if (!ctrl && !alt && !(*base == 'f' && base[1])) return;
    } else if ((!strcmp(base, "space") || !strcmp(base, "enter")) && V.focus && V.by_key && V.focus->kind != IS_SLIDER) {
        if (!again) rvw_push(EV_CLICK, V.focus->id, NULL);
        return;
    }
    rvw_key_named(base, ctrl, alt, shift);
}
static void x_press(x_key *e) {
    x_point(e->x, e->y);
    if (e->code == 3) { rvw_right(); return; }
    if (e->code == 4 || e->code == 5) {
        float by = (e->code == 4 ? 1 : -1) * 96.f;
        if (V.edit && rvk_wheel(by / 2)) return;
        rvw_node *n = rvw_pick(V.mx, V.my);
        while (n && !(n->kind == IS_SCROLL && n->inner > 0)) n = n->up;
        if (n) { n->scroll_goal = fminf(fmaxf(n->scroll_goal - by, 0), n->inner); n->changed = V.paint = true; }
        return;
    }
    if (e->code != 1) return;
    X.presses = e->time - X.press_time < 400 && hypotf(V.mx - V.from_x, V.my - V.from_y) < 4 * V.dpi ? X.presses + 1 : 1;
    X.press_time = e->time;
    int edge = x_edge(e->x, e->y);
    if (edge >= 0) { x_carry(e, edge); return; }
    if (rvw_bar()) { rvw_bar_move(); return; }
    for (rvw_node *n = rvw_pick(V.mx, V.my); n && !rvw_grabs(n); n = n->up) if (n->num[P_DRAG] > 0) {
        V.from_x = V.mx; V.from_y = V.my;
        if (X.presses == 2) { X.presses = 0; x_maximize(); } else x_carry(e, 8);
        return;
    }
    rvw_node *n = rvw_press();
    if (n && n->kind == IS_FIELD && V.edit) { V.active = NULL; rvk_click(X.presses, e->state & 1); }
    rvw_aim();
}
static void x_release(void) {
    K.held = false;
    if (V.bar) { V.bar = NULL; return; }
    rvw_node *n = V.active;
    V.active = NULL;
    rvw_hover();
    rvw_release(n);
    rvw_aim();
}
static void x_resized(void) {
    X.sized = false;
    if (!V.shown) return;
    rvw_surface();
    V.instant = true;
    rvw_layout();
    V.instant = false;
    rvw_step(rvw_now());
    rvw_paint();
    V.again = true;
}
static void x_handle(x_event *e) {
    switch (e->type) {
    case 2: X.time = e->key.time; x_press_key(&e->key); break;
    case 3: if (X.held == e->key.code) X.held = 0; break;
    case 4: X.time = e->key.time; x_press(&e->key); x_cursor(); break;
    case 5: X.time = e->key.time; if (e->key.code == 1) x_release(); break;
    case 6:
        x_point(e->motion.x, e->motion.y);
        if (V.bar) { rvw_bar_move(); break; }
        rvw_hover();
        if (K.held) rvk_drag(); else rvw_drag();
        x_cursor();
        break;
    case 7: x_point(e->motion.x, e->motion.y); rvw_hover(); x_cursor(); break;
    case 8: if (!V.active && !V.bar && !K.held) { V.inside = false; rvw_hover(); } break;
    case 9: V.away = false; V.again = true; if (X.ic) X.SetICFocus(X.ic); rvk_awake(); break;
    case 10: V.away = true; V.again = true; X.held = 0; if (X.ic) X.UnsetICFocus(X.ic); rvk_awake(); break;
    case 12: rvw_join(&X.torn, (rvw_area){(float)e->expose.x, (float)e->expose.y, (float)(e->expose.x + e->expose.w), (float)(e->expose.y + e->expose.h)}); break;
    case 18: X.mapped = false; break;
    case 19: X.mapped = true; break;
    case 22: if (e->size.w != V.win_w || e->size.h != V.win_h) { V.win_w = e->size.w; V.win_h = e->size.h; X.sized = true; } break;
    case 28:
        if (e->property.atom == X.a_state && x_state()) { rvw_aim(); V.whole = V.paint = V.again = true; }
        if (e->property.atom == X.a_paste && X.incoming && !e->property.state && x_take()) rvk_pasted();
        break;
    case 30: x_serve(&e->ask); break;
    case 31: if (e->answer.property && x_take()) rvk_pasted(); break;
    case 33:
        if (e->message.kind != X.a_protocols) break;
        if ((XID)e->message.l[0] == X.a_close) V.closed = true;
        if ((XID)e->message.l[0] == X.a_ping) { e->any.window = X.root; X.SendEvent(X.d, X.root, 0, 0x180000, e); }
        break;
    }
}
static void x_events(void) {
    while (X.Pending(X.d)) {
        x_event e;
        X.NextEvent(X.d, &e);
        if (X.FilterEvent(&e, 0)) continue;
        if (e.type == 6) {
            /* Only the latest place of the pointer matters. */
            x_event next;
            while (X.Pending(X.d)) {
                X.NextEvent(X.d, &next);
                if (next.type != 6) { x_handle(&e); e = next; break; }
                e = next;
            }
            if (e.type != 6 && X.FilterEvent(&e, 0)) continue;
        }
        x_handle(&e);
        if (V.closed) return;
    }
    if (X.sized) x_resized();
    if (X.torn.r > X.torn.l && V.shown) {
        rvw_area a = rvw_meet(X.torn, (rvw_area){0, 0, (float)V.pw, (float)V.ph});
        X.torn = (rvw_area){0};
        if (a.r > a.l && a.b > a.t) { rvw_render(a, true); X.Flush(X.d); }
    }
}
/* Sleeps until something happens or `ms` have passed (below 0: however long it takes). */
static void x_wait(double ms) {
    X.Flush(X.d);
    if (X.Pending(X.d)) return;
    struct pollfd p = {X.ConnectionNumber(X.d), POLLIN, 0};
    struct timespec t = {(time_t)(ms / 1000), (long)(fmod(ms, 1000) * 1e6)};
    extern int ppoll(struct pollfd *, nfds_t, const struct timespec *, const void *);
    ppoll(&p, 1, ms < 0 ? NULL : &t, NULL);
}
