/* random.c — the netplay keys' randomness (util/machine.h BUST_MACHINE_RANDOM). The system gives a program none: the C
 * library's getentropy is a generator started from the clock's second. What two consoles, or two starts, do not share
 * goes through a hash instead: the clock in microseconds, how long the scheduler takes over a run of short sleeps, the
 * radio's own address, the memory and the battery as they stand, and every earlier answer. */
#include <string.h>

#include <psppower.h>
#include <psprtc.h>
#include <pspsysmem.h>
#include <pspthreadman.h>
#include <pspwlan.h>

#include "monocypher.h"

#include "util/bust_a_groove.h"
#include "util/machine.h"

enum { SLEEPS = 64, STATE = 64 };

bool bust_machine_random(void *const out, size_t const n)
{
	static u8 state[STATE];
	struct {
		u8 before[STATE];
		u64 tick;
		u32 slept[SLEEPS];
		u8 mac[8];
		int free, largest, battery, volts, degrees;
		void *stack;
	} in;
	memset(&in, 0, sizeof in);
	memcpy(in.before, state, sizeof state);
	sceRtcGetCurrentTick(&in.tick);
	for (int i = 0; i < SLEEPS; i++) {
		sceKernelDelayThread(50);
		in.slept[i] = sceKernelGetSystemTimeLow();
	}
	sceWlanGetEtherAddr(in.mac);
	in.free = (int)sceKernelTotalFreeMemSize();
	in.largest = (int)sceKernelMaxFreeMemSize();
	in.battery = scePowerGetBatteryLifePercent();
	in.volts = scePowerGetBatteryVolt();
	in.degrees = scePowerGetBatteryTemp();
	in.stack = &in;
	crypto_blake2b(state, sizeof state, (u8 const *)&in, sizeof in);
	crypto_wipe(&in, sizeof in);
	u8 *const p = out;
	for (size_t at = 0; at < n; at += 32) {   /* each part a hash of the state and its place; the state itself is not told */
		u8 from[STATE + 8], part[32];
		memcpy(from, state, sizeof state);
		u64 const place = at + 1;
		memcpy(from + STATE, &place, sizeof place);
		crypto_blake2b(part, sizeof part, from, sizeof from);
		memcpy(p + at, part, n - at < sizeof part ? n - at : sizeof part);
		crypto_wipe(from, sizeof from);
		crypto_wipe(part, sizeof part);
	}
	return true;
}
