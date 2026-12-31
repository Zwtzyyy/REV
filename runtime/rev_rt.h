/* Rev runtime. Included at the top of every generated C file.
 * With REV_CHECKED, freed memory is overwritten and leaks are reported. */
#include <dirent.h>
#include <errno.h>
#include <inttypes.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#ifdef _WIN32
#ifdef REV_NET
#include <winsock2.h>
#include <ws2tcpip.h>
#endif
#if defined(REV_UI) || defined(REV_SOUND) || defined(REV_PICK) || defined(REV_COMPUTE) || defined(REV_VIEW)
#include <windows.h>
#include <mmsystem.h>
#endif
#include <direct.h>
#include <fcntl.h>
#include <io.h>
#else
#include <pthread.h>
#ifdef REV_NET
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#endif

#define REV_COLD __attribute__((cold, noinline, noreturn, unused))
#define REV_FN static inline __attribute__((unused))
#define REV_UNLIKELY(x) __builtin_expect(!!(x), 0)

/* cap == 0: not owned (literal or empty).
 * cap > 0: heap-allocated (ptr, len, cap).
 * cap < 0 (tag & 0x80): SSO inline string, len = tag & 0x1F (1..=23), bytes in buf. */
typedef union {
    struct {
        char *ptr;
        int64_t len, cap;
    };
    struct {
        char buf[23];
        uint8_t tag;
    };
} rev_str;

REV_FN int64_t rev_str_len(rev_str s) {
    return s.cap < 0 ? (int64_t)(s.tag & 0x1Fu) : s.len;
}
REV_FN const char *rev_str_ptr(const rev_str *s) {
    return s->cap < 0 ? s->buf : s->ptr;
}
REV_FN char *rev_str_mptr(rev_str *s) {
    return s->cap < 0 ? s->buf : s->ptr;
}

typedef struct L_rev_str {
    rev_str *ptr;
    int64_t len, cap;
} L_rev_str;

static const char *const rev_files[];

/* ---- panics ---- */

REV_COLD static void rev_panic(const char *msg, int line, int col) {
    fflush(stdout);
    fprintf(stderr, "panic: %s\n  --> %s:%d:%d\n", msg, rev_files[line >> 20], line & 0xfffff, col);
    exit(101);
}
/* REV_PANIC_HOOK */
REV_COLD static void rev_panic_index(int64_t i, int64_t len, int line, int col) {
    char buf[128];
    snprintf(buf, sizeof buf, "index %" PRId64 " is out of range for a list of length %" PRId64, i, len);
    rev_panic(buf, line, col);
}
REV_COLD static void rev_panic_memory(void) {
    fflush(stdout);
    fputs("panic: out of memory\n", stderr);
    exit(101);
}
REV_FN void rev_index(int64_t i, int64_t len, int line, int col) {
    if (REV_UNLIKELY((uint64_t)i >= (uint64_t)len)) rev_panic_index(i, len, line, col);
}

/* ---- memory ---- */

#ifdef REV_CHECKED
static int64_t rev_live;
#endif

REV_FN void *rev_alloc(int64_t count, size_t size) {
    size_t bytes;
    if (__builtin_mul_overflow((uint64_t)count, size, &bytes) || bytes > INT64_MAX) rev_panic_memory();
    void *p = malloc(bytes ? bytes : 1);
    if (!p) rev_panic_memory();
#ifdef REV_CHECKED
    memset(p, 0xCD, bytes);
    __atomic_add_fetch(&rev_live, 1, __ATOMIC_RELAXED);
#endif
    return p;
}
REV_FN void rev_free(void *p, int64_t count, size_t size) {
#ifdef REV_CHECKED
    memset(p, 0xDD, (size_t)count * size);
    __atomic_sub_fetch(&rev_live, 1, __ATOMIC_RELAXED);
#endif
    (void)count, (void)size;
    free(p);
}
/* Moves `len` items into a larger block. */
REV_FN void *rev_grow(void *old, int64_t len, int64_t old_cap, int64_t new_cap, size_t size) {
#ifndef REV_CHECKED
    size_t bytes;
    if (__builtin_mul_overflow((uint64_t)new_cap, size, &bytes) || bytes > INT64_MAX) rev_panic_memory();
    void *p = realloc(old_cap ? old : NULL, bytes ? bytes : 1);
    if (!p) rev_panic_memory();
    (void)len;
#else
    void *p = rev_alloc(new_cap, size);
    if (len) memcpy(p, old, (size_t)len * size);
    if (old_cap) rev_free(old, old_cap, size);
#endif
    return p;
}

/* ---- text ---- */

REV_FN void rev_drop_str(rev_str *s) {
    if (s->cap > 0) rev_free(s->ptr, s->cap, 1);
}
REV_FN rev_str rev_clone_str(const rev_str *s) {
    if (s->cap <= 0) return *s;
    rev_str r = {rev_alloc(s->len, 1), s->len, s->len ? s->len : 1};
    if (s->len) memcpy(r.ptr, s->ptr, (size_t)s->len);
    return r;
}
REV_FN bool rev_str_eq(rev_str a, rev_str b) {
    int64_t al = rev_str_len(a), bl = rev_str_len(b);
    return al == bl && (al == 0 || memcmp(rev_str_ptr(&a), rev_str_ptr(&b), (size_t)al) == 0);
}
REV_FN int rev_str_cmp(rev_str a, rev_str b) {
    int64_t al = rev_str_len(a), bl = rev_str_len(b);
    int64_t m = al < bl ? al : bl;
    int r = m ? memcmp(rev_str_ptr(&a), rev_str_ptr(&b), (size_t)m) : 0;
    return r ? r : (al < bl ? -1 : (al > bl ? 1 : 0));
}
/* The first eight bytes as a number. If it is less, the text comes first. */
REV_FN uint64_t rev_str_early(rev_str s) {
    int64_t n = rev_str_len(s);
    uint64_t x = 0;
    if (n > 0) memcpy(&x, rev_str_ptr(&s), n < 8 ? (size_t)n : 8);
    return __builtin_bswap64(x);
}
REV_FN uint64_t rev_hash_u64(uint64_t x) {
    x ^= x >> 30;
    x *= 0xBF58476D1CE4E5B9ULL;
    x ^= x >> 27;
    x *= 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}
REV_FN uint64_t rev_hash_str(rev_str s) {
    int64_t n = rev_str_len(s);
    const unsigned char *p = (const unsigned char *)rev_str_ptr(&s);
    uint64_t h = 0xCBF29CE484222325ULL;
    for (int64_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= 0x100000001B3ULL;
    }
    return rev_hash_u64(h);
}
/* Appends to `out`, or prints if `out` is NULL. `p` may point into `out`. */
static __attribute__((unused)) void rev_put(rev_str *out, const char *p, int64_t n) {
    if (n == 0) return;
    if (!out) {
        fwrite(p, 1, (size_t)n, stdout);
        return;
    }
    int64_t olen = rev_str_len(*out), need;
    if (__builtin_add_overflow(olen, n, &need) || need > INT64_MAX / 2) rev_panic_memory();
    if (out->cap <= 0 && need <= 23) {
        if (out->cap == 0 && olen > 0) {
            char tmp[23];
            memcpy(tmp, out->ptr, (size_t)olen);
            memcpy(out->buf, tmp, (size_t)olen);
        }
        memcpy(out->buf + olen, p, (size_t)n);
        out->tag = (uint8_t)(0x80u | (unsigned)need);
        return;
    }
    if (out->cap > 0 && need <= out->cap) {
        memcpy(out->ptr + olen, p, (size_t)n);
        out->len = need;
        return;
    }
    int64_t cap = need < 32 ? 32 : (out->cap > 0 && out->cap <= INT64_MAX / 2 && out->cap * 2 >= need ? out->cap * 2 : need);
    if (out->cap > 0) {
        bool self = (p >= out->ptr && p < out->ptr + olen);
        int64_t off = self ? (int64_t)(p - out->ptr) : 0;
        char *fresh = (char *)rev_grow(out->ptr, olen, out->cap, cap, 1);
        memcpy(fresh + olen, self ? fresh + off : p, (size_t)n);
        out->ptr = fresh;
        out->len = need;
        out->cap = cap;
    } else {
        const char *optr = rev_str_ptr(out);
        bool self = (olen > 0 && p >= optr && p < optr + olen);
        int64_t off = self ? (int64_t)(p - optr) : 0;
        char *fresh = (char *)rev_alloc(cap, 1);
        if (olen) memcpy(fresh, optr, (size_t)olen);
        memcpy(fresh + olen, self ? fresh + off : p, (size_t)n);
        out->ptr = fresh;
        out->len = need;
        out->cap = cap;
    }
}
REV_FN void rev_put_str(rev_str *out, rev_str s) { rev_put(out, rev_str_ptr(&s), rev_str_len(s)); }
REV_FN void rev_put_bool(rev_str *out, bool b) { b ? rev_put(out, "true", 4) : rev_put(out, "false", 5); }
static __attribute__((unused)) void rev_put_u64(rev_str *out, uint64_t v) {
    char buf[20];
    int i = 20;
    do buf[--i] = (char)('0' + v % 10);
    while (v /= 10);
    rev_put(out, buf + i, 20 - i);
}
REV_FN void rev_put_i64(rev_str *out, int64_t v) {
    if (v < 0) rev_put(out, "-", 1);
    rev_put_u64(out, v < 0 ? 0 - (uint64_t)v : (uint64_t)v);
}
/* The shortest text that reads back as the same number. */
static __attribute__((unused)) void rev_put_float(rev_str *out, double v, bool is32) {
    if (isnan(v)) {
        rev_put(out, "nan", 3);
        return;
    }
    if (isinf(v)) {
        v < 0 ? rev_put(out, "-inf", 4) : rev_put(out, "inf", 3);
        return;
    }
    char buf[40];
    int n = 0;
    for (int digits = is32 ? 6 : 15; digits <= 17; digits++) {
        n = snprintf(buf, sizeof buf, "%.*g", digits, v);
        if (is32 ? strtof(buf, NULL) == (float)v : strtod(buf, NULL) == v) break;
    }
    rev_put(out, buf, n);
    if (!strpbrk(buf, ".e")) rev_put(out, ".0", 2);
}

/* ---- the outside world (see src/builtins.rs) ----
 * Functions taking `out` return whether it holds a value. For files, `out`
 * holds the error message instead when they return false. */

