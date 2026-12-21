/* next.c - memoria, puertos, NextRegs, copper, DMA, interrupciones y cargador .nex. */
#include "next.h"

Next N;
uint8_t nx_rom[16384];
#ifdef NX_TRACE
uint8_t nx_rom_exec[16384], nx_rom_read[16384];
void (*nx_on_instr)(void);
void (*nx_on_int)(uint16_t pc);
void (*nx_on_pal)(int pal, int idx);
int nx_wr_l2;
uint8_t nx_layers = 15;
uint8_t nx_hooks, nx_mode = 3, nx_draw = 1, nx_sound = 1;
uint16_t nx_pc0;
NxLoop nx_loop;
#endif

#if defined(__wasm__)
void *memset(void *d, int v, __SIZE_TYPE__ n) { uint8_t *p = d; while (n--) *p++ = (uint8_t)v; return d; }
void *memcpy(void *d, const void *s, __SIZE_TYPE__ n) { uint8_t *p = d; const uint8_t *q = s; while (n--) *p++ = *q++; return d; }
#endif
static void zero(void *d, uint32_t n) { uint8_t *p = (uint8_t *)d; while (n--) *p++ = 0; }

/* --- memoria --- */
/* Ventana de Layer 2 (puerto $123B): posicion en la RAM, o -1 si esa direccion no cae en ella */
static int32_t l2_window(uint16_t a) {
    int seg = N.l2port >> 6, b = (N.l2port & 8 ? N.nr[0x13] : N.nr[0x12]) + N.l2off;
    if (a >= 0xC000 || (seg != 3 && a >= 0x4000)) return -1;
    b += seg == 3 ? a >> 14 : seg;
    return b * 2 + 1 < NX_PAGES ? b << 14 | (a & 16383) : -1;
}
uint8_t nx_rd(uint16_t a) {
    int pg = N.mmu[a >> 13];
#ifdef NX_TRACE
    if (nx_hooks & NX_HOOK_READ) nx_on_access(3, a, 0);
#endif
    if (N.l2port & 4) { int32_t o = l2_window(a); if (o >= 0) return N.ram[o]; }
    if (pg < NX_PAGES) return N.ram[(uint32_t)pg << 13 | (a & 8191)];
    if (pg == 0xFF && a < 0x4000) {
#ifdef NX_TRACE
        if (N.cpu.pc >= 0x4000 || N.mmu[N.cpu.pc >> 13] != 0xFF) nx_rom_read[a] = 1;             /* solo lo que lee el juego */
#endif
        return nx_rom[a];
    }
    return 0xFF;
}
void nx_wr(uint16_t a, uint8_t v) {
    int pg = N.mmu[a >> 13];
#ifdef NX_TRACE
    if (nx_hooks & NX_HOOK_WRITE) { nx_wr_l2 = (N.l2port & 1) && l2_window(a) >= 0; nx_on_access(2, a, v); }
#endif
    if (N.l2port & 1) { int32_t o = l2_window(a); if (o >= 0) { N.ram[o] = v; return; } }
    if (pg < NX_PAGES) N.ram[(uint32_t)pg << 13 | (a & 8191)] = v;
}
static void page128(void) {
    int b = (N.p7ffd & 7) | (N.pdffd & 15) << 3;
    N.mmu[0] = N.mmu[1] = 0xFF;
    N.mmu[6] = (uint8_t)(b * 2); N.mmu[7] = (uint8_t)(b * 2 + 1);
}

/* --- paletas: 0 ULA, 1 Layer 2, 2 sprites, 3 tilemap; +4 la segunda de cada una --- */
static int pal_sel(void) { return N.nr[0x43] >> 4 & 7; }
static void pal_set(uint16_t v) {
    nx_video_to(N.t);
    N.pal[pal_sel()][N.nr[0x40]] = v;
#ifdef NX_TRACE
    if (nx_on_pal) nx_on_pal(pal_sel(), N.nr[0x40]);
#endif
    if (!(N.nr[0x43] & 0x80)) N.nr[0x40]++;
}

