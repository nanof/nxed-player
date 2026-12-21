/* harness.c - the core's back door for the Python tests (ctypes). */
#include "../core/next.h"
#include <stdio.h>
#include <string.h>

static struct { const char *what; int r, v, times, pc; uint32_t f; } warns[300];
static int nwarns;
static void stop(int reason, int addr, int value);
void nx_warn(const char *what, int r, int v) {      /* each different warning, once, with where it first appeared */
    int i;
    for (i = 0; i < nwarns; i++) if (warns[i].what == what && warns[i].r == r && warns[i].v == v) { warns[i].times++; return; }
    if (nwarns == (int)(sizeof warns / sizeof warns[0])) return;
    warns[nwarns].what = what; warns[nwarns].r = r; warns[nwarns].v = v; warns[nwarns].times = 1; warns[nwarns].pc = N.cpu.pc; warns[nwarns++].f = N.frame;
    if (nx_hooks & NX_HOOK_WARN) stop(6, r, v);
}
char *t_warnings(void) {                            /* one line per warning: what|register|value|times|PC|frame */
    static char t[300 * 96]; int i, n = 0;
    for (t[0] = i = 0; i < nwarns; i++) n += sprintf(t + n, "%s|%d|%d|%d|%d|%u\n", warns[i].what, warns[i].r, warns[i].v, warns[i].times, warns[i].pc, warns[i].f);
    return t;
}
void t_clear(void) { nwarns = 0; memset(nx_rom_exec, 0, 16384); memset(nx_rom_read, 0, 16384); }
Cpu *t_cpu(void) { return &N.cpu; }
int t_t(void) { return N.t; }
void t_flat(const uint8_t *mem) {       /* a flat 64K of RAM in pages 10,11 (slots 2-3), 4, 5, 0, 1, and 20, 21 for slots 0-1 */
    static const uint8_t pg[8] = {20, 21, 10, 11, 4, 5, 0, 1}; int i;
    for (i = 0; i < 8; i++) { N.mmu[i] = pg[i]; memcpy(N.ram + pg[i] * 8192, mem + i * 8192, 8192); }
    N.mult = 1; N.wait28 = 0; N.t = 0;
}
void t_read64k(uint8_t *mem) { int i; for (i = 0; i < 65536; i++) mem[i] = nx_rd((uint16_t)i); }
uint8_t t_peek(int a) { return nx_rd((uint16_t)a); }
uint8_t t_phys(int page, int a) { return N.ram[page * 8192 + a]; }
uint8_t *t_rom_exec(void) { return nx_rom_exec; }
uint8_t *t_rom_read(void) { return nx_rom_read; }
uint8_t *t_nr(void) { return N.nr; }
uint8_t *t_mmu(void) { return N.mmu; }      /* the 8K page in each slot; 255 = ROM */
int t_ay(int k, int r) { return N.ay[k].reg[r]; }
void t_set_palette(int p, int i, int v) { N.pal[p][i] = (uint16_t)v; }
/* the first address each ROM entry point is jumped to from: pairs (target, origin) */
static uint16_t jumps[512][2]; static int njumps; static uint16_t prev_pc;
static void trace_rom(void) {
    uint16_t pc = N.cpu.pc; int i;
    if (pc < 0x4000 && N.mmu[pc >> 13] == 0xFF && !(prev_pc < 0x4000)) {
        for (i = 0; i < njumps; i++) if (jumps[i][0] == pc) break;
        if (i == njumps && njumps < 512) { jumps[njumps][0] = pc; jumps[njumps++][1] = prev_pc; }
    }
    prev_pc = pc >= 0x4000 || N.mmu[pc >> 13] == 0xFF ? pc : 0x8000;
}
/* --- History: the last instructions (PC and the 8K page in its slot) and the interrupt entries. It shares nx_on_instr with
   t_trace_rom (check.py): with both off the core calls nothing. --- */
