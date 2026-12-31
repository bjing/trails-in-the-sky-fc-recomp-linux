/* A fuller font for the game's text, made on the player's machine from the
 * player's own copy:  fontmod GAME_DIR FONT.ttf OUT_MOD_DIR
 *
 * The game draws text from ED6_DT00's font<size>._da: 4-bit glyphs, each
 * size/2 wide and size high, ASCII first from the space. Those for ASCII are
 * drawn again from the TrueType font, the rest kept, and each file written as
 * a mod's `packed` entry (src/mods/vfs.c): compressed, because the loader
 * takes no file over 6 MB. */
#include <SDL.h>
#include <SDL_ttf.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static void die(const char *what) { fprintf(stderr, "fontmod: %s\n", what); exit(1); }

typedef struct { uint8_t *p; size_t n, cap; } buf;
static void put(buf *b, uint8_t c) {
    if (b->n == b->cap && !(b->p = realloc(b->p, b->cap = b->cap * 2 + 65536))) die("no memory");
    b->p[b->n++] = c;
}

/* ---- Falcom's compression ---------------------------------------------- */
typedef struct { const uint8_t *d; size_t n, i; unsigned flags; int left; } in;
static unsigned byte(in *s) { if (s->i >= s->n) die("short data"); return s->d[s->i++]; }
static unsigned bit(in *s) {
    if (!s->left) { s->flags = byte(s); s->flags |= byte(s) << 8; s->left = 16; }
    unsigned b = s->flags & 1;
    s->flags >>= 1, s->left--;
    return b;
}
static unsigned bits(in *s, int k) { unsigned v = 0; while (k--) v = v << 1 | bit(s); return v; }
static void back(buf *o, size_t dist, size_t count) {
    if (!dist || dist > o->n) die("bad reference");
    while (count--) put(o, o->p[o->n - dist]);
}
static void fill(buf *o, unsigned c, size_t count) { while (count--) put(o, (uint8_t)c); }

static void mode1(in *s, buf *o) {                 /* the bit stream */
    s->i = 2, s->flags = s->d[1], s->left = 8;
    for (;;) {
        if (!bit(s)) { put(o, (uint8_t)byte(s)); continue; }
        size_t dist, count;
        if (!bit(s)) dist = byte(s);
        else {
            dist = bits(s, 5) << 8; dist |= byte(s);
            if (!dist) return;
            if (dist == 1) {
                int far = bit(s);
                count = bits(s, 4);
                if (far) count = count << 8 | byte(s);
                fill(o, byte(s), count + 14);
                continue;
            }
        }
        if (bit(s)) count = 2;
        else if (bit(s)) count = 3;
        else if (bit(s)) count = 4;
        else if (bit(s)) count = 5;
        else if (bit(s)) count = 6 + bits(s, 3);
        else count = 14 + byte(s);
        back(o, dist, count);
    }
}
static void mode2(in *s, buf *o) {                 /* whole bytes */
    size_t dist = 0;
    while (s->i < s->n) {
        unsigned x = byte(s);
        if (x & 0x80) {
            dist = (x & 0x1F) << 8; dist |= byte(s);
            back(o, dist, ((x >> 5) & 3) + 4);
        } else if ((x & 0x60) == 0x60) back(o, dist, x & 0x1F);
        else if (x & 0x40) {
            size_t c = x & 0x0F;
            if (x & 0x10) c = c << 8 | byte(s);
            fill(o, byte(s), c + 4);
        } else {
            size_t c = x & 0x1F;
            if (x & 0x20) c = c << 8 | byte(s);
            while (c--) put(o, (uint8_t)byte(s));
        }
    }
}
static buf unpack(const uint8_t *d, size_t n) {
    buf o = {0};
    size_t p = 0;
    for (;;) {
        if (p + 2 > n) die("short data");
        size_t len = d[p] | d[p + 1] << 8;
        if (len < 2 || p + len >= n) die("bad chunk");
        in s = { d + p + 2, len - 2, 0, 0, 0 };
        if (s.n >= 2 && !s.d[0]) mode1(&s, &o); else mode2(&s, &o);
        p += len;
        if (!d[p++]) return o;
    }
}