static void spr_wr(int i, int b, uint8_t v) { nx_video_to(N.t); N.spr_attr[i & 127][b] = v; }
static void cop_put(uint8_t v) { N.cop[N.cop_wr & 2047] = v; N.cop_wr = (N.cop_wr + 1) & 2047; }

/* --- NextRegs --- */
#ifdef NX_TRACE
/* Registros que el nucleo entiende: la misma lista que tratan nx_nextreg, nr_read, video.c, audio.c y timing(). Al anadir uno alli, tambien aqui. */
static int nr_known(uint8_t r) {
    static const uint8_t k[] = {0x03, 0x07, 0x08, 0x09, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x22, 0x26, 0x27, 0x2F, 0x30, 0x31,
        0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x40, 0x41, 0x42, 0x43, 0x44, 0x4A, 0x4B, 0x4C, 0x50, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57, 0x60, 0x61, 0x62, 0x63,
        0x68, 0x69, 0x6B, 0x6C, 0x6E, 0x6F, 0x70, 0x71, 0x75, 0x76, 0x77, 0x78, 0x79, 0x82, 0xC0};
    unsigned i;
    for (i = 0; i < sizeof k; i++) if (k[i] == r) return 1;
    return 0;
}
static void nr_check(uint8_t r, uint8_t v) {
    if (!nr_known(r)) nx_warn("escribe NextReg", r, v);
    if (r == 0x08 && (v & 0x80) && (N.p7ffd & 0x20)) nx_warn("desbloqueo de $7FFD", r, v);
    if (r == 0x15 && (v & 0x80)) nx_warn("LoRes", r, v);
    if (r == 0x22 && (v & 6)) nx_warn("interrupcion de linea", r, v);
    if (r == 0x68 && (v & 8)) nx_warn("ULA+", r, v);
    if (r == 0x68 && (v & 4)) nx_warn("scroll de medio pixel", r, v);
    if (r == 0x69 && (v & 0x3F)) nx_warn("modo Timex", r, v);
    if (r == 0x82 && (v | 1) != 0xFF) nx_warn("apaga puertos internos", r, v);   /* solo el bit 0 (el puerto $FF) se emula */
    if (r >= 0x50 && r <= 0x57 && v >= NX_PAGES && v != 0xFF) nx_warn("pagina fuera de la RAM", r, v);
}
#endif
void nx_nextreg(uint8_t r, uint8_t v) {
    int k;
#ifdef NX_TRACE
    nr_check(r, v);
#endif
    switch (r) {
    case 0x00: case 0x01: case 0x0E: case 0x1E: case 0x1F: return;
    case 0x03: if (v & 0x80) N.nr[3] = (v & 0x70) | (N.nr[3] & 0x8F); return;
    case 0x07: N.nr[7] = v & 3; N.mult = 8 >> (v & 3); N.wait28 = (v & 3) == 3; return;
    case 0x08: case 0x09: nx_audio_to(N.t); break;
    case 0x1C: for (k = 0; k < 4; k++) if (v >> k & 1) N.clipi[k] = 0; return;
    case 0x18: case 0x19: case 0x1A: case 0x1B:
        nx_video_to(N.t);
        k = r - 0x18; N.clip[k][N.clipi[k]] = v; N.clipi[k] = (N.clipi[k] + 1) & 3; return;
    case 0x12: case 0x13: case 0x14: case 0x15: case 0x16: case 0x17: case 0x26: case 0x27: case 0x2F: case 0x30: case 0x31:
    case 0x42: case 0x4A: case 0x4B: case 0x4C: case 0x68: case 0x6B: case 0x6C: case 0x6E: case 0x6F: case 0x70: case 0x71:
        nx_video_to(N.t); break;
    case 0x34: N.spr_nr = v & 127; break;
    case 0x35: case 0x36: case 0x37: case 0x38: case 0x39: spr_wr(N.spr_nr, r - 0x35, v); return;
    case 0x75: case 0x76: case 0x77: case 0x78: case 0x79: spr_wr(N.spr_nr, r - 0x75, v); N.spr_nr = (N.spr_nr + 1) & 127; return;
    case 0x40: N.pal44 = 0; break;
    case 0x43: nx_video_to(N.t); N.pal44 = 0; break;
    case 0x41: N.pal44 = 0; pal_set((uint16_t)(v << 1 | ((v & 3) != 0))); return;
    case 0x44:
        if (!N.pal44) { N.pal44 = 1; N.pal44_first = v; }
        else { N.pal44 = 0; pal_set((uint16_t)(N.pal44_first << 1 | (v & 1) | ((pal_sel() & 3) == 1 && (v & 0x80) ? 0x8000 : 0))); }
        return;
    case 0x50: case 0x51: case 0x52: case 0x53: case 0x54: case 0x55: case 0x56: case 0x57: N.mmu[r - 0x50] = v; return;
    case 0x60: case 0x63: cop_put(v); return;
    case 0x61: N.cop_wr = (N.cop_wr & 0x700) | v; return;
    case 0x62:
        N.cop_wr = (N.cop_wr & 0xFF) | (v & 7) << 8; k = v >> 6;
        if (k != N.cop_mode) { if (k & 1) N.cop_pc = 0; N.cop_mode = (uint8_t)k; N.cop_t = N.t; }
        return;
    case 0xC0: N.int_nmi = 0; break;     /* reescribirlo despierta el controlador que deja el menu NMI */
    case 0x69:
        nx_video_to(N.t);
        N.l2port = (N.l2port & ~2) | (v >> 6 & 2);
        N.p7ffd = (N.p7ffd & ~8) | (v >> 3 & 8);
        return;
    }
    N.nr[r] = v;
}
static int raster(void) {               /* linea del haz: 0 = primera de la pantalla */
    return (248 + ((N.t >> 2) + 12) / (N.line_cyc >> 2)) % N.lines;
}
static uint8_t nr_read(uint8_t r) {
#ifdef NX_TRACE
    if (r > 1 && r != 0x1E && r != 0x1F && !nr_known(r)) nx_warn("lee NextReg", r, N.nr[r]);
#endif
    switch (r) {
    case 0x00: return 10;
    case 0x01: return 0x32;
    case 0x07: return (uint8_t)(N.nr[7] << 4 | N.nr[7]);
    case 0x18: case 0x19: case 0x1A: case 0x1B: return N.clip[r - 0x18][N.clipi[r - 0x18]];
    case 0x1C: return (uint8_t)(N.clipi[3] << 6 | N.clipi[2] << 4 | N.clipi[1] << 2 | N.clipi[0]);
    case 0x1E: return (uint8_t)(raster() >> 8);
    case 0x1F: return (uint8_t)raster();
    case 0x41: return (uint8_t)(N.pal[pal_sel()][N.nr[0x40]] >> 1);
    case 0x44: return (uint8_t)((N.pal[pal_sel()][N.nr[0x40]] & 1) | (N.pal[pal_sel()][N.nr[0x40]] >> 8 & 0x80));
    case 0x50: case 0x51: case 0x52: case 0x53: case 0x54: case 0x55: case 0x56: case 0x57: return N.mmu[r - 0x50];
    case 0x61: return (uint8_t)N.cop_wr;
    case 0x62: return (uint8_t)(N.cop_mode << 6 | N.cop_wr >> 8);
    case 0x69: return (uint8_t)((N.l2port & 2) << 6 | (N.p7ffd & 8) << 3);
    }
    return N.nr[r];
}

