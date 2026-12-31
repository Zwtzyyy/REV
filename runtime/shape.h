/* Text for `app`: picks fonts for every script, applies the substitution and
 * placement rules inside them, orders right-to-left text, breaks lines and
 * draws. The rules follow the OpenType and Unicode bidi specifications. */

typedef struct {
    uint32_t c;
    int cl;                     /* where in the string it came from */
    uint16_t g, mask;
    uint8_t font, level, script, kind;  /* kind: 1 base, 2 ligature, 3 mark */
    uint8_t lig, part, parts, cat, pos;
    bool changed;
    int8_t tie;                 /* 1 sits on glyph `to`, 2 joins its line to it */
    int to;
    float adv, x, y;
} rvs_g;
typedef struct { rvs_g *g; int len, cap; } rvs_list;

/* ---- what a character is ---- */
enum { SC_COMMON, SC_ARAB = 1, SC_HEBR, SC_DEVA, SC_BENG, SC_GURU, SC_GUJR, SC_ORYA, SC_TAML, SC_TELU, SC_KNDA, SC_MLYM, SC_SINH, SC_KHMR, SC_MYMR, SC_HANG, SC_THAI, SC_LAO, SC_OTHER };
#define RVS_MORE L"Sans Serif Collection"
typedef struct { uint32_t from, to; uint8_t kind; const char *tag; const wchar_t *fonts; } rvs_script;
static const rvs_script rvs_scripts[] = {
    {0x41, 0x24f, SC_OTHER, "latn", L"Segoe UI"}, {0x250, 0x2ff, SC_OTHER, "latn", L"Segoe UI"}, {0x370, 0x3ff, SC_OTHER, "grek", L"Segoe UI"}, {0x400, 0x52f, SC_OTHER, "cyrl", L"Segoe UI"},
    {0x530, 0x58f, SC_OTHER, "armn", L"Segoe UI|Sylfaen"}, {0x590, 0x5ff, SC_HEBR, "hebr", L"Segoe UI"}, {0x600, 0x6ff, SC_ARAB, "arab", L"Segoe UI"},
    {0x700, 0x74f, SC_ARAB, "syrc", L"Segoe UI Historic|Estrangelo Edessa"}, {0x750, 0x77f, SC_ARAB, "arab", L"Segoe UI"}, {0x780, 0x7bf, SC_OTHER, "thaa", L"MV Boli"},
    {0x7c0, 0x7ff, SC_OTHER, "nko ", L"Ebrima"}, {0x8a0, 0x8ff, SC_ARAB, "arab", L"Segoe UI"}, {0x900, 0x97f, SC_DEVA, "dev2", L"Nirmala UI"}, {0x980, 0x9ff, SC_BENG, "bng2", L"Nirmala UI"},
    {0xa00, 0xa7f, SC_GURU, "gur2", L"Nirmala UI"}, {0xa80, 0xaff, SC_GUJR, "gjr2", L"Nirmala UI"}, {0xb00, 0xb7f, SC_ORYA, "ory2", L"Nirmala UI"},
    {0xb80, 0xbff, SC_TAML, "tml2", L"Nirmala UI"}, {0xc00, 0xc7f, SC_TELU, "tel2", L"Nirmala UI"}, {0xc80, 0xcff, SC_KNDA, "knd2", L"Nirmala UI"},
    {0xd00, 0xd7f, SC_MLYM, "mlm2", L"Nirmala UI"}, {0xd80, 0xdff, SC_SINH, "sinh", L"Nirmala UI"}, {0xe00, 0xe7f, SC_THAI, "thai", L"Leelawadee UI"},
    {0xe80, 0xeff, SC_LAO, "lao ", L"Leelawadee UI"}, {0xf00, 0xfff, SC_OTHER, "tibt", L"Microsoft Himalaya"}, {0x1000, 0x109f, SC_MYMR, "mym2", L"Myanmar Text"},
    {0x10a0, 0x10ff, SC_OTHER, "geor", L"Segoe UI|Sylfaen"}, {0x1100, 0x11ff, SC_HANG, "hang", L"Malgun Gothic"}, {0x1200, 0x139f, SC_OTHER, "ethi", L"Ebrima"},
    {0x13a0, 0x13ff, SC_OTHER, "cher", L"Gadugi"}, {0x1400, 0x167f, SC_OTHER, "cans", L"Gadugi"}, {0x1680, 0x169f, SC_OTHER, "ogam", L"Segoe UI Historic"},
    {0x16a0, 0x16ff, SC_OTHER, "runr", L"Segoe UI Historic"}, {0x1700, 0x171f, SC_OTHER, "tglg", RVS_MORE}, {0x1720, 0x173f, SC_OTHER, "hano", RVS_MORE},
    {0x1740, 0x175f, SC_OTHER, "buhd", RVS_MORE}, {0x1760, 0x177f, SC_OTHER, "tagb", RVS_MORE}, {0x1780, 0x17ff, SC_KHMR, "khmr", L"Leelawadee UI"},
    {0x1800, 0x18af, SC_OTHER, "mong", L"Mongolian Baiti"}, {0x18b0, 0x18ff, SC_OTHER, "cans", L"Gadugi"}, {0x1900, 0x194f, SC_OTHER, "limb", RVS_MORE},
    {0x1950, 0x197f, SC_OTHER, "tale", L"Microsoft Tai Le"}, {0x1980, 0x19df, SC_OTHER, "talu", L"Microsoft New Tai Lue"}, {0x19e0, 0x19ff, SC_KHMR, "khmr", L"Leelawadee UI"},
    {0x1a00, 0x1a1f, SC_OTHER, "bugi", L"Leelawadee UI"}, {0x1a20, 0x1aaf, SC_OTHER, "lana", RVS_MORE}, {0x1b00, 0x1b7f, SC_OTHER, "bali", RVS_MORE}, {0x1b80, 0x1bbf, SC_OTHER, "sund", RVS_MORE},
    {0x1bc0, 0x1bff, SC_OTHER, "batk", RVS_MORE}, {0x1c00, 0x1c4f, SC_OTHER, "lepc", RVS_MORE}, {0x1c50, 0x1c7f, SC_OTHER, "olck", L"Nirmala UI"},
    {0x1c80, 0x1c8f, SC_OTHER, "cyrl", L"Segoe UI"}, {0x1c90, 0x1cbf, SC_OTHER, "geor", L"Segoe UI"}, {0x1cc0, 0x1ccf, SC_OTHER, "sund", RVS_MORE},
    {0x1d00, 0x1eff, SC_OTHER, "latn", L"Segoe UI"}, {0x1f00, 0x1fff, SC_OTHER, "grek", L"Segoe UI"}, {0x2c60, 0x2c7f, SC_OTHER, "latn", L"Segoe UI"},
    {0x2c80, 0x2cff, SC_OTHER, "copt", L"Segoe UI Historic"}, {0x2d00, 0x2d2f, SC_OTHER, "geor", L"Segoe UI"}, {0x2d30, 0x2d7f, SC_OTHER, "tfng", L"Ebrima"},
    {0x2d80, 0x2ddf, SC_OTHER, "ethi", L"Ebrima"}, {0x2e80, 0x2fff, SC_OTHER, "hani", L"*"}, {0x3041, 0x30ff, SC_OTHER, "kana", L"Yu Gothic UI|MS Gothic|Microsoft YaHei UI"},
    {0x3100, 0x312f, SC_OTHER, "bopo", L"Microsoft JhengHei UI|Microsoft YaHei UI"}, {0x3130, 0x318f, SC_HANG, "hang", L"Malgun Gothic"}, {0x3400, 0x9fff, SC_OTHER, "hani", L"*"},
    {0xa000, 0xa4cf, SC_OTHER, "yi  ", L"Microsoft Yi Baiti"}, {0xa4d0, 0xa4ff, SC_OTHER, "lisu", L"Segoe UI|Sans Serif Collection"}, {0xa500, 0xa63f, SC_OTHER, "vai ", L"Ebrima"},
    {0xa640, 0xa69f, SC_OTHER, "cyrl", L"Segoe UI"}, {0xa6a0, 0xa6ff, SC_OTHER, "bamu", RVS_MORE}, {0xa720, 0xa7ff, SC_OTHER, "latn", L"Segoe UI"}, {0xa800, 0xa82f, SC_OTHER, "sylo", RVS_MORE},
    {0xa840, 0xa87f, SC_OTHER, "phag", L"Microsoft PhagsPa"}, {0xa880, 0xa8df, SC_OTHER, "saur", RVS_MORE}, {0xa8e0, 0xa8ff, SC_OTHER, "dev2", L"Nirmala UI|Sans Serif Collection"},
    {0xa900, 0xa92f, SC_OTHER, "kali", RVS_MORE}, {0xa930, 0xa95f, SC_OTHER, "rjng", RVS_MORE}, {0xa980, 0xa9df, SC_OTHER, "java", L"Javanese Text"},
    {0xa9e0, 0xa9ff, SC_MYMR, "mym2", L"Myanmar Text"}, {0xaa00, 0xaa5f, SC_OTHER, "cham", RVS_MORE}, {0xaa60, 0xaa7f, SC_MYMR, "mym2", L"Myanmar Text"},
    {0xaa80, 0xaadf, SC_OTHER, "tavt", RVS_MORE}, {0xab00, 0xab2f, SC_OTHER, "ethi", L"Ebrima"}, {0xab70, 0xabbf, SC_OTHER, "cher", L"Gadugi"},
    {0xabc0, 0xabff, SC_OTHER, "mtei", L"Nirmala UI|Sans Serif Collection"}, {0xac00, 0xd7ff, SC_HANG, "hang", L"Malgun Gothic"}, {0xf900, 0xfaff, SC_OTHER, "hani", L"*"},
    {0xfb00, 0xfb12, SC_OTHER, "latn", L"Segoe UI"}, {0xfb1d, 0xfb4f, SC_HEBR, "hebr", L"Segoe UI"}, {0xfb50, 0xfdff, SC_ARAB, "arab", L"Segoe UI"},
    {0xfe70, 0xfefe, SC_ARAB, "arab", L"Segoe UI"}, {0xff66, 0xff9f, SC_OTHER, "kana", L"Yu Gothic UI|MS Gothic"},
    {0x10280, 0x104ff, SC_OTHER, "DFLT", L"Segoe UI Historic|Ebrima|Gadugi|Sans Serif Collection"}, {0x10500, 0x1052f, SC_OTHER, "elba", RVS_MORE},
    {0x10530, 0x1056f, SC_OTHER, "aghb", RVS_MORE}, {0x10570, 0x107ff, SC_OTHER, "DFLT", L"Segoe UI Historic|Sans Serif Collection"},
    {0x10800, 0x1097f, SC_OTHER, "DFLT", L"Segoe UI Historic|Sans Serif Collection"}, {0x10980, 0x109ff, SC_OTHER, "merc", L"Segoe UI Historic|Sans Serif Collection"},
    {0x10a00, 0x10abf, SC_OTHER, "DFLT", L"Segoe UI Historic|Sans Serif Collection"}, {0x10ac0, 0x10aff, SC_OTHER, "mani", RVS_MORE},
    {0x10b00, 0x10b7f, SC_OTHER, "DFLT", L"Segoe UI Historic|Sans Serif Collection"}, {0x10b80, 0x10baf, SC_OTHER, "phlp", RVS_MORE},
    {0x10c00, 0x10c7f, SC_OTHER, "DFLT", L"Segoe UI Historic|Sans Serif Collection"}, {0x10c80, 0x10cff, SC_OTHER, "hung", RVS_MORE}, {0x10d00, 0x10d3f, SC_OTHER, "rohg", RVS_MORE},
    {0x10e80, 0x10ebf, SC_OTHER, "yezi", RVS_MORE}, {0x10f00, 0x10f2f, SC_OTHER, "sogo", RVS_MORE}, {0x10f30, 0x10f6f, SC_OTHER, "sogd", RVS_MORE}, {0x10f70, 0x10fff, SC_OTHER, "DFLT", RVS_MORE},
    {0x11000, 0x1107f, SC_OTHER, "DFLT", L"Segoe UI Historic|Sans Serif Collection"}, {0x11080, 0x110cf, SC_OTHER, "kthi", RVS_MORE}, {0x110d0, 0x110ff, SC_OTHER, "sora", L"Nirmala UI"},
    {0x11100, 0x1114f, SC_OTHER, "cakm", L"Nirmala UI|Sans Serif Collection"}, {0x11150, 0x1117f, SC_OTHER, "mahj", RVS_MORE}, {0x11180, 0x111df, SC_OTHER, "shrd", RVS_MORE},
    {0x11200, 0x1124f, SC_OTHER, "khoj", RVS_MORE}, {0x112b0, 0x112ff, SC_OTHER, "sind", RVS_MORE}, {0x11300, 0x1137f, SC_OTHER, "gran", RVS_MORE}, {0x11400, 0x1147f, SC_OTHER, "newa", RVS_MORE},
    {0x11480, 0x114df, SC_OTHER, "tirh", RVS_MORE}, {0x11580, 0x115ff, SC_OTHER, "sidd", RVS_MORE}, {0x11600, 0x1165f, SC_OTHER, "modi", RVS_MORE}, {0x11680, 0x116cf, SC_OTHER, "takr", RVS_MORE},
    {0x11700, 0x1174f, SC_OTHER, "ahom", RVS_MORE}, {0x11800, 0x1184f, SC_OTHER, "dogr", RVS_MORE}, {0x118a0, 0x118ff, SC_OTHER, "wara", RVS_MORE}, {0x11900, 0x1195f, SC_OTHER, "diak", RVS_MORE},
    {0x119a0, 0x119ff, SC_OTHER, "nand", RVS_MORE}, {0x11a00, 0x11a4f, SC_OTHER, "zanb", RVS_MORE}, {0x11a50, 0x11aaf, SC_OTHER, "soyo", RVS_MORE}, {0x11c00, 0x11c6f, SC_OTHER, "bhks", RVS_MORE},
    {0x11c70, 0x11cbf, SC_OTHER, "marc", RVS_MORE}, {0x11d00, 0x11d5f, SC_OTHER, "gonm", RVS_MORE}, {0x11d60, 0x11daf, SC_OTHER, "gong", RVS_MORE}, {0x11ee0, 0x11eff, SC_OTHER, "maka", RVS_MORE},
    {0x11f00, 0x11f5f, SC_OTHER, "kawi", RVS_MORE}, {0x12000, 0x12fff, SC_OTHER, "DFLT", L"Segoe UI Historic|Sans Serif Collection"},
    {0x13000, 0x143ff, SC_OTHER, "egyp", L"Segoe UI Historic"}, {0x16a40, 0x16acf, SC_OTHER, "DFLT", RVS_MORE}, {0x16ad0, 0x16aff, SC_OTHER, "bass", RVS_MORE},
    {0x16b00, 0x16b8f, SC_OTHER, "hmng", RVS_MORE}, {0x16e40, 0x16e9f, SC_OTHER, "medf", RVS_MORE}, {0x16f00, 0x16f9f, SC_OTHER, "plrd", RVS_MORE}, {0x1e100, 0x1e14f, SC_OTHER, "hmnp", RVS_MORE},
    {0x1e290, 0x1e2bf, SC_OTHER, "DFLT", RVS_MORE}, {0x1e2c0, 0x1e2ff, SC_OTHER, "wcho", RVS_MORE}, {0x1e4d0, 0x1e4ff, SC_OTHER, "nagm", RVS_MORE}, {0x1e800, 0x1e8df, SC_OTHER, "mend", RVS_MORE},
    {0x1e900, 0x1e95f, SC_OTHER, "adlm", L"Ebrima"}, {0x20000, 0x3ffff, SC_OTHER, "hani", L"*|SimSun-ExtB|SimSun-ExtG|MingLiU-ExtB"}};
