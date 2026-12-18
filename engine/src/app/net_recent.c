/* net_recent.c — the players this device played over the network. */
#include "net_recent.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int hex_digit(char const c)
{
	return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

/* One line as an opponent; false when it is not one. */
static bool parse(char *const line, bust_net_recent *const e)
{
	memset(e, 0, sizeof(*e));
	for (int i = 0; i < 32; i++) {
		int const hi = hex_digit(line[2 * i]), lo = hi < 0 ? -1 : hex_digit(line[2 * i + 1]);
		if (lo < 0) {
			return false;
		}
		e->key[i] = (u8)(hi << 4 | lo);
	}
	char *p = line + 64;
	unsigned wins = 0, losses = 0, draws = 0;
	unsigned long long when = 0;
	char address[BUST_NET_RECENT_ADDRESS];
	int used = 0;
	if (sscanf(p, " %u %u %u %llu %47s %n", &wins, &losses, &draws, &when, address, &used) < 5 || used <= 0) {
		return false;
	}
	p += used;
	p[strcspn(p, "\r\n")] = 0;
	e->wins = (u16)(wins > 65535u ? 65535u : wins);
	e->losses = (u16)(losses > 65535u ? 65535u : losses);
	e->draws = (u16)(draws > 65535u ? 65535u : draws);
	e->when = when;
	snprintf(e->address, sizeof(e->address), "%s", strcmp(address, "-") ? address : "");
	snprintf(e->name, sizeof(e->name), "%s", p);
	return true;
}

void bust_net_recent_load(bust_net_recents *const r, char const *const path)
{
	memset(r, 0, sizeof(*r));
	FILE *const f = path ? fopen(path, "r") : NULL;
	if (!f) {
		return;
	}
	char line[256];
	if (!fgets(line, sizeof(line), f) || strncmp(line, "OGR1", 4) != 0) {
		fclose(f);
		return;
	}
	while (r->count < BUST_NET_RECENT && fgets(line, sizeof(line), f)) {
		if (strlen(line) >= 64 && parse(line, &r->e[r->count])) {
			r->count++;
		}
	}
	fclose(f);
}

bool bust_net_recent_save(bust_net_recents const *const r, char const *const path)
{
	FILE *const f = path ? fopen(path, "w") : NULL;
	if (!f) {
		return false;
	}
	fputs("OGR1\n", f);
	for (int i = 0; i < r->count; i++) {
		bust_net_recent const *const e = &r->e[i];
		for (int k = 0; k < 32; k++) {
			fprintf(f, "%02x", e->key[k]);
		}
		char name[BUST_NET_RECENT_NAME];
		snprintf(name, sizeof(name), "%s", e->name);
		name[strcspn(name, "\r\n")] = 0;
		fprintf(f, " %u %u %u %llu %s %s\n", (unsigned)e->wins, (unsigned)e->losses, (unsigned)e->draws, (unsigned long long)e->when,
			e->address[0] ? e->address : "-", name);
	}
	return fclose(f) == 0;
}

bust_net_recent *bust_net_recent_find(bust_net_recents *const r, u8 const key[32])
{
	for (int i = 0; i < r->count; i++) {
		if (!memcmp(r->e[i].key, key, 32)) {
			return &r->e[i];
		}
	}
	return NULL;
}

bust_net_recent *bust_net_recent_meet(bust_net_recents *const r, u8 const key[32], char const *const name, char const *const address, u64 const when)
{
	bust_net_recent e;
	bust_net_recent const *const known = bust_net_recent_find(r, key);
	if (known) {
		e = *known;
	} else {
		memset(&e, 0, sizeof(e));
		memcpy(e.key, key, 32);
	}
	if (name && name[0]) {
		snprintf(e.name, sizeof(e.name), "%s", name);
	}
	if (address) {
		snprintf(e.address, sizeof(e.address), "%s", address);
	}
	e.when = when;
	/* to the front: the others move down over its old place (or the last one's) */
	int const from = known ? (int)(known - r->e) : (r->count < BUST_NET_RECENT ? r->count++ : BUST_NET_RECENT - 1);
	memmove(&r->e[1], &r->e[0], (size_t)from * sizeof(r->e[0]));
	r->e[0] = e;
	return &r->e[0];
}

void bust_net_recent_result(bust_net_recents *const r, u8 const key[32], int const result)
{
	bust_net_recent *const e = bust_net_recent_find(r, key);
	if (!e) {
		return;
	}
	if (result > 0 && e->wins < 65535u) {
		e->wins++;
	} else if (result < 0 && e->losses < 65535u) {
		e->losses++;
	} else if (result == 0 && e->draws < 65535u) {
		e->draws++;
	}
}
