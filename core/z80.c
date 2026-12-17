/* z80.c - Z80 con las instrucciones de mas de la Next (Z80N). El tiempo se suma en cada acceso, en ciclos de 28 MHz. */
#include "next.h"
#define R N.cpu
#define SF 0x80
#define ZF 0x40
#define YF 0x20
#define HF 0x10
#define XF 0x08
#define PF 0x04
#define NF 0x02
#define CF 0x01
#define XY (YF | XF)
#define T(n) (N.t += (n) * N.mult)
#define HL ((uint16_t)(R.h << 8 | R.l))
#define DE ((uint16_t)(R.d << 8 | R.e))
#define BC ((uint16_t)(R.b << 8 | R.c))
#define SETP(hi, lo, v) do { uint16_t v_ = (uint16_t)(v); R.hi = v_ >> 8; R.lo = (uint8_t)v_; } while (0)
#define SETHL(v) SETP(h, l, v)
#define SETDE(v) SETP(d, e, v)
#define SETBC(v) SETP(b, c, v)

static uint8_t rd(uint16_t a) { T(3); if (N.wait28) N.t++; return nx_rd(a); }
static void wr(uint16_t a, uint8_t v) { T(3); nx_wr(a, v); }
static uint8_t imm(void) { return rd(R.pc++); }
static uint16_t imm16(void) { uint8_t l = imm(); return (uint16_t)(imm() << 8 | l); }
static uint16_t rd16(uint16_t a) { uint8_t l = rd(a); return (uint16_t)(rd((uint16_t)(a + 1)) << 8 | l); }
static void wr16(uint16_t a, uint16_t v) { wr(a, (uint8_t)v); wr((uint16_t)(a + 1), v >> 8); }
static void push(uint16_t v) { wr(--R.sp, v >> 8); wr(--R.sp, (uint8_t)v); }
static uint16_t pop(void) { uint8_t l = rd(R.sp++); return (uint16_t)(rd(R.sp++) << 8 | l); }
static uint8_t in_(uint16_t p) { T(4); return nx_in(p); }
static void out_(uint16_t p, uint8_t v) { T(4); nx_out(p, v); }
static uint8_t fetch(void) {
#ifdef NX_TRACE
    if (R.pc < 0x4000 && N.mmu[R.pc >> 13] == 0xFF) nx_rom_exec[R.pc] = 1;
#endif
    T(4); if (N.wait28) N.t++;
    R.r++;
    return nx_rd(R.pc++);
}
static uint8_t par(uint8_t v) { v ^= v >> 4; v ^= v >> 2; v ^= v >> 1; return v & 1 ? 0 : PF; }
static uint8_t sz(uint8_t v) { return (v & (SF | XY)) | (v ? 0 : ZF); }
static uint8_t szp(uint8_t v) { return sz(v) | par(v); }