enum { SCRIPTS = sizeof rvs_scripts / sizeof *rvs_scripts };
static int rvs_script_of(uint32_t c) {
    if (c < 0x41 || (c > 0x5a && c < 0x61) || (c > 0x7a && c < 0xaa) || c == 0xd7 || c == 0xf7 || (c >= 0xab && c < 0xc0 && c != 0xba)) return -1;
    int lo = 0, hi = SCRIPTS;
    while (lo < hi) { int m = (lo + hi) / 2; if (rvs_scripts[m].to < c) lo = m + 1; else hi = m; }
    return lo < SCRIPTS && rvs_scripts[lo].from <= c ? lo : -1;
}
static bool rvs_among(uint32_t c, const uint32_t *r, int n) {
    int lo = 0, hi = n;
    while (lo < hi) { int m = (lo + hi) / 2; if (r[2 * m + 1] < c) lo = m + 1; else hi = m; }
    return lo < n && r[2 * lo] <= c;
}
#define RVS_IN(c, table) rvs_among(c, table, sizeof table / 8)
/* Characters that belong to the one before them. */
static const uint32_t rvs_marks[] = {
    0x300, 0x36f, 0x483, 0x489, 0x591, 0x5bd, 0x5bf, 0x5bf, 0x5c1, 0x5c2, 0x5c4, 0x5c5, 0x5c7, 0x5c7, 0x610, 0x61a, 0x64b, 0x65f, 0x670, 0x670, 0x6d6, 0x6dc, 0x6df, 0x6e4,
    0x6e7, 0x6e8, 0x6ea, 0x6ed, 0x711, 0x711, 0x730, 0x74a, 0x7a6, 0x7b0, 0x7eb, 0x7f3, 0x8d3, 0x903, 0x93a, 0x93c, 0x93e, 0x94f, 0x951, 0x957, 0x962, 0x963, 0x981, 0x983,
    0x9bc, 0x9bc, 0x9be, 0x9cd, 0x9d7, 0x9d7, 0x9e2, 0x9e3, 0xa01, 0xa03, 0xa3c, 0xa51, 0xa70, 0xa71, 0xa75, 0xa75, 0xa81, 0xa83, 0xabc, 0xabc, 0xabe, 0xacd, 0xae2, 0xae3,
    0xb01, 0xb03, 0xb3c, 0xb3c, 0xb3e, 0xb57, 0xb62, 0xb63, 0xb82, 0xb82, 0xbbe, 0xbcd, 0xbd7, 0xbd7, 0xc00, 0xc04, 0xc3c, 0xc3c, 0xc3e, 0xc56, 0xc62, 0xc63, 0xc81, 0xc83, 0xcbc, 0xcbc,
    0xcbe, 0xcd6, 0xce2, 0xce3, 0xd00, 0xd03, 0xd3b, 0xd3c, 0xd3e, 0xd4d, 0xd57, 0xd57, 0xd62, 0xd63, 0xd81, 0xd83, 0xdca, 0xddf, 0xdf2, 0xdf3, 0xe31, 0xe31, 0xe33, 0xe3a, 0xe47, 0xe4e,
    0xeb1, 0xeb1, 0xeb3, 0xebc, 0xec8, 0xece, 0xf18, 0xf19, 0xf35, 0xf35, 0xf37, 0xf37, 0xf39, 0xf39, 0xf3e, 0xf3f, 0xf71, 0xf84, 0xf86, 0xf87, 0xf8d, 0xfbc, 0xfc6, 0xfc6,
    0x102b, 0x103e, 0x1056, 0x1059, 0x105e, 0x1060, 0x1062, 0x1064, 0x1067, 0x106d, 0x1071, 0x1074, 0x1082, 0x108d, 0x108f, 0x108f, 0x109a, 0x109d, 0x1160, 0x11ff, 0x135d, 0x135f,
    0x17b4, 0x17d3, 0x17dd, 0x17dd, 0x180b, 0x180f, 0x1920, 0x193b, 0x1a17, 0x1a1b, 0x1a55, 0x1a7f, 0x1ab0, 0x1aff, 0x1b00, 0x1b04, 0x1b34, 0x1b44, 0x1b6b, 0x1b73, 0x1b80, 0x1b82, 0x1ba1, 0x1bad, 0x1be6, 0x1bf3, 0x1c24, 0x1c37, 0x1dc0, 0x1dff, 0x200c, 0x200d, 0x20d0, 0x20ff, 0x302a, 0x302f, 0x3099, 0x309a, 0xa823, 0xa827, 0xa8b4, 0xa8c5, 0xa947, 0xa953, 0xa980, 0xa983, 0xa9b3, 0xa9c0, 0xaa29, 0xaa36, 0xaa43, 0xaa43, 0xaa4c, 0xaa4d, 0xabe3, 0xabed,
    0xfb1e, 0xfb1e, 0xfe00, 0xfe0f, 0xfe20, 0xfe2f, 0x1f3fb, 0x1f3ff, 0xe0020, 0xe007f, 0xe0100, 0xe01ef};
static bool rvs_is_mark(uint32_t c) { return c >= 0x300 && RVS_IN(c, rvs_marks); }
static const uint32_t rvs_faces[] = { /* drawn in colour even without asking */
    0x231a, 0x231b, 0x23e9, 0x23ec, 0x23f0, 0x23f0, 0x23f3, 0x23f3, 0x25fd, 0x25fe, 0x2614, 0x2615, 0x2648, 0x2653, 0x267f, 0x267f, 0x2693, 0x2693, 0x26a1, 0x26a1, 0x26aa, 0x26ab,
    0x26bd, 0x26be, 0x26c4, 0x26c5, 0x26ce, 0x26ce, 0x26d4, 0x26d4, 0x26ea, 0x26ea, 0x26f2, 0x26f3, 0x26f5, 0x26f5, 0x26fa, 0x26fa, 0x26fd, 0x26fd, 0x2705, 0x2705, 0x270a, 0x270b, 0x2728, 0x2728,
    0x274c, 0x274c, 0x274e, 0x274e, 0x2753, 0x2755, 0x2757, 0x2757, 0x2795, 0x2797, 0x27b0, 0x27b0, 0x27bf, 0x27bf, 0x2b1b, 0x2b1c, 0x2b50, 0x2b50, 0x2b55, 0x2b55,
    0x1f004, 0x1f004, 0x1f0cf, 0x1f0cf, 0x1f18e, 0x1f18e, 0x1f191, 0x1f19a, 0x1f1e6, 0x1f1ff, 0x1f200, 0x1f320, 0x1f32d, 0x1f335, 0x1f337, 0x1f37c, 0x1f37e, 0x1f393, 0x1f3a0, 0x1f3ca, 0x1f3cf, 0x1f3d3,
    0x1f3e0, 0x1f3f0, 0x1f3f4, 0x1f3f4, 0x1f3f8, 0x1f43e, 0x1f440, 0x1f440, 0x1f442, 0x1f4fc, 0x1f4ff, 0x1f53d, 0x1f54b, 0x1f54e, 0x1f550, 0x1f567, 0x1f57a, 0x1f57a, 0x1f595, 0x1f596, 0x1f5a4, 0x1f5a4,
    0x1f5fb, 0x1f64f, 0x1f680, 0x1f6c5, 0x1f6cc, 0x1f6cc, 0x1f6d0, 0x1f6d2, 0x1f6d5, 0x1f6df, 0x1f6eb, 0x1f6ec, 0x1f6f4, 0x1f6ff, 0x1f7e0, 0x1f7ff, 0x1f90c, 0x1faff};

/* ---- tables shared by substitution and placement ---- */
static int rvs_cover(const rvf_font *f, uint32_t t, unsigned g) {
    int kind = (int)rvf_2(f, t), lo = 0, hi = (int)rvf_2(f, t + 2);
    while (lo < hi) {
        int m = (lo + hi) / 2;
        uint32_t r = t + 4 + (kind == 1 ? 2 : 6) * (uint32_t)m;
        unsigned a = rvf_2(f, r), b = kind == 1 ? a : rvf_2(f, r + 2);
        if (g < a) hi = m; else if (g > b) lo = m + 1;
        else return kind == 1 ? m : (int)(rvf_2(f, r + 4) + g - a);
    }
    return -1;
}
static int rvs_class(const rvf_font *f, uint32_t t, unsigned g) {
    if (rvf_2(f, t) == 1) { unsigned s = rvf_2(f, t + 2); return g >= s && g < s + rvf_2(f, t + 4) ? (int)rvf_2(f, t + 6 + 2 * (g - s)) : 0; }
    int lo = 0, hi = (int)rvf_2(f, t + 2);
    while (lo < hi) {
        int m = (lo + hi) / 2;
        uint32_t r = t + 4 + 6 * (uint32_t)m;
        if (g < rvf_2(f, r)) hi = m; else if (g > rvf_2(f, r + 2)) lo = m + 1; else return (int)rvf_2(f, r + 4);
    }
    return 0;
}
static uint8_t rvs_kind(const rvf_font *f, unsigned g, uint32_t c) {
    uint32_t d = f->gdef ? rvf_2(f, f->gdef + 4) : 0;
    if (d) { int k = rvs_class(f, f->gdef + d, g); return (uint8_t)(k > 3 ? 0 : k); }
    return rvs_is_mark(c) ? 3 : 1;
}
typedef struct { const rvf_font *f; rvs_list *l; uint32_t table; bool place, rtl; unsigned flag, set; int deep, work; uint8_t ligs; bool apart; /* rules stay inside a syllable, numbered by `to` */ } rvs_job;
static bool rvs_skips(const rvs_job *j, const rvs_g *g) {
    unsigned k = j->flag;
    if (g->kind == 1) return k & 2;
    if (g->kind == 2) return k & 4;
    if (g->kind != 3) return false;
    if (k & 8) return true;
    if (k & 16) { uint32_t s = j->f->gdef + rvf_2(j->f, j->f->gdef + 12); return rvs_cover(j->f, s + rvf_4(j->f, s + 4 + 4 * j->set), g->g) < 0; }
    if (k >> 8) { uint32_t s = rvf_2(j->f, j->f->gdef + 10); return !s || rvs_class(j->f, j->f->gdef + s, g->g) != (int)(k >> 8); }
    return false;
}
static int rvs_after(const rvs_job *j, int i) { int was = j->l->g[i].to; do i++; while (i < j->l->len && rvs_skips(j, &j->l->g[i])); return i < j->l->len && (!j->apart || j->l->g[i].to == was) ? i : -1; }
static int rvs_before(const rvs_job *j, int i) { int was = j->l->g[i].to; do i--; while (i >= 0 && rvs_skips(j, &j->l->g[i])); return i >= 0 && j->apart && j->l->g[i].to != was ? -1 : i; }
static void rvs_room(rvs_list *l, int n) { if (n > l->cap) l->g = (rvs_g *)rvw_mem(l->g, (size_t)(l->cap = n * 2 + 32) * sizeof *l->g); }
static int rvs_apply(rvs_job *j, unsigned lookup, int i);

