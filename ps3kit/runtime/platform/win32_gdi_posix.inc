/* ---------------------------------------------------------------------------
 * GDI on POSIX: text into 32-bit DIB sections, for the live renderer's in-game menu, its trophy popup and the credit
 * line (2026-12-03, the consoles' quick menu). Included once by win32_compat.c. Until then CreateCompatibleDC failed
 * here and every caller took its no-text path: on a console the menu's panel was never made, so it opened invisible
 * while the game's pad was held neutral.
 *
 * What those callers use and nothing more: a memory DC holds one DIB section (32 bits, top-down or bottom-up) and one
 * font; TextOutW draws anti-aliased text in the DC's colour over what the bitmap holds (GDI's transparent background:
 * colour only, the alpha byte left as it is; the callers keep their own alpha). Text is stb_truetype's
 * (libs/font/stb_truetype.h, public domain), whole glyphs at sub-pixel positions, with the fonts' own kerning when
 * they have any. Faces:
 *   - "GoWA Menu Sans" regular / semibold / bold, built in (win32_gdi_fonts.inc: Lato subsets, SIL OFL 1.1,
 *     licenses/Lato-OFL-1.1.txt): every face asked for that is not here (Segoe UI) gets it, at the nearest weight;
 *   - any TrueType file AddFontResourceExW loads (the launcher's Cinzel, PS3_OVERLAY_FONT), asked for by its family
 *     or full name.
 * GetTextFaceW names the face a font got, as GDI does, so a caller sees that an icon font (Segoe MDL2 Assets) is not
 * there. Metrics are GDI's: a negative height is the em in pixels, the ascent and descent are the font's Windows ones
 * (OS/2 usWinAscent / usWinDescent), TextOutW's y is the top of that cell.
 *   GDI_TEXT_GAMMA=<0.5..1.5>  coverage exponent (default 0.8: GDI's text on a dark panel is a little fuller than
 *                              linear coverage)
 * -----------------------------------------------------------------------*/
#include <pthread.h>
#include <math.h>
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "../../libs/font/stb_truetype.h"
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif
#include "win32_gdi_fonts.inc"   /* k_gdi_fonts: the built-in faces (GENERATED, ps3kit/tools/make_gdi_fonts.py) */

#define GDI_TAG_DC    0x31434447u
#define GDI_TAG_FONT  0x544E4647u
#define GDI_TAG_BMP   0x504D4247u
#define GDI_MAX_FACES 16

typedef struct {
    char family[64], full[64];
    int weight, upem, win_asc, win_desc, builtin;
    unsigned char* data;
    stbtt_fontinfo info;
} gdi_face;
static gdi_face s_gdi_faces[GDI_MAX_FACES];
static int s_gdi_nfaces;
static pthread_mutex_t s_gdi_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_once_t s_gdi_once = PTHREAD_ONCE_INIT;
static unsigned char s_gdi_gamma[256];

typedef struct { unsigned tag; const gdi_face* face; float em; char name[64]; } gdi_font;
typedef struct { unsigned tag; int w, h, topdown; unsigned char* bits; } gdi_bmp;
typedef struct { unsigned tag; gdi_font* font; gdi_bmp* bmp; COLORREF color; int bk; } gdi_dc;
static gdi_font s_gdi_stock_font = { GDI_TAG_FONT, NULL, 16.0f, "" };   /* the face: the built-in regular */
static gdi_bmp s_gdi_stock_bmp = { GDI_TAG_BMP, 0, 0, 1, NULL };          /* GDI's 1x1 stock bitmap: nothing to draw on */

static unsigned char* gdi_b64(const char* s, unsigned size)
{
    unsigned char* out = (unsigned char*)malloc(size ? size : 1);
    if (!out) return NULL;
    unsigned acc = 0, n = 0;
    int bits = 0;
    for (; *s && n < size; s++) {
        const char c = *s;
        int v;
        if (c >= 'A' && c <= 'Z') v = c - 'A';
        else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
        else if (c >= '0' && c <= '9') v = c - '0' + 52;
        else if (c == '+') v = 62;
        else if (c == '/') v = 63;
        else continue;
        acc = ((acc << 6) | (unsigned)v) & 0xFFFFFFu;
        bits += 6;
        if (bits >= 8) { bits -= 8; out[n++] = (unsigned char)((acc >> bits) & 0xFFu); }
    }
    if (n != size) { free(out); return NULL; }
    return out;
}