/* Copper: ejecuta lo que le toca hasta el ciclo t. Un WAIT salta directamente al momento en que se cumple. */
#define NUNCA 0x7FFFFFFF
static void copper_to(int32_t t) {
    int ppl = N.line_cyc >> 2;
    while (N.cop_mode && N.cop_t <= t) {
        uint8_t a = N.cop[N.cop_pc * 2], b = N.cop[N.cop_pc * 2 + 1];
        if (a & 0x80) {
            int line = (a & 1) << 8 | b, h = (a >> 1 & 63) * 8, p = N.cop_t >> 2, cur = (248 + p / ppl) % N.lines;
            if (cur != line || p % ppl < h) {
                int32_t want = ((line - 248 + N.lines) % N.lines) * N.line_cyc + h * 4;
                if (line >= N.lines || h >= ppl) { N.cop_t = NUNCA; return; }
                N.cop_t = want < N.cop_t ? want + N.frame_cyc : want;       /* ya paso: en el fotograma siguiente */
                continue;
            }
            N.cop_t += 1;
        } else {
            if (a) {
                int32_t now = N.t;
                N.t = N.cop_t; nx_nextreg(a, b); N.t = now;
            }
            N.cop_t += 2;
        }
        N.cop_pc = (N.cop_pc + 1) & 1023;
    }
}