static void alu(int op, uint8_t v) {
    int a = R.a, r, c;
    switch (op) {
    case 0: case 1:
        c = op & R.f & CF; r = a + v + c;
        R.f = sz((uint8_t)r) | (r >> 8 & CF) | ((a ^ v ^ r) & HF) | (((a ^ ~v) & (a ^ r) & 0x80) >> 5);
        R.a = (uint8_t)r; break;
    case 2: case 3: case 7:
        c = op == 3 ? R.f & CF : 0; r = a - v - c;
        R.f = sz((uint8_t)r) | (r >> 8 & CF) | ((a ^ v ^ r) & HF) | (((a ^ v) & (a ^ r) & 0x80) >> 5) | NF;
        if (op == 7) R.f = (R.f & ~XY) | (v & XY); else R.a = (uint8_t)r;
        break;
    case 4: R.a &= v; R.f = szp(R.a) | HF; break;
    case 5: R.a ^= v; R.f = szp(R.a); break;
    case 6: R.a |= v; R.f = szp(R.a); break;
    }
}
static uint8_t inc8(uint8_t v) { v++; R.f = (R.f & CF) | sz(v) | ((v & 15) == 0 ? HF : 0) | (v == 0x80 ? PF : 0); return v; }
static uint8_t dec8(uint8_t v) { v--; R.f = (R.f & CF) | sz(v) | ((v & 15) == 15 ? HF : 0) | (v == 0x7F ? PF : 0) | NF; return v; }
static uint16_t add16(uint16_t a, uint16_t b) {
    uint32_t r = (uint32_t)a + b; T(7);
    R.f = (R.f & (SF | ZF | PF)) | (r >> 8 & XY) | (r >> 16 & CF) | ((a ^ b ^ r) >> 8 & HF);
    return (uint16_t)r;
}
static uint8_t rot(int op, uint8_t v) {
    uint8_t c = op & 1 ? v & 1 : v >> 7, r = op & 1 ? v >> 1 : (uint8_t)(v << 1);
    switch (op) {
    case 0: r |= c; break;
    case 1: r |= c << 7; break;
    case 2: r |= R.f & CF; break;
    case 3: r |= (R.f & CF) << 7; break;
    case 5: r |= v & 0x80; break;
    case 6: r |= 1; break;
    }
    R.f = szp(r) | c;
    return r;
}
static int cond(int c) {
    static const uint8_t m[4] = {ZF, CF, PF, SF};
    return ((R.f & m[c >> 1]) != 0) == (c & 1);
}
/* x: 0 = HL, 1 = IX, 2 = IY */
static uint16_t ghl(int x) { return x == 0 ? HL : x == 1 ? R.ix : R.iy; }
static void shl(int x, uint16_t v) { if (x == 0) SETHL(v); else if (x == 1) R.ix = v; else R.iy = v; }
static uint8_t g8(int r, int x) {
    switch (r) {
    case 0: return R.b; case 1: return R.c; case 2: return R.d; case 3: return R.e;
    case 4: return ghl(x) >> 8; case 5: return (uint8_t)ghl(x); default: return R.a;
    }
}
static void s8(int r, uint8_t v, int x) {
    switch (r) {
    case 0: R.b = v; break; case 1: R.c = v; break; case 2: R.d = v; break; case 3: R.e = v; break;
    case 4: shl(x, (uint16_t)((ghl(x) & 0xFF) | v << 8)); break;
    case 5: shl(x, (uint16_t)((ghl(x) & 0xFF00) | v)); break;
    default: R.a = v;
    }
}
static uint16_t ea(int x, int extra) {
    int8_t d;
    if (!x) return HL;
    d = (int8_t)imm(); T(extra); return (uint16_t)(ghl(x) + d);
}
static uint16_t g16(int p, int x) { return p == 0 ? BC : p == 1 ? DE : p == 2 ? ghl(x) : R.sp; }
static void s16(int p, uint16_t v, int x) { if (p == 0) SETBC(v); else if (p == 1) SETDE(v); else if (p == 2) shl(x, v); else R.sp = v; }
static void jr(int take) { int8_t d = (int8_t)imm(); if (take) { T(5); R.pc = (uint16_t)(R.pc + d); } }

static void cb(int x) {
    uint8_t op, v; uint16_t a = 0; int z, y, mem;
    if (x) { a = ea(x, 0); op = imm(); T(2); } else op = fetch();
    z = op & 7; y = op >> 3 & 7; mem = x || z == 6;
    if (mem) { if (!x) a = HL; v = rd(a); T(1); } else v = g8(z, 0);
    switch (op >> 6) {
    case 0: v = rot(y, v); break;
    case 1: {
        uint8_t b = v & (1 << y);
        R.f = (R.f & CF) | HF | (b ? b & SF : ZF | PF) | ((x ? a >> 8 : v) & XY);
        return; }
    case 2: v &= ~(1 << y); break;
    case 3: v |= 1 << y; break;
    }
    if (mem) wr(a, v);
    if (z != 6) s8(z, v, 0);
}

