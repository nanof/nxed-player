; rom.asm - rutinas de la ROM propia del reproductor. Escritas para esto: mismas entradas y mismo resultado que los servicios de la ROM
; del 48K que llaman los ports, con otro codigo. Solo estan las que usa algun juego empaquetado (pruebas/usa_rom.py dice cuales).
; rom.py la ensambla, rellena lo libre y anade las letras en $3C00.

; gasta unos 13 * B estados: las rutinas de aqui son mas cortas que las del Spectrum y los juegos cuentan con lo que tardaban
        macro   espera n
        ld      b, n
        djnz    $
        endm

LAST_KC equ $5C00       ; codigo de la ultima tecla vista por la interrupcion
LAST_K  equ $5C08
TVCOD   equ $5C0E       ; codigo de control a medias
TVARG   equ $5C0F       ; su primer parametro
CHARS   equ $5C36
FLAGS   equ $5C3B
TV_FLAG equ $5C3C       ; bit 0: pantalla de abajo
BORDCR  equ $5C48
STKEND  equ $5C65
DF_SZ   equ $5C6B
FRAMES  equ $5C78
UDG     equ $5C7B
TVPEND  equ $5C7F       ; $81 / $82: faltan 1 / 2 parametros (la ROM usa este byte para la impresora)
DF_CC   equ $5C84
S_POSN  equ $5C88       ; 33 - columna, 24 - fila
ATTR_P  equ $5C8D
MASK_P  equ $5C8E
ATTR_T  equ $5C8F
MASK_T  equ $5C90
P_FLAG  equ $5C91       ; bit 0 OVER, bit 2 INVERSE (los impares, los permanentes)
MEMBOT  equ $5C92

        org     $0000
        di
        jr      $

        org     $0008
        ret

        org     $0010
        jp      print

        org     $0018
        ret
        org     $0020
        ret
        org     $0028
        ret
        org     $0030
        ret

        org     $0038
        jp      isr

        org     $0066
        retn

        org     $028E
        jp      key_scan

        org     $03B5
        jp      beeper

        org     $03F8
        jp      beep

        org     $0D6B
        jp      cls

        org     $0E44
        jp      cl_line

        org     $203C
        jp      pr_string

        org     $15F2                   ; la misma letra que RST $10, sin pasar por el
        jp      print

        org     $1601
        jp      chan_open

        org     $229B
        jp      border

        org     $22B0                   ; tras la comprobacion de $22AA: A = fila ya contada desde arriba
        jp      pixel

        org     $2D2B
        jp      stack_bc

        org     $30A9
        jp      hl_por_de

        org     $3828                   ; ghosts-n-goblins cae aqui por un fallo del original ($67F9: ret con un AF en la pila) y la ROM vuelve
        ret

        org     $0400
; ---- interrupcion: FRAMES y teclado -----------------------------------------------------------------------------------------------
isr:    push    af
        push    hl
        ld      hl, (FRAMES)
        inc     hl
        ld      (FRAMES), hl
        ld      a, h
        or      l
        jr      nz, .teclas
        ld      hl, FRAMES + 2
        inc     (hl)
.teclas:
        push    bc
        push    de
        call    key_scan
        jr      nz, .fin
        espera  8
        ld      a, e
        ld      hl, LAST_KC
        ld      c, (hl)
        ld      (hl), a
        cp      40
        jr      nc, .fin                ; ninguna
        espera  24
        cp      c
        jr      z, .fin                 ; nada nuevo
        ld      c, a
        ld      b, 0
        ld      hl, letras
        add     hl, bc
        ld      a, (hl)
        or      a
        jr      z, .fin                 ; CAPS o SYMBOL solas
        cp      '0'
        jr      nz, .pon
        inc     d
        dec     d
        bit     5, d                    ; D = $27: CAPS + 0, borrar ($FF: sin CAPS)
        jr      z, .pon
        bit     7, d
        jr      nz, .pon
        ld      a, 12
.pon:   ld      (LAST_K), a
        ld      hl, FLAGS
        set     5, (hl)
.fin:   pop     de
        pop     bc
        pop     hl
        pop     af
        ei
        ret

