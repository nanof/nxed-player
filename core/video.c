/* video.c - ULA, tilemap, Layer 2 y sprites, dibujados por tramos de linea: cada cambio de registro dibuja antes lo que el
   haz ya ha recorrido, asi el copper y los cambios a mitad de pantalla salen donde toca. */
#include "next.h"

static uint32_t fb[NX_W * NX_H];
static uint32_t rgba[512];
static uint16_t spr_line[NX_W];         /* 0xFFFF = transparente; si no, indice de la paleta de sprites */

uint32_t *nx_pixels(void) { return fb; }

#define X3(v) ((uint32_t)((v) << 5 | (v) << 2 | (v) >> 1))
void nx_video_reset(void) {
    int i;
    for (i = 0; i < 512; i++) rgba[i] = 0xFF000000u | X3(i & 7) << 16 | X3(i >> 3 & 7) << 8 | X3(i >> 6 & 7);
    for (i = 0; i < NX_W * NX_H; i++) fb[i] = 0xFF000000u;
}

static void sprites_build(int y) {
    int i, x, over = N.nr[0x15] & 2, zero_top = N.nr[0x15] & 0x40, tr = N.nr[0x4B];
    int cx1, cx2, cy1, cy2;
    /* ancla */
    int an_x = 0, an_y = 0, an_vis = 0, an_pal = 0, an_pat = 0, an_h = 0, an_uni = 0, an_xm = 0, an_ym = 0, an_rot = 0, an_sx = 0, an_sy = 0;
    const uint8_t *c = N.clip[1];
    for (x = 0; x < NX_W; x++) spr_line[x] = 0xFFFF;
    if (!(N.nr[0x15] & 1)) return;
    if (over) {
        if (N.nr[0x15] & 0x20) { cx1 = c[0] * 2; cx2 = c[1] * 2 + 1; cy1 = c[2]; cy2 = c[3]; }
        else { cx1 = 0; cx2 = 319; cy1 = 0; cy2 = 255; }
    } else { cx1 = c[0] + 32; cx2 = c[1] + 32; cy1 = c[2] + 32; cy2 = c[3] + 32; if (cy2 > 223) cy2 = 223; }
    if (cx2 > 319) cx2 = 319;
    if (y < cy1 || y > cy2) return;
    for (i = 0; i < 128; i++) {
        const uint8_t *s = N.spr_attr[i];
        int ext = s[3] & 0x40, a4 = ext ? s[4] : 0, vis = s[3] >> 7;
        int sx_, sy_, pat, pal, h4, xm, ym, rot, sx, sy, row, w, yi, k;
        if (ext && (a4 & 0xC0) == 0x40) {                   /* relativo al ancla */
            int rx = (int8_t)s[0], ry = (int8_t)s[1];
            if (!vis || !an_vis) continue;
            if (an_uni && an_rot) { int q = rx; rx = -ry; ry = q; }
            if (an_uni && an_xm) rx = -rx;
            if (an_uni && an_ym) ry = -ry;
            if (an_uni) { rx *= 1 << an_sx; ry *= 1 << an_sy; }
            sx_ = an_x + rx; sy_ = an_y + ry;
            pal = s[2] >> 4; if (s[2] & 1) pal = (pal + an_pal) & 15;
            h4 = an_h;
            pat = (s[3] & 63) << 1 | (a4 >> 5 & 1);
            if (a4 & 1) pat = (pat + an_pat) & 127;
            xm = s[2] >> 3 & 1; ym = s[2] >> 2 & 1; rot = s[2] >> 1 & 1;
            if (an_uni) {
                if (an_rot) { xm ^= rot; ym ^= rot; }
                xm ^= an_xm; ym ^= an_ym; rot ^= an_rot; sx = an_sx; sy = an_sy;
            } else { sx = a4 >> 3 & 3; sy = a4 >> 1 & 3; }
        } else {
            sx_ = s[0] | (s[2] & 1) << 8; sy_ = s[1] | (ext ? (a4 & 1) << 8 : 0);
            pal = s[2] >> 4; xm = s[2] >> 3 & 1; ym = s[2] >> 2 & 1; rot = s[2] >> 1 & 1;
            h4 = a4 >> 7; pat = (s[3] & 63) << 1 | (h4 ? a4 >> 6 & 1 : 0);
            sx = a4 >> 3 & 3; sy = a4 >> 1 & 3;
            an_x = sx_; an_y = sy_; an_vis = vis; an_pal = pal; an_pat = pat; an_h = h4; an_uni = a4 >> 5 & 1;
            an_xm = xm; an_ym = ym; an_rot = rot; an_sx = sx; an_sy = sy;
            if (!vis) continue;
        }
        row = (y - sy_) & 511;
        if (row >= 16 << sy) continue;
        row >>= sy; yi = ym ? 15 - row : row; w = 16 << sx;
        for (k = 0; k < w; k++) {
            int px = (sx_ + k) & 511, xi, ad, v;
            if (px < cx1 || px > cx2) continue;
            xi = k >> sx; if (xm ^ rot) xi = 15 - xi;
            ad = rot ? xi << 4 | yi : yi << 4 | xi;
            if (h4) {
                v = N.spr_pat[(pat << 7 | ad >> 1) & 16383];
                v = ad & 1 ? v & 15 : v >> 4;
                if (v == (tr & 15)) continue;
                v |= pal << 4;
            } else {
                v = N.spr_pat[(pat >> 1) << 8 | ad];
                if (v == tr) continue;
                v = ((v + (pal << 4)) & 0xF0) | (v & 15);
            }
            if (zero_top && spr_line[px] != 0xFFFF) continue;
            spr_line[px] = (uint16_t)v;
        }
    }
}