/* A name record (Windows, Unicode BMP, English), as ASCII. */
static void gdi_name(const stbtt_fontinfo* fi, int id, char* out, size_t cap)
{
    int len = 0;
    const char* s = stbtt_GetFontNameString(fi, &len, STBTT_PLATFORM_ID_MICROSOFT, STBTT_MS_EID_UNICODE_BMP,
                                            STBTT_MS_LANG_ENGLISH, id);
    size_t o = 0;
    for (int i = 0; s && i + 1 < len && o + 1 < cap; i += 2) {
        const unsigned c = ((unsigned)(unsigned char)s[i] << 8) | (unsigned char)s[i + 1];
        out[o++] = c < 128u ? (char)c : '?';
    }
    out[o] = 0;
}

/* One face (data stays the face's for the process's life). The caller holds s_gdi_lock or runs alone. */
static int gdi_face_add(unsigned char* data, int builtin)
{
    if (s_gdi_nfaces >= GDI_MAX_FACES || !data) return 0;
    gdi_face* f = &s_gdi_faces[s_gdi_nfaces];
    memset(f, 0, sizeof *f);
    const int off = stbtt_GetFontOffsetForIndex(data, 0);
    if (off < 0 || !stbtt_InitFont(&f->info, data, off)) return 0;
    f->data = data;
    f->builtin = builtin;
    const stbtt_uint32 head = stbtt__find_table(data, (stbtt_uint32)off, "head");
    const stbtt_uint32 os2 = stbtt__find_table(data, (stbtt_uint32)off, "OS/2");
    int asc = 0, desc = 0, gap = 0;
    stbtt_GetFontVMetrics(&f->info, &asc, &desc, &gap);
    f->upem = head ? ttUSHORT(data + head + 18) : 0;
    if (f->upem <= 0) f->upem = 1000;
    f->win_asc = os2 ? ttUSHORT(data + os2 + 74) : asc;
    f->win_desc = os2 ? ttUSHORT(data + os2 + 76) : -desc;
    if (f->win_asc + f->win_desc <= 0) { f->win_asc = asc; f->win_desc = -desc; }
    f->weight = os2 ? ttUSHORT(data + os2 + 4) : 400;
    if (f->weight < 100 || f->weight > 1000) f->weight = 400;
    gdi_name(&f->info, 1, f->family, sizeof f->family);
    gdi_name(&f->info, 4, f->full, sizeof f->full);
    s_gdi_nfaces++;
    return 1;
}

static void gdi_init(void)
{
    for (size_t i = 0; i < sizeof k_gdi_fonts / sizeof k_gdi_fonts[0]; i++) {
        unsigned char* d = gdi_b64(k_gdi_fonts[i].b64, k_gdi_fonts[i].size);
        if (!d || !gdi_face_add(d, 1)) { fprintf(stderr, "[gdi] built-in face %d not usable\n", (int)i); free(d); }
    }
    const char* e = getenv("GDI_TEXT_GAMMA");
    double g = e && e[0] ? atof(e) : 0.8;
    if (g < 0.5 || g > 1.5) g = 0.8;
    for (int i = 0; i < 256; i++) s_gdi_gamma[i] = (unsigned char)(255.0 * pow((double)i / 255.0, g) + 0.5);
}

/* The face for a name and weight: one of that family / full name (nearest weight), else the built-in one.
 * *matched: the name was found. The caller holds s_gdi_lock. */
