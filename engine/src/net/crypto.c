/* crypto.c — netplay's encryption: a device's identity, the session's key exchange, sealed messages. */
#include "crypto.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#include <bcrypt.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

#include "monocypher.h"

static char const KX_LABEL[] = "OpenGroove netplay key exchange 1";
static u8 const FILE_MAGIC[4] = { 'O', 'G', 'K', '1' };

void bust_net_wipe(void *const p, size_t const n) { crypto_wipe(p, n); }

bool bust_net_random(void *const out, size_t const n)
{
#if BUST_MACHINE_RANDOM
	return bust_machine_random(out, n);
#elif defined(__APPLE__)
	arc4random_buf(out, n);
	return true;
#elif defined(_WIN32)
	return BCryptGenRandom(NULL, (PUCHAR)out, (ULONG)n, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
#else
	int const fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		return false;
	}
	u8 *const p = out;
	size_t got = 0;
	while (got < n) {
		ssize_t const r = read(fd, p + got, n - got);
		if (r <= 0) {
			break;
		}
		got += (size_t)r;
	}
	close(fd);
	return got == n;
#endif
}

bool bust_net_identity_new(bust_net_identity *const id)
{
	if (!bust_net_random(id->secret, sizeof(id->secret))) {
		return false;
	}
	crypto_x25519_public_key(id->pub, id->secret);
	return true;
}

static bool identity_read(bust_net_identity *const id, char const *const path)
{
	FILE *const f = fopen(path, "rb");
	if (!f) {
		return false;
	}
	u8 buf[4 + BUST_NET_KEY];
	size_t const n = fread(buf, 1, sizeof(buf), f);
	fclose(f);
	bool const ok = n == sizeof(buf) && !memcmp(buf, FILE_MAGIC, 4);
	if (ok) {
		memcpy(id->secret, buf + 4, BUST_NET_KEY);
		crypto_x25519_public_key(id->pub, id->secret);
	}
	crypto_wipe(buf, sizeof(buf));
	return ok;
}

static void identity_write(bust_net_identity const *const id, char const *const path)
{
	u8 buf[4 + BUST_NET_KEY];
	memcpy(buf, FILE_MAGIC, 4);
	memcpy(buf + 4, id->secret, BUST_NET_KEY);
#if defined(_WIN32)
	FILE *const f = fopen(path, "wb");
#else
	int const fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);   /* the owner's alone */
	FILE *const f = fd >= 0 ? fdopen(fd, "wb") : NULL;
	if (fd >= 0 && !f) {
		close(fd);
	}
#endif
	if (f) {
		if (fwrite(buf, 1, sizeof(buf), f) != sizeof(buf)) {
			bust_log("net: the identity could not be written to %s", path);
		}
		fclose(f);
	} else {
		bust_log("net: the identity could not be written to %s (this run's alone)", path);
	}
	crypto_wipe(buf, sizeof(buf));
}

bool bust_net_identity_load(bust_net_identity *const id, char const *const path)
{
	if (path && identity_read(id, path)) {
		return true;
	}
	if (!bust_net_identity_new(id)) {
		return false;
	}
	if (path) {
		identity_write(id, path);
	}
	return true;
}

void bust_net_fingerprint(u8 const pub[BUST_NET_KEY], char out[9])
{
	u8 h[4];
	crypto_blake2b(h, sizeof(h), pub, BUST_NET_KEY);
	snprintf(out, 9, "%02X%02X%02X%02X", h[0], h[1], h[2], h[3]);
}

bool bust_net_kx_begin(bust_net_kx *const kx, bust_net_identity const *const id)
{
	if (id) {
		kx->id = *id;
	} else if (!bust_net_identity_new(&kx->id)) {
		return false;
	}
	if (!bust_net_random(kx->e_secret, sizeof(kx->e_secret))) {
		return false;
	}
	crypto_x25519_public_key(kx->e_pub, kx->e_secret);
	return true;
}

static bool all_zero(u8 const k[BUST_NET_KEY])
{
	u8 const zero[BUST_NET_KEY] = { 0 };
	return crypto_verify32(k, zero) == 0;
}