static void literals(buf *c, const uint8_t *d, size_t k) {
    if (!k) return;
    if (k < 32) put(c, (uint8_t)k); else put(c, (uint8_t)(0x20 | k >> 8)), put(c, (uint8_t)k);
    while (k--) put(c, *d++);
}
/* mode 2: runs and back references, in chunks */
static buf pack(const uint8_t *data, size_t total) {
    enum { BLOCK = 0x4000 };
    static int seen[1 << 16];
    buf out = {0}, c = {0};
    for (size_t start = 0; start < total; start += BLOCK) {
        const uint8_t *d = data + start;
        size_t n = total - start < BLOCK ? total - start : BLOCK, i = 0, lit = 0;
        c.n = 0;
        memset(seen, 0xFF, sizeof seen);
        while (i < n) {
            size_t run = 1, m = 0;
            int j = -1;
            while (i + run < n && run < 4099 && d[i + run] == d[i]) run++;
            if (i + 4 <= n) {
                uint32_t key;
                memcpy(&key, d + i, 4);
                uint32_t h = (key * 2654435761u) >> 16;
                j = seen[h], seen[h] = (int)i;
                if (j >= 0 && i - (size_t)j < 8192)
                    while (i + m < n && d[j + m] == d[i + m]) m++;
            }
            if (run >= 4 && run >= m) {
                size_t k = run - 4;
                literals(&c, d + lit, i - lit);
                if (k < 16) put(&c, (uint8_t)(0x40 | k)); else put(&c, (uint8_t)(0x50 | k >> 8)), put(&c, (uint8_t)k);
                put(&c, d[i]);
                i += run, lit = i;
            } else if (m >= 4) {
                size_t off = i - (size_t)j, first = m < 7 ? m : 7, left = m - first;
                literals(&c, d + lit, i - lit);
                put(&c, (uint8_t)(0x80 | (first - 4) << 5 | off >> 8)), put(&c, (uint8_t)off);
                while (left) { size_t k = left < 31 ? left : 31; put(&c, (uint8_t)(0x60 | k)); left -= k; }
                i += m, lit = i;
            } else i++;
        }
        literals(&c, d + lit, n - lit);
        put(&out, (uint8_t)(c.n + 2)), put(&out, (uint8_t)((c.n + 2) >> 8));
        for (size_t k = 0; k < c.n; k++) put(&out, c.p[k]);
        put(&out, start + BLOCK < total);
    }
    free(c.p);
    return out;
}

/* ---- drawing ------------------------------------------------------------ */
enum { S = 4 };                                    /* drawn large, then shrunk */