#ifdef _WIN32
#if !defined(REV_NET) && !defined(REV_UI) && !defined(REV_SOUND) && !defined(REV_PICK) && !defined(REV_COMPUTE) && !defined(REV_VIEW)
__declspec(dllimport) int __stdcall MultiByteToWideChar(unsigned, unsigned long, const char *, int, wchar_t *, int);
__declspec(dllimport) int __stdcall WideCharToMultiByte(unsigned, unsigned long, const wchar_t *, int, char *, int, const char *, int *);
__declspec(dllimport) wchar_t *__stdcall GetCommandLineW(void);
__declspec(dllimport) wchar_t **__stdcall CommandLineToArgvW(const wchar_t *, int *);
__declspec(dllimport) unsigned __stdcall GetConsoleCP(void);
__declspec(dllimport) unsigned __stdcall GetConsoleOutputCP(void);
__declspec(dllimport) int __stdcall SetConsoleCP(unsigned);
__declspec(dllimport) int __stdcall SetConsoleOutputCP(unsigned);
__declspec(dllimport) void __stdcall Sleep(unsigned long);
__declspec(dllimport) void *__stdcall CreateThread(void *, size_t, unsigned long (__stdcall *)(void *), void *, unsigned long, unsigned long *);
__declspec(dllimport) unsigned long __stdcall WaitForSingleObject(void *, unsigned long);
__declspec(dllimport) int __stdcall CloseHandle(void *);
#endif
static unsigned rev_old_in, rev_old_out;
static void rev_restore_console(void) {
    if (rev_old_in) SetConsoleCP(rev_old_in);
    if (rev_old_out) SetConsoleOutputCP(rev_old_out);
}
#endif
static int rev_argc;
static char **rev_argv;

/* How `rev run --live` carries variables over; see live.h. Goes both ways. */
typedef struct { uint8_t *p; size_t len, cap, at; bool load, bad; } rev_keep;
typedef struct { const char *name; uint64_t type; void *at; void (*keep)(rev_keep *k, void *v); } rev_live_var;
#define REV_API static __attribute__((unused))

REV_FN rev_str rev_copy(const char *p, int64_t n) {
    rev_str r = {0};
    rev_put(&r, p, n);
    return r;
}
REV_FN rev_str rev_from_cstr(const char *p) {
    return p ? rev_copy(p, (int64_t)strlen(p)) : (rev_str){0};
}
REV_FN char *rev_to_cstr(rev_str s) {
    int64_t n = rev_str_len(s);
    char *p = (char *)rev_alloc(n + 1, 1);
    if (n) memcpy(p, rev_str_ptr(&s), (size_t)n);
    p[n] = 0;
    return p;
}
REV_API void rev_add_str(L_rev_str *l, rev_str s) {
    if (l->len == l->cap) {
        int64_t cap = l->cap ? l->cap * 2 : 4;
        l->ptr = rev_grow(l->ptr, l->len, l->cap, cap, sizeof s);
        l->cap = cap;
    }
    l->ptr[l->len++] = s;
}
REV_API bool rev_is_utf8(const unsigned char *p, int64_t n) {
    for (int64_t i = 0; i < n;) {
        unsigned c = p[i];
        int more = c < 0x80 ? 0 : c >= 0xC2 && c < 0xE0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : c >= 0xF0 && c < 0xF5 ? 3 : -1;
        if (more < 0 || more >= n - i) return false;
        for (int k = 1; k <= more; k++)
            if ((p[i + k] & 0xC0) != 0x80) return false;
        if (more > 1) { /* overlong, surrogate or too large */
            unsigned d = p[i + 1];
            if ((c == 0xE0 && d < 0xA0) || (c == 0xED && d > 0x9F) || (c == 0xF0 && d < 0x90) || (c == 0xF4 && d > 0x8F)) return false;
        }
        i += more + 1;
    }
    return true;
}
REV_API bool rev_input(rev_str prompt, rev_str *out, int line, int col) {
    rev_put_str(NULL, prompt);
    fflush(stdout);
    int c = getc(stdin);
    if (c == EOF) return false;
    for (; c != EOF && c != '\n'; c = getc(stdin)) {
        char ch = (char)c;
        rev_put(out, &ch, 1);
    }
    int64_t olen = rev_str_len(*out);
    if (olen && rev_str_ptr(out)[olen - 1] == '\r') {
        if (out->cap < 0) out->tag = (uint8_t)(0x80u | (unsigned)(olen - 1));
        else out->len--;
        olen--;
    }
    char *op = rev_str_mptr(out);
    if (!rev_is_utf8((unsigned char *)op, olen))
        for (int64_t i = 0; i < olen; i++)
            if (op[i] & 0x80) op[i] = '?';
    return true;
}
REV_API L_rev_str rev_args(int line, int col) {
    L_rev_str r = {0};
#ifdef _WIN32
    int n = 0;
    wchar_t **list = CommandLineToArgvW(GetCommandLineW(), &n);
    for (int i = 1; list && i < n; i++) {
        int len = WideCharToMultiByte(65001, 0, list[i], -1, NULL, 0, NULL, NULL);
        char *p = malloc(len > 0 ? (size_t)len : 1);
        if (!p) rev_panic_memory();
        WideCharToMultiByte(65001, 0, list[i], -1, p, len, NULL, NULL);
        rev_add_str(&r, rev_copy(p, len > 0 ? len - 1 : 0));
        free(p);
    }
#else
    for (int i = 1; i < rev_argc; i++) {
        int64_t n = (int64_t)strlen(rev_argv[i]);
        rev_add_str(&r, rev_is_utf8((unsigned char *)rev_argv[i], n) ? rev_copy(rev_argv[i], n) : rev_copy("?", 1));
    }
#endif
    return r;
}
REV_API bool rev_file_error(rev_str *out, const char *doing, rev_str path, const char *why) {
    rev_drop_str(out);
    *out = (rev_str){0};
    rev_put(out, doing, (int64_t)strlen(doing));
    rev_put_str(out, path);
    rev_put(out, ": ", 2);
    rev_put(out, why, (int64_t)strlen(why));
    return false;
}
#ifdef _WIN32
/* Windows' own form of a path; NULL if it cannot be one. Free it with free(). */
REV_API wchar_t *rev_wide(rev_str s) {
    int64_t n = rev_str_len(s);
    const char *p = rev_str_ptr(&s);
    if (n == 0 || memchr(p, 0, (size_t)n) || n > 1 << 20) { errno = ENOENT; return NULL; }
    wchar_t *w = malloc(((size_t)n + 1) * sizeof *w);
    if (!w) rev_panic_memory();
    w[MultiByteToWideChar(65001, 0, p, (int)n, w, (int)n)] = 0;
    return w;
}
REV_API rev_str rev_narrow(const wchar_t *w) {
    int n = WideCharToMultiByte(65001, 0, w, -1, NULL, 0, NULL, NULL);
    char *p = malloc(n > 0 ? (size_t)n : 1);
    if (!p) rev_panic_memory();
    WideCharToMultiByte(65001, 0, w, -1, p, n, NULL, NULL);
    rev_str s = rev_copy(p, n > 0 ? n - 1 : 0);
    free(p);
    return s;
}
#define rev_path rev_wide
typedef wchar_t rev_char;
#else
typedef char rev_char;
REV_API char *rev_path(rev_str s) {
    int64_t n = rev_str_len(s);
    const char *p = rev_str_ptr(&s);
    if (n == 0 || memchr(p, 0, (size_t)n) || n > 1 << 20) { errno = ENOENT; return NULL; }
    char *c = malloc((size_t)n + 1);
    if (!c) rev_panic_memory();
    memcpy(c, p, (size_t)n);
    c[n] = 0;
    return c;
}
#endif
/* how: r, w or a */
REV_API FILE *rev_open(rev_str path, char how) {
    rev_char *name = rev_path(path);
    if (!name) return NULL;
#ifdef _WIN32
    FILE *f = _wfopen(name, how == 'w' ? L"wb" : how == 'a' ? L"ab" : L"rb");
#else
    FILE *f = fopen(name, how == 'w' ? "wb" : how == 'a' ? "ab" : "rb");
#endif
    int why = errno;
    free(name);
    errno = why;
    return f;
}
REV_API bool rev_read_file(rev_str path, rev_str *out, int line, int col) {
    FILE *f = rev_open(path, 'r');
    if (!f) return rev_file_error(out, "cannot open ", path, strerror(errno));
    char buf[16384];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) rev_put(out, buf, (int64_t)n);
    int why = ferror(f) ? errno : 0;
    fclose(f);
    if (why) return rev_file_error(out, "cannot read ", path, strerror(why));
    if (!rev_is_utf8((unsigned char *)rev_str_ptr(out), rev_str_len(*out))) return rev_file_error(out, "cannot read ", path, "it is not UTF-8 text");
    return true;
}
REV_API bool rev_write_file(rev_str path, rev_str text, rev_str *out, int line, int col) {
    FILE *f = rev_open(path, 'w');
    if (!f) return rev_file_error(out, "cannot open ", path, strerror(errno));
    int64_t tlen = rev_str_len(text);
    bool ok = tlen == 0 || fwrite(rev_str_ptr(&text), 1, (size_t)tlen, f) == (size_t)tlen;
    int why = errno;
    if (fclose(f) != 0 && ok) ok = false, why = errno;
    return ok || rev_file_error(out, "cannot write ", path, strerror(why));
}
/* True unless the system says there is no such file. */
REV_API bool rev_file_exists(rev_str path, int line, int col) {
    FILE *f = rev_open(path, 'r');
    if (f) fclose(f);
    return f || errno != ENOENT;
}
/* Seconds since some fixed moment. */
REV_API double rev_clock(int line, int col) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}
REV_API int64_t rev_time_ns(int line, int col) {
    (void)line; (void)col;
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000000LL + (int64_t)t.tv_nsec;
}
REV_API bool rev_file_append(rev_str path, rev_str text, rev_str *out, int line, int col) {
    (void)line; (void)col;
    FILE *f = rev_open(path, 'a');
    if (!f) return rev_file_error(out, "cannot open ", path, strerror(errno));
    int64_t tlen = rev_str_len(text);
    bool ok = tlen == 0 || fwrite(rev_str_ptr(&text), 1, (size_t)tlen, f) == (size_t)tlen;
    int why = errno;
    if (fclose(f) != 0 && ok) { ok = false; why = errno; }
    return ok || rev_file_error(out, "cannot write ", path, strerror(why));
}
REV_API bool rev_file_delete(rev_str path, rev_str *out, int line, int col) {
    (void)line; (void)col;
    rev_char *name = rev_path(path);
    int rc = -1;
#ifdef _WIN32
    if (name) rc = _wremove(name);
#else
    if (name) rc = remove(name);
#endif
    int why = errno;
    free(name);
    return rc == 0 || rev_file_error(out, "cannot delete ", path, strerror(why));
}
/* Folders in between are made too. One that is already there is fine. */
REV_API bool rev_make_dir(rev_str path, rev_str *out, int line, int col) {
    (void)line; (void)col;
    rev_char *name = rev_path(path);
    int rc = -1;
    for (rev_char *c = name; c; c++) {
        bool end = !*c, cut = c != name && (*c == '/' || (*c == '\\' && sizeof(rev_char) > 1));
        if (!end && !cut) continue;
        rev_char was = *c;
        *c = 0;
#ifdef _WIN32
        struct _stat64 s;
        rc = _wmkdir(name);
        /* The start of a path, such as C:, cannot be made. Only the end counts. */
        if (rc && end && errno == EEXIST && !_wstat64(name, &s) && (s.st_mode & _S_IFDIR)) rc = 0;
#else
        struct stat s;
        rc = mkdir(name, 0777);
        if (rc && end && errno == EEXIST && !stat(name, &s) && S_ISDIR(s.st_mode)) rc = 0;
#endif
        *c = was;
        if (end) break;
    }
    int why = errno;
    free(name);
    return rc == 0 || rev_file_error(out, "cannot make ", path, strerror(why));
}
REV_API bool rev_is_dir(rev_str path, int line, int col) {
    (void)line; (void)col;
    rev_char *name = rev_path(path);
    bool yes = false;
    if (name) {
#ifdef _WIN32
        struct _stat64 s;
        yes = !_wstat64(name, &s) && (s.st_mode & _S_IFDIR);
#else
        struct stat s;
        yes = !stat(name, &s) && S_ISDIR(s.st_mode);
#endif
    }
    free(name);
    return yes;
}
REV_API bool rev_list_dir(rev_str path, L_rev_str *out_list, rev_str *err_out, int line, int col) {
    (void)line; (void)col;
    rev_str here = rev_copy(".", 1);
    rev_char *name = rev_path(rev_str_len(path) ? path : here);
    rev_drop_str(&here);
    L_rev_str list = {0};
#ifdef _WIN32
    _WDIR *d = name ? _wopendir(name) : NULL;
    int why = errno;
    free(name);
    if (!d) return rev_file_error(err_out, "cannot list ", path, strerror(why));
    for (struct _wdirent *e; (e = _wreaddir(d));)
        if (wcscmp(e->d_name, L".") && wcscmp(e->d_name, L"..")) rev_add_str(&list, rev_narrow(e->d_name));
    _wclosedir(d);
#else
    DIR *d = name ? opendir(name) : NULL;
    int why = errno;
    free(name);
    if (!d) return rev_file_error(err_out, "cannot list ", path, strerror(why));
    for (struct dirent *e; (e = readdir(d));) {
        int64_t n = (int64_t)strlen(e->d_name);
        if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..") && rev_is_utf8((unsigned char *)e->d_name, n)) rev_add_str(&list, rev_copy(e->d_name, n));
    }
    closedir(d);
#endif
    *out_list = list;
    return true;
}
REV_API int64_t rev_byte_at(rev_str s, int64_t i, int line, int col) {
    int64_t n = rev_str_len(s);
    rev_index(i, n, line, col);
    return (int64_t)(unsigned char)rev_str_ptr(&s)[i];
}
REV_API rev_str rev_pack_u32_le(int64_t n, int line, int col) {
    if (n < 0 || n > UINT32_MAX) rev_panic("value outside u32 range", line, col);
    unsigned char bytes[4];
    for (int i=0; i<4; ++i) bytes[i] = (unsigned char)(n >> (8*i));
    return rev_copy((const char *)bytes, 4);
}
REV_API bool rev_read_u32_le(rev_str data, int64_t offset, int64_t *out, int line, int col) {
    if (offset < 0 || offset > rev_str_len(data)-4) return false;
    const unsigned char *p = (const unsigned char *)rev_str_ptr(&data)+offset;
    *out = (int64_t)p[0] | ((int64_t)p[1]<<8) | ((int64_t)p[2]<<16) | ((int64_t)p[3]<<24);
    return true;
}
REV_API rev_str rev_char_from(int64_t code, int line, int col) {
    if (code < 0 || code > 255) rev_panic("byte value out of range 0..255", line, col);
    char c = (char)(unsigned char)code;
    return rev_copy(&c, 1);
}
REV_API rev_str rev_to_hex(int64_t v, int line, int col) {
    (void)line; (void)col;
    char buf[16];
    uint64_t u = (uint64_t)v;
    int i = 16;
    do {
        unsigned d = (unsigned)(u & 15u);
        buf[--i] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
        u >>= 4;
    } while (u);
    return rev_copy(buf + i, 16 - i);
}
/* An environment value as UTF-8, or NULL. The caller frees it. */
REV_FN char *rev_env_text(const char *key) {
#ifdef _WIN32
    rev_str k = rev_copy(key, (int64_t)strlen(key));
    wchar_t *w = rev_wide(k);
    const wchar_t *v = w ? _wgetenv(w) : NULL;
    free(w);
    rev_drop_str(&k);
    if (!v) return NULL;
    rev_str u = rev_narrow(v);
    size_t n = (size_t)rev_str_len(u);
    char *t = (char *)malloc(n + 1);
    if (!t) rev_panic_memory();
    memcpy(t, rev_str_ptr(&u), n);
    t[n] = 0;
    rev_drop_str(&u);
    return t;
#else
    const char *v = getenv(key);
    return v ? strdup(v) : NULL;
#endif
}
REV_API bool rev_env(rev_str key, rev_str *out, int line, int col) {
    int64_t n = rev_str_len(key);
    if (n <= 0 || memchr(rev_str_ptr(&key), 0, (size_t)n)) return false;
    char *k = (char *)malloc((size_t)n + 1);
    if (!k) rev_panic_memory();
    memcpy(k, rev_str_ptr(&key), (size_t)n);
    k[n] = 0;
    char *v = rev_env_text(k);
    free(k);
    if (!v) return false;
    *out = rev_copy(v, (int64_t)strlen(v));
    free(v);
    return true;
}
REV_API void rev_sleep_ms(int64_t ms, int line, int col) {
    if (ms <= 0) return;
#ifdef _WIN32
    Sleep((unsigned long)ms);
#else
    struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
#endif
}
REV_API void rev_exit_code(int64_t code, int line, int col) {
    fflush(stdout);
    exit((int)code);
}
/* From lo to hi, both included. Not for secrets. */
REV_API int64_t rev_random(int64_t lo, int64_t hi, int line, int col) {
    static uint64_t state;
    if (lo > hi) rev_panic("random needs its first number to be the smaller one", line, col);
    if (!state) {
        struct timespec t;
        clock_gettime(CLOCK_REALTIME, &t);
        state = ((uint64_t)t.tv_sec << 30 ^ (uint64_t)t.tv_nsec ^ (uint64_t)(uintptr_t)&t) | 1;
    }
    uint64_t span = (uint64_t)hi - (uint64_t)lo + 1, x, limit = span ? UINT64_MAX - UINT64_MAX % span : UINT64_MAX;
    do {
        x = state += 0x9E3779B97F4A7C15u;
        x = (x ^ x >> 30) * 0xBF58476D1CE4E5B9u;
        x = (x ^ x >> 27) * 0x94D049BB133111EBu;
        x ^= x >> 31;
    } while (span && x >= limit);
    return (int64_t)((uint64_t)lo + (span ? x % span : x));
}

