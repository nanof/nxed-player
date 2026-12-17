; demo.asm - a tiny ZX Spectrum Next program to try NXED Player: a ball (hardware sprite) over a Layer 2 sky,
; moved with Q A O P, the arrows or a gamepad, that beeps on the AY with SPACE. Text drawn with the font of the ROM.
;
;   sjasmplus --zxnext example/demo.asm        -> example/demo.nex
;   python pack.py example/demo.nex            -> example/demo.exe and example/demo.html
;
; Una demo minima para probar el reproductor: sprite, Layer 2, AY, teclado, Kempston y la letra de la ROM.

        device  zxspectrumnext
        opt     --zxnext

L2_PAGINA   equ 18              ; Layer 2 en el banco 9 de 16K = paginas de 8K 18 a 23
TRANSP      equ $E3             ; color transparente de sprites y Layer 2
BLANCO      equ $FF
AMARILLO    equ $FC

        org     $8000
inicio: di
        ld      sp, $BFF0
        nextreg $07, 0          ; 3,5 MHz, como un Spectrum
        nextreg $12, L2_PAGINA / 2
        nextreg $15, %00000001  ; sprites visibles; orden sprites, Layer 2, ULA
        nextreg $4B, TRANSP
        xor     a
        out     ($FE), a        ; borde negro
        call    fondo
        ld      hl, titulo
        ld      de, 16 << 8 | 64        ; y = 16, x = 64
        ld      c, BLANCO
        call    texto
        ld      hl, ayuda1
        ld      de, 160 << 8 | 24
        ld      c, AMARILLO
        call    texto
        ld      hl, ayuda2
        ld      de, 172 << 8 | 24
        ld      c, AMARILLO
        call    texto
        nextreg $56, 0          ; vuelve el banco 0 a $C000
        ld      a, 2
        ld      bc, $123B
        out     (c), a          ; Layer 2 visible
        xor     a               ; patron 0 de los sprites: la bola
        ld      bc, $303B
        out     (c), a
        ld      hl, bola
        ld      bc, $005B       ; B = 0: 256 bytes
        otir
        im      1               ; la interrupcion de la ROM cuenta los fotogramas

bucle:  ei
        halt
        call    sprite
        call    teclas
        ld      b, a
        call    mueve
        call    sonido
        jr      bucle

; teclas: A = lo pulsado, como el Kempston: 1 derecha, 2 izquierda, 4 abajo, 8 arriba, 16 fuego
teclas: in      a, ($1F)        ; joystick Kempston (las flechas y el mando del reproductor)
        and     $1F
        ld      c, a
        ld      a, $DF          ; P O I U Y
        in      a, ($FE)
        rra
        jr      c, .no_p
        set     0, c
.no_p:  rra
        jr      c, .no_o
        set     1, c
.no_o:  ld      a, $FD          ; A S D F G
        in      a, ($FE)
        rra
        jr      c, .no_a
        set     2, c
.no_a:  ld      a, $FB          ; Q W E R T
        in      a, ($FE)
        rra
        jr      c, .no_q
        set     3, c
.no_q:  ld      a, $7F          ; SPACE SYMBOL M N B
        in      a, ($FE)
        rra
        jr      c, .no_sp
        set     4, c
.no_sp: ld      a, c
        ret

; mueve: B = teclas. Coordenadas de sprite: (32, 32) es la esquina de arriba a la izquierda de la pantalla
mueve:  ld      hl, (bx)
        bit     0, b
        jr      z, .izq
        ld      de, 32 + 256 - 16 - 1
        or      a
        sbc     hl, de
        add     hl, de
        jr      nc, .izq
        inc     hl
        inc     hl
.izq:   bit     1, b
        jr      z, .x
        ld      de, 32 + 2
        or      a
        sbc     hl, de
        add     hl, de
        jr      c, .x
        dec     hl
        dec     hl
.x:     ld      (bx), hl
        ld      a, (by)
        bit     2, b
        jr      z, .arr
        cp      32 + 192 - 16 - 1
        jr      nc, .arr
        add     a, 2
.arr:   bit     3, b
        jr      z, .y
        cp      32 + 2
        jr      c, .y
        sub     2
.y:     ld      (by), a
        ret

; sprite: el sprite 0 en (bx, by) con el patron 0
sprite: xor     a
        ld      bc, $303B
        out     (c), a
        ld      hl, (bx)
        ld      a, l
        out     ($57), a        ; X
        ld      a, (by)
        out     ($57), a        ; Y
        ld      a, h
        and     1
        out     ($57), a        ; bit 8 de X
        ld      a, $80
        out     ($57), a        ; visible, patron 0
        ret

; sonido: al pulsar fuego, un pitido en el canal A del AY (mas agudo cuanto mas a la derecha) y otro color de borde
sonido: ld      a, b
        and     16
        ld      hl, antes
        ld      c, (hl)
        ld      (hl), a
        jr      z, .cuenta
        cp      c
        jr      z, .cuenta      ; sigue pulsado: nada nuevo
        ld      a, (borde)
        inc     a
        and     7
        ld      (borde), a
        out     ($FE), a
        ld      a, 7
        ld      e, %00111110    ; mezclador: solo tono en A
        call    ay
        ld      a, (bx)
        cpl
        ld      e, a
        xor     a               ; periodo: $100 + (255 - x)
        call    ay
        ld      a, 1
        ld      e, 1
        call    ay
        ld      a, 8
        ld      e, 15           ; volumen
        call    ay
        ld      a, 10
        ld      (pito), a
        ret
