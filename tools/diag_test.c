/* Host test for the formatting code of packages/infra/v3_0/src/diag.cxx (diag_vprintf,
 * diag_snprintf, diag_sprintf, diag_vsprintf). tools/test_wifi_ui.py cuts the source from
 * "static cyg_bool diag_check_string" up to diag_vdump_buf_with_offset and pastes it at
 * IMPLEMENTATION, so this tests the real code. The eCos pieces it needs (console write,
 * telnet, types) are stubbed here. Built with AddressSanitizer: strings that must not be
 * read past a precision sit in buffers of their exact size. */
#include <assert.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned int cyg_uint32;
typedef unsigned char cyg_uint8;
typedef unsigned char cyg_ucount8;
typedef bool cyg_bool;
#define externC

#define TELNET_BUF_LENGTH 128
/* what was copied to telnet */
static char telnet[4096];
static int telnet_len;
void telnet_printf(char *message, int messagelen)
{
	memcpy(telnet + telnet_len, message, messagelen);
	telnet_len += messagelen;
	telnet[telnet_len] = 0;
}

/* what reached the console */
static char console[4096];
static int console_len;
void diag_write_char(char c) { console[console_len++] = c; console[console_len] = 0; }
/* run once while a console character is written: another thread preempting the print */
static void (*preempt)(void);
static void diag_write_string(const char *s) { while (*s) diag_write_char(*s++); }
static void diag_write_hex(cyg_uint32 n) { char t[16]; sprintf(t, "%08x", n); diag_write_string(t); }
__attribute__((unused)) static void diag_write_long_num(long long n, cyg_ucount8 b, cyg_ucount8 s, cyg_bool z, cyg_ucount8 w) { (void)n; (void)b; (void)s; (void)z; (void)w; }
static void _con_putc(char c, void **param)
{
	void (*p)(void) = preempt;
	(void)param;
	diag_write_char(c);
	if (p) {
		preempt = NULL;
		p();
	}
}
static void (*_putc)(char c, void **param) = _con_putc;

/* IMPLEMENTATION */

static int fails;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

static int vs(char *buf, const char *fmt, ...)
{
	va_list ap;
	int r;
	va_start(ap, fmt);
	r = diag_vsprintf(buf, fmt, ap);
	va_end(ap);
	return r;
}

static int vp(const char *fmt, ...)
{
	va_list ap;
	int r;
	va_start(ap, fmt);
	console_len = 0;
	console[0] = 0;
	r = diag_vprintf(fmt, ap);
	va_end(ap);
	return r;
}

static char other[64];
static void other_print(void) { diag_printf("XY %d\n", 42); }
static void preempt_next_char(void) { preempt = other_print; }
static void other_thread(void) { diag_sprintf(other, "other %d\n", 7); }

/* copy of s without its NUL, in a heap buffer of exactly strlen(s) bytes */
static char *unterminated(const char *s)
{
	size_t n = strlen(s);
	char *b = malloc(n ? n : 1);
	assert(b);
	memcpy(b, s, n);
	return b;
}