bool bust_net_kx_finish(bust_net_kx *const kx, int const side, u8 const their_e[BUST_NET_KEY], u8 const their_s[BUST_NET_KEY],
	bust_net_keys *const out)
{
	memset(out, 0, sizeof(*out));
	bool const host = side == 0;
	/* the transcript: both halves, the host's first */
	u8 t[sizeof(KX_LABEL) - 1 + 4 * BUST_NET_KEY];
	size_t const label = sizeof(KX_LABEL) - 1;
	memcpy(t, KX_LABEL, label);
	memcpy(t + label, host ? kx->e_pub : their_e, BUST_NET_KEY);
	memcpy(t + label + BUST_NET_KEY, host ? kx->id.pub : their_s, BUST_NET_KEY);
	memcpy(t + label + 2 * BUST_NET_KEY, host ? their_e : kx->e_pub, BUST_NET_KEY);
	memcpy(t + label + 3 * BUST_NET_KEY, host ? their_s : kx->id.pub, BUST_NET_KEY);
	u8 h[64];
	crypto_blake2b(h, sizeof(h), t, sizeof(t));
	/* ee, then the host's ephemeral with the guest's identity, then the host's identity with the guest's ephemeral */
	u8 dh[3 * BUST_NET_KEY];
	crypto_x25519(dh, kx->e_secret, their_e);
	if (host) {
		crypto_x25519(dh + BUST_NET_KEY, kx->e_secret, their_s);
		crypto_x25519(dh + 2 * BUST_NET_KEY, kx->id.secret, their_e);
	} else {
		crypto_x25519(dh + BUST_NET_KEY, kx->id.secret, their_e);
		crypto_x25519(dh + 2 * BUST_NET_KEY, kx->e_secret, their_s);
	}
	crypto_wipe(kx->e_secret, sizeof(kx->e_secret));
	bool const ok = !all_zero(dh) && !all_zero(dh + BUST_NET_KEY) && !all_zero(dh + 2 * BUST_NET_KEY);
	if (!ok) {
		crypto_wipe(dh, sizeof(dh));
		return false;
	}
	u8 okm[64];
	crypto_blake2b_keyed(okm, sizeof(okm), h, sizeof(h), dh, sizeof(dh));
	crypto_wipe(dh, sizeof(dh));
	memcpy(host ? out->tx : out->rx, okm, BUST_NET_KEY);        /* host to guest */
	memcpy(host ? out->rx : out->tx, okm + BUST_NET_KEY, BUST_NET_KEY);   /* guest to host */
	static u8 const resume_label[] = "resume";
	u8 extra[BUST_NET_KEY + 8 + 4];
	crypto_blake2b_keyed(extra, sizeof(extra), okm, sizeof(okm), resume_label, sizeof(resume_label) - 1);
	memcpy(out->resume, extra, BUST_NET_KEY);
	memcpy(out->token, extra + BUST_NET_KEY, 8);
	out->code = rd32(extra + BUST_NET_KEY + 8) % 1000000u;
	crypto_wipe(okm, sizeof(okm));
	crypto_wipe(extra, sizeof(extra));
	return true;
}

static void nonce_of(u64 const n, u8 nonce[24])
{
	memset(nonce, 0, 24);
	wr32(nonce, (u32)n);
	wr32(nonce + 4, (u32)(n >> 32));
}

int bust_net_seal(bust_net_keys *const k, u8 const *const in, int const n, u8 *const out, int const cap)
{
	if (n < 0 || n + BUST_NET_MAC > cap) {
		return 0;
	}
	u8 nonce[24];
	nonce_of(k->tx_n++, nonce);
	crypto_aead_lock(out, out + n, k->tx, nonce, NULL, 0, in, (size_t)n);
	return n + BUST_NET_MAC;
}

int bust_net_open(bust_net_keys *const k, u8 const *const in, int const n, u8 *const out, int const cap)
{
	int const plain = n - BUST_NET_MAC;
	if (plain < 0 || plain > cap) {
		return -1;
	}
	u8 nonce[24];
	nonce_of(k->rx_n, nonce);
	if (crypto_aead_unlock(out, in + plain, k->rx, nonce, NULL, 0, in, (size_t)plain) != 0) {
		return -1;
	}
	k->rx_n++;
	return plain;
}

int bust_net_seal_once(u8 const key[BUST_NET_KEY], u8 const *const in, int const n, u8 *const out, int const cap)
{
	if (n < 0 || 24 + n + BUST_NET_MAC > cap || !bust_net_random(out, 24)) {
		return 0;
	}
	crypto_aead_lock(out + 24, out + 24 + n, key, out, NULL, 0, in, (size_t)n);
	return 24 + n + BUST_NET_MAC;
}

int bust_net_open_once(u8 const key[BUST_NET_KEY], u8 const *const in, int const n, u8 *const out, int const cap)
{
	int const plain = n - 24 - BUST_NET_MAC;
	if (plain < 0 || plain > cap) {
		return -1;
	}
	return crypto_aead_unlock(out, in + 24 + plain, key, in, NULL, 0, in + 24, (size_t)plain) == 0 ? plain : -1;
}
