/* Host test for pbkdf2_hmac_sha256() (crypto/sha2.c): RFC 7914 section 11 vectors, known
 * vectors from other sources (all also checked with Python hashlib.pbkdf2_hmac), key
 * longer than the HMAC block, other output lengths, parameter errors, and a timing of
 * the derivation that is only printed.
 * Built by tools/test_wifi_ui.py with crypto/sha2.c and crypto/aead.c (wipe()). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "sha2.h"

static int failures;

static void hex(char *dst, const uint8_t *b, size_t n)
{
	for (size_t i = 0; i < n; i++) sprintf(dst + 2 * i, "%02x", b[i]);
}

static void check(const char *name, const void *pass, size_t pl, const void *salt, size_t sl,
                  unsigned int c, size_t dk, const char *expect)
{
	uint8_t out[128];
	char h[300];
	int r = pbkdf2_hmac_sha256(pass, pl, salt, sl, c, out, dk);
	hex(h, out, dk);
	if (r != 0 || strcmp(h, expect)) {
		printf("FAIL %s: r=%d got %s\n", name, r, h);
		failures++;
	}
}

#define S(x) x, sizeof(x) - 1

int main(void)
{
	uint8_t out[64], pat[64];
	uint8_t salt3[29];
	char big_pass[100], long_salt[160], h[300];
	int i;

	/* RFC 7914 section 11 */
	check("rfc7914 passwd/salt c=1 dk=64", S("passwd"), S("salt"), 1, 64,
	      "55ac046e56e3089fec1691c22544b605f94185216dde0465e68b9d57c20dacbc"
	      "49ca9cccf179b645991664b39d77ef317c71b845b1e30bd509112041d3a19783");
	check("rfc7914 Password/NaCl c=80000 dk=64", S("Password"), S("NaCl"), 80000, 64,
	      "4ddcd8f60b98be21830cee5ef22701f9641a4418d04c0414aeff08876b34ab56"
	      "a1d425a1225833549adb841b51c9b3176a272bdebba1d078478f62b397f33c8d");

	/* widely published password/salt vectors, dkLen 32 */
	check("c=1", S("password"), S("salt"), 1, 32,
	      "120fb6cffcf8b32c43e7225256c4f837a86548c92ccc35480805987cb70be17b");
	check("c=2", S("password"), S("salt"), 2, 32,
	      "ae4d0c95af6b46d32d0adff928f06dd02a303f8ef3c251dfd6e2d85a95474c43");
	check("c=4096", S("password"), S("salt"), 4096, 32,
	      "c5e478d59288c841aa530db6845c4c8d962893a001ce4e11a4963873aa98134a");
	check("long pass/salt c=4096 dk=40", S("passwordPASSWORDpassword"),
	      S("saltSALTsaltSALTsaltSALTsaltSALTsalt"), 4096, 40,
	      "348c89dbcbd32b2f32d814b8116e84cf2b17347ebc1800181c4e2a1fb8dd53e1c635518c7dac47e9");

	/* key longer than the 64-byte block (hashed first), exactly 64, empty */
	memset(big_pass, 'a', sizeof big_pass);
	check("pass 100 bytes", big_pass, 100, S("salt"), 3, 32,
	      "338c89a22703aed3e2d593f2febdd48122aedc8ee805d48b5aa2a6b2c2d3db60");
	for (i = 0; i < 160; i++) long_salt[i] = "salt"[i % 4];
	{
		char p64[64];
		memset(p64, 'p', 64);
		check("pass 64 bytes, salt 160 bytes", p64, 64, long_salt, 160, 2, 32,
		      "49283f7da6a88ea5e1daebbb6a8905410a8ae9858e80f1b45b37f30a004213aa");
	}
	check("empty pass", "", 0, S("salt"), 2, 32,
	      "62384466264daadc4144018c6bd864648272b34da8980d31521ffcce92ae003b");
	check("empty salt", S("pass"), "", 0, 2, 32,
	      "47cc9c00731f13bd40784e54fb7ac465b4137cfe9e00cc3211da1a2e380b75e0");

	/* output lengths: 100 bytes (4 blocks, last partial) and 1 byte */
	check("dk=100", S("password"), S("salt"), 3, 100,
	      "ad35240ac683febfaf3cd49d845473fbbbaa2437f5f82d5a415ae00ac76c6bfc"
	      "cf9a9b8d6d2fe4a1e700c4460b040dbed692c1cb85a747f35588c08930fcfc41"
	      "ac48082086069b111a9c752f1856237f3af8adc86757f26c60870d3eb52a7c20"
	      "60c3749b");
	check("dk=1", S("password"), S("salt"), 2, 1, "ae");

	/* the group derivation (init/group.c): salt = "lvwr-group-v3" || 16 bytes, 32 bytes; the group uses GROUP_KDF_ITER (40000, include/group.h), this vector checks the same derivation at N = 20000 */
	memcpy(salt3, "lvwr-group-v3", 13);
	for (i = 0; i < 16; i++) salt3[13 + i] = (uint8_t)i;
	check("group v3 N=20000", S("password"), salt3, 29, 20000, 32,
	      "b6c8540540e4f13e99ef19bd5a26868375683f7260ec993a1e461208d5f87b00");

	/* a shorter dkLen is a prefix of a longer one (same blocks) */
	{
		uint8_t a[32], b[64];
		if (pbkdf2_hmac_sha256((const uint8_t *)"password", 8, (const uint8_t *)"salt", 4, 5, a, 32) ||
		    pbkdf2_hmac_sha256((const uint8_t *)"password", 8, (const uint8_t *)"salt", 4, 5, b, 64) ||
		    memcmp(a, b, 32)) {
			printf("FAIL prefix property\n");
			failures++;
		}
	}

	/* input buffers are not modified, and a misaligned output buffer works */
	{
		uint8_t buf[40];
		char p[9] = "password";
		if (pbkdf2_hmac_sha256((const uint8_t *)p, 8, (const uint8_t *)"salt", 4, 2, buf + 1, 32) ||
		    memcmp(p, "password", 9)) {
			printf("FAIL unaligned output\n");
			failures++;
		}
		hex(h, buf + 1, 32);
		if (strcmp(h, "ae4d0c95af6b46d32d0adff928f06dd02a303f8ef3c251dfd6e2d85a95474c43")) {
			printf("FAIL unaligned output value\n");
			failures++;
		}
	}

	/* parameter errors: out must stay untouched */
	memset(pat, 0xa5, sizeof pat);
	memcpy(out, pat, sizeof out);