letras: db      "bhy65tgvnju74rfcmki83edx", 0, "lo92wsz ", 13, "p01qa", 0

; ---- KEY-SCAN: E = tecla, D = CAPS ($27) o SYMBOL ($18) si acompana, $FF = nada; NZ si hay mas de las que se entienden ---------------
; codigo de una tecla = 8 * (4 - bit) + 7 - semifila
key_scan:
        ld      de, $FFFF
        ld      bc, $FEFE
        ld      l, $27                  ; codigo del bit 0 de la semifila
.fila:  in      a, (c)
        cpl
        and     $1F
        jr      z, .otra
        ld      h, a
        ld      a, l
.bit:   srl     h
        jr      nc, .no
        bit     7, e
        jr      z, .segunda
        ld      e, a
        jr      .no
.segunda:
        bit     7, d
        jr      z, .muchas
        ld      d, a
.no:    sub     8
        inc     h
        dec     h
        jr      nz, .bit
.otra:  dec     l
        rlc     b
        jr      c, .fila
        bit     7, d
        jr      nz, .bien               ; ninguna o una
        ld      a, e                    ; dos: el cambio, en D
        cp      $27
        jr      z, .cruza
        cp      $18
        jr      nz, .mira
        ld      a, d
        cp      $27
        jr      z, .mira
.cruza: ld      a, d
        ld      d, e
        ld      e, a
.mira:  ld      a, d
        cp      $27
        ret     z
        cp      $18
        ret
.bien:  xor     a
        ret
.muchas:
        or      1
        ret

; ---- BEEPER: DE + 1 ciclos de 8 * HL + 241 estados ---------------------------------------------------------------------------------
beeper: di
        push    ix
        ld      a, l
        cpl
        and     3
        ld      c, a
        ld      b, 0
        ld      ix, .resto
        add     ix, bc                  ; HL mod 4: un nop por unidad
        srl     l
        srl     l
        ld      a, (BORDCR)
        rrca
        rrca
        rrca
        and     7
        or      8
        jr      .cambia
.resto: nop
        nop
        nop
        ld      b, h
        ld      c, l
        inc     b
        inc     c
.gasta: dec     c
        jr      nz, .gasta              ; 16 estados: 4 unidades
        ld      c, 63
        dec     b
        jp      nz, .gasta
.cambia:
        xor     $10
        out     ($FE), a
        bit     4, a
        jr      nz, .medio
        ld      b, a
        ld      a, d
        or      e
        ld      a, b
        jr      z, .fin
        dec     de
        jp      (ix)
.medio: jp      .m1                     ; lo mismo que tarda la otra mitad
.m1:    ld      b, 0
        ld      b, 0
        jp      (ix)
.fin:   pop     ix
        ei
        ret

; ---- BEEP: de la pila del calculador, duracion (solo potencias de 2, como las pide abu-simbel) y tono entero en semitonos ---------------
beep:   ld      hl, 2190                ; la del Spectrum pasa 16 ms echando cuentas
.piensa:
        dec     hl
        ld      a, h
        or      l
        jr      nz, .piensa
        ld      hl, (STKEND)
        ld      de, -10
        add     hl, de
        ld      (STKEND), hl
        ld      c, (hl)                 ; exponente: 2^(C - 129) segundos
        ld      de, 7
        add     hl, de
        ld      a, (hl)                 ; tono, de -60 a 127
        add     a, 60
        ld      b, -1
.oct:   inc     b
        sub     12
        jr      nc, .oct
        add     a, 12                   ; B = octava desde la mas grave, A = nota
        add     a, a
        add     a, a
        ld      e, a
        ld      d, 0
        ld      hl, notas
        add     hl, de
        ld      e, (hl)
        inc     hl
        ld      d, (hl)                 ; frecuencia * 64
        inc     hl
        ld      a, (hl)
        inc     hl
        ld      h, (hl)
        ld      l, a                    ; periodo * 32 en la octava mas grave
        push    de
        ld      a, b
        add     a, c
        ld      c, a                    ; octava + exponente
        inc     b
        dec     b
        jr      z, .ya