static void blk_ld(int dir, int rep) {
    uint8_t v = rd(HL), n; wr(DE, v); T(2);
    SETHL(HL + dir); SETDE(DE + dir); SETBC(BC - 1);
    n = (uint8_t)(v + R.a);
    R.f = (R.f & (SF | ZF | CF)) | (n & XF) | (n & 2 ? YF : 0) | (BC ? PF : 0);
    if (rep && BC) { T(5); R.pc -= 2; R.f = (R.f & ~XY) | (R.pc >> 8 & XY); }
}
static void blk_cp(int dir, int rep) {
    uint8_t v = rd(HL), r = (uint8_t)(R.a - v), n, h = (R.a ^ v ^ r) & HF; T(5);
    SETHL(HL + dir); SETBC(BC - 1);
    n = (uint8_t)(r - (h ? 1 : 0));
    R.f = (R.f & CF) | NF | (r & SF) | (r ? 0 : ZF) | h | (n & XF) | (n & 2 ? YF : 0) | (BC ? PF : 0);
    if (rep && BC && r) { T(5); R.pc -= 2; R.f = (R.f & ~XY) | (R.pc >> 8 & XY); }
}
static void blk_io(int isin, int dir, int rep) {
    uint8_t v; int k;
    T(1);
    if (isin) { v = in_(BC); wr(HL, v); R.b--; k = v + ((R.c + dir) & 255); SETHL(HL + dir); }
    else { v = rd(HL); R.b--; out_(BC, v); SETHL(HL + dir); k = v + R.l; }
    R.f = sz(R.b) | (v >> 6 & NF) | (k > 255 ? HF | CF : 0) | par((uint8_t)((k & 7) ^ R.b));
    if (rep && R.b) { T(5); R.pc -= 2; }
}
/* LDIX, LDDX, LDIRX, LDDRX: copian salvo si el byte es A; DE siempre sube */
static void blk_x(int dir, int rep) {
    uint8_t v = rd(HL);
    T(3); if (v != R.a) nx_wr(DE, v);
    T(2);
    SETHL(HL + dir); SETDE(DE + 1); SETBC(BC - 1);
    if (rep && BC) { T(5); R.pc -= 2; }
}

