<p align="center"><img src="../../packaging/linux/io.github.Keyaku.OpenGroove.svg" alt="OpenGroove" width="128"></p>

<div align="center">

🇬🇧 [English](../../README.md) · 🇫🇷 [Français](README.fr.md) · 🇩🇪 [Deutsch](README.de.md) · 🇮🇹 [Italiano](README.it.md) · 🇪🇸 **Español** · 🇯🇵 [日本語](README.ja.md)

</div>

# OpenGroove

Un motor de código abierto para **Bust a Groove**, el juego de duelos de baile de PlayStation de 1998 (*Bust A Move* en Japón). Ejecuta el juego desde tu propio disco en un ordenador o un móvil actual, lo más fiel posible al original, con los ajustes de un juego de PC por encima.

[![Disponible en GitHub](https://img.shields.io/badge/Disponible_en-GitHub-181717?style=for-the-badge&logo=github)](https://github.com/Keyaku/OpenGroove/releases/latest)
[![Disponible en Obtainium](https://img.shields.io/badge/Disponible_en-Obtainium-6750a4?style=for-the-badge&logo=android&logoColor=white)](https://apps.obtainium.imranr.dev/redirect?r=obtainium://add/https://github.com/Keyaku/OpenGroove)
[![Flatpak](https://img.shields.io/badge/Linux-Flatpak-4a90d9?style=for-the-badge&logo=flatpak&logoColor=white)](https://github.com/Keyaku/OpenGroove/releases/latest)

> **OpenGroove no contiene datos del juego.** Necesitas tu propia copia del disco original. Salvo las pocas capturas de esta página, nada que provenga del juego está en este repositorio ni en sus descargas.
>
> OpenGroove no está afiliado a los titulares de los derechos del juego ni cuenta con su respaldo. «Bust a Groove» es su marca registrada.

## Contenido

- [Características](#características)
- [Capturas](#capturas)
- [Discos compatibles](#discos-compatibles)
- [Requisitos del sistema](#requisitos-del-sistema)
- [Versiones para otro hardware](#versiones-para-otro-hardware)
- [Primeros pasos](#primeros-pasos)
- [Controles](#controles)
- [Problemas y preguntas](#problemas-y-preguntas)
- [Compilarlo tú mismo](#compilarlo-tú-mismo)
- [La investigación detrás del motor](#la-investigación-detrás-del-motor)
- [Contribuir](#contribuir)
- [Licencia](#licencia)

## Características

OpenGroove es un motor nuevo escrito a partir del estudio del original. Lee los archivos del juego desde una copia de tu disco y los reproduce como lo hacía la PlayStation.

- **El juego completo**: la introducción, el modo para un jugador, el versus, la práctica, Dance View, los finales y los créditos, con la puntuación, los rivales, la cámara, la música y los sonidos del original.
- **Tres ediciones**: europea, estadounidense y japonesa, cada una con su propia velocidad y su propia disposición de pantalla. Inglés, francés, alemán, italiano y español en los discos europeo y estadounidense.
- **El aspecto original por defecto**: la resolución de la consola, píxeles nítidos y el tramado de color. Ajustes para resoluciones más altas, pantalla panorámica, una proyección más estable y más fotogramas por segundo.
- **Tres renderizadores**: software, OpenGL y Vulkan, con efectos de shader opcionales (cel shading, un televisor de tubo). El renderizador por software está oculto por defecto, ya que consume mucha CPU, sobre todo al aumentar la resolución. Los renderizadores por hardware están programados para dejar todo el trabajo posible a la GPU.
- **Hecho para portarse**: una capa de plataforma mantiene las diferencias de cada máquina fuera del motor y permite dibujar en chips gráficos sin shaders. Hay una versión para PSP en desarrollo ([Versiones para otro hardware](#versiones-para-otro-hardware)).
- **Cualquier control**: teclado, ratón, pantalla táctil y mandos, con los iconos de botones correspondientes y reasignación casi completa.
- **Resaltado al pulsar**: una opción inspirada en Bust a Groove 2 atenúa los pasos ya introducidos, para que destaquen los que faltan.
- **Seis ranuras de guardado**, con guardado automático.
- **Dos dispositivos, un duelo (beta)**: versus entre dos dispositivos por Bluetooth, la red local o internet, entre amigos y sin servidor ([Netplay](../manual/netplay.md)). Solo se ha probado en parte: habrá errores; avísanos si los encuentras.
- **RetroAchievements (beta)**: los logros del sitio para el juego, conseguidos en tu propia cuenta en modo casual ([RetroAchievements](../manual/retroachievements.md)). Por ahora solo con el disco americano: el sitio aún no tiene un conjunto enlazado al disco europeo ni al japonés. Linux, Android, Windows, macOS e iOS; aún sin probar en los dos últimos.
- **Mods**: bailarines y escenarios propios, modelos glTF, traducciones y scripts en Lua.

## Capturas

El juego original de PlayStation en el emulador pcsx-redux (izquierda) frente a OpenGroove con gráficos de mayor fidelidad (derecha), en el mismo instante de la misma ronda.

![Iconos de Xbox](../images/compare-kity.jpg)

![Iconos de Steam Deck](../images/compare-pink.jpg)

Los aspectos de la imagen: el tramado de la consola, sin tramado y el shader de televisor de tubo.

![Con tramado (izquierda) y sin él (centro), el shader de televisor de tubo (derecha)](../images/looks.jpg)

En pantalla panorámica, con un mando DualSense.

![Un solo en pantalla panorámica con iconos de DualSense](../images/dualsense.jpg)

## Discos compatibles

| Edición | Código del disco | Idiomas |
|---|---|---|
| Europa (PAL) | SCES-01313 | inglés, francés, alemán, italiano, español |
| EE. UU. (NTSC-U) | SCUS-94263 | inglés y español en el disco; el motor ofrece los cinco idiomas europeos |
| Japón | SLPS-01232 | japonés (con menús en inglés) |

Las demás tiradas no son compatibles, ni tampoco *Bust a Groove 2* (todavía; no se sabe si la base es la misma).

Copia tu disco como `.cue` / `.bin` con todas las pistas, como es habitual con los discos de PS1.
Un `.iso` simple no contiene ni la música ni los vídeos; en ese caso el juego funciona sin ellos y te avisa.

## Requisitos del sistema

| | Mínimo |
|---|---|
| **Sistema** | Linux (x86-64), Windows 10 u 11 (x86-64), macOS 11 (Apple silicon o Intel), Android 5.0, iOS 11. |
| **Gráficos** | OpenGL 3.3, OpenGL ES 3.0 o ES 2.0 (sin efectos de shader en ES 2.0), o Vulkan 1.3. |
| **Memoria** | ~100 MB de RAM. La memoria de vídeo depende de la resolución: 50-150 MB a 720p, 100-200 MB a 1440p, 200-300 MB a 4K y hasta ~1 GB a 8K (probado, ¿¿pues cómo es posible??). Importar una imagen del disco necesita ~220 MB de RAM mientras crea el pack: en un dispositivo con menos de 512 MB, crea el pack en un ordenador e importa el pack ([cómo](../manual/platforms.md#android)). |
| **Almacenamiento** | 15-35 MB para el programa o la app y ~200 MB para el juego importado en un paquete; 500 MB libres mientras se importa un disco. |
| **Disco** | Tu propia copia de un [disco compatible](#discos-compatibles). |

En general, el motor está bien optimizado y es capaz de funcionar a 720p60 en móviles de 2016. El hardware modesto (ordenadores de placa única, móviles antiguos) aún no se ha medido.

| Sistema | Estado | Probado en |
|---|---|---|
| Linux | Compatible | Gráficos AMD, dedicados e integrados, los tres renderizadores |
| Steam Deck | Debería funcionar (la versión de Linux) | Aún no en una Steam Deck |
| Windows | Experimental, sin firmar | Solo Proton en Linux |
| macOS | Experimental, sin firmar | Apple M1 (8 GB) |
| Android | Compatible (arm64, armv7, x86, x86-64) | GPD XD+ (Android 16, arm64, PowerVR) |
| iOS | Experimental, sin firmar | iPhone 7 (iOS 15) |
| PSP | En desarrollo, [hay que compilarla](../manual/psp.md) | Solo el emulador PPSSPP |

¿Lo has probado en algún sitio que no aparece? Envía un [informe de compatibilidad](https://github.com/Keyaku/OpenGroove/issues/new?template=3_compatibility.yml), funcione o no. Los informes con gráficos Intel, NVIDIA, Adreno y Mali son especialmente bienvenidos.

## Versiones para otro hardware

Las consolas, de sobremesa o portátiles, se diferencian de un ordenador o un móvil de maneras que suelen obligar a reescribir partes del juego: un chip gráfico sin shaders, un solo procesador lento, una pantalla fija, sin ventanas para elegir archivos. OpenGroove resuelve esto en una [capa de plataforma](../manual/porting.md), así que el juego es el mismo código en todas partes:

- **Cada versión es una carpeta pequeña.** Responde a una breve lista de preguntas sobre su máquina, y el código común del motor se adapta a las respuestas sin nombrarla.
- **No hacen falta shaders.** El motor prepara cada imagen y la versión añade un controlador que la pasa al chip gráfico de la máquina. El chip también puede encargarse del trabajo 3D.
- **Ligero en memoria y procesador.** La música, los sonidos y los vídeos se decodifican mientras se reproducen, y las partidas se guardan en segundo plano.

La de **PSP** es la primera versión hecha así: cinco archivos de código sobre el motor común. En el emulador PPSSPP mantiene 60 fps en los duelos de todos los escenarios, con el procesador a 222 MHz de los 333 posibles. Aún no se ha probado en una PSP real. [La página de la PSP](../manual/psp.md) (en inglés) explica cómo compilarla y ejecutarla, y cómo aprovecha el hardware.

## Primeros pasos

### Instalación

Descarga el archivo de tu sistema de la [última versión](https://github.com/Keyaku/OpenGroove/releases/latest):

| Sistema | Descarga | Después |
|---|---|---|
| Linux | `…-linux-x86_64.tar.gz` | Descomprímelo donde quieras y ejecuta `bin/bust_a_groove` |
| Linux, Flatpak | `…-linux-x86_64.flatpak` | Instala el archivo con `flatpak install --user` |
| Windows | `…-windows-x86_64.zip` | Descomprímelo y ejecuta `bin\bust_a_groove.exe` |
| macOS | `…-macos-arm64.zip` o `…-macos-x86_64.zip` | Mueve `OpenGroove.app` a Aplicaciones |
| Android | `…-android.apk` | Instálalo, o síguelo en [Obtainium](https://obtainium.imranr.dev/) |
| iOS | `…-ios.ipa` | Instálalo por sideloading (AltStore Classic, SideStore, TrollStore), o añade la [fuente de AltStore](https://github.com/Keyaku/OpenGroove/releases/latest/download/altstore-source.json) para recibir sus actualizaciones |

Las versiones de Windows, macOS e iOS no están firmadas, por lo que su sistema avisa en el primer arranque. [Instalación](../manual/installing.md) explica los pasos para cada sistema, cómo abrir una versión sin firmar y cómo crear con tu propio disco un paquete listo para jugar en otro dispositivo.

### Primer arranque

1. Abre OpenGroove. Una ventana pequeña pide tu disco; la lista de arriba a la derecha elige el idioma.
2. Arrastra el `.cue` (o el `.bin`) del disco a la ventana, o pulsa *Examinar...*.
3. El juego se importa una sola vez (alrededor de un minuto) y arranca. Las siguientes veces se va directamente al juego.

En Android, el primer arranque abre el selector de archivos: elige el `.bin` del disco. En iOS, copia un paquete creado por la versión de ordenador ([Instalación](../manual/installing.md)).

Cada edición que tengas se importa del mismo modo y se cambia en OPCIONES > SISTEMA > DATOS DEL JUEGO.

## Controles

| | |
|---|---|
| **Teclado** | Las flechas para moverse; Espacio, Z, X y C para los cuatro botones de movimiento; Intro para confirmar, Esc para volver, P para pausar. Dos jugadores pueden compartir un teclado. |
| **Mandos** | Conecta cualquier mando; en pantalla deberían aparecer los símbolos de sus propios botones. |
| **Ratón y pantalla táctil** | Los menús se manejan con un puntero o con el dedo. |

Cada tecla y cada botón se pueden cambiar en OPCIONES > CONTROLES.

## Problemas y preguntas

- **Algo falla o es distinto del original:** abre un [informe de error](https://github.com/Keyaku/OpenGroove/issues/new?template=1_bug.yml).
- **Una idea:** abre una [propuesta de mejora](https://github.com/Keyaku/OpenGroove/issues/new?template=2_improvement.yml).
- **Preguntas y ayuda:** las [Discussions](https://github.com/Keyaku/OpenGroove/discussions).
- **Un problema de seguridad:** infórmalo en privado, como explica [`SECURITY.md`](../../SECURITY.md).

El juego escribe su registro en el terminal desde el que se inicia, y `bust_a_groove --version` muestra la versión que hay que indicar en un informe. Dónde guarda cada sistema los ajustes y las partidas: [Instalación](../manual/installing.md#where-things-are-kept).

## Compilarlo tú mismo

Hacen falta un compilador de C11, `make`, SDL3 y las cabeceras de Vulkan; la primera compilación también descarga y compila glslang, el compilador de shaders del renderizador Vulkan, que necesita CMake, un compilador de C++17 y Python 3 (`make VULKAN=0` no necesita nada de esto).

```sh
cd engine
make -j                          # compila build/bust_a_groove
./build/bust_a_groove            # lo ejecuta
make test-nodata                 # las pruebas que no necesitan datos del juego
```

[Compilación](../manual/building.md) cubre las dependencias por sistema, CMake, las versiones de lanzamiento y la compilación cruzada; [el manual](../manual/README.md) cubre el resto.

## La investigación detrás del motor

El repositorio contiene también el trabajo de ingeniería inversa en el que se apoya el motor.

| Directorio | Contenido |
|---|---|
| [`engine/`](../../engine/README.md) | El motor en C11: código fuente, scripts de contenido, pruebas. |
| [`docs/manual/`](../manual/README.md) | La documentación del motor: compilación, ejecución, arquitectura, contenido, mods. |
| [`.claude/docs/`](../../.claude/docs/README.md) | El registro de la investigación: cómo funciona el juego y cómo lo reproduce el motor, con los datos detrás de cada hecho. |
| [`decomp/`](../../decomp/README.md) | Una reconstrucción legible en C del código del original, con tablas de símbolos y mapas entre ediciones. |
| [`tools/`](../../tools/README.md) | Herramientas de investigación y mantenimiento: extracción del disco, exportación de modelos, trazado con emulador, comprobaciones. |

## Contribuir

Las contribuciones son bienvenidas: código, investigación, pruebas en tu sistema, traducciones. Lee primero [`CONTRIBUTING.md`](../../CONTRIBUTING.md); sobre todo, no subas nunca nada que provenga del juego. El [código de conducta](../../CODE_OF_CONDUCT.md) se aplica en todas partes.

## Licencia

Copyright (C) 2026 António Sarmento y los colaboradores de OpenGroove.

OpenGroove es software libre bajo la [Licencia Pública General de GNU, versión 3 o posterior](../../LICENSE). La licencia cubre solo el código y la documentación de este repositorio, no el juego original ni nada extraído de él. Los componentes de terceros y sus licencias figuran en [`NOTICE.md`](../../NOTICE.md).
