/* harness.c - puerta de atras del nucleo para las pruebas en Python (ctypes). */
#include "../core/next.h"
#include <stdio.h>
#include <string.h>

static struct { const char *que; int r, v, veces, pc; uint32_t f; } av[300];
static int nav;
static void para(int motivo, int dir, int valor);
void nx_warn(const char *que, int r, int v) {       /* cada aviso distinto, una vez, con donde salio la primera */
    int i;
    for (i = 0; i < nav; i++) if (av[i].que == que && av[i].r == r && av[i].v == v) { av[i].veces++; return; }
    if (nav == (int)(sizeof av / sizeof av[0])) return;
    av[nav].que = que; av[nav].r = r; av[nav].v = v; av[nav].veces = 1; av[nav].pc = N.cpu.pc; av[nav++].f = N.frame;
    if (nx_ganchos & NX_G_AVISO) para(6, r, v);
}
char *t_avisos(void) {                              /* una linea por aviso: que|registro|valor|veces|PC|fotograma */
    static char t[300 * 96]; int i, n = 0;
    for (t[0] = i = 0; i < nav; i++) n += sprintf(t + n, "%s|%d|%d|%d|%d|%u\n", av[i].que, av[i].r, av[i].v, av[i].veces, av[i].pc, av[i].f);
    return t;
}
void t_limpia(void) { nav = 0; memset(nx_rom_exec, 0, 16384); memset(nx_rom_read, 0, 16384); }
Cpu *t_cpu(void) { return &N.cpu; }
int t_t(void) { return N.t; }
void t_plano(const uint8_t *mem) {      /* 64K planos de RAM en las paginas 10,11 (slots 2-3), 4, 5, 0, 1 y 20, 21 para los slots 0-1 */
    static const uint8_t pg[8] = {20, 21, 10, 11, 4, 5, 0, 1}; int i;
    for (i = 0; i < 8; i++) { N.mmu[i] = pg[i]; memcpy(N.ram + pg[i] * 8192, mem + i * 8192, 8192); }
    N.mult = 1; N.wait28 = 0; N.t = 0;
}
void t_lee(uint8_t *mem) { int i; for (i = 0; i < 65536; i++) mem[i] = nx_rd((uint16_t)i); }
uint8_t t_peek(int a) { return nx_rd((uint16_t)a); }
uint8_t t_phys(int pag, int a) { return N.ram[pag * 8192 + a]; }
uint8_t *t_rom_exec(void) { return nx_rom_exec; }
uint8_t *t_rom_read(void) { return nx_rom_read; }
uint8_t *t_nr(void) { return N.nr; }
uint8_t *t_mmu(void) { return N.mmu; }      /* pagina de 8K de cada slot; 255 = ROM */
int t_ay(int k, int r) { return N.ay[k].reg[r]; }
void t_pal(int p, int i, int v) { N.pal[p][i] = (uint16_t)v; }
/* primera direccion desde la que se salta a la ROM: parejas (destino, origen) */
static uint16_t saltos[512][2]; static int nsaltos; static uint16_t antes;
static void mira(void) {
    uint16_t pc = N.cpu.pc; int i;
    if (pc < 0x4000 && N.mmu[pc >> 13] == 0xFF && !(antes < 0x4000)) {
        for (i = 0; i < nsaltos; i++) if (saltos[i][0] == pc) break;
        if (i == nsaltos && nsaltos < 512) { saltos[nsaltos][0] = pc; saltos[nsaltos++][1] = antes; }
    }
    antes = pc >= 0x4000 || N.mmu[pc >> 13] == 0xFF ? pc : 0x8000;
}
/* --- Historial: las ultimas instrucciones (PC y pagina de 8K de su slot) y las entradas a la interrupcion. Comparte nx_on_instr
   con t_mira (revisa.py): con los dos apagados el nucleo no llama a nada. --- */
