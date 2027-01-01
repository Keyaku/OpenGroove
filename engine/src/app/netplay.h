/* netplay.h — the NETWORK screen and a netplay session's life in the app.
 *
 * The screen (EXTRA's NETWORK row) offers each way two devices meet: Bluetooth (host, or join a nearby device),
 * the local network (host, or join a host found by its beacon), the internet (host on a port, join an address), and a
 * phone as another device's controller (it waits on the local network and Bluetooth at once; the phone finds it on either).
 * Hosting
 * shows how to be reached and waits; joining lists what can be joined or asks for an address; either way a link is made
 * (net/link.h) and a session runs on it (net/session.h). Once the session is past its handshake the screen closes and the
 * app runs the versus select in lockstep (bust_netplay_select_*), then the rounds; a session that closes brings the screen
 * back with the reason. The screen draws with the menus' list component and their name entry (an address).
 * .claude/docs/engine/NETPLAY.md "The app".
 */
#ifndef BUST_APP_NETPLAY_H
#define BUST_APP_NETPLAY_H

#include "../game/records.h"
#include "../gfx/gfx.h"
#include "../net/bt.h"
#include "../net/discover.h"
#include "../net/presence.h"
#include "../net/rendezvous.h"
#include "../net/session.h"
#include "frontend_draw.h"
#include "net_recent.h"

typedef enum { BUST_NP_BLUETOOTH = 0, BUST_NP_LAN, BUST_NP_INTERNET } bust_np_way;

typedef enum {
	BUST_NP_MENU = 0,          /* the ways */
	BUST_NP_FIND,              /* joining: the hosts found (LAN) or the nearby devices offering the game (Bluetooth) */
	BUST_NP_ENTER,             /* joining: an address typed */
	BUST_NP_WAIT,              /* hosting: how to be reached, waiting */
	BUST_NP_JOIN,              /* joining: the link connecting */
	BUST_NP_MESSAGE,           /* why it stopped */
	BUST_NP_WATCHING,          /* a spectator between rounds */
	BUST_NP_FRIEND,            /* one friend: there or not, invite, remove */
	BUST_NP_ADD,               /* adding a friend: a code, a link, a recent player */
	BUST_NP_MY_CODE,           /* this device's friend code and link */
	BUST_NP_QR,                /* the link as a QR code */
	BUST_NP_REQUEST,           /* someone asks to be friends */
	BUST_NP_INVITED,           /* a friend invites this device */
	BUST_NP_INVITING           /* this device invited a friend: waiting for the answer */
} bust_np_screen;

/* (--net-friend) how the screen answers by itself */
typedef enum { BUST_NP_BY_HAND = 0, BUST_NP_ACCEPTS, BUST_NP_INVITES } bust_np_friend_test;

/* A friend kept (net_friends.txt beside the settings: "OGF1", then a line each: the identity key's 64 hexadecimal digits, then
 * the name to the line's end). */
typedef struct {
	u8 pub[32];
	char name[BUST_FRIEND_NAME];
} bust_net_friend;

enum {
	BUST_NP_ROWS = 32,
	BUST_NP_EDIT = 47,         /* an address's characters */
	BUST_NP_FE_RING = 256,     /* the select's inputs held */
	BUST_NP_FE_DELAY = 4,      /* the select's ticks this side's input runs ahead of its tick, at least: 80 ms at the game's rate */
	BUST_NP_FE_DELAY_MAX = 10, /* at most (a slow link's: bust_netplay_select_begin from the round trip) */
	BUST_NP_FE_SLACK = 8,      /* past its delay, the most this side may run ahead (a slower other side's clock) */
	BUST_NP_WATCHERS = 4,      /* a host's spectators */
	BUST_NP_WATCH_DELAY_US = 2000000   /* a spectator's round starts this long after the players' */
};