static unsigned alpha(SDL_Surface *s, int x, int y) {
    if (x < 0 || y < 0 || x >= s->w || y >= s->h) return 0;
    Uint8 r, g, b, a;
    SDL_GetRGBA(*(Uint32 *)((Uint8 *)s->pixels + y * s->pitch + x * 4), s->format, &r, &g, &b, &a);
    return a;
}
/* The columns a glyph inks: [left, right). */
static void extent(const uint8_t *g, int w, int h, int *left, int *right) {
    int row = (w + 1) / 2;
    *left = w, *right = 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint8_t v = g[y * row + x / 2];
            if ((x & 1 ? v & 15 : v >> 4) > 5) { if (x < *left) *left = x; if (x >= *right) *right = x + 1; }
        }
}
/* A character drawn, and the columns it inks: [left, right). */
static SDL_Surface *draw(TTF_Font *f, int code, int *left, int *right) {
    SDL_Color white = { 255, 255, 255, 255 };
    SDL_Surface *s = TTF_RenderGlyph_Blended(f, (Uint16)code, white);
    if (!s) die(TTF_GetError());
    *left = s->w, *right = 0;
    for (int y = 0; y < s->h; y++)
        for (int x = 0; x < s->w; x++)
            if (alpha(s, x, y)) { if (x < *left) *left = x; if (x >= *right) *right = x + 1; }
    return s;
}
/* The width a glyph gets where the game's was `was` wide. */
static double fitted(double natural, int was) {
    double wide = natural * 1.15;
    return wide < was * 1.1 ? was * 1.1 : wide > was * 1.3 ? was * 1.3 : wide;
}
static TTF_Font *open_at(const char *ttf, int size) {
    TTF_Font *f = TTF_OpenFont(ttf, size);
    if (!f) die(TTF_GetError());
    TTF_SetFontHinting(f, TTF_HINTING_NONE);
    return f;
}
/* A face at the size that makes its H so many pixels high. */
static TTF_Font *open_capped(const char *ttf, int cap) {
    int minx, maxx, miny, maxy, advance;
    TTF_Font *f = open_at(ttf, 1000);
    if (TTF_GlyphMetrics(f, 'H', &minx, &maxx, &miny, &maxy, &advance) || maxy <= 0) die("no H in the typeface");
    TTF_CloseFont(f);
    return open_at(ttf, (1000 * cap + maxy / 2) / maxy);
}
static void redraw(uint8_t *font, size_t len, int size, const char *ttf) {
    int w = size / 2, h = size, row = (w + 1) / 2;     /* bytes: odd widths are padded */
    size_t cell = (size_t)row * h;
    if (w < 4 || len < 95 * cell) die("not a font as expected");
    /* capitals as tall, and on the same line, as the game's own H */
    int top = h, bottom = 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint8_t v = font[('H' - 32) * cell + y * row + x / 2];
            if ((x & 1 ? v & 15 : v >> 4) > 5) { if (y < top) top = y; bottom = y + 1; }
        }
    if (bottom <= top) die("no H in the font");
    int minx, maxx, miny, maxy, advance;
    TTF_Font *f = open_capped(ttf, (bottom - top) * S);
    double theirs = 0, ours = 0;
    for (const char *c = "abcdefghijklmnopqrstuvwxyz"; *c; c++) {
        int ol, orr;
        extent(font + (*c - 32) * cell, w, h, &ol, &orr);
        if (TTF_GlyphMetrics(f, (Uint16)*c, &minx, &maxx, &miny, &maxy, &advance)) die(TTF_GetError());
        theirs += orr > ol ? orr - ol : 0, ours += maxx - minx;
    }
    double squeeze = ours > 0 ? theirs * S / ours : 1;
    int ascent = TTF_FontAscent(f);
    /* The upright stroke of an n as it will come out: every letter's is to
     * match it. Measured in the pixels drawn, with the scale n gets. */
    int ol, orr, left, right, stem = 0;
    SDL_Surface *n = draw(f, 'n', &left, &right);
    extent(font + ('n' - 32) * cell, w, h, &ol, &orr);
    if (right <= left || orr <= ol) die("no n in the font");
    double n_scale = fitted((right - left) * squeeze / S, orr - ol) / (right - left);
    int x = left, y = ascent - (bottom - top) * S / 4;  /* low on it: the first upright */
    while (x < right && alpha(n, x, y) <= 127) x++;
    while (x < right && alpha(n, x, y) > 127) x++, stem++;
    SDL_FreeSurface(n);
    if (!stem) die("no stroke in the typeface's n");
    for (int code = 33; code < 127; code++) {
        SDL_Surface *s = draw(f, code, &left, &right);
        /* The game spaces each character for its own glyph's width: the new
         * one goes where that one was, a little wider (the game leaves room) but
         * close to it, so that the gaps stay even. */
        uint8_t *out = font + (code - 32) * cell;
        extent(out, w, h, &ol, &orr);
        if (right > left && orr > ol) {
            int ink = right - left, was = orr - ol;
            double natural = ink * squeeze / S;
            int gw = (int)(fitted(natural, was) + 0.5);
            gw = gw < 1 ? 1 : gw > w ? w : gw;
            /* A letter squeezed more than the rest would have thinner strokes
             * (i, l, t): thicken it first, by as much as brings them back to
             * the same width once squeezed. */
            double want = stem * n_scale;
            int bold = 0;
            if (gw > want && gw < ink * n_scale)
                bold = (int)((want * ink - (double)stem * gw) / (gw - want) + 0.5);
            if (bold < 0) bold = 0;
            ink += bold;
            int put_at = (ol + orr - gw) / 2;
            put_at = put_at < 0 ? 0 : put_at > w - gw ? w - gw : put_at;
            memset(out, 0, cell);
            for (int y = 0; y < h; y++)
                for (int x = 0; x < gw; x++) {
                    int x0 = left + x * ink / gw, x1 = left + (x + 1) * ink / gw;
                    int y0 = y * S - bottom * S + ascent;
                    if (x1 <= x0) x1 = x0 + 1;
                    unsigned sum = 0;
                    for (int sy = y0; sy < y0 + S; sy++)
                        for (int sx = x0; sx < x1; sx++) {
                            unsigned a = 0;                /* thickened: the most of its neighbours */
                            for (int k = 0; k <= bold; k++) {
                                unsigned b = alpha(s, sx - k, sy);
                                if (b > a) a = b;
                            }
                            sum += a;
                        }
                    unsigned v = (sum / (unsigned)((x1 - x0) * S) + 8) / 17;
                    int at = x + put_at;
                    out[y * row + at / 2] |= (uint8_t)(at & 1 ? v : v << 4);
                }
        }
        SDL_FreeSurface(s);
    }
    TTF_CloseFont(f);
}