/* --- zxnDMA: solo transferencias continuas, que es lo que usan los ports --- */
static void dma_run(void) {
    int ab = N.dma_dir, n = N.dma_len;
    uint16_t s = ab ? N.dma_ra : N.dma_rb, d = ab ? N.dma_rb : N.dma_ra;
    int ms = ab ? N.dma_ma : N.dma_mb, md = ab ? N.dma_mb : N.dma_ma;       /* bit 0 = E/S; resto: 0 baja, 1 sube, 2 fija */
    int cs = ab ? N.dma_ca : N.dma_cb, cd = ab ? N.dma_cb : N.dma_ca;
    static const int8_t inc[4] = {-1, 1, 0, 0};
    while (n-- > 0) {
        uint8_t v = ms & 1 ? nx_in(s) : nx_rd(s);
        N.t += cs * N.mult + N.wait28;
        if (md & 1) nx_out(d, v); else nx_wr(d, v);
        N.t += cd * N.mult;
        s = (uint16_t)(s + inc[ms >> 1]); d = (uint16_t)(d + inc[md >> 1]);
    }
    if (ab) { N.dma_ra = s; N.dma_rb = d; } else { N.dma_rb = s; N.dma_ra = d; }
}
/* bytes que siguen a cada registro */
enum { D_NADA, D_ALO, D_AHI, D_NLO, D_NHI, D_BLO, D_BHI, D_TA, D_TB, D_PRE, D_INT };
static void dma_follow(int cond, int k) { if (cond) N.dma_follow[N.dma_nf++] = (uint8_t)k; }
static void dma_wr(uint8_t v) {
    static const uint8_t cyc[4] = {4, 3, 2, 4};
    if (N.dma_if < N.dma_nf) {
        switch (N.dma_follow[N.dma_if++]) {
        case D_ALO: N.dma_a = (N.dma_a & 0xFF00) | v; break;
        case D_AHI: N.dma_a = (uint16_t)((N.dma_a & 0xFF) | v << 8); break;
        case D_NLO: N.dma_len = (N.dma_len & 0xFF00) | v; break;
        case D_NHI: N.dma_len = (uint16_t)((N.dma_len & 0xFF) | v << 8); break;
        case D_BLO: N.dma_b = (N.dma_b & 0xFF00) | v; break;
        case D_BHI: N.dma_b = (uint16_t)((N.dma_b & 0xFF) | v << 8); break;
        case D_TA: N.dma_ca = cyc[v & 3]; break;
        case D_TB: N.dma_cb = cyc[v & 3]; dma_follow(v & 0x20, D_PRE); break;
        case D_PRE: if (v) nx_warn("DMA con preescala", 0x6B, v); break;
        case D_INT: dma_follow(v & 8, D_NADA); dma_follow(v & 16, D_NADA); break;
        }
        return;
    }
    N.dma_nf = N.dma_if = 0;
    if (!(v & 0x80)) {
        if (v & 3) { N.dma_dir = v >> 2 & 1; dma_follow(v & 8, D_ALO); dma_follow(v & 16, D_AHI); dma_follow(v & 32, D_NLO); dma_follow(v & 64, D_NHI); }
        else {
            uint8_t m = (uint8_t)((v >> 3 & 1) | (v >> 4 & 3) << 1);
            if (v & 4) { N.dma_ma = m; dma_follow(v & 64, D_TA); } else { N.dma_mb = m; dma_follow(v & 64, D_TB); }
        }
        return;
    }
    switch (v & 3) {
    case 0: dma_follow(v & 8, D_NADA); dma_follow(v & 16, D_NADA); if (v & 0x40) dma_run(); break;
    case 1:
        if ((v & 0x60) != 0x20) nx_warn("DMA no continua", 0x6B, v);
        dma_follow(v & 4, D_BLO); dma_follow(v & 8, D_BHI); dma_follow(v & 16, D_INT); break;
    case 3:
        if (v == 0xC3) N.dma_ca = N.dma_cb = 3;
        else if (v == 0xCF) { N.dma_ra = N.dma_a; N.dma_rb = N.dma_b; }
        else if (v == 0x87) dma_run();
        else if (v == 0xBB) dma_follow(1, D_NADA);
        else if (v != 0x83) nx_warn("orden de DMA", 0x6B, v);
        break;
    }
}