.baja:  srl     h
        rr      l
        djnz    .baja
        jr      nc, .ya
        inc     hl
.ya:    ld      de, -30
        add     hl, de
        pop     de                      ; ciclos = frecuencia * 64 * 2^(C - 140)
        ld      a, 140
        sub     c
        jr      z, .suena
        jr      c, .sube
        cp      16
        ret     nc                      ; ni un ciclo
        ld      b, a
.corta: srl     d
        rr      e
        djnz    .corta
        jr      .suena
.sube:  neg
        ld      b, a
.alarga:
        sla     e
        rl      d
        jr      c, .tope
        djnz    .alarga
        jr      .suena
.tope:  ld      de, $FFFF
.suena: ld      a, d
        or      e
        ret     z
        dec     de
        jp      beeper

; por nota, del do al si: frecuencia * 64 en la octava central y 437500 / frecuencia * 32
notas:
        lua allpass
        for n = 0, 11 do
            local f = 440 * 2 ^ ((n - 9) / 12)
            sj.add_word(math.floor(f * 64 + 0.5))
            sj.add_word(math.floor(437500 / f * 32 + 0.5))
        end
        endlua

; ---- STACK-BC: BC, positivo, a la pila del calculador ------------------------------------------------------------------------------
stack_bc:
        espera  50
        ld      hl, (STKEND)
        xor     a
        ld      (hl), a
        inc     hl
        ld      (hl), a
        inc     hl
        ld      (hl), c
        inc     hl
        ld      (hl), b
        inc     hl
        ld      (hl), a
        inc     hl
        ld      (STKEND), hl
        ret

; ---- HL = HL * DE, sin signo. Conserva BC y DE; acarreo si no cabe en 16 bits (HL no vale) ----------------------------------------------
hl_por_de:
        push    bc
        push    de
        espera  23
        ld      b, h
        ld      c, l
        ld      hl, 0
.bit:   srl     b                       ; del bit 0 de BC hacia arriba, con DE doblandose
        rr      c
        jr      nc, .no
        add     hl, de
        jr      c, .fin
.no:    ld      a, b
        or      c
        jr      z, .fin
        sla     e
        rl      d
        jr      nc, .bit
.fin:   pop     de
        pop     bc
        ret

; ---- direccion de pantalla de un pixel: A = fila (0-191, desde arriba), C = columna. HL = direccion, A = bit (0 = el de la izquierda), B = fila
pixel:  push    de
        ld      d, a
        ld      e, c
        db      $ED, $94                ; PIXELAD
        pop     de
        ld      b, 2                    ; lo que tarda la del Spectrum: ver dev/rom_timing.py
        djnz    $
        ld      b, 0
        nop
        ld      b, a
        ld      a, c
        and     7
        ret

; ---- BORDER: A = color; tambien el atributo de las dos lineas de abajo ---------------------------------------------------------------
border: out     ($FE), a
        add     a, a
        add     a, a
        add     a, a
        bit     5, a
        jr      nz, .clara
        or      7                       ; papel oscuro: tinta blanca
.clara: ld      (BORDCR), a
        ret

; ---- CHAN-OPEN: 0 y 1, pantalla de abajo; 2, la de arriba; y colores permanentes a los temporales ----------------------------------------
chan_open:
        espera  23
        ld      hl, TV_FLAG
        set     0, (hl)
        cp      2
        jr      c, temps
        res     0, (hl)
temps:  ld      hl, (ATTR_P)            ; L = ATTR_P, H = MASK_P
        ld      a, (TV_FLAG)
        rrca
        jr      nc, .arriba
        ld      a, (BORDCR)
        ld      l, a
        ld      h, 0
.arriba:
        ld      (ATTR_T), hl
        ld      hl, P_FLAG
        ld      a, (hl)
        and     $AA
        ld      (hl), a
        rrca
        or      (hl)
        ld      (hl), a
        ret