static const gdi_face* gdi_pick(const char* want, int weight, int* matched)
{
    const gdi_face* best = NULL;
    int bd = 1 << 30;
    *matched = 0;
    for (int pass = 0; pass < 2 && !best; pass++)
        for (int i = 0; i < s_gdi_nfaces; i++) {
            const gdi_face* f = &s_gdi_faces[i];
            if (pass == 0 && !(want[0] && (!strcasecmp(want, f->family) || !strcasecmp(want, f->full)))) continue;
            if (pass == 1 && !f->builtin) continue;
            const int d = abs(f->weight - weight) * 2 + (f->weight < weight ? 1 : 0);   /* ties: the heavier */
            if (d < bd) { bd = d; best = f; }
            if (pass == 0) *matched = 1;
        }
    return best;
}

static const gdi_face* gdi_builtin_regular(void)
{
    for (int i = 0; i < s_gdi_nfaces; i++) if (s_gdi_faces[i].builtin && s_gdi_faces[i].weight == 400) return &s_gdi_faces[i];
    return s_gdi_nfaces ? &s_gdi_faces[0] : NULL;
}

static gdi_dc* gdi_dc_of(HDC h) { gdi_dc* d = (gdi_dc*)h; return d && d->tag == GDI_TAG_DC ? d : NULL; }
static const gdi_font* gdi_font_of(const gdi_dc* d)
{
    const gdi_font* f = d && d->font ? d->font : &s_gdi_stock_font;
    return f;
}
static const gdi_face* gdi_face_of(const gdi_font* f)
{
    pthread_once(&s_gdi_once, gdi_init);
    return f->face ? f->face : gdi_builtin_regular();
}

/* The glyph for codepoint cp: in the font's face, else the built-in regular face (*fc moves there), else '?'. */
static int gdi_glyph(const gdi_face** fc, int cp)
{
    int g = stbtt_FindGlyphIndex(&(*fc)->info, cp);
    if (!g && !(*fc)->builtin) {
        const gdi_face* b = gdi_builtin_regular();
        const int gb = b ? stbtt_FindGlyphIndex(&b->info, cp) : 0;
        if (gb) { *fc = b; return gb; }
    }
    if (!g && cp != '?') g = stbtt_FindGlyphIndex(&(*fc)->info, '?');
    return g;
}

typedef struct { float scale; int asc, desc; } gdi_metrics;
static gdi_metrics gdi_metrics_of(const gdi_font* f)
{
    const gdi_face* fc = gdi_face_of(f);
    gdi_metrics m = { 0.0f, 0, 0 };
    if (!fc) return m;
    m.scale = stbtt_ScaleForMappingEmToPixels(&fc->info, f->em);
    m.asc = (int)ceilf((float)fc->win_asc * m.scale - 0.01f);
    m.desc = (int)ceilf((float)fc->win_desc * m.scale - 0.01f);
    return m;
}

