/* Host test for cli/telnet_auth.h: attempt limit, discard of queued input,
 * option negotiation parser and replies, server side echo, input accepted before login, bounded
 * output, idle limit, pacing of the "still allowed" check and console arrow keys.
 * Built by tools/test_wifi_ui.py with -DCMD_PROC_AUTH_HOST_TEST and -I cli. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "telnet_auth.h"

struct fake {
	int queued;	/* bytes waiting */
	int closed;	/* peer closed: read returns 0 */
	int reads;
	int fail_after;	/* reads that succeed before an error (0 = never) */
};

static int f_avail(void *c)
{
	struct fake *f = c;
	return f->queued > 0 || f->closed;
}

static int f_rd(void *c, unsigned char *b, int len)
{
	struct fake *f = c;
	int n;
	(void)b;
	f->reads++;
	if (f->fail_after && f->reads > f->fail_after)
		return -1;
	if (f->queued <= 0)
		return f->closed ? 0 : -1;
	n = f->queued < len ? f->queued : len;
	f->queued -= n;
	return n;
}

/* feed a byte string, collecting what would reach the login text */
static void feed(struct telnet_iac *s, const char *in, int n, char *text, int *len, int cap, int *options)
{
	int i;

	for (i = 0; i < n; i++) {
		unsigned char c = in[i];
		int r = telnet_iac_feed(s, c);

		if (r == TELNET_IAC_DATA)
			telnet_login_input(c, text, len, cap);
		else if (r == TELNET_IAC_OPTION)
			(*options)++;
	}
}

#define FEED(str) feed(&s, str, sizeof(str) - 1, text, &len, sizeof(text), &options)
#define TEXT_IS(str) (len == sizeof(str) - 1 && !memcmp(text, str, len))

static void test_iac_and_login_input(void)
{
	struct telnet_iac s;
	char text[16];
	int len = 0, options = 0, i;

	telnet_iac_reset(&s);

	/* ';' is plain login text, also inside a password */
	FEED("reboot;");
	assert(TEXT_IS("reboot;"));
	len = 0;
	FEED("pa;ss");
	assert(TEXT_IS("pa;ss"));

	/* control bytes are ignored, so ESC sequences never become history keys */
	len = 0;
	FEED("a\x1b\x07\tb");
	assert(TEXT_IS("ab"));
	len = 0;
	FEED("\x1b[A;");
	assert(TEXT_IS("[A;"));

	/* backspace and DEL, also on empty text */
	len = 0;
	FEED("\b\x7f" "abc\b\x7f");
	assert(TEXT_IS("a"));

	/* text longer than the buffer is cut, leaving room for the NUL */
	len = 0;
	FEED("0123456789012345678901234567890");
	assert(len == sizeof(text) - 1);

	/* IAC alone: consumed, waits for the next read */
	len = options = 0;
	FEED("\xff");
	assert(s.state == TELNET_ST_IAC && len == 0);

	/* IAC SB x with nothing after it (then the peer closes) */
	telnet_iac_reset(&s);
	FEED("\xff\xfa\x18");
	assert(s.state == TELNET_ST_SB && len == 0 && options == 0);

	/* a new connection starts from a clean state */
	telnet_iac_reset(&s);
	assert(s.state == TELNET_ST_DATA && s.cmd == 0);
	FEED("ok");
	assert(TEXT_IS("ok"));

	/* option split between reads */
	len = 0;
	FEED("\xff");
	FEED("\xfd");
	assert(options == 0 && s.cmd == TELNET_DO);
	assert(telnet_iac_feed(&s, 1) == TELNET_IAC_OPTION && s.cmd == TELNET_DO);
	assert(s.state == TELNET_ST_DATA);

	/* WILL, WONT, DO, DONT; option bytes are never text */
	options = 0;
	FEED("\xff\xfb;\xff\xfc;\xff\xfd;\xff\xfe;");
	assert(options == 4 && len == 0);

	/* two byte commands */
	FEED("\xff\xf1" "a\xff\xf0" "b");
	assert(TEXT_IS("ab"));

	/* IAC IAC is one data byte 255 */
	len = 0;
	FEED("\xff\xff");
	assert(len == 1 && (unsigned char)text[0] == 255 && s.state == TELNET_ST_DATA);

	/* long subnegotiation with an escaped 255 inside: all discarded */
	len = options = 0;
	FEED("\xff\xfa");
	for (i = 0; i < 100000; i++)
		assert(telnet_iac_feed(&s, ';') == TELNET_IAC_NONE);
	FEED("\xff\xff;\xff\xf0z");
	assert(TEXT_IS("z") && options == 0);
}