; ---- CLS ---------------------------------------------------------------------------------------------------------------------------
cls:    ld      hl, TV_FLAG
        res     0, (hl)
        call    temps
        ld      hl, $4000
        ld      de, $4001
        ld      bc, $17FF
        ld      (hl), l
        ldir
        inc     hl
        inc     de
        ld      a, (ATTR_P)
        ld      (hl), a
        ld      bc, 22 * 32 - 1
        ldir
        inc     hl
        inc     de
        ld      a, (BORDCR)
        ld      (hl), a
        ld      bc, 2 * 32 - 1
        ldir
        ld      a, 6
.lenta: espera  250
        dec     a
        jr      nz, .lenta
        ld      a, 2
        ld      (DF_SZ), a
        ld      hl, $1821
        ld      (S_POSN), hl
        ld      hl, $4000
        ld      (DF_CC), hl
        ret

; ---- CL-LINE: borra las B lineas de abajo de la pantalla (1-24); colores de ATTR_P, o de BORDCR con la pantalla de abajo --------------
cl_line:
        ld      a, b
        or      a
        ret     z
        ld      a, 24
        sub     b
        ld      c, a                    ; primera linea
        push    bc
.lin:   ld      a, c
        and     $18
        or      $40
        ld      h, a
        ld      a, c
        rrca
        rrca
        rrca
        and     $E0
        ld      l, a
        ld      d, 8
.fila:  push    hl
        ld      b, 32
.byt:   ld      (hl), 0
        inc     l
        djnz    .byt
        pop     hl
        inc     h
        dec     d
        jr      nz, .fila
        inc     c
        ld      a, c
        cp      24
        jr      c, .lin
        pop     bc
        ld      l, c
        ld      h, 0
        add     hl, hl
        add     hl, hl
        add     hl, hl
        add     hl, hl
        add     hl, hl
        ld      de, $5800
        add     hl, de
        ld      a, (TV_FLAG)
        rrca
        ld      a, (ATTR_P)
        jr      nc, .color
        ld      a, (BORDCR)
.color: ld      c, b
.at:    ld      b, 32
.ab:    ld      (hl), a
        inc     hl
        djnz    .ab
        dec     c
        jr      nz, .at
        ret

; ---- PR-STRING: BC letras desde DE, con RST $10 ---------------------------------------------------------------------------------------
pr_string:
        ld      a, b
        or      c
        dec     bc
        ret     z
        ld      a, (de)
        inc     de
        rst     $10
        jr      pr_string

; ---- RST $10: escribe A en la pantalla de arriba. Conserva BC, DE y HL ---------------------------------------------------------------
print:  push    hl
        push    de
        push    bc
        call    .uno
        pop     bc
        pop     de
        pop     hl
        ret
.uno:   ld      c, a
        ld      hl, TVPEND
        ld      a, (hl)
        cp      $81
        jp      z, ultimo
        cp      $82
        jp      z, primero
        ld      a, c
        cp      32
        jr      c, control
        cp      $80
        jr      c, .letra
        cp      $90
        jr      c, bloque
        sub     $90
        cp      21
        jr      nc, .raro
        ld      de, (UDG)
        jr      .forma
.raro:  ld      a, '?'                  ; palabras del BASIC: ningun juego las escribe
.letra: ld      de, (CHARS)
.forma: ld      l, a
        ld      h, 0
        add     hl, hl
        add     hl, hl
        add     hl, hl
        add     hl, de
        jp      dibuja

bloque: ld      hl, MEMBOT              ; cuatro cuartos: bit 0 arriba derecha, 1 arriba izquierda, 2 y 3 abajo
        call    .mitad
        call    .mitad
        ld      hl, MEMBOT
        jp      dibuja
.mitad: ld      e, 0
        rr      c
        jr      nc, .d
        ld      e, $0F
.d:     rr      c
        jr      nc, .i
        ld      a, e
        or      $F0
        ld      e, a
.i:     ld      b, 4
.f:     ld      (hl), e
        inc     hl
        djnz    .f
        ret

control:
        espera  13
        ld      de, (S_POSN)            ; E = 33 - columna, D = 24 - fila
        cp      13
        jr      z, .linea
        cp      8
        jr      z, .atras
        cp      9
        jr      z, .avanza
        cp      16
        ret     c
        cp      24
        ret     nc
        ld      (TVCOD), a
        ld      (hl), $81
        cp      22
        ret     c
        ld      (hl), $82
        ret