/* ---- rules that look at what is around ---- */
enum { RV_GLYPHS, RV_CLASSES, RV_COVERS };
static bool rvs_match(const rvs_job *j, int how, uint32_t list, uint32_t base, int n, int i, int step, int *at) {
    for (int k = 0; k < n; k++) {
        i = step > 0 ? rvs_after(j, i) : rvs_before(j, i);
        if (i < 0) return false;
        unsigned v = rvf_2(j->f, list + 2 * (uint32_t)k), g = j->l->g[i].g;
        if (how == RV_GLYPHS ? v != g : how == RV_CLASSES ? (int)v != rvs_class(j->f, base, g) : rvs_cover(j->f, base + v, g) < 0) return false;
        if (at) at[k + 1] = i;
    }
    return true;
}
/* Runs the lookups a matched rule asks for. Returns where to go on. */
static int rvs_nested(rvs_job *j, uint32_t rec, int n, int *at, int count) {
    int len = j->l->len, end = at[count - 1] + 1;
    unsigned flag = j->flag, set = j->set;
    for (int k = 0; k < n && k < 64; k++) {
        int seq = (int)rvf_2(j->f, rec + 4 * (uint32_t)k);
        if (seq >= count || at[seq] >= j->l->len) continue;
        int old = j->l->len;
        rvs_apply(j, rvf_2(j->f, rec + 4 * (uint32_t)k + 2), at[seq]);
        j->flag = flag; j->set = set;
        int d = j->l->len - old;
        if (d) for (int m = seq + 1; m < count; m++) { at[m] += d; if (at[m] <= at[seq]) at[m] = at[seq]; }
    }
    end += j->l->len - len;
    return end > at[0] ? end : at[0] + 1;
}
static int rvs_context(rvs_job *j, uint32_t t, int i, bool chain) {
    const rvf_font *f = j->f;
    int kind = (int)rvf_2(f, t), at[65] = {i};
    unsigned g = j->l->g[i].g;
    if (kind == 3) {
        uint32_t p = t + 2, back = 0;
        int nb = 0, na = 0, n;
        if (chain) { nb = (int)rvf_2(f, p); back = p + 2; p = back + 2 * (uint32_t)nb; }
        n = (int)rvf_2(f, p);
        uint32_t in = p + (chain ? 2 : 4), rec = in + 2 * (uint32_t)n, ahead = 0;
        int m = chain ? 0 : (int)rvf_2(f, p + 2);
        if (n < 1 || n > 64 || rvs_cover(f, t + rvf_2(f, in), g) < 0) return 0;
        if (chain) { na = (int)rvf_2(f, rec); ahead = rec + 2; rec = ahead + 2 * (uint32_t)na; m = (int)rvf_2(f, rec); rec += 2; }
        if (!rvs_match(j, RV_COVERS, in + 2, t, n - 1, i, 1, at) || !rvs_match(j, RV_COVERS, back, t, nb, i, -1, NULL) || !rvs_match(j, RV_COVERS, ahead, t, na, at[n - 1], 1, NULL)) return 0;
        return rvs_nested(j, rec, m, at, n);
    }
    int cover = rvs_cover(f, t + rvf_2(f, t + 2), g), how = kind == 2 ? RV_CLASSES : RV_GLYPHS;
    if (cover < 0 || (kind != 1 && kind != 2)) return 0;
    uint32_t cb = t + rvf_2(f, t + 4), ci = chain ? t + rvf_2(f, t + 6) : cb, ca = t + rvf_2(f, t + 8), sets = kind == 1 ? t + 4 : t + (chain ? 10 : 6);
    int pick = kind == 1 ? cover : rvs_class(f, ci, g);
    if (pick >= (int)rvf_2(f, sets)) return 0;
    uint32_t set = rvf_2(f, sets + 2 + 2 * (uint32_t)pick);
    if (!set) return 0;
    set += t;
    int rules = (int)rvf_2(f, set);
    for (int r = 0; r < rules; r++) {
        uint32_t p = set + rvf_2(f, set + 2 + 2 * (uint32_t)r), back = 0, ahead = 0;
        int nb = 0, na = 0, n, m;
        if (chain) { nb = (int)rvf_2(f, p); back = p + 2; p = back + 2 * (uint32_t)nb; }
        n = (int)rvf_2(f, p);
        uint32_t in = p + (chain ? 2 : 4), rec = in + 2 * (uint32_t)(n - 1);
        m = (int)rvf_2(f, p + 2);
        if (n < 1 || n > 64) continue;
        if (chain) { na = (int)rvf_2(f, rec); ahead = rec + 2; rec = ahead + 2 * (uint32_t)na; m = (int)rvf_2(f, rec); rec += 2; }
        if (rvs_match(j, how, in, ci, n - 1, i, 1, at) && rvs_match(j, how, back, cb, nb, i, -1, NULL) && rvs_match(j, how, ahead, ca, na, at[n - 1], 1, NULL)) return rvs_nested(j, rec, m, at, n);
    }
    return 0;
}

/* ---- substitution ---- */
static void rvs_become(rvs_job *j, rvs_g *g, unsigned to) { g->g = (uint16_t)to; g->kind = rvs_kind(j->f, to, g->c); g->changed = true; }
static int rvs_swap(rvs_job *j, int kind, uint32_t t, int i) {
    const rvf_font *f = j->f;
    rvs_list *l = j->l;
    rvs_g *g = &l->g[i];
    int c = kind == 5 || kind == 6 ? 0 : rvs_cover(f, t + rvf_2(f, t + 2), g->g);
    if (c < 0) return 0;
    switch (kind) {
    case 1:
        if (rvf_2(f, t) == 1) rvs_become(j, g, (g->g + rvf_2(f, t + 4)) & 0xffff);
        else if (c < (int)rvf_2(f, t + 4)) rvs_become(j, g, rvf_2(f, t + 6 + 2 * (uint32_t)c));
        else return 0;
        return i + 1;
    case 2: {
        uint32_t s = t + rvf_2(f, t + 6 + 2 * (uint32_t)c);
        int n = (int)rvf_2(f, s);
        if (c >= (int)rvf_2(f, t + 4) || n > 64 || l->len > 60000) return 0;
        rvs_g old = *g;
        rvs_room(l, l->len + n);
        memmove(l->g + i + n, l->g + i + 1, (size_t)(l->len - i - 1) * sizeof old);
        l->len += n - 1;
        for (int k = 0; k < n; k++) { l->g[i + k] = old; rvs_become(j, &l->g[i + k], rvf_2(f, s + 2 + 2 * (uint32_t)k)); if (n > 1) { l->g[i + k].lig = 0; } }
        return i + n;
    }
    case 3: {
        uint32_t s = t + rvf_2(f, t + 6 + 2 * (uint32_t)c);
        if (!rvf_2(f, s)) return 0;
        rvs_become(j, g, rvf_2(f, s + 2));
        return i + 1;
    }
    case 4: {
        uint32_t s = t + rvf_2(f, t + 6 + 2 * (uint32_t)c);
        int n = (int)rvf_2(f, s);
        for (int k = 0; k < n; k++) {
            uint32_t r = s + rvf_2(f, s + 2 + 2 * (uint32_t)k);
            int parts = (int)rvf_2(f, r + 2), at[32] = {i};
            if (parts < 1 || parts > 32 || !rvs_match(j, RV_GLYPHS, r + 4, 0, parts - 1, i, 1, at)) continue;
            bool marks = g->kind == 3;
            for (int q = 1; q < parts; q++) marks &= l->g[at[q]].kind == 3;
            /* Marks between the parts stay, and remember which part they were on. */
            uint8_t id = marks ? 0 : (uint8_t)(++j->ligs ? j->ligs : ++j->ligs);
            int done = 1, end = at[parts - 1];
            if (!marks) for (int q = i + 1; q < l->len; q++) {
                if (done < parts && q == at[done]) { done++; continue; }
                if (q > end && l->g[q].kind != 3) break;
                if (l->g[q].kind == 3) { l->g[q].lig = id; l->g[q].part = (uint8_t)done; }
            }
            for (int q = 1; q < parts; q++) { if (l->g[at[q]].cl < g->cl) g->cl = l->g[at[q]].cl; g->mask |= l->g[at[q]].mask & 0x7fff; }
            for (int q = parts - 1; q > 0; q--) { memmove(l->g + at[q], l->g + at[q] + 1, (size_t)(l->len - at[q] - 1) * sizeof *g); l->len--; }
            rvs_become(j, g, rvf_2(f, r));
            if (!marks) { g->kind = g->kind == 3 ? 3 : 2; g->lig = id; g->parts = (uint8_t)parts; g->part = 0; }
            return i + 1;
        }
        return 0;
    }
    case 8: {
        int nb = (int)rvf_2(f, t + 4);
        uint32_t back = t + 6, p = back + 2 * (uint32_t)nb;
        int na = (int)rvf_2(f, p);
        uint32_t ahead = p + 2, out = ahead + 2 * (uint32_t)na;
        if (c >= (int)rvf_2(f, out) || !rvs_match(j, RV_COVERS, back, t, nb, i, -1, NULL) || !rvs_match(j, RV_COVERS, ahead, t, na, i, 1, NULL)) return 0;
        rvs_become(j, g, rvf_2(f, out + 2 + 2 * (uint32_t)c));
        return i + 1;
    }
    default: return 0;
    }
}

/* ---- placement ---- */
static uint32_t rvs_value(const rvf_font *f, uint32_t p, unsigned kind, rvs_g *g) {
    if (kind & 1) { if (g) g->x += (float)rvf_s2(f, p); p += 2; }
    if (kind & 2) { if (g) g->y += (float)rvf_s2(f, p); p += 2; }
    if (kind & 4) { if (g) g->adv += (float)rvf_s2(f, p); p += 2; }
    for (int b = 3; b < 8; b++) if (kind >> b & 1) p += 2;
    return p;
}
static int rvs_size(unsigned kind) { int n = 0; for (int b = 0; b < 8; b++) n += kind >> b & 1; return n * 2; }
static bool rvs_sit(rvs_job *j, int mark, int base, uint32_t marks, int c, uint32_t anchors, int row, int classes) {
    const rvf_font *f = j->f;
    int cls = (int)rvf_2(f, marks + 2 + 4 * (uint32_t)c);
    uint32_t m = marks + rvf_2(f, marks + 4 + 4 * (uint32_t)c), a = rvf_2(f, anchors + 2 + 2 * (uint32_t)(row * classes + cls));
    if (!a || cls >= classes || c >= (int)rvf_2(f, marks)) return false;
    a += anchors;
    rvs_g *g = &j->l->g[mark];
    g->tie = 1; g->to = base;
    g->x = (float)(rvf_s2(f, a + 2) - rvf_s2(f, m + 2)); g->y = (float)(rvf_s2(f, a + 4) - rvf_s2(f, m + 4));
    return true;
}
static int rvs_put(rvs_job *j, int kind, uint32_t t, int i) {
    const rvf_font *f = j->f;
    rvs_list *l = j->l;
    rvs_g *g = &l->g[i];
    int c = rvs_cover(f, t + rvf_2(f, t + 2), g->g);
    if (c < 0) return 0;
    switch (kind) {
    case 1: {
        unsigned v = rvf_2(f, t + 4);
        rvs_value(f, rvf_2(f, t) == 1 ? t + 6 : t + 8 + (uint32_t)(c * rvs_size(v)), v, g);
        return i + 1;
    }
    case 2: {
        unsigned v1 = rvf_2(f, t + 4), v2 = rvf_2(f, t + 6), s1 = (unsigned)rvs_size(v1), s2 = (unsigned)rvs_size(v2);
        int n = rvs_after(j, i);
        if (n < 0) return 0;
        if (rvf_2(f, t) == 1) {
            uint32_t s = t + rvf_2(f, t + 10 + 2 * (uint32_t)c);
            int lo = 0, hi = (int)rvf_2(f, s);
            while (lo < hi) {
                int m = (lo + hi) / 2;
                uint32_t r = s + 2 + (2 + s1 + s2) * (uint32_t)m;
                unsigned o = rvf_2(f, r);
                if (o < l->g[n].g) lo = m + 1; else if (o > l->g[n].g) hi = m;
                else { rvs_value(f, rvs_value(f, r + 2, v1, g), v2, &l->g[n]); return v2 ? n + 1 : n; }
            }
            return 0;
        }
        unsigned a = (unsigned)rvs_class(f, t + rvf_2(f, t + 8), g->g), b = (unsigned)rvs_class(f, t + rvf_2(f, t + 10), l->g[n].g), na = rvf_2(f, t + 12), nb = rvf_2(f, t + 14);
        if (a >= na || b >= nb) return 0;
        rvs_value(f, rvs_value(f, t + 16 + (a * nb + b) * (s1 + s2), v1, g), v2, &l->g[n]);
        return v2 ? n + 1 : n;
    }
    case 3: {
        int n = rvs_after(j, i), d = n < 0 ? -1 : rvs_cover(f, t + rvf_2(f, t + 2), l->g[n].g);
        uint32_t out = rvf_2(f, t + 8 + 4 * (uint32_t)c), in = d < 0 ? 0 : rvf_2(f, t + 6 + 4 * (uint32_t)d);
        if (!out || !in) return 0;
        out += t; in += t;
        rvs_g *h = &l->g[n];
        float ox = (float)rvf_s2(f, out + 2), oy = (float)rvf_s2(f, out + 4), ix = (float)rvf_s2(f, in + 2), iy = (float)rvf_s2(f, in + 4);
        if (j->rtl) { float e = ox + g->x; g->adv -= e; g->x -= e; h->adv = ix + h->x; }
        else { g->adv = ox + g->x; float e = ix + h->x; h->adv -= e; h->x -= e; }
        if (j->flag & 1) { g->tie = 2; g->to = n; g->y = iy - oy; } else { h->tie = 2; h->to = i; h->y = oy - iy; }
        return i + 1;
    }
    case 4: case 5: case 6: {
        int b;
        if (kind == 6) {
            b = rvs_before(j, i);
            if (b < 0 || l->g[b].kind != 3 || (l->g[b].lig != g->lig && l->g[b].lig && g->lig) || (l->g[b].lig == g->lig && l->g[b].part != g->part)) return 0;
        } else {
            for (b = i - 1; b >= 0 && l->g[b].kind == 3; b--) {}
            if (b < 0) return 0;
        }
        int d = rvs_cover(f, t + rvf_2(f, t + 4), l->g[b].g), classes = (int)rvf_2(f, t + 6), row = d;
        if (d < 0) return 0;
        uint32_t anchors = t + rvf_2(f, t + 10);
        if (d >= (int)rvf_2(f, anchors)) return 0;
        if (kind == 5) {
            anchors += rvf_2(f, anchors + 2 + 2 * (uint32_t)d);
            int n = (int)rvf_2(f, anchors);
            if (!n) return 0;
            row = l->g[b].lig && l->g[b].lig == g->lig && g->part ? (g->part < n ? g->part : n) - 1 : n - 1;
        }
        return rvs_sit(j, i, b, t + rvf_2(f, t + 8), c, anchors, row, classes) ? i + 1 : 0;
    }
    default: return 0;
    }
}
/* Applies one lookup at one glyph. Returns where to go on, or 0 for no match. */
static int rvs_apply(rvs_job *j, unsigned lookup, int i) {
    const rvf_font *f = j->f;
    uint32_t list = j->table + rvf_2(f, j->table + 8), t = list + rvf_2(f, list + 2 + 2 * lookup);
    if (lookup >= rvf_2(f, list) || j->deep > 5 || ++j->work > 400000) return 0;
    int kind = (int)rvf_2(f, t), subs = (int)rvf_2(f, t + 4), to = 0;
    j->flag = rvf_2(f, t + 2);
    j->set = j->flag & 16 ? rvf_2(f, t + 6 + 2 * (uint32_t)subs) : 0;
    if (rvs_skips(j, &j->l->g[i])) return 0;
    j->deep++;
    for (int s = 0; s < subs && !to; s++) {
        uint32_t u = t + rvf_2(f, t + 6 + 2 * (uint32_t)s);
        int k = kind;
        if (k == (j->place ? 9 : 7)) { k = (int)rvf_2(f, u + 2); u += rvf_4(f, u + 4); }
        if (k == (j->place ? 7 : 5) || k == (j->place ? 8 : 6)) to = rvs_context(j, u, i, k == (j->place ? 8 : 6));
        else to = j->place ? rvs_put(j, k, u, i) : rvs_swap(j, k, u, i);
    }
    j->deep--;
    return to;
}