/* --- puertos --- */
uint8_t nx_in(uint16_t p) {
#ifdef NX_TRACE
    if (nx_hooks & NX_HOOK_PORT) nx_on_access(4, p, 0);
#endif
    if (!(p & 1)) {
        uint8_t v = 0x1F, i;
        for (i = 0; i < 8; i++) if (!(p >> (8 + i) & 1)) v &= ~N.keys[i];
        return v | 0xA0 | (N.fe & 0x10 ? 0x40 : 0);
    }
    switch (p) {
    case 0x243B: return N.nrsel;
    case 0x253B: return nr_read(N.nrsel);
    case 0x123B: return N.l2port;
    case 0x303B: nx_warn("lee choques de sprites", p, 0); return 0;
    }
    if ((p & 0xC002) == 0xC000) return N.ay[N.aysel].reg[N.ay[N.aysel].sel & 15];
    switch (p & 0xFF) {
    case 0x1F: case 0x37: return N.joy;
    case 0x6B: case 0x0B: return 0;
    }
    nx_warn("lee puerto", p & 0xFF, 0);
    return 0xFF;
}
void nx_out(uint16_t p, uint8_t v) {
#ifdef NX_TRACE
    if (nx_hooks & NX_HOOK_PORT) nx_on_access(5, p, v);
#endif
    if (!(p & 1)) {
        if ((v & 7) != N.border) { nx_video_to(N.t); N.border = v & 7; }
        N.fe = v;
        nx_beeper((v & 0x10 ? 512 : 0) + (v & 8 ? 128 : 0));
        return;
    }
    switch (p) {
    case 0x243B: N.nrsel = v; return;
    case 0x253B: nx_nextreg(N.nrsel, v); return;
    case 0x123B:
        if (v & 0x10) { N.l2off = v & 7; return; }
        if ((v ^ N.l2port) & 2) nx_video_to(N.t);
        N.l2port = v; return;
    case 0x303B: N.spr_idx = v & 127; N.spr_byte = 0; N.spr_pidx = (uint16_t)((v & 63) << 8 | (v & 0x80)); return;
    }
    switch (p & 0xFF) {
    case 0x57:
        spr_wr(N.spr_idx, N.spr_byte, v);
        if (N.spr_byte == 4 || (N.spr_byte == 3 && !(v & 0x40))) { N.spr_byte = 0; N.spr_idx = (N.spr_idx + 1) & 127; } else N.spr_byte++;
        return;
    case 0x5B: nx_video_to(N.t); N.spr_pat[N.spr_pidx] = v; N.spr_pidx = (N.spr_pidx + 1) & 16383; return;
    case 0x6B: case 0x0B: dma_wr(v); return;
    case 0xFF: if ((N.nr[0x82] & 1) && (v & 0x3F)) nx_warn("modo Timex", 0xFF, v); return;     /* NR $82 bit 0: el puerto, encendido */
    }
    if (p & 2) { nx_warn("escribe puerto", p & 0xFF, 0); return; }
    if (p == 0xDFFD) { if (!(N.p7ffd & 0x20)) { N.pdffd = v; page128(); } }
    else if ((p & 0xC000) == 0xC000) {
        if ((N.nr[8] & 2) && (v & 0x9C) == 0x9C) { nx_audio_to(N.t); N.aysel = (uint8_t)((3 - (v & 3)) % 3); N.aypan[N.aysel] = v >> 5 & 3; }
        else N.ay[N.aysel].sel = v & 31;
    } else if ((p & 0xC000) == 0x8000) { nx_audio_to(N.t); if (N.ay[N.aysel].sel < 16) nx_ay_write(v); }
    else if (N.p7ffd & 0x20) return;                    /* paginacion de 128K bloqueada */
    else if (p & 0x4000) { if ((v ^ N.p7ffd) & 8) nx_video_to(N.t); N.p7ffd = v; page128(); }
    else if ((p & 0xF000) == 0x1000) {
        if (v & 1) nx_warn("paginacion especial de +3", p, v);
        N.p1ffd = v; page128();
    } else nx_warn("escribe puerto", p, 0);
}