/* pixeles xa..xb-1 de la fila `row` del fotograma (0 = la de la interrupcion) */
static void span(int row, int xa, int xb) {
    int vc = (248 + row) % N.lines, y, x;
    uint32_t *out;
    const uint16_t *pu, *pl, *ps, *pt;
    int gtr = N.nr[0x14], fall = N.nr[0x4A], order = N.nr[0x15] >> 2 & 7, tmc = N.nr[0x6B], tm_on = tmc & 0x80, ula_on = !(N.nr[0x68] & 0x80);
    int l2_on = N.l2port & 2, l2mode = N.nr[0x70] >> 4 & 3, ly, uy;
    int tm_ty = 0, tm_row = 0, wide = tmc & 0x40, ctr = N.nr[0x4C] & 15, flash = N.frame >> 4 & 1;
    const uint8_t *scr, *map = 0, *def = 0, *l2base, *cu = N.clip[2], *cl = N.clip[0], *ct = N.clip[3];
    int tm_y_ok = 0, tsx = 0, l2x, l2y, uborder_y, stencil = N.nr[0x68] & 1;
#ifdef NX_TRACE
    if (!(nx_capas & 1)) ula_on = 0;
    if (!(nx_capas & 2)) l2_on = 0;
    if (!(nx_capas & 8)) tm_on = 0;
#endif
    if (vc < 224) y = vc + 32; else if (vc >= N.lines - 32) y = vc - (N.lines - 32); else return;
    if (xa == 0) sprites_build(y);
    if (xa >= xb) return;
    out = fb + y * NX_W;
    pu = N.pal[N.nr[0x43] & 2 ? 4 : 0]; pl = N.pal[N.nr[0x43] & 4 ? 5 : 1]; ps = N.pal[N.nr[0x43] & 8 ? 6 : 2]; pt = N.pal[tmc & 0x10 ? 7 : 3];
    fall = fall << 1 | ((fall & 3) != 0);
    ly = uy = y - 32; uborder_y = uy < 0 || uy > 191;
    scr = N.ram + ((N.p7ffd & 8) ? 14 : 10) * 8192;
    if (!uborder_y) uy = (uy + N.nr[0x27]) % 192;
    if (tm_on) {
        int b = N.nr[0x6E], d = N.nr[0x6F], ty = (y + N.nr[0x31]) & 255;
        map = N.ram + ((b & 0x80) ? 14 : 10) * 8192 + ((b & 0x3F) << 8);
        def = N.ram + ((d & 0x80) ? 14 : 10) * 8192 + ((d & 0x3F) << 8);
        tm_ty = ty & 7; tm_row = (ty >> 3) * (wide ? 80 : 40);
        tm_y_ok = y >= ct[2] && y <= ct[3];
        tsx = N.nr[0x30] | (N.nr[0x2F] & 3) << 8;
    }
    if (N.nr[0x12] * 2 + 10 > NX_PAGES) l2_on = 0;
    l2base = N.ram + (l2_on ? N.nr[0x12] : 0) * 16384u; l2x = N.nr[0x16] | (N.nr[0x71] & 1) << 8; l2y = N.nr[0x17];
    for (x = xa; x < xb; x++) {
        int dx = x - 32, border = uborder_y || dx < 0 || dx > 255;
        int u = -1, tv = -1, tbelow = 0, l = -1, s, uo, col, sv, lprio = 0;
        if (ula_on) {
            if (border) u = pu[16 + N.border];
            else if (dx >= cu[0] && dx <= cu[1] && ly >= cu[2] && ly <= cu[3]) {
                int ux = (dx + N.nr[0x26]) & 255, at, bit;
                at = scr[0x1800 + (uy >> 3) * 32 + (ux >> 3)];
                bit = scr[(uy & 0xC0) << 5 | (uy & 7) << 8 | (uy & 0x38) << 2 | ux >> 3] >> (7 - (ux & 7)) & 1;
                if (N.nr[0x43] & 1) {                   /* ULANext */
                    int m = N.nr[0x42];
                    if (bit) u = pu[at & m];
                    else {
                        int sh = 0, mm = m;
                        while (mm & 1) { mm >>= 1; sh++; }
                        u = mm || m == 255 ? fall : pu[128 + (at >> sh)];
                    }
                } else {
                    if ((at & 0x80) && flash) bit ^= 1;
                    u = pu[(bit ? at & 7 : 16 + (at >> 3 & 7)) | (at & 0x40 ? 8 : 0)];
                }
            }
            if (u >= 0 && (u >> 1 & 255) == gtr) u = -1;
        }
        if (tm_on && tm_y_ok && x >= ct[0] * 2 && x <= ct[1] * 2 + 1) {
            int tx = wide ? (x * 2 + tsx) % 640 : (x + tsx) % 320, cell = tm_row + (tx >> 3), t, at, xi = tx & 7, yi = tm_ty, v;
            if (tmc & 0x20) { t = map[cell]; at = N.nr[0x6C]; } else { t = map[cell * 2]; at = map[cell * 2 + 1]; }
            if (tmc & 2) t |= (at & 1) << 8;
            if (tmc & 8) {                              /* modo texto, 1 bit por pixel */
                v = (def[t * 8 + yi] >> (7 - xi) & 1) | (at & 0xFE); tv = pt[v];
                if ((tv >> 1 & 255) == gtr) tv = -1;
            } else {
                int rt = at >> 1 & 1, q;
                if ((at >> 3 & 1) ^ rt) xi ^= 7;
                if (at & 4) yi ^= 7;
                if (rt) { q = xi; xi = yi; yi = q; }
                v = def[t * 32 + yi * 4 + (xi >> 1)]; v = xi & 1 ? v & 15 : v >> 4;
                if (v != ctr) tv = pt[(at & 0xF0) | v];
            }
            tbelow = !(tmc & 1) && ((tmc & 2) || (at & 1));
        }
        if (l2_on) {
            int v = -1;
            if (l2mode == 0) {
                if (!border && dx >= cl[0] && dx <= cl[1] && ly >= cl[2] && ly <= cl[3])
                    v = l2base[((ly + l2y) % 192) << 8 | ((dx + l2x) & 255)];
            } else if (x >= cl[0] * 2 && x <= cl[1] * 2 + 1 && y >= cl[2] && y <= cl[3]) {
                v = l2base[((x + l2x) % 320) << 8 | ((y + l2y) & 255)];
                if (l2mode == 2) v >>= 4;
            }
            if (v >= 0) {
                v = ((v + ((N.nr[0x70] & 15) << 4)) & 0xF0) | (v & 15);
                l = pl[v]; lprio = l >> 15; l &= 511;
                if ((l >> 1 & 255) == gtr) { l = -1; lprio = 0; }
            }
        }
        sv = spr_line[x]; s = sv == 0xFFFF ? -1 : ps[sv];
#ifdef NX_TRACE
        if (!(nx_capas & 4)) s = -1;
#endif
        if (stencil && tm_on && ula_on) uo = u < 0 || tv < 0 ? -1 : (u & tv);
        else uo = tv >= 0 && (u < 0 || !tbelow) ? tv : u;
        if (order >= 3 && order <= 5 && border && tv < 0 && s >= 0) uo = -1;   /* el borde no tapa los sprites */
        if (lprio) col = l;
        else switch (order) {
        default: nx_warn("mezcla de capas", 0x15, N.nr[0x15]);     /* las dos mezclas de color no las usa ningun port: como SLU */
            /* fallthrough */
        case 0: col = s >= 0 ? s : l >= 0 ? l : uo >= 0 ? uo : fall; break;
        case 1: col = l >= 0 ? l : s >= 0 ? s : uo >= 0 ? uo : fall; break;
        case 2: col = s >= 0 ? s : uo >= 0 ? uo : l >= 0 ? l : fall; break;
        case 3: col = l >= 0 ? l : uo >= 0 ? uo : s >= 0 ? s : fall; break;
        case 4: col = uo >= 0 ? uo : s >= 0 ? s : l >= 0 ? l : fall; break;
        case 5: col = uo >= 0 ? uo : l >= 0 ? l : s >= 0 ? s : fall; break;
        }
        out[x] = rgba[col & 511];
    }
}

void nx_video_to(int32_t t) {
    int ppl = N.line_cyc >> 2, p = (t >> 2) + 32, r = p / ppl, x = p % ppl;
    if (x > NX_W) x = NX_W;
    if (r >= N.lines) { r = N.lines; x = 0; }
#ifdef NX_TRACE
    if (!nx_dibuja) return;             /* sin dibujar: para correr deprisa (t_modo) */
#endif
    while (N.row < r) { if (N.row_x < NX_W) span(N.row, N.row_x, NX_W); N.row++; N.row_x = 0; }
    if (N.row < N.lines && N.row_x < x) { span(N.row, N.row_x, x); N.row_x = x; }
}

void nx_video_frame(void) { N.row = 0; N.row_x = 0; }