/* ---- which rules a font has for a script ---- */
typedef struct { const char *tag; uint16_t mask; } rvs_want;
static uint32_t rvs_lang(const rvf_font *f, uint32_t table, const char *tag) {
    if (!table) return 0;
    uint32_t list = table + rvf_2(f, table + 4), found = 0;
    int n = (int)rvf_2(f, list), rank = 0;
    /* A new-style Indian tag such as dev2 falls back to the old one, deva. */
    static const char *old[] = {"dev2deva", "bng2beng", "gur2guru", "gjr2gujr", "ory2orya", "tml2taml", "tel2telu", "knd2knda", "mlm2mlym", "mym2mymr", "kanahani"};
    const char *second = NULL;
    for (int i = 0; i < 11; i++) if (!memcmp(old[i], tag, 4)) second = old[i] + 4;
    for (int i = 0; i < n; i++) {
        uint32_t r = list + 2 + 6 * (uint32_t)i;
        if (r + 6 > f->b.n) break;
        const char *s = (const char *)f->b.d + r;
        int k = !memcmp(s, tag, 4) ? 4 : second && !memcmp(s, second, 4) ? 3 : !memcmp(s, "DFLT", 4) ? 2 : !memcmp(s, "latn", 4) ? 1 : 0;
        if (k > rank) { rank = k; found = list + rvf_2(f, r + 4); }
    }
    return found && rvf_2(f, found) ? found + rvf_2(f, found) : 0;
}
static int rvs_order(const void *a, const void *b) { return *(const uint32_t *)a < *(const uint32_t *)b ? -1 : *(const uint32_t *)a > *(const uint32_t *)b; }
static void rvs_rules(rvs_job *j, const char *script, const rvs_want *want, int wants) {
    const rvf_font *f = j->f;
    uint32_t lang = rvs_lang(f, j->table, script), use[256], list = j->table + rvf_2(f, j->table + 6);
    int n = lang ? (int)rvf_2(f, lang + 4) : 0, len = 0, must = lang ? (int)rvf_2(f, lang + 2) : 0xffff;
    for (int i = -1; i < n; i++) {
        int k = i < 0 ? must : (int)rvf_2(f, lang + 6 + 2 * (uint32_t)i);
        uint32_t r = list + 2 + 6 * (uint32_t)k, t = list + rvf_2(f, r + 4);
        if (k == 0xffff || r + 6 > f->b.n) continue;
        unsigned mask = 0;
        for (int w = 0; w < wants; w++) if (!memcmp(f->b.d + r, want[w].tag, 4)) mask = want[w].mask;
        if (i < 0 && want->mask == 1) mask = 1;
        int m = mask ? (int)rvf_2(f, t + 2) : 0;
        for (int q = 0; q < m && len < 256; q++) use[len++] = rvf_2(f, t + 4 + 2 * (uint32_t)q) << 16 | mask;
    }
    qsort(use, (size_t)len, 4, rvs_order);
    for (int i = 0; i < len; i++) {
        unsigned look = use[i] >> 16, mask = use[i] & 0xffff;
        while (i + 1 < len && use[i + 1] >> 16 == look) mask |= use[++i] & 0xffff;
        uint32_t ll = j->table + rvf_2(f, j->table + 8), t = ll + rvf_2(f, ll + 2 + 2 * look), sub = t + rvf_2(f, t + 6);
        int kind = (int)rvf_2(f, t);
        if (kind == 7 && !j->place) kind = (int)rvf_2(f, sub + 2);
        if (kind == 8 && !j->place) { for (int p = j->l->len; p--;) if (j->l->g[p].mask & mask) rvs_apply(j, look, p); continue; }
        for (int p = 0; p < j->l->len;) { int to = j->l->g[p].mask & mask ? rvs_apply(j, look, p) : 0; p = to > 0 ? to : p + 1; }
    }
}
static void rvs_one(rvs_job *j, const char *script, const char *tag, unsigned mask) { rvs_want w = {tag, (uint16_t)mask}; rvs_rules(j, script, &w, 1); }
/* Would this feature change these glyphs on their own? */
static bool rvs_would(rvs_job *j, const char *script, const char *tag, const rvs_g *a, const rvs_g *b, const rvs_g *c) {
    rvs_g two[64] = {*a, *b};
    if (c) two[2] = *c;
    rvs_list l = {(rvs_g *)rvw_mem(NULL, sizeof two), c ? 3 : 2, 64};
    memcpy(l.g, two, sizeof two);
    for (int i = 0; i < l.len; i++) { l.g[i].mask = 1; l.g[i].changed = false; }
    rvs_job k = *j;
    k.l = &l; k.work = k.deep = 0; k.apart = false;
    rvs_one(&k, script, tag, 1);
    bool yes = l.len == 1;
    free(l.g);
    return yes;
}

/* ---- Arabic: letters change shape by their neighbours ---- */
/* 0 stands alone, 1 joins the letter before it, 2 joins both, 3 is looked through. */
static int rvs_joins(uint32_t c) {
    if (c == 0x200d || c == 0x640 || c == 0x180a || c == 0x7fa) return 2;
    if (c == 0x200c || c == 0x180e) return 0;
    if (rvs_is_mark(c) || c == 0x70f) return 3;
    if (c >= 0x622 && c <= 0x64a) {
        static const uint8_t t[] = {1, 1, 1, 1, 2, 1, 2, 1, 2, 2, 2, 2, 2, 1, 1, 1, 1, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 1, 2, 2};
        return t[c - 0x622];
    }
    if (c == 0x620 || c == 0x66e || c == 0x66f || (c >= 0x678 && c <= 0x687) || (c >= 0x69a && c <= 0x6bf) || c == 0x6c1 || c == 0x6c2 || c == 0x6cc || c == 0x6ce || c == 0x6d0 || c == 0x6d1 || (c >= 0x6fa && c <= 0x6fc) || c == 0x6ff) return 2;
    if ((c >= 0x671 && c <= 0x673) || (c >= 0x675 && c <= 0x677) || (c >= 0x688 && c <= 0x699) || c == 0x6c0 || (c >= 0x6c3 && c <= 0x6cb) || c == 0x6cd || c == 0x6cf || c == 0x6d2 || c == 0x6d3 || c == 0x6d5 || c == 0x6ee || c == 0x6ef) return 1;
    if (c >= 0x750 && c <= 0x77f) return (c >= 0x759 && c <= 0x75b) || c == 0x76b || c == 0x76c || c == 0x771 || c == 0x773 || c == 0x774 || c == 0x778 || c == 0x779 ? 1 : 2;
    if (c >= 0x8a0 && c <= 0x8b4) return c == 0x8ad ? 0 : (c >= 0x8aa && c <= 0x8ac) || c == 0x8ae || c == 0x8b1 || c == 0x8b2 ? 1 : 2;
    if (c >= 0x710 && c <= 0x72f) return c == 0x710 || (c >= 0x715 && c <= 0x719) || c == 0x71e || c == 0x728 || c == 0x72a || c == 0x72c || c == 0x72f ? 1 : 2;
    if (c == 0x1807 || (c >= 0x1820 && c <= 0x18aa) || (c >= 0x7ca && c <= 0x7ea) || (c >= 0x1e900 && c <= 0x1e943)) return 2;
    return 0;
}
enum { M_ISOL = 2, M_INIT = 4, M_MEDI = 8, M_FINA = 16 };
static void rvs_arabic(rvs_list *l) {
    int last = -1;
    for (int i = 0; i < l->len; i++) {
        int k = rvs_joins(l->g[i].c);
        if (k == 3) continue;
        bool tied = k > 0 && last >= 0 && rvs_joins(l->g[last].c) == 2;
        if (tied) l->g[last].mask = (uint16_t)((l->g[last].mask & 1) | (l->g[last].mask & M_FINA ? M_MEDI : M_INIT));
        l->g[i].mask = (uint16_t)(1 | (tied ? M_FINA : M_ISOL));
        last = i;
    }
}