REV_FN bool rev_blank(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
/* A view into `s`, which must stay where it is: short text is inside it. */
REV_FN rev_str rev_view_trim(const rev_str *s) {
    const char *p = rev_str_ptr(s);
    int64_t n = rev_str_len(*s);
    while (n && rev_blank(p[0])) p++, n--;
    while (n && rev_blank(p[n - 1])) n--;
    return (rev_str){(char *)p, n, 0};
}
REV_API int64_t rev_find(rev_str s, rev_str what, int64_t from) {
    int64_t sl = rev_str_len(s), wl = rev_str_len(what);
    const char *sp = rev_str_ptr(&s), *wp = rev_str_ptr(&what);
    if (!wl) return -1;
    while (from <= sl - wl) {
        char *p = memchr(sp + from, wp[0], (size_t)(sl - wl - from + 1));
        if (!p) return -1;
        if (memcmp(p, wp, (size_t)wl) == 0) return p - sp;
        from = p - sp + 1;
    }
    return -1;
}
REV_API bool rev_parse_int(rev_str s, int64_t *out, int line, int col) {
    const rev_str whole = s;
    s = rev_view_trim(&whole);
    bool neg = s.len && s.ptr[0] == '-';
    int64_t v = 0;
    if (s.len == neg) return false;
    for (int64_t i = neg; i < s.len; i++) {
        int d = s.ptr[i] - '0';
        if (d < 0 || d > 9 || __builtin_mul_overflow(v, 10, &v) || __builtin_sub_overflow(v, d, &v)) return false;
    }
    if (!neg && v == INT64_MIN) return false;
    *out = neg ? v : -v;
    return true;
}
REV_API bool rev_parse_hex(rev_str s, int64_t *out, int line, int col) {
    (void)line; (void)col;
    const rev_str whole = s;
    s = rev_view_trim(&whole);
    int64_t n = rev_str_len(s);
    const char *p = rev_str_ptr(&s);
    if (n >= 2 && p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) { p += 2; n -= 2; }
    if (n <= 0 || n > 16) return false;
    uint64_t v = 0;
    for (int64_t i = 0; i < n; i++) {
        char c = p[i];
        uint64_t d = (c >= '0' && c <= '9') ? (uint64_t)(c - '0')
                   : (c >= 'a' && c <= 'f') ? (uint64_t)(c - 'a' + 10)
                   : (c >= 'A' && c <= 'F') ? (uint64_t)(c - 'A' + 10) : 99;
        if (d > 15) return false;
        v = (v << 4) | d;
    }
    *out = (int64_t)v;
    return true;
}
REV_API bool rev_parse_float(rev_str s, double *out, int line, int col) {
    const rev_str whole = s;
    s = rev_view_trim(&whole);
    char buf[512];
    if (!s.len || s.len >= (int64_t)sizeof buf) return false;
    for (int64_t i = 0; i < s.len; i++)
        if (!memchr("0123456789+-.eE", s.ptr[i], 15)) return false;
    memcpy(buf, s.ptr, (size_t)s.len);
    buf[s.len] = 0;
    char *end;
    *out = strtod(buf, &end);
    return end == buf + s.len;
}
/* An empty separator does not split. */
REV_API L_rev_str rev_split(rev_str s, rev_str sep, int line, int col) {
    L_rev_str r = {0};
    int64_t at = 0, next, sl = rev_str_len(s), sepl = rev_str_len(sep);
    const char *sp = rev_str_ptr(&s);
    while ((next = rev_find(s, sep, at)) >= 0) {
        rev_add_str(&r, rev_copy(sp + at, next - at));
        at = next + sepl;
    }
    rev_add_str(&r, rev_copy(sp ? sp + at : sp, sl - at));
    return r;
}
REV_API L_rev_str rev_lines(rev_str s, int line, int col) {
    L_rev_str r = {0};
    int64_t sl = rev_str_len(s);
    const char *sp = rev_str_ptr(&s);
    for (int64_t at = 0; at < sl;) {
        int64_t next = rev_find(s, (rev_str){(char *)"\n", 1, 0}, at), end = next < 0 ? sl : next;
        rev_add_str(&r, rev_copy(sp + at, end - at - (end > at && next >= 0 && sp[end - 1] == '\r')));
        at = end + 1;
    }
    return r;
}
REV_API rev_str rev_join(L_rev_str l, rev_str sep, int line, int col) {
    (void)line; (void)col;
    rev_str r = {0};
    if (!l.len) return r;
    int64_t gap = rev_str_len(sep), total;
    if (__builtin_mul_overflow(l.len - 1, gap, &total)) rev_panic_memory();
    for (int64_t i = 0; i < l.len; ++i) {
        if (__builtin_add_overflow(total, rev_str_len(l.ptr[i]), &total)) rev_panic_memory();
    }
    if (total > INT64_MAX / 2 || (uint64_t)total > SIZE_MAX) rev_panic_memory();
    if (!total) return r;
    if (total <= 23) r.tag = (uint8_t)(0x80 | total);
    else {
        r.ptr = rev_alloc(total, 1);
        r.len = r.cap = total;
    }
    char *dst = rev_str_mptr(&r);
    for (int64_t i = 0; i < l.len; ++i) {
        if (i && gap) {
            memcpy(dst, rev_str_ptr(&sep), (size_t)gap);
            dst += gap;
        }
        int64_t n = rev_str_len(l.ptr[i]);
        if (n) {
            memcpy(dst, rev_str_ptr(&l.ptr[i]), (size_t)n);
            dst += n;
        }
    }
    return r;
}
REV_API rev_str rev_trim(rev_str s, int line, int col) {
    const rev_str whole = s;
    s = rev_view_trim(&whole);
    return rev_copy(s.ptr, s.len);
}
/* Letters outside a-z and A-Z are left alone. */
/* Letters that change case one to one, from Unicode 16.0.0: first, last, what to add, how far apart. */
static const int32_t rev_lowers[][4] = {
    {192,214,32,1}, {216,222,32,1}, {256,302,1,2}, {306,310,1,2}, {313,327,1,2}, {330,374,1,2}, {376,376,-121,1}, {377,381,1,2}, {385,385,210,1},
    {386,388,1,2}, {390,390,206,1}, {391,391,1,1}, {393,394,205,1}, {395,395,1,1}, {398,398,79,1}, {399,399,202,1}, {400,400,203,1}, {401,401,1,1},
    {403,403,205,1}, {404,404,207,1}, {406,406,211,1}, {407,407,209,1}, {408,408,1,1}, {412,412,211,1}, {413,413,213,1}, {415,415,214,1},
    {416,420,1,2}, {422,422,218,1}, {423,423,1,1}, {425,425,218,1}, {428,428,1,1}, {430,430,218,1}, {431,431,1,1}, {433,434,217,1}, {435,437,1,2},
    {439,439,219,1}, {440,440,1,1}, {444,444,1,1}, {452,452,2,1}, {453,453,1,1}, {455,455,2,1}, {456,456,1,1}, {458,458,2,1}, {459,475,1,2},
    {478,494,1,2}, {497,497,2,1}, {498,500,1,2}, {502,502,-97,1}, {503,503,-56,1}, {504,542,1,2}, {544,544,-130,1}, {546,562,1,2}, {570,570,10795,1},
    {571,571,1,1}, {573,573,-163,1}, {574,574,10792,1}, {577,577,1,1}, {579,579,-195,1}, {580,580,69,1}, {581,581,71,1}, {582,590,1,2}, {880,882,1,2},
    {886,886,1,1}, {895,895,116,1}, {902,902,38,1}, {904,906,37,1}, {908,908,64,1}, {910,911,63,1}, {913,929,32,1}, {931,939,32,1}, {975,975,8,1},
    {984,1006,1,2}, {1012,1012,-60,1}, {1015,1015,1,1}, {1017,1017,-7,1}, {1018,1018,1,1}, {1021,1023,-130,1}, {1024,1039,80,1}, {1040,1071,32,1},
    {1120,1152,1,2}, {1162,1214,1,2}, {1216,1216,15,1}, {1217,1229,1,2}, {1232,1326,1,2}, {1329,1366,48,1}, {4256,4293,7264,1}, {4295,4295,7264,1},
    {4301,4301,7264,1}, {5024,5103,38864,1}, {5104,5109,8,1}, {7305,7305,1,1}, {7312,7354,-3008,1}, {7357,7359,-3008,1}, {7680,7828,1,2},
    {7838,7838,-7615,1}, {7840,7934,1,2}, {7944,7951,-8,1}, {7960,7965,-8,1}, {7976,7983,-8,1}, {7992,7999,-8,1}, {8008,8013,-8,1}, {8025,8031,-8,2},
    {8040,8047,-8,1}, {8072,8079,-8,1}, {8088,8095,-8,1}, {8104,8111,-8,1}, {8120,8121,-8,1}, {8122,8123,-74,1}, {8124,8124,-9,1}, {8136,8139,-86,1},
    {8140,8140,-9,1}, {8152,8153,-8,1}, {8154,8155,-100,1}, {8168,8169,-8,1}, {8170,8171,-112,1}, {8172,8172,-7,1}, {8184,8185,-128,1},
    {8186,8187,-126,1}, {8188,8188,-9,1}, {8486,8486,-7517,1}, {8490,8490,-8383,1}, {8491,8491,-8262,1}, {8498,8498,28,1}, {8544,8559,16,1},
    {8579,8579,1,1}, {9398,9423,26,1}, {11264,11311,48,1}, {11360,11360,1,1}, {11362,11362,-10743,1}, {11363,11363,-3814,1}, {11364,11364,-10727,1},
    {11367,11371,1,2}, {11373,11373,-10780,1}, {11374,11374,-10749,1}, {11375,11375,-10783,1}, {11376,11376,-10782,1}, {11378,11378,1,1},
    {11381,11381,1,1}, {11390,11391,-10815,1}, {11392,11490,1,2}, {11499,11501,1,2}, {11506,11506,1,1}, {42560,42604,1,2}, {42624,42650,1,2},
    {42786,42798,1,2}, {42802,42862,1,2}, {42873,42875,1,2}, {42877,42877,-35332,1}, {42878,42886,1,2}, {42891,42891,1,1}, {42893,42893,-42280,1},
    {42896,42898,1,2}, {42902,42920,1,2}, {42922,42922,-42308,1}, {42923,42923,-42319,1}, {42924,42924,-42315,1}, {42925,42925,-42305,1},
    {42926,42926,-42308,1}, {42928,42928,-42258,1}, {42929,42929,-42282,1}, {42930,42930,-42261,1}, {42931,42931,928,1}, {42932,42946,1,2},
    {42948,42948,-48,1}, {42949,42949,-42307,1}, {42950,42950,-35384,1}, {42951,42953,1,2}, {42955,42955,-42343,1}, {42956,42956,1,1},
    {42960,42960,1,1}, {42966,42970,1,2}, {42972,42972,-42561,1}, {42997,42997,1,1}, {65313,65338,32,1}, {66560,66599,40,1}, {66736,66771,40,1},
    {66928,66938,39,1}, {66940,66954,39,1}, {66956,66962,39,1}, {66964,66965,39,1}, {68736,68786,64,1}, {68944,68965,32,1}, {71840,71871,32,1},
    {93760,93791,32,1}, {125184,125217,34,1},
};
static const int32_t rev_uppers[][4] = {
    {181,181,743,1}, {224,246,-32,1}, {248,254,-32,1}, {255,255,121,1}, {257,303,-1,2}, {305,305,-232,1}, {307,311,-1,2}, {314,328,-1,2},
    {331,375,-1,2}, {378,382,-1,2}, {383,383,-300,1}, {384,384,195,1}, {387,389,-1,2}, {392,392,-1,1}, {396,396,-1,1}, {402,402,-1,1}, {405,405,97,1},
    {409,409,-1,1}, {410,410,163,1}, {411,411,42561,1}, {414,414,130,1}, {417,421,-1,2}, {424,424,-1,1}, {429,429,-1,1}, {432,432,-1,1},
    {436,438,-1,2}, {441,441,-1,1}, {445,445,-1,1}, {447,447,56,1}, {453,453,-1,1}, {454,454,-2,1}, {456,456,-1,1}, {457,457,-2,1}, {459,459,-1,1},
    {460,460,-2,1}, {462,476,-1,2}, {477,477,-79,1}, {479,495,-1,2}, {498,498,-1,1}, {499,499,-2,1}, {501,501,-1,1}, {505,543,-1,2}, {547,563,-1,2},
    {572,572,-1,1}, {575,576,10815,1}, {578,578,-1,1}, {583,591,-1,2}, {592,592,10783,1}, {593,593,10780,1}, {594,594,10782,1}, {595,595,-210,1},
    {596,596,-206,1}, {598,599,-205,1}, {601,601,-202,1}, {603,603,-203,1}, {604,604,42319,1}, {608,608,-205,1}, {609,609,42315,1}, {611,611,-207,1},
    {612,612,42343,1}, {613,613,42280,1}, {614,614,42308,1}, {616,616,-209,1}, {617,617,-211,1}, {618,618,42308,1}, {619,619,10743,1},
    {620,620,42305,1}, {623,623,-211,1}, {625,625,10749,1}, {626,626,-213,1}, {629,629,-214,1}, {637,637,10727,1}, {640,640,-218,1},
    {642,642,42307,1}, {643,643,-218,1}, {647,647,42282,1}, {648,648,-218,1}, {649,649,-69,1}, {650,651,-217,1}, {652,652,-71,1}, {658,658,-219,1},
    {669,669,42261,1}, {670,670,42258,1}, {837,837,84,1}, {881,883,-1,2}, {887,887,-1,1}, {891,893,130,1}, {940,940,-38,1}, {941,943,-37,1},
    {945,961,-32,1}, {962,962,-31,1}, {963,971,-32,1}, {972,972,-64,1}, {973,974,-63,1}, {976,976,-62,1}, {977,977,-57,1}, {981,981,-47,1},
    {982,982,-54,1}, {983,983,-8,1}, {985,1007,-1,2}, {1008,1008,-86,1}, {1009,1009,-80,1}, {1010,1010,7,1}, {1011,1011,-116,1}, {1013,1013,-96,1},
    {1016,1016,-1,1}, {1019,1019,-1,1}, {1072,1103,-32,1}, {1104,1119,-80,1}, {1121,1153,-1,2}, {1163,1215,-1,2}, {1218,1230,-1,2}, {1231,1231,-15,1},
    {1233,1327,-1,2}, {1377,1414,-48,1}, {4304,4346,3008,1}, {4349,4351,3008,1}, {5112,5117,-8,1}, {7296,7296,-6254,1}, {7297,7297,-6253,1},
    {7298,7298,-6244,1}, {7299,7300,-6242,1}, {7301,7301,-6243,1}, {7302,7302,-6236,1}, {7303,7303,-6181,1}, {7304,7304,35266,1}, {7306,7306,-1,1},
    {7545,7545,35332,1}, {7549,7549,3814,1}, {7566,7566,35384,1}, {7681,7829,-1,2}, {7835,7835,-59,1}, {7841,7935,-1,2}, {7936,7943,8,1},
    {7952,7957,8,1}, {7968,7975,8,1}, {7984,7991,8,1}, {8000,8005,8,1}, {8017,8023,8,2}, {8032,8039,8,1}, {8048,8049,74,1}, {8050,8053,86,1},
    {8054,8055,100,1}, {8056,8057,128,1}, {8058,8059,112,1}, {8060,8061,126,1}, {8112,8113,8,1}, {8126,8126,-7205,1}, {8144,8145,8,1},
    {8160,8161,8,1}, {8165,8165,7,1}, {8526,8526,-28,1}, {8560,8575,-16,1}, {8580,8580,-1,1}, {9424,9449,-26,1}, {11312,11359,-48,1},
    {11361,11361,-1,1}, {11365,11365,-10795,1}, {11366,11366,-10792,1}, {11368,11372,-1,2}, {11379,11379,-1,1}, {11382,11382,-1,1},
    {11393,11491,-1,2}, {11500,11502,-1,2}, {11507,11507,-1,1}, {11520,11557,-7264,1}, {11559,11559,-7264,1}, {11565,11565,-7264,1},
    {42561,42605,-1,2}, {42625,42651,-1,2}, {42787,42799,-1,2}, {42803,42863,-1,2}, {42874,42876,-1,2}, {42879,42887,-1,2}, {42892,42892,-1,1},
    {42897,42899,-1,2}, {42900,42900,48,1}, {42903,42921,-1,2}, {42933,42947,-1,2}, {42952,42954,-1,2}, {42957,42957,-1,1}, {42961,42961,-1,1},
    {42967,42971,-1,2}, {42998,42998,-1,1}, {43859,43859,-928,1}, {43888,43967,-38864,1}, {65345,65370,-32,1}, {66600,66639,-40,1},
    {66776,66811,-40,1}, {66967,66977,-39,1}, {66979,66993,-39,1}, {66995,67001,-39,1}, {67003,67004,-39,1}, {68800,68850,-64,1}, {68976,68997,-32,1},
    {71872,71903,-32,1}, {93792,93823,-32,1}, {125218,125251,-34,1},
};
REV_FN rev_str rev_case(rev_str s, const int32_t (*t)[4], int n, char from) {
    int64_t len = rev_str_len(s), i = 0;
    rev_str r = rev_copy(rev_str_ptr(&s), len);
    char *p = rev_str_mptr(&r);
    for (; i < len && !(p[i] & 128); i++)
        if (p[i] >= from && p[i] <= from + 25) p[i] ^= 32;
    if (i == len) return r;
    /* Some letters take one byte more in the other case, but never more than half as much again. */
    const uint8_t *q = (const uint8_t *)rev_str_ptr(&s);
    int64_t room = len + len / 2 + 4, o = i;
    char *out = (char *)rev_alloc(room, 1);
    memcpy(out, p, (size_t)i);
    rev_drop_str(&r);
    while (i < len) {
        uint32_t c = q[i];
        int more = c < 0xc0 ? 0 : c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
        if (more >= len - i) more = 0;
        if (!more) {
            if (c >= (uint8_t)from && c <= (uint8_t)from + 25u) c ^= 32;
            out[o++] = (char)c; i++;
            continue;
        }
        uint32_t u = c & (0x3fu >> more);
        for (int k = 1; k <= more; k++) u = u << 6 | (q[i + k] & 63u);
        int a = 0, b = n;
        while (a < b) { int m = (a + b) / 2; if ((uint32_t)t[m][1] < u) a = m + 1; else b = m; }
        if (a == n || (uint32_t)t[a][0] > u || (u - (uint32_t)t[a][0]) % (uint32_t)t[a][3]) {
            for (int k = 0; k <= more; k++) out[o++] = (char)q[i + k];
        } else {
            u += (uint32_t)t[a][2];
            if (u < 0x80) out[o++] = (char)u;
            else if (u < 0x800) { out[o++] = (char)(0xc0 | u >> 6); out[o++] = (char)(0x80 | (u & 63)); }
            else if (u < 0x10000) { out[o++] = (char)(0xe0 | u >> 12); out[o++] = (char)(0x80 | (u >> 6 & 63)); out[o++] = (char)(0x80 | (u & 63)); }
            else { out[o++] = (char)(0xf0 | u >> 18); out[o++] = (char)(0x80 | (u >> 12 & 63)); out[o++] = (char)(0x80 | (u >> 6 & 63)); out[o++] = (char)(0x80 | (u & 63)); }
        }
        i += more + 1;
    }
    r = rev_copy(out, o);
    rev_free(out, room, 1);
    return r;
}
REV_API rev_str rev_lower(rev_str s, int line, int col) {
    (void)line; (void)col;
    return rev_case(s, rev_lowers, (int)(sizeof rev_lowers / sizeof *rev_lowers), 'A');
}
REV_API rev_str rev_upper(rev_str s, int line, int col) {
    (void)line; (void)col;
    return rev_case(s, rev_uppers, (int)(sizeof rev_uppers / sizeof *rev_uppers), 'a');
}
REV_API rev_str rev_replace(rev_str s, rev_str old, rev_str with, int line, int col) {
    if (rev_str_len(old) == 1 && rev_str_len(with) == 1) {
        int64_t n = rev_str_len(s);
        rev_str copy = {0};
        if (!n) return copy;
        if (n <= 23) copy.tag = (uint8_t)(0x80 | n);
        else {
            copy.ptr = rev_alloc(n, 1);
            copy.len = copy.cap = n;
        }
        const char *src = rev_str_ptr(&s);
        char *data = rev_str_mptr(&copy);
        char before = *rev_str_ptr(&old), after = *rev_str_ptr(&with);
        for (int64_t i=0; i<n; ++i) data[i] = src[i] == before ? after : src[i];
        return copy;
    }
    rev_str r = {0};
    int64_t at = 0, next, sl = rev_str_len(s), ol = rev_str_len(old);
    const char *sp = rev_str_ptr(&s);
    while ((next = rev_find(s, old, at)) >= 0) {
        rev_put(&r, sp + at, next - at);
        rev_put_str(&r, with);
        at = next + ol;
    }
    if (sl > at) rev_put(&r, sp + at, sl - at);
    return r;
}
/* Bytes from..to, which must not cut a character in half. */
REV_API rev_str rev_slice(rev_str s, int64_t from, int64_t to, int line, int col) {
    int64_t sl = rev_str_len(s);
    const char *sp = rev_str_ptr(&s);
    if (from < 0 || to > sl || from > to) {
        char buf[160];
        snprintf(buf, sizeof buf, "slice %" PRId64 " to %" PRId64 " does not fit text of length %" PRId64, from, to, sl);
        rev_panic(buf, line, col);
    }
    if ((from < sl && (sp[from] & 0xC0) == 0x80) || (to < sl && (sp[to] & 0xC0) == 0x80))
        rev_panic("this slice cuts a character in half", line, col);
    return from == to ? (rev_str){0} : rev_copy(sp + from, to - from);
}
REV_API bool rev_contains(rev_str s, rev_str what, int line, int col) { return !rev_str_len(what) || rev_find(s, what, 0) >= 0; }
REV_API bool rev_starts_with(rev_str s, rev_str what, int line, int col) {
    int64_t sl = rev_str_len(s), wl = rev_str_len(what);
    return wl <= sl && (!wl || memcmp(rev_str_ptr(&s), rev_str_ptr(&what), (size_t)wl) == 0);
}
REV_API bool rev_ends_with(rev_str s, rev_str what, int line, int col) {
    int64_t sl = rev_str_len(s), wl = rev_str_len(what);
    return wl <= sl && (!wl || memcmp(rev_str_ptr(&s) + sl - wl, rev_str_ptr(&what), (size_t)wl) == 0);
}
REV_API bool rev_strip_prefix(rev_str s, rev_str what, rev_str *out, int line, int col) {
    if (!rev_starts_with(s, what, line, col)) return false;
    int64_t sl = rev_str_len(s), wl = rev_str_len(what);
    if (sl > wl) *out = rev_copy(rev_str_ptr(&s) + wl, sl - wl);
    return true;
}

/* ---- threads ---- */

typedef struct {
    void *handle;
} rev_thread;

#ifdef _WIN32
REV_FN void *rev_thread_start(unsigned long (__stdcall *fn)(void *), void *arg) {
    void *h = CreateThread(NULL, 0, fn, arg, 0, NULL);
    if (!h) rev_panic_memory();
    return h;
}
REV_FN void rev_thread_join(void *h) {
    if (h) {
        WaitForSingleObject(h, 0xFFFFFFFFu);
        CloseHandle(h);
    }
}
#else
REV_FN void *rev_thread_start(void *(*fn)(void *), void *arg) {
    pthread_t *t = (pthread_t *)malloc(sizeof(pthread_t));
    if (!t || pthread_create(t, NULL, fn, arg) != 0) rev_panic_memory();
    return t;
}
REV_FN void rev_thread_join(void *h) {
    if (h) {
        pthread_t *t = (pthread_t *)h;
        pthread_join(*t, NULL);
        free(t);
    }
}
#endif

/* ---- JSON helpers ---- */

REV_API rev_str rev_json_escape(rev_str s, int line, int col) {
    (void)line; (void)col;
    rev_str out = {0};
    int64_t n = rev_str_len(s);
    const char *p = rev_str_ptr(&s);
    int64_t start = 0;
    for (int64_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)p[i];
        if (c >= 32 && c != '"' && c != '\\') continue;
        if (i > start) rev_put(&out, p + start, i - start);
        start = i + 1;
        if (c == '"' || c == '\\') { char b[2] = {'\\', (char)c}; rev_put(&out, b, 2); }
        else if (c == '\n') rev_put(&out, "\\n", 2);
        else if (c == '\r') rev_put(&out, "\\r", 2);
        else if (c == '\t') rev_put(&out, "\\t", 2);
        else {
            static const char hex[] = "0123456789abcdef";
            char esc[] = {'\\', 'u', '0', '0', hex[c >> 4], hex[c & 15]};
            rev_put(&out, esc, 6);
        }
    }
    if (start < n) rev_put(&out, p + start, n - start);
    return out;
}