.linea: espera  62
        ld      e, 33
        dec     d
        jr      nz, .pos
        inc     d
        jr      .pos
.atras: ld      a, e
        cp      33
        ret     nc
        inc     e
        jr      .pos
.avanza:
        dec     e
        ret     z
.pos:   ld      (S_POSN), de
        ret

primero:
        ld      (hl), $81
        ld      a, c
        ld      (TVARG), a
        ret

ultimo: ld      (hl), 0
        ld      a, (TVCOD)
        ld      hl, ATTR_T
        cp      16
        jr      z, .tinta
        cp      17
        jr      z, .papel
        cp      18
        ld      de, $0780               ; D = giros a la izquierda, E = bits
        jr      z, .campo
        cp      19
        ld      de, $0640
        jr      z, .campo
        cp      20
        ld      de, $04FB               ; INVERSE: bit 2 de P_FLAG
        jr      z, .bandera
        cp      21
        ld      de, $01FE               ; OVER: bit 0
        jr      z, .bandera
        cp      22
        jr      z, .at
        ld      a, (TVARG)              ; TAB: espacios hasta esa columna
        and     31
        ld      e, a
.tab:   ld      a, (S_POSN)
        neg
        add     a, 33
        and     31
        cp      e
        ret     z
        push    de
        ld      a, ' '
        rst     $10
        pop     de
        jr      .tab
.at:    espera  24
        ld      a, 33
        sub     c
        ld      l, a
        ld      a, (TVARG)
        neg
        add     a, 24
        ld      h, a
        ld      (S_POSN), hl
        ret
.tinta: ld      de, $0007
        jr      .campo
.papel: ld      de, $0338
.campo: espera  17
        ld      a, c                    ; HL -> ATTR_T y detras MASK_T
        cp      8
        jr      z, .transparente
        ret     nc                      ; 9, contraste: no se usa
        inc     d
.gira:  dec     d
        jr      z, .mete
        add     a, a
        jr      .gira
.mete:  xor     (hl)
        and     e
        xor     (hl)
        ld      (hl), a
        inc     hl
        ld      a, e
        cpl
        and     (hl)
        ld      (hl), a
        ret
.transparente:
        inc     hl
        ld      a, e
        or      (hl)
        ld      (hl), a
        ret
.bandera:
        inc     hl
        inc     hl
        ld      a, (hl)
        and     e
        rr      c
        jr      nc, .b0
        or      d
.b0:    ld      (hl), a
        ret

; HL = 8 bytes: los dibuja en la posicion de escritura, con su atributo, y avanza
dibuja: espera  55
        ld      bc, (S_POSN)
        dec     c
        jr      nz, .cabe
        ld      c, 32                   ; la linea estaba llena: a la siguiente
        dec     b
        jr      nz, .cabe
        inc     b
.cabe:  ld      (S_POSN), bc            ; ya avanzada
        ld      a, 32
        sub     c
        ld      e, a                    ; columna
        ld      a, 24
        sub     b
        ld      c, a                    ; fila
        and     $18
        or      $40
        ld      d, a
        ld      a, c
        rrca
        rrca
        rrca
        and     $E0
        or      e
        ld      e, a
        push    de
        ld      a, (P_FLAG)
        ld      c, a
        ld      b, 8
.fila:  ld      a, (hl)
        bit     2, c
        jr      z, .sin_inv
        cpl
.sin_inv:
        bit     0, c
        jr      z, .sin_over
        ex      de, hl
        xor     (hl)
        ex      de, hl
.sin_over:
        ld      (de), a
        inc     hl
        inc     d
        djnz    .fila
        pop     hl
        push    hl
        ld      a, h
        rrca
        rrca
        rrca
        and     3
        or      $58
        ld      h, a
        ld      de, (ATTR_T)            ; E = color, D = bits que se quedan
        ld      a, e
        xor     (hl)
        ld      e, a
        ld      a, d
        cpl
        and     e
        xor     (hl)
        ld      (hl), a
        pop     hl
        inc     hl
        ld      (DF_CC), hl
        ret
fin:
        assert  fin <= $0D6B
