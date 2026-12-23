/* Host test for the uplink settings the Wi-Fi driver reads from its profile at start
 * (common/cmm_profile.c): every security the settings pages save, names and passwords with ';'.
 * The reader and the uplink block are cut from the source by tools/test_wifi_ui.py. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define IN
#define OUT
typedef unsigned char UCHAR, *PUCHAR, BOOLEAN;
typedef char RTMP_STRING;
typedef int INT;
#define TRUE 1
#define FALSE 0
#define MAX_PARAM_BUFFER_SIZE 2048
#define MAC_ADDR_LEN 6
#define MAX_LEN_OF_SSID 32
#define MAX_APCLI_NUM 1
#define MIN_NET_DEVICE_FOR_APCLI 0x20
enum { Ndis802_11AuthModeOpen, Ndis802_11AuthModeShared, Ndis802_11AuthModeAutoSwitch,
	Ndis802_11AuthModeWPA, Ndis802_11AuthModeWPAPSK, Ndis802_11AuthModeWPA2PSK };
enum { Ndis802_11WEPEnabled, Ndis802_11WEPDisabled, Ndis802_11TKIPEnable, Ndis802_11AESEnable };
#define MTWF_LOG(...) ((void)0)
#define NdisZeroMemory(d, n) memset(d, 0, n)
#define NdisMoveMemory(d, s, n) memmove(d, s, n)
#define os_alloc_mem(a, p, n) (*(p) = malloc(n))
#define os_free_mem(a, p) free(p)
#define rtstrstr strstr
static int rtstrcasecmp(const char *a, const char *b) { return strcasecmp(a, b) == 0; }
static char *rstrtok(char *s, const char *d) { return strtok(s, d); }
static char *RTMPFindSection(char *buffer) { return buffer; }
static void AtoH(const char *src, UCHAR *dst, int len)
{
	unsigned v;
	(void)len;
	sscanf(src, "%2x", &v);
	*dst = (UCHAR)v;
}

struct wifi_dev { int AuthMode, WepStatus; };
typedef struct {
	struct wifi_dev wdev;
	UCHAR CfgSsidLen, Valid;
	char CfgSsid[MAX_LEN_OF_SSID];
	UCHAR CfgApCliBssid[MAC_ADDR_LEN], WantedBssid[MAC_ADDR_LEN];
	int PairCipher, GroupCipher, bMixCipher;
	UCHAR PSK[64], PSKLen, PMK[32];
} APCLI_STRUCT, *PAPCLI_STRUCT;
typedef struct { struct { APCLI_STRUCT ApCliTab[1]; } ApCfg; } RTMP_ADAPTER;

static char key_used[80], ssid_used[40];
static int RT_CfgSetWPAPSKKey(RTMP_ADAPTER *pAd, const char *key, int key_len, PUCHAR ssid, int ssid_len, PUCHAR pmk)
{
	(void)pAd; (void)pmk;
	memcpy(key_used, key, key_len);
	key_used[key_len] = 0;
	memcpy(ssid_used, ssid, ssid_len);
	ssid_used[ssid_len] = 0;
	return TRUE;
}
static void RTMPMakeRSNIE(RTMP_ADAPTER *pAd, int auth, int wep, int idx) { (void)pAd; (void)auth; (void)wep; (void)idx; }

/* IMPLEMENTATION */

static RTMP_ADAPTER ad;
#define UP (ad.ApCfg.ApCliTab[0])

static void load(const char *ssid, const char *auth, const char *cipher, const char *key, const char *bssid)
{
	static char profile[1024];

	key_used[0] = ssid_used[0] = 0;
	snprintf(profile, sizeof(profile), "Default\nApCliSsid=%s\n%s%s%sApCliAuthMode=%s\nApCliEncrypType=%s\nApCliWPAPSK=%s\n",
		ssid, bssid ? "ApCliBssid=" : "", bssid ? bssid : "", bssid ? "\n" : "", auth, cipher, key);
	parse_uplink(&ad, profile);
}