REV_API bool rev_json_get(rev_str json, rev_str key, rev_str *out, int line, int col) {
    (void)line; (void)col;
    int64_t jlen = rev_str_len(json), klen = rev_str_len(key);
    const char *jp = rev_str_ptr(&json), *kp = rev_str_ptr(&key);
    for (int64_t i = 0; i + klen + 2 < jlen; i++) {
        if (jp[i] == '"' && memcmp(jp + i + 1, kp, (size_t)klen) == 0 && jp[i + 1 + klen] == '"') {
            int64_t j = i + 2 + klen;
            while (j < jlen && (jp[j] == ' ' || jp[j] == '\t' || jp[j] == '\r' || jp[j] == '\n')) j++;
            if (j >= jlen || jp[j] != ':') continue;
            j++;
            while (j < jlen && (jp[j] == ' ' || jp[j] == '\t' || jp[j] == '\r' || jp[j] == '\n')) j++;
            if (j >= jlen) return false;
            if (jp[j] == '"') {
                j++;
                int64_t start = j;
                while (j < jlen && jp[j] != '"') {
                    if (jp[j] == '\\' && j + 1 < jlen) j += 2;
                    else j++;
                }
                *out = rev_copy(jp + start, j - start);
                return true;
            }
            int64_t start = j;
            while (j < jlen && jp[j] != ',' && jp[j] != '}' && jp[j] != ']' && jp[j] != ' ' && jp[j] != '\n' && jp[j] != '\r') j++;
            *out = rev_copy(jp + start, j - start);
            return true;
        }
    }
    return false;
}