int main(void)
{
	char buf[256];
	const char *utf8 = "Caff\xc3\xa8 \xe2\x82\xac";  /* UTF-8 SSID */
	const char *ctl = "a\x01\x02" "b\x7f";           /* control bytes and DEL */
	int r;

	/* 1. buffers: any byte goes through %s and the format, unchanged */
	memset(buf, 'Z', sizeof buf);
	r = diag_snprintf(buf, sizeof buf, "ssid=%s", utf8);
	CHECK(r == 5 + (int)strlen(utf8) && !strcmp(buf, "ssid=Caff\xc3\xa8 \xe2\x82\xac"), "snprintf %s with UTF-8");
	memset(buf, 'Z', sizeof buf);
	r = diag_sprintf(buf, "[%s]", ctl);
	CHECK(r == 2 + (int)strlen(ctl) && !memcmp(buf, "[a\x01\x02" "b\x7f]", 8) && buf[7] == 0, "sprintf %s with control bytes");
	memset(buf, 'Z', sizeof buf);
	r = vs(buf, "\xc3\xa8=%s", utf8);
	CHECK(r == 3 + (int)strlen(utf8) && !strncmp(buf, "\xc3\xa8=Caff", 7), "vsprintf with a UTF-8 format");
	memset(buf, 'Z', sizeof buf);
	r = diag_snprintf(buf, sizeof buf, "%s|", (char *)0);
	CHECK(r == 7 && !strcmp(buf, "<null>|"), "snprintf NULL string is <null>");
	{
		char *big = malloc(3001);
		char *out = malloc(3100);
		memset(big, 'x', 3000);
		big[3000] = 0;
		r = diag_sprintf(out, "%s", big);
		CHECK(r == 1023 && out[1022] == 'x' && out[1023] == 0, "sprintf keeps the 1024 byte limit, no 2048 check, NUL written");
		r = diag_snprintf(out, 3100, "%s", big);
		CHECK(r == 3000 && !strcmp(out, big), "snprintf copies a string longer than 2048");
		free(big);
		free(out);
	}

	/* 2. console: the checks stay (garbage pointers do not print as text) */
	r = vp("%s", utf8);
	CHECK(!strstr(console, "Not a string") && !strcmp(console, utf8), "console: UTF-8 string is printed");
	r = vp("%s", ctl);
	CHECK(strstr(console, "<Not a string: 0x") != NULL, "console: control bytes are refused");
	r = vp("%s", "a\x7f");
	CHECK(strstr(console, "<Not a string: 0x") != NULL, "console: DEL is refused");
	r = vp("%s", "\xc3\xa8\x01");
	CHECK(strstr(console, "<Not a string: 0x") != NULL, "console: UTF-8 followed by a control byte is refused");
	r = vp("ok %s\n", "plain");
	CHECK(r == 9 && !strcmp(console, "ok plain\n"), "console: plain string printed, return value");
	r = vp("%s", "\xc3\xa8");
	CHECK(r == 2 && !strcmp(console, "\xc3\xa8"), "console: a UTF-8 character, return value counts its bytes");
	r = vp("%s", "a\x01");
	CHECK(r == 1 && !strncmp(console, "<Not a string: 0x", 17) && console[console_len - 1] == '>', "console: the refusal text, then '>' counted in the return value");
	r = vp("bad \x01 fmt");
	CHECK(r == 0 && strstr(console, "<Bad format string: "), "console: bad format string refused");
	r = vp("%.*s|%*d", 2, "abcdef", 4, 7);
	CHECK(r == 7 && !strcmp(console, "ab|   7"), "console: * width and precision");
	console_len = 0;
	r = diag_printf("x%dy\n", 5);
	CHECK(r == 4 && !strcmp(console, "x5y\n"), "diag_printf still goes to the console");

	/* 2a. the telnet copy belongs to the call */
	{
		char big[700];
		telnet_len = 0;
		vp("v %d\n", 1);
		diag_sprintf(buf, "s %d\n", 2);
		diag_snprintf(buf, sizeof buf, "n %d\n", 3);
		vs(buf, "vs %d\n", 4);
		CHECK(telnet_len == 0, "vprintf and the buffer functions do not copy to telnet");
		console_len = 0;
		preempt = other_thread;
		r = diag_printf("ab %s cd %d\n", "ef", 5);
		CHECK(r == 11 && !strcmp(console, "ab ef cd 5\n"), "diag_printf preempted by diag_sprintf: console");
		CHECK(!strcmp(telnet, "ab ef cd 5\r\n"), "diag_printf preempted by diag_sprintf: whole telnet copy");
		CHECK(!strcmp(other, "other 7\n"), "the preempting diag_sprintf output");
		memset(big, 'y', sizeof big - 1);
		big[sizeof big - 1] = 0;
		console_len = 0;
		telnet_len = 0;
		preempt = other_thread;
		diag_printf("%s|%600d", big, 9);
		CHECK(telnet_len == console_len && !strcmp(telnet, console), "long output: telnet copy complete across flushes");
		telnet_len = 0;
		console_len = 0;
		preempt = preempt_next_char;
		diag_printf("first %s\n", "line");
		CHECK(!strcmp(telnet, "XY 42\r\nfirst line\r\n"), "two diag_printf at once: telnet text of each is whole");
	}

	/* 2b. console with a precision: only the first N bytes are checked and read */
	{
		char *u = unterminated("abcdefgh");  /* 8 printable bytes, no NUL: ASan flags a read past them */
		char *w = unterminated("abc\x01\x02xyz");  /* unprintable bytes after the first 3 */
		char *z = unterminated("ab\x01" "defg");  /* unprintable byte inside the first 4 */
		r = vp("<%.8s>", u);
		CHECK(r == 10 && !strcmp(console, "<abcdefgh>"), "console: %.8s on an unterminated string prints it");
		r = vp("<%.3s>", u);
		CHECK(r == 5 && !strcmp(console, "<abc>"), "console: %.3s on an unterminated string");
		r = vp("<%.*s>", 5, u);
		CHECK(r == 7 && !strcmp(console, "<abcde>"), "console: %.*s on an unterminated string");
		r = vp("<%.3s>", w);
		CHECK(r == 5 && !strcmp(console, "<abc>") && !strstr(console, "Not a string"), "console: unprintable bytes after the precision are not checked");
		r = vp("<%.*s>", 3, w);
		CHECK(r == 5 && !strcmp(console, "<abc>"), "console: %.*s, unprintable bytes after N");
		r = vp("<%.4s>", z);
		CHECK(strstr(console, "<Not a string: 0x") != NULL, "console: an unprintable byte inside the precision is refused");
		r = vp("<%.2s>", z);
		CHECK(r == 4 && !strcmp(console, "<ab>"), "console: the unprintable byte is the first one after N");
		r = vp("<%.0s>", w);
		CHECK(r == 2 && !strcmp(console, "<>"), "console: %.0s checks nothing");
		free(u);
		free(w);
		free(z);
	}
	r = vp("%.*s", -1, "abc\x01");
	CHECK(strstr(console, "<Not a string: 0x") != NULL, "console: a negative precision checks the whole string");

	/* 2c. a NULL format: 0 on every path, nothing is read */
	{
		const char *nf = NULL;  /* a variable: no -Wformat-nonnull on the literal */
		r = vp(nf);
		CHECK(r == 0 && strstr(console, "<Bad format string: "), "console: NULL format is refused as before");
		memset(buf, 'Z', sizeof buf);
		r = diag_snprintf(buf, sizeof buf, nf);
		CHECK(r == 0 && buf[0] == 0, "snprintf: NULL format returns 0");
		memset(buf, 'Z', sizeof buf);
		r = diag_sprintf(buf, nf);
		CHECK(r == 0 && buf[0] == 0, "sprintf: NULL format returns 0");
		memset(buf, 'Z', sizeof buf);
		r = vs(buf, nf);
		CHECK(r == 0 && buf[0] == 0, "vsprintf: NULL format returns 0");
	}

	/* 2d. truncation of sprintf and vsprintf: 1024 bytes at most, NUL included */
	{
		static const int lens[] = { 1023, 1024, 1025, 3000 };
		char src[3001];
		char *out = malloc(1025);
		unsigned i;
		assert(out);
		for (i = 0; i < sizeof lens / sizeof lens[0]; i++) {
			memset(src, 'x', lens[i]);
			src[lens[i]] = 0;
			memset(out, 'Z', 1025);
			r = diag_sprintf(out, "%s", src);
			CHECK(r == 1023 && strlen(out) == 1023 && out[1024] == 'Z', "sprintf truncation and sentinel");
			memset(out, 'Z', 1025);
			r = vs(out, "%s", src);
			CHECK(r == 1023 && strlen(out) == 1023 && out[1024] == 'Z', "vsprintf truncation and sentinel");
		}
		free(out);
	}

	/* 3. precision: at most N bytes read */
	{
		char *u = unterminated("abcdefgh");  /* 8 bytes, no NUL */
		r = diag_snprintf(buf, sizeof buf, "<%.*s>", 8, u);
		CHECK(r == 10 && !strcmp(buf, "<abcdefgh>"), "%.*s reads exactly N bytes (unterminated)");
		r = diag_snprintf(buf, sizeof buf, "<%.3s>", u);
		CHECK(r == 5 && !strcmp(buf, "<abc>"), "%.3s on an unterminated string");
		r = diag_snprintf(buf, sizeof buf, "<%.0s>", u);
		CHECK(r == 2 && !strcmp(buf, "<>"), "%.0s prints nothing");
		r = diag_snprintf(buf, sizeof buf, "<%.*s>", 0, u);
		CHECK(r == 2 && !strcmp(buf, "<>"), "%.*s with 0");
		free(u);
	}
	r = diag_snprintf(buf, sizeof buf, "<%.*s>", 3, "ab");
	CHECK(r == 4 && !strcmp(buf, "<ab>"), "%.*s with a shorter string");
	r = diag_snprintf(buf, sizeof buf, "<%.*s>", -1, "abcdef");
	CHECK(r == 8 && !strcmp(buf, "<abcdef>"), "negative precision is none");
	{
		const char *s60 = "0123456789012345678901234567890123456789012345678901234567AB";
		r = diag_snprintf(buf, sizeof buf, "%.48s|", s60);
		CHECK(r == 49 && !strncmp(buf, s60, 48) && buf[48] == '|', "%.48s");
		r = diag_snprintf(buf, sizeof buf, "%.64s|", s60);
		CHECK(r == 61 && !strncmp(buf, s60, 60) && buf[60] == '|', "%.64s on a 60 byte string");
	}
	r = diag_snprintf(buf, sizeof buf, "[%8.3s]", "abcdef");
	CHECK(r == 10 && !strcmp(buf, "[     abc]"), "%8.3s pads with spaces");
	r = diag_snprintf(buf, sizeof buf, "[%-8.3s]", "abcdef");
	CHECK(r == 10 && !strcmp(buf, "[abc     ]"), "%-8.3s");
	r = diag_snprintf(buf, sizeof buf, "[%.*s]", 3, utf8);
	CHECK(r == 5 && !strcmp(buf, "[Caf]"), "%.*s on UTF-8");

	/* 4. * width */
	r = diag_snprintf(buf, sizeof buf, "[%*d]", 5, 42);
	CHECK(r == 7 && !strcmp(buf, "[   42]"), "%*d");
	r = diag_snprintf(buf, sizeof buf, "[%-*d]", 5, 42);
	CHECK(r == 7 && !strcmp(buf, "[42   ]"), "%-*d");
	r = diag_snprintf(buf, sizeof buf, "[%*d]", -5, 42);
	CHECK(r == 7 && !strcmp(buf, "[42   ]"), "negative * width is left-aligned");
	r = diag_snprintf(buf, sizeof buf, "[%0*d]", 5, 42);
	CHECK(r == 7 && !strcmp(buf, "[00042]"), "%0*d");
	r = diag_snprintf(buf, sizeof buf, "[%*s]", 6, "ab");
	CHECK(r == 8 && !strcmp(buf, "[    ab]"), "%*s");
	r = diag_snprintf(buf, sizeof buf, "[%*.*s|%d]", 6, 2, "abcdef", 9);
	CHECK(r == 10 && !strcmp(buf, "[    ab|9]"), "%*.*s then the next argument");
	r = diag_snprintf(buf, sizeof buf, "[%5d|%-4d|%04x]", 1, 2, 255);
	CHECK(!strcmp(buf, "[    1|2   |00ff]"), "fixed widths unchanged");

	/* 5. empty output: NUL written */
	memset(buf, 'Z', sizeof buf);
	r = diag_snprintf(buf, 8, "%s", "");
	CHECK(r == 0 && buf[0] == 0, "snprintf empty output");
	memset(buf, 'Z', sizeof buf);
	r = diag_snprintf(buf, 1, "abc");
	CHECK(r == 0 && buf[0] == 0 && buf[1] == 'Z', "snprintf len 1");
	memset(buf, 'Z', sizeof buf);
	r = diag_snprintf(buf, 0, "abc");
	CHECK(r == 0 && buf[0] == 'Z', "snprintf len 0 writes nothing");
	memset(buf, 'Z', sizeof buf);
	r = diag_sprintf(buf, "%s", "");
	CHECK(r == 0 && buf[0] == 0, "sprintf empty output");
	memset(buf, 'Z', sizeof buf);
	r = vs(buf, "%.*s", 0, "abc");
	CHECK(r == 0 && buf[0] == 0, "vsprintf empty output");
	memset(buf, 'Z', sizeof buf);
	r = diag_snprintf(buf, sizeof buf, "");
	CHECK(r == 0 && buf[0] == 0, "snprintf empty format");

	/* 6. the buffer is not cleared before the formatting */
	strcpy(buf, "");
	r = diag_sprintf(buf, "%s x", buf);
	CHECK(r == 2 && !memcmp(buf, " x", 3), "sprintf(buf, \"%s x\", buf), empty buf: \" x\"");
	memset(buf, 'Z', sizeof buf);
	strcpy(buf, "abc");
	r = diag_sprintf(buf, "%s", buf);
	/* the same bytes as before the change: 'a' is copied, then the NULs the output writes */
	CHECK(r == 3 && buf[0] == 'a' && buf[1] == 0 && buf[2] == 0 && buf[3] == 0, "sprintf(buf, \"%s\", buf) unchanged");
	memset(buf, 'Z', sizeof buf);
	strcpy(buf, "abc");
	r = diag_snprintf(buf, sizeof buf, "%s-%s", buf, "x");
	CHECK(r == 5 && buf[0] == 'a' && buf[1] == 0 && buf[2] == 0 && buf[3] == '-' && buf[4] == 'x' && buf[5] == 0, "snprintf(buf, ..., \"%s-%s\", buf) unchanged");

	/* 7. truncation: NUL present, return value is the characters written */
	memset(buf, 'Z', sizeof buf);
	r = diag_snprintf(buf, 4, "abcdef");
	CHECK(r == 3 && !strcmp(buf, "abc") && buf[3] == 0 && buf[4] == 'Z', "snprintf truncation");
	memset(buf, 'Z', sizeof buf);
	r = diag_snprintf(buf, 4, "abc");
	CHECK(r == 3 && !strcmp(buf, "abc"), "snprintf exact fit");
	memset(buf, 'Z', sizeof buf);
	r = diag_snprintf(buf, 6, "%d-%s", 12345, "xyz");
	CHECK(r == 5 && !strcmp(buf, "12345"), "snprintf truncation inside arguments");

	if (fails) {
		printf("%d diag checks FAILED\n", fails);
		return 1;
	}
	printf("diag host test: all checks passed\n");
	return 0;
}