#define NHIST 65536
static struct { uint16_t pc; uint8_t page, kind; uint32_t f; } hist[NHIST];     /* kind 0 instruction, 1 interrupt (pc: the interrupted one) */
static uint32_t nhist; static int history_on, tracing_rom;
static void record(uint16_t pc, uint8_t kind) {
    uint32_t i = nhist++ & (NHIST - 1);
    hist[i].pc = pc; hist[i].page = N.mmu[pc >> 13]; hist[i].kind = kind; hist[i].f = N.frame;
}
static void on_instr(void) { if (tracing_rom) trace_rom(); if (history_on) record(N.cpu.pc, 0); }
static uint32_t n_ints;                                         /* interrupts taken, for t_int_count */
static void on_interrupt(uint16_t pc) { n_ints++; if (history_on) record(pc, 1); }
static void hook_up(void) { nx_on_instr = tracing_rom || history_on ? on_instr : 0; nx_on_int = on_interrupt; }
void t_trace_rom(int on) { tracing_rom = on; hook_up(); njumps = 0; prev_pc = 0x8000; }
void t_history(int on) { history_on = on; nhist = 0; hook_up(); }
int t_history_read(uint8_t *b, int n) {                         /* the last n, oldest first; 8 bytes each */
    uint32_t i, have = nhist < NHIST ? nhist : NHIST;
    if ((uint32_t)n > have) n = (int)have;
    for (i = 0; i < (uint32_t)n; i++) memcpy(b + i * 8, &hist[(nhist - (uint32_t)n + i) & (NHIST - 1)], 8);
    return n;
}
int t_rom_jumps(uint16_t **p) { *p = jumps[0]; return njumps; }

/* --- Debugging: running fast, breakpoints, watches, state in the middle of a frame ---
   t_run(n) runs in C until n frames end or something armed fires; it always stops after a whole instruction and another t_run goes
   on from there. Reasons: 0 done, 1 PC, 2 write, 3 read, 4 port, 5 HALT with DI, 6 new warning, 9 zone (t_zone_info). */
static uint8_t bp_pc[8192], bp_wr[8192], bp_rd[8192];          /* one bit per address */
static uint16_t bp_page[65536];                                 /* 8K page that must be in the PC's slot; 0xFFFF = any */
static int n_pc, n_wr, n_rd, n_pt, halt_di, on_warning, halt_seen;
static struct { uint16_t p, mask; uint8_t dir; } pt[16];        /* dir: 1 IN, 2 OUT, 3 both */
static struct { int reason, pc, addr, value; uint32_t frame; int32_t t; } why;
static int pending, frames_done;
/* PC breakpoints with a condition and a count: they stop only when the condition holds for the `times`-th time. what: 0-7 A F B C D
   E H L, 8-13 BC DE HL SP IX IY, 14 the byte at `addr`, 15 the word at `addr`, -1 no condition. op: 0 = 1 != 2 < 3 > 4 <= 5 >= 6 (and value) != 0 */
#define NCOND 32
static struct { uint16_t a; int8_t what, op; uint16_t addr; int value; uint32_t times, hits; } cond[NCOND];
static int ncond;
static uint8_t read_quiet(uint16_t a) { uint8_t g = nx_hooks, v; nx_hooks = 0; v = nx_rd(a); nx_hooks = g; return v; }
static int value_of(int what, uint16_t addr) {
    const Cpu *c = &N.cpu;
    switch (what) {
    case 0: return c->a; case 1: return c->f; case 2: return c->b; case 3: return c->c;
    case 4: return c->d; case 5: return c->e; case 6: return c->h; case 7: return c->l;
    case 8: return c->b << 8 | c->c; case 9: return c->d << 8 | c->e; case 10: return c->h << 8 | c->l;
    case 11: return c->sp; case 12: return c->ix; case 13: return c->iy;
    case 14: return read_quiet(addr);
    default: return read_quiet(addr) | read_quiet((uint16_t)(addr + 1)) << 8;
    }
}
static int holds(uint16_t pc) {                                 /* 1 if it has to stop at pc */
    int i, any = 0, v, ok;
    for (i = 0; i < ncond; i++) {
        if (cond[i].a != pc) continue;
        any = 1;
        if (cond[i].what < 0) ok = 1;
        else {
            v = value_of(cond[i].what, cond[i].addr);
            switch (cond[i].op) {
            case 0: ok = v == cond[i].value; break; case 1: ok = v != cond[i].value; break;
            case 2: ok = v < cond[i].value; break; case 3: ok = v > cond[i].value; break;
            case 4: ok = v <= cond[i].value; break; case 5: ok = v >= cond[i].value; break;
            default: ok = (v & cond[i].value) != 0;
            }
        }
        if (ok && ++cond[i].hits >= cond[i].times) return 1;
    }
    return !any;
}