/* ---- Indian scripts: parts of a syllable are drawn out of order ---- */
enum { K_X, K_C, K_V, K_N, K_H, K_M, K_S, K_J, K_Z };
enum { AT_REPH = 1, AT_PRE_M, AT_PRE_C, AT_BASE, AT_MAIN, AT_ABOVE, AT_PRE_SUB, AT_BELOW, AT_SUB, AT_PRE_POST, AT_POST, AT_AFTER_POST, AT_SIGN };
enum { M_RPHF = 2, M_HALF = 4, M_BLWF = 8, M_PSTF = 16, M_PREF = 32, M_INITL = 64 };
static void rvs_indic_kind(rvs_g *g) {
    uint32_t c = g->c, o = c & 0x7f;
    int s = g->script;
    g->cat = K_X; g->pos = AT_SIGN;
    if (c == 0x200d) { g->cat = K_J; return; }
    if (c == 0x200c) { g->cat = K_Z; return; }
    if (c == 0xa0 || c == 0x25cc) { g->cat = K_C; return; }
    if (c < 0x900 || c > 0xdff) return;
    if (s == SC_SINH) {
        if (o >= 0x1a && o <= 0x46) g->cat = K_C;
        else if (o >= 5 && o <= 0x16) g->cat = K_V;
        else if (o == 0x4a) g->cat = K_H;
        else if ((o >= 0x4f && o <= 0x5f) || o == 0x72 || o == 0x73) { g->cat = K_M; g->pos = o == 0x59 || o == 0x5b ? AT_PRE_M : AT_SUB; }
        else if (o >= 1 && o <= 3) g->cat = K_S;
        return;
    }
    if ((o >= 0x15 && o <= 0x39) || (o >= 0x58 && o <= 0x5f && !(s == SC_TAML)) || (s == SC_BENG && (o == 0x70 || o == 0x71 || o == 0x4e)) || (s == SC_DEVA && o >= 0x78) || (s == SC_MLYM && o >= 0x7a) || (s == SC_ORYA && o == 0x71)) g->cat = K_C;
    else if ((o >= 4 && o <= 0x14) || o == 0x60 || o == 0x61 || (s == SC_DEVA && o >= 0x72 && o <= 0x77) || (s == SC_GURU && (o == 0x72 || o == 0x73))) g->cat = K_V;
    else if (o == 0x4d) g->cat = K_H;
    else if (o == 0x3c) g->cat = K_N;
    else if (o <= 3 || (o >= 0x50 && o <= 0x54) || (s == SC_GURU && (o == 0x70 || o == 0x71 || o == 0x75))) g->cat = K_S;
    else if ((o >= 0x3a && o <= 0x4f) || (o >= 0x55 && o <= 0x57) || o == 0x62 || o == 0x63) {
        g->cat = K_M;
        bool low = (o >= 0x41 && o <= 0x44) || o == 0x62 || o == 0x63, high = o >= 0x45 && o <= 0x48;
        bool pre = s == SC_DEVA ? o == 0x3f || o == 0x4e : s == SC_BENG ? o == 0x3f || o == 0x47 || o == 0x48 : s == SC_GURU || s == SC_GUJR ? o == 0x3f : s == SC_ORYA ? o == 0x47 : s == SC_TAML || s == SC_MLYM ? o >= 0x46 && o <= 0x48 : false;
        switch (s) {
        case SC_DEVA: g->pos = AT_SUB; break;
        case SC_BENG: g->pos = low ? AT_SUB : AT_AFTER_POST; break;
        case SC_GUJR: g->pos = high ? AT_SUB : AT_AFTER_POST; break;
        case SC_ORYA: g->pos = low ? AT_SUB : o == 0x3f || o == 0x56 ? AT_MAIN : AT_AFTER_POST; break;
        case SC_TAML: g->pos = o == 0x40 ? AT_SUB : AT_AFTER_POST; break;
        case SC_TELU: g->pos = o == 0x43 || o == 0x44 ? AT_SUB : AT_PRE_SUB; break;
        case SC_KNDA: g->pos = o == 0x43 || o == 0x44 || o == 0x55 || o == 0x56 ? AT_SUB : AT_PRE_SUB; break;
        default: g->pos = AT_AFTER_POST;
        }
        if (pre) g->pos = AT_PRE_M;
    }
}
static void rvs_move(rvs_list *l, int from, int to) {
    rvs_g g = l->g[from];
    if (from < to) memmove(l->g + from, l->g + from + 1, (size_t)(to - from) * sizeof g);
    else memmove(l->g + to + 1, l->g + to, (size_t)(from - to) * sizeof g);
    l->g[to] = g;
}
static int rvs_syllable(const rvs_list *l, int i) {
    const rvs_g *g = l->g;
    int n = l->len;
#define K(k) (k < n ? g[k].cat : K_X)
    if (K(i) != K_C && K(i) != K_V) return i + 1;
    i++;
    while (true) {
        if (K(i) == K_N) { i++; continue; }
        if (K(i) == K_H) {
            int j = i + 1;
            if (K(j) == K_J || K(j) == K_Z) j++;
            if (K(j) == K_C) { i = j + 1; continue; }
            i = j;
            break;
        }
        if ((K(i) == K_J || K(i) == K_Z) && K(i + 1) == K_H && K(i + 2) == K_C) { i += 3; continue; }
        break;
    }
    while (K(i) == K_M || K(i) == K_N || ((K(i) == K_J || K(i) == K_Z) && K(i + 1) == K_M)) i++;
    if (K(i) == K_H) i++;
    while (K(i) == K_S || K(i) == K_N) i++;
    return i;
#undef K
}
static void rvs_indic_start(rvs_job *j, const char *tag, int a, int e, uint32_t virama) {
    rvs_g *g = j->l->g;
    int script = g[a].script, base = e, limit = a;
    bool reph = false;
    uint32_t ra = script == SC_SINH ? 0xdbb : 0x930 + 0x80 * (uint32_t)(script - SC_DEVA);
    if (g[a].cat != K_C && g[a].cat != K_V) return;
    if (a + 2 < e && (g[a].c == ra || g[a].c == 0x9f0) && g[a + 1].cat == K_H && (script == SC_SINH || script == SC_TELU ? g[a + 2].cat == K_J : g[a + 2].cat == K_C || g[a + 2].cat == K_V) && rvs_would(j, tag, "rphf", &g[a], &g[a + 1], script == SC_SINH || script == SC_TELU ? &g[a + 2] : NULL)) {
        reph = true; limit = a + 2;
        while (limit < e && (g[limit].cat == K_J || g[limit].cat == K_Z)) limit++;
    }
    rvs_g h = {virama};
    h.g = (uint16_t)rvf_glyph(j->f, virama); h.kind = rvs_kind(j->f, h.g, virama); h.mask = 1;
    bool below = false;
    for (int i = e; i-- > limit;) {
        if (g[i].cat != K_C && g[i].cat != K_V) { if (g[i].cat == K_J && i > a && g[i - 1].cat == K_H) break; continue; }
        g[i].pos = AT_BASE;
        if (g[i].cat == K_C && i > limit) {
            if (rvs_would(j, tag, "blwf", &h, &g[i], NULL) || rvs_would(j, tag, "vatu", &h, &g[i], NULL)) g[i].pos = AT_BELOW;
            else if (rvs_would(j, tag, "pstf", &h, &g[i], NULL) || rvs_would(j, tag, "pref", &h, &g[i], NULL)) g[i].pos = AT_POST;
        }
        base = i;
        if (g[i].pos != AT_BELOW && (g[i].pos != AT_POST || below)) break;
        if (g[i].pos == AT_BELOW) below = true;
        if (i == limit || script == SC_SINH) break;
    }
    if (base == e) { base = a; reph = false; }
    for (int i = a; i < base; i++) g[i].pos = AT_PRE_C;
    g[base].pos = AT_BASE;
    if (reph) g[a].pos = AT_REPH;
    /* Joining signs travel with what they belong to. */
    int last = g[a].pos;
    for (int i = a; i < e; i++) {
        int k = g[i].cat;
        if (k == K_H || k == K_N || k == K_J || k == K_Z) { g[i].pos = (uint8_t)(last == AT_PRE_M ? AT_BASE : last); if (reph && i < limit) g[i].pos = AT_REPH; }
        else if (k != K_S) last = reph && i == a ? AT_PRE_C : g[i].pos;
    }
    for (int i = base + 1, from = base; i < e; i++) {
        if (g[i].cat == K_C) { for (int k = from + 1; k < i; k++) if (g[k].cat != K_M && g[k].cat != K_N) g[k].pos = g[i].pos; from = i; }
        else if (g[i].cat == K_M) from = i;
    }
    for (int i = a + 1; i < e; i++) for (int k = i; k > a && g[k].pos < g[k - 1].pos; k--) { rvs_g t = g[k]; g[k] = g[k - 1]; g[k - 1] = t; }
    bool seen = false;
    for (int i = a; i < e; i++) {
        int p = g[i].pos;
        unsigned m = 1;
        if (p == AT_REPH) m |= M_RPHF;
        if (p == AT_PRE_C) m |= M_HALF | (script == SC_TELU || script == SC_KNDA ? 0 : M_BLWF);
        if (p == AT_BASE && seen) m |= M_BLWF | M_PSTF;
        if (p > AT_BASE) m |= M_BLWF | M_PSTF | M_PREF;
        if (p == AT_BASE) seen = true;
        if (p == AT_PRE_M && i == a) m |= M_INITL;
        g[i].mask = (uint16_t)m;
    }
    /* Half letters: an explicit joiner stops them. */
    for (int i = a; i < e; i++) if (g[i].cat == K_Z) for (int k = i; k >= a && g[k].cat != K_C; k--) if (k > a) g[k - 1].mask &= (uint16_t)~M_HALF;
}
static void rvs_indic_end(rvs_job *j, int a, int e) {
    rvs_list *l = j->l;
    rvs_g *g = l->g;
    int script = g[a].script, base = a;
    while (base < e && g[base].pos < AT_BASE) base++;
    if (base == e || (g[base].pos > AT_BASE && base > a)) base--;
    if (base < a) base = a;
    while (base > a && g[base].cat == K_H && !g[base].changed) base--;
    /* A vowel written first goes right before the letters still joined to the base. */
    if (g[a].pos == AT_PRE_M || (e > a + 1 && g[a].pos == AT_REPH && g[a + 1].pos == AT_PRE_M)) {
        int to = base == a ? base : base - 1;
        if (script != SC_MLYM && script != SC_TAML) {
            while (to > a && g[to].cat != K_M && !(g[to].cat == K_H && !g[to].changed)) to--;
            if (!(g[to].cat == K_H && !g[to].changed)) to = a;
        }
        if (to > a && g[to].pos != AT_PRE_M)
            for (int i = to; i > a; i--) if (g[i - 1].pos == AT_PRE_M) { rvs_move(l, i - 1, to); if (i - 1 < base && base <= to) base--; to--; }
    }
    if (g[a].pos == AT_REPH && g[a].changed && e > a + 1) {
        int to = -1;
        bool late = script == SC_TAML || script == SC_TELU || script == SC_KNDA || script == SC_SINH;
        if (!late) for (int i = a + 1; i < base; i++) if (g[i].cat == K_H && !g[i].changed) { to = i; if (i + 1 < base && (g[i + 1].cat == K_J || g[i + 1].cat == K_Z)) to++; break; }
        if (to < 0 && (script == SC_ORYA || script == SC_MLYM)) { to = base; while (to + 1 < e && g[to + 1].pos <= AT_MAIN) to++; }
        if (to < 0 && script == SC_BENG) { to = base; while (to + 1 < e && g[to + 1].pos != AT_POST && g[to + 1].pos != AT_AFTER_POST && g[to + 1].pos != AT_SIGN) to++; }
        if (to < 0) { to = e - 1; while (to > a && g[to].pos == AT_SIGN) to--; }
        rvs_move(l, a, to);
        if (base <= to) base--;
    }
    /* A few scripts draw a following R before the base. */
    if (script == SC_MLYM || script == SC_TELU || script == SC_KNDA)
        for (int i = base + 1; i < e; i++) if ((g[i].mask & M_PREF) && g[i].changed && g[i].pos == AT_POST && g[i].cat == K_H) {
            int to = base;
            while (to > a && g[to - 1].cat != K_M && g[to - 1].cat != K_H) to--;
            rvs_move(l, i, to);
            break;
        }
}
static void rvs_drop(rvs_list *l, uint32_t a, uint32_t b) {
    int n = 0;
    for (int i = 0; i < l->len; i++) {
        uint32_t c = l->g[i].c;
        /* Keep something to click on when a string is nothing but these. */
        if ((c == a || c == b || (c >= 0xfe00 && c <= 0xfe0f) || c == 0x200b || c == 0x2060 || c == 0xfeff || (c >= 0x200e && c <= 0x200f) || (c >= 0x202a && c <= 0x202e) || (c >= 0x2066 && c <= 0x2069) || c >= 0xe0000) && !l->g[i].changed) continue;
        l->g[n++] = l->g[i];
    }
    l->len = n;
}
static void rvs_indic(rvs_job *j, const char *tag) {
    rvs_list *l = j->l;
    static const struct { const char *tag; uint16_t mask; } step[] = {{"nukt", 1}, {"akhn", 1}, {"rphf", M_RPHF}, {"rkrf", 1}, {"pref", M_PREF}, {"blwf", M_BLWF}, {"abvf", M_BLWF}, {"half", M_HALF}, {"pstf", M_PSTF}, {"vatu", 1}, {"cjct", 1}};
    uint32_t virama = l->g[0].script == SC_SINH ? 0xdca : 0x94d + 0x80 * (uint32_t)(l->g[0].script - SC_DEVA);
    for (int i = 0; i < l->len; i++) rvs_indic_kind(&l->g[i]);
    /* The number of a syllable outlives any change to its glyphs. */
    int id = 1;
    for (int i = 0, e; i < l->len; i = e, id++) { e = rvs_syllable(l, i); for (int k = i; k < e; k++) l->g[k].to = id; rvs_indic_start(j, tag, i, e, virama); }
    j->apart = true;
    for (int i = 0; i < 11; i++) rvs_one(j, tag, step[i].tag, step[i].mask);
    for (int i = 0, e; i < l->len; i = e) { for (e = i + 1; e < l->len && l->g[e].to == l->g[i].to; e++) {} rvs_indic_end(j, i, e); }
    rvs_drop(l, 0x200c, 0x200d);
    static const rvs_want last[] = {{"pres", 1}, {"init", M_INITL}, {"abvs", 1}, {"blws", 1}, {"psts", 1}, {"haln", 1}, {"calt", 1}, {"clig", 1}, {"liga", 1}, {"rclt", 1}};
    rvs_rules(j, tag, last, 6);
    j->apart = false;
    rvs_rules(j, tag, last + 6, 4);
}
/* Khmer and Burmese put some signs before the letter they follow. */
static void rvs_mekong(rvs_job *j, const char *tag, bool burma) {
    rvs_list *l = j->l;
    int id = 1;
    for (int i = 0; i < l->len; id++) {
        int e = i + 1, base = i;
        uint32_t c = l->g[i].c;
        if (burma) {
            bool kinzi = i + 3 < l->len && (c == 0x1004 || c == 0x101b || c == 0x105a) && l->g[i + 1].c == 0x103a && l->g[i + 2].c == 0x1039;
            if (kinzi) { base = i + 3; e = base + 1; }
            while (e < l->len && (rvs_is_mark(l->g[e].c) || (l->g[e - 1].c == 0x1039))) e++;
            if (kinzi) { for (int k = 0; k < 3; k++) rvs_move(l, i, base); base = i; }
            for (int k = base + 1; k < e; k++) if (l->g[k].c == 0x103c) { rvs_move(l, k, base); base++; }
            for (int k = base + 1, to = i; k < e; k++) if (l->g[k].c == 0x1031) { rvs_move(l, k, to++); base++; }
        } else {
            while (e < l->len && (rvs_is_mark(l->g[e].c) || l->g[e - 1].c == 0x17d2)) e++;
            for (int k = i + 1; k + 1 < e; k++) if (l->g[k].c == 0x17d2 && l->g[k + 1].c == 0x179a) { l->g[k].mask |= 2; l->g[k + 1].mask |= 2; rvs_move(l, k, i); rvs_move(l, k + 1, i + 1); break; }
            for (int k = i + 1; k < e; k++) if (l->g[k].c >= 0x17c1 && l->g[k].c <= 0x17c3 && !l->g[k].changed) { rvs_move(l, k, i); break; }
        }
        while (i < e) l->g[i++].to = id;
    }
    j->apart = true;
    if (burma) { rvs_one(j, tag, "rphf", 1); rvs_one(j, tag, "pref", 1); rvs_one(j, tag, "blwf", 1); rvs_one(j, tag, "pstf", 1); }
    else { rvs_one(j, tag, "pref", 2); rvs_one(j, tag, "blwf", 1); rvs_one(j, tag, "abvf", 1); rvs_one(j, tag, "pstf", 1); rvs_one(j, tag, "cfar", 1); }
    rvs_drop(l, 0x200c, 0x200d);
    static const rvs_want last[] = {{"pres", 1}, {"abvs", 1}, {"blws", 1}, {"psts", 1}, {"calt", 1}, {"clig", 1}, {"liga", 1}};
    rvs_rules(j, tag, last, 4);
    j->apart = false;
    rvs_rules(j, tag, last + 4, 3);
}

/* So do many smaller scripts of South and Southeast Asia. */
static void rvs_front(rvs_list *l) {
    static const uint32_t front[] = {0x1a19, 0x1a19, 0x1a55, 0x1a55, 0x1a6e, 0x1a72, 0x1b3e, 0x1b3f, 0x1ba6, 0x1ba6, 0x1c27, 0x1c29, 0x1c34, 0x1c35, 0xa9ba, 0xa9bb, 0xaa2f, 0xaa30, 0xaa34, 0xaa34,
        0x110b1, 0x110b1, 0x1112c, 0x1112c, 0x111b4, 0x111b4, 0x1122d, 0x1122d, 0x112e1, 0x112e1, 0x11347, 0x11348, 0x11436, 0x11436, 0x114b1, 0x114b1, 0x114b9, 0x114b9, 0x115b0, 0x115b0, 0x116ae, 0x116ae, 0x11726, 0x11726, 0x1182d, 0x1182d, 0x11f3e, 0x11f3f};
    static const uint32_t link[] = {0x1a60, 0x1a60, 0x1b44, 0x1b44, 0x1bab, 0x1bab, 0xa9c0, 0xa9c0, 0x110b9, 0x110b9, 0x11133, 0x11133, 0x111c0, 0x111c0, 0x11235, 0x11235, 0x1134d, 0x1134d, 0x11442, 0x11442, 0x114c2, 0x114c2, 0x115bf, 0x115bf, 0x116b6, 0x116b6, 0x11839, 0x11839, 0x11f42, 0x11f42};
    for (int i = 1, from = 0; i < l->len; i++) {
        uint32_t c = l->g[i].c;
        if (RVS_IN(c, front)) rvs_move(l, i, from);
        else if (l->g[i].kind != 3 && !rvs_is_mark(c) && !RVS_IN(l->g[i - 1].c, link)) from = i;
    }
}

