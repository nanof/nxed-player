# NXED Player

**Juegos de ZX Spectrum Next en Windows y en cualquier navegador, cada uno en un solo fichero.**

[English version](README.md)

NXED Player toma un fichero `.nex` y lo convierte en:

| | |
|---|---|
| `juego.exe` | Windows 10 y 11 (64 bits). Doble clic y a jugar: sin instalar nada, unos 150 KB más el juego. |
| `juego-windows.zip` | El mismo `.exe` comprimido: el que conviene compartir o subir, porque navegadores y algunos antivirus desconfían de un `.exe` suelto. |
| `juego.html` | Cualquier navegador actual: Windows, Mac, Linux, Android, iPhone. Un solo fichero, funciona sin conexión y con mandos táctiles en el móvil. |
| `juego-itch.zip` | Opcional: la página lista para subirla a itch.io como juego HTML, con botón de descarga. |

![La demo en el reproductor](docs/img/demo.png)

Es un emulador pequeño escrito para esto, en C sin bibliotecas: el mismo código funciona nativo en Windows y como WebAssembly en el
navegador. **No** lleva ninguna ROM de Sinclair ni código de otros emuladores; trae una ROM propia ([rom.asm](rom.asm)) con las pocas rutinas
a las que suelen llamar los juegos y su propia letra.

