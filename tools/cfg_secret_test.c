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
		"WLN_WPA_PASSPHASE", "WLN_WEP_KEY", "SYS_WG_KEY", "SYS_GROUP_KEY", "SYS_API_TOKEN", "WLN_RADIUS_SECRETE", "SYS_USERS", "WLN_WapiPsk1", "POE_PASS", "WLN_WscPinCode",
		"WLN_RADIUS_Key", "WLN_Key1Str", "WLN_Wds1Key", "WLN_ApCliKey1Str", "WLN_WEP_KEY", "SYS_WG_WSS_KEY", "DDNS_SET", "DDNS_SET2", "ddns_set10", "DDNS_SET.3", "SYS_ADMPASS.1", "SYS_RND_SEED" };
	static const char *const plain[] = { "WLN_SSID1", "LAN_IP", "SYS_OPMODE", "WLN_Channel", "SYS_NET2_IP", "DNS_SRV1", "", "WLN_AuthMode",
		/* hold a number or a type, not a key: readable */
		"WLN_WEP_KEYMODE", "WLN_WEP_KEYSET", "LAN_DHCPD_PASS_WDN", "POE_PASSWDALG", "wln_wep_keymode", "WLN_WPA_REKEYTIME",
		"WLN_RekeyInterval", "WLN_Key1Type", "WLN_DefaultKeyID", "WLN_WscKeyMGMT", "SYS_GROUP_SALT",
		/* the extra names are exact: a longer name is not one of them */
		"DDNS_SETTINGS", "DDNS_SET2x", "SYS_RND_SEEDS" };
	unsigned i;

	for (i = 0; i < sizeof secret / sizeof secret[0]; i++) assert(cfg_name_is_secret(secret[i]));
	for (i = 0; i < sizeof plain / sizeof plain[0]; i++) assert(!cfg_name_is_secret(plain[i]));
	assert(!cfg_name_is_secret(NULL));

	/* command lines that may carry a secret are not logged */
	assert(cfg_line_has_secret("iwpriv ra0 set WPAPSK=hunter2hunter2"));
	assert(cfg_line_has_secret("set sys_pass abc"));
	assert(cfg_line_has_secret("set SYS_WG_KEY abc"));
	assert(!cfg_line_has_secret("iwpriv ra0 set Channel=6"));
	assert(!cfg_line_has_secret("fw rule"));
	assert(!cfg_line_has_secret("") && !cfg_line_has_secret(NULL));

	cfg_mask_value(out, sizeof out, "hunter2hunter2");
	assert(!strcmp(out, "<set, 14 chars>"));
	cfg_mask_value(out, sizeof out, "");
	assert(!strcmp(out, "<empty>"));
	cfg_mask_value(out, sizeof out, NULL);
	assert(!strcmp(out, "<empty>"));
	cfg_mask_value(out, 8, "0123456789"); /* never beyond the buffer */
	assert(strlen(out) < 8 && !strstr(out, "0123456789"));

	/* "iwpriv <if> show" answers: keys and passphrases are masked, other lines unchanged */
	{
		char big[512], small[24];
		const char *in = "SSID = myNet\nWPAPSK = hunter2hunter2\nChannel=6\nKey1Str:abcde\nDefaultKeyID\nlast line";
		cfg_mask_secret_lines(big, sizeof big, in);
		assert(!strcmp(big, "SSID = myNet\nWPAPSK = ****\nChannel=6\nKey1Str:****\n****\nlast line"));
		assert(!strstr(big, "hunter2") && !strstr(big, "abcde"));
		cfg_mask_secret_lines(big, sizeof big, "WPAPSK=\r\nSSID=x\r\n");
		assert(!strcmp(big, "WPAPSK=****\r\nSSID=x\r\n"));
		cfg_mask_secret_lines(big, sizeof big, "");
		assert(big[0] == 0);
		cfg_mask_secret_lines(small, sizeof small, "WPAPSK=hunter2hunter2\nChannel=6\nSSID=abcdefghijklmnop\n");
		assert(strlen(small) < sizeof small && !strstr(small, "hunter2")); /* never beyond the buffer */
		cfg_mask_secret_lines(small, 1, "abc");
		assert(small[0] == 0);
	}

	puts("PASS: secret configuration values are masked in the CLI");
	return 0;
}
