/* Host test for diag_check_string() of the Wi-Fi driver console printer
 * (rt_ecos.c of both Wi-Fi driver trees). tools/test_wifi_ui.py cuts the function from the
 * source and pastes it at IMPLEMENTATION, so this tests the real code. */
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

typedef bool cyg_bool;

/* IMPLEMENTATION */

#define CHECK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); return 1; } } while (0)

int main(void)
{
	CHECK(diag_check_string("plain SSID 123"), "plain ASCII is accepted");
	CHECK(diag_check_string("caf\xc3\xa9 \xe6\x97\xa5\xe6\x9c\xac"), "UTF-8 SSID is accepted");
	CHECK(diag_check_string("\xff\xfe raw bytes"), "bytes >= 0x80 are accepted");
	CHECK(diag_check_string("a\tb\r\n"), "CR, LF and tab are accepted");
	CHECK(!diag_check_string("bad\x01" "x"), "control byte is refused");
	CHECK(!diag_check_string("bad\x7f" "x"), "DEL is refused");
	puts("rt_ecos_check_test: PASS");
	return 0;
}