static void ed(void) {
    uint8_t op = fetch(), v, w; int y = op >> 3 & 7, z = op & 7, p = y >> 1, n;
    uint16_t a;
    if (op >= 0x40 && op < 0x80) {
        switch (z) {
        case 0: v = in_(BC); if (y != 6) s8(y, v, 0); R.f = (R.f & CF) | szp(v); return;
        case 1: out_(BC, y == 6 ? 0 : g8(y, 0)); return;
        case 2: {
            int h = HL, o = g16(p, 0), c = R.f & CF, r; T(7);
            if (y & 1) { r = h + o + c; R.f = (uint8_t)(((h ^ ~o) & (h ^ r) & 0x8000) >> 13); }
            else { r = h - o - c; R.f = (uint8_t)(NF | (((h ^ o) & (h ^ r) & 0x8000) >> 13)); }
            R.f |= (r >> 8 & (SF | XY)) | ((r & 0xFFFF) ? 0 : ZF) | (r >> 16 & CF) | ((h ^ o ^ r) >> 8 & HF);
            SETHL(r); return; }
        case 3: a = imm16(); if (y & 1) s16(p, rd16(a), 0); else wr16(a, g16(p, 0)); return;
        case 4: v = R.a; R.a = 0; alu(2, v); return;
        case 5: R.pc = pop(); R.iff1 = R.iff2; return;
        case 6: R.im = (y & 3) < 2 ? 0 : (uint8_t)((y & 3) - 1); return;
        case 7:
            switch (y) {
            case 0: T(1); R.i = R.a; return;
            case 1: T(1); R.r = R.a; R.r7 = R.a & 0x80; return;
            case 2: T(1); R.a = R.i; R.f = (R.f & CF) | sz(R.a) | (R.iff2 ? PF : 0); return;
            case 3: T(1); R.a = (R.r & 0x7F) | R.r7; R.f = (R.f & CF) | sz(R.a) | (R.iff2 ? PF : 0); return;
            case 4: v = rd(HL); T(4); wr(HL, (uint8_t)(R.a << 4 | v >> 4)); R.a = (R.a & 0xF0) | (v & 15); R.f = (R.f & CF) | szp(R.a); return;
            case 5: v = rd(HL); T(4); wr(HL, (uint8_t)(v << 4 | (R.a & 15))); R.a = (R.a & 0xF0) | v >> 4; R.f = (R.f & CF) | szp(R.a); return;
            }
            return;
        }
    }
    switch (op) {
    case 0xA0: blk_ld(1, 0); return;  case 0xB0: blk_ld(1, 1); return;
    case 0xA8: blk_ld(-1, 0); return; case 0xB8: blk_ld(-1, 1); return;
    case 0xA1: blk_cp(1, 0); return;  case 0xB1: blk_cp(1, 1); return;
    case 0xA9: blk_cp(-1, 0); return; case 0xB9: blk_cp(-1, 1); return;
    case 0xA2: blk_io(1, 1, 0); return;  case 0xB2: blk_io(1, 1, 1); return;
    case 0xAA: blk_io(1, -1, 0); return; case 0xBA: blk_io(1, -1, 1); return;
    case 0xA3: blk_io(0, 1, 0); return;  case 0xB3: blk_io(0, 1, 1); return;
    case 0xAB: blk_io(0, -1, 0); return; case 0xBB: blk_io(0, -1, 1); return;
    /* --- Z80N --- */
    case 0x23: R.a = (uint8_t)(R.a << 4 | R.a >> 4); return;                        /* SWAPNIB */
    case 0x24: v = (uint8_t)(R.a << 4 | R.a >> 4); v = (uint8_t)((v & 0xCC) >> 2 | (v & 0x33) << 2);
               R.a = (uint8_t)((v & 0xAA) >> 1 | (v & 0x55) << 1); return;          /* MIRROR A */
    case 0x27: v = R.a & imm(); R.f = szp(v) | HF; return;                          /* TEST n */
    case 0x28: n = R.b & 31; SETDE(n > 15 ? 0 : DE << n); return;                   /* BSLA */
    case 0x29: n = R.b & 31; { int s = (int16_t)DE; SETDE(s >> (n > 15 ? 15 : n)); } return;    /* BSRA */
    case 0x2A: n = R.b & 31; SETDE(n > 15 ? 0 : DE >> n); return;                   /* BSRL */
    case 0x2B: n = R.b & 31; SETDE(n > 15 ? 0xFFFF : ~((uint16_t)~DE >> n)); return;            /* BSRF */
    case 0x2C: n = R.b & 15; SETDE(DE << n | DE >> (16 - n)); return;               /* BRLC */
    case 0x30: SETDE(R.d * R.e); return;                                            /* MUL */
    case 0x31: SETHL(HL + R.a); return;
    case 0x32: SETDE(DE + R.a); return;
    case 0x33: SETBC(BC + R.a); return;
    case 0x34: a = imm16(); T(2); SETHL(HL + a); return;
    case 0x35: a = imm16(); T(2); SETDE(DE + a); return;
    case 0x36: a = imm16(); T(2); SETBC(BC + a); return;
    case 0x8A: v = imm(); w = imm(); T(3); push((uint16_t)(v << 8 | w)); return;    /* PUSH nn (alto primero) */
    case 0x90: v = rd(HL); T(1); out_(BC, v); SETHL(HL + 1); return;                /* OUTINB */
    case 0x91: v = imm(); w = imm(); T(6); nx_nextreg(v, w); return;                /* NEXTREG r,n: 20 T */
    case 0x92: v = imm(); T(6); nx_nextreg(v, R.a); return;                         /* NEXTREG r,A: 17 T */
    case 0x93: a = HL;                                                              /* PIXELDN */
        if ((a & 0x0700) != 0x0700) a += 256;
        else if ((a & 0xE0) != 0xE0) a = (uint16_t)((a & 0xF8FF) + 32);
        else a = (uint16_t)((a & 0xF81F) + 0x0800);
        SETHL(a); return;
    case 0x94: SETHL(0x4000 | (R.d & 0xC0) << 5 | (R.d & 7) << 8 | (R.d & 0x38) << 2 | R.e >> 3); return;   /* PIXELAD */
    case 0x95: R.a = (uint8_t)(0x80 >> (R.e & 7)); return;                          /* SETAE */
    case 0x98: T(1); v = in_(BC); R.pc = (uint16_t)((R.pc & 0xC000) | v << 6); return;          /* JP (C) */
    case 0xA4: blk_x(1, 0); return;  case 0xB4: blk_x(1, 1); return;
    case 0xAC: blk_x(-1, 0); return; case 0xBC: blk_x(-1, 1); return;
    case 0xA5: v = rd(HL); wr(DE, v); R.l++; R.d = inc8(R.d); return;               /* LDWS */
    case 0xB7: v = rd((uint16_t)((HL & 0xFFF8) | (R.e & 7))); T(3); if (v != R.a) nx_wr(DE, v); T(2);       /* LDPIRX */
        SETDE(DE + 1); SETBC(BC - 1); if (BC) { T(5); R.pc -= 2; } return;
    }
    nx_warn("instruccion ED", op, 0);
}

