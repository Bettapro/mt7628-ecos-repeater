/* Host test for the console ring and syslog server parsing (init/logbuf.c).
 * Built by tools/test_wifi_ui.py with -DLOGBUF_HOST_TEST. */
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <arpa/inet.h>
#include "../ra305x_ap_adv/ra305x_router/init/logbuf.c"

/* diag_printf of the target: the calls and what they printed */
static char printed[4096];
static int calls;

int diag_printf(const char *fmt, ...)
{
	va_list ap;
	size_t l = strlen(printed);

	va_start(ap, fmt);
	vsnprintf(printed + l, sizeof printed - l, fmt, ap);
	va_end(ap);
	calls++;
	return 0;
}

static void clear(void)
{
	printed[0] = 0;
	calls = 0;
}

static int arg_reads;
static int once(void)
{
	return ++arg_reads;
}

static void test_syslog(void)
{
	char big[600];
	int i;

	/* one diag_printf, the module tag, exactly one newline, arguments read once */
	clear();
	SysLog(LOG_USER|SYS_LOG_INFO|LOGM_DHCPD, "sending ACK %d\n\r\n", once());
	assert(calls == 1 && arg_reads == 1 && !strcmp(printed, "[DHCPD] sending ACK 1\n"));
	clear();
	SysLog(SYS_LOG_DEBUG|LOGM_DDNS, "\n%s", "x");
	assert(calls == 1 && !strcmp(printed, "[DDNS] x\n"));
	clear();
	SysLog(SYS_LOG_INFO, "\n");
	assert(calls == 0);
	/* a long message is cut and still ends the line */
	memset(big, 'a', sizeof big - 1);
	big[sizeof big - 1] = 0;
	clear();
	SysLog(SYS_LOG_INFO|LOGM_WLAN, "%s", big);
	assert(calls == 1 && strlen(printed) == strlen(STR_WLAN) + 1 + SYSLOG_LINE - 1 + 1 && printed[strlen(printed) - 1] == '\n');
	/* messages for dropped packets are not printed */
	clear();
	SysLog(LOG_DROPPK|SYS_LOG_NOTICE|LOGM_FIREWALL, "drop");
	assert(calls == 0);
	/* NOTICE: SYSLOG_BURST per module and window, then counted */
	test_ticks = 100000;
	clear();
	for (i = 0; i < SYSLOG_BURST + 5; i++) SysLog(LOG_AUTH|SYS_LOG_NOTICE|LOGM_HTTPD, "failed");
	assert(calls == SYSLOG_BURST);
	clear();
	SysLog(LOG_USER|SYS_LOG_NOTICE|LOGM_SYSTEM, "System start");	/* another module: its own count */
	SysLog(LOG_USER|SYS_LOG_INFO|LOGM_HTTPD, "info");		/* INFO is never held back */
	assert(calls == 2);
	test_ticks += SYSLOG_WINDOW;
	clear();
	SysLog(LOG_AUTH|SYS_LOG_NOTICE|LOGM_HTTPD, "failed");
	assert(calls == 2 && !strcmp(printed, "[HTTP] 5 more messages not shown\n[HTTP] failed\n"));
}

int main(void)
{
	static char out[LOG_SIZE + 16];
	unsigned long ip;
	unsigned short port;
	int i, n;
	const char *m = "wg: Connected\n";

	test_syslog();
	assert(logbuf_read(out, sizeof out) == 0 && out[0] == 0);
	for (i = 0; m[i]; i++) logbuf_putc(m[i]);
	n = logbuf_read(out, sizeof out);
	assert(n == (int)strlen(m) && !strcmp(out, m));
	/* a small buffer gets the newest characters */
	assert(logbuf_read(out, 5) == 4 && !strcmp(out, "ted\n"));
	/* overflow keeps the newest LOG_SIZE characters, oldest first */
	for (i = 0; i < LOG_SIZE * 2; i++) logbuf_putc((char)('a' + i % 26));
	n = logbuf_read(out, sizeof out);
	assert(n == LOG_SIZE && out[n - 1] == (char)('a' + (LOG_SIZE * 2 - 1) % 26) && out[0] == (char)('a' + LOG_SIZE % 26));

	assert(!logbuf_parse_server("10.8.0.1", &ip, &port) && ip == inet_addr("10.8.0.1") && port == htons(514));
	assert(!logbuf_parse_server("10.8.0.1:5514", &ip, &port) && port == htons(5514));
	assert(logbuf_parse_server("10.8.0.1:0", &ip, &port) && logbuf_parse_server("host:514", &ip, &port) && logbuf_parse_server("", &ip, &port));
	assert(logbuf_parse_server("0.0.0.0", &ip, &port) && logbuf_parse_server("10.8.0.1:70000", &ip, &port));
	puts("PASS: console log ring (order, overflow) and SysLog() lines and syslog server parsing");
	return 0;
}