typedef struct {
	/* who this device is (the app's, before the screen opens): the handshake's fields and the encryption's identity */
	bust_msg_hello hello;
	bust_net_identity identity;
	bool identity_on;          /* loaded (else each session makes its own) */
	/* the players met before (app/net_recent.h): the screen's RECENT rows, the tally */
	bust_net_recents recents;
	char recent_path[1024];    /* the file ("" none: kept for this run only) */
	char joined[BUST_NET_RECENT_ADDRESS];   /* the address this device joined the session at ("" it hosted, or not by address) */
	bool met;                  /* this session's opponent recorded */
	bust_records records;      /* the select's lock: this device's flags with the other's (bust_netplay_select_begin) */
	/* friends (net/presence.h): the list, and the presence while the screen is open */
	bust_net_friend friends[BUST_FRIENDS];
	int friend_count;
	char friends_path[1024];   /* "" none: kept for this run only */
	char dht_path[1024];       /* the DHT's nodes from the last run (net_dht.txt) */
	bust_presence pr;
	bool pr_boot;              /* the bootstrap nodes given to this presence */
	u64 pr_retry_at;
	bust_np_friend_test friend_test;
	bool lan_first;            /* (--net-join lan) the first game the search finds is joined */
	bool no_presence;          /* the command line's sessions and the tests: no presence */
	u64 pr_started;
	bool pm_asked, pm_taken, pm_told;   /* the router asked to forward the presence's port (net/portmap.h); its answer taken; its refusal logged */
	u64 pm_at;                 /* when the mapping was made (renewed after half its lease) */
	int friend_sel;            /* FRIEND's friend */
	bool entering_friend;      /* ENTER: a friend code */
	char fcode[BUST_FRIEND_CODE + 3];
	bust_np_screen back_to;    /* where a prompt (REQUEST, INVITED) goes back to */
	char link[128];            /* a friend link opened with the game, taken once the presence is on */
	/* the screen */
	bool open;
	bust_np_screen screen;
	bust_np_way way;
	int cursor;                /* the row under the cursor (a selectable one) */
	int cue;                   /* the last input's menu cue (BUST_FE_SEL_CUE_*), 0 none */
	bool left;                 /* the last input closed the screen */
	char message[2][80];       /* MESSAGE's lines */
	char addresses[4][48];     /* WAIT: how this device is reached */
	int address_count;
	/* ENTER: an address or a room's code being typed */
	char edit[BUST_NP_EDIT + 1];
	char code[BUST_RZ_CODE + 1];
	bool entering_code;
	int place, gx, gy;
	/* the internet's rendezvous server ("host[:port]", the app's: --net-server, BUST_NET_SERVER, net.txt), and a request to it */
	char server[96];
	bust_rendezvous rz;
	bool rz_on;
	/* the ways */
	bust_bt_state bt_state;
	u64 bt_state_at;
	bool radio_on;             /* the radio's switch (bust_net_radio_on), read with the Bluetooth's state */
	bust_discover lan;
	bool lan_on;
	bool hearing, awake;       /* the Wi-Fi's multicasts asked for, its power saving off (bust_net_multicast, bust_net_wifi_awake) */
	bust_bt_device bt[BUST_BT_DEVICES];   /* the nearby devices offering the game */
	int bt_count;
	u64 bt_listed_at;
	bool bt_scanning;
	bool bt_hosting;
	bool bt_joining;
	bust_bt_device bt_target;
	bool bt_relinking;         /* a session's Bluetooth link broke: offering again (host) or connecting again (guest) */
	int bt_retry;              /* a Bluetooth row (its action) waiting on the player's permission: done once it comes */
	bool bt_ctrl_wait;         /* a controller's wait or search without Bluetooth yet: Bluetooth joins once it is allowed */
	u64 bt_perm_at;            /* when the permission was last read */
	int ctrl;                  /* a phone as a controller: 1 this device waits for one (the TV), 2 this device is one; 0 netplay */
	/* spectators: this device watches another's rounds, or hosts rounds others watch */
	bool watch;                /* this device is a spectator */
	bool more_on;              /* the host's UDP link takes spectators beside its guest */
	bust_session watcher[BUST_NP_WATCHERS];
	bool watcher_on[BUST_NP_WATCHERS];
	u16 watcher_round[BUST_NP_WATCHERS];   /* the round last sent to each (0 none) */
	u64 progress_at;
	u64 bt_relink_at;          /* the last try to offer again */
	/* the session */
	bool session_on;
	bust_session session;
	u64 now;
	bool closed_seen;          /* the app took the session's end (bust_netplay_closed) */
	/* the select in lockstep: each side's input by the select's tick */
	bool select_on;
	u32 fe_next;               /* the next tick to run */
	u32 fe_mine;               /* this side's inputs known up to (exclusive) */
	u32 fe_theirs;             /* the other side's */
	u32 fe_delay;              /* this side's input delay in ticks, from the round trip at the select's start */
	u16 fe_gen;                /* the select's generation (the session's round count at its start): the other side's inputs of another are skipped */
	u16 fe_carry;              /* this side's presses not yet in a tick (while it waits for the other) */
	u16 fe_pressed[2][BUST_NP_FE_RING];
	u16 fe_held[2][BUST_NP_FE_RING];
	u8 fe_point[2][BUST_NP_FE_RING];   /* a tapped cell + 1 */
	u8 fe_stage[2][BUST_NP_FE_RING];   /* a tapped stage + 1 */
	u8 fe_carry_point, fe_carry_stage;
	/* the round */
	bool round_wait;           /* the select ended here; the host's set-up has not come (guest) */
	bool end_sent;             /* this side's choice at the round's end went out */
} bust_netplay;

/* The screen (the menu's NETWORK row). */
void bust_netplay_open(bust_netplay *np);
/* For tests (--net-friend): the screen open, asking `who` (a code or a link) to be friends and inviting them once there, or
 * (`who` empty) accepting whoever asks and invites. False when `who` is neither. */