struct sink {
	int room;	/* bytes accepted before the buffer is full */
	int drain;	/* room freed by each wait */
	int chunk;	/* most bytes accepted by one call (0 = all) */
	int error;
	int sent, waits;
};

static int s_wr(void *c, const char *msg, int len)
{
	struct sink *k = c;
	int n = len < k->room ? len : k->room;

	(void)msg;
	if (k->error)
		return -1;
	if (k->chunk && n > k->chunk)
		n = k->chunk;
	k->room -= n;
	k->sent += n;
	return n;
}

static void s_wait(void *c)
{
	struct sink *k = c;

	k->waits++;
	k->room += k->drain;
}

static int send_to(struct sink *k, int len, int waits)
{
	static const char msg[4096];

	return telnet_send_all(k, s_wr, s_wait, msg, len, waits);
}

static void test_send_and_idle(void)
{
	/* complete write, no wait */
	struct sink k = { .room = 100 };
	assert(send_to(&k, 100, 0) == TELNET_SEND_OK && k.sent == 100 && k.waits == 0);

	/* before login: a client that does not read, or takes only a part */
	k = (struct sink){ .room = 0 };
	assert(send_to(&k, 3, 0) == TELNET_SEND_FULL && k.waits == 0);
	k = (struct sink){ .room = 2 };
	assert(send_to(&k, 3, 0) == TELNET_SEND_FULL && k.sent == 2 && k.waits == 0);

	/* error */
	k = (struct sink){ .error = 1 };
	assert(send_to(&k, 3, TELNET_SEND_WAITS) == TELNET_SEND_ERROR && k.waits == 0);

	/* logged in: a client that reads gets the whole text */
	k = (struct sink){ .room = 512, .drain = 512 };
	assert(send_to(&k, 4096, TELNET_SEND_WAITS) == TELNET_SEND_OK && k.sent == 4096);

	/* logged in: a stopped or dribbling client is given up after the limit */
	k = (struct sink){ .room = 0 };
	assert(send_to(&k, 3, TELNET_SEND_WAITS) == TELNET_SEND_FULL && k.waits == TELNET_SEND_WAITS);
	k = (struct sink){ .room = 1, .drain = 1, .chunk = 1 };
	assert(send_to(&k, 4096, TELNET_SEND_WAITS) == TELNET_SEND_FULL && k.waits == TELNET_SEND_WAITS);
	assert(TELNET_SEND_WAITS * TELNET_SEND_WAIT_TICKS <= 500);

	/* 60 s without input: only a client that has not logged in (the serial
	 * line is not a client and has no limit) */
	assert(TELNET_LOGIN_IDLE_TICKS == 6000);
	assert(!telnet_login_expired(0, 1000 + 5999, 1000, 1000));
	assert(telnet_login_expired(0, 1000 + 6000, 1000, 1000));
	assert(!telnet_login_expired(1, 1000000, 1000, 1000));

	/* 120 s from the connection, even for a client that keeps sending */
	assert(TELNET_LOGIN_MAX_TICKS == 12000);
	assert(!telnet_login_expired(0, 1000 + 11999, 1000 + 11000, 1000));
	assert(telnet_login_expired(0, 1000 + 12000, 1000 + 11999, 1000));
	assert(!telnet_login_expired(1, 1000 + 12000, 1000 + 11999, 1000));

	/* counter wrap */
	assert(!telnet_login_expired(0, 100, 50, ~0ULL - 50));
	assert(telnet_login_expired(0, 11949, 11900, ~0ULL - 50));
}