/* ---- TCP networking ---- */
#ifdef REV_NET
static void rev_net_init(void) {
#ifdef _WIN32
    static bool inited;
    if (!inited) {
        WSADATA wsa;
        WSAStartup(0x0202, &wsa);
        inited = true;
    }
#endif
}
REV_FN bool rev_listen_at(uint32_t address, int64_t port, int64_t *out_fd, rev_str *err_out, int line, int col) {
    (void)line; (void)col;
    rev_net_init();
    int64_t s = (int64_t)socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) { *err_out = rev_copy("socket failed", 13); return false; }
    int opt = 1;
    setsockopt((int)s, SOL_SOCKET, SO_REUSEADDR, (const char *)&opt, sizeof opt);
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(address);
    addr.sin_port = htons((uint16_t)port);
    if (bind((int)s, (struct sockaddr *)&addr, sizeof addr) != 0 || listen((int)s, 128) != 0) {
#ifdef _WIN32
        closesocket((SOCKET)s);
#else
        close((int)s);
#endif
        *err_out = rev_copy("bind/listen failed", 18);
        return false;
    }
    *out_fd = s;
    return true;
}
REV_API bool rev_tcp_listen(int64_t port, int64_t *fd, rev_str *err, int line, int col) {
    return rev_listen_at(INADDR_ANY, port, fd, err, line, col);
}
REV_API bool rev_tcp_listen_local(int64_t port, int64_t *fd, rev_str *err, int line, int col) {
    if (port < 0 || port > 65535) { *err = rev_copy("invalid port", 12); return false; }
    return rev_listen_at(INADDR_LOOPBACK, port, fd, err, line, col);
}
REV_API bool rev_tcp_accept(int64_t listener, int64_t *out_fd, rev_str *err_out, int line, int col) {
    (void)line; (void)col;
    int64_t c = (int64_t)accept((int)listener, NULL, NULL);
    if (c < 0) { *err_out = rev_copy("accept failed", 13); return false; }
    *out_fd = c;
    return true;
}
REV_API bool rev_tcp_connect(rev_str host, int64_t port, int64_t *out_fd, rev_str *err_out, int line, int col) {
    (void)line; (void)col;
    rev_net_init();
    char *h = rev_to_cstr(host);
    char pbuf[16];
    snprintf(pbuf, sizeof pbuf, "%" PRId64, port);
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    int rc = getaddrinfo(h, pbuf, &hints, &res);
    rev_free(h, rev_str_len(host) + 1, 1);
    if (rc != 0 || !res) { *err_out = rev_copy("host lookup failed", 18); return false; }
    int64_t s = (int64_t)socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (s < 0 || connect((int)s, res->ai_addr, (int)res->ai_addrlen) != 0) {
        freeaddrinfo(res);
        *err_out = rev_copy("connect failed", 14);
        return false;
    }
    freeaddrinfo(res);
    *out_fd = s;
    return true;
}
REV_API bool rev_tcp_send(int64_t sock, rev_str data, int64_t *out_n, rev_str *err_out, int line, int col) {
    (void)line; (void)col;
    int64_t len = rev_str_len(data);
    int n = send((int)sock, rev_str_ptr(&data), (int)len, 0);
    if (n < 0) { *err_out = rev_copy("send failed", 11); return false; }
    *out_n = (int64_t)n;
    return true;
}
REV_API bool rev_tcp_recv(int64_t sock, int64_t max_bytes, rev_str *out, int line, int col) {
    (void)line; (void)col;
    if (max_bytes <= 0) { *out = (rev_str){0}; return true; }
    char *buf = (char *)rev_alloc(max_bytes, 1);
    int n = recv((int)sock, buf, (int)max_bytes, 0);
    if (n < 0) {
        rev_free(buf, max_bytes, 1);
        *out = rev_copy("recv failed", 11);
        return false;
    }
    *out = rev_copy(buf, (int64_t)n);
    rev_free(buf, max_bytes, 1);
    return true;
}
REV_API void rev_tcp_close(int64_t sock, int line, int col) {
    (void)line; (void)col;
#ifdef _WIN32
    closesocket((SOCKET)sock);
#else
    close((int)sock);
#endif
}
REV_API bool rev_http_reply(int64_t sock, int64_t status, rev_str ctype, rev_str body, int64_t *out_n, rev_str *err_out, int line, int col) {
    const char *reason = status == 200 ? "OK" : status == 404 ? "Not Found" : status == 400 ? "Bad Request" : "OK";
    rev_str resp = {0};
    char hdr[128];
    int n = snprintf(hdr, sizeof hdr, "HTTP/1.1 %" PRId64 " %s\r\nContent-Type: ", status, reason);
    rev_put(&resp, hdr, n);
    rev_put_str(&resp, ctype);
    n = snprintf(hdr, sizeof hdr, "\r\nContent-Length: %" PRId64 "\r\nConnection: close\r\n\r\n", rev_str_len(body));
    rev_put(&resp, hdr, n);
    rev_put_str(&resp, body);
    bool ok = rev_tcp_send(sock, resp, out_n, err_out, line, col);
    rev_drop_str(&resp);
    return ok;
}
REV_API bool rev_http_send_file(int64_t sock, rev_str path, rev_str ctype, int64_t *out_n, rev_str *err_out, int line, int col) {
    FILE *f = rev_open(path, 'r');
    if (!f) return rev_file_error(err_out, "cannot open ", path, strerror(errno));
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0) sz = 0;
    rev_str hdr = {0};
    char buf[160];
    int hn = snprintf(buf, sizeof buf, "HTTP/1.1 200 OK\r\nContent-Type: ");
    rev_put(&hdr, buf, hn);
    rev_put_str(&hdr, ctype);
    hn = snprintf(buf, sizeof buf, "\r\nContent-Length: %ld\r\nAccept-Ranges: bytes\r\nConnection: close\r\n\r\n", sz);
    rev_put(&hdr, buf, hn);
    int64_t sent = 0;
    bool ok = rev_tcp_send(sock, hdr, &sent, err_out, line, col);
    rev_drop_str(&hdr);
    int64_t total = sent;
    if (ok) {
        char chunk[16384];
        size_t r;
        while ((r = fread(chunk, 1, sizeof chunk, f)) > 0) {
            int64_t off = 0;
            while (off < (int64_t)r) {
                int w = send((int)sock, chunk + off, (int)((int64_t)r - off), 0);
                if (w <= 0) { ok = false; *err_out = rev_copy("send failed", 11); break; }
                off += w;
                total += w;
            }
            if (!ok) break;
        }
    }
    fclose(f);
    *out_n = total;
    return ok;
}
REV_API bool rev_http_get(rev_str url, rev_str *out, int line, int col) {
    (void)line; (void)col;
    int64_t ulen = rev_str_len(url);
    const char *up = rev_str_ptr(&url);
    if (ulen >= 7 && memcmp(up, "http://", 7) == 0) { up += 7; ulen -= 7; }
    int64_t slash = 0;
    while (slash < ulen && up[slash] != '/') slash++;
    int64_t colon = 0;
    while (colon < slash && up[colon] != ':') colon++;
    rev_str host = rev_copy(up, colon);
    int64_t port = 80;
    if (colon < slash) {
        port = 0;
        for (int64_t i = colon + 1; i < slash; i++) {
            if (up[i] >= '0' && up[i] <= '9') port = port * 10 + (up[i] - '0');
        }
        if (port <= 0) port = 80;
    }
    int64_t fd = 0;
    rev_str err = {0};
    if (!rev_tcp_connect(host, port, &fd, &err, line, col)) {
        rev_drop_str(&host);
        *out = err;
        return false;
    }
    rev_str req = {0};
    rev_put(&req, "GET ", 4);
    if (slash < ulen) rev_put(&req, up + slash, ulen - slash);
    else rev_put(&req, "/", 1);
    rev_put(&req, " HTTP/1.1\r\nHost: ", 17);
    rev_put_str(&req, host);
    rev_put(&req, "\r\nConnection: close\r\n\r\n", 23);
    rev_drop_str(&host);
    int64_t sent = 0;
    if (!rev_tcp_send(fd, req, &sent, &err, line, col)) {
        rev_drop_str(&req);
        rev_tcp_close(fd, line, col);
        *out = err;
        return false;
    }
    rev_drop_str(&req);
    rev_str raw = {0};
    for (;;) {
        char buf[4096];
        int r = recv((int)fd, buf, sizeof buf, 0);
        if (r <= 0) break;
        rev_put(&raw, buf, (int64_t)r);
    }
    rev_tcp_close(fd, line, col);
    int64_t sep = rev_find(raw, (rev_str){(char *)"\r\n\r\n", 4, 0}, 0);
    if (sep >= 0) {
        int64_t rlen = rev_str_len(raw);
        *out = rev_copy(rev_str_ptr(&raw) + sep + 4, rlen - (sep + 4));
        rev_drop_str(&raw);
    } else {
        *out = raw;
    }
    return true;
}
#endif

