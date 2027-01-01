/* bt_windows_le.h — Bluetooth LE on Windows 10 and later, for bt_windows.c: the search, the GATT stream to a host and the
 * game's own GATT service, through the Windows Runtime. */
#ifndef BUST_NET_BT_WINDOWS_LE_H
#define BUST_NET_BT_WINDOWS_LE_H

#include "bt.h"

#if BUST_BT_WINSOCK

#include <winsock2.h>   /* before windows.h, whose own sockets are the old ones */
#include <windows.h>

/* The Windows Runtime's functions (combase.dll): loaded at the first use, for the game to start on a Windows without them;
 * a test gives its own. */
typedef struct {
	HRESULT (WINAPI *initialize)(int type);
	void (WINAPI *uninitialize)(void);
	HRESULT (WINAPI *factory)(void *name, GUID const *id, void **out);
	HRESULT (WINAPI *activate)(void *name, void **out);
	HRESULT (WINAPI *string_make)(wchar_t const *text, UINT32 length, void **out);
	HRESULT (WINAPI *string_free)(void *string);
	wchar_t const *(WINAPI *string_text)(void *string, UINT32 *length);
} bust_winrt;
void bust_le_use(bust_winrt const *w);   /* before anything else here; the test's stays the caller's */

/* Whether this Windows has the LE interfaces (not whether a radio is there). */
bool bust_le_there(void);

/* The search: `heard` is called on the system's threads for each advertisement of the game's (the device's id, its name or
 * "", its signal); also for a scan response, whose name is a known device's or nobody's (`named` true: no new entry). */
typedef void (*bust_le_heard)(bust_bt_device const *d, bool named);
typedef struct bust_le_search bust_le_search;
/* On a thread of the caller's, which ends the search too (NULL: no LE radio, or it refused). */
bust_le_search *bust_le_search_begin(bust_le_heard heard);
void bust_le_search_end(bust_le_search *s);

/* The game's GATT service, offered from a thread of its own under the player's `name`; the guest's link once one
 * subscribed (taken once); the offer ended (a link taken stays). */
bool bust_le_host_start(char const *name);
bust_link *bust_le_host_accept(void);
void bust_le_host_stop(void);

/* Connecting to a device the search heard, on a thread of its own: started; asked every pass (as bust_bt_connect);
 * given up. */
bool bust_le_join_start(bust_bt_device const *d);
bust_link *bust_le_join_poll(bool *done, char *why, int cap);
void bust_le_join_cancel(void);

#endif
#endif
