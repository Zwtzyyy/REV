/* Live updates. After an edit the new program starts next to the old one, which
 * writes its variables to a file. The new one takes over those whose type and
 * first value are still the same, shows its window in the same place, and only
 * then tells the old one to stop. If it never gets that far, the old one goes on. */
#define RVL_SAVE (WM_APP + 77) /* rvw_proc answers these */
#define RVL_STOP (WM_APP + 78)
static struct {
    rev_live_var *vars;
    uint64_t *first;
    int count;
    float ask_w, ask_h;
    float *scroll;
    uint32_t scrolls;
    HWND old;
    bool taken, front, wide, small, asked;
    double frozen;
} L;

/* The copy is made between two frames, never inside a handler. */
static void rvl_ask(void) { L.asked = true; }

REV_API void rev_keep_raw(rev_keep *k, void *v, size_t n) {
    if (k->load) {
        if (k->bad || n > k->len - k->at) { k->bad = true; memset(v, 0, n); return; }
        memcpy(v, k->p + k->at, n);
        k->at += n;
        return;
    }
    if (k->len + n > k->cap) {
        k->cap = (k->len + n) * 2;
        k->p = rvw_mem(k->p, k->cap);
    }
    memcpy(k->p + k->len, v, n);
    k->len += n;
}
/* How many follow. Each takes a byte or more, so a wrong number cannot ask for much memory. */
REV_API int64_t rev_keep_len(rev_keep *k, int64_t n) {
    rev_keep_raw(k, &n, 8);
    if (k->load && (n < 0 || (uint64_t)n > k->len - k->at)) { k->bad = true; return 0; }
    return n;
}
REV_API void rev_keep_bool(rev_keep *k, bool *v) {
    uint8_t b = k->load ? 0 : *v;
    rev_keep_raw(k, &b, 1);
    if (k->load) *v = b == 1;
}
REV_API void rev_keep_str(rev_keep *k, rev_str *v) {
    int64_t n = rev_keep_len(k, k->load ? 0 : rev_str_len(*v));
    if (!k->load) { rev_keep_raw(k, (void *)rev_str_ptr(v), (size_t)n); return; }
    *v = k->bad ? (rev_str){0} : rev_copy((const char *)k->p + k->at, n);
    if (!k->bad) k->at += (size_t)n;
}
static uint64_t rvl_mark(const uint8_t *p, size_t n) {
    uint64_t h = 0xcbf29ce484222325u;
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x100000001b3u;
    return h;
}
static void rvl_scrolls(rvw_node *n, rev_keep *k, uint32_t *at) {
    if (n->kind == IS_SCROLL) {
        if (k) rev_keep_raw(k, &n->scroll_goal, 4);
        else if (*at < L.scrolls) n->scroll = n->scroll_goal = fminf(fmaxf(L.scroll[*at], 0), n->inner);
        ++*at;
    }
    for (rvw_node *c = n->kid; c; c = c->next) rvl_scrolls(c, k, at);
}
static wchar_t *rvl_path(const wchar_t *name) {
#ifdef REV_INSPECT
    const wchar_t *dir = _wgetenv(L"REV_INSPECT_STATE"), *mid = L"";
#else
    const wchar_t *dir = _wgetenv(L"REV_LIVE"), *mid = L"\\";
#endif
    if (!dir || !*dir) return NULL;
    size_t n = wcslen(dir) + wcslen(name) + 2;
    wchar_t *p = rvw_mem(NULL, n * sizeof *p);
    _snwprintf(p, n, L"%ls%ls%ls", dir, mid, name);
    p[n - 1] = 0;
    return p;
}
/* Another program may be waiting for this file, so it appears when it is whole. */
static bool rvl_write(const wchar_t *name, const void *data, size_t n) {
    wchar_t *to = rvl_path(name), *part = rvl_path(name[0] ? L"part" : L".part");
    bool ok = false;
    FILE *f = to ? _wfopen(part, L"wb") : NULL;
    if (f) {
        ok = fwrite(data, 1, n, f) == n;
        ok = !fclose(f) && ok && MoveFileExW(part, to, MOVEFILE_REPLACE_EXISTING);
    }
    free(to); free(part);
    return ok;
}
static uint8_t *rvl_read(const wchar_t *name, size_t *n) {
    wchar_t *from = rvl_path(name);
    FILE *f = from ? _wfopen(from, L"rb") : NULL;
    free(from);
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    rewind(f);
    uint8_t *p = size > 0 ? rvw_mem(NULL, (size_t)size + 1) : NULL;
    if (p) { *n = fread(p, 1, (size_t)size, f); p[*n] = 0; }
    fclose(f);
    return p;
}
static void rvl_save(const wchar_t *name) {
    rev_keep k = {0};
    int32_t at[8] = {0};
    char mark[8] = "REVLIV1";
    rev_keep_raw(&k, mark, 8);
#ifndef REV_INSPECT
    RECT r;
    WINDOWPLACEMENT w = {.length = sizeof w};
    GetWindowRect(V.win, &r);
    if ((IsIconic(V.win) || IsZoomed(V.win)) && GetWindowPlacement(V.win, &w)) r = w.rcNormalPosition;
    at[0] = r.left; at[1] = r.top; at[2] = r.right; at[3] = r.bottom;
    at[4] = 1 | (IsZoomed(V.win) ? 2 : 0) | (IsIconic(V.win) ? 4 : 0) | (GetForegroundWindow() == V.win ? 8 : 0);
#endif
    rev_keep_raw(&k, at, sizeof at);
    rev_keep_raw(&k, &L.ask_w, 4); rev_keep_raw(&k, &L.ask_h, 4);
    uint32_t n = 0, none = 0;
    size_t place = k.len;
    rev_keep_raw(&k, &n, 4);
    if (V.root) rvl_scrolls(V.root, &k, &none);
    memcpy(k.p + place, &none, 4);
    n = (uint32_t)L.count;
    rev_keep_raw(&k, &n, 4);
    for (int i = 0; i < L.count; i++) {
        rev_live_var *v = &L.vars[i];
        uint32_t len = (uint32_t)strlen(v->name);
        rev_keep_raw(&k, &len, 4); rev_keep_raw(&k, (void *)v->name, len);
        rev_keep_raw(&k, &v->type, 8); rev_keep_raw(&k, &L.first[i], 8);
        uint64_t size = 0;
        place = k.len;
        rev_keep_raw(&k, &size, 8);
        v->keep(&k, v->at);
        size = k.len - place - 8;
        memcpy(k.p + place, &size, 8);
    }
    if (!rvl_write(name, k.p, k.len)) {
#ifdef REV_INSPECT
        fprintf(stderr, "inspect: cannot write the state file\n"); exit(2);
#endif
    }
    free(k.p);
}
static void rvl_load(uint8_t *p, size_t len) {
    rev_keep k = {.p = p, .len = len, .load = true};
    char mark[8];
    int32_t at[8];
    float w, h;
    uint32_t n = 0;
    rev_keep_raw(&k, mark, 8); rev_keep_raw(&k, at, sizeof at);
    rev_keep_raw(&k, &w, 4); rev_keep_raw(&k, &h, 4); rev_keep_raw(&k, &n, 4);
    if (k.bad || memcmp(mark, "REVLIV1", 8) || n > (len - k.at) / 4) return;
    L.scrolls = n;
    L.scroll = rvw_mem(NULL, n * 4 + 1);
    rev_keep_raw(&k, L.scroll, n * 4);
#ifndef REV_INSPECT
    if (at[4] & 1) {
        /* A size that was edited wins over the one the window had. */
        bool same = w == L.ask_w && h == L.ask_h;
        SetWindowPos(V.win, NULL, at[0], at[1], at[2] - at[0], at[3] - at[1], SWP_NOZORDER | SWP_NOACTIVATE | (same ? 0 : SWP_NOSIZE));
        L.wide = at[4] & 2; L.small = at[4] & 4; L.front = at[4] & 8;
        rvw_surface();
    }
#endif
    rev_keep_raw(&k, &n, 4);
    for (uint32_t i = 0; i < n && !k.bad; i++) {
        uint32_t size = 0;
        uint64_t type, first, data = 0;
        rev_keep_raw(&k, &size, 4);
        const char *name = (const char *)k.p + k.at;
        if (k.bad || size > len - k.at) return;
        k.at += size;
        rev_keep_raw(&k, &type, 8); rev_keep_raw(&k, &first, 8); rev_keep_raw(&k, &data, 8);
        if (k.bad || data > len - k.at) return;
        for (int j = 0; j < L.count; j++) {
            rev_live_var *v = &L.vars[j];
            if (strlen(v->name) != size || memcmp(v->name, name, size) || v->type != type || L.first[j] != first) continue;
            rev_keep one = {.p = k.p + k.at, .len = (size_t)data, .load = true};
            v->keep(&one, v->at);
            break;
        }
        k.at += (size_t)data;
    }
}
REV_API void rev_view_live(rev_live_var *vars, int count) {
    L.vars = vars; L.count = count;
    L.first = rvw_mem(L.first, (size_t)count * 8 + 1);
    for (int i = 0; i < count; i++) {
        rev_keep k = {0};
        vars[i].keep(&k, vars[i].at);
        L.first[i] = rvl_mark(k.p, k.len);
        free(k.p);
    }
    if (L.taken) return;
    L.taken = true;
    size_t n = 0;
    uint8_t *p = NULL;
#ifdef REV_INSPECT
    p = rvl_read(L"", &n);
#else
    char *was = (char *)rvl_read(L"window", &n);
    wchar_t kind[16] = L"";
    if (was) L.old = (HWND)(uintptr_t)strtoull(was, NULL, 10);
    free(was);
    if (!L.old || !GetClassNameW(L.old, kind, 16) || wcscmp(kind, L"REV_VIEW")) { L.old = NULL; return; }
    DWORD pid = 0;
    GetWindowThreadProcessId(L.old, &pid);
    if (pid == GetCurrentProcessId() || !PostMessageW(L.old, RVL_SAVE, 0, 0)) { L.old = NULL; return; }
    for (int i = 0; i < 300 && !p && IsWindow(L.old); i++) {
        p = rvl_read(L"state", &n);
        if (!p) Sleep(10);
    }
    wchar_t *used = rvl_path(L"state");
    if (used) DeleteFileW(used);
    free(used);
#endif
    if (p) rvl_load(p, n);
    free(p);
}
/* After the first layout, when it is known how far things scroll. */
static void rvl_scroll_back(void) {
    uint32_t have = 0, at = 0;
    rev_keep k = {0};
    if (!L.scroll) return;
    rvl_scrolls(V.root, &k, &have);
    if (have == L.scrolls && have) { rvl_scrolls(V.root, NULL, &at); V.again = true; }
    free(k.p); free(L.scroll);
    L.scroll = NULL;
}
#ifndef REV_INSPECT
static void rvl_show(void) {
    if (L.old) {
        SetWindowPos(V.win, L.old, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        ShowWindow(V.win, L.small ? SW_SHOWMINNOACTIVE : L.wide ? SW_SHOWMAXIMIZED : SW_SHOWNOACTIVATE);
        if (L.front) SetForegroundWindow(V.win);
    } else ShowWindow(V.win, SW_SHOWDEFAULT);
    char text[64];
    int n = snprintf(text, sizeof text, "%llu %lu", (unsigned long long)(uintptr_t)V.win, (unsigned long)GetCurrentProcessId());
    rvl_write(L"window", text, (size_t)n);
    if (L.old) PostMessageW(L.old, RVL_STOP, 0, 0);
    L.old = NULL;
}
/* True while a newer program is starting, so that nothing changes after the save. */
static bool rvl_waits(void) {
    if (L.asked) {
        L.asked = false;
        L.frozen = rvw_now() + 5000;
        AllowSetForegroundWindow(ASFW_ANY);
        rvl_save(L"state");
    }
    if (!L.frozen) return false;
    if (rvw_now() > L.frozen) { L.frozen = 0; return false; }
    MsgWaitForMultipleObjectsEx(0, NULL, 50, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    return true;
}
#endif
