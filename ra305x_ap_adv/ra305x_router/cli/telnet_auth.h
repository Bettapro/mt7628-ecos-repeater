/* Telnet login helpers for cli/cmd_proc.c: attempt limit, discard of the
 * input queued while a wrong password was being refused, option negotiation
 * parser and replies, server side echo, input accepted before login, bounded output, idle limit,
 * pacing of the "still allowed" check and the arrow keys of the console.
 * Pure functions, so tools/telnet_auth_test.c can build them on the host. */
#ifndef TELNET_AUTH_H
#define TELNET_AUTH_H

#include <string.h>

/* wrong passwords allowed on one connection; the last one closes it */
#define TELNET_AUTH_MAX_FAILS	3
/* upper bounds of one discard pass, so a flooding client cannot hold the thread */
#define TELNET_DRAIN_MAX_BYTES	4096
#define TELNET_DRAIN_CHUNK	64

#define TELNET_AUTH_RETRY	0
#define TELNET_AUTH_CLOSE	1

/* Register one wrong password. conn_fails counts them on the current connection
 * (the third closes it); delay_fails counts them since the last successful login
 * and sets the growing pause (*pause_ticks), so reconnecting does not shorten it.
 * Returns TELNET_AUTH_RETRY or TELNET_AUTH_CLOSE. */
static inline int telnet_auth_register_fail(int *conn_fails, int *delay_fails, int *pause_ticks)
{
	(*conn_fails)++;
	(*delay_fails)++;
	*pause_ticks = 200 * (*delay_fails < 5 ? *delay_fails : 5);
	return *conn_fails >= TELNET_AUTH_MAX_FAILS ? TELNET_AUTH_CLOSE : TELNET_AUTH_RETRY;
}

/* Discard the input already queued: avail() tells whether data can be read
 * without blocking, rd() reads at most len bytes (0 = closed, <0 = error).
 * Returns the bytes discarded, or -1 if the peer closed or failed. */
static inline int telnet_drain_input(void *ctx, int (*avail)(void *),
				     int (*rd)(void *, unsigned char *, int))
{
	unsigned char tmp[TELNET_DRAIN_CHUNK];
	int total = 0, n;

	while (total < TELNET_DRAIN_MAX_BYTES && avail(ctx) > 0) {
		n = rd(ctx, tmp, sizeof(tmp));
		if (n <= 0)
			return -1;
		total += n;
	}
	return total;
}

/* idle time after which a client that has not logged in is closed (100 ticks/s) */
#define TELNET_LOGIN_IDLE_TICKS	(60 * 100)

/* time from the connection within which the login must succeed, whatever is received */
#define TELNET_LOGIN_MAX_TICKS	(120 * 100)

/* 1 when a connected client that has not logged in has been silent too long or has
 * not logged in in time; safe on counter wrap */
static inline int telnet_login_expired(int logged_in, unsigned long long now,
				       unsigned long long last_rx,
				       unsigned long long accepted)
{
	return !logged_in && (now - last_rx >= TELNET_LOGIN_IDLE_TICKS
			      || now - accepted >= TELNET_LOGIN_MAX_TICKS);
}

/* how often an open session checks that telnet is still allowed (reads the settings) */
#define TELNET_ALLOWED_CHECK_TICKS	(2 * 100)

/* 1 when the check is due, and then *last is moved to now; safe on counter wrap */
static inline int telnet_allowed_check_due(unsigned long long now, unsigned long long *last)
{
	if (now - *last < TELNET_ALLOWED_CHECK_TICKS)
		return 0;
	*last = now;
	return 1;
}

/* logged in client with a full send buffer: waits of 100 ms, 3 s in total */
#define TELNET_SEND_WAIT_TICKS	10
#define TELNET_SEND_WAITS	30
/* waits for all the writes of one command: 60 s */
#define TELNET_SEND_CMD_WAITS	600
/* ticks telnet_close_client() waits for other threads to leave send() */
#define TELNET_CLOSE_WAITS	100

#define TELNET_SEND_OK		0
#define TELNET_SEND_FULL	1	/* not all accepted within the allowed waits */
#define TELNET_SEND_ERROR	2

/* Send len bytes through wr(), which never blocks and returns the bytes it
 * accepted, 0 when it would block or <0 on error. waits bounds the calls to
 * wait() for the whole message. */