.cuenta:
        ld      hl, pito
        ld      a, (hl)
        or      a
        ret     z
        dec     (hl)
        ret     nz
        ld      a, 8
        ld      e, 0            ; silencio
; ay: registro A = E
ay:     ld      bc, $FFFD
        out     (c), a
        ld      b, $BF
        out     (c), e
        ret

; fondo: el cielo en Layer 2, 24 bandas de 8 lineas, 4 por pagina de 8K
fondo:  ld      ix, cielo
        ld      a, L2_PAGINA
.pagina:
        nextreg $56, a
        push    af
        ld      hl, $C000
        ld      b, 4
.banda: push    bc
        ld      a, (ix + 0)
        inc     ix
        ld      (hl), a
        ld      d, h
        ld      e, l
        inc     de
        ld      bc, 8 * 256 - 1
        ldir
        inc     hl
        pop     bc
        djnz    .banda
        pop     af
        inc     a
        cp      L2_PAGINA + 6
        jr      nz, .pagina
        ret

; texto: HL = cadena acabada en 0, D = y (multiplo de 8), E = x, C = color. Deja paginado Layer 2 en $C000
texto:  ld      a, (hl)
        or      a
        ret     z
        inc     hl
        push    hl
        push    de
        ld      l, a            ; la letra en la ROM: $3C00 + codigo * 8
        ld      h, 0
        add     hl, hl
        add     hl, hl
        add     hl, hl
        ld      a, h
        add     a, $3C
        ld      h, a
        ld      a, d            ; pagina de Layer 2 de la fila: 18 + y / 32
        rlca
        rlca
        rlca
        and     7
        add     a, L2_PAGINA
        nextreg $56, a
        ld      a, d
        and     31
        or      $C0
        ld      d, a            ; DE = esquina de la letra
        ld      b, 8
.fila:  push    bc
        push    de
        ld      a, (hl)
        inc     hl
        push    hl
        ld      h, a
        ld      b, 8
.punto: sla     h
        jr      nc, .vacio
        ld      a, c
        ld      (de), a
.vacio: inc     e
        djnz    .punto
        pop     hl
        pop     de
        inc     d               ; linea siguiente: +256
        pop     bc
        djnz    .fila
        pop     de
        ld      a, e
        add     a, 8
        ld      e, a
        pop     hl
        jr      texto

titulo: db      "NXED PLAYER DEMO", 0
ayuda1: db      "Q A O P, arrows or gamepad", 0
ayuda2: db      "SPACE or fire: beep", 0

bx:     dw      32 + 120
by:     db      32 + 88
antes:  db      0
pito:   db      0
borde:  db      0

; RRRGGGBB, de arriba abajo; ninguno puede ser TRANSP
cielo:  db      $01, $01, $02, $02, $02, $03, $03, $07, $07, $0B, $2B, $2F
        db      $4F, $6F, $6F, $8F, $AF, $D3, $F3, $F7
        db      $0C, $08, $04, $04

bola:   db      $E3, $E3, $E3, $E3, $E3, $E3, $E3, $00, $00, $E3, $E3, $E3, $E3, $E3, $E3, $E3
        db      $E3, $E3, $E3, $E3, $00, $00, $00, $F4, $EC, $00, $00, $00, $E3, $E3, $E3, $E3
        db      $E3, $E3, $E3, $00, $FC, $FC, $FC, $F4, $F4, $EC, $EC, $E0, $00, $E3, $E3, $E3
        db      $E3, $E3, $00, $FC, $FC, $FC, $FC, $FC, $F4, $F4, $EC, $EC, $E0, $00, $E3, $E3
        db      $E3, $00, $FC, $FC, $FF, $FF, $FF, $FC, $FC, $F4, $EC, $EC, $E0, $A0, $00, $E3
        db      $E3, $00, $FC, $FC, $FF, $FF, $FF, $FC, $FC, $F4, $EC, $EC, $E0, $A0, $00, $E3
        db      $E3, $00, $FC, $FC, $FF, $FF, $FF, $FC, $FC, $F4, $EC, $EC, $E0, $A0, $00, $E3
        db      $00, $F4, $F4, $FC, $FC, $FC, $FC, $FC, $F4, $F4, $EC, $EC, $E0, $A0, $A0, $00
        db      $00, $EC, $F4, $F4, $FC, $FC, $FC, $F4, $F4, $EC, $EC, $E0, $E0, $A0, $A0, $00
        db      $E3, $00, $EC, $F4, $F4, $F4, $F4, $F4, $EC, $EC, $E0, $E0, $A0, $A0, $00, $E3
        db      $E3, $00, $EC, $EC, $EC, $EC, $EC, $EC, $EC, $E0, $E0, $E0, $A0, $A0, $00, $E3
        db      $E3, $00, $E0, $EC, $EC, $EC, $EC, $EC, $E0, $E0, $E0, $A0, $A0, $80, $00, $E3
        db      $E3, $E3, $00, $E0, $E0, $E0, $E0, $E0, $E0, $A0, $A0, $A0, $80, $00, $E3, $E3
        db      $E3, $E3, $E3, $00, $A0, $A0, $A0, $A0, $A0, $A0, $A0, $80, $00, $E3, $E3, $E3
        db      $E3, $E3, $E3, $E3, $00, $00, $00, $A0, $A0, $00, $00, $00, $E3, $E3, $E3, $E3
        db      $E3, $E3, $E3, $E3, $E3, $E3, $E3, $00, $00, $E3, $E3, $E3, $E3, $E3, $E3, $E3

        savenex open "demo.nex", inicio, $BFF0
        savenex core 3, 0, 0
        savenex cfg 0           ; borde negro
        savenex auto
        savenex close