/* Old-style spacing pairs, for fonts without the newer table. */
static void rvs_old_kern(const rvf_font *f, rvs_list *l) {
    uint32_t t = f->kern + 4;
    if (rvf_2(f, f->kern) || rvf_2(f, t + 4) >> 8 || !(rvf_2(f, t + 4) & 1)) return;
    for (int i = 0; i + 1 < l->len; i++) {
        uint32_t want = (uint32_t)l->g[i].g << 16 | l->g[i + 1].g, lo = 0, hi = rvf_2(f, t + 6);
        while (lo < hi) {
            uint32_t m = (lo + hi) / 2, v = rvf_4(f, t + 14 + 6 * m);
            if (v < want) lo = m + 1; else if (v > want) hi = m; else { l->g[i].adv += (float)rvf_s2(f, t + 18 + 6 * m); break; }
        }
    }
}
/* Glyphs of one font, script and direction, in reading order. Widths and
 * offsets come out in font units, y up. */
static void rvs_shape(const rvf_font *f, rvs_list *l, const char *tag, bool rtl, bool loose) {
    int script = l->g[0].script;
    bool indic = script >= SC_DEVA && script <= SC_SINH;
    bool joined = script == SC_ARAB || !strcmp(tag, "mong") || !strcmp(tag, "nko ") || !strcmp(tag, "adlm");
    rvs_job j = {f, l, f->gsub, false, rtl};
    if (f->colr || f->cblc) rvs_drop(l, 0xfe0e, 0xfe0f);
    for (int i = 0; i < l->len; i++) {
        rvs_g *g = &l->g[i];
        uint32_t c = g->c;
        if (rtl) {
            static const char pairs[] = "()[]{}<>";
            const char *p = c < 128 && c ? strchr(pairs, (int)c) : NULL;
            if (p) c = (uint8_t)pairs[(p - pairs) ^ 1];
            if (c == 0xab || c == 0xbb) c ^= 0x10;
            if (c == 0x2039 || c == 0x203a) c ^= 3;
        }
        g->g = (uint16_t)rvf_glyph(f, c == 0xa0 || c == 9 ? 32 : c == 0x2011 && !rvf_glyph(f, c) ? '-' : c);
        g->kind = rvs_kind(f, g->g, c);
        g->mask = 1; g->adv = g->x = g->y = 0; g->changed = false; g->tie = 0; g->lig = g->part = g->parts = 0; g->to = -1;
    }
    if (f->gsub) {
        static const rvs_want first[] = {{"ccmp", 1}, {"locl", 1}, {"rvrn", 1}};
        if (joined) rvs_arabic(l);
        if (script == SC_HANG) for (int i = 0; i < l->len; i++) { uint32_t c = l->g[i].c; l->g[i].mask = (uint16_t)(1 | (c >= 0x1100 && c < 0x1160 ? 2 : c >= 0x1160 && c < 0x11a8 ? 4 : c >= 0x11a8 && c < 0x1200 ? 8 : 0)); }
        rvs_rules(&j, tag, first, 3);
        if (indic) rvs_indic(&j, tag);
        else if (script == SC_KHMR || script == SC_MYMR) rvs_mekong(&j, tag, script == SC_MYMR);
        else {
            if (!f->colr && !f->cblc) rvs_drop(l, 0x200c, 0x200d);
            if (script == SC_OTHER && l->g[0].c >= 0x1700) {
                static const rvs_want stack[] = {{"akhn", 1}, {"pref", 1}, {"abvf", 1}, {"blwf", 1}, {"half", 1}, {"pstf", 1}, {"vatu", 1}, {"cjct", 1}};
                rvs_front(l);
                rvs_rules(&j, tag, stack, 8);
            }
            if (joined) {
                static const rvs_want forms[] = {{"isol", M_ISOL}, {"fina", M_FINA}, {"medi", M_MEDI}, {"init", M_INIT}};
                rvs_rules(&j, tag, forms, 4);
                rvs_one(&j, tag, "rlig", 1);
            }
            if (script == SC_HANG) { rvs_one(&j, tag, "ljmo", 2); rvs_one(&j, tag, "vjmo", 4); rvs_one(&j, tag, "tjmo", 8); }
            static const rvs_want rest[] = {{"rlig", 1}, {"calt", 1}, {"rclt", 1}, {"mset", 1}, {"abvs", 1}, {"blws", 1}, {"psts", 1}, {"pres", 1}, {"liga", 1}, {"clig", 1}};
            rvs_rules(&j, tag, rest, loose && script != SC_ARAB ? 8 : 10);
        }
    }
    rvs_drop(l, 0x200c, 0x200d);
    for (int i = 0; i < l->len; i++) {
        l->g[i].adv = rvf_wide(f, l->g[i].g); l->g[i].to = -1;
        if (l->g[i].kind == 3 && !indic && script != SC_KHMR) l->g[i].adv = 0;
    }
    if (f->gpos) {
        static const rvs_want place[] = {{"kern", 1}, {"mark", 1}, {"mkmk", 1}, {"dist", 1}, {"abvm", 1}, {"blwm", 1}, {"curs", 1}, {"cpsp", 0}};
        j.table = f->gpos; j.place = true; j.work = 0;
        rvs_rules(&j, tag, place, 7);
    } else if (f->kern) rvs_old_kern(f, l);
    for (int i = 0; i < l->len; i++) if (l->g[i].tie == 1 && l->g[i].kind == 3 && !indic) l->g[i].adv = 0;
    /* What a mark sits on may itself have moved. */
    for (int pass = 0; pass < 3; pass++) for (int n = 0; n < l->len; n++) {
        int i = pass ? l->len - 1 - n : n;
        rvs_g *g = &l->g[i];
        if (g->tie == 2) { if (pass == (g->to > i)) g->y += l->g[g->to].y; }
        else if (g->tie == 1 && pass == 2) {
            float x = 0, y = 0;
            int k = i;
            for (int hop = 0; hop < 8 && l->g[k].tie == 1; hop++) { x += l->g[k].x; y += l->g[k].y; k = l->g[k].to; }
            x += l->g[k].x; y += l->g[k].y;
            for (int q = k; q <= i; q++) if (rtl ? q > k : q < i) x += rtl ? l->g[q].adv : -l->g[q].adv;
            g->tie = 3; g->x = x; g->y = y;
        }
    }
}

/* ---- right to left ---- */
enum { B_L, B_R, B_AL, B_EN, B_AN, B_ES, B_ET, B_CS, B_NSM, B_WS, B_ON };
static int rvs_bidi_of(uint32_t c) {
    if (c < 0x80) return (c | 32) >= 'a' && (c | 32) <= 'z' ? B_L : c >= '0' && c <= '9' ? B_EN : c == '+' || c == '-' ? B_ES : c == '#' || c == '$' || c == '%' ? B_ET : c == ',' || c == '.' || c == '/' || c == ':' ? B_CS : c <= 32 ? B_WS : B_ON;
    if (c == 0xa0) return B_CS;
    if (c >= 0xa2 && c <= 0xa5) return B_ET;
    if (c == 0xb0 || c == 0xb1 || (c >= 0x20a0 && c <= 0x20cf) || (c >= 0x2030 && c <= 0x2034) || c == 0x66a) return B_ET;
    if (c < 0xc0) return c == 0xaa || c == 0xb5 || c == 0xba ? B_L : c == 0xb2 || c == 0xb3 || c == 0xb9 ? B_EN : B_ON;
    if (c == 0xd7 || c == 0xf7) return B_ON;
    if ((c >= 0x660 && c <= 0x669) || c == 0x66b || c == 0x66c || (c >= 0x600 && c <= 0x605) || c == 0x6dd) return B_AN;
    if (c >= 0x6f0 && c <= 0x6f9) return B_EN;
    if (c == 0x60c) return B_CS;
    if (c == 0x606 || c == 0x607 || c == 0x60e || c == 0x60f || c == 0x6de || c == 0x6e9) return B_ON;
    if (rvs_is_mark(c) && ((c >= 0x300 && c < 0x370) || (c >= 0x590 && c < 0x8ff) || (c >= 0x1ab0 && c < 0x2100) || (c >= 0xfb1e && c <= 0xfe2f)) && c != 0x200c && c != 0x200d) return B_NSM;
    if ((c >= 0x590 && c < 0x600) || (c >= 0x7c0 && c < 0x860) || c == 0x200f || (c >= 0xfb1d && c < 0xfb50) || (c >= 0x10800 && c < 0x11000) || (c >= 0x1e800 && c < 0x1ef00)) return B_R;
    if ((c >= 0x600 && c < 0x7c0) || (c >= 0x860 && c < 0x900) || c == 0x61c || (c >= 0xfb50 && c < 0xfe00) || (c >= 0xfe70 && c < 0xff00)) return B_AL;
    if (c >= 0x2000 && c <= 0x200b) return B_WS;
    if (c == 0x202f) return B_CS;
    if ((c >= 0x2010 && c < 0x2071) || (c >= 0x2100 && c < 0x2c00 && c != 0x2126 && c != 0x212a) || (c >= 0x3000 && c <= 0x3004) || (c >= 0x3008 && c <= 0x3020) || c == 0x200c || c == 0x200d || (c >= 0x1f000 && c < 0x1fb00)) return B_ON;
    return B_L;
}
static bool rvs_needs_bidi(uint32_t c) { return c >= 0x590 && (c < 0x900 || c == 0x200f || (c >= 0xfb1d && c < 0xff00) || (c >= 0x10800 && c < 0x11000) || (c >= 0x1e800 && c < 0x1ef00)); }
/* Which way each character runs. Even levels go right, odd go left. */
static bool rvs_bidi(rvs_g *g, int n) {
    uint8_t *t = (uint8_t *)rvw_mem(NULL, (size_t)n * 2 + 1), *was = t + n;
    bool rtl = false;
    for (int i = 0; i < n; i++) t[i] = was[i] = (uint8_t)rvs_bidi_of(g[i].c);
    for (int i = 0; i < n; i++) if (t[i] <= B_AL) { rtl = t[i] != B_L; break; }
    int base = rtl, prev = base ? B_R : B_L, strong = prev;
    for (int i = 0; i < n; i++) { if (t[i] == B_NSM) t[i] = (uint8_t)prev; prev = t[i]; }
    for (int i = 0; i < n; i++) { if (t[i] <= B_AL) strong = t[i]; else if (t[i] == B_EN && strong == B_AL) t[i] = B_AN; }
    for (int i = 0; i < n; i++) if (t[i] == B_AL) t[i] = B_R;
    for (int i = 1; i + 1 < n; i++) if (t[i - 1] == t[i + 1] && ((t[i] == B_ES && t[i - 1] == B_EN) || (t[i] == B_CS && (t[i - 1] == B_EN || t[i - 1] == B_AN)))) t[i] = t[i - 1];
    for (int i = 0; i < n; i++) if (t[i] == B_ET) {
        int e = i;
        while (e < n && t[e] == B_ET) e++;
        bool num = (i > 0 && t[i - 1] == B_EN) || (e < n && t[e] == B_EN);
        for (; i < e; i++) t[i] = num ? B_EN : B_ON;
        i--;
    }
    strong = base ? B_R : B_L;
    for (int i = 0; i < n; i++) {
        if (t[i] >= B_ES && t[i] <= B_CS) t[i] = B_ON;
        if (t[i] <= B_R) strong = t[i]; else if (t[i] == B_EN && strong == B_L) t[i] = B_L;
    }
    for (int i = 0; i < n; i++) if (t[i] >= B_WS) {
        int e = i, a = i ? (t[i - 1] == B_L ? B_L : B_R) : base, b;
        while (e < n && t[e] >= B_WS) e++;
        b = e < n ? (t[e] == B_L ? B_L : B_R) : base;
        for (; i < e; i++) t[i] = (uint8_t)(a == b ? a : base);
        i--;
    }
    for (int i = 0; i < n; i++) g[i].level = (uint8_t)(base ? (t[i] == B_R ? 1 : 2) : t[i] == B_L ? 0 : t[i] == B_R ? 1 : 2);
    free(t);
    return rtl;
}

/* ---- a laid out string ---- */
enum { G_START = 1, G_BREAK = 2, G_SPACE = 4, G_LINE = 8 };
typedef struct {
    uint16_t g;
    uint8_t font, level, flags;
    float adv, x, y;
#ifndef _WIN32
    int cl; /* the character it came from, for typing.h */
#endif
} rvt_glyph;
typedef struct { int a, b; float w; } rvt_line;
typedef struct rvt_text {
    rvt_glyph *g;
    rvt_line *line;
    int len, lines, line_cap, font, dots;
    float size, asc, desc, high, dots_wide, fitted;
    bool rtl, wraps, under;
} rvt_text;