#define NHIST 65536
static struct { uint16_t pc; uint8_t pag, tipo; uint32_t f; } hist[NHIST];      /* tipo 0 instruccion, 1 interrupcion (pc: el interrumpido) */
static uint32_t nhist; static int historia, mirando;
static void apunta(uint16_t pc, uint8_t tipo) {
    uint32_t i = nhist++ & (NHIST - 1);
    hist[i].pc = pc; hist[i].pag = N.mmu[pc >> 13]; hist[i].tipo = tipo; hist[i].f = N.frame;
}
static void instr(void) { if (mirando) mira(); if (historia) apunta(N.cpu.pc, 0); }
static void interrupcion(uint16_t pc) { apunta(pc, 1); }
static void engancha(void) { nx_on_instr = mirando || historia ? instr : 0; nx_on_int = historia ? interrupcion : 0; }
void t_mira(int on) { mirando = on; engancha(); nsaltos = 0; antes = 0x8000; }
void t_historia(int on) { historia = on; nhist = 0; engancha(); }
int t_historia_lee(uint8_t *b, int n) {                         /* las n ultimas, la mas antigua primero; 8 bytes cada una */
    uint32_t i, hay = nhist < NHIST ? nhist : NHIST;
    if ((uint32_t)n > hay) n = (int)hay;
    for (i = 0; i < (uint32_t)n; i++) memcpy(b + i * 8, &hist[(nhist - (uint32_t)n + i) & (NHIST - 1)], 8);
    return n;
}
int t_saltos(uint16_t **p) { *p = saltos[0]; return nsaltos; }

/* --- Depurar: correr deprisa, breakpoints, vigilancias, estado a mitad de fotograma ---
   t_corre(n) corre en C hasta que acaban n fotogramas o salta algo armado; la parada es siempre tras una instruccion entera y se
   puede seguir desde ahi con otro t_corre. Motivos: 0 acabado, 1 PC, 2 escritura, 3 lectura, 4 puerto, 5 HALT con DI, 6 aviso nuevo, 9 zona (t_zona_info). */
static uint8_t bp_pc[8192], bp_wr[8192], bp_rd[8192];          /* un bit por direccion */
static uint16_t bp_pag[65536];                                  /* pagina de 8K que tiene que estar en el slot del PC; 0xFFFF = cualquiera */
static int n_pc, n_wr, n_rd, n_pt, halt_di, aviso, halt_visto;
static struct { uint16_t p, mascara; uint8_t dir; } pt[16];    /* dir: 1 IN, 2 OUT, 3 los dos */
static struct { int motivo, pc, dir, valor; uint32_t fotograma; int32_t t; } mot;
static int pendiente, hechos;
/* Breakpoints de PC con condicion y cuenta: paran solo cuando la condicion se cumple por vez numero `veces`. que: 0-7 A F B C D E H L,
   8-13 BC DE HL SP IX IY, 14 el byte de `dir`, 15 la palabra de `dir`, -1 sin condicion. op: 0 = 1 != 2 < 3 > 4 <= 5 >= 6 (y valor) != 0 */
