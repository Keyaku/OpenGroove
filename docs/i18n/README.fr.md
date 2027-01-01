<p align="center"><img src="../../packaging/linux/io.github.Keyaku.OpenGroove.svg" alt="OpenGroove" width="128"></p>

<div align="center">

🇬🇧 [English](../../README.md) · 🇫🇷 **Français** · 🇩🇪 [Deutsch](README.de.md) · 🇮🇹 [Italiano](README.it.md) · 🇪🇸 [Español](README.es.md) · 🇯🇵 [日本語](README.ja.md)

</div>

# OpenGroove

Un moteur libre pour **Bust a Groove**, le jeu de combat de danse sorti sur PlayStation en 1998 (*Bust A Move* au Japon). Il fait tourner le jeu à partir de votre propre disque sur un ordinateur ou un téléphone actuel, au plus près de l'original, avec en plus les réglages d'un jeu PC.

[![Disponible sur GitHub](https://img.shields.io/badge/Disponible_sur-GitHub-181717?style=for-the-badge&logo=github)](https://github.com/Keyaku/OpenGroove/releases/latest)
[![Disponible sur Obtainium](https://img.shields.io/badge/Disponible_sur-Obtainium-6750a4?style=for-the-badge&logo=android&logoColor=white)](https://apps.obtainium.imranr.dev/redirect?r=obtainium://add/https://github.com/Keyaku/OpenGroove)
[![Flatpak](https://img.shields.io/badge/Linux-Flatpak-4a90d9?style=for-the-badge&logo=flatpak&logoColor=white)](https://github.com/Keyaku/OpenGroove/releases/latest)

> **OpenGroove ne contient aucune donnée du jeu.** Il vous faut votre propre exemplaire du disque original. À part les quelques captures de cette page, rien de ce qui provient du jeu ne se trouve dans ce dépôt ni dans ses téléchargements.
>
> OpenGroove n'est ni affilié aux ayants droit du jeu, ni approuvé par eux. « Bust a Groove » est leur marque déposée.

## Sommaire

- [Fonctionnalités](#fonctionnalités)
- [Captures d'écran](#captures-décran)
- [Disques pris en charge](#disques-pris-en-charge)
- [Configuration requise](#configuration-requise)
- [Portages sur d'autres machines](#portages-sur-dautres-machines)
- [Pour commencer](#pour-commencer)
- [Commandes](#commandes)
- [Problèmes et questions](#problèmes-et-questions)
- [Le compiler soi-même](#le-compiler-soi-même)
- [La recherche derrière le moteur](#la-recherche-derrière-le-moteur)
- [Contribuer](#contribuer)
- [Licence](#licence)

## Fonctionnalités

OpenGroove est un nouveau moteur écrit à partir de l'étude de l'original. Il lit les fichiers du jeu sur une copie de votre disque et les joue comme le faisait la PlayStation.

- **Le jeu complet** : l'introduction, le parcours en solo, le mode versus, l'entraînement, Dance View, les fins et le générique, avec le score, les adversaires, la caméra, la musique et les sons de l'original.
- **Trois éditions** : européenne, américaine et japonaise, chacune à sa propre vitesse et avec sa propre mise en page. Anglais, français, allemand, italien et espagnol sur les disques européen et américain.
- **L'aspect d'origine par défaut** : la résolution de la console, des pixels nets et le tramage des couleurs. Des réglages pour des résolutions plus élevées, l'écran large, une projection plus douce et des fréquences d'image plus élevées.
- **Trois moteurs de rendu** : logiciel, OpenGL et Vulkan, avec des effets de shader facultatifs (cel shading, un téléviseur cathodique). Le rendu logiciel est masqué par défaut, car il sollicite beaucoup le processeur, surtout quand la résolution augmente. Les moteurs de rendu matériels sont programmés pour laisser le plus de travail possible au GPU.
- **Conçu pour être porté** : une couche plateforme garde les différences de chaque machine hors du moteur et permet de dessiner sur des puces graphiques sans shaders. Une version PSP est en cours ([Portages sur d'autres machines](#portages-sur-dautres-machines)).
- **Toutes les commandes** : clavier, souris, écran tactile et manettes, avec les icônes de boutons correspondantes et une configuration presque complète.
- **Surbrillance à la saisie** : une option inspirée de Bust a Groove 2 atténue les pas déjà saisis, pour que ceux qui restent ressortent.
- **Six emplacements de sauvegarde**, avec sauvegarde automatique.
- **Deux appareils, un duel (bêta)** : le versus entre deux appareils en Bluetooth, sur le réseau local ou par internet, entre amis et sans serveur ([Netplay](../manual/netplay.md)). Testé en partie seulement : attendez-vous à des bugs, et signalez-les.
- **RetroAchievements (bêta)** : les succès du site pour le jeu, gagnés sur votre propre compte en mode casual ([RetroAchievements](../manual/retroachievements.md)). Pour l'instant avec le disque américain seulement : le site n'a pas encore de série liée au disque européen ni au disque japonais. Linux, Android, Windows, macOS et iOS ; pas encore essayé sur les deux derniers.
- **Mods** : danseurs et scènes personnalisés, modèles glTF, traductions et scripts Lua.

## Captures d'écran

Le jeu PlayStation d'origine dans l'émulateur pcsx-redux (à gauche) et OpenGroove avec des graphismes de plus haute fidélité (à droite), au même instant de la même manche.

![Icônes Xbox](../images/compare-kity.jpg)

![Icônes Steam Deck](../images/compare-pink.jpg)

Les rendus : le tramage de la console, sans tramage et le shader de téléviseur cathodique.

![Avec tramage (à gauche) et sans (au milieu), le shader de téléviseur cathodique (à droite)](../images/looks.jpg)

En écran large, avec une manette DualSense.

![Un solo en écran large avec les icônes d'une DualSense](../images/dualsense.jpg)

## Disques pris en charge

| Édition | Code du disque | Langues |
|---|---|---|
| Europe (PAL) | SCES-01313 | anglais, français, allemand, italien, espagnol |
| États-Unis (NTSC-U) | SCUS-94263 | anglais et espagnol sur le disque ; le moteur propose les cinq langues européennes |
| Japon | SLPS-01232 | japonais (avec des menus en anglais) |

Les autres pressages ne sont pas pris en charge, ni *Bust a Groove 2* (pas encore ; on ne sait pas si la base est la même).

Copiez votre disque en `.cue` / `.bin` avec toutes les pistes, comme c'est l'usage pour les disques PS1.
Un `.iso` brut ne contient ni la musique ni les vidéos ; dans ce cas, le jeu tourne sans elles et vous en avertit.

## Configuration requise

| | Minimum |
|---|---|
| **Système** | Linux (x86-64), Windows 10 ou 11 (x86-64), macOS 11 (Apple silicon ou Intel), Android 5.0, iOS 11. |
| **Graphismes** | OpenGL 3.3, OpenGL ES 3.0 ou ES 2.0 (sans effets de shader en ES 2.0), ou Vulkan 1.3. |
| **Mémoire** | ~100 Mo de RAM. La mémoire vidéo dépend de la résolution : 50-150 Mo en 720p, 100-200 Mo en 1440p, 200-300 Mo en 4K et jusqu'à ~1 Go en 8K (testé, oui oui je te jure). L'import d'une image disque demande ~220 Mo de RAM pendant la création du pack : sur un appareil de moins de 512 Mo, crée le pack sur un ordinateur et importe le pack ([comment](../manual/platforms.md#android)). |
| **Stockage** | 15-35 Mo pour le programme ou l'application et ~200 Mo pour le jeu importé dans un pack ; 500 Mo libres pendant l'importation d'un disque. |
| **Disque** | Votre propre copie d'un [disque pris en charge](#disques-pris-en-charge). |

Dans l'ensemble, le moteur est bien optimisé et capable de tourner en 720p60 sur des téléphones de 2016. Les machines modestes (ordinateurs monocartes, téléphones anciens) n'ont pas encore été mesurées.

| Système | État | Testé sur |
|---|---|---|
| Linux | Pris en charge | Graphismes AMD, dédiés et intégrés, les trois moteurs de rendu |
| Steam Deck | Devrait fonctionner (la version Linux) | Pas encore sur un Steam Deck |
| Windows | Expérimental, non signé | Proton sous Linux seulement |
| macOS | Expérimental, non signé | Apple M1 (8 GB) |
| Android | Pris en charge (arm64, armv7, x86, x86-64) | GPD XD+ (Android 16, arm64, PowerVR) |
| iOS | Expérimental, non signé | iPhone 7 (iOS 15) |
| PSP | En cours, [à compiler soi-même](../manual/psp.md) | Émulateur PPSSPP seulement |

Vous l'avez essayé ailleurs que dans cette liste ? Envoyez un [rapport de compatibilité](https://github.com/Keyaku/OpenGroove/issues/new?template=3_compatibility.yml), que cela fonctionne ou non. Les rapports avec des graphismes Intel, NVIDIA, Adreno et Mali sont particulièrement bienvenus.

## Portages sur d'autres machines

Les consoles, de salon ou portables, diffèrent d'un ordinateur ou d'un téléphone d'une façon qui oblige souvent un portage à réécrire des parties du jeu : une puce graphique sans shaders, un seul processeur lent, un écran fixe, pas de sélecteur de fichiers. OpenGroove s'en charge dans une [couche plateforme](../manual/porting.md), et le jeu reste donc le même code partout :

- **Un portage est un petit dossier.** Il répond à une courte liste de questions sur sa machine, et le code commun du moteur s'adapte aux réponses sans jamais nommer la machine.
- **Pas besoin de shaders.** Le moteur prépare chaque image, et le portage ajoute un pilote qui la transmet à la puce graphique de la machine. Celle-ci peut aussi se charger du travail 3D.
- **Léger en mémoire et en calcul.** La musique, les sons et les vidéos sont décodés au fil de la lecture, et les sauvegardes sont écrites en arrière-plan.

La **PSP** est le premier portage réalisé ainsi : cinq fichiers source par-dessus le moteur commun. Dans l'émulateur PPSSPP, il tient 60 images par seconde en duel dans toutes les scènes, avec le processeur à 222 MHz sur les 333 possibles. Il n'a pas encore été testé sur une vraie PSP. [La page PSP](../manual/psp.md) (en anglais) explique comment le compiler, le lancer, et comment il utilise la machine.

## Pour commencer

### Installation

À télécharger depuis la [dernière version](https://github.com/Keyaku/OpenGroove/releases/latest), le fichier de votre système :

| Système | Fichier | Ensuite |
|---|---|---|
| Linux | `…-linux-x86_64.tar.gz` | Décompressez-le où vous voulez, lancez `bin/bust_a_groove` |
| Linux, Flatpak | `…-linux-x86_64.flatpak` | Installez le fichier avec `flatpak install --user` |
| Windows | `…-windows-x86_64.zip` | Décompressez-le, lancez `bin\bust_a_groove.exe` |
| macOS | `…-macos-arm64.zip` ou `…-macos-x86_64.zip` | Placez `OpenGroove.app` dans Applications |
| Android | `…-android.apk` | Installez-le, ou suivez-le dans [Obtainium](https://obtainium.imranr.dev/) |
| iOS | `…-ios.ipa` | Installez-le par sideloading (AltStore Classic, SideStore, TrollStore), ou ajoutez la [source AltStore](https://github.com/Keyaku/OpenGroove/releases/latest/download/altstore-source.json) pour recevoir ses mises à jour |

Les versions Windows, macOS et iOS ne sont pas signées : leur système avertit donc au premier lancement. [Installation](../manual/installing.md) donne les étapes pour chaque système, la façon d'ouvrir une version non signée et celle de créer, à partir de votre disque, un paquet prêt à jouer pour un autre appareil.

### Premier lancement

1. Lancez OpenGroove. Une petite fenêtre demande votre disque ; la liste en haut à droite choisit la langue.
2. Déposez le `.cue` (ou le `.bin`) du disque sur la fenêtre, ou appuyez sur *Parcourir...*.
3. Le jeu est importé une seule fois (environ une minute) puis démarre. Les lancements suivants vont directement au jeu.

Sous Android, le premier lancement ouvre le sélecteur de fichiers : choisissez le `.bin` du disque. Sous iOS, copiez un paquet créé par la version pour ordinateur ([Installation](../manual/installing.md)).

Chaque édition que vous possédez s'importe de la même façon et se change dans OPTIONS > SYSTÈME > DONNÉES DU JEU.

## Commandes

| | |
|---|---|
| **Clavier** | Les flèches pour se déplacer ; Espace, Z, X et C pour les quatre boutons de mouvement ; Entrée pour valider, Échap pour revenir, P pour la pause. Deux joueurs peuvent partager un clavier. |
| **Manettes** | Branchez n'importe quelle manette ; ses propres symboles de boutons devraient s'afficher à l'écran. |
| **Souris et tactile** | Les menus s'utilisent avec un pointeur ou du doigt. |

Chaque touche et chaque bouton se change dans OPTIONS > COMMANDES.

## Problèmes et questions

- **Quelque chose ne marche pas, ou diffère de l'original :** ouvrez un [rapport de bogue](https://github.com/Keyaku/OpenGroove/issues/new?template=1_bug.yml).
- **Une idée :** ouvrez une [demande d'amélioration](https://github.com/Keyaku/OpenGroove/issues/new?template=2_improvement.yml).
- **Questions et aide :** les [Discussions](https://github.com/Keyaku/OpenGroove/discussions).
- **Un problème de sécurité :** signalez-le en privé, comme l'explique [`SECURITY.md`](../../SECURITY.md).

Le jeu écrit son journal dans le terminal d'où il est lancé, et `bust_a_groove --version` affiche la version à indiquer dans un rapport. Où chaque système range les réglages et les sauvegardes : [Installation](../manual/installing.md#where-things-are-kept).

## Le compiler soi-même

Il faut un compilateur C11, `make`, SDL3 et les en-têtes Vulkan ; la première compilation télécharge et compile aussi glslang, le compilateur de shaders du rendu Vulkan, qui demande CMake, un compilateur C++17 et Python 3 (`make VULKAN=0` n'a besoin de rien de tout cela).

```sh
cd engine
make -j                          # construit build/bust_a_groove
./build/bust_a_groove            # le lance
make test-nodata                 # les tests qui n'ont pas besoin des données du jeu
```

[Compilation](../manual/building.md) couvre les dépendances par système, CMake, les versions de distribution et la compilation croisée ; [le manuel](../manual/README.md) couvre le reste.

## La recherche derrière le moteur

Le dépôt contient aussi le travail de rétro-ingénierie sur lequel repose le moteur.

| Répertoire | Contenu |
|---|---|
| [`engine/`](../../engine/README.md) | Le moteur en C11 : sources, scripts de contenu, tests. |
| [`docs/manual/`](../manual/README.md) | La documentation du moteur : compilation, exécution, architecture, contenu, mods. |
| [`.claude/docs/`](../../.claude/docs/README.md) | Le dossier de recherche : comment le jeu fonctionne et comment le moteur le reproduit, avec les données derrière chaque fait. |
| [`decomp/`](../../decomp/README.md) | Une reconstruction lisible en C du code de l'original, avec les tables de symboles et les correspondances entre éditions. |
| [`tools/`](../../tools/README.md) | Outils de recherche et de maintenance : extraction du disque, export des modèles, traçage d'émulateur, vérifications. |

## Contribuer

Les contributions sont les bienvenues : code, recherche, tests sur votre système, traductions. Lisez d'abord [`CONTRIBUTING.md`](../../CONTRIBUTING.md) ; avant tout, ne validez jamais rien qui provienne du jeu. Le [code de conduite](../../CODE_OF_CONDUCT.md) s'applique partout.

## Licence

Copyright (C) 2026 António Sarmento et les contributeurs d'OpenGroove.

OpenGroove est un logiciel libre sous [licence publique générale GNU, version 3 ou ultérieure](../../LICENSE). La licence couvre uniquement le code et la documentation de ce dépôt, ni le jeu original ni rien de ce qui en est extrait. Les composants tiers et leurs licences sont listés dans [`NOTICE.md`](../../NOTICE.md).