static void exec(uint8_t op, int x) {
    int y = op >> 3 & 7, z = op & 7, p = y >> 1, q = y & 1;
    uint16_t a; uint8_t v;
    switch (op >> 6) {
    case 0:
        switch (z) {
        case 0:
            if (y == 0) return;
            if (y == 1) { v = R.a; R.a = R.a2; R.a2 = v; v = R.f; R.f = R.f2; R.f2 = v; return; }
            if (y == 2) { T(1); R.b--; jr(R.b != 0); return; }
            jr(y == 3 || cond(y - 4)); return;
        case 1: if (q) shl(x, add16(ghl(x), g16(p, x))); else s16(p, imm16(), x); return;
        case 2:
            switch (y) {
            case 0: wr(BC, R.a); return;
            case 1: R.a = rd(BC); return;
            case 2: wr(DE, R.a); return;
            case 3: R.a = rd(DE); return;
            case 4: wr16(imm16(), ghl(x)); return;
            case 5: shl(x, rd16(imm16())); return;
            case 6: wr(imm16(), R.a); return;
            case 7: R.a = rd(imm16()); return;
            }
            return;
        case 3: T(2); s16(p, (uint16_t)(g16(p, x) + (q ? -1 : 1)), x); return;
        case 4: case 5:
            if (y == 6) { a = ea(x, 5); v = rd(a); T(1); wr(a, z == 4 ? inc8(v) : dec8(v)); }
            else s8(y, z == 4 ? inc8(g8(y, x)) : dec8(g8(y, x)), x);
            return;
        case 6:
            if (y == 6) { a = ea(x, 0); v = imm(); if (x) T(2); wr(a, v); } else s8(y, imm(), x);
            return;
        case 7:
            switch (y) {
            case 0: case 1: case 2: case 3: { uint8_t f = R.f & (SF | ZF | PF); v = rot(y, R.a); R.a = v; R.f = f | (R.f & CF) | (v & XY); return; }
            case 4: {
                uint8_t c = R.f & CF, d = 0, o = R.a;
                if ((R.f & HF) || (o & 15) > 9) d = 6;
                if (c || o > 0x99) { d |= 0x60; c = CF; }
                R.a = (uint8_t)(R.f & NF ? o - d : o + d);
                R.f = (R.f & NF) | c | szp(R.a) | ((o ^ R.a) & HF); return; }
            case 5: R.a = (uint8_t)~R.a; R.f = (R.f & (SF | ZF | PF | CF)) | HF | NF | (R.a & XY); return;
            case 6: R.f = (R.f & (SF | ZF | PF)) | CF | (R.a & XY); return;
            case 7: R.f = (R.f & (SF | ZF | PF)) | (R.f & CF ? HF : CF) | (R.a & XY); return;
            }
        }
        return;
    case 1:
        if (op == 0x76) { R.halted = 1; return; }
        if (z == 6) { a = ea(x, 5); s8(y, rd(a), 0); }
        else if (y == 6) { a = ea(x, 5); wr(a, g8(z, 0)); }
        else s8(y, g8(z, x), x);
        return;
    case 2: alu(y, z == 6 ? rd(ea(x, 5)) : g8(z, x)); return;
    case 3:
        switch (z) {
        case 0: T(1); if (cond(y)) R.pc = pop(); return;
        case 1:
            if (!q) { a = pop(); if (p == 3) { R.a = a >> 8; R.f = (uint8_t)a; } else s16(p, a, x); return; }
            switch (p) {
            case 0: R.pc = pop(); return;
#define SW(r) v = R.r; R.r = R.r##2; R.r##2 = v
            case 1: SW(b); SW(c); SW(d); SW(e); SW(h); SW(l); return;
            case 2: R.pc = ghl(x); return;
            case 3: T(2); R.sp = ghl(x); return;
            }
            return;
        case 2: a = imm16(); if (cond(y)) R.pc = a; return;
        case 3:
            switch (y) {
            case 0: R.pc = imm16(); return;
            case 1: cb(x); return;
            case 2: v = imm(); out_((uint16_t)(R.a << 8 | v), R.a); return;
            case 3: v = imm(); R.a = in_((uint16_t)(R.a << 8 | v)); return;
            case 4: { uint16_t s = rd16(R.sp); T(1); wr16(R.sp, ghl(x)); T(2); shl(x, s); return; }
            case 5: a = DE; SETDE(HL); SETHL(a); return;
            case 6: R.iff1 = R.iff2 = 0; return;
            case 7: R.iff1 = R.iff2 = 1; R.ei_wait = 1; return;
            }
            return;
        case 4: a = imm16(); if (cond(y)) { T(1); push(R.pc); R.pc = a; } return;
        case 5:
            if (!q) { T(1); push(p == 3 ? (uint16_t)(R.a << 8 | R.f) : g16(p, x)); return; }
            a = imm16(); T(1); push(R.pc); R.pc = a; return;       /* CALL: DD, ED y FD no llegan aqui */
        case 6: alu(y, imm()); return;
        case 7: T(1); push(R.pc); R.pc = (uint16_t)(y * 8); return;
        }
    }
}

void nx_step(void) {
    uint8_t op; int x = 0;
    R.ei_wait = 0;
    if (R.halted) { T(4); R.r++; return; }
#ifdef NX_TRACE
    if (nx_on_instr) nx_on_instr();
#endif
    op = fetch();
    while (op == 0xDD || op == 0xFD) { x = op == 0xDD ? 1 : 2; op = fetch(); }
    if (op == 0xED) ed(); else exec(op, x);
}

int nx_interrupt(uint8_t vector) {
    if (!R.iff1 || R.ei_wait) return 0;
#ifdef NX_TRACE
    if (nx_on_int) nx_on_int(R.pc);
#endif
    R.halted = 0; R.iff1 = R.iff2 = 0; R.r++;
    T(7);
    push(R.pc);
    if (R.im == 2) R.pc = rd16((uint16_t)(R.i << 8 | vector)); else R.pc = 0x38;
    return 1;
}