static void test_allowed_check(void)
{
	unsigned long long last = 0, now;
	int due = 0;

	assert(telnet_allowed_check_due(1000, &last) && last == 1000);
	assert(!telnet_allowed_check_due(1000, &last));
	assert(!telnet_allowed_check_due(1199, &last) && last == 1000);
	assert(telnet_allowed_check_due(1200, &last) && last == 1200);

	/* a client writing all the time: still one check every 2 s */
	for (now = 1201; now <= 2200; now++)
		due += telnet_allowed_check_due(now, &last);
	assert(due == 5);

	/* counter wrap */
	last = ~0ULL - 50;
	assert(!telnet_allowed_check_due(100, &last));
	assert(telnet_allowed_check_due(149, &last) && last == 149);
}

/* reply to IAC cmd opt, fed as the daemon does */
static int reply(struct telnet_iac *s, int cmd, int opt)
{
	assert(telnet_iac_feed(s, TELNET_IAC) == TELNET_IAC_NONE);
	assert(telnet_iac_feed(s, cmd) == TELNET_IAC_NONE);
	assert(telnet_iac_feed(s, opt) == TELNET_IAC_OPTION);
	return telnet_option_reply(s, opt);
}

static void test_option_reply(void)
{
	struct telnet_iac s;
	int opt;

	/* without an offer: ECHO and SUPPRESS-GO-AHEAD answered only on a change */
	telnet_iac_reset(&s);
	for (opt = 1; opt <= 3; opt += 2) {
		assert(reply(&s, TELNET_DONT, opt) == 0);
		assert(reply(&s, TELNET_DO, opt) == TELNET_WILL);
		assert(reply(&s, TELNET_DO, opt) == 0);
		assert(reply(&s, TELNET_DONT, opt) == TELNET_WONT);
		assert(reply(&s, TELNET_DONT, opt) == 0);
	}
	assert(reply(&s, TELNET_WONT, TELNET_OPT_SGA) == 0);
	assert(reply(&s, TELNET_WILL, TELNET_OPT_SGA) == TELNET_DO);
	assert(reply(&s, TELNET_WILL, TELNET_OPT_SGA) == 0);
	assert(reply(&s, TELNET_WONT, TELNET_OPT_SGA) == TELNET_DONT);
	assert(reply(&s, TELNET_WONT, TELNET_OPT_SGA) == 0);
	/* the echo of the client is refused, so nothing is echoed twice */
	assert(reply(&s, TELNET_WILL, TELNET_OPT_ECHO) == TELNET_DONT);
	assert(reply(&s, TELNET_WILL, TELNET_OPT_ECHO) == 0);
	assert(reply(&s, TELNET_WONT, TELNET_OPT_ECHO) == 0);
	assert(!telnet_echo_on(&s));

	/* all the others: refused once, WONT and DONT never answered */
	for (opt = 0; opt < 256; opt++) {
		if (opt == TELNET_OPT_ECHO || opt == TELNET_OPT_SGA)
			continue;
		assert(reply(&s, TELNET_WONT, opt) == 0 && reply(&s, TELNET_DONT, opt) == 0);
		assert(reply(&s, TELNET_DO, opt) == TELNET_WONT);
		assert(reply(&s, TELNET_DO, opt) == 0);
		assert(reply(&s, TELNET_WILL, opt) == TELNET_DONT);
		assert(reply(&s, TELNET_WILL, opt) == 0 && reply(&s, TELNET_DO, opt) == 0);
		assert(reply(&s, TELNET_WONT, opt) == 0 && reply(&s, TELNET_DONT, opt) == 0);
	}

	/* a new connection is answered again */
	telnet_iac_reset(&s);
	assert(reply(&s, TELNET_DO, 31) == TELNET_WONT && reply(&s, TELNET_WILL, 31) == TELNET_DONT);
}