/* ---- atomics & channels ---- */

/* IDs never encode pointers. A short critical section pins the selected
 * slot for each operation. Receivers release it before waiting. */
typedef struct {
    int64_t id, value;
    bool channel, closed;
    rev_str *items;
    int64_t head, len, cap;
} rev_slot;
static rev_slot *rev_slots;
static int64_t rev_slots_cap, rev_slots_used, rev_serial;
static int rev_slots_lock;

REV_FN void rev_lock_slots(void) {
    while (__atomic_exchange_n(&rev_slots_lock, 1, __ATOMIC_ACQUIRE)) {
        while (__atomic_load_n(&rev_slots_lock, __ATOMIC_RELAXED)) {}
    }
}
REV_FN void rev_unlock_slots(void) {
    __atomic_store_n(&rev_slots_lock, 0, __ATOMIC_RELEASE);
}
REV_FN int64_t rev_register_slot(bool channel, int64_t value) {
    rev_lock_slots();
    if (rev_slots_used == rev_slots_cap) {
        if (rev_slots_cap > INT32_MAX) rev_panic_memory();
        int64_t cap = rev_slots_cap ? rev_slots_cap * 2 : 8;
        rev_slots = rev_grow(rev_slots, rev_slots_cap, rev_slots_cap, cap, sizeof(rev_slot));
        memset(rev_slots + rev_slots_cap, 0, (size_t)(cap - rev_slots_cap) * sizeof(rev_slot));
        rev_slots_cap = cap;
    }
    int64_t i = 0;
    while (rev_slots[i].id) ++i;
    if (rev_serial == INT32_MAX) rev_panic_memory();
    int64_t id = (++rev_serial << 32) | i;
    rev_slots[i] = (rev_slot){.id=id, .channel=channel, .value=value};
    ++rev_slots_used;
    rev_unlock_slots();
    return id;
}
REV_FN rev_slot *rev_pin(int64_t id, bool channel, int line, int col) {
    rev_lock_slots();
    uint32_t i = (uint32_t)id;
    if (id <= 0 || i >= rev_slots_cap || rev_slots[i].id != id || rev_slots[i].channel != channel)
        rev_panic("invalid or expired synchronization handle", line, col);
    return &rev_slots[i];
}
REV_FN void rev_release_slot(int64_t id, bool channel, int line, int col) {
    rev_slot *s = rev_pin(id, channel, line, col);
    for (int64_t i = 0; i < s->len; ++i) rev_drop_str(&s->items[(s->head+i)%s->cap]);
    if (s->cap) rev_free(s->items, s->cap, sizeof(rev_str));
    s->id = 0;
    if (!--rev_slots_used) {
        rev_free(rev_slots, rev_slots_cap, sizeof(rev_slot));
        rev_slots = NULL;
        rev_slots_cap = 0;
    }
    rev_unlock_slots();
}
REV_API int64_t rev_atomic_new(int64_t v, int line, int col) { return rev_register_slot(false, v); }
REV_API int64_t rev_atomic_load(int64_t h, int line, int col) {
    int64_t v = rev_pin(h, false, line, col)->value;
    rev_unlock_slots();
    return v;
}
REV_API void rev_atomic_store(int64_t h, int64_t v, int line, int col) {
    rev_pin(h, false, line, col)->value = v;
    rev_unlock_slots();
}
REV_API int64_t rev_atomic_add(int64_t h, int64_t d, int line, int col) {
    rev_slot *s = rev_pin(h, false, line, col);
    int64_t v;
    if (__builtin_add_overflow(s->value, d, &v)) rev_panic("atomic addition overflow", line, col);
    s->value = v;
    rev_unlock_slots();
    return v;
}
REV_API void rev_atomic_free(int64_t h, int line, int col) { rev_release_slot(h, false, line, col); }
REV_API int64_t rev_chan_new(int line, int col) { return rev_register_slot(true, 0); }
REV_API void rev_chan_send(int64_t h, rev_str msg, int line, int col) {
    rev_str copy = rev_copy(rev_str_ptr(&msg), rev_str_len(msg));
    rev_slot *c = rev_pin(h, true, line, col);
    if (c->closed) rev_panic("send to closed channel", line, col);
    if (c->len == c->cap) {
        if (c->cap > INT64_MAX/2) rev_panic_memory();
        int64_t cap = c->cap ? c->cap * 2 : 16;
        rev_str *items = rev_alloc(cap, sizeof(rev_str));
        for (int64_t i=0; i<c->len; i++) items[i] = c->items[(c->head+i)%c->cap];
        if (c->cap) rev_free(c->items, c->cap, sizeof(rev_str));
        c->items = items;
        c->head = 0;
        c->cap = cap;
    }
    c->items[(c->head+c->len)%c->cap] = copy;
    ++c->len;
    rev_unlock_slots();
}
REV_API bool rev_chan_recv(int64_t h, rev_str *out, int line, int col) {
    for (;;) {
        rev_slot *c = rev_pin(h, true, line, col);
        if (c->len) {
            *out = c->items[c->head];
            c->head = (c->head+1)%c->cap;
            --c->len;
            rev_unlock_slots();
            return true;
        }
        bool closed = c->closed;
        rev_unlock_slots();
        if (closed) return false;
        rev_sleep_ms(1, line, col);
    }
}
REV_API void rev_chan_close(int64_t h, int line, int col) {
    rev_pin(h, true, line, col)->closed = true;
    rev_unlock_slots();
}
REV_API void rev_chan_free(int64_t h, int line, int col) { rev_release_slot(h, true, line, col); }