static int bit(const uint8_t *tb, int a) { return tb[a >> 3] >> (a & 7) & 1; }
static int set_bit(uint8_t *tb, int a, int on) {                /* returns how much the count changes */
    int was = bit(tb, a);
    if (on) tb[a >> 3] |= (uint8_t)(1 << (a & 7)); else tb[a >> 3] &= (uint8_t)~(1 << (a & 7));
    return on - was;
}
/* --- Zones: one class per physical byte (Python sets them from the .sld). With t_watch_zones(1), a write that should not happen
   stops (reason 9): to game code, from port code or by the stack; to port code, from the game or by the stack; to a fixed table,
   always. The game rewriting its own code (self-modifying) and the port rewriting its own do not stop. --- */
enum { Z_NONE, Z_GAME, Z_PORT, Z_TABLE };
static uint8_t zone[224 * 8192];
static int zones_on;
static uint8_t pages_rd[NX_PAGES];                              /* 1: page read (data or code) since t_page_reads_on */
static int pages_on;
static struct { int page, off, zone, writer, stack, sp, pc_page; } zi;
static int zone_of(uint16_t a) {
    uint8_t p = N.mmu[a >> 13];
    return p >= 224 ? Z_GAME : zone[p * 8192 + (a & 8191)];      /* the ROM counts as the game's */
}
static int check_zone(uint16_t a, uint8_t v) {
    uint8_t p = N.mmu[a >> 13];
    int c, w, stack;
    if (nx_wr_l2 || p >= 224 || !(c = zone[p * 8192 + (a & 8191)])) return 0;
    if (N.ram[(uint32_t)p << 13 | (a & 8191)] == v) return 0;    /* leaves what was there: nothing is trodden on */
    w = zone_of(nx_pc0); stack = (uint16_t)(a - N.cpu.sp) <= 1;
    if (!(stack || c == Z_TABLE || (c == Z_GAME && w == Z_PORT) || (c == Z_PORT && w != Z_PORT))) return 0;
    zi.page = p; zi.off = a & 8191; zi.zone = c; zi.writer = w; zi.stack = stack; zi.sp = N.cpu.sp; zi.pc_page = N.mmu[nx_pc0 >> 13];
    return 1;
}
void t_zones(const uint8_t *z) { memcpy(zone, z, sizeof zone); }
void t_set_zone(int page, int off, int n, int cls) {
    if (page < 0 || page >= 224 || off < 0) return;
    if (off + n > 8192) n = 8192 - off;
    if (n > 0) memset(zone + page * 8192 + off, cls, (size_t)n);
}
void t_zone_info(int *r) { r[0] = zi.page; r[1] = zi.off; r[2] = zi.zone; r[3] = zi.writer; r[4] = zi.stack; r[5] = zi.sp; r[6] = zi.pc_page; }

/* --- Palettes: who writes each entry. Up to 4 different writers per entry: the instruction (PC and page) and the word on top of
   the stack (the probable return of the CALL that got there, to tell apart the callers of a shared routine). --- */
