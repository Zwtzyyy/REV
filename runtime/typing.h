/* REV's own typing box, for systems that have none to lend: caret, selection,
 * scrolling, undo and copying, in lines of either direction. The text lives in
 * the node, so the program sees it the same way as on Windows. */
typedef struct { wchar_t *text; int at; } rvk_past;
typedef struct { int from, to; float x, w; bool rtl; } rvk_cell;
static struct {
    int at, mark;      /* caret and the other end of the selection, in characters */
    float x, y, goal;  /* scrolled by; where up and down aim */
    bool see, dim, held, words, typed;
    double blink;
    rvk_past *past;
    int len, now;      /* undo steps, and how many are behind the text on screen */
    rvk_cell *cell;
    int cap;
} K;
static const wchar_t *rvk_text(void) { return V.focus && V.focus->value ? V.focus->value : L""; }
static void rvk_forget(void) {
    for (int i = 0; i < K.len; i++) free(K.past[i].text);
    K.len = K.now = 0;
    K.typed = false;
}
static void rvk_awake(void) {
    K.dim = false; K.blink = rvw_now() + 530;
    if (V.edit && V.focus) V.focus->changed = V.paint = true;
}
/* Puts the caret somewhere; with `keep` the selection grows to it. */
static void rvk_go(int at, bool keep) {
    int len = (int)wcslen(rvk_text());
    K.at = at < 0 ? 0 : at > len ? len : at;
    if (!keep) K.mark = K.at;
    K.see = true; K.typed = false; K.goal = -1;
    rvk_awake();
}
static bool rvk_joined(uint32_t c) { return rvs_is_mark(c) || c == 0x200d || (c >= 0xfe00 && c <= 0xfe0f) || (c >= 0x1f3fb && c <= 0x1f3ff); }
/* One character as people count them: accents and joined emoji go with their base. */
static int rvk_next(const wchar_t *s, int i) {
    if (!s[i]) return i;
    bool flag = s[i] >= 0x1f1e6 && s[i] <= 0x1f1ff;
    i++;
    if (flag && s[i] >= 0x1f1e6 && s[i] <= 0x1f1ff) i++;
    while (s[i] && (rvk_joined((uint32_t)s[i]) || s[i - 1] == 0x200d)) i++;
    return i;
}
static int rvk_prev(const wchar_t *s, int i) {
    if (i <= 0) return 0;
    int a = i - 1;
    while (a > 0 && s[a] != '\n' && (rvk_joined((uint32_t)s[a]) || s[a - 1] == 0x200d)) a--;
    if (a > 0 && s[a] >= 0x1f1e6 && s[a] <= 0x1f1ff) {
        int run = 0;
        while (a - run > 0 && s[a - run - 1] >= 0x1f1e6 && s[a - run - 1] <= 0x1f1ff) run++;
        a -= run & 1;
    }
    return a;
}
static int rvk_kind(wchar_t c) {
    if (c == ' ' || c == '\t' || c == '\n' || c == 0x3000) return 0;
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || (c > 0x7f && !(c >= 0x2010 && c <= 0x205e) && !(c >= 0x3001 && c <= 0x3020)) ? 1 : 2;
}
static int rvk_word(const wchar_t *s, int i, bool back) {
    if (back) {
        while (i > 0 && !rvk_kind(s[i - 1])) i--;
        for (int k = i > 0 ? rvk_kind(s[i - 1]) : 0; i > 0 && rvk_kind(s[i - 1]) == k; i--) {}
    } else {
        for (int k = rvk_kind(s[i]); s[i] && k && rvk_kind(s[i]) == k; i++) {}
        while (s[i] && !rvk_kind(s[i])) i++;
    }
    return i;
}