/* --- arranque --- */
void nx_set_rom(const uint8_t *rom) { int i; for (i = 0; i < 16384; i++) nx_rom[i] = rom[i]; }

static void timing(void) {
    int m = N.nr[3] >> 4 & 7;
    if (m == 2 || m == 3) { N.line_cyc = 456 * 4; N.lines = 311; } else { N.line_cyc = 448 * 4; N.lines = 312; }
    N.frame_cyc = N.line_cyc * N.lines;
}

void nx_reset(void) {
    static const uint8_t ula[16] = {0x00, 0x02, 0xA0, 0xA2, 0x14, 0x16, 0xB4, 0xB6, 0x00, 0x03, 0xE0, 0xE7, 0x1C, 0x1F, 0xFC, 0xFF};
    static const uint8_t mmu[8] = {0xFF, 0xFF, 10, 11, 4, 5, 0, 1};
    int i, p;
    zero(&N, sizeof N);
#ifdef NX_TRACE
    zero(&nx_loop, sizeof nx_loop);
#endif
    for (i = 0; i < 8; i++) N.mmu[i] = mmu[i];
    for (p = 0; p < 8; p++) for (i = 0; i < 256; i++) {
        int c = (p & 3) == 0 ? ula[i & 15] : i;
        N.pal[p][i] = (uint16_t)(c << 1 | ((c & 3) != 0));
    }
    for (p = 0; p < 4; p++) { N.clip[p][1] = p == 3 ? 159 : 255; N.clip[p][3] = p == 3 ? 255 : 191; }
    N.nr[0x03] = 0x33; N.nr[0x08] = 0x5A; N.nr[0x12] = 8; N.nr[0x13] = 11; N.nr[0x14] = 0xE3; N.nr[0x42] = 7;
    N.nr[0x4B] = 0xE3; N.nr[0x4C] = 15; N.nr[0x6E] = 0x2C; N.nr[0x6F] = 0x0C; N.nr[0x82] = 0xFF;
    N.border = 7; N.dma_ca = N.dma_cb = 3;
    N.cpu.im = 1; N.cpu.iy = 0x5C3A; N.cpu.i = 0x3F;
    nx_nextreg(7, 3);                   /* asi lo deja el cargador de NextZXOS; el arranque del port lo pone a 3,5 MHz */
    timing(); nx_video_reset(); nx_audio_reset();
}

int nx_load(const uint8_t *d, uint32_t len) {
    static const uint8_t first[8] = {5, 2, 0, 1, 3, 4, 6, 7};
    uint32_t o = 512, j; int i, b;
    if (len < 512 || d[0] != 'N' || d[1] != 'e' || d[2] != 'x' || d[3] != 't') return 1;
    if (d[10]) return 3;                /* con pantalla de carga: los ports no la llevan */
    nx_reset();
    for (i = 0; i < 112; i++) {
        b = i < 8 ? first[i] : i;
        if (!d[18 + b]) continue;
        if (o + 16384 > len) return 2;
        for (j = 0; j < 16384; j++) N.ram[(uint32_t)b * 16384 + j] = d[o + j];
        o += 16384;
    }
    N.mmu[6] = (uint8_t)(d[139] * 2); N.mmu[7] = (uint8_t)(d[139] * 2 + 1);
    N.border = d[11] & 7;
    N.cpu.sp = (uint16_t)(d[12] | d[13] << 8); N.cpu.pc = (uint16_t)(d[14] | d[15] << 8);
    return 0;
}

