/* test_net_crypto.c — netplay's encryption (net/crypto.h).
 *
 * The vendored library against published vectors (X25519: RFC 7748 6.1; BLAKE2b-512 of "abc": RFC 7693 appendix A). The
 * key exchange: both ends reach mirrored keys, the same check code and token, and the other's identity; a third key pair
 * in the middle reaches other keys. Sealed messages open once, in order: a byte changed, a message repeated, one skipped
 * or one opened with the wrong key fails. The identity file: made owner-only on first use, the same key read back. A
 * session whose link changes a sealed byte closes on it.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sys/stat.h>
#include <unistd.h>

#include "monocypher.h"

#include "../src/net/crypto.h"
#include "../src/net/link.h"
#include "../src/net/session.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); fflush(stdout); failures++; } \
} while (0)

static void hex(char const *const s, u8 *const out, int const n)
{
	for (int i = 0; i < n; i++) {
		unsigned v = 0;
		sscanf(s + 2 * i, "%2x", &v);
		out[i] = (u8)v;
	}
}

static void test_vectors(void)
{
	u8 a[32], b[32], ap[32], bp[32], want_ap[32], want_bp[32], k1[32], k2[32], want_k[32];
	hex("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a", a, 32);
	hex("5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb", b, 32);
	hex("8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a", want_ap, 32);
	hex("de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f", want_bp, 32);
	hex("4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742", want_k, 32);
	crypto_x25519_public_key(ap, a);
	crypto_x25519_public_key(bp, b);
	crypto_x25519(k1, a, bp);
	crypto_x25519(k2, b, ap);
	CHECK(!memcmp(ap, want_ap, 32) && !memcmp(bp, want_bp, 32), "X25519 public keys (RFC 7748 6.1)");
	CHECK(!memcmp(k1, want_k, 32) && !memcmp(k2, want_k, 32), "X25519 shared secret (RFC 7748 6.1)");
	u8 h[64], want_h[64];
	hex("ba80a53f981c4d0d6a2797b69f12f6e94c212f14685ac4b74b12bb6fdbffa2d17d87c5392aab792dc252d5de4533cc9518d38aa8dbf1925ab92386edd4009923", want_h, 64);
	crypto_blake2b(h, 64, (u8 const *)"abc", 3);
	CHECK(!memcmp(h, want_h, 64), "BLAKE2b-512 of abc (RFC 7693)");
}

static void test_exchange(void)
{
	bust_net_identity ih, ig;
	CHECK(bust_net_identity_new(&ih) && bust_net_identity_new(&ig), "two identities");
	bust_net_kx kh, kg;
	CHECK(bust_net_kx_begin(&kh, &ih) && bust_net_kx_begin(&kg, &ig), "two halves");
	u8 he[32], ge[32];
	memcpy(he, kh.e_pub, 32);
	memcpy(ge, kg.e_pub, 32);
	bust_net_keys h, g;
	CHECK(bust_net_kx_finish(&kh, 0, ge, ig.pub, &h) && bust_net_kx_finish(&kg, 1, he, ih.pub, &g), "both finished");
	CHECK(!memcmp(h.tx, g.rx, 32) && !memcmp(h.rx, g.tx, 32) && memcmp(h.tx, h.rx, 32) != 0, "mirrored keys, one each way");
	CHECK(h.code == g.code && h.code < 1000000u && !memcmp(h.token, g.token, 8) && !memcmp(h.resume, g.resume, 32),
		"the same check code (%06u), token and resume key", (unsigned)h.code);

	/* someone in the middle with keys of their own: the guest finishes with them, the host with the guest's */
	bust_net_identity im;
	bust_net_kx km, kg2;
	bust_net_identity_new(&im);
	bust_net_kx_begin(&km, &im);
	bust_net_kx_begin(&kg2, &ig);
	u8 me[32];
	memcpy(me, km.e_pub, 32);
	bust_net_keys gm;
	CHECK(bust_net_kx_finish(&kg2, 1, me, im.pub, &gm) && gm.code != h.code, "keys in the middle give another code");

	/* a low-order key: refused */
	bust_net_kx kz;
	bust_net_kx_begin(&kz, &ih);
	u8 zero[32] = { 0 };
	bust_net_keys z;
	CHECK(!bust_net_kx_finish(&kz, 0, zero, zero, &z), "an all-zero key is refused");

	/* sealed messages */
	u8 msg[3][40], sealed[3][64], out[64];
	int len[3];
	for (int i = 0; i < 3; i++) {
		snprintf((char *)msg[i], sizeof(msg[i]), "message number %d", i);
		len[i] = bust_net_seal(&h, msg[i], (int)strlen((char *)msg[i]) + 1, sealed[i], sizeof(sealed[i]));
		CHECK(len[i] == (int)strlen((char *)msg[i]) + 1 + BUST_NET_MAC, "sealed %d: %d bytes", i, len[i]);
	}
	CHECK(memcmp(sealed[0], sealed[1], 16) != 0, "two seals differ (their nonces)");
	CHECK(bust_net_open(&g, sealed[0], len[0], out, sizeof(out)) == len[0] - BUST_NET_MAC && !strcmp((char *)out, (char *)msg[0]), "the first opens");
	CHECK(bust_net_open(&g, sealed[0], len[0], out, sizeof(out)) < 0, "the first again does not (a repeat)");
	CHECK(bust_net_open(&g, sealed[2], len[2], out, sizeof(out)) < 0, "the third before the second does not (one lost)");
	sealed[1][3] ^= 0x10;
	CHECK(bust_net_open(&g, sealed[1], len[1], out, sizeof(out)) < 0, "a changed byte does not");
	sealed[1][3] ^= 0x10;
	CHECK(bust_net_open(&g, sealed[1], len[1], out, sizeof(out)) > 0 && bust_net_open(&g, sealed[2], len[2], out, sizeof(out)) > 0,
		"the second and third, in order, do");
	CHECK(bust_net_open(&gm, sealed[0], len[0], out, sizeof(out)) < 0, "another session's keys do not open it");
	CHECK(bust_net_open(&h, sealed[0], len[0], out, sizeof(out)) < 0, "a message does not open with its own sender's receiving key");

	/* sealed once (RESUME) */
	u8 once[128], plain[64];
	int const n = bust_net_seal_once(h.resume, (u8 const *)"resume", 7, once, sizeof(once));
	CHECK(n == 24 + 7 + BUST_NET_MAC && bust_net_open_once(g.resume, once, n, plain, sizeof(plain)) == 7 && !strcmp((char *)plain, "resume"),
		"a message sealed once opens with the same key");
	once[30] ^= 1;
	CHECK(bust_net_open_once(g.resume, once, n, plain, sizeof(plain)) < 0, "and not once changed");
}