typedef struct { uint16_t pc, ret; uint8_t page, used; uint16_t times; } Writer;
static Writer pw[8][256][4];
static void on_palette(int pal, int idx) {
    Writer *e = pw[pal & 7][idx & 255];
    uint16_t ret = (uint16_t)(read_quiet(N.cpu.sp) | read_quiet((uint16_t)(N.cpu.sp + 1)) << 8);   /* without firing the watches */
    int i;
    for (i = 0; i < 4 && e[i].used; i++)
        if (e[i].pc == nx_pc0 && e[i].ret == ret && e[i].page == N.mmu[nx_pc0 >> 13]) { e[i].times++; return; }
    if (i == 4) return;
    e[i].pc = nx_pc0; e[i].ret = ret; e[i].page = N.mmu[nx_pc0 >> 13]; e[i].used = 1; e[i].times = 1;
}
void t_palette_writers_on(int on) { memset(pw, 0, sizeof pw); nx_on_pal = on ? on_palette : 0; }
uint8_t *t_palette_writers(void) { return (uint8_t *)pw; }        /* 8 x 256 x 4 x 8 bytes */

static void set_hooks(void) {
    nx_hooks = (uint8_t)((n_pc ? NX_HOOK_PC : 0) | (n_wr || zones_on ? NX_HOOK_WRITE : 0) | (n_rd || pages_on ? NX_HOOK_READ : 0) | (n_pt ? NX_HOOK_PORT : 0) |
                         (halt_di ? NX_HOOK_HALT : 0) | (on_warning ? NX_HOOK_WARN : 0));
}
static void stop(int reason, int addr, int value) {
    if (pending) return;
    pending = reason; why.reason = reason; why.pc = nx_pc0; why.addr = addr; why.value = value; why.frame = N.frame; why.t = N.t;
}
void nx_on_access(int kind, uint16_t a, uint8_t v) {
    int i;
    if (kind == 3 && pages_on && N.mmu[a >> 13] < NX_PAGES) pages_rd[N.mmu[a >> 13]] = 1;     /* through the MMU, not the Layer 2 window */
    if (kind == 2 && bit(bp_wr, a)) stop(2, a, v);
    else if (kind == 2 && zones_on && !pending && check_zone(a, v)) stop(9, a, v);   /* the first one of the instruction */
    else if (kind == 3 && bit(bp_rd, a)) stop(3, a, 0);         /* also when reading the code of an instruction */
    else if (kind >= 4) for (i = 0; i < n_pt; i++) if ((a & pt[i].mask) == pt[i].p && pt[i].dir & (kind == 4 ? 1 : 2)) { stop(4, a, kind == 4 ? -1 : v); break; }
}
int nx_check_stop(void) {
    int m;
    if (pending) { m = pending; pending = 0; return m; }
    if ((nx_hooks & NX_HOOK_PC) && !N.cpu.halted && bit(bp_pc, N.cpu.pc)) {
        uint16_t pg = bp_page[N.cpu.pc];
        if ((pg == 0xFFFF || N.mmu[N.cpu.pc >> 13] == pg) && (!ncond || holds(N.cpu.pc))) {
            why.reason = 1; why.pc = why.addr = N.cpu.pc; why.value = 0; why.frame = N.frame; why.t = N.t;
            return 1;
        }
    }
    if (nx_hooks & NX_HOOK_HALT) {
        if (N.cpu.halted && !N.cpu.iff1) {
            if (!halt_seen) { halt_seen = 1; why.reason = 5; why.pc = why.addr = N.cpu.pc; why.value = 0; why.frame = N.frame; why.t = N.t; return 5; }
        } else halt_seen = 0;
    }
    return 0;
}