static inline int telnet_send_all(void *ctx, int (*wr)(void *, const char *, int),
				  void (*wait)(void *), const char *msg, int len, int waits)
{
	int n;

	while (len > 0) {
		n = wr(ctx, msg, len);
		if (n < 0)
			return TELNET_SEND_ERROR;
		msg += n;
		len -= n;
		if (len > 0) {
			if (waits-- <= 0)
				return TELNET_SEND_FULL;
			wait(ctx);
		}
	}
	return TELNET_SEND_OK;
}

#define TELNET_IAC	255
#define TELNET_DONT	254
#define TELNET_DO	253
#define TELNET_WONT	252
#define TELNET_WILL	251
#define TELNET_SB	250
#define TELNET_SE	240

/* results of telnet_iac_feed() */
#define TELNET_IAC_DATA		0	/* the byte is user input */
#define TELNET_IAC_NONE		1	/* the byte belongs to a command */
#define TELNET_IAC_OPTION	2	/* the byte is the option of s->cmd (WILL..DONT) */

#define TELNET_ST_DATA		0
#define TELNET_ST_IAC		1
#define TELNET_ST_OPT		2
#define TELNET_ST_SB		3
#define TELNET_ST_SB_IAC	4

struct telnet_iac {
	unsigned char state;
	unsigned char cmd;	/* WILL, WONT, DO or DONT waiting for its option */
	/* TELNET_OPT_OFF/OFFERED/ON: ECHO and SUPPRESS-GO-AHEAD on this side */
	unsigned char us_echo, us_sga;
	/* SUPPRESS-GO-AHEAD on the client side */
	unsigned char him_sga;
	/* options already refused on this connection, one bit each */
	unsigned char refused_do[32];
	unsigned char refused_will[32];
};

static inline void telnet_iac_reset(struct telnet_iac *s)
{
	memset(s, 0, sizeof(*s));	/* TELNET_ST_DATA is 0 */
}

/* Feed one received byte. IAC IAC is the data byte 255; a subnegotiation
 * (IAC SB ... IAC SE) of any length is discarded. */
static inline int telnet_iac_feed(struct telnet_iac *s, unsigned char c)
{
	switch (s->state) {
	case TELNET_ST_IAC:
		s->state = TELNET_ST_DATA;
		if (c == TELNET_IAC)
			return TELNET_IAC_DATA;
		if (c == TELNET_SB)
			s->state = TELNET_ST_SB;
		else if (c >= TELNET_WILL) {
			s->cmd = c;
			s->state = TELNET_ST_OPT;
		}
		return TELNET_IAC_NONE;
	case TELNET_ST_OPT:
		s->state = TELNET_ST_DATA;
		return TELNET_IAC_OPTION;
	case TELNET_ST_SB:
		if (c == TELNET_IAC)
			s->state = TELNET_ST_SB_IAC;
		return TELNET_IAC_NONE;
	case TELNET_ST_SB_IAC:
		s->state = c == TELNET_SE ? TELNET_ST_DATA : TELNET_ST_SB;
		return TELNET_IAC_NONE;
	default:
		if (c != TELNET_IAC)
			return TELNET_IAC_DATA;
		s->state = TELNET_ST_IAC;
		return TELNET_IAC_NONE;
	}
}

#define TELNET_OPT_ECHO		1
#define TELNET_OPT_SGA		3	/* suppress go ahead */

#define TELNET_OPT_OFF		0
#define TELNET_OPT_OFFERED	1	/* WILL sent, waiting for DO or DONT */
#define TELNET_OPT_ON		2

#define TELNET_OFFER_LEN	6

/* Bytes to send when a client connects: the server does the echo, one character at a
 * time. A client that never answers keeps echoing by itself (nothing is echoed here). */
static inline int telnet_option_offer(struct telnet_iac *s, unsigned char *out)
{
	out[0] = TELNET_IAC;
	out[1] = TELNET_WILL;
	out[2] = TELNET_OPT_ECHO;
	out[3] = TELNET_IAC;
	out[4] = TELNET_WILL;
	out[5] = TELNET_OPT_SGA;
	s->us_echo = s->us_sga = TELNET_OPT_OFFERED;
	return TELNET_OFFER_LEN;
}

/* 1 when the client accepted that the server echoes */
static inline int telnet_echo_on(const struct telnet_iac *s)
{
	return s->us_echo == TELNET_OPT_ON;
}