bool bust_netplay_friend_test(bust_netplay *np, char const *who);
/* A friend link (opengroove://friend/KEY) opened with the game: once the presence is on, that player asked to be friends,
 * on ADD A FRIEND. */
void bust_netplay_link(bust_netplay *np, char const *link);
/* Everything off: the screen, the links, the session (LEAVE sent). */
void bust_netplay_close(bust_netplay *np);
/* The same as the program ends: the port the router forwards is taken down first (a second at most). */
void bust_netplay_quit(bust_netplay *np);
/* The screen on its message (why a session stopped), OK back to the ways. */
void bust_netplay_message(bust_netplay *np, char const *line0, char const *line1);
/* The screen's buttons (BUST_PAD_*); true when taken. */
bool bust_netplay_input(bust_netplay *np, u32 pressed);
/* A tap or the mouse on hit `row` of the screen shown (BUST_HIT_LIST: a list's row, or ENTER's grid cell, then its three
 * buttons): the cursor goes there; false when it is no row to confirm (a heading, a line, the entry's field). */
bool bust_netplay_point(bust_netplay *np, int row);
/* Hosts again the way a session that ended was hosted (its WAIT screen): Bluetooth, the local network or a port. */
void bust_netplay_host_again(bust_netplay *np, bust_np_way way);
/* Typed text and the editing keys while an address is entered; true when taken. */
bool bust_netplay_type(bust_netplay *np, char const *text, bool backspace, bool enter, bool escape);
bool bust_netplay_typing(bust_netplay const *np);
/* The screen in the menus' look, in the frame's polygon pass; false when nothing was drawn (no font). */
bool bust_netplay_draw_art(bust_netplay *np, bust_renderer *r, bust_fe_art const *art, u32 ticks);
/* The rows as text (the help's and the automation's): their count, the cursor's row and the title. */
int bust_netplay_rows(bust_netplay const *np, char rows[][64], int max, int *cursor, char *title, int title_size);

/* The ways, the link and the session at time `now_us`; every pass. */
void bust_netplay_pump(bust_netplay *np, u64 now_us);
/* A session past its handshake: the select and the rounds are the app's. */
bool bust_netplay_live(bust_netplay const *np);
/* The session closed and the app has not taken it yet: true once (the screen comes back with the reason). */
bool bust_netplay_closed(bust_netplay *np);
/* The other player's name. */
char const *bust_netplay_peer(bust_netplay const *np);
/* A controller's session past its handshake: 1 this device takes a phone's buttons as a pad, 2 this device is the phone;
 * 0 none (netplay, or not yet). */
int bust_netplay_controller(bust_netplay const *np);
/* A spectator's session past its handshake. */
bool bust_netplay_watching(bust_netplay const *np);
/* The spectator's screen again between rounds. */
void bust_netplay_watch_screen(bust_netplay *np);
/* The host's spectators: a round's set-up and start (each sent once a round), a resolved pulse, how far the round has
 * run; how many watch. */
void bust_netplay_watchers_round(bust_netplay *np, bust_msg_round const *setup, u64 start_at);
void bust_netplay_watchers_item(bust_netplay *np, bust_net_watch const *w);
void bust_netplay_watchers_progress(bust_netplay *np, u32 tick);
int bust_netplay_watchers(bust_netplay const *np);
/* The other player among the recent ones (their tally), NULL before the handshake. */
bust_net_recent const *bust_netplay_rival(bust_netplay const *np);
/* A round's end: 1 this device's player won, 0 a draw, -1 lost; the tally kept. */
void bust_netplay_round_result(bust_netplay *np, int result);

/* Straight to a session (the command line's --net-host / --net-join): host on `port`, or join `address`. */
bool bust_netplay_host_udp(bust_netplay *np, u16 port);
bool bust_netplay_join_udp(bust_netplay *np, char const *address);
/* The local network searched (JOIN A GAME) and its first game joined. */
bool bust_netplay_join_lan(bust_netplay *np);

/* The select in lockstep. begin: tick 0, the lock's records merged. local: this side's input for the next of its ticks
 * (each game frame that passed): presses, held buttons, a tapped cell and stage (+ 1, 0 none). next: the next tick both sides'
 * inputs are in, by side (false: none yet). */
void bust_netplay_select_begin(bust_netplay *np, bust_records const *mine);
void bust_netplay_select_local(bust_netplay *np, u16 pressed, u16 held, u8 point, u8 stage);
bool bust_netplay_select_next(bust_netplay *np, bust_session_fe out[2]);
/* How many select ticks a pass runs: the `elapsed` ticks of its own time, and as many more (one a tick) while the select runs
 * behind this side's schedule; a burst of the other side's inputs is played out over the next passes, not in one picture. */
int bust_netplay_select_budget(bust_netplay const *np, int elapsed);
void bust_netplay_select_end(bust_netplay *np);

#endif