static void check_name_and_key(const char *ssid, const char *key)
{
	memset(&ad, 0, sizeof(ad));
	load(ssid, "WPA2PSK", "AES", key, NULL);
	assert(UP.CfgSsidLen == strlen(ssid) && !memcmp(UP.CfgSsid, ssid, strlen(ssid)));
	assert(UP.PSKLen == strlen(key) && !memcmp(UP.PSK, key, strlen(key)));
	assert(!strcmp(key_used, key) && !strcmp(ssid_used, ssid));
}

int main(void)
{
	char name33[34], key64[65], key65[66];

	/* what the pages save: open, WPA2, WPA/WPA2 mixed */
	load("Home", "OPEN", "NONE", "", NULL);
	assert(UP.wdev.AuthMode == Ndis802_11AuthModeOpen && UP.wdev.WepStatus == Ndis802_11WEPDisabled);
	load("Home", "WPA2PSK", "AES", "abcdefgh", NULL);
	assert(UP.wdev.AuthMode == Ndis802_11AuthModeWPA2PSK && UP.wdev.WepStatus == Ndis802_11AESEnable);
	load("Home", "WPAPSKWPA2PSK", "TKIPAES", "abcdefgh", NULL);
	assert(UP.wdev.AuthMode == Ndis802_11AuthModeWPA2PSK && UP.wdev.WepStatus == Ndis802_11AESEnable);
	assert(UP.PairCipher == Ndis802_11AESEnable && UP.GroupCipher == Ndis802_11AESEnable);
	load("Home", "WPAPSK", "TKIP", "abcdefgh", NULL);
	assert(UP.wdev.AuthMode == Ndis802_11AuthModeWPAPSK && UP.wdev.WepStatus == Ndis802_11TKIPEnable);

	/* each choice of both save forms (the functions come from cgi_api.c) */
	{
		static const char *const choices[] = { "open", "wpa2", "mixed" };
		static const char *(*const saved[][2])(const char *, const char *) = {
			{ saved_auth_0, saved_cipher_0 }, { saved_auth_1, saved_cipher_1 } };
		unsigned f, s;

		for (f = 0; f < 2; f++)
			for (s = 0; s < 3; s++) {
				int open = !s;

				memset(&ad, 0, sizeof(ad));
				load("Home", saved[f][0](choices[s], choices[s]), saved[f][1](choices[s], choices[s]),
					open ? "" : "abcdefgh", NULL);
				assert(UP.wdev.AuthMode == (open ? Ndis802_11AuthModeOpen : Ndis802_11AuthModeWPA2PSK));
				assert(UP.wdev.WepStatus == (open ? Ndis802_11WEPDisabled : Ndis802_11AESEnable));
				assert(open || UP.PSKLen == 8);
			}
	}

	/* ';' is part of the name and of the password */
	check_name_and_key("Home;2", "abcdefgh;1234");
	check_name_and_key(";Home;", "a;b;c;d;");
	check_name_and_key("Home", ";;;;;;;;");
	/* length limits: 32 for the name, 8 to 64 for the password */
	memset(name33, 'n', 33);
	name33[33] = 0;
	memset(key64, 'k', 64);
	key64[64] = 0;
	memset(key65, 'k', 65);
	key65[65] = 0;
	check_name_and_key(name33 + 1, key64);
	memset(&ad, 0, sizeof(ad));
	load(name33, "WPA2PSK", "AES", key65, NULL);
	assert(UP.CfgSsidLen == 0 && UP.PSKLen == 0);
	load("Home", "WPA2PSK", "AES", "abc;def", NULL);
	assert(UP.PSKLen == 0);

	/* the BSSID of the settings is the access point wanted; without it, none */
	load("Home", "WPA2PSK", "AES", "abcdefgh", "00:11:22:33:44:55");
	assert(UP.WantedBssid[5] == 0x55 && UP.CfgApCliBssid[5] == 0x55);
	load("Home", "WPA2PSK", "AES", "abcdefgh", NULL);
	assert(!UP.WantedBssid[5] && !UP.CfgApCliBssid[5]);

	puts("apcli_profile_test OK");
	return 0;
}