static bool rvs_wide_char(uint32_t c) { return (c >= 0x2e80 && c < 0xa4d0 && c != 0x3000) || (c >= 0xac00 && c < 0xd7a4) || (c >= 0xf900 && c < 0xfb00) || (c >= 0xff00 && c < 0xffe0) || (c >= 0x1f000 && c < 0x1fb00) || (c >= 0x20000 && c < 0x40000); }
#ifndef _WIN32
static int rvt_locale(void) {
    static int kind = -1;
    if (kind < 0) {
        const char *s = getenv("LC_ALL");
        if (!s || !*s) s = getenv("LC_CTYPE");
        if (!s || !*s) s = getenv("LANG");
        if (!s) s = "";
        kind = !strncmp(s, "ja", 2) ? 1 : !strncmp(s, "ko", 2) ? 2 : !strncmp(s, "zh_TW", 5) || !strncmp(s, "zh_HK", 5) || !strncmp(s, "zh_MO", 5) ? 3 : 0;
    }
    return kind;
}
/* fontconfig picks a font that has the character. `list` only tells emoji from text. */
static int rvt_try(const wchar_t *list, uint32_t c, int weight, bool italic, float size, int han) {
    static const char *const langs[] = {"zh-cn", "ja", "ko", "zh-tw"};
    static struct { char path[256]; int block, index, got, weight; bool leans, italic, ok; uint8_t han, face; } seen[48];
    static int len, at;
    bool face = !wcscmp(list, L"Segoe UI Emoji");
    if (!rvs_wide_char(c)) han = 0;
    for (int turn = 0; turn < 2; turn++) {
        for (int i = 0; i < len; i++) {
            if (seen[i].weight != weight || seen[i].italic != italic || seen[i].han != han || seen[i].face != face) continue;
            /* A font that has one character of a block tends to have the others. */
            if (!seen[i].ok) { if (seen[i].block == (int)c) return -1; continue; }
            if (!turn && seen[i].block >> 8 != (int)c >> 8) continue;
            size_t n;
            const uint8_t *d = rvf_map(seen[i].path, &n);
            int f = d ? rvf_keep(d, n, seen[i].index, weight, seen[i].got, size, italic, seen[i].leans) : -1;
            if (f >= 0 && rvf_glyph(rvf.list[f], c)) return f;
        }
        if (turn) break;
        char path[1024];
        int i = len < 48 ? len++ : at++ % 48;
        memset(&seen[i], 0, sizeof *seen);
        seen[i].block = (int)c; seen[i].weight = weight; seen[i].italic = italic; seen[i].han = (uint8_t)han; seen[i].face = face;
        seen[i].ok = rvc_ask(face ? "emoji" : "sans-serif", c, face ? "und-zsye" : rvs_wide_char(c) ? langs[han] : NULL, weight, italic, false, path, &seen[i].index, &seen[i].got, &seen[i].leans) && strlen(path) < sizeof seen->path;
        if (seen[i].ok) {
            strcpy(seen[i].path, path);
            size_t n;
            const uint8_t *d = rvf_map(path, &n);
            int f = d ? rvf_keep(d, n, seen[i].index, weight, seen[i].got, size, italic, seen[i].leans) : -1;
            if (f >= 0 && rvf_glyph(rvf.list[f], c)) return f;
            seen[i].ok = false;
        }
        return -1;
    }
    return -1;
}
#else
static int rvt_locale(void) {
    static int kind = -1;
    if (kind < 0) {
        wchar_t s[85] = L"";
        GetUserDefaultLocaleName(s, 85);
        kind = !wcsncmp(s, L"ja", 2) ? 1 : !wcsncmp(s, L"ko", 2) ? 2 : !wcsncmp(s, L"zh-TW", 5) || !wcsncmp(s, L"zh-HK", 5) || !wcsncmp(s, L"zh-MO", 5) ? 3 : 0;
    }
    return kind;
}
/* Tries the families in "A|B|C" until one has the character. */
static int rvt_try(const wchar_t *list, uint32_t c, int weight, bool italic, float size, int han) {
    static const wchar_t *local[] = {L"Microsoft YaHei UI", L"Yu Gothic UI", L"Malgun Gothic", L"Microsoft JhengHei UI"};
    while (*list) {
        wchar_t one[64];
        size_t n = wcscspn(list, L"|");
        if (n < 64) {
            memcpy(one, list, n * sizeof *one); one[n] = 0;
            int f = rvf_find(*one == '*' ? local[han] : one, weight, italic, size);
            if (f >= 0 && rvf_glyph(rvf.list[f], c)) return f;
            if (*one == '*' && han) { f = rvf_find(local[0], weight, italic, size); if (f >= 0 && rvf_glyph(rvf.list[f], c)) return f; }
        }
        list += n + (list[n] == '|');
    }
    return -1;
}
#endif
static int rvt_base_font(const wchar_t *family, int weight, bool italic, float size) {
    int f = rvf_find(family, weight, italic, size);
    if (f < 0) f = rvf_find(L"Segoe UI", weight, italic, size);
    if (f < 0) f = rvf_find(L"Arial", weight, italic, size);
    if (f < 0) rev_panic("cannot find a font", 0, 0);
    return f;
}
static bool rvs_may_break(uint32_t a, uint32_t b) {
    static const wchar_t never_first[] = L"!),.:;?]}\u3001\u3002\uff0c\uff0e\uff1a\uff1b\uff1f\uff01\uff09\u300d\u300f\u3011\u3015\u3009\u300b\u2026\u30fc\u3005\u3041\u3043\u3045\u3047\u3049\u3063\u3083\u3085\u3087\u30a1\u30a3\u30a5\u30a7\u30a9\u30c3\u30e3\u30e5\u30e7\u30fb\uff5d\uff3d%\u2019\u201d";
    static const wchar_t never_last[] = L"([{\uff08\u300c\u300e\u3010\u3014\u3008\u300a\uff5b\uff3b\u2018\u201c$";
    if (rvs_is_mark(b)) return false;
    if (a == 0x200b) return true;
    if (b < 0x10000 && b && wcschr(never_first, (wchar_t)b)) return false;
    if (a < 0x10000 && a && wcschr(never_last, (wchar_t)a)) return false;
    if (a == '-' || a == 0x2010 || a == 0x2013 || a == 0x2014 || a == '/') return !(b >= '0' && b <= '9') && b != ' ' && b != '/' && b != '-';
    return rvs_wide_char(a) || rvs_wide_char(b);
}
static void rvt_free(rvt_text *t) { if (t) { free(t->g); free(t->line); free(t); } }

/* Vowels made of two parts, one drawn on each side. */
static int rvs_split(uint32_t c, uint32_t *out) {
    static const uint16_t t[][4] = {{0x9cb, 0x9c7, 0x9be}, {0x9cc, 0x9c7, 0x9d7}, {0xb48, 0xb47, 0xb56}, {0xb4b, 0xb47, 0xb3e}, {0xb4c, 0xb47, 0xb57}, {0xbca, 0xbc6, 0xbbe}, {0xbcb, 0xbc7, 0xbbe}, {0xbcc, 0xbc6, 0xbd7},
        {0xc48, 0xc46, 0xc56}, {0xcc0, 0xcbf, 0xcd5}, {0xcc7, 0xcc6, 0xcd5}, {0xcc8, 0xcc6, 0xcd6}, {0xcca, 0xcc6, 0xcc2}, {0xccb, 0xcc6, 0xcc2, 0xcd5}, {0xd4a, 0xd46, 0xd3e}, {0xd4b, 0xd47, 0xd3e}, {0xd4c, 0xd46, 0xd57},
        {0xdda, 0xdd9, 0xdca}, {0xddc, 0xdd9, 0xdcf}, {0xddd, 0xdd9, 0xdcf, 0xdca}, {0xdde, 0xdd9, 0xddf}, {0xe33, 0xe4d, 0xe32}, {0xeb3, 0xecd, 0xeb2},
        {0x1b3d, 0x1b3c, 0x1b35}, {0x1b40, 0x1b3e, 0x1b35}, {0x1b41, 0x1b3f, 0x1b35}, {0x17be, 0x17c1, 0x17be}, {0x17bf, 0x17c1, 0x17bf}, {0x17c0, 0x17c1, 0x17c0}, {0x17c4, 0x17c1, 0x17c4}, {0x17c5, 0x17c1, 0x17c5}};
    out[0] = c;
    if (c < 0x9cb || c > 0x1b41) return 1;
    for (size_t i = 0; i < sizeof t / sizeof *t; i++) if (t[i][0] == c) { out[0] = t[i][1]; out[1] = t[i][2]; out[2] = t[i][3]; return t[i][3] ? 3 : 2; }
    return 1;
}
static rvt_text *rvt_make(const wchar_t *s, const wchar_t *family, float size, int weight, bool italic, float spacing, float leading, bool under) {
    static rvs_list all, run;
    rvt_text *t = (rvt_text *)rvw_mem(NULL, sizeof *t);
    memset(t, 0, sizeof *t);
    t->size = size; t->under = under;
    t->font = rvt_base_font(family, weight, italic, size);
    all.len = 0;
    bool bidi = false;
    for (int i = 0; s[i]; i++) {
        uint32_t c = s[i], part[3];
        int at = i;
        if (c >= 0xd800 && c < 0xdc00 && s[i + 1] >= 0xdc00 && s[i + 1] < 0xe000) c = 0x10000 + ((c - 0xd800) << 10) + s[++i] - 0xdc00;
        bidi |= rvs_needs_bidi(c);
        if (c >= 0x300 && c < 0x370 && all.len) {
            /* One glyph drawn as a whole beats a letter with an accent put on it. */
            wchar_t one[4] = {0};
#ifdef _WIN32
            wchar_t two[2] = {(wchar_t)all.g[all.len - 1].c, (wchar_t)c};
            if (all.g[all.len - 1].c >= 0x2000 || FoldStringW(MAP_PRECOMPOSED, two, 2, one, 4) != 1) *one = 0;
#else
            *one = (wchar_t)rvo_compose(all.g[all.len - 1].c, c);
#endif
            if (*one && rvf_glyph(rvf.list[t->font], one[0])) { all.g[all.len - 1].c = one[0]; continue; }
        }
        int n = rvs_split(c, part);
        rvs_room(&all, all.len + n);
        for (int k = 0; k < n; k++) {
            rvs_g g = {part[k], at};
            int to = all.len;
            /* The ring of sara am goes under any tone mark. */
            if (!k && (c == 0xe33 || c == 0xeb3)) while (to > 0 && ((all.g[to - 1].c >= 0xe47 && all.g[to - 1].c <= 0xe4e) || (all.g[to - 1].c >= 0xec8 && all.g[to - 1].c <= 0xecd))) to--;
            memmove(all.g + to + 1, all.g + to, (size_t)(all.len - to) * sizeof g);
            all.g[to] = g;
            all.len++;
        }
    }
    /* A font for each character. Marks and spaces stay with what they follow. */
    int script = -1, last = t->font, han = rvt_locale();
    for (int i = 0; i < all.len; i++) {
        uint32_t c = all.g[i].c;
        if (c >= 0x3041 && c <= 0x30ff) han = 1;
        if (c >= 0xac00 && c < 0xd7a4) han = 2;
    }
    for (int i = 0; i < all.len; i++) { int k = rvs_script_of(all.g[i].c); if (k >= 0) { script = k; break; } }
    for (int i = 0; i < all.len; i++) {
        rvs_g *g = &all.g[i];
        uint32_t c = g->c, next = i + 1 < all.len ? all.g[i + 1].c : 0;
        int k = rvs_script_of(c);
        if (k >= 0 && !rvs_is_mark(c)) script = k; else if (k >= 0 && i && all.g[i - 1].script == SC_COMMON) script = k;
        g->script = (uint8_t)(script < 0 ? 255 : script);
        bool face = c > 0x7f && RVS_IN(c, rvs_faces), hidden = c < 32 || (c >= 0x200b && c <= 0x200f) || (c >= 0xfe00 && c <= 0xfe0f) || c >= 0xe0000;
        int f = -1;
        if (next == 0xfe0f) face = true;
        if (next == 0xfe0e) face = false;
        bool joined = i && (all.g[i - 1].c == 0x200d || (c >= 0x1f3fb && c <= 0x1f3ff)) && (rvf.list[last]->colr || rvf.list[last]->cblc);
        if (hidden) f = i ? last : t->font;
        else if (face || joined) f = rvt_try(L"Segoe UI Emoji", c, 400, false, size, han);
        if (f < 0 && ((c == ' ' && !rvf.list[last]->cblc) || rvs_is_mark(c)) && i && rvf_glyph(rvf.list[last], c)) f = last;
        if (f < 0 && rvf_glyph(rvf.list[t->font], c)) f = t->font;
        if (f < 0 && k >= 0) f = rvt_try(rvs_scripts[k].fonts, c, weight, italic, size, han);
        if (f < 0 && rvf_glyph(rvf.list[last], c)) f = last;
        if (f < 0) f = rvt_try(L"Segoe UI|Segoe UI Symbol|Segoe UI Emoji|*|Yu Gothic UI|Malgun Gothic|Segoe UI Historic|Cambria Math|" RVS_MORE, c, weight, italic, size, han);
        g->font = (uint8_t)(f < 0 ? t->font : f);
        last = g->font;
        g->level = 0;
    }
    if (bidi) t->rtl = rvs_bidi(all.g, all.len);
    rvf_font *f = rvf.list[t->font];
    float k = size / f->upem, asc = f->asc * k, desc = f->desc * k, gap = f->gap * k;
    int cap = 0;
    for (int a = 0, e; a < all.len; a = e) {
        uint32_t c = all.g[a].c;
        for (e = a + 1; e < all.len && c != '\n' && all.g[e].c != '\n' && all.g[e].font == all.g[a].font && all.g[e].script == all.g[a].script && all.g[e].level == all.g[a].level; e++) {}
        const rvf_font *q = rvf.list[all.g[a].font];
        bool rtl = all.g[a].level & 1;
        run.len = 0;
        rvs_room(&run, e - a);
        int row = all.g[a].script;
        for (int i = a; i < e; i++) { run.g[run.len] = all.g[i]; run.g[run.len].script = row == 255 ? SC_COMMON : rvs_scripts[row].kind; run.len++; }
        if (c == '\n') run.g[0].adv = run.g[0].x = run.g[0].y = 0;
        else rvs_shape(q, &run, row == 255 ? "latn" : rvs_scripts[row].tag, rtl, spacing != 0);
        if (t->len + run.len > cap) t->g = (rvt_glyph *)rvw_mem(t->g, (size_t)(cap = t->len + run.len + (e < all.len ? all.len - e : 0)) * sizeof *t->g);
        k = size / q->upem;
        if (q != f && c != '\n') { asc = fmaxf(asc, q->asc * k); desc = fmaxf(desc, q->desc * k); gap = fmaxf(gap, q->gap * k); }
        for (int i = 0; i < run.len; i++) {
            rvs_g *g = &run.g[i];
            rvt_glyph o = {g->g, all.g[a].font, all.g[a].level, 0, g->adv * k, g->x * k, g->y * k};
            int from = g->cl;
#ifndef _WIN32
            o.cl = from;
#endif
            uint32_t now = s[from], before = from ? s[from - 1] : 0;
            if (now >= 0xd800 && now < 0xdc00) now = 0x10000 + ((now - 0xd800) << 10) + (s[from + 1] - 0xdc00u);
            if (before >= 0xdc00 && before < 0xe000 && from > 1) before = 0x10000 + ((s[from - 2] - 0xd800u) << 10) + before - 0xdc00;
            bool first = i == 0 || run.g[i - 1].cl != from;
            for (int b = i; first && b--;) if (run.g[b].cl >= from) first = false;
            if (first && !(g->kind == 3 && g->adv == 0) && !(before == 0x200d) && !(before == 0x17d2 || before == 0x1039)) o.flags |= G_START;
            if (now == '\n') { o.flags = G_LINE | G_START; o.adv = 0; o.g = 0; }
            else if (now == ' ' || now == 9 || now == 0x3000 || (now >= 0x2000 && now <= 0x200a && now != 0x2007)) { o.flags |= G_SPACE; if (now == 9) o.adv *= 4; }
            if (from && (o.flags & G_START) && now != '\n') {
                bool gap_before = before == ' ' || before == 9 || before == 0x3000;
                if ((gap_before && !(o.flags & G_SPACE)) || (!(o.flags & G_SPACE) && rvs_may_break(before, now))) o.flags |= G_BREAK;
            }
            if (o.adv != 0 && spacing != 0) o.adv += spacing;
            t->g[t->len++] = o;
        }
    }
    t->asc = asc + gap / 2; t->desc = desc + gap / 2; t->high = asc + desc + gap;
    t->asc = asc;
    if (leading > 0) { float h = leading * size; t->asc = (h - t->high) / 2 + asc; t->high = h; }
    f = rvf.list[t->font];
    t->dots = rvf_glyph(f, 0x2026);
    t->dots_wide = rvf_wide(f, t->dots) * size / f->upem;
    t->fitted = -1;
    return t;
}
/* Breaks the text into lines no wider than `room`. */
static void rvt_fit(rvt_text *t, float room, bool wraps) {
    if (t->fitted == room && t->wraps == wraps) return;
    t->fitted = room; t->wraps = wraps; t->lines = 0;
    int a = 0;
    do {
        float w = 0, solid = 0, good_w = 0;
        int i = a, good = -1;
        bool forced = false;
        for (; i < t->len; i++) {
            rvt_glyph *g = &t->g[i];
            if (g->flags & G_LINE) { forced = true; break; }
            if ((g->flags & G_BREAK) && i > a) { good = i; good_w = solid; }
            if (wraps && !(g->flags & G_SPACE) && w + g->adv > room + .01f && i > a) {
                if (good < 0) { good = i; while (good > a && !(t->g[good].flags & G_START)) good--; if (good == a) { for (good = i; good < t->len && !(t->g[good].flags & G_START); good++) {} } good_w = 0; for (int k = a; k < good; k++) good_w += t->g[k].adv; }
                i = good; solid = good_w;
                break;
            }
            w += g->adv;
            if (!(g->flags & G_SPACE)) solid = w;
        }
        if (t->lines == t->line_cap) t->line = (rvt_line *)rvw_mem(t->line, (size_t)(t->line_cap = t->line_cap * 2 + 1) * sizeof *t->line);
        t->line[t->lines++] = (rvt_line){a, i, solid};
        a = forced ? i + 1 : i;
        if (forced && a == t->len) t->line[t->lines - 1].b = i;
    } while (a < t->len);
}
static float rvt_width(const rvt_text *t) {
    float w = 0;
    for (int i = 0; i < t->lines; i++) {
        float full = 0;
        for (int k = t->line[i].a; k < t->line[i].b; k++) full += t->g[k].adv;
        w = fmaxf(w, i == t->lines - 1 ? full : t->line[i].w);
    }
    return w;
}

