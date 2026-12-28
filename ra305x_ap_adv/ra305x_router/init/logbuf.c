/* Console log in RAM and to a remote syslog server.
 * Every character written with diag_printf (WireGuard, WSS, mDNS, DHCP,
 * routed networks ...) also goes into a 32 KB ring, shown by GET /log.html,
 * and complete lines are sent once a second as syslog over UDP to
 * SYS_LOG_SERVER ("a.b.c.d" or "a.b.c.d:port", default port 514; empty: off),
 * e.g. the WireGuard server, so the device can be followed without a serial
 * cable. Plain printf() output of the SDK is not captured. */
#ifndef LOGBUF_HOST_TEST
#include <cyg/kernel/kapi.h>
#include <cyg/infra/diag.h>
#include <network.h>
#include <arpa/inet.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <cfg_def.h>
#include <cfg_id.h>
#include <cyg/hal/hal_intr.h>
#else
/* host test: one thread */
#define CYG_INTERRUPT_STATE int
#define HAL_DISABLE_INTERRUPTS(s) ((s) = 0)
#define HAL_RESTORE_INTERRUPTS(s) ((void)(s))
#include <stdarg.h>
#include <stdio.h>
int diag_printf(const char *fmt, ...);
static unsigned long test_ticks;
#define cyg_current_time() test_ticks
#endif
#include "logbuf.h"
#include <ipv4_strict.h>
#include <eventlog.h>

/* power of two; 32 KB: at 8 KB the boot messages alone filled it */
#define LOG_SIZE 32768

static char ring[LOG_SIZE];
static volatile unsigned long head; /* total characters ever written */

/* called by every thread and by DSRs (diag_printf): the position is taken with
 * interrupts off, else a writer preempted inside head++ moves head backwards */
void logbuf_putc(char c)
{
	CYG_INTERRUPT_STATE old;
	unsigned long i;
	HAL_DISABLE_INTERRUPTS(old);
	i = head++;
	/* stored with interrupts still off: a writer preempted here left a zero byte the
	 * memory check took for corruption */
	ring[i & (LOG_SIZE - 1)] = c;
	HAL_RESTORE_INTERRUPTS(old);
}

/* Total characters ever written: with logbuf_copy() the page reads the ring in pieces,
 * without a copy as large as the ring. */
unsigned long logbuf_head(void)
{
	return head;
}

/* n characters starting at absolute position pos (logbuf_head() - LOG_SIZE <= pos) */
void logbuf_copy(unsigned long pos, char *out, int n)
{
	int i;
	for (i = 0; i < n; i++) out[i] = ring[(pos + i) & (LOG_SIZE - 1)];
}

int logbuf_size(void)
{
	return LOG_SIZE;
}

/* The last characters in order into out (up to size - 1); returns the length. */
int logbuf_read(char *out, int size)
{
	unsigned long h = head, start, i;
	int n;
	if (size <= 0) return 0;
	n = h < LOG_SIZE ? (int)h : LOG_SIZE;
	if (n > size - 1) n = size - 1;
	start = h - (unsigned long)n;
	for (i = 0; i < (unsigned long)n; i++) out[i] = ring[(start + i) & (LOG_SIZE - 1)];
	out[n] = 0;
	return n;
}

/* "a.b.c.d[:port]" -> address and port (network order); 0 if valid */
int logbuf_parse_server(const char *s, unsigned long *ip, unsigned short *port)
{
	char a[20];
	const char *c = strchr(s, ':');
	size_t l = c ? (size_t)(c - s) : strlen(s);
	struct in_addr in;
	long p = 514;
	if (!l || l >= sizeof a) return -1;
	memcpy(a, s, l);
	a[l] = 0;
	if (!ipv4_aton_strict(a, &in) || !in.s_addr) return -1;
	if (c) {
		char *end;
		p = strtol(c + 1, &end, 10);
		if (*end || p < 1 || p > 65535) return -1;
	}
	*ip = in.s_addr;
	*port = htons((unsigned short)p);
	return 0;
}

/* One SysLog() message is at most SYSLOG_LINE - 1 characters. NOTICE messages can be
 * caused from outside (port scans, wrong passwords): each module prints at most
 * SYSLOG_BURST of them every SYSLOG_WINDOW ticks (60 s) and counts the rest. */
