/* crypto.h — netplay's encryption: a device's identity, the session's key exchange, sealed messages (Monocypher:
 * third_party/monocypher).
 *
 * Each device keeps one identity, an X25519 key pair (the secret in a file beside the settings, made on first use). A
 * session starts with KEY each way, in clear: a fresh ephemeral public key and the identity's public key. Both ends then
 * mix three X25519 results (ephemeral with ephemeral, the host's ephemeral with the guest's identity, the host's identity
 * with the guest's ephemeral) into BLAKE2b, keyed by the hash of both KEYs: two keys, one each way. Every later message
 * is sealed with XChaCha20-Poly1305 under its direction's key, the nonce the count of messages sealed before it in that
 * direction (the links deliver in order, once); a message that does not open ends the session. With no authority to vouch
 * for identities, an identity is trusted on first use: the other's public key is remembered with what was played
 * against it (app/netplay.h's recent opponents). .claude/docs/engine/NETPLAY.md "Encryption".
 */
#ifndef BUST_NET_CRYPTO_H
#define BUST_NET_CRYPTO_H

#include "../util/bust_a_groove.h"

enum {
	BUST_NET_KEY = 32,         /* an X25519 key, a session key */
	BUST_NET_MAC = 16,         /* a sealed message's tag */
	BUST_NET_KX_VERSION = 1    /* the key exchange's version (KEY's first field) */
};

typedef struct {
	u8 secret[BUST_NET_KEY];
	u8 pub[BUST_NET_KEY];
} bust_net_identity;

/* A session's keys once both KEYs are in. */
typedef struct {
	u8 tx[BUST_NET_KEY];       /* this end's sending key */
	u8 rx[BUST_NET_KEY];       /* the other end's */
	u64 tx_n, rx_n;            /* the messages sealed and opened so far: the next nonces */
	u8 resume[BUST_NET_KEY];   /* the key a RESUME is sealed with (a new link for the same session) */
	u8 token[8];               /* the session's name on a new link (RESUME's, in clear) */
	u32 code;                  /* the session's check code: the same six digits on both screens, unless someone sits between */
} bust_net_keys;

/* The key exchange in progress: this session's ephemeral pair. */
typedef struct {
	u8 e_secret[BUST_NET_KEY];
	u8 e_pub[BUST_NET_KEY];
	bust_net_identity id;
} bust_net_kx;

/* The system's randomness (arc4random_buf, BCryptGenRandom, /dev/urandom). False when there is none. */
bool bust_net_random(void *out, size_t n);
/* A fresh identity. */
bool bust_net_identity_new(bust_net_identity *id);
/* The identity in `path` (the secret's 32 bytes after "OGK1"), made and written (owner-only) when the file is missing or
 * not one. False only when no randomness is to be had; a file that cannot be written leaves the identity for this run. */
bool bust_net_identity_load(bust_net_identity *id, char const *path);
/* A public key's short form for people: 8 hexadecimal digits of its hash. */
void bust_net_fingerprint(u8 const pub[BUST_NET_KEY], char out[9]);

/* This end's half: a fresh ephemeral pair beside the identity (NULL: a fresh identity too, for this session only). */
bool bust_net_kx_begin(bust_net_kx *kx, bust_net_identity const *id);
/* Both halves in: the keys. `side` 0 the host, 1 the guest; `their_e` and `their_s` the other's ephemeral and identity
 * keys. False (nothing usable) when a shared secret is all zeros (a key of low order). The ephemeral secret is wiped. */
bool bust_net_kx_finish(bust_net_kx *kx, int side, u8 const their_e[BUST_NET_KEY], u8 const their_s[BUST_NET_KEY], bust_net_keys *out);

/* Seals `n` bytes into `out` (n + BUST_NET_MAC, at most `cap`): the ciphertext, then the tag. The count of bytes, 0 when
 * `out` is too small. */
int bust_net_seal(bust_net_keys *k, u8 const *in, int n, u8 *out, int cap);
/* Opens a sealed message into `out`: the plain bytes' count, -1 when it does not open (a forgery, a message lost or
 * repeated, other keys). */
int bust_net_open(bust_net_keys *k, u8 const *in, int n, u8 *out, int cap);

/* A message sealed outside the stream (RESUME): under `key`, with a random 24-byte nonce carried in front. `out` gets
 * 24 + n + 16 bytes; open gives the plain count or -1. */
int bust_net_seal_once(u8 const key[BUST_NET_KEY], u8 const *in, int n, u8 *out, int cap);
int bust_net_open_once(u8 const key[BUST_NET_KEY], u8 const *in, int n, u8 *out, int cap);

void bust_net_wipe(void *p, size_t n);

#endif