/* draw: whether the picture is made; sound: whether the sound is generated. It applies from the next frame (or the one starting now). */
void t_mode(int draw, int sound) { nx_mode = (uint8_t)((draw ? 1 : 0) | (sound ? 2 : 0)); }
int t_run(int max) {
    int m;
    for (frames_done = 0; frames_done < max; frames_done++) if ((m = nx_frame_until()) != 0) return m;
    return 0;
}
int t_frames_done(void) { return frames_done; }                 /* frames ended in the last call to t_run */
int t_mid_frame(void) { return nx_loop.inside; }                /* 1 if it is stopped in the middle of a frame */
/* reason, PC of the instruction, address (or port), value, frame and 28 MHz cycle within it */
void t_stop_info(int *r) { r[0] = why.reason; r[1] = why.pc; r[2] = why.addr; r[3] = why.value; r[4] = (int)why.frame; r[5] = why.t; }
void t_break_pc(int a, int page, int on) {                      /* page: the 8K one that must be in that slot, or -1 */
    int i;
    n_pc += set_bit(bp_pc, a & 0xFFFF, on); bp_page[a & 0xFFFF] = (uint16_t)(page < 0 ? 0xFFFF : page); set_hooks();
    if (!on) for (i = ncond - 1; i >= 0; i--) if (cond[i].a == (a & 0xFFFF)) cond[i] = cond[--ncond];
}
int t_break_if(int a, int page, int what, int op, int addr, int value, int times) {     /* 0 if there is no room for more */
    if (ncond == NCOND) return 0;
    cond[ncond].a = (uint16_t)a; cond[ncond].what = (int8_t)what; cond[ncond].op = (int8_t)op; cond[ncond].addr = (uint16_t)addr;
    cond[ncond].value = value; cond[ncond].times = times < 1 ? 1 : (uint32_t)times; cond[ncond++].hits = 0;
    t_break_pc(a, page, 1);
    return 1;
}
void t_watch_write(int a, int on) { n_wr += set_bit(bp_wr, a & 0xFFFF, on); set_hooks(); }
void t_watch_read(int a, int on) { n_rd += set_bit(bp_rd, a & 0xFFFF, on); set_hooks(); }
void t_watch_port(int p, int mask, int dir) {                   /* dir 0 removes it; 1 IN, 2 OUT, 3 both */
    int i;
    for (i = 0; i < n_pt; i++) if (pt[i].p == (p & mask) && pt[i].mask == mask) break;
    if (!dir) { if (i < n_pt) pt[i] = pt[--n_pt]; }
    else if (i < 16) { pt[i].p = (uint16_t)(p & mask); pt[i].mask = (uint16_t)mask; pt[i].dir = (uint8_t)dir; if (i == n_pt) n_pt++; }
    set_hooks();
}
void t_watch_zones(int on) { zones_on = on; set_hooks(); }
void t_page_reads_on(int on) { memset(pages_rd, 0, sizeof pages_rd); pages_on = on; set_hooks(); }
uint8_t *t_page_reads(void) { return pages_rd; }
void t_halt_di(int on) { halt_di = on; halt_seen = 0; set_hooks(); }
void t_stop_on_warning(int on) { on_warning = on; set_hooks(); }
void t_clear_breaks(void) {
    memset(bp_pc, 0, sizeof bp_pc); memset(bp_wr, 0, sizeof bp_wr); memset(bp_rd, 0, sizeof bp_rd);
    n_pc = n_wr = n_rd = n_pt = halt_di = on_warning = pending = halt_seen = ncond = 0; set_hooks();
}
void t_poke(int a, int v) { uint8_t g = nx_hooks; nx_hooks = 0; nx_wr((uint16_t)a, (uint8_t)v); nx_hooks = g; }
void t_poke_phys(int page, int a, int v) { N.ram[page * 8192 + (a & 8191)] = (uint8_t)v; }
void t_set_cpu(const Cpu *c) { N.cpu = *c; }
uint32_t t_int_count(void) { hook_up(); return n_ints; }          /* interrupts taken so far (the CPU accepted them) */
/* What the NextZXOS NMI menu leaves on return (measured in JNext): DI, and the Next interrupt controller only gives the IM 2 one every
   k frames (255: none) until NR $C0 is written again; k = 0, only the DI. Only the IM 2 of the Next (NR $C0 bit 0): the ULA pulse is untouched. */
