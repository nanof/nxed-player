/* nucleo.c - el nucleo en una sola unidad de compilacion, para que el compilador integre los accesos a memoria. */
#include "z80.c"
#undef T
#undef R
#undef HL
#undef DE
#undef BC
#include "video.c"
#include "audio.c"
#include "next.c"