/* ---- drawing glyphs ---- */
typedef struct { uint64_t key; int l, t; uint16_t w, h; uint32_t at; } rvt_slot;
static struct { rvt_slot *slot; uint8_t *bits; uint32_t used; int count; uint8_t curve[2][256]; bool ready; } rvt;
enum { SLOTS = 2048, ATLAS = 160 << 10 };
static const rvt_slot *rvt_bitmap(int font, int g, float px, int sub) {
    uint64_t key = (uint64_t)(uint32_t)(px * 64 + .5f) << 32 | (uint64_t)font << 18 | (uint64_t)g << 2 | (uint64_t)sub | 1ull << 63;
    if (!rvt.slot) { rvt.slot = (rvt_slot *)rvw_mem(NULL, SLOTS * sizeof *rvt.slot); memset(rvt.slot, 0, SLOTS * sizeof *rvt.slot); rvt.bits = (uint8_t *)rvw_mem(NULL, ATLAS); }
    uint32_t i = (uint32_t)(key * 0x9e3779b97f4a7c15u >> 53);
    while (rvt.slot[i].key && rvt.slot[i].key != key) i = (i + 1) & (SLOTS - 1);
    if (rvt.slot[i].key) return &rvt.slot[i];
    rvp.seg_len = 0;
    rvf_outline(rvf.list[font], g, (rvp_mat){px, 0, 0, px, sub / 4.f, 0}, true);
    float l = 1e9f, t = 1e9f, r = -1e9f, b = -1e9f;
    for (int k = 0; k < rvp.seg_len; k++) {
        rvp_seg *s = &rvp.seg[k];
        l = fminf(l, fminf(s->x0, s->x1)); r = fmaxf(r, fmaxf(s->x0, s->x1));
        t = fminf(t, fminf(s->y0, s->y1)); b = fmaxf(b, fmaxf(s->y0, s->y1));
    }
    rvt_slot o = {key};
    if (rvp.seg_len) { o.l = (int)floorf(l); o.t = (int)floorf(t); o.w = (uint16_t)fminf(2000, ceilf(r) - o.l + 1); o.h = (uint16_t)fminf(2000, ceilf(b) - o.t + 1); }
    size_t size = (size_t)o.w * o.h;
    if (size > ATLAS / 4) { rvp.seg_len = 0; return NULL; }
    if (rvt.used + size > ATLAS || rvt.count > SLOTS * 3 / 4) {
        memset(rvt.slot, 0, SLOTS * sizeof *rvt.slot);
        rvt.used = 0; rvt.count = 0;
        i = (uint32_t)(key * 0x9e3779b97f4a7c15u >> 53);
    }
    o.at = rvt.used;
    if (size) {
        float *acc = rvp_grid((size_t)(o.w + 2) * o.h);
        for (int k = 0; k < rvp.seg_len; k++) rvp_edge(acc, o.w, o.h, rvp.seg[k].x0 - o.l, rvp.seg[k].y0 - o.t, rvp.seg[k].x1 - o.l, rvp.seg[k].y1 - o.t);
        for (int y = 0; y < o.h; y++) { float sum = 0; for (int x = 0; x < o.w; x++) { sum += acc[(size_t)y * (o.w + 2) + x]; rvt.bits[o.at + y * o.w + x] = rvp_cov(fabsf(sum)); } }
    }
    rvp.seg_len = 0;
    rvt.used += (uint32_t)size; rvt.count++;
    rvt.slot[i] = o;
    return &rvt.slot[i];
}
static void rvt_ink(int font, int g, float size, rvp_mat m, float x, float y, uint32_t color) {
    float px = size * m._22, wx = x * m._11 + y * m._21 + m._31, wy = x * m._12 + y * m._22 + m._32;
    rvp_ink k = {0, color};
    if (rvp_upright(m) && fabsf(m._11 - m._22) < 1e-4f && px < 64) {
        int iy = (int)floorf(wy + .5f), q = (int)floorf(wx * 4 + .5f), ix = q >> 2;
        /* Skip what is clearly out of sight before looking anything up. */
        if (iy + px < rvp.clip.t - 2 || iy - 2 * px > rvp.clip.b + 2 || wx - 2 * px > rvp.clip.r || wx + 4 * px < rvp.clip.l) return;
        const rvt_slot *s = rvt_bitmap(font, g, px, q & 3);
        if (s) {
            uint32_t a = color >> 24, light = ((color >> 16 & 255) * 77 + (color >> 8 & 255) * 151 + (color & 255) * 28) >> 8;
            const uint8_t *curve = rvt.curve[a && light * 2 > a];
            int x0 = ix + s->l;
            for (int r = 0; r < s->h; r++) {
                int yy = iy + s->t + r;
                if (yy < rvp.clip.t || yy >= rvp.clip.b || x0 >= rvp.clip.r || x0 + s->w <= rvp.clip.l) continue;
                const uint8_t *in = rvt.bits + s->at + (size_t)r * s->w;
                uint8_t row[2048];
                for (int i = 0; i < s->w; i++) row[i] = curve[in[i]];
                rvp_run(&k, yy, x0, s->w, row, 0);
            }
            return;
        }
    }
    rvp.seg_len = 0;
    rvf_outline(rvf.list[font], g, (rvp_mat){size * m._11, size * m._12, size * m._21, size * m._22, wx, wy}, false);
    rvp_paths(0, &k);
}
#ifndef _WIN32
static void rvt_picture(const rvf_font *f, int g, float size, rvp_mat m, float x, float y, uint32_t color);
static void rvj_end(void);
#endif
static void rvt_put(int font, int g, float size, rvp_mat m, float x, float y, uint32_t color) {
    const rvf_font *f = rvf.list[font];
#ifndef _WIN32
    if (f->cblc) { rvt_picture(f, g, size, m, x, y, color); return; }
#endif
    uint32_t first;
    int n = f->colr ? rvf_layers(f, g, &first) : 0;
    if (!n) { rvt_ink(font, g, size, m, x, y, color); return; }
    for (int i = 0; i < n; i++, first += 4) {
        unsigned entry = rvf_2(f, first + 2), at = rvf_2(f, f->cpal + 12) + entry;
        uint32_t c = color;
        if (entry != 0xffff) {
            uint32_t q = f->cpal + rvf_4(f, f->cpal + 8) + 4 * at, a = rvf_1(f, q + 3);
            c = 0xff000000 | rvf_1(f, q + 2) << 16 | rvf_1(f, q + 1) << 8 | rvf_1(f, q);
            c = rvp_scale(c, a * (color >> 24) / 255);
        }
        rvt_ink(font, (int)rvf_2(f, first), size, m, x, y, c);
    }
}
/* Which glyphs of a line come first on screen, from left to right. */
static int *rvt_order(const rvt_text *t, int a, int end) {
    static int *order;
    static int cap;
    int count = end - a, low = 255, high = 0, tail = end;
    if (count > cap) order = (int *)rvw_mem(order, (size_t)(cap = count + 32) * sizeof *order);
    while (tail > a && (t->g[tail - 1].flags & G_SPACE)) tail--;
#define LV(i) ((i) >= tail ? t->rtl : t->g[i].level)
    for (int i = 0; i < count; i++) { order[i] = a + i; int v = LV(a + i); low = v < low ? v : low; high = v > high ? v : high; }
    for (int v = high; v > 0 && v >= (low | 1); v--)
        for (int i = 0; i < count; i++) if (LV(order[i]) >= v) {
            int e = i;
            while (e < count && LV(order[e]) >= v) e++;
            for (int p = i, q = e - 1; p < q; p++, q--) { int o = order[p]; order[p] = order[q]; order[q] = o; }
            i = e;
        }
#undef LV
    return order;
}
/* Draws the first `most` lines from (x, y) in a box `room` wide, with dots
 * where text had to be cut. Alignment is 1 start, 2 centre, 3 end. */
static void rvt_draw(rvt_text *t, float x, float y, float room, int align, int most, rvp_mat m, uint32_t color) {
    if (!rvt.ready) {
        /* Thin strokes look weaker light on dark than dark on light. */
        for (int i = 0; i < 256; i++) { float v = i / 255.f; rvt.curve[0][i] = rvp_cov(powf(v, .78f)); rvt.curve[1][i] = rvp_cov(powf(v, .88f)); }
        rvt.ready = true;
    }
    if (!align) align = t->rtl ? 3 : 1;
    int lines = most > 0 && most < t->lines ? most : t->lines;
    for (int n = 0; n < lines; n++) {
        rvt_line l = t->line[n];
        float base = y + n * t->high + t->asc, w = l.w, cut_w = 0;
        bool cut = (n == lines - 1 && lines < t->lines) || w > room + .5f;
        int end = l.b;
        if (cut && t->dots) {
            end = l.a;
            for (int i = l.a; i < l.b; i++) {
                int e = i + 1;
                float a = t->g[i].adv;
                while (e < l.b && !(t->g[e].flags & G_START)) a += t->g[e++].adv;
                if (cut_w + a + t->dots_wide > room) break;
                cut_w += a; end = e; i = e - 1;
            }
            while (end > l.a && (t->g[end - 1].flags & G_SPACE)) cut_w -= t->g[--end].adv;
            w = cut_w + t->dots_wide;
        }
        float left = x + (align == 2 ? (room - w) / 2 : align == 3 ? room - w : 0), at = left;
        if (left < x && !cut) left = at = x;
        int count = end - l.a, tail = end, *order = rvt_order(t, l.a, end);
        while (tail > l.a && (t->g[tail - 1].flags & G_SPACE)) tail--;
        /* Trailing spaces of a right-to-left line end up first. They take no room. */
        if (cut && t->rtl) { rvt_put(t->font, t->dots, t->size, m, at, base, color); at += t->dots_wide; }
        for (int i = 0; i < count; i++) {
            rvt_glyph *g = &t->g[order[i]];
            if (t->rtl && order[i] >= tail) continue;
            if (!(g->flags & (G_SPACE | G_LINE))) rvt_put(g->font, g->g, t->size, m, at + g->x, base - g->y, color);
            at += g->adv;
        }
        if (cut && !t->rtl) rvt_put(t->font, t->dots, t->size, m, at, base, color);
        if (t->under && w > 0) {
            const rvf_font *f = rvf.list[t->font];
            float k = t->size / f->upem, thick = fmaxf(f->under_size * k, 1 / fmaxf(m._22, .1f));
            float ly = base + f->under_at * k;
            if (rvp_upright(m)) { ly = (roundf(ly * m._22 + m._32) - m._32) / m._22; thick = fmaxf(1, roundf(thick * m._22)) / m._22; }
            rvp_ink ink = {0, color};
            rvp_box(m, left, ly, w, thick, 0, 0, 0, &ink);
        }
    }
}
static void rvt_end(void) {
#ifndef _WIN32
    rvj_end();
#endif
    free(rvt.slot); free(rvt.bits); memset(&rvt, 0, sizeof rvt); rvf_end();
}