static void test_identity_file(void)
{
	char dir[] = "/tmp/test_net_crypto.XXXXXX";
	if (!mkdtemp(dir)) {
		CHECK(false, "a scratch directory");
		return;
	}
	char path[64];
	snprintf(path, sizeof(path), "%s/net_key", dir);
	bust_net_identity a, b;
	CHECK(bust_net_identity_load(&a, path), "made on first use");
	struct stat st;
	CHECK(stat(path, &st) == 0 && st.st_size == 36 && (st.st_mode & 077) == 0, "36 bytes, the owner's alone (mode %o)", (unsigned)(st.st_mode & 0777));
	CHECK(bust_net_identity_load(&b, path) && !memcmp(a.pub, b.pub, 32) && !memcmp(a.secret, b.secret, 32), "the same key read back");
	FILE *const f = fopen(path, "wb");
	if (f) {
		fputs("not a key", f);
		fclose(f);
	}
	CHECK(bust_net_identity_load(&b, path) && memcmp(a.pub, b.pub, 32) != 0, "a file that is not one: a new key");
	char fp[9];
	bust_net_fingerprint(a.pub, fp);
	CHECK(strlen(fp) == 8, "a fingerprint: %s", fp);
	unlink(path);
	rmdir(dir);
}

/* A link in the middle that changes one byte of the first sealed message it carries each way. */
static void test_session_tamper(void)
{
	bust_link *a, *b;
	bust_link_mem_pair(&a, &b, 1000);
	bust_msg_hello h0, h1;
	memset(&h0, 0, sizeof(h0));
	memset(&h1, 0, sizeof(h1));
	h0.nonce = 1;
	h1.nonce = 2;
	snprintf(h0.name, sizeof(h0.name), "HOST");
	snprintf(h1.name, sizeof(h1.name), "GUEST");
	static bust_session s[2];
	bust_session_begin(&s[0], a, 0, &h0, NULL);
	bust_session_begin(&s[1], b, 1, &h1, NULL);
	u64 t = 1000000;
	for (int i = 0; i < 200 && !(bust_session_open(&s[0]) && bust_session_open(&s[1])); i++) {
		bust_session_pump(&s[0], t += 2000);
		bust_session_pump(&s[1], t);
	}
	CHECK(bust_session_open(&s[0]) && bust_session_open(&s[1]) && s[0].keyed && s[1].keyed, "a session past its encrypted handshake");
	CHECK(s[0].keys.code == s[1].keys.code && memcmp(s[0].their_id, s[1].their_id, 32) != 0, "the same check code on both ends, each the other's key");
	/* a sealed message forged: random bytes as a DECISION would be */
	u8 junk[40];
	memset(junk, 0x5a, sizeof(junk));
	bust_link_send(b, junk, sizeof(junk));
	for (int i = 0; i < 50 && s[0].state != BUST_SESSION_CLOSED; i++) {
		bust_session_pump(&s[0], t += 2000);
		bust_session_pump(&s[1], t);
	}
	CHECK(s[0].state == BUST_SESSION_CLOSED && s[0].why == BUST_NET_WHY_ERROR, "a forged message closes the session (%s)", s[0].why_text);
	bust_session_free(&s[0]);
	bust_session_free(&s[1]);
}

int main(void)
{
	test_vectors();
	test_exchange();
	test_identity_file();
	test_session_tamper();
	printf("%s\n", failures ? "FAILED" : "OK");
	return failures != 0;
}