/* ---- the archive -------------------------------------------------------- */
static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

int main(int argc, char **argv) {
    if (argc != 4) die("usage: fontmod GAME_DIR FONT.ttf OUT_MOD_DIR");
    char path[4096];
    snprintf(path, sizeof path, "%s/ED6_DT00.dir", argv[1]);
    FILE *dir = fopen(path, "rb");
    snprintf(path, sizeof path, "%s/ED6_DT00.dat", argv[1]);
    FILE *dat = fopen(path, "rb");
    if (!dir || !dat) die("cannot open the game's ED6_DT00");
    if (TTF_Init()) die(TTF_GetError());
    mkdir(argv[3], 0755);
    snprintf(path, sizeof path, "%s/packed", argv[3]);
    mkdir(path, 0755);
    snprintf(path, sizeof path, "%s/packed/ED6_DT00", argv[3]);
    mkdir(path, 0755);
    uint8_t head[16], e[36];
    if (fread(head, 1, 16, dir) != 16) die("short ED6_DT00.dir");
    int made = 0;
    for (uint32_t i = 0, count = le32(head + 8); i < count && fread(e, 1, 36, dir) == 36; i++) {
        char name[13];
        int k = 0, size = 0;
        for (int c = 0; c < 12; c++) if (e[c] != ' ' && e[c]) name[k++] = (char)SDL_tolower(e[c]);
        name[k] = 0;
        uint32_t csize = le32(e + 16), off = le32(e + 32);
        if (strncmp(name, "font", 4) || !strstr(name, "._da") || !csize || csize > 64u << 20) continue;
        size = atoi(name + 4);
        if (size < 8 || size > 512) continue;
        uint8_t *raw = malloc(csize);
        if (!raw || fseek(dat, (long)off, SEEK_SET) || fread(raw, 1, csize, dat) != csize) die("cannot read a font");
        buf font = unpack(raw, csize);
        redraw(font.p, font.n, size, argv[2]);
        buf z = pack(font.p, font.n);
        buf check = unpack(z.p, z.n);
        if (check.n != font.n || memcmp(check.p, font.p, font.n) || z.n >= 6u << 20) die("packing went wrong");
        snprintf(path, sizeof path, "%s/packed/ED6_DT00/%s", argv[3], name);
        FILE *out = fopen(path, "wb");
        if (!out || fwrite(z.p, 1, z.n, out) != z.n || fclose(out)) die("cannot write the mod");
        free(raw), free(font.p), free(z.p), free(check.p);
        made++;
    }
    if (!made) die("no fonts found");
    printf("fontmod: %d sizes made\n", made);
    return 0;
}
