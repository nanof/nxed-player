/* harness.c - puerta de atras del nucleo para las pruebas en Python (ctypes). */
#include "../core/next.h"
#include <stdio.h>
#include <string.h>

static struct { const char *que; int r, v, veces, pc; uint32_t f; } av[300];
static int nav;
void nx_warn(const char *que, int r, int v) {       /* cada aviso distinto, una vez, con donde salio la primera */
    int i;
    for (i = 0; i < nav; i++) if (av[i].que == que && av[i].r == r && av[i].v == v) { av[i].veces++; return; }
    if (nav == (int)(sizeof av / sizeof av[0])) return;
    av[nav].que = que; av[nav].r = r; av[nav].v = v; av[nav].veces = 1; av[nav].pc = N.cpu.pc; av[nav++].f = N.frame;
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
void t_mira(int on) { nx_on_instr = on ? mira : 0; nsaltos = 0; antes = 0x8000; }
int t_saltos(uint16_t **p) { *p = saltos[0]; return nsaltos; }