#define SYSLOG_LINE	200
#define SYSLOG_BURST	6
#define SYSLOG_WINDOW	6000
#define SYSLOG_MODULES	32

static const char *syslog_tag(int module)
{
	switch (module) {
	case LOGM_SYSTEM:	return STR_SYS;
	case LOGM_DHCPC:	return STR_DHCPC;
	case LOGM_PPPOE:	return STR_POE;
	case LOGM_PPTP:		return STR_PTP;
	case LOGM_L2TP:		return STR_L2TP;
	case LOGM_PPPD:		return STR_PPP;
	case LOGM_DHCPD:	return STR_DHCPD;
	case LOGM_HTTPD:	return STR_HTP;
	case LOGM_FIREWALL:	return STR_FIRE;
	case LOGM_NTP:		return STR_NTP;
	case LOGM_DDNS:		return STR_DDNS;
	case LOGM_WLAN:		return STR_WLAN;
	}
	return "[LOG]";
}

/* SysLog() of include/eventlog.h. Not for DSRs (vsnprintf, stack). */
void syslog_line(int flags, const char *fmt, ...)
{
	static struct { unsigned long start; unsigned int sent, skipped; } limit[SYSLOG_MODULES];
	char line[SYSLOG_LINE];
	const char *tag = syslog_tag(flags & 0xffc0);
	va_list ap;
	int n;

	if ((flags & (0x07 << 3)) == LOG_DROPPK)	/* one for every dropped packet */
		return;
	if ((flags & 0x07) == SYS_LOG_NOTICE) {
		unsigned long now = (unsigned long)cyg_current_time();
		int m = (flags >> 6) & (SYSLOG_MODULES - 1);

		if (now - limit[m].start >= SYSLOG_WINDOW) {
			limit[m].start = now;
			limit[m].sent = 0;
		}
		if (limit[m].sent >= SYSLOG_BURST) {
			limit[m].skipped++;
			return;
		}
		limit[m].sent++;
		if (limit[m].skipped) {
			diag_printf("%s %u more messages not shown\n", tag, limit[m].skipped);
			limit[m].skipped = 0;
		}
	}
	va_start(ap, fmt);
	n = vsnprintf(line, sizeof line, fmt, ap);
	va_end(ap);
	if (n < 0)
		return;
	if (n >= (int)sizeof line)
		n = sizeof line - 1;
	while (n && (line[n - 1] == '\n' || line[n - 1] == '\r'))
		n--;
	line[n] = 0;
	for (n = 0; line[n] == '\n' || line[n] == '\r'; n++)
		;
	if (line[n])
		diag_printf("%s %s\n", tag, line + n);
}

#ifndef LOGBUF_HOST_TEST
extern int CFG_get_str(int id, char *val);

/* local time = uptime + log_clock_base (set by the sched thread, 0 until the time is known) */
static volatile long log_clock_base;
static int log_bol = 1;

void logbuf_set_clock(long local_base)
{
	log_clock_base = local_base;
}

/* "HH:MM:SS " with the local time, "+<seconds>s " before the time is known: no printf,
 * because diag_printf may also come from a DSR */
static void log_stamp(void)
{
	unsigned long up = (unsigned long)(cyg_current_time() / 100);
	long base = log_clock_base;
	char b[16];
	int n = 0, i;

	if (base) {
		unsigned long s = (unsigned long)(base + (long)up) % 86400UL;
		b[n++] = '0' + s / 36000; b[n++] = '0' + s / 3600 % 10; b[n++] = ':';
		b[n++] = '0' + s % 3600 / 600; b[n++] = '0' + s % 600 / 60; b[n++] = ':';
		b[n++] = '0' + s % 60 / 10; b[n++] = '0' + s % 10;
	} else {
		char d[10];
		int k = 0;
		b[n++] = '+';
		do { d[k++] = '0' + up % 10; up /= 10; } while (up && k < 10);
		while (k) b[n++] = d[--k];
		b[n++] = 's';
	}
	b[n++] = ' ';
	for (i = 0; i < n; i++)
		logbuf_putc(b[i]);
}

