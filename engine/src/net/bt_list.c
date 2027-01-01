/* bt_list.c — the nearby devices' list, shared by the Bluetooth backends (net/bt.h). */
#include "bt.h"

#include <string.h>
#include <strings.h>

/* Nearer first (a stronger signal; an unknown one last), then by name. */
static bool before(bust_bt_device const *const a, bust_bt_device const *const b)
{
	int const ra = a->rssi ? a->rssi : -1000, rb = b->rssi ? b->rssi : -1000;
	if (ra != rb) {
		return ra > rb;
	}
	return strcasecmp(a->name, b->name) < 0;
}

static void sort(bust_bt_device *const list, int const count)
{
	for (int i = 1; i < count; i++) {
		bust_bt_device const d = list[i];
		int j = i;
		while (j > 0 && before(&d, &list[j - 1])) {
			list[j] = list[j - 1];
			j--;
		}
		list[j] = d;
	}
}

int bust_bt_list_heard(bust_bt_device *const list, int count, int const max, bust_bt_device const *const d)
{
	int at = -1;
	for (int i = 0; i < count; i++) {
		if (!strcmp(list[i].id, d->id)) {
			at = i;
			break;
		}
	}
	if (at < 0) {
		if (count >= max) {
			return count;
		}
		at = count++;
		list[at] = *d;
	} else {
		bust_bt_device *const e = &list[at];
		if (d->name[0]) {
			memcpy(e->name, d->name, sizeof(e->name));
		}
		e->le = e->le || d->le;
		e->classic = e->classic || d->classic;
		if (d->rssi) {
			e->rssi = d->rssi;
		}
		e->seen_us = d->seen_us;
	}
	sort(list, count);
	return count;
}

int bust_bt_list_fresh(bust_bt_device *const list, int const count, u64 const now_us)
{
	int n = 0;
	for (int i = 0; i < count; i++) {
		if (now_us - list[i].seen_us <= (u64)BUST_BT_GONE_US || list[i].seen_us > now_us) {
			list[n++] = list[i];
		}
	}
	return n;
}

int bust_bt_name_cut(char const *const text, int const len, int const max)
{
	if (len <= max) {
		return len;
	}
	int n = max;
	while (n > 0 && ((u8)text[n] & 0xc0) == 0x80) {   /* a character's second byte or a later one */
		n--;
	}
	return n;
}