/* feed client bytes one at a time, as split packets arrive; collects the replies */
static int negotiate(struct telnet_iac *s, const char *in, int n, unsigned char *out)
{
	int i, len = 0;

	for (i = 0; i < n; i++) {
		unsigned char c = in[i], verb;

		if (telnet_iac_feed(s, c) != TELNET_IAC_OPTION)
			continue;
		verb = telnet_option_reply(s, c);
		if (verb) {
			out[len++] = TELNET_IAC;
			out[len++] = verb;
			out[len++] = c;
		}
	}
	return len;
}

#define NEG(str) negotiate(&s, str, sizeof(str) - 1, out)

static void test_offer(void)
{
	struct telnet_iac s;
	unsigned char offer[TELNET_OFFER_LEN], out[64];

	/* at connection: WILL ECHO, WILL SUPPRESS-GO-AHEAD */
	telnet_iac_reset(&s);
	assert(telnet_option_offer(&s, offer) == 6);
	assert(!memcmp(offer, "\xff\xfb\x01\xff\xfb\x03", 6));
	/* a client that never answers (nc, a script): nothing is echoed */
	assert(!telnet_echo_on(&s));

	/* PuTTY passive or Windows telnet accept: no answer to the answer, echo on.
	 * The first packet stops in the middle of a command */
	assert(NEG("\xff\xfd") == 0 && !telnet_echo_on(&s));
	assert(NEG("\x01\xff") == 0 && telnet_echo_on(&s));
	assert(NEG("\xfd\x03") == 0);

	/* PuTTY active: its own requests crossing the offer */
	telnet_iac_reset(&s);
	telnet_option_offer(&s, offer);
	assert(NEG("\xff\xfb\x1f\xff\xfd\x01\xff\xfb\x03\xff\xfd\x03") == 6);
	assert(!memcmp(out, "\xff\xfe\x1f\xff\xfd\x03", 6));
	assert(telnet_echo_on(&s));
	/* repeated acknowledgements are not answered: no loop */
	assert(NEG("\xff\xfd\x01\xff\xfd\x03\xff\xfb\x03\xff\xfb\x1f") == 0);

	/* the client refuses the offer: no answer, no echo */
	telnet_iac_reset(&s);
	telnet_option_offer(&s, offer);
	assert(NEG("\xff\xfe\x01\xff\xfe\x03") == 0 && !telnet_echo_on(&s));
}

/* echo of a whole login or command line */
static void echo_line(int stage, const char *in, const char *want, int want_len)
{
	char out[64], text[16];
	int len = 0, after_cr = 0, o = 0;

	for (; *in; in++) {
		unsigned char c = *in;

		o += telnet_echo_bytes(stage, c, after_cr, len, sizeof(text), out + o);
		after_cr = c == '\r';
		if (c != '\r' && c != '\n')
			telnet_login_input(c, text, &len, sizeof(text));
	}
	assert(o == want_len && !memcmp(out, want, o));
}

#define ECHO_IS(stage, in, want) echo_line(stage, in, want, sizeof(want) - 1)

static void test_echo(void)
{
	char out[TELNET_ECHO_MAX];

	ECHO_IS(TELNET_ECHO_NAME, "admin\r\n", "admin\r\n");
	ECHO_IS(TELNET_ECHO_NAME, "admin\n", "admin\r\n");
	/* the password never shows, also with CR NUL (NUL is the end of the string here) */
	ECHO_IS(TELNET_ECHO_PASSWORD, "pa;s\r\n", "****\r\n");
	assert(telnet_echo_bytes(TELNET_ECHO_PASSWORD, 0, 1, 4, 16, out) == 0);
	/* erase only what was typed: no star and nothing erased from the prompt */
	ECHO_IS(TELNET_ECHO_PASSWORD, "\x7f" "a\b\x7f", "*\b \b");
	ECHO_IS(TELNET_ECHO_PASSWORD, "\x1b\t\x03", "");
	/* text over the buffer is not echoed */
	ECHO_IS(TELNET_ECHO_PASSWORD, "0123456789abcdefgh", "***************");
	/* after the login the console draws the erase */
	ECHO_IS(TELNET_ECHO_SHELL, "a\b\x7f;\t\x1b\r\n", "a;\t\r\n");
}

