/* next.h - nucleo del reproductor: la parte de una ZX Spectrum Next que usan los ports Next Edition de teclasdegoma.
   C sin libreria estandar: el mismo codigo compila con MSVC (Windows) y con clang para WebAssembly (navegador). */
#ifndef NX_NEXT_H
#define NX_NEXT_H
#include <stdint.h>

#define NX_W 320                /* 256x192 mas 32 pixeles de borde por lado */
#define NX_H 256
#define NX_RATE 48000
#define NX_PAGES 224            /* paginas de 8K de RAM */
#define NX_MAX_SAMPLES 2048     /* muestras estereo por fotograma, como mucho */

void nx_reset(void);
void nx_set_rom(const uint8_t *rom);                /* 16K */
int  nx_load(const uint8_t *nex, uint32_t len);     /* 0 = bien */
void nx_key(int row, int bit, int down);            /* fila 0 = CAPS..V ... 7 = SPACE..B; bit 0 = la de fuera */
void nx_keys_clear(void);
void nx_joy(int bits);                              /* Kempston: 1 der, 2 izq, 4 abajo, 8 arriba, 16 fuego */
void nx_frame(void);                                /* un fotograma de video */
uint32_t *nx_pixels(void);                          /* NX_W x NX_H, bytes R G B A */
int16_t *nx_audio(void);                            /* muestras estereo del ultimo fotograma */
int nx_audio_count(void);
uint8_t *nx_state(void);                            /* estado entero: copiarlo es guardar la partida */
uint32_t nx_state_size(void);
double nx_fps(void);

typedef struct {
    uint16_t pc, sp, ix, iy, wz;
    uint8_t a, f, b, c, d, e, h, l;
    uint8_t a2, f2, b2, c2, d2, e2, h2, l2;
    uint8_t i, r, r7, im, iff1, iff2, halted, ei_wait;
} Cpu;

typedef struct {
    uint8_t reg[16], sel;
    uint16_t cnt[3], ncnt, ecnt;
    uint8_t out[3], nout, estep, ehold, eattack, evol;
    uint32_t lfsr;
} Ay;

typedef struct {
    Cpu cpu;
    int32_t t;                  /* ciclos de 28 MHz desde la interrupcion de este fotograma */
    int32_t mult;               /* ciclos de 28 MHz por estado T: 8, 4, 2, 1 */
    int32_t line_cyc, lines, frame_cyc, row, row_x;
    uint32_t frame;
    uint8_t wait28, pal44, pal44_first;
    uint8_t mmu[8], p7ffd, p1ffd, pdffd;
    uint8_t l2port, l2off;
    uint8_t nr[256], nrsel;
    uint8_t clip[4][4], clipi[4];       /* Layer 2, sprites, ULA, tilemap */
    uint16_t pal[8][256];               /* RGB de 9 bits; bit 15 = prioridad de Layer 2 */
    uint8_t border, fe;
    uint8_t keys[8], joy;
    uint8_t spr_attr[128][5], spr_pat[16384];
    uint8_t spr_idx, spr_byte, spr_nr; uint16_t spr_pidx;
    uint8_t cop[2048], cop_mode; uint16_t cop_wr, cop_pc; int32_t cop_t;
    uint8_t im2_pend;
    uint8_t int_nmi;            /* tras el menu NMI: la IM 2 de la Next solo cada int_nmi fotogramas (255: ninguna) hasta escribir NR $C0 */
    uint16_t dma_a, dma_b, dma_len, dma_ra, dma_rb;
    uint8_t dma_dir, dma_ma, dma_mb, dma_ca, dma_cb, dma_follow[8], dma_nf, dma_if;
    Ay ay[3]; uint8_t aysel, aypan[3];
    int32_t au_t, au_beep_t, au_beep_acc, au_beep_lvl, au_hp;
    uint32_t au_phase; float au_hist[2][64], dcl, dcr, dclx, dcrx;
    uint8_t ram[NX_PAGES * 8192];
} Next;

extern Next N;
extern uint8_t nx_rom[16384];

/* For the tests and the harness: what was run and read from the ROM, what the core cannot do, and the debugging hooks (harness.c). */
#ifdef NX_TRACE
extern uint8_t nx_rom_exec[16384], nx_rom_read[16384];
extern void (*nx_on_instr)(void);
extern void (*nx_on_int)(uint16_t pc);              /* on entering an interrupt, with the interrupted PC */
extern void (*nx_on_pal)(int pal, int idx);         /* on writing a palette entry (pal 0-7) */
extern int nx_wr_l2;                                /* the watched write goes to Layer 2 through the port $123B window */
extern uint8_t nx_layers;                           /* layers drawn: 1 ULA, 2 Layer 2, 4 sprites, 8 tilemap (15, all) */
void nx_warn(const char *what, int r, int v);       /* r = register, port or command; v = value */
/* Debugging hooks (harness.c): with nx_hooks at 0 the core checks nothing else. */
#define NX_HOOK_PC 1            /* PC breakpoints */
#define NX_HOOK_WRITE 2         /* memory write watches */
#define NX_HOOK_READ 4          /* read watches */
#define NX_HOOK_PORT 8          /* IN and OUT to a port */
#define NX_HOOK_HALT 16         /* HALT with interrupts off */
#define NX_HOOK_WARN 32         /* a new nx_warn warning */
extern uint8_t nx_hooks;
extern uint8_t nx_mode, nx_draw, nx_sound;          /* nx_mode (bit 0 draw, bit 1 sound) goes to the other two as each frame starts */
extern uint16_t nx_pc0;                             /* PC of the instruction being run */
typedef struct { int32_t line, cop0, done, cop_done, inside; } NxLoop;
extern NxLoop nx_loop;                              /* what nx_frame carries from one stretch to the next: it can stop and go on */
int  nx_frame_until(void);                          /* goes on with the frame: 0 = finished; otherwise the reason it stopped */
void nx_on_access(int kind, uint16_t a, uint8_t v); /* harness.c: 2 write, 3 read, 4 IN, 5 OUT */
int  nx_check_stop(void);                           /* harness.c: after each instruction, if there are hooks; the reason or 0 */
void nx_audio_set(int n);                           /* how many samples nx_audio() holds (to load a state) */
#else
#define nx_warn(what, r, v) ((void)0)
#endif

/* uso interno entre z80.c, video.c, audio.c y next.c */
uint8_t nx_rd(uint16_t a);
void nx_wr(uint16_t a, uint8_t v);
uint8_t nx_in(uint16_t p);
void nx_out(uint16_t p, uint8_t v);
void nx_nextreg(uint8_t r, uint8_t v);
void nx_step(void);
int nx_interrupt(uint8_t vector);
void nx_video_to(int32_t t);
void nx_video_reset(void);
void nx_video_frame(void);
void nx_audio_reset(void);
void nx_audio_to(int32_t t);
void nx_audio_frame(void);
void nx_ay_write(uint8_t v);
void nx_beeper(int lvl);
#endif