/* The pen's advance over text (pixels, unrounded); draw: also onto the DC's bitmap with its top at (x, y). */
static float gdi_run(const gdi_font* f, const wchar_t* t, int n, gdi_dc* dc, int x, int y)
{
    const gdi_face* base = gdi_face_of(f);
    if (!base || !t || n <= 0) return 0.0f;
    const gdi_metrics m = gdi_metrics_of(f);
    const gdi_bmp* b = dc ? dc->bmp : NULL;
    const int draw = b && b->bits && b->w > 0 && b->h > 0;
    const unsigned cr = dc ? (dc->color & 0xFFu) : 0u, cg = dc ? ((dc->color >> 8) & 0xFFu) : 0u,
                   cb = dc ? ((dc->color >> 16) & 0xFFu) : 0u;
    const int baseline = y + m.asc;
    unsigned char* buf = NULL;
    size_t cap = 0;
    float pen = (float)x;
    int prev = 0;
    const gdi_face* pf = NULL;
    for (int i = 0; i < n; i++) {
        const gdi_face* fc = base;
        const int g = gdi_glyph(&fc, (int)t[i]);
        const float s = fc == base ? m.scale : stbtt_ScaleForMappingEmToPixels(&fc->info, f->em);
        if (prev && pf == fc) pen += s * (float)stbtt_GetGlyphKernAdvance(&fc->info, prev, g);
        int adv = 0, lsb = 0;
        stbtt_GetGlyphHMetrics(&fc->info, g, &adv, &lsb);
        if (draw) {
            const float fx = floorf(pen), sx = pen - fx;
            int x0, y0, x1, y1;
            stbtt_GetGlyphBitmapBoxSubpixel(&fc->info, g, s, s, sx, 0.0f, &x0, &y0, &x1, &y1);
            const int gw = x1 - x0, gh = y1 - y0;
            if (gw > 0 && gh > 0 && gw < 2048 && gh < 2048) {
                if ((size_t)gw * (size_t)gh > cap) {
                    cap = (size_t)gw * (size_t)gh;
                    unsigned char* nb = (unsigned char*)realloc(buf, cap);
                    if (!nb) { free(buf); return pen - (float)x; }
                    buf = nb;
                }
                stbtt_MakeGlyphBitmapSubpixel(&fc->info, buf, gw, gh, gw, s, s, sx, 0.0f, g);
                const int ox = (int)fx + x0, oy = baseline + y0;
                for (int yy = 0; yy < gh; yy++) {
                    const int py = oy + yy;
                    if (py < 0 || py >= b->h) continue;
                    unsigned char* row = b->bits + (size_t)(b->topdown ? py : b->h - 1 - py) * (size_t)b->w * 4u;
                    const unsigned char* src = buf + (size_t)yy * (size_t)gw;
                    for (int xx = 0; xx < gw; xx++) {
                        const int px = ox + xx;
                        if (px < 0 || px >= b->w || !src[xx]) continue;
                        const unsigned a = s_gdi_gamma[src[xx]];
                        unsigned char* p = row + (size_t)px * 4u;
                        p[0] = (unsigned char)((p[0] * (255u - a) + cb * a + 127u) / 255u);
                        p[1] = (unsigned char)((p[1] * (255u - a) + cg * a + 127u) / 255u);
                        p[2] = (unsigned char)((p[2] * (255u - a) + cr * a + 127u) / 255u);
                    }
                }
            }
        }
        pen += s * (float)adv;
        prev = g; pf = fc;
    }
    free(buf);
    return pen - (float)x;
}