/* ---- Native Desktop UI & Audio ---- */
#ifdef REV_UI
#ifdef _WIN32
static HWND rev_ui_ctrls[256];
static int rev_ui_count = 1;
static int rev_ui_ev_q[256];
static int rev_ui_ev_head = 0, rev_ui_ev_tail = 0;
static HBRUSH rev_ui_bg_brush = NULL;
static HBRUSH rev_ui_ctrl_brush = NULL;
static HFONT rev_ui_font = NULL;

/* REV_DESKTOP */

static void rev_ui_push_ev(int id) {
    int next = (rev_ui_ev_tail + 1) & 255;
    if (next != rev_ui_ev_head) {
        rev_ui_ev_q[rev_ui_ev_tail] = id;
        rev_ui_ev_tail = next;
    }
}

static LRESULT CALLBACK rev_ui_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_DRAWITEM:
        rev_draw_item((DRAWITEMSTRUCT *)lp);
        return TRUE;
    case WM_SIZE:
#ifdef REV_WEBVIEW
        if(wp!=SIZE_MINIMIZED) rev_web_resize(hwnd);
#endif
        if (wp != SIZE_MINIMIZED) rev_ui_resize(hwnd);
        return 0;
    case WM_GETMINMAXINFO:
        if (GetPropW(hwnd,L"RevW")) {
            MINMAXINFO *m=(MINMAXINFO *)lp;
            m->ptMinTrackSize.x=640;
            m->ptMinTrackSize.y=450;
            return 0;
        }
        break;
    case WM_COMMAND: {
        int id = (int)LOWORD(wp);
        int code = (int)HIWORD(wp);
        if (code == BN_CLICKED || code == EN_CHANGE || code == LBN_DBLCLK || code == LBN_SELCHANGE) {
            rev_ui_push_ev(id);
        }
        return 0;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
        HDC hdc = (HDC)wp;
        SetTextColor(hdc, RGB(243, 244, 246));
        SetBkColor(hdc, msg == WM_CTLCOLORSTATIC ? RGB(13, 14, 18) : RGB(24, 27, 36));
        return (LRESULT)(msg == WM_CTLCOLORSTATIC ? rev_ui_bg_brush : rev_ui_ctrl_brush);
    }
    case WM_DESTROY:
        if(hwnd==rev_frame_window) rev_timer_stop();
#ifdef REV_DRAW
        rev_draw_cleanup(hwnd);
#endif
#ifdef REV_WEBVIEW
        rev_web_close(hwnd);