#define EXPECT_ERR(call, what) do { if ((call) >= 0 || memcmp(out, pat, sizeof out)) { printf("FAIL %s\n", what); failures++; } } while (0)
	EXPECT_ERR(pbkdf2_hmac_sha256((const uint8_t *)"p", 1, (const uint8_t *)"s", 1, 0, out, 32), "iterations 0");
	EXPECT_ERR(pbkdf2_hmac_sha256((const uint8_t *)"p", 1, (const uint8_t *)"s", 1, 1, out, 0), "out_len 0");
	EXPECT_ERR(pbkdf2_hmac_sha256((const uint8_t *)"p", 1, (const uint8_t *)"s", 1, 1, 0, 32), "out NULL");
	EXPECT_ERR(pbkdf2_hmac_sha256(0, 1, (const uint8_t *)"s", 1, 1, out, 32), "pass NULL with length");
	EXPECT_ERR(pbkdf2_hmac_sha256((const uint8_t *)"p", 1, 0, 1, 1, out, 32), "salt NULL with length");
	if (sizeof(size_t) > 4)
		EXPECT_ERR(pbkdf2_hmac_sha256((const uint8_t *)"p", 1, (const uint8_t *)"s", 1, 1, out,
		                              (size_t)((uint64_t)0xffffffffu * 32 + 1)), "out_len above 32*(2^32-1)");
	/* NULL with length 0 is allowed */
	if (pbkdf2_hmac_sha256(0, 0, 0, 0, 1, out, 32) != 0) {
		printf("FAIL NULL pass/salt with length 0\n");
		failures++;
	}

	/* timing, informative only: 20000 iterations, 32 bytes */
	{
		struct timespec t0, t1;
		uint8_t dk[32];
		double ms;
		clock_gettime(CLOCK_MONOTONIC, &t0);
		for (i = 0; i < 5; i++)
			pbkdf2_hmac_sha256((const uint8_t *)"password", 8, salt3, 29, 20000, dk, 32);
		clock_gettime(CLOCK_MONOTONIC, &t1);
		ms = ((t1.tv_sec - t0.tv_sec) * 1e3 + (t1.tv_nsec - t0.tv_nsec) / 1e6) / 5;
		printf("INFO host: %.2f ms for 20000 iterations (%.0f ns per iteration)\n", ms, ms * 1e6 / 20000);
	}

	if (failures) {
		printf("%d FAILED\n", failures);
		return 1;
	}
	printf("PASS: pbkdf2_hmac_sha256\n");
	return 0;
}