/*
 * Quiet serial console (SYS_SERIAL_QUIET=<minutes>, page: System > Logging). Every
 * character written to the UART is about 174 us of busy waiting at 57600 baud, with
 * interrupts off, in the thread that prints (often the Wi-Fi driver or the network
 * stack). With N minutes, the serial console stays active for N minutes after the start
 * and after the last character received on the serial line (cli/cmd_proc.c), then it is
 * silent; 0 (or empty) keeps it always active. The ring (log page, syslog) always gets
 * everything.
 */
static volatile int serial_quiet_min;			/* 0 = always active */
static volatile cyg_uint32 serial_last;	/* start, or last character received; 32 bits: never read torn */
static int serial_on = 1;		/* decided at the start of each line */

void logbuf_serial_quiet(int minutes)
{
	serial_quiet_min = minutes > 0 ? minutes : 0;
}

int logbuf_serial_quiet_get(void)
{
	return serial_quiet_min;
}

void logbuf_serial_wake(void)
{
	serial_last = (cyg_uint32)cyg_current_time();
}

/* 1 while the serial console is silent: from the time, not from the last line printed
 * (the console decides at the start of each line, so with nothing printed it would still
 * look active after the N minutes) */
int logbuf_serial_sleeping(void)
{
	int min = serial_quiet_min;
	return min && (cyg_uint32)cyg_current_time() - serial_last >= (cyg_uint32)min * 6000;
}

static void log_putc(char c, void **param)
{
	(void)param;
	if (log_bol) {
		/* once per line: the console never stops in the middle of a line */
		int min = serial_quiet_min;
		int on = !min || (cyg_uint32)cyg_current_time() - serial_last < (cyg_uint32)min * 6000;
		if (serial_on && !on) {
			static const char note[] = "[console quiet: press Enter here to show the messages again]\n";
			const char *p;
			for (p = note; *p; p++)
				diag_write_char(*p);
		}
		serial_on = on;
	}
	if (serial_on)
		diag_write_char(c);
	if (c == '\r' || c == 0)
		return;
	if (c != '\n' && c != '\t' && ((unsigned char)c < 0x20 || (unsigned char)c >= 0x7f))
		c = '.';
	if (log_bol && c != '\n')
		log_stamp();
	log_bol = c == '\n';
	logbuf_putc(c);
}

static cyg_handle_t log_handle;
static cyg_thread log_obj;
/* 8 KB: with a remote syslog server this thread sends packets, like sched (see sched.c) */
static char log_stack[8192];

/*
 * Memory corruption detector (diagnostics). log_putc() only writes printable characters,
 * newlines and tabs into the ring: any other byte was written by someone else (logs of
 * v21 and v28 showed pieces of network packets inside the log). Once a second the ring is
 * scanned; a foreign run is reported with its address, its offset in the 32-byte cache
 * line and a hex dump of the cache lines around it, then overwritten with '#' so it is
 * reported once. At most 20 reports per start.
 * Every second only the characters written since the last check are scanned (reading
 * the whole 32 KB ring evicted the whole data cache each second); the whole ring is
 * scanned every LOGBUF_FULL_CHECK seconds, so a run written into older text is still
 * found, at most that much later.
 */
#define LOGBUF_FULL_CHECK 60

static int logbuf_char_ok(unsigned char c)
{
	return c == '\n' || c == '\t' || (c >= 0x20 && c < 0x7f);
}

static void logbuf_check(void)
{
	extern void health_event(const char *fmt, ...);
	static int reports, rounds;
	static unsigned long checked;	/* characters before this position already scanned */
	unsigned long h = head, p, start;

	if (h < 64)
		return;
	h -= 64;	/* the newest characters may be being written right now */
	start = head > LOG_SIZE ? head - LOG_SIZE + 64 : 0;	/* the oldest may be being overwritten */
	if (++rounds >= LOGBUF_FULL_CHECK)
		rounds = 0;
	else if (checked > start && checked <= h)
		start = checked;
	checked = h;
	for (p = start; p < h; p++) {
		unsigned long k, n, a, from, to;
		if (logbuf_char_ok((unsigned char)ring[p & (LOG_SIZE - 1)]))
			continue;
		for (n = 1; p + n < h && n < 512 && !logbuf_char_ok((unsigned char)ring[(p + n) & (LOG_SIZE - 1)]); n++)
			;
		a = (unsigned long)&ring[p & (LOG_SIZE - 1)];
		if (reports < 20) {
			reports++;
			diag_printf("memcheck: %lu foreign bytes in the log buffer at 0x%08lx (cache line offset %lu, %lu s after start)\n",
				n, a, a & 31, (unsigned long)(cyg_current_time() / 100));
			/* the 32-byte cache lines that contain the run (at most 4), inside the ring */
			from = a & ~31UL;
			to = (a + n + 31) & ~31UL;
			if (to - from > 128)
				to = from + 128;
			if (from < (unsigned long)ring)
				from = (unsigned long)ring;
			if (to > (unsigned long)ring + LOG_SIZE)
				to = (unsigned long)ring + LOG_SIZE;
			for (k = from; k < to; k++) {
				if (k == from || ((k & 31) == 0))
					diag_printf("%smemcheck: %08lx:", k == from ? "" : "\n", k);
				diag_printf(" %02x", *(unsigned char *)k);
			}
			diag_printf("\n");
			health_event("Memory corruption: %lu foreign bytes at 0x%08lx", n, a);
		}
		for (k = 0; k < n; k++)
			ring[(p + k) & (LOG_SIZE - 1)] = '#';
		p += n;
	}
}