/* Verb to answer with (IAC verb opt) after TELNET_IAC_OPTION, or 0 for no answer.
 * ECHO and SUPPRESS-GO-AHEAD of this side and SUPPRESS-GO-AHEAD of the client are
 * answered only when their state changes, and the answer to our own offer is not
 * answered. Every other option (the echo of the client too) is refused, once per
 * option: DO gets WONT, WILL gets DONT, WONT and DONT get nothing, so no loop. */
static inline unsigned char telnet_option_reply(struct telnet_iac *s, unsigned char opt)
{
	unsigned char *refused, *us, bit = 1 << (opt & 7);
	unsigned char was;

	if ((opt == TELNET_OPT_ECHO || opt == TELNET_OPT_SGA)
	    && (s->cmd == TELNET_DO || s->cmd == TELNET_DONT)) {
		us = opt == TELNET_OPT_ECHO ? &s->us_echo : &s->us_sga;
		was = *us;
		if (s->cmd == TELNET_DO) {
			*us = TELNET_OPT_ON;
			return was == TELNET_OPT_OFF ? TELNET_WILL : 0;
		}
		*us = TELNET_OPT_OFF;
		return was == TELNET_OPT_ON ? TELNET_WONT : 0;
	}
	if (opt == TELNET_OPT_SGA) {
		was = s->him_sga;
		s->him_sga = s->cmd == TELNET_WILL;
		if (was == s->him_sga)
			return 0;
		return s->cmd == TELNET_WILL ? TELNET_DO : TELNET_DONT;
	}
	if (s->cmd == TELNET_DO)
		refused = s->refused_do;
	else if (s->cmd == TELNET_WILL)
		refused = s->refused_will;
	else
		return 0;
	if (refused[opt >> 3] & bit)
		return 0;
	refused[opt >> 3] |= bit;
	return s->cmd == TELNET_DO ? TELNET_WONT : TELNET_DONT;
}

#define TELNET_ECHO_NAME	0
#define TELNET_ECHO_PASSWORD	1
#define TELNET_ECHO_SHELL	2
#define TELNET_ECHO_MAX		3

/* What to echo for one input byte while the server does the echo; returns the number
 * of bytes put in out. Enter is echoed as CR LF, and the LF or NUL that follows a CR
 * (after_cr) as nothing. Before the login backspace erases only a typed character and
 * the password shows as '*'; after the login the console draws the erase itself. */
static inline int telnet_echo_bytes(int stage, unsigned char c, int after_cr,
				    int login_len, int login_cap, char *out)
{
	if (c == 0 || (c == 0xa && after_cr) || c == TELNET_IAC)
		return 0;
	if (c == 0xd || c == 0xa) {
		out[0] = 0xd;
		out[1] = 0xa;
		return 2;
	}
	if (c == 0x8 || c == 0x7f) {
		if (stage == TELNET_ECHO_SHELL || login_len <= 0)
			return 0;
		out[0] = 0x8;
		out[1] = ' ';
		out[2] = 0x8;
		return 3;
	}
	if (c < 0x20 && !(c == 0x9 && stage == TELNET_ECHO_SHELL))
		return 0;
	if (stage != TELNET_ECHO_SHELL && login_len >= login_cap - 1)
		return 0;
	out[0] = stage == TELNET_ECHO_PASSWORD ? '*' : c;
	return 1;
}

#define CONSOLE_ESC_TEXT	0	/* not part of a sequence */
#define CONSOLE_ESC_PART	1	/* ESC or the '[' after it */
#define CONSOLE_ESC_FINAL	2	/* the byte that ends ESC [ x */

/* Feed every console byte: *state (0 at start) goes back to 0 after any byte that
 * does not continue a sequence, so a later 'A' is not taken as an arrow key. */
static inline int console_esc_feed(unsigned char *state, unsigned char c)
{
	unsigned char was = *state;

	*state = 0;
	if (c == 0x1b) {
		*state = 1;
		return CONSOLE_ESC_PART;
	}
	if (was && c == '[') {
		*state = 2;
		return CONSOLE_ESC_PART;
	}
	return was == 2 ? CONSOLE_ESC_FINAL : CONSOLE_ESC_TEXT;
}

/* One byte of user name or password: text is appended (up to cap - 1),
 * backspace and DEL erase, any other control byte is ignored. Enter and
 * Ctrl+C are handled by the caller. */
static inline void telnet_login_input(unsigned char c, char *buf, int *len, int cap)
{
	if (c == 0x8 || c == 0x7f) {
		if (*len > 0)
			(*len)--;
	} else if (c >= 0x20 && *len < cap - 1) {
		buf[(*len)++] = c;
	}
}

#endif