/* ---- where characters are ---- */
typedef struct { rvt_text *t; float px, py, room, tall; int len, lines; bool empty; } rvk_box;
static rvk_box rvk_place(rvw_node *n) {
    rvk_box b = {0};
    rvw_type(n);
    b.t = n->type;
    b.px = n->num[P_PX];
    float in = fmaxf(1, n->show[L_BW] - 2 * b.px);
    rvt_fit(b.t, in, rvw_wraps(n));
    b.empty = !(n->value && *n->value);
    b.len = b.empty ? 0 : (int)wcslen(n->value);
    /* A line break at the very end starts a line that has no letters yet. */
    b.lines = b.empty ? 1 : b.t->lines + (n->value[b.len - 1] == '\n');
    b.tall = rvw_tall(n) ? fmaxf(b.t->high, n->show[L_BH] - 2 * n->num[P_PY]) : b.t->high;
    b.py = rvw_tall(n) ? n->num[P_PY] : (n->show[L_BH] - b.t->high) / 2;
    b.room = rvw_wraps(n) || b.empty ? in : fmaxf(in, rvt_width(b.t) + 1);
    return b;
}
static int rvk_start(const rvk_box *b, int line) { return b->empty || line >= b->t->lines ? b->len : b->t->line[line].a < b->t->len ? b->t->g[b->t->line[line].a].cl : b->len; }
static int rvk_end(const rvk_box *b, int line) { return b->empty || line >= b->t->lines ? b->len : b->t->line[line].b < b->t->len ? b->t->g[b->t->line[line].b].cl : b->len; }
/* The letters of a line from left to right. */
static int rvk_cells(const rvk_box *b, int line) {
    if (b->empty || line >= b->t->lines) return 0;
    rvt_text *t = b->t;
    rvt_line l = t->line[line];
    int count = l.b - l.a, n = 0, *order = rvt_order(t, l.a, l.b);
    if (count > K.cap) K.cell = rvw_mem(K.cell, (size_t)(K.cap = count + 32) * sizeof *K.cell);
    float x = t->rtl ? fmaxf(0, b->room - l.w) : 0;
    int tail = l.b;
    while (tail > l.a && (t->g[tail - 1].flags & G_SPACE)) tail--;
    if (t->rtl) for (int i = tail; i < l.b; i++) x -= t->g[i].adv;
    for (int i = 0; i < count; i++) {
        rvt_glyph *g = &t->g[order[i]];
        if (n && K.cell[n - 1].from == g->cl) K.cell[n - 1].w += g->adv;
        else K.cell[n++] = (rvk_cell){g->cl, -1, x, g->adv, g->level & 1};
        x += g->adv;
    }
    int end = rvk_end(b, line);
    for (int i = 0; i < n; i++) {
        rvk_cell *c = &K.cell[i];
        c->to = end;
        /* The next letter is beside it, on the side its direction says. */
        for (int k = 1; k < n && c->to == end; k++) for (int side = -k; side <= k; side += 2 * k)
            if (i + side >= 0 && i + side < n && K.cell[i + side].from > c->from && K.cell[i + side].from < c->to) { c->to = K.cell[i + side].from; if (k == 1) goto next; }
    next:;
    }
    return n;
}
static int rvk_line(const rvk_box *b, int at) {
    int lo = 0, hi = b->lines - 1;
    while (lo < hi) { int mid = (lo + hi + 1) / 2; if (rvk_start(b, mid) <= at) lo = mid; else hi = mid - 1; }
    return lo;
}
static float rvk_caret(const rvk_box *b, int line, int at) {
    int n = rvk_cells(b, line), last = -1;
    for (int i = 0; i < n; i++) {
        rvk_cell *c = &K.cell[i];
        if (at >= c->from && at < c->to) {
            float part = (float)(at - c->from) / (c->to - c->from) * c->w;
            return c->rtl ? c->x + c->w - part : c->x + part;
        }
        if (last < 0 || c->from > K.cell[last].from) last = i;
    }
    if (last < 0) return b->t->rtl && !b->empty ? b->room : 0;
    return K.cell[last].rtl ? K.cell[last].x : K.cell[last].x + K.cell[last].w;
}
static int rvk_at(const rvk_box *b, int line, float x) {
    line = line < 0 ? 0 : line >= b->lines ? b->lines - 1 : line;
    const wchar_t *s = rvk_text();
    int n = rvk_cells(b, line), i = 0, at;
    if (!n) return rvk_start(b, line);
    while (i < n - 1 && x >= K.cell[i].x + K.cell[i].w) i++;
    rvk_cell c = K.cell[i];
    float part = c.w > 0 ? fminf(fmaxf((x - c.x) / c.w, 0), 1) : 0;
    if (c.rtl) part = 1 - part;
    if (rvk_next(s, c.from) >= c.to) at = part < .5f ? c.from : c.to;
    else at = c.from + (int)(part * (c.to - c.from) + .5f);
    /* The end of a wrapped line is the start of the next one. */
    if (line < b->lines - 1 && at >= rvk_start(b, line + 1)) at = rvk_prev(s, rvk_start(b, line + 1));
    return at;
}
/* Draws the text of the field being typed in. */
static void rvk_draw(rvw_node *n, float alpha) {
    rvk_box b = rvk_place(n);
    float *ink = rvw_color(n);
    int line = rvk_line(&b, K.at);
    float at = rvk_caret(&b, line, K.at), high = b.t->high, thick = fmaxf(1, roundf(V.dpi)) / V.dpi, in = fmaxf(1, n->show[L_BW] - 2 * b.px);
    if (K.see) {
        K.see = false;
        if (at - K.x > in - thick) K.x = at - in + thick;
        if (at < K.x) K.x = at;
        if ((line + 1) * high - K.y > b.tall) K.y = (line + 1) * high - b.tall;
        if (line * high < K.y) K.y = line * high;
    }
    K.x = fminf(fmaxf(K.x, 0), fmaxf(0, b.room - in));
    K.y = fminf(fmaxf(K.y, 0), fmaxf(0, b.lines * high - b.tall));
    rvp_rect was = rvp.clip;
    rvw_clip(n, b.px, b.py, in, b.tall);
    int lo = min(K.at, K.mark), hi = max(K.at, K.mark), first = (int)(K.y / high), last = min(b.lines - 1, (int)((K.y + b.tall) / high));
    for (int i = first; i <= last && lo < hi && !b.empty; i++) {
        float top = b.py + i * high - K.y;
        int count = rvk_cells(&b, i);
        for (int k = 0; k < count; k++) {
            float x = K.cell[k].x, w = 0;
            for (; k < count && K.cell[k].from < hi && K.cell[k].to > lo; k++) {
                rvk_cell *c = &K.cell[k];
                float l = (float)(max(lo, c->from) - c->from) / (c->to - c->from) * c->w, r = (float)(min(hi, c->to) - c->from) / (c->to - c->from) * c->w;
                if (c->rtl) { float o = c->w - r; r = c->w - l; l = o; }
                if (w == 0) x = c->x + l;
                w = c->x + r - x;
            }
            if (w > 0) rvw_box(n, b.px + x - K.x, top, w, high, 0, 0, rvw_ink(ink, alpha * (V.away ? .14f : .26f)));
        }
        int end = rvk_end(&b, i);
        /* A chosen line break shows as a little space. */
        if (end >= lo && end < hi && n->value[end] == '\n') rvw_box(n, b.px + rvk_caret(&b, i, end) - K.x, top, n->num[P_SIZE] * .3f, high, 0, 0, rvw_ink(ink, alpha * (V.away ? .14f : .26f)));
    }
    rvt_draw(b.t, b.px - K.x, b.py - K.y, b.room, 0, 0, n->world, rvp_color(ink, alpha * (b.empty ? .45f : 1)));
    if (!K.dim && !V.away) {
        float x = roundf((b.px + at - K.x) * V.dpi) / V.dpi;
        rvw_box(n, x, b.py + line * high - K.y + high * .08f, thick, high * .84f, 0, 0, rvw_ink(ink, alpha));
    }
    rvp.clip = was;
}

