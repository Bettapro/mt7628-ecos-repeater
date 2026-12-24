/* Host test of the web server reload (HTTPD_daemon in httpd/src/httpd.c): a request that comes
 * while http_config runs is served by the next round. The block is cut from the source by
 * tools/test_wifi_ui.py and pasted at IMPLEMENTATION. */
#include <assert.h>
#include <stdio.h>

static int HTTPD_reconf, configs, again;
static void http_config(void) { configs++; if (again) { again = 0; HTTPD_reconf = 1; } }

static void turn(void)
{
/* IMPLEMENTATION */
}

int main(void)
{
	turn();
	assert(configs == 0);
	HTTPD_reconf = 1; turn(); turn();
	assert(configs == 1 && !HTTPD_reconf);
	/* the password changes again while the new settings are read */
	HTTPD_reconf = 1; again = 1; turn();
	assert(configs == 2 && HTTPD_reconf);
	turn(); turn();
	assert(configs == 3 && !HTTPD_reconf);
	puts("PASS: web server reload asked for during a reload is not lost");
	return 0;
}