#define NCOND 32
static struct { uint16_t a; int8_t que, op; uint16_t dir; int valor; uint32_t veces, hechas; } cond[NCOND];
static int ncond;
static uint8_t lee_sin(uint16_t a) { uint8_t g = nx_ganchos, v; nx_ganchos = 0; v = nx_rd(a); nx_ganchos = g; return v; }
static int valor_de(int que, uint16_t dir) {
    const Cpu *c = &N.cpu;
    switch (que) {
    case 0: return c->a; case 1: return c->f; case 2: return c->b; case 3: return c->c;
    case 4: return c->d; case 5: return c->e; case 6: return c->h; case 7: return c->l;
    case 8: return c->b << 8 | c->c; case 9: return c->d << 8 | c->e; case 10: return c->h << 8 | c->l;
    case 11: return c->sp; case 12: return c->ix; case 13: return c->iy;
    case 14: return lee_sin(dir);
    default: return lee_sin(dir) | lee_sin((uint16_t)(dir + 1)) << 8;
    }
}
static int cumple(uint16_t pc) {                                /* 1 si hay que parar en pc */
    int i, hay = 0, v, ok;
    for (i = 0; i < ncond; i++) {
        if (cond[i].a != pc) continue;
        hay = 1;
        if (cond[i].que < 0) ok = 1;
        else {
            v = valor_de(cond[i].que, cond[i].dir);
            switch (cond[i].op) {
            case 0: ok = v == cond[i].valor; break; case 1: ok = v != cond[i].valor; break;
            case 2: ok = v < cond[i].valor; break; case 3: ok = v > cond[i].valor; break;
            case 4: ok = v <= cond[i].valor; break; case 5: ok = v >= cond[i].valor; break;
            default: ok = (v & cond[i].valor) != 0;
            }
        }
        if (ok && ++cond[i].hechas >= cond[i].veces) return 1;
    }
    return !hay;
}

static int bit(const uint8_t *tb, int a) { return tb[a >> 3] >> (a & 7) & 1; }
static int pon_bit(uint8_t *tb, int a, int on) {                /* devuelve cuanto cambia la cuenta */
    int antes = bit(tb, a);
    if (on) tb[a >> 3] |= (uint8_t)(1 << (a & 7)); else tb[a >> 3] &= (uint8_t)~(1 << (a & 7));
    return on - antes;
}
/* --- Zonas: una clase por byte fisico (las pone Python a partir del .sld). Con t_vigila_zonas(1), una escritura que no toca para
   (motivo 9): en codigo del juego, desde codigo del port o por la pila; en codigo del port, desde el juego o por la pila; en una
   tabla fija, siempre. El juego reescribiendo su propio codigo (automodificable) y el port el suyo no paran. --- */
enum { Z_NADA, Z_JUEGO, Z_PORT, Z_TABLA };
static uint8_t zona[224 * 8192];
static int zonas_on;
static struct { int pag, off, clase, quien, pila, sp, pag_pc; } zi;
static int clase_de(uint16_t a) {
    uint8_t p = N.mmu[a >> 13];
    return p >= 224 ? Z_JUEGO : zona[p * 8192 + (a & 8191)];      /* la ROM cuenta como del juego */
}
static int mira_zona(uint16_t a, uint8_t v) {
    uint8_t p = N.mmu[a >> 13];
    int c, w, pila;
    if (nx_wr_l2 || p >= 224 || !(c = zona[p * 8192 + (a & 8191)])) return 0;
    if (N.ram[(uint32_t)p << 13 | (a & 8191)] == v) return 0;    /* deja lo que habia: no pisa nada */
    w = clase_de(nx_pc0); pila = (uint16_t)(a - N.cpu.sp) <= 1;
    if (!(pila || c == Z_TABLA || (c == Z_JUEGO && w == Z_PORT) || (c == Z_PORT && w != Z_PORT))) return 0;
    zi.pag = p; zi.off = a & 8191; zi.clase = c; zi.quien = w; zi.pila = pila; zi.sp = N.cpu.sp; zi.pag_pc = N.mmu[nx_pc0 >> 13];
    return 1;
}
void t_zonas(const uint8_t *z) { memcpy(zona, z, sizeof zona); }
void t_zona_pon(int pag, int off, int n, int clase) {
    if (pag < 0 || pag >= 224 || off < 0) return;
    if (off + n > 8192) n = 8192 - off;
    if (n > 0) memset(zona + pag * 8192 + off, clase, (size_t)n);
}
void t_zona_info(int *r) { r[0] = zi.pag; r[1] = zi.off; r[2] = zi.clase; r[3] = zi.quien; r[4] = zi.pila; r[5] = zi.sp; r[6] = zi.pag_pc; }