/* ---- changing the text ---- */
static void rvk_told(void) {
    rvw_node *n = V.focus;
    n->type_size = 0; n->changed = V.paint = true;
    if (!n->edited) { n->edited = true; rvw_push(EV_CHANGE, n->id, NULL); }
}
static void rvk_save(void) {
    while (K.len > K.now) free(K.past[--K.len].text);
    if (K.len == 200) { free(K.past[0].text); memmove(K.past, K.past + 1, (size_t)(--K.len) * sizeof *K.past); }
    if (!K.past) K.past = rvw_mem(NULL, 202 * sizeof *K.past);
    K.past[K.len++] = (rvk_past){_wcsdup(rvk_text()), K.at};
    K.now = K.len;
}
/* Replaces the selection. `typed` letters are undone together. */
static void rvk_insert(const wchar_t *s, int n, bool typed) {
    rvw_node *f = V.focus;
    if (!f) return;
    int lo = min(K.at, K.mark), hi = max(K.at, K.mark);
    if (lo == hi && !n) return;
    bool same = typed && K.typed && lo == hi && !(n && *s == ' ');
    if (!same) rvk_save();
    const wchar_t *old = rvk_text();
    size_t len = wcslen(old);
    wchar_t *w = rvw_mem(NULL, (len - (size_t)(hi - lo) + (size_t)n + 1) * sizeof *w);
    memcpy(w, old, (size_t)lo * sizeof *w);
    int k = lo;
    for (int i = 0; i < n; i++) {
        wchar_t c = s[i];
        if (c == '\r') continue;
        if (c == '\n' && !rvw_tall(f)) c = ' ';
        if (c < 32 && c != '\n' && c != '\t') continue;
        w[k++] = c;
    }
    wcscpy(w + k, old + hi);
    free(f->value);
    f->value = w;
    rvk_go(k, false);
    K.typed = typed;
    rvk_told();
}
static void rvk_undo(bool again) {
    if (again ? K.now >= K.len - 1 : !K.now) return;
    if (!again && K.now == K.len) { rvk_save(); K.now--; }
    rvk_past *p = &K.past[again ? ++K.now : --K.now];
    free(V.focus->value);
    V.focus->value = _wcsdup(p->text);
    rvk_go(p->at, false);
    rvk_told();
}
static void rvk_pasted(void) {
    if (!V.edit || !V.focus) return;
    wchar_t *w = rvw_mem(NULL, (X.pasted_len + 1) * sizeof *w);
    rvk_insert(w, rvo_wide(X.pasted, (int)X.pasted_len, w), false);
    free(w);
}
static bool rvk_key(const char *key, bool ctrl, bool shift, bool alt) {
    rvw_node *n = V.focus;
    const wchar_t *s = rvk_text();
    int lo = min(K.at, K.mark), hi = max(K.at, K.mark);
    if (alt) return false;
#define IS(name) !strcmp(key, name)
    if (IS("escape")) { rvw_focus(NULL, false); return true; }
    if (IS("enter")) { if (rvw_tall(n) && !ctrl) rvk_insert(L"\n", 1, false); else rvw_push(EV_SUBMIT, n->id, NULL); return true; }
    if (IS("backspace") || IS("delete")) {
        bool back = *key == 'b';
        if (lo == hi) {
            /* Backspace takes accents off one at a time. */
            int to = ctrl ? rvk_word(s, K.at, back) : !back ? rvk_next(s, K.at) : K.at > 0 && rvs_is_mark((uint32_t)s[K.at - 1]) ? K.at - 1 : rvk_prev(s, K.at);
            K.mark = to;
            if (to == K.at) return true;
        }
        rvk_insert(L"", 0, false);
        return true;
    }
    if (IS("left") || IS("right")) {
        bool back = *key == 'l';
        rvw_type(n);
        /* In text that runs the other way, so do the arrows. */
        if (*s && n->type->rtl) back = !back;
        if (lo < hi && !shift && !ctrl) rvk_go(back ? lo : hi, false);
        else rvk_go(ctrl ? rvk_word(s, K.at, back) : back ? rvk_prev(s, K.at) : rvk_next(s, K.at), shift);
        return true;
    }
    bool up = IS("up") || IS("pageup"), down = IS("down") || IS("pagedown");
    if (up || down || IS("home") || IS("end")) {
        rvk_box b = rvk_place(n);
        int line = rvk_line(&b, K.at);
        if (!up && !down) {
            int to = *key == 'h' ? ctrl ? 0 : rvk_start(&b, line) : ctrl ? b.len : rvk_end(&b, line);
            if (*key == 'e' && !ctrl && line < b.lines - 1 && to == rvk_start(&b, line + 1)) to = rvk_prev(s, to);
            rvk_go(to, shift);
            return true;
        }
        if (!rvw_tall(n)) return true;
        float x = K.goal >= 0 ? K.goal : rvk_caret(&b, line, K.at);
        int by = key[4] || (up && key[2]) ? max(1, (int)(b.tall / b.t->high) - 1) : 1, to = line + (up ? -by : by);
        rvk_go(to < 0 ? 0 : to >= b.lines ? b.len : rvk_at(&b, to, x), shift);
        K.goal = x;
        return true;
    }
    if (!ctrl) return false;
    if (IS("a")) { rvk_go(0, false); rvk_go((int)wcslen(s), true); return true; }
    if (IS("c") || IS("x")) { if (lo < hi) { x_copy(s + lo, hi - lo); if (*key == 'x') rvk_insert(L"", 0, false); } return true; }
    if (IS("v")) { x_ask_paste(); return true; }
    if (IS("z")) { rvk_undo(shift); return true; }
    if (IS("y")) { rvk_undo(true); return true; }
#undef IS
    return false;
}

