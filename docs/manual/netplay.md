# Netplay

Two devices, each with its own player, play a versus round together: over Bluetooth, a local network or the internet. Network play is between friends: there is no matching of strangers, and no server of the game's own is needed. Each player sees the round on their own screen and plays it with their own controller (or touch screen). The research and the measurements are in [`.claude/docs/engine/NETPLAY.md`](../../.claude/docs/engine/NETPLAY.md).

## Status: beta

Network play is only partly tested, and the NETWORK screen says so in its title (NETWORK (BETA)). Expect bugs; a [bug report](https://github.com/Keyaku/OpenGroove/issues/new?template=1_bug.yml) with both devices' logs helps most (remove the public addresses the logs hold first).

| | |
|---|---|
| Played between two real devices | a local network and Bluetooth LE, between Linux and Android; friends on the same router |
| Tried from one machine only | two PSPs over their own radio (emulated); friends over the internet (the real DHT, routers simulated), port forwarding on one home router, spectators, a drop and its recovery, PAL against NTSC-U |
| Never run | two players on two different networks; Bluetooth on Windows, macOS and iOS; any network play on a real Windows PC, Mac or iPhone |

## Playing

EXTRA > NETWORK (the main menu's EXTRA row) opens the NETWORK screen:

| Section | Row | What it does |
|---|---|---|
| FRIENDS | a friend's name | the friend's page: whether they are there (ONLINE), their friend code, INVITE TO PLAY, REMOVE FRIEND |
| | FRIEND REQUESTS | the requests waiting (shown with their count) |
| | ADD A FRIEND | a friend code typed, a link or a code pasted, or a recent player |
| | MY FRIEND CODE | this device's friend code to give out; SHOW THE QR CODE shows the friend link as a QR code for another phone's camera, COPY THE LINK puts it on the clipboard |
| BLUETOOTH | HOST A GAME | offers the game to nearby devices under the player's name and waits for one to join |
| | JOIN A GAME | lists the nearby devices offering the game (the nearest first) and joins the one chosen |
| LOCAL NETWORK | HOST A GAME | waits on UDP port 37373 and answers the local network's searches; shows this device's addresses |
| | JOIN A GAME | lists the hosts found on the local network |
| | WATCH A GAME | lists the local network's games that may be watched and watches the one chosen |
| INTERNET | CREATE A ROOM | asks the rendezvous server for a room; shows its six-letter code to give the other player |
| | JOIN A ROOM | asks for a code and joins that room |
| | HOST ON A PORT | as the local network's host; the router must forward UDP port 37373 to this device |
| | JOIN AN ADDRESS | asks for an address (`HOST`, `HOST:PORT`, an IPv6 address) and joins it |
| PHONE AS CONTROLLER | LET A PHONE JOIN | waits for a phone to be one of this device's controllers, on the local network and over Bluetooth |
| | BE A CONTROLLER | lists the devices waiting for a phone (local network and Bluetooth) and becomes the chosen one's controller |

On a PSP the screen has one way, AD HOC: HOST A GAME, JOIN A GAME and WATCH A GAME between PSPs, over their own radio with no router ([PSP](psp.md)).

The search of LOCAL NETWORK needs no port opened in either device's firewall, as long as it lets the usual device discovery in (SSDP, as UFW does by default). Joining by a typed address needs UDP port 37373 open at the host.

Players met before are listed first, under RECENT PLAYERS, with the tally between you (won - lost, and drawn when there were draws), when this device joined them at an address: picking one joins that address again. The list keeps the last eight players, known by their device's key (`net_recent.txt` beside the settings file).

Bluetooth needs no pairing over LE: the host offers the game, the other device finds it nearby. A device found only by classic Bluetooth (an old one) is paired by the system when joined, which asks on both devices. It uses Bluetooth LE where both devices have it (a direct channel on newer systems, the game's own characteristics otherwise) and classic Bluetooth otherwise. An iPhone, an iPad or a Mac has LE only: a Windows PC meets one on Windows 10 (1703) or later, and can host for one when its Bluetooth adapter and driver can act as an LE peripheral (most built since Bluetooth 4.1 can; where it cannot, the PC joins and the other device hosts). Android asks for the permission to find nearby devices when a Bluetooth row is picked, never at the start (Android 6 to 11 for the location, which must be on for the search); the row goes on once it is allowed. iOS and macOS ask when the NETWORK screen is first opened. After two refusals Android no longer asks: the permission is then in the app's settings. A Linux or Windows host is visible to classic searches while it hosts.

Once the two devices meet, both show the versus select: the host is player 1, the other device player 2, each moving their own cursor with their controller or by tapping a dancer. The select's rules are versus mode's (the first to lock a dancer picks the stage, the same dancer twice takes the other costume). A dancer is open when either player has unlocked it. At the round's end each player answers REMATCH or EXIT: two REMATCHes play the round again, an EXIT takes both back to the select. The select's way out ends the session.

The select opens with the other player's name, the tally against them and the session's check code: the same six digits show on both screens. A round's end shows the tally with that round counted. During a round the bottom right corner shows the connection's round trip in milliseconds: green under 80, yellow under 200, red above (hidden with the HUD).

During a round Start (or Esc) opens the network pause: CONTINUE, BACK TO THE SELECT or LEAVE THE MATCH. The round goes on underneath, since the other player is still dancing. BACK TO THE SELECT takes this player to the select, where it waits for the other; the other player's round stops with a prompt saying so, offering to follow (BACK TO THE SELECT) or to leave. When the other player leaves or the connection is lost, a prompt over the round or the select gives the reason and offers WAIT FOR ANOTHER PLAYER (the host: hosting again the same way) or BACK TO NETWORK (the player who joined), or CLOSE.

Either player can leave the versus select on their own: hold EXIT on the bar (or BACK) for two seconds, or press BACK once to raise their leave tag and then confirm. The other player gets the prompt above.

When the connection stops in a round, both devices stop the round half a second later and show WAITING FOR the other player, with a countdown once the connection has been silent for a second. If it comes back within 10 seconds, both devices show GET READY and go on together from where they stopped, the song included. Past 10 seconds both leave the match. A Bluetooth connection that breaks is made again by itself in that time (the host offers the game again, the other device connects again).

On Android a network game goes on while the app is behind another (a host waiting, a search, a session): the game keeps itself running with a foreground service while network play is on, and pumps the network while it is in the background. A round stays where it was meanwhile; the other device waits as for a drop, and both go on once the app is back in front. Evidence: `.claude/docs/engine/NETPLAY.md` "In the background (Android)".

## Friends

Friends find each other over the internet without a server: the game uses the BitTorrent DHT, a public table of addresses kept by millions of BitTorrent clients, to learn where a friend is, then connects to them directly. A friend is another device's key that both players accepted. The friends are kept in `net_friends.txt` beside the settings file.

To add a friend, one player gives the other their friend code (MY FRIEND CODE: 12 characters, `XXXX-XXXX-XXXX`) or their link (COPY THE LINK: `opengroove://friend/...`). The other picks ADD A FRIEND and types the code or pastes the code or link; a player met before is under RECENT PLAYERS there. The asked player sees the request with the asker's name and friend code and accepts or refuses. Both must be on the NETWORK screen: a request without an answer stops after two minutes. Opening a friend link (scanning the QR code with a phone's camera, tapping the link in a message, or giving it to the program as its argument) starts the game on ADD A FRIEND with that player asked; on Linux the desktop entry registers the `opengroove` scheme. A recent player becomes a friend at once (the key came through an encrypted session), and is asked to add this player back.

Two friends on the same local network find each other there directly: adding a friend, ONLINE and INVITE TO PLAY work without the internet.

A friend on the NETWORK screen at the same time shows as ONLINE within about a minute (the first lookup is slower on a device's first run, before it knows any DHT nodes). INVITE TO PLAY on their page asks them; they accept or decline, and on acceptance the two devices connect as for any other session, the inviting player hosting. An invitation reaches a player only on the NETWORK screen's lists; elsewhere (hosting, joining, typing) it is declined for them.

While the NETWORK screen is open the game also asks the router to forward its port to the device for an hour (removed when the screen closes), by PCP, NAT-PMP or UPnP, whichever the router speaks: it lets a friend behind a stricter router reach this one. A router that speaks none of them leaves it out. Two players who are both behind strict routers that forward nothing (many mobile networks) cannot reach each other this way.

What others can learn: the DHT's nodes see that this device's address asked for and announced some keys, but a friend pair's key is made from both devices' secret keys and changes every day, so nobody else can tell whose it is. A friend code is announced as long as the NETWORK screen is open, so anyone with the code can find that device's address while it is: give it only to friends. Everything between friends is encrypted; nothing outside the NETWORK screen is sent. The details are in [`.claude/docs/engine/NETPLAY.md`](../../.claude/docs/engine/NETPLAY.md) "Friends" and "The DHT".

## Watching

A third device can watch a game hosted on the local network (or over the internet with `--net-watch ADDRESS`): LOCAL NETWORK > WATCH A GAME. It plays each round on its own screen two seconds after the players, with their moves as the host judged them, and waits on the NETWORK screen between rounds. A spectator joins for the next round; one joining in a round waits for the round after it. The host takes up to four.

## A phone as a controller

The TV's game (a PC, an Android TV) picks LET A PHONE JOIN; the phone, running the game too, picks BE A CONTROLLER and the TV in the list. The phone then shows the battle buttons on its whole screen and the TV takes them as one more controller: player 2 beside a gamepad, player 1 alone, in the menus and in the rounds. The phone's Back stops it. The phone needs no disc of the same edition, but the game must run on it.

## Encryption

Everything two devices send each other is encrypted, over any link. Each device makes its own key the first time it plays over the network (`net_key` beside the settings file); a session starts with a key exchange and seals every later message. Nobody vouches for the keys: the two screens show the same six-digit check code unless a third party sits between the devices. The details are in [`.claude/docs/engine/NETPLAY.md`](../../.claude/docs/engine/NETPLAY.md) "Encryption".

## The rendezvous server

Rooms go through a small server, `opengroove-lobby` (built with the engine: `make build/opengroove-lobby`). It needs one UDP port reachable from the internet (37374 by default) and keeps nothing on disk:

    opengroove-lobby [--port N] [--quiet]

It pairs the players, tells each the other's addresses so they connect to each other directly, and forwards their traffic itself when their routers let nothing through. No server address is built into the game: give it with `--net-server HOST[:PORT]`, the `BUST_NET_SERVER` environment variable, or a `net.txt` file beside the settings file:

    server = lobby.example.org:37374

Without one the NETWORK screen leaves the rooms out; the local network, Bluetooth and the address rows still work.

## How the two devices stay together

Each device runs the whole round. What must be equal on both is the outcome: the scores, the gauges and the dancers' states. The pictures (the camera, the stage's effects) are each device's own.

In Bust a Groove a player's buttons only count at the bar's confirm beat, when the move entered during the bar is judged. Each device judges its own player there, against its own music and its own PRESS TIMING, and sends the result. The other device applies it when it arrives. Up to the next beat (about a third of a second) the delay changes nothing: the other dancer's move starts a little later and plays a little faster to land on its beat. Past that, the round waits for the result and catches up after. When one device's song runs behind the other's (Bluetooth headphones, a gap in the sound), the device ahead plays its own up to 2 % slower until they are in step again. After each confirm beat both devices compare their copies of each player's state; a difference is put right from the player's own device.

The select runs in lockstep: each device sends its player's buttons for each of the select's steps a few steps ahead, and a step runs once both devices' buttons for it are in, so both selects reach the same dancers and stage.

A PAL disc and an NTSC-U disc play each other: each device runs its own edition's clock and judges its own player as its edition does (the NTSC-U timing windows are a little shorter in seconds, as on the consoles). The Japanese edition plays only another Japanese disc, and a spectator needs its host's edition. Both devices need the same content (the same mods that change play); the game says so when they differ.

## Command line

| Option | Meaning |
|---|---|
| `--net-host [PORT]` | host on that UDP port (37373) straight away, no screen (the `--net-*` options skip the boot's logos and opening movie) |
| `--net-join ADDRESS` | join that address straight away (`lan`: the first game the local network's search finds) |
| `--net-server HOST[:PORT]` | the rendezvous server |
| `--net-room [CODE]` | create a room on the rendezvous server straight away (its code in the log), or join room CODE |
| `--net-ctrl-host [PORT]` | wait for a phone as a controller on that UDP port (37373) straight away |
| `--net-ctrl-join ADDRESS` | be the controller of the device at that address straight away |
| `--net-ctrl-bt-join [NAME]` | be the controller of the first nearby device waiting for one over Bluetooth (or the one named) |
| `--net-bt-host` | host over Bluetooth straight away |
| `--net-bt-join [NAME]` | join the first nearby device offering the game over Bluetooth (or the one named) |
| `--net-watch ADDRESS` | watch the rounds of the host at that address straight away |
| `--net-friend [CODE\|LINK]` | for tests: ask that friend code and invite once accepted, or with no code accept whoever asks and invites |
| `--net-auto` | for tests: the select chooses by itself, two rounds play (with `--autoplay`), each round's outcome is printed, then the program ends |

Two copies on one machine meet on the loopback: `--net-host 47391` in one, `--net-join 127.0.0.1:47391` in the other.
