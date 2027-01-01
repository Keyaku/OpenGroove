<p align="center"><img src="../../packaging/linux/io.github.Keyaku.OpenGroove.svg" alt="OpenGroove" width="128"></p>

<div align="center">

🇬🇧 [English](../../README.md) · 🇫🇷 [Français](README.fr.md) · 🇩🇪 [Deutsch](README.de.md) · 🇮🇹 **Italiano** · 🇪🇸 [Español](README.es.md) · 🇯🇵 [日本語](README.ja.md)

</div>

# OpenGroove

Un motore open source per **Bust a Groove**, il gioco di sfide di ballo uscito per PlayStation nel 1998 (*Bust A Move* in Giappone). Fa girare il gioco dal tuo disco su un computer o uno smartphone moderno, il più vicino possibile all'originale, con in più le impostazioni di un gioco per PC.

[![Disponibile su GitHub](https://img.shields.io/badge/Disponibile_su-GitHub-181717?style=for-the-badge&logo=github)](https://github.com/Keyaku/OpenGroove/releases/latest)
[![Disponibile su Obtainium](https://img.shields.io/badge/Disponibile_su-Obtainium-6750a4?style=for-the-badge&logo=android&logoColor=white)](https://apps.obtainium.imranr.dev/redirect?r=obtainium://add/https://github.com/Keyaku/OpenGroove)
[![Flatpak](https://img.shields.io/badge/Linux-Flatpak-4a90d9?style=for-the-badge&logo=flatpak&logoColor=white)](https://github.com/Keyaku/OpenGroove/releases/latest)

> **OpenGroove non contiene dati del gioco.** Ti serve una tua copia del disco originale. A parte le poche schermate di questa pagina, niente di ciò che proviene dal gioco si trova in questo repository o nei suoi download.
>
> OpenGroove non è affiliato né approvato dai titolari dei diritti del gioco. "Bust a Groove" è un loro marchio.

## Indice

- [Funzionalità](#funzionalità)
- [Schermate](#schermate)
- [Dischi supportati](#dischi-supportati)
- [Requisiti di sistema](#requisiti-di-sistema)
- [Port su altro hardware](#port-su-altro-hardware)
- [Per iniziare](#per-iniziare)
- [Comandi](#comandi)
- [Problemi e domande](#problemi-e-domande)
- [Compilarlo da sé](#compilarlo-da-sé)
- [La ricerca dietro il motore](#la-ricerca-dietro-il-motore)
- [Contribuire](#contribuire)
- [Licenza](#licenza)

## Funzionalità

OpenGroove è un nuovo motore scritto a partire dallo studio dell'originale. Legge i file del gioco da una copia del tuo disco e li riproduce come faceva la PlayStation.

- **Il gioco completo**: l'introduzione, la modalità a giocatore singolo, il versus, l'allenamento, Dance View, i finali e i titoli di coda, con il punteggio, gli avversari, le inquadrature, la musica e i suoni dell'originale.
- **Tre edizioni**: europea, americana e giapponese, ciascuna con la propria velocità e la propria impaginazione dello schermo. Inglese, francese, tedesco, italiano e spagnolo sui dischi europeo e americano.
- **L'aspetto originale come impostazione predefinita**: la risoluzione della console, pixel nitidi e il dithering dei colori. Impostazioni per risoluzioni più alte, schermo panoramico, una proiezione più stabile e frequenze di aggiornamento più alte.
- **Tre renderer**: software, OpenGL e Vulkan, con effetti shader facoltativi (cel shading, un televisore a tubo catodico). Il renderer software è nascosto per impostazione predefinita, perché impegna molto la CPU, soprattutto al crescere della risoluzione. I renderer hardware sono programmati per lasciare alla GPU più lavoro possibile.
- **Pensato per i port**: un livello di piattaforma tiene fuori dal motore le differenze di ogni macchina e può disegnare su chip grafici senza shader. Una versione per PSP è in lavorazione ([Port su altro hardware](#port-su-altro-hardware)).
- **Qualsiasi comando**: tastiera, mouse, tocco e controller, con le icone dei tasti corrispondenti e la riassegnazione quasi completa.
- **Evidenziazione mentre premi**: un'opzione ispirata a Bust a Groove 2 attenua i passi già inseriti, così risaltano quelli che restano.
- **Sei slot di salvataggio**, con salvataggio automatico.
- **Due dispositivi, una sfida (beta)**: versus tra due dispositivi via Bluetooth, rete locale o internet, tra amici e senza server ([Netplay](../manual/netplay.md)). Finora provato solo in parte: aspettati dei bug e segnalali.
- **RetroAchievements (beta)**: gli obiettivi del sito per il gioco, ottenuti sul tuo account in modalità casual ([RetroAchievements](../manual/retroachievements.md)). Per ora solo con il disco americano: il sito non ha ancora un set collegato al disco europeo o a quello giapponese. Linux, Android, Windows, macOS e iOS; non ancora provato sugli ultimi due.
- **Mod**: ballerini e scenari personalizzati, modelli glTF, traduzioni e script Lua.

## Schermate

Il gioco originale per PlayStation nell'emulatore pcsx-redux (a sinistra) e OpenGroove con grafica a maggiore fedeltà (a destra), nello stesso istante dello stesso round.

![Icone Xbox](../images/compare-kity.jpg)

![Icone Steam Deck](../images/compare-pink.jpg)

Gli aspetti dell'immagine: il dithering della console, senza dithering e lo shader del televisore a tubo catodico.

![Con il dithering (a sinistra) e senza (al centro), lo shader del televisore a tubo catodico (a destra)](../images/looks.jpg)

In widescreen, con un controller DualSense.

![Un assolo in widescreen con le icone di un DualSense](../images/dualsense.jpg)

## Dischi supportati

| Edizione | Codice del disco | Lingue |
|---|---|---|
| Europa (PAL) | SCES-01313 | inglese, francese, tedesco, italiano, spagnolo |
| Stati Uniti (NTSC-U) | SCUS-94263 | inglese e spagnolo sul disco; il motore offre tutte e cinque le lingue europee |
| Giappone | SLPS-01232 | giapponese (con menu in inglese) |

Le altre stampe non sono supportate, e nemmeno *Bust a Groove 2* (non ancora; non si sa se la base sia la stessa).

Copia il disco in formato `.cue` / `.bin` con tutte le tracce, come è consueto per i dischi PS1.
Un `.iso` semplice non contiene né la musica né i filmati; in quel caso il gioco funziona senza e te lo segnala.

## Requisiti di sistema

| | Minimo |
|---|---|
| **Sistema** | Linux (x86-64), Windows 10 o 11 (x86-64), macOS 11 (Apple silicon o Intel), Android 5.0, iOS 11. |
| **Grafica** | OpenGL 3.3, OpenGL ES 3.0 o ES 2.0 (senza effetti shader su ES 2.0), oppure Vulkan 1.3. |
| **Memoria** | ~100 MB di RAM. La memoria video dipende dalla risoluzione: 50-150 MB a 720p, 100-200 MB a 1440p, 200-300 MB in 4K e fino a ~1 GB in 8K (provato, ma perché?). L'importazione di un'immagine del disco richiede ~220 MB di RAM mentre crea il pack: su un dispositivo con meno di 512 MB, crea il pack su un computer e importa il pack ([come](../manual/platforms.md#android)). |
| **Spazio** | 15-35 MB per il programma o l'app e ~200 MB per il gioco importato in un pacchetto; 500 MB liberi mentre si importa un disco. |
| **Disco** | Una tua copia di un [disco supportato](#dischi-supportati). |

Nel complesso il motore è ben ottimizzato, capace di girare a 720p60 su smartphone del 2016. L'hardware di fascia bassa (computer a scheda singola, smartphone meno recenti) non è ancora stato misurato.

| Sistema | Stato | Provato su |
|---|---|---|
| Linux | Supportato | Grafica AMD, dedicata e integrata, tutti e tre i renderer |
| Steam Deck | Dovrebbe funzionare (la versione per Linux) | Non ancora su uno Steam Deck |
| Windows | Sperimentale, non firmato | Solo Proton su Linux |
| macOS | Sperimentale, non firmato | Apple M1 (8 GB) |
| Android | Supportato (arm64, armv7, x86, x86-64) | GPD XD+ (Android 16, arm64, PowerVR) |
| iOS | Sperimentale, non firmato | iPhone 7 (iOS 15) |
| PSP | In lavorazione, [da compilare](../manual/psp.md) | Solo l'emulatore PPSSPP |

L'hai provato su qualcosa che qui non c'è? Invia un [rapporto di compatibilità](https://github.com/Keyaku/OpenGroove/issues/new?template=3_compatibility.yml), che funzioni o no. I rapporti con grafica Intel, NVIDIA, Adreno e Mali sono particolarmente benvenuti.

## Port su altro hardware

Le console, da casa o portatili, sono diverse da un computer o da uno smartphone in modi che spesso costringono un port a riscrivere parti del gioco: un chip grafico senza shader, un solo processore lento, uno schermo fisso, nessuna finestra per scegliere i file. OpenGroove se ne occupa in un [livello di piattaforma](../manual/porting.md), così il gioco resta lo stesso codice ovunque:

- **Un port è una piccola cartella.** Risponde a un breve elenco di domande sulla sua macchina, e il codice comune del motore si adatta alle risposte senza mai nominarla.
- **Non servono shader.** Il motore prepara ogni immagine e il port aggiunge un driver che la passa al chip grafico della macchina. Il chip può occuparsi anche del lavoro 3D.
- **Leggero su memoria e processore.** Musica, suoni e filmati vengono decodificati durante la riproduzione, e i salvataggi vengono scritti in background.

La **PSP** è il primo port realizzato così: cinque file sorgente sopra il motore comune. Nell'emulatore PPSSPP mantiene 60 fps nelle sfide su ogni palco, con il processore a 222 MHz sui 333 possibili. Non è ancora stato provato su una vera PSP. [La pagina sulla PSP](../manual/psp.md) (in inglese) spiega come compilarlo e avviarlo, e come usa l'hardware.

## Per iniziare

### Installazione

Scarica il file per il tuo sistema dall'[ultima versione](https://github.com/Keyaku/OpenGroove/releases/latest):

| Sistema | File | Poi |
|---|---|---|
| Linux | `…-linux-x86_64.tar.gz` | Estrailo dove vuoi, avvia `bin/bust_a_groove` |
| Linux, Flatpak | `…-linux-x86_64.flatpak` | Installa il file con `flatpak install --user` |
| Windows | `…-windows-x86_64.zip` | Estrailo, avvia `bin\bust_a_groove.exe` |
| macOS | `…-macos-arm64.zip` o `…-macos-x86_64.zip` | Sposta `OpenGroove.app` in Applicazioni |
| Android | `…-android.apk` | Installalo, oppure seguilo in [Obtainium](https://obtainium.imranr.dev/) |
| iOS | `…-ios.ipa` | Installalo in sideloading (AltStore Classic, SideStore, TrollStore), oppure aggiungi la [sorgente AltStore](https://github.com/Keyaku/OpenGroove/releases/latest/download/altstore-source.json) per ricevere gli aggiornamenti |

Le versioni per Windows, macOS e iOS non sono firmate, quindi il sistema avvisa al primo avvio. [Installazione](../manual/installing.md) descrive i passaggi per ogni sistema, come aprire una versione non firmata e come creare dal proprio disco un pacchetto pronto da giocare per un altro dispositivo.

### Primo avvio

1. Avvia OpenGroove. Una piccola finestra chiede il tuo disco; l'elenco in alto a destra sceglie la lingua.
2. Trascina il `.cue` (o il `.bin`) del disco sulla finestra, oppure premi *Sfoglia...*.
3. Il gioco viene importato una sola volta (circa un minuto) e parte. Gli avvii successivi vanno direttamente al gioco.

Su Android il primo avvio apre la selezione dei file: scegli il `.bin` del disco. Su iOS copia un pacchetto creato dalla versione per computer ([Installazione](../manual/installing.md)).

Ogni edizione che possiedi si importa allo stesso modo e si cambia in OPZIONI > SISTEMA > DATI DI GIOCO.

## Comandi

| | |
|---|---|
| **Tastiera** | Le frecce per muoversi; Spazio, Z, X e C per i quattro tasti delle mosse; Invio per confermare, Esc per tornare indietro, P per la pausa. Due giocatori possono condividere una tastiera. |
| **Controller** | Collega un controller qualsiasi; sullo schermo dovrebbero comparire i simboli dei suoi tasti. |
| **Mouse e tocco** | I menu si usano con un puntatore o con un dito. |

Ogni tasto e ogni pulsante si può cambiare in OPZIONI > COMANDI.

## Problemi e domande

- **Qualcosa non funziona, o è diverso dall'originale:** apri una [segnalazione di bug](https://github.com/Keyaku/OpenGroove/issues/new?template=1_bug.yml).
- **Un'idea:** apri una [proposta di miglioramento](https://github.com/Keyaku/OpenGroove/issues/new?template=2_improvement.yml).
- **Domande e aiuto:** le [Discussions](https://github.com/Keyaku/OpenGroove/discussions).
- **Un problema di sicurezza:** segnalalo in privato, come spiega [`SECURITY.md`](../../SECURITY.md).

Il gioco scrive il suo registro nel terminale da cui viene avviato, e `bust_a_groove --version` mostra la versione da indicare in una segnalazione. Dove ogni sistema conserva impostazioni e salvataggi: [Installazione](../manual/installing.md#where-things-are-kept).

## Compilarlo da sé

Servono un compilatore C11, `make`, SDL3 e gli header di Vulkan; la prima compilazione scarica e compila anche glslang, il compilatore di shader del renderer Vulkan, che richiede CMake, un compilatore C++17 e Python 3 (`make VULKAN=0` non ha bisogno di nessuno di questi).

```sh
cd engine
make -j                          # compila build/bust_a_groove
./build/bust_a_groove            # lo avvia
make test-nodata                 # i test che non richiedono i dati del gioco
```

[Compilazione](../manual/building.md) tratta le dipendenze per sistema, CMake, le build di rilascio e la compilazione incrociata; [il manuale](../manual/README.md) tutto il resto.

## La ricerca dietro il motore

Il repository contiene anche il lavoro di reverse engineering su cui si basa il motore.

| Cartella | Contenuto |
|---|---|
| [`engine/`](../../engine/README.md) | Il motore in C11: sorgenti, script dei contenuti, test. |
| [`docs/manual/`](../manual/README.md) | La documentazione del motore: compilazione, esecuzione, architettura, contenuti, mod. |
| [`.claude/docs/`](../../.claude/docs/README.md) | Il registro della ricerca: come funziona il gioco e come il motore lo riproduce, con i dati dietro ogni fatto. |
| [`decomp/`](../../decomp/README.md) | Una ricostruzione leggibile in C del codice dell'originale, con tabelle dei simboli e mappe tra le edizioni. |
| [`tools/`](../../tools/README.md) | Strumenti di ricerca e manutenzione: estrazione dal disco, esportazione dei modelli, tracciamento da emulatore, verifiche. |

## Contribuire

I contributi sono benvenuti: codice, ricerca, prove sul tuo sistema, traduzioni. Leggi prima [`CONTRIBUTING.md`](../../CONTRIBUTING.md); soprattutto, non fare mai commit di niente che provenga dal gioco. Il [codice di condotta](../../CODE_OF_CONDUCT.md) vale ovunque.

## Licenza

Copyright (C) 2026 António Sarmento e i contributori di OpenGroove.

OpenGroove è software libero sotto la [GNU General Public License, versione 3 o successiva](../../LICENSE). La licenza copre solo il codice e la documentazione di questo repository, non il gioco originale né nulla di ciò che ne viene estratto. I componenti di terze parti e le loro licenze sono elencati in [`NOTICE.md`](../../NOTICE.md).