/* ---- the mouse ---- */
static int rvk_under(void) {
    rvk_box b = rvk_place(V.focus);
    float u = 0, v = 0;
    rvw_back(V.focus, V.mx, V.my, &u, &v);
    return rvk_at(&b, (int)floorf((v - b.py + K.y) / b.t->high), u - b.px + K.x);
}
static void rvk_click(int times, bool shift) {
    const wchar_t *s = rvk_text();
    int at = rvk_under();
    K.held = true;
    K.words = times == 2;
    if (times == 1) rvk_go(at, shift);
    else if (times == 2) {
        /* Just after a word still means the word. */
        if (at && !rvk_kind(s[at])) at--;
        int a = at, b = at, k = rvk_kind(s[at]);
        while (a > 0 && rvk_kind(s[a - 1]) == k && s[a - 1] != '\n') a--;
        while (s[b] && rvk_kind(s[b]) == k && s[b] != '\n') b++;
        rvk_go(a, false); rvk_go(b, true);
    } else {
        int a = at, b = at;
        while (a > 0 && s[a - 1] != '\n') a--;
        while (s[b] && s[b] != '\n') b++;
        rvk_go(a, false); rvk_go(b, true);
    }
}
static void rvk_drag(void) {
    if (!V.edit || !V.focus) return;
    int at = rvk_under();
    if (at != K.at && !(K.words && at >= min(K.at, K.mark) && at <= max(K.at, K.mark))) { K.words = false; rvk_go(at, true); }
}
static bool rvk_wheel(float by) {
    rvw_node *n = V.focus;
    if (!n || !rvw_tall(n) || !n->hot) return false;
    rvk_box b = rvk_place(n);
    float was = K.y;
    K.y = fminf(fmaxf(K.y - by, 0), fmaxf(0, b.lines * b.t->high - b.tall));
    if (K.y == was) return false;
    n->changed = V.paint = true;
    return true;
}
static void rvk_open(bool all) {
    int len = (int)wcslen(rvk_text());
    rvk_forget();
    K.x = K.y = 0;
    rvk_go(all ? 0 : len, false);
    if (all) rvk_go(len, true);
    if (!X.im && X.d) {
        /* Dead keys, compose keys and the user's input method. */
        extern char *setlocale(int, const char *);
        if (setlocale(0 /* LC_CTYPE */, "")) X.SetLocaleModifiers("");
        X.im = X.OpenIM(X.d, NULL, NULL, NULL);
        if (X.im) X.ic = X.CreateIC(X.im, "inputStyle", 0x408L, "clientWindow", V.win, "focusWindow", V.win, NULL);
        if (X.ic) X.SetICFocus(X.ic);
    }
}
