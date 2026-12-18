/* bt_none.c — Bluetooth for netplay where the build has no backend: no adapter. */
#include "bt.h"

#if BUST_BT_NONE

#include <stdio.h>

bust_bt_state bust_bt_state_now(void) { return BUST_BT_ABSENT; }
bool bust_bt_permitted(void) { return true; }
char const *bust_bt_backend(void) { return "none"; }

bool bust_bt_scan_start(char *const why, int const cap)
{
	snprintf(why, (size_t)cap, "this build has no Bluetooth");
	return false;
}

int bust_bt_nearby(bust_bt_device *const out, int const max)
{
	(void)out;
	(void)max;
	return 0;
}

void bust_bt_scan_stop(void) {}

bool bust_bt_host_start(char const *const name, char *const why, int const cap)
{
	(void)name;
	snprintf(why, (size_t)cap, "this build has no Bluetooth");
	return false;
}

bust_link *bust_bt_host_accept(void) { return NULL; }
void bust_bt_host_stop(void) {}

bust_link *bust_bt_connect(bust_bt_device const *const d, bool *const done, char *const why, int const cap)
{
	(void)d;
	*done = true;
	snprintf(why, (size_t)cap, "this build has no Bluetooth");
	return NULL;
}

void bust_bt_connect_cancel(void) {}

#endif