void nx_key(int row, int bit, int down) { if (down) N.keys[row & 7] |= 1 << bit; else N.keys[row & 7] &= ~(1 << bit); }
void nx_keys_clear(void) { int i; for (i = 0; i < 8; i++) N.keys[i] = 0; }
void nx_joy(int b) { N.joy = (uint8_t)b; }
uint8_t *nx_state(void) { return (uint8_t *)&N; }
uint32_t nx_state_size(void) { return sizeof N; }
double nx_fps(void) { return 28e6 / N.frame_cyc; }

/* With NX_TRACE the frame can stop after any instruction (nx_frame_until) and go on later: what the loop carries from one stretch
   to the next goes in nx_loop instead of local variables. It is the same code: B(x) is the local variable without NX_TRACE. */
#ifdef NX_TRACE
#define B(x) nx_loop.x
void nx_frame(void) { uint8_t g = nx_hooks; nx_hooks = 0; nx_frame_until(); nx_hooks = g; }
int nx_frame_until(void) {
    if (!nx_loop.inside) {
    nx_loop.line = 1152; nx_loop.done = nx_loop.cop_done = 0; nx_loop.inside = 1;
    nx_draw = nx_mode & 1; nx_sound = nx_mode >> 1 & 1;
#else
#define B(x) x
void nx_frame(void) {
    int32_t line = 1152, cop0;          /* 1152: la linea ya ha recorrido sus 320 pixeles visibles */
    int done = 0, cop_done = 0;
#endif
    timing();
    B(cop0) = (N.lines - 248) * N.line_cyc;
    nx_video_frame(); nx_audio_frame();
    N.frame++;
    N.im2_pend = !N.int_nmi || (N.int_nmi != 255 && N.frame % N.int_nmi == 0);
#ifdef NX_TRACE
    }
#endif
    while (N.t < N.frame_cyc) {
        int32_t stop = B(line) < N.frame_cyc ? B(line) : N.frame_cyc;
        while (N.t < stop) {
            if (N.cpu.halted && !N.cop_mode && N.t > 32 * 8) {      /* atajo: CPU parada hasta la linea siguiente */
                int32_t n = (stop - N.t + 4 * N.mult - 1) / (4 * N.mult);
                N.t += n * 4 * N.mult; N.cpu.r = (uint8_t)(N.cpu.r + n);
                break;
            }
#ifdef NX_TRACE
            nx_pc0 = N.cpu.pc;
#endif
            nx_step();
            if (N.cop_mode) {
                if (N.cop_mode == 3 && !B(cop_done) && N.t >= B(cop0)) { B(cop_done) = 1; N.cop_pc = 0; N.cop_t = B(cop0); }
                copper_to(N.t);
            }
            if (N.nr[0xC0] & 1) {       /* IM 2 de la Next: la peticion espera al EI */
                if (N.im2_pend && nx_interrupt((uint8_t)((N.nr[0xC0] & 0xE0) | 11 << 1))) N.im2_pend = 0;
            } else if (!B(done)) {      /* pulso de 32 estados T: si la CPU esta en DI, se pierde */
                if (N.t >= 32 * N.mult) B(done) = 1;
                else if (nx_interrupt(0xFF)) B(done) = 1;
            }
#ifdef NX_TRACE
            if (nx_hooks) { int m = nx_check_stop(); if (m) return m; }
#endif
        }
        while (B(line) <= N.t) B(line) += N.line_cyc;
        nx_video_to(N.t);
    }
    nx_video_to(N.frame_cyc + 4096);
    nx_audio_to(N.frame_cyc);
    N.t -= N.frame_cyc; N.au_t -= N.frame_cyc; N.au_beep_t -= N.frame_cyc;
    if (N.cop_t != NUNCA) N.cop_t -= N.frame_cyc;
#ifdef NX_TRACE
    nx_loop.inside = 0;
    return 0;
#endif
}
#undef B