Nació para publicar fuera de la Next los ports *Next Edition* de [teclasdegoma](https://teclasdegoma.itch.io), y ahora queda abierto para
quien quiera hacer lo mismo con sus juegos de Next.

## Qué es y qué no es

El reproductor emula **la parte de la Next que usan esos juegos**, no la máquina entera. De momento solo se ha probado con esos ports y la
demo de aquí. Un juego que sea un solo `.nex` y no use la tarjeta SD ni NextZXOS tiene buenas opciones; muchos otros no funcionarán.
No hace falta adivinarlo: antes de empaquetar, `pack.py` juega un rato con teclas al azar y se niega a empaquetar si el juego toca algo que el
reproductor no soporta, diciendo qué y dónde (ver [Revisar un juego](#revisar-un-juego)).

Soportado: CPU Z80N a todas las velocidades, pantalla ULA, Layer 2 (256×192, 320×256, 640×256), tilemap (40 y 80 columnas), 128 sprites por
hardware (con anclas y sprites relativos), paletas, ventanas de recorte, scroll, copper, zxnDMA en modo continuo, MMU y paginación de 128K,
tres chips AY (TurboSound) y el altavoz, teclado y joystick Kempston. Lista completa en [docs/hardware.md](docs/hardware.md) (en inglés).

No soportado: NextZXOS y esxDOS (ni ficheros ni `RST 8`), pantallas de carga en el `.nex`, juegos que cargan más datos del `.nex` mientras se
juega, BASIC, rutinas de la ROM de Sinclair distintas de las de [rom.asm](rom.asm), LoRes, modos Timex, ULA+, interrupciones de línea, los
DAC, ratón, contención de memoria y DMA en ráfaga con preescala.

## Para empezar

Hace falta **Python 3.11 o posterior**. Con el kit, nada más para empaquetar un juego.

1. Descarga el kit (`nxed-player-<versión>.zip`) de la página de Releases, cuando haya una publicada, y descomprímelo. Trae el motor ya compilado en `build/`.
   (O compílalo tú: ver [Compilar](#compilar).)
2. Pon un fichero de ajustes junto al juego, con el mismo nombre: `mijuego.nex` → `mijuego.toml` (ver [Ajustes](#ajustes)).
3. Ejecuta:

   ```
   python pack.py ruta/a/mijuego.nex
   ```

   Tras menos de un minuto de revisión tendrás `mijuego.exe` y `mijuego.html` en la misma carpeta.

Para probarlo antes con la demo de [example/](example) (una bola que se mueve sobre un cielo en Layer 2 y pita con el AY), ensámblala con
[sjasmplus](https://github.com/z00m128/sjasmplus) y empaquétala:

```
cd example
sjasmplus demo.asm
cd ..
python pack.py example/demo.nex
```

## Ajustes

Todo es opcional. Sin fichero de ajustes, las flechas y el mando solo hacen de joystick Kempston y el título es el nombre del fichero. Las
claves van en inglés; también valen las del formato anterior en castellano (`[mando]`, `izquierda`, `[textos]`, `controles`, `minutos`...).

```toml
[game]
title = "Mi juego"             # título de la ventana y de la página
id = "mi-juego"                # nombre de los ficheros y de la partida guardada (por defecto, el del .nex)
icon = "mijuego.ico"           # icono del .exe (por defecto, el de NXED); relativo a este fichero

[controls]                     # la tecla del Spectrum que pulsa cada dirección y botón
left = "O"
right = "P"
up = "Q"
down = "A"
fire = "SPACE"
fire2 = ""                     # segundo botón (B o X del mando); vacío = ninguno
start = "ENTER"                # botón START
start2 = ""                    # si empezar pide dos teclas, START pulsa esta justo después de `start`

[labels]                       # textos de la página
help = "Flechas u O P Q A para moverse, SPACE para disparar"   # en la pantalla de inicio
fire = "FIRE"                  # botones táctiles
fire2 = "FIRE 2"
toggle = "Symbol Shift"        # botón que pulsa SYMBOL SHIFT; "" lo oculta

[itch]                         # además, <id>-itch.zip para una página de itch.io
url = "https://tu.itch.io/mi-juego/purchase"
minutes = 2                    # a estos minutos de juego, un aviso pequeño ofrece la descarga (el juego no se para)
message = "Enjoying it? Download it and support the author if you like."

[check]
toggle = ""                    # tecla que check.py pulsa cada 30 segundos al revisar (juegos con cambio de modo)
```

Teclas: `SHIFT` (o `CAPS`), `Z X C V A S D F G Q W E R T 1 2 3 4 5 0 9 8 7 6 P O I U Y ENTER L K J H SPACE SYMBOL M N B`.

Las flechas, la cruceta táctil y el mando pulsan la tecla elegida **y** el joystick Kempston a la vez, así que valen para juegos que lean
cualquiera de los dos.

## Jugar

| | Windows (`.exe`) | Navegador (`.html`) |
|---|---|---|
| Symbol Shift | Tab, Ctrl o Y del mando | Tab, Ctrl, el botón o Y |
| Caps Shift / Delete | Mayúsculas / Retroceso | Mayúsculas / Retroceso |
| Guardar / cargar partida | F5 / F9 | botones |
| Pantalla completa | F11 o Alt+Intro (Esc sale) | botón |
| Llenar la ventana sin escala entera | F8 | solo, si no cabe a 2× |
| Filtro de imagen: CRT Scanlines, CRT Soft Scanlines, CRT TV, CRT PC Monitor, Sharp (llena la pantalla con todos los píxeles del mismo ancho), Scale2x (redondea las diagonales del pixel art) | F7 o botón derecho (se recuerda) | el menú de la barra (se recuerda) |
| Reiniciar / pausa | F12 / Pausa | botón / cambiar de ventana |
| Volumen / sonido mono | F3 / F4, o clic derecho (se recuerda) | los menús de la barra (se recuerda) |
| Borde alrededor de la pantalla, sí o no | F6 o clic derecho (se recuerda) | botón (se recuerda) |
| Las teclas del reproductor | F1 | F1 o Keys |

Hay una partida guardada por juego, en `%LOCALAPPDATA%\NXED` o en el almacén del navegador. Solo se carga en el mismo `.nex`: una versión
nueva del juego empieza de cero.

El `.exe` no va firmado: la primera vez que alguien abre uno descargado, Windows SmartScreen avisa («Más información» → «Ejecutar de todas
formas»). Firmarlo requiere un certificado de firma de código propio. Algún antivirus también puede
marcarlo (es un falso positivo: un programa sin firmar con el juego pegado al final); comparte el `-windows.zip` y, si pasa, envía el
fichero al fabricante del antivirus como falso positivo.

## Revisar un juego

```
python check.py ruta/a/mijuego.nex
```

Juega dos partidas de 4 minutos con teclas al azar (`pack.py` lo hace solo) y falla si el juego:

- llama a una rutina de la ROM que la ROM del reproductor no tiene,
- usa un registro, puerto, modo de vídeo o instrucción de la Next que el núcleo no conoce,
- no llega a jugar o se queda parado (la imagen deja de cambiar).

Dice qué ha visto, cuántas veces y la dirección y el fotograma de la primera. Deja capturas de cada partida en `build/check/`: míralas, porque
con teclas al azar rara vez se pasa de las primeras pantallas, y un juego con demostración puede parecer vivo sin haber empezado.

Qué hacer si falla:

- *calls a ROM routine that rom.asm does not have*: el juego usa la ROM de Sinclair. Escribe esa rutina en [rom.asm](rom.asm) (misma dirección
  de entrada, mismo comportamiento) y añádela a `ENTRADAS` en [rom.py](rom.py). Ver [docs/development.md](docs/development.md).
- *unsupported: ...*: enséñale eso al núcleo (en `core/`) o cambia el juego para que no lo use.
- *never gets going*: casi siempre, los `[controls]` no empiezan la partida; pon `start`/`start2`.

`--no-check` empaqueta de todos modos. En un equipo donde no se puede revisar (sin arnés ni compilador para hacerlo), `pack.py` avisa y sigue.

## Compilar

```
python build.py              # compila lo que se pueda en este equipo
python build.py kit          # dist/nxed-player-<versión>.zip, para quien no tenga compiladores
```

| Parte | Fichero | Necesita |
|---|---|---|
| ROM | `build/rom.bin` | [sjasmplus](https://github.com/z00m128/sjasmplus) |
| Motor de Windows | `build/player.exe` | Visual Studio 2022 o Build Tools, *Desarrollo para el escritorio con C++* |
| Motor del navegador | `build/core.wasm` | clang de [LLVM](https://github.com/llvm/llvm-project/releases) (reciente) con `wasm-ld` (no hace falta Emscripten) |
| Arnés de la revisión | `build/harness.dll` / `.so` / `.dylib` | MSVC en Windows; `cc`, `clang` o `gcc` en Linux y macOS |

Las herramientas se buscan en las variables `SJASMPLUS`, `CLANG` y `CC`, en el `PATH` o en sus carpetas de instalación habituales.
`pack.py` funciona donde funcione Python: en Linux o macOS escribe el mismo `.exe` (sin icono: Windows enseña el genérico) y el mismo `.html`.

Pruebas: `python -m pytest tests` (algunas se saltan si falta compilar alguna parte).

## Cómo funciona

- `core/` es el emulador: `z80.c` (Z80N), `video.c` (ULA, Layer 2, tilemap y sprites, dibujados por tramos de línea para que el copper y los
  cambios a mitad de pantalla salgan donde deben), `audio.c` (tres AY y el altavoz, filtrados a 48 kHz) y `next.c` (memoria, puertos,
  NextRegs, copper, DMA, interrupciones y el cargador de `.nex`). Sin biblioteca de C, así que el mismo código compila con MSVC y para WebAssembly.
- `windows/main.c` es la parte de Windows (GDI, WASAPI, XInput). El juego va pegado al final del `.exe`: ROM, `.nex` y un pie de 256 bytes con
  el título y los mandos.
- `web/page.html` es la parte del navegador: el WebAssembly, la ROM y el juego van dentro de la página, comprimidos y en base64; el sonido se
  programa con Web Audio y marca el ritmo.
- `check.py` y los guiones de `dev/` manejan el núcleo con `harness/`, una versión del núcleo con trazas que Python carga con ctypes.

Los comentarios del código están en castellano. Más en [docs/hardware.md](docs/hardware.md) y [docs/development.md](docs/development.md).

## Licencia

Ver [LICENSE](LICENSE). Los juegos que empaquetes son tuyos (o de sus autores): la licencia del reproductor no los cubre.