/* 'T' text, 'P' part of a sequence, 'F' final byte */
static void esc_is(const char *in, const char *want)
{
	unsigned char state = 0;
	int i;

	for (i = 0; in[i]; i++)
		assert("TPF"[console_esc_feed(&state, in[i])] == want[i]);
}

static void test_console_esc(void)
{
	esc_is("AB[", "TTT");
	esc_is("\x1b[AAB", "PPFTT");
	esc_is("\x1b[BB[A", "PPFTTT");
	esc_is("\x1b[CA", "PPFT");
	esc_is("\x1bxA", "PTT");
	esc_is("\x1bx[A", "PTTT");
	esc_is("\x1b\x1b[A", "PPPF");
}

int main(void)
{
	struct fake f;
	int i;

	{
		int conn = 0, delay = 0, t, k;
		int want[8] = {200, 400, 600, 800, 1000, 1000, 1000, 1000};

		assert(telnet_auth_register_fail(&conn, &delay, &t) == TELNET_AUTH_RETRY && t == 200);
		assert(telnet_auth_register_fail(&conn, &delay, &t) == TELNET_AUTH_RETRY && t == 400);
		assert(telnet_auth_register_fail(&conn, &delay, &t) == TELNET_AUTH_CLOSE && t == 600);
		/* new connection: per-connection counter restarts, the delay keeps growing */
		conn = 0;
		assert(telnet_auth_register_fail(&conn, &delay, &t) == TELNET_AUTH_RETRY && t == 800);
		assert(telnet_auth_register_fail(&conn, &delay, &t) == TELNET_AUTH_RETRY && t == 1000);
		assert(telnet_auth_register_fail(&conn, &delay, &t) == TELNET_AUTH_CLOSE && t == 1000);
		/* successful login: both counters back to zero */
		conn = delay = 0;
		for (k = 0; k < 8; k++) {
			telnet_auth_register_fail(&conn, &delay, &t);
			assert(t == want[k]);
			if (conn >= TELNET_AUTH_MAX_FAILS)
				conn = 0;
		}
	}
	assert(TELNET_AUTH_MAX_FAILS == 3);

	memset(&f, 0, sizeof(f));
	assert(telnet_drain_input(&f, f_avail, f_rd) == 0 && f.reads == 0);

	f.queued = 10;
	assert(telnet_drain_input(&f, f_avail, f_rd) == 10 && f.queued == 0);

	memset(&f, 0, sizeof(f));
	f.queued = 200;
	assert(telnet_drain_input(&f, f_avail, f_rd) == 200 && f.queued == 0);

	/* endless flood: stops at the limit */
	memset(&f, 0, sizeof(f));
	f.queued = 1000000;
	i = telnet_drain_input(&f, f_avail, f_rd);
	assert(i >= TELNET_DRAIN_MAX_BYTES && i < TELNET_DRAIN_MAX_BYTES + TELNET_DRAIN_CHUNK);
	assert(f.queued > 0);

	/* closed peer with data still queued: reported, no further reading */
	memset(&f, 0, sizeof(f));
	f.closed = 1;
	assert(telnet_drain_input(&f, f_avail, f_rd) == -1 && f.reads == 1);

	test_iac_and_login_input();
	test_send_and_idle();
	test_allowed_check();
	test_option_reply();
	test_offer();
	test_echo();
	test_console_esc();

	printf("PASS\n");
	return 0;
}