/* --- Paletas: quien escribe cada entrada. Hasta 4 escritores distintos por entrada: la instruccion (PC y pagina) y la palabra de
   lo alto de la pila (la vuelta probable del CALL que la llamo, para distinguir a quien usa una rutina comun). --- */
typedef struct { uint16_t pc, ret; uint8_t pag, usado; uint16_t veces; } Escritor;
static Escritor pq[8][256][4];
static void en_paleta(int pal, int idx) {
    Escritor *e = pq[pal & 7][idx & 255];
    uint16_t ret = (uint16_t)(lee_sin(N.cpu.sp) | lee_sin((uint16_t)(N.cpu.sp + 1)) << 8);   /* sin disparar las vigilancias */
    int i;
    for (i = 0; i < 4 && e[i].usado; i++)
        if (e[i].pc == nx_pc0 && e[i].ret == ret && e[i].pag == N.mmu[nx_pc0 >> 13]) { e[i].veces++; return; }
    if (i == 4) return;
    e[i].pc = nx_pc0; e[i].ret = ret; e[i].pag = N.mmu[nx_pc0 >> 13]; e[i].usado = 1; e[i].veces = 1;
}
void t_paleta_quien(int on) { memset(pq, 0, sizeof pq); nx_on_pal = on ? en_paleta : 0; }
uint8_t *t_paleta_quienes(void) { return (uint8_t *)pq; }          /* 8 x 256 x 4 x 8 bytes */

static void ganchos(void) {
    nx_ganchos = (uint8_t)((n_pc ? NX_G_PC : 0) | (n_wr || zonas_on ? NX_G_ESCRIBE : 0) | (n_rd ? NX_G_LEE : 0) | (n_pt ? NX_G_PUERTO : 0) |
                           (halt_di ? NX_G_HALT : 0) | (aviso ? NX_G_AVISO : 0));
}
static void para(int motivo, int dir, int valor) {
    if (pendiente) return;
    pendiente = motivo; mot.motivo = motivo; mot.pc = nx_pc0; mot.dir = dir; mot.valor = valor; mot.fotograma = N.frame; mot.t = N.t;
}
void nx_vigila(int m, uint16_t a, uint8_t v) {
    int i;
    if (m == 2 && bit(bp_wr, a)) para(2, a, v);
    else if (m == 2 && zonas_on && !pendiente && mira_zona(a, v)) para(9, a, v);    /* la primera de la instruccion */
    else if (m == 3 && bit(bp_rd, a)) para(3, a, 0);            /* tambien al leer el codigo de una instruccion */
    else if (m >= 4) for (i = 0; i < n_pt; i++) if ((a & pt[i].mascara) == pt[i].p && pt[i].dir & (m == 4 ? 1 : 2)) { para(4, a, m == 4 ? -1 : v); break; }
}
int nx_parada(void) {
    int m;
    if (pendiente) { m = pendiente; pendiente = 0; return m; }
    if ((nx_ganchos & NX_G_PC) && !N.cpu.halted && bit(bp_pc, N.cpu.pc)) {
        uint16_t pg = bp_pag[N.cpu.pc];
        if ((pg == 0xFFFF || N.mmu[N.cpu.pc >> 13] == pg) && (!ncond || cumple(N.cpu.pc))) {
            mot.motivo = 1; mot.pc = mot.dir = N.cpu.pc; mot.valor = 0; mot.fotograma = N.frame; mot.t = N.t;
            return 1;
        }
    }
    if (nx_ganchos & NX_G_HALT) {
        if (N.cpu.halted && !N.cpu.iff1) {
            if (!halt_visto) { halt_visto = 1; mot.motivo = 5; mot.pc = mot.dir = N.cpu.pc; mot.valor = 0; mot.fotograma = N.frame; mot.t = N.t; return 5; }
        } else halt_visto = 0;
    }
    return 0;
}