/* settings read again every LOG_CFG_PERIOD seconds, not every second */
#define LOG_CFG_PERIOD 10

/* sends the complete lines written since the last call */
static void log_thread(cyg_addrword_t arg)
{
	static char line[300], pkt[340], name[64], cfg[40];
	unsigned long sent;
	int s = -1, cfg_age = LOG_CFG_PERIOD;
	(void)arg;
	sent = head;
	for (;;) {
		unsigned long ip, h, bol;
		unsigned short port;
		int n = 0;
		cyg_thread_delay(100);
		logbuf_check();
		if (++cfg_age >= LOG_CFG_PERIOD) {
			cfg_age = 0;
			cfg[0] = 0;
			CFG_get_strn(CFG_SYS_LOG_SERVER, cfg, sizeof cfg);
			name[0] = 0;
			CFG_get_strn(CFG_SYS_MDNS_NAME, name, sizeof name);
		}
		h = head;
		if (!cfg[0] || logbuf_parse_server(cfg, &ip, &port)) { sent = h; continue; }
		if ((long)(h - sent) < 0) sent = h;	/* never ahead of the writers */
		if (h - sent > LOG_SIZE) sent = h - LOG_SIZE; /* overwritten: skip ahead */
		if (s < 0 && (s = socket(AF_INET, SOCK_DGRAM, 0)) < 0) continue;
		bol = sent;	/* start of the line being collected */
		while (sent < h) {
			char c = ring[sent & (LOG_SIZE - 1)];
			sent++;
			if (c == '\r') continue;
			if (c != '\n' && n < (int)sizeof line - 1) { line[n++] = c; continue; }
			if (c != '\n') continue; /* overlong line: rest dropped */
			if (n) {
				struct sockaddr_in to;
				int m;
				line[n] = 0;
				/* <14>: facility user, severity info */
				m = snprintf(pkt, sizeof pkt, "<14>%s: %s", name[0] ? name : "extender", line);
				memset(&to, 0, sizeof to);
				to.sin_len = sizeof to;
				to.sin_family = AF_INET;
				to.sin_addr.s_addr = ip;
				to.sin_port = port;
				sendto(s, pkt, m < (int)sizeof pkt ? m : (int)sizeof pkt - 1, 0, (struct sockaddr *)&to, sizeof to);
			}
			n = 0;
			bol = sent;
		}
		/* a partial line stays in the ring: send it with the rest next time, from its
		 * start (not "sent - n": an overlong line has more characters than n) */
		sent = bol;
	}
}

/* as early as possible: the boot messages go into the ring too */
void logbuf_capture(void)
{
	diag_init_putc(log_putc);
}

/* after the configuration is loaded: the sender reads SYS_LOG_SERVER */
void logbuf_start(void)
{
	char v[CFG_STR_MAX_SZ + 1];	/* CFG_get_str copies without a limit */

	v[0] = 0;
	CFG_get_str(CFG_SYS_SERIAL_QUIET, v);
	serial_quiet_min = atoi(v) > 0 && atoi(v) <= 120 ? atoi(v) : 0;
	cyg_thread_create(15, log_thread, 0, "syslog", log_stack, sizeof log_stack, &log_handle, &log_obj);
	cyg_thread_resume(log_handle);
}
#endif
