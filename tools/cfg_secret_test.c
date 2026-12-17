/* Host test for the masking of secret values in the CLI (cli/cmd_cfg_secret.h).
 * Built by tools/test_wifi_ui.py with -I.../cli. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "cmd_cfg_secret.h"

int main(void)
{
	char out[32];
	static const char *const secret[] = { "WLN_WPAPSK1", "WLN_ApCliWPAPSK", "SYS_WG_PSK", "wln_wpapsk1", "SYS_ADMPASS", "SYS_PASS",
		"WLN_WPA_PASSPHASE", "WLN_WEP_KEY", "SYS_WG_KEY", "SYS_GROUP_KEY", "WLN_RADIUS_SECRETE", "SYS_USERS", "WLN_WapiPsk1", "POE_PASS", "WLN_WscPinCode" };
	static const char *const plain[] = { "WLN_SSID1", "LAN_IP", "SYS_OPMODE", "WLN_Channel", "SYS_NET2_IP", "DNS_SRV1", "", "WLN_AuthMode" };
	unsigned i;

	for (i = 0; i < sizeof secret / sizeof secret[0]; i++) assert(cfg_name_is_secret(secret[i]));
	for (i = 0; i < sizeof plain / sizeof plain[0]; i++) assert(!cfg_name_is_secret(plain[i]));
	assert(!cfg_name_is_secret(NULL));

	cfg_mask_value(out, sizeof out, "hunter2hunter2");
	assert(!strcmp(out, "<set, 14 chars>"));
	cfg_mask_value(out, sizeof out, "");
	assert(!strcmp(out, "<empty>"));
	cfg_mask_value(out, sizeof out, NULL);
	assert(!strcmp(out, "<empty>"));
	cfg_mask_value(out, 8, "0123456789"); /* never beyond the buffer */
	assert(strlen(out) < 8 && !strstr(out, "0123456789"));

	puts("PASS: secret configuration values are masked in the CLI");
	return 0;
}