/* dibuja: si se pinta la imagen; suena: si se genera el sonido. Vale desde el fotograma siguiente (o el que empieza ahora). */
void t_modo(int dibuja, int suena) { nx_modo = (uint8_t)((dibuja ? 1 : 0) | (suena ? 2 : 0)); }
int t_corre(int max) {
    int m;
    for (hechos = 0; hechos < max; hechos++) if ((m = nx_frame_hasta()) != 0) return m;
    return 0;
}
int t_hechos(void) { return hechos; }                          /* fotogramas acabados en la ultima llamada a t_corre */
int t_dentro(void) { return nx_bucle.dentro; }                 /* 1 si esta parado a mitad de un fotograma */
/* motivo, PC de la instruccion, direccion (o puerto), valor, fotograma y ciclo de 28 MHz dentro de el */
void t_motivo(int *r) { r[0] = mot.motivo; r[1] = mot.pc; r[2] = mot.dir; r[3] = mot.valor; r[4] = (int)mot.fotograma; r[5] = mot.t; }
void t_pc(int a, int pagina, int on) {                         /* pagina: la de 8K que tiene que estar en ese slot, o -1 */
    int i;
    n_pc += pon_bit(bp_pc, a & 0xFFFF, on); bp_pag[a & 0xFFFF] = (uint16_t)(pagina < 0 ? 0xFFFF : pagina); ganchos();
    if (!on) for (i = ncond - 1; i >= 0; i--) if (cond[i].a == (a & 0xFFFF)) cond[i] = cond[--ncond];
}
int t_pc_cond(int a, int pagina, int que, int op, int dir, int valor, int veces) {    /* 0 si no caben mas */
    if (ncond == NCOND) return 0;
    cond[ncond].a = (uint16_t)a; cond[ncond].que = (int8_t)que; cond[ncond].op = (int8_t)op; cond[ncond].dir = (uint16_t)dir;
    cond[ncond].valor = valor; cond[ncond].veces = veces < 1 ? 1 : (uint32_t)veces; cond[ncond++].hechas = 0;
    t_pc(a, pagina, 1);
    return 1;
}
void t_escribe(int a, int on) { n_wr += pon_bit(bp_wr, a & 0xFFFF, on); ganchos(); }
void t_lee_bp(int a, int on) { n_rd += pon_bit(bp_rd, a & 0xFFFF, on); ganchos(); }
void t_puerto(int p, int mascara, int dir) {                   /* dir 0 lo quita; 1 IN, 2 OUT, 3 los dos */
    int i;
    for (i = 0; i < n_pt; i++) if (pt[i].p == (p & mascara) && pt[i].mascara == mascara) break;
    if (!dir) { if (i < n_pt) pt[i] = pt[--n_pt]; }
    else if (i < 16) { pt[i].p = (uint16_t)(p & mascara); pt[i].mascara = (uint16_t)mascara; pt[i].dir = (uint8_t)dir; if (i == n_pt) n_pt++; }
    ganchos();
}
void t_vigila_zonas(int on) { zonas_on = on; ganchos(); }
void t_halt_di(int on) { halt_di = on; halt_visto = 0; ganchos(); }
void t_para_aviso(int on) { aviso = on; ganchos(); }
void t_sin_ganchos(void) {
    memset(bp_pc, 0, sizeof bp_pc); memset(bp_wr, 0, sizeof bp_wr); memset(bp_rd, 0, sizeof bp_rd);
    n_pc = n_wr = n_rd = n_pt = halt_di = aviso = pendiente = halt_visto = ncond = 0; ganchos();
}
void t_poke(int a, int v) { uint8_t g = nx_ganchos; nx_ganchos = 0; nx_wr((uint16_t)a, (uint8_t)v); nx_ganchos = g; }
void t_poke_phys(int pag, int a, int v) { N.ram[pag * 8192 + (a & 8191)] = (uint8_t)v; }
void t_set_cpu(const Cpu *c) { N.cpu = *c; }