HDC CreateCompatibleDC(HDC dc)
{
    (void)dc;
    pthread_once(&s_gdi_once, gdi_init);
    if (!s_gdi_nfaces) return NULL;   /* no face at all: the callers' no-text path, as before */
    gdi_dc* d = (gdi_dc*)calloc(1, sizeof *d);
    if (!d) return NULL;
    d->tag = GDI_TAG_DC; d->font = &s_gdi_stock_font; d->bmp = &s_gdi_stock_bmp; d->bk = 2 /* OPAQUE */;
    return d;
}
BOOL DeleteDC(HDC h)
{
    gdi_dc* d = gdi_dc_of(h);
    if (!d) return FALSE;
    d->tag = 0;
    free(d);
    return TRUE;
}
HFONT CreateFontW(int height, int width, int escapement, int orientation, int weight, DWORD italic,
                  DWORD underline, DWORD strikeout, DWORD charset, DWORD out_precision, DWORD clip_precision,
                  DWORD quality, DWORD pitch_and_family, const wchar_t* face)
{
    (void)width; (void)escapement; (void)orientation; (void)italic; (void)underline; (void)strikeout;
    (void)charset; (void)out_precision; (void)clip_precision; (void)quality; (void)pitch_and_family;
    pthread_once(&s_gdi_once, gdi_init);
    char want[64];
    size_t n = 0;
    for (; face && face[n] && n + 1 < sizeof want; n++) want[n] = face[n] < 128 ? (char)face[n] : '?';
    want[n] = 0;
    int matched = 0;
    pthread_mutex_lock(&s_gdi_lock);
    const gdi_face* fc = gdi_pick(want, weight > 0 ? weight : 400, &matched);
    pthread_mutex_unlock(&s_gdi_lock);
    if (!fc) return NULL;
    gdi_font* f = (gdi_font*)calloc(1, sizeof *f);
    if (!f) return NULL;
    f->tag = GDI_TAG_FONT; f->face = fc;
    snprintf(f->name, sizeof f->name, "%s", matched ? want : fc->family);
    const float cell = (float)(fc->win_asc + fc->win_desc) / (float)fc->upem;
    f->em = height < 0 ? (float)-height : height > 0 ? (float)height / (cell > 0.1f ? cell : 1.0f) : 16.0f;
    return f;
}
HGDIOBJ SelectObject(HDC h, HGDIOBJ object)
{
    gdi_dc* d = gdi_dc_of(h);
    if (!d || !object) return NULL;
    const unsigned tag = *(const unsigned*)object;
    if (tag == GDI_TAG_FONT) { gdi_font* old = d->font; d->font = (gdi_font*)object; return old; }
    if (tag == GDI_TAG_BMP) { gdi_bmp* old = d->bmp; d->bmp = (gdi_bmp*)object; return old; }
    return NULL;
}
BOOL DeleteObject(HGDIOBJ object)
{
    if (!object || object == (HGDIOBJ)&s_gdi_stock_font || object == (HGDIOBJ)&s_gdi_stock_bmp) return TRUE;
    const unsigned tag = *(const unsigned*)object;
    if (tag == GDI_TAG_FONT) { ((gdi_font*)object)->tag = 0; free(object); return TRUE; }
    if (tag == GDI_TAG_BMP) { gdi_bmp* b = (gdi_bmp*)object; free(b->bits); b->tag = 0; free(b); return TRUE; }
    return FALSE;
}
BOOL GetTextExtentPoint32W(HDC h, const wchar_t* text, int count, SIZE* size)
{
    gdi_dc* d = gdi_dc_of(h);
    if (!d || !size) return FALSE;
    const gdi_font* f = gdi_font_of(d);
    const gdi_metrics m = gdi_metrics_of(f);
    size->cx = (LONG)(gdi_run(f, text, count, NULL, 0, 0) + 0.5f);
    size->cy = m.asc + m.desc;
    return TRUE;
}
HBITMAP CreateDIBSection(HDC dc, const BITMAPINFO* info, UINT usage, void** bits, HANDLE section, DWORD offset)
{
    (void)dc; (void)usage; (void)section; (void)offset;
    if (bits) *bits = NULL;
    if (!info || info->bmiHeader.biBitCount != 32 || info->bmiHeader.biCompression != BI_RGB) return NULL;
    const LONG w = info->bmiHeader.biWidth, h = info->bmiHeader.biHeight < 0 ? -info->bmiHeader.biHeight : info->bmiHeader.biHeight;
    if (w <= 0 || h <= 0 || w > 16384 || h > 16384) return NULL;
    gdi_bmp* b = (gdi_bmp*)calloc(1, sizeof *b);
    if (!b) return NULL;
    b->bits = (unsigned char*)calloc((size_t)w * (size_t)h, 4u);
    if (!b->bits) { free(b); return NULL; }
    b->tag = GDI_TAG_BMP; b->w = (int)w; b->h = (int)h; b->topdown = info->bmiHeader.biHeight < 0;
    if (bits) *bits = b->bits;
    return b;
}
int SetBkMode(HDC h, int mode)
{
    gdi_dc* d = gdi_dc_of(h);
    if (!d) return 0;
    const int old = d->bk;
    d->bk = mode;
    return old;
}
COLORREF SetTextColor(HDC h, COLORREF color)
{
    gdi_dc* d = gdi_dc_of(h);
    if (!d) return 0xFFFFFFFFu;   /* CLR_INVALID */
    const COLORREF old = d->color;
    d->color = color;
    return old;
}
BOOL TextOutW(HDC h, int x, int y, const wchar_t* text, int count)
{
    gdi_dc* d = gdi_dc_of(h);
    if (!d || !text || count < 0) return FALSE;
    (void)gdi_run(gdi_font_of(d), text, count, d, x, y);
    return TRUE;
}
BOOL GdiFlush(void) { return TRUE; }
BOOL GetTextMetricsW(HDC h, TEXTMETRICW* tm)
{
    gdi_dc* d = gdi_dc_of(h);
    if (!d || !tm) return FALSE;
    const gdi_font* f = gdi_font_of(d);
    const gdi_face* fc = gdi_face_of(f);
    memset(tm, 0, sizeof *tm);
    if (!fc) return FALSE;
    const gdi_metrics m = gdi_metrics_of(f);
    int adv = 0, lsb = 0;
    tm->tmHeight = m.asc + m.desc;
    tm->tmAscent = m.asc;
    tm->tmDescent = m.desc;
    tm->tmInternalLeading = tm->tmHeight - (LONG)(f->em + 0.5f);
    if (tm->tmInternalLeading < 0) tm->tmInternalLeading = 0;
    stbtt_GetCodepointHMetrics(&fc->info, 'x', &adv, &lsb);
    tm->tmAveCharWidth = (LONG)((float)adv * m.scale + 0.5f);
    stbtt_GetCodepointHMetrics(&fc->info, 'W', &adv, &lsb);
    tm->tmMaxCharWidth = (LONG)((float)adv * m.scale + 0.5f);
    tm->tmWeight = fc->weight;
    tm->tmDigitizedAspectX = tm->tmDigitizedAspectY = 96;
    tm->tmFirstChar = 0x20; tm->tmLastChar = 0xFFFF; tm->tmDefaultChar = '?'; tm->tmBreakChar = ' ';
    tm->tmPitchAndFamily = 0x06;   /* TMPF_VECTOR | TMPF_TRUETYPE */
    return TRUE;
}
int GetTextFaceW(HDC h, int count, wchar_t* face)
{
    gdi_dc* d = gdi_dc_of(h);
    if (!d) return 0;
    const gdi_font* f = gdi_font_of(d);
    const gdi_face* fc = gdi_face_of(f);
    const char* name = f->name[0] ? f->name : fc ? fc->family : "";
    const int len = (int)strlen(name);
    if (!face || count <= 0) return len + 1;
    int i = 0;
    for (; i < len && i + 1 < count; i++) face[i] = (wchar_t)(unsigned char)name[i];
    face[i] = 0;
    return i;
}
DWORD GetGlyphIndicesW(HDC h, const wchar_t* text, int count, WORD* indices, DWORD flags)
{
    gdi_dc* d = gdi_dc_of(h);
    if (!d || !text || count < 0) return GDI_ERROR;
    const gdi_face* fc = gdi_face_of(gdi_font_of(d));
    if (!fc) return GDI_ERROR;
    for (int i = 0; i < count; i++) {
        const int g = stbtt_FindGlyphIndex(&fc->info, (int)text[i]);
        if (indices) indices[i] = (WORD)(g ? g : (flags & GGI_MARK_NONEXISTING_GLYPHS) ? 0xFFFF : 0);
    }
    return (DWORD)count;
}
int AddFontResourceExW(const wchar_t* name, DWORD flags, void* reserved)
{
    (void)flags; (void)reserved;
    pthread_once(&s_gdi_once, gdi_init);
    char p[MAX_PATH], q[MAX_PATH];
    if (!name || !WideCharToMultiByte(CP_UTF8, 0, name, -1, p, (int)sizeof p, NULL, NULL)) return 0;
    file_path(p, q, sizeof q);
    FILE* f = fopen(q, "rb");
    if (!f) return 0;
    unsigned char* data = NULL;
    long size = 0;
    if (fseek(f, 0, SEEK_END) == 0 && (size = ftell(f)) > 0 && size < (32l << 20) && fseek(f, 0, SEEK_SET) == 0 &&
        (data = (unsigned char*)malloc((size_t)size)) && fread(data, 1, (size_t)size, f) != (size_t)size) {
        free(data); data = NULL;
    }
    fclose(f);
    if (!data) return 0;
    pthread_mutex_lock(&s_gdi_lock);
    const int ok = gdi_face_add(data, 0);
    const gdi_face* fc = ok ? &s_gdi_faces[s_gdi_nfaces - 1] : NULL;
    pthread_mutex_unlock(&s_gdi_lock);
    if (!ok) { free(data); return 0; }
    fprintf(stderr, "[gdi] font %s: \"%s\" (%s, weight %d)\n", q, fc->family, fc->full, fc->weight);
    return 1;
}