#endif
        for(int i=1;i<rev_ui_count;i++) {
            if(GetParent(rev_ui_ctrls[i])==hwnd) {
                if(rev_styles[i].font) DeleteObject(rev_styles[i].font);
                if(rev_styles[i].bitmap) DeleteObject(rev_styles[i].bitmap);
                rev_styles[i]=(rev_style){0};
            }
        }
        RemovePropW(hwnd,L"RevW");
        RemovePropW(hwnd,L"RevH");
        rev_ui_push_ev(-1);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static wchar_t *rev_to_wide(rev_str s) {
    int64_t n = rev_str_len(s);
    char *u = rev_to_cstr(s);
    int wn = MultiByteToWideChar(65001, 0, u, -1, NULL, 0);
    wchar_t *w = (wchar_t *)rev_alloc(wn > 0 ? wn : 1, sizeof(wchar_t));
    MultiByteToWideChar(65001, 0, u, -1, w, wn);
    rev_free(u, n + 1, 1);
    return w;
}

REV_API int64_t rev_ui_window(rev_str title, int64_t w, int64_t h, int line, int col) {
    (void)line; (void)col;
    rev_ui_bg_brush = CreateSolidBrush(RGB(13, 14, 18));
    rev_ui_ctrl_brush = CreateSolidBrush(RGB(24, 27, 36));
    rev_ui_font = CreateFontW(-15, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = rev_ui_wndproc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = L"REV_WINDOW";
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.hbrBackground = rev_ui_bg_brush;
    RegisterClassW(&wc);
    wchar_t *wt = rev_to_wide(title);
    HWND hwnd = CreateWindowExW(0, L"REV_WINDOW", wt, WS_OVERLAPPEDWINDOW | WS_VISIBLE | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, (int)w, (int)h, NULL, NULL, wc.hInstance, NULL);
    rev_free(wt, (int64_t)wcslen(wt) + 1, sizeof(wchar_t));
    if (rev_ui_count>=256) rev_panic("too many controls",0,0);
    int id = rev_ui_count++;
    if (!hwnd) rev_panic("window creation failed",line,col);
    rev_ui_ctrls[id] = hwnd;
    return (int64_t)id;
}

static int64_t rev_ui_add_ctrl(int64_t parent, const wchar_t *cls, rev_str text, DWORD style, int64_t x, int64_t y, int64_t w, int64_t h) {
    if (rev_ui_count>=256) rev_panic("too many controls",0,0);
    int id = rev_ui_count++;
    wchar_t *wt = rev_to_wide(text);
    HWND c = CreateWindowExW(0, cls, wt, WS_CHILD | WS_VISIBLE | style,
        (int)x, (int)y, (int)w, (int)h, rev_ui_handle(parent,0,0), (HMENU)(uintptr_t)id, GetModuleHandleW(NULL), NULL);
    rev_free(wt, (int64_t)wcslen(wt) + 1, sizeof(wchar_t));
    SendMessageW(c, WM_SETFONT, (WPARAM)rev_ui_font, TRUE);
    if (!c) rev_panic("control creation failed",0,0);
    rev_styles[id].bounds=(RECT){(LONG)x,(LONG)y,(LONG)w,(LONG)h};
    rev_ui_ctrls[id] = c;
    return (int64_t)id;
}

REV_API int64_t rev_ui_label(int64_t p, rev_str t, int64_t x, int64_t y, int64_t w, int64_t h, int line, int col) {
    (void)line; (void)col;
    return rev_ui_add_ctrl(p, L"STATIC", t, 0, x, y, w, h);
}
REV_API int64_t rev_ui_button(int64_t p, rev_str t, int64_t x, int64_t y, int64_t w, int64_t h, int line, int col) {
    (void)line; (void)col;
    return rev_ui_add_ctrl(p, L"BUTTON", t, BS_PUSHBUTTON, x, y, w, h);
}
REV_API int64_t rev_ui_input(int64_t p, rev_str t, int64_t x, int64_t y, int64_t w, int64_t h, int line, int col) {
    (void)line; (void)col;
    return rev_ui_add_ctrl(p, L"EDIT", t, WS_BORDER | ES_AUTOHSCROLL, x, y, w, h);
}
REV_API int64_t rev_ui_list(int64_t p, int64_t x, int64_t y, int64_t w, int64_t h, int line, int col) {
    (void)line; (void)col;
    return rev_ui_add_ctrl(p, L"LISTBOX", (rev_str){0}, WS_BORDER | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, x, y, w, h);
}
REV_API void rev_ui_list_clear(int64_t id, int line, int col) {
    (void)line; (void)col;
    SendMessageW(rev_ui_handle(id,line,col), LB_RESETCONTENT, 0, 0);
}
REV_API void rev_ui_list_add(int64_t id, rev_str item, int line, int col) {
    (void)line; (void)col;
    wchar_t *wt = rev_to_wide(item);
    SendMessageW(rev_ui_handle(id,line,col), LB_ADDSTRING, 0, (LPARAM)wt);
    rev_free(wt, (int64_t)wcslen(wt) + 1, sizeof(wchar_t));
}
REV_API int64_t rev_ui_list_sel(int64_t id, int line, int col) {
    (void)line; (void)col;
    return (int64_t)(int)SendMessageW(rev_ui_handle(id,line,col), LB_GETCURSEL, 0, 0);
}
REV_API void rev_ui_set_text(int64_t id, rev_str text, int line, int col) {
    (void)line; (void)col;
    wchar_t *wt = rev_to_wide(text);
    SetWindowTextW(rev_ui_handle(id,line,col), wt);
    InvalidateRect(rev_ui_ctrls[id],NULL,FALSE);
    rev_free(wt, (int64_t)wcslen(wt) + 1, sizeof(wchar_t));
}
REV_API rev_str rev_ui_get_text(int64_t id, int line, int col) {
    (void)line; (void)col;
    HWND c = rev_ui_handle(id,line,col);
    int len = GetWindowTextLengthW(c);
    if (len <= 0) return (rev_str){0};
    wchar_t *w = (wchar_t *)rev_alloc((int64_t)len + 1, sizeof(wchar_t));
    GetWindowTextW(c, w, len + 1);
    int u8len = WideCharToMultiByte(65001, 0, w, len, NULL, 0, NULL, NULL);
    char *u8 = (char *)rev_alloc(u8len > 0 ? u8len : 1, 1);
    WideCharToMultiByte(65001, 0, w, len, u8, u8len, NULL, NULL);
    rev_str r = rev_copy(u8, (int64_t)u8len);
    rev_free(u8, u8len > 0 ? u8len : 1, 1);
    rev_free(w, (int64_t)len + 1, sizeof(wchar_t));
    return r;
}
REV_API int64_t rev_ui_poll(int line, int col) {
    (void)line; (void)col;
    if (rev_ui_ev_head == rev_ui_ev_tail) {
        MSG msg;
        if(rev_frame_timer && !IsIconic(rev_frame_window)) {
            if(rev_wait_tick(line,col)) {
                if(!PeekMessageW(&msg,NULL,0,0,PM_NOREMOVE)) return -2;
                rev_ui_push_ev(-2);
            }
            if(!PeekMessageW(&msg,NULL,0,0,PM_REMOVE)) return 0;
            if(msg.message==WM_QUIT) return -1;
        } else if (GetMessageW(&msg, NULL, 0, 0) <= 0) return -1;
        if(!msg.hwnd || !IsDialogMessageW(GetAncestor(msg.hwnd,GA_ROOT),&msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) return -1;
            if(msg.hwnd && IsDialogMessageW(GetAncestor(msg.hwnd,GA_ROOT),&msg)) continue;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (rev_ui_ev_head != rev_ui_ev_tail) {
        int ev = rev_ui_ev_q[rev_ui_ev_head];
        rev_ui_ev_head = (rev_ui_ev_head + 1) & 255;
        return (int64_t)ev;
    }
    return 0;
}
REV_API void rev_ui_app_window(rev_str title, rev_str url, int64_t w, int64_t h, int line, int col) {
    (void)title; (void)line; (void)col;
    wchar_t *wu = rev_to_wide(url);
    wchar_t tmp[MAX_PATH], profile[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    _snwprintf(profile, MAX_PATH, L"%srev_app_%lu", tmp, (unsigned long)GetCurrentProcessId());
    const wchar_t *candidates[] = {
        L"C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe",
        L"C:\\Program Files\\Microsoft\\Edge\\Application\\msedge.exe",
        L"msedge.exe"
    };
    wchar_t cmd[2048];
    STARTUPINFOW si = {0};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {0};
    bool started = false;
    for (int i = 0; i < 3; i++) {
        _snwprintf(cmd, 2048,
            L"\"%s\" --app=%s --window-size=%d,%d --user-data-dir=\"%s\" --no-first-run --no-default-browser-check",
            candidates[i], wu, (int)w, (int)h, profile);
        if (CreateProcessW(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
            started = true;
            break;
        }
    }
    rev_free(wu, (int64_t)wcslen(wu) + 1, sizeof(wchar_t));
    if (started) {
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
}
#endif
#endif

/* ---- start and end ---- */

static void rev_start(int argc, char **argv) {
#ifdef REV_DEBUG
    /* What was printed shows up at once, also while stopped. */
    setvbuf(stdout, NULL, _IONBF, 0);
#endif
    rev_argc = argc;
    rev_argv = argv;
#ifdef _WIN32
    /* Show and read UTF-8 in the console, and put it back afterwards. */
    _setmode(_fileno(stdin), _O_BINARY);
    rev_old_in = GetConsoleCP();
    rev_old_out = GetConsoleOutputCP();
    SetConsoleCP(65001);
    SetConsoleOutputCP(65001);
    atexit(rev_restore_console);
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stderr), _O_BINARY);
#endif
}
static int rev_finish(void) {
    if (fflush(stdout) != 0) return 1;
#ifdef REV_CHECKED
    if (rev_live != 0) {
        fprintf(stderr, "leak: %" PRId64 " allocation(s) not freed\n", rev_live);
        return 102;
    }
#endif
    return 0;
}

/* `main` returned an error. */
static __attribute__((unused)) int rev_failed(rev_str why) {
    fflush(stdout);
    fputs("error: ", stderr);
    fwrite(rev_str_ptr(&why), 1, (size_t)rev_str_len(why), stderr);
    fputs("\n", stderr);
    rev_drop_str(&why);
    int code = rev_finish();
    return code ? code : 1;
}

/* ---- generated program ---- */