/* Estado entero, tambien a mitad de fotograma: el de nx_state, lo que lleva el bucle, la imagen y el sonido del fotograma en curso */
#define T_IMG (NX_W * NX_H * 4)
#define T_SON (NX_MAX_SAMPLES * 4)
uint32_t t_estado_tam(void) { return sizeof N + sizeof nx_bucle + 4 + T_IMG + 4 + T_SON; }
void t_guarda(uint8_t *b) {
    uint32_t n = nx_audio_count(), modo = nx_modo | nx_dibuja << 8 | nx_suena << 16;
    memcpy(b, &N, sizeof N); b += sizeof N;
    memcpy(b, &nx_bucle, sizeof nx_bucle); b += sizeof nx_bucle;
    memcpy(b, &modo, 4); b += 4;
    memcpy(b, nx_pixels(), T_IMG); b += T_IMG;
    memcpy(b, &n, 4); b += 4;
    memcpy(b, nx_audio(), T_SON);
}
void t_carga(const uint8_t *b) {
    uint32_t n, modo;
    memcpy(&N, b, sizeof N); b += sizeof N;
    memcpy(&nx_bucle, b, sizeof nx_bucle); b += sizeof nx_bucle;
    memcpy(&modo, b, 4); b += 4;
    nx_modo = (uint8_t)modo; nx_dibuja = (uint8_t)(modo >> 8 & 1); nx_suena = (uint8_t)(modo >> 16 & 1);
    memcpy(nx_pixels(), b, T_IMG); b += T_IMG;
    memcpy(&n, b, 4); b += 4;
    memcpy(nx_audio(), b, T_SON); nx_audio_pon((int)n);
    pendiente = halt_visto = 0; nhist = 0;
}

/* CRC-32 de la imagen: para comparar capturas sin escribir PNG */
uint32_t t_huella(void) {
    static uint32_t tabla[256]; uint32_t c = 0xFFFFFFFFu; const uint8_t *p = (const uint8_t *)nx_pixels(); int i, k;
    if (!tabla[1]) for (i = 0; i < 256; i++) { uint32_t x = (uint32_t)i; for (k = 0; k < 8; k++) x = x & 1 ? 0xEDB88320u ^ x >> 1 : x >> 1; tabla[i] = x; }
    for (i = 0; i < T_IMG; i++) c = tabla[(c ^ p[i]) & 255] ^ c >> 8;
    return c ^ 0xFFFFFFFFu;
}

/* --- Estado de la Next para mirarlo desde Python (solo lectura, salvo t_capas) --- */
uint8_t *t_ram(void) { return N.ram; }                          /* NX_PAGES paginas de 8K */
uint16_t *t_paletas(void) { return &N.pal[0][0]; }              /* 8 x 256: ULA, L2, sprites, tilemap (primera) y lo mismo (segunda) */
uint8_t *t_sprites(void) { return &N.spr_attr[0][0]; }          /* 128 x 5 bytes de atributos */
uint8_t *t_patrones(void) { return N.spr_pat; }                 /* 16K de patrones */
uint8_t *t_copper(void) { return N.cop; }                       /* 1024 instrucciones de 2 bytes, el alto primero */
uint8_t *t_recortes(void) { return &N.clip[0][0]; }             /* x1 x2 y1 y2 de Layer 2, sprites, ULA y tilemap */
void t_varios(int *r) {                                         /* copper (modo, escritura, PC), puertos y tiempos */
    r[0] = N.cop_mode; r[1] = N.cop_wr; r[2] = N.cop_pc; r[3] = N.l2port; r[4] = N.p7ffd; r[5] = N.p1ffd; r[6] = N.border;
    r[7] = N.lines; r[8] = N.line_cyc; r[9] = (int)N.frame; r[10] = N.mult;
}
void t_capas(int m) { nx_capas = (uint8_t)m; }                  /* 1 ULA, 2 Layer 2, 4 sprites, 8 tilemap; 15 todas */