void t_nmi(int k) { N.cpu.iff1 = N.cpu.iff2 = 0; N.int_nmi = (uint8_t)k; }

/* The whole state, also in the middle of a frame: nx_state's, what the frame loop carries, and the picture and sound of the current frame */
#define T_IMG (NX_W * NX_H * 4)
#define T_SND (NX_MAX_SAMPLES * 4)
uint32_t t_state_size(void) { return sizeof N + sizeof nx_loop + 4 + T_IMG + 4 + T_SND; }
void t_save(uint8_t *b) {
    uint32_t n = nx_audio_count(), mode = nx_mode | nx_draw << 8 | nx_sound << 16;
    memcpy(b, &N, sizeof N); b += sizeof N;
    memcpy(b, &nx_loop, sizeof nx_loop); b += sizeof nx_loop;
    memcpy(b, &mode, 4); b += 4;
    memcpy(b, nx_pixels(), T_IMG); b += T_IMG;
    memcpy(b, &n, 4); b += 4;
    memcpy(b, nx_audio(), T_SND);
}
void t_load(const uint8_t *b) {
    uint32_t n, mode;
    memcpy(&N, b, sizeof N); b += sizeof N;
    memcpy(&nx_loop, b, sizeof nx_loop); b += sizeof nx_loop;
    memcpy(&mode, b, 4); b += 4;
    nx_mode = (uint8_t)mode; nx_draw = (uint8_t)(mode >> 8 & 1); nx_sound = (uint8_t)(mode >> 16 & 1);
    memcpy(nx_pixels(), b, T_IMG); b += T_IMG;
    memcpy(&n, b, 4); b += 4;
    memcpy(nx_audio(), b, T_SND); nx_audio_set((int)n);
    pending = halt_seen = 0; nhist = 0;
}

/* CRC-32 of the picture: to compare pictures without writing PNG */
uint32_t t_image_crc(void) {
    static uint32_t table[256]; uint32_t c = 0xFFFFFFFFu; const uint8_t *p = (const uint8_t *)nx_pixels(); int i, k;
    if (!table[1]) for (i = 0; i < 256; i++) { uint32_t x = (uint32_t)i; for (k = 0; k < 8; k++) x = x & 1 ? 0xEDB88320u ^ x >> 1 : x >> 1; table[i] = x; }
    for (i = 0; i < T_IMG; i++) c = table[(c ^ p[i]) & 255] ^ c >> 8;
    return c ^ 0xFFFFFFFFu;
}

/* --- The Next state, to look at it from Python (read only, except t_layers) --- */
uint8_t *t_ram(void) { return N.ram; }                          /* NX_PAGES pages of 8K */
uint16_t *t_palettes(void) { return &N.pal[0][0]; }             /* 8 x 256: ULA, L2, sprites, tilemap (first set) and the same (second set) */
uint8_t *t_sprites(void) { return &N.spr_attr[0][0]; }          /* 128 x 5 attribute bytes */
uint8_t *t_patterns(void) { return N.spr_pat; }                 /* 16K of patterns */
uint8_t *t_copper(void) { return N.cop; }                       /* 1024 instructions of 2 bytes, the high one first */
uint8_t *t_clips(void) { return &N.clip[0][0]; }                /* x1 x2 y1 y2 of Layer 2, sprites, ULA and tilemap */
void t_misc(int *r) {                                           /* copper (mode, write index, PC), ports and timing */
    r[0] = N.cop_mode; r[1] = N.cop_wr; r[2] = N.cop_pc; r[3] = N.l2port; r[4] = N.p7ffd; r[5] = N.p1ffd; r[6] = N.border;
    r[7] = N.lines; r[8] = N.line_cyc; r[9] = (int)N.frame; r[10] = N.mult;
}
void t_layers(int m) { nx_layers = (uint8_t)m; }                /* 1 ULA, 2 Layer 2, 4 sprites, 8 tilemap; 15 all */
