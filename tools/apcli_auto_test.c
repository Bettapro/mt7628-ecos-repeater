/* Host test for the uplink auto connect of the Wi-Fi driver: candidate choice (ap/ap_apcli.c),
 * the BSSID set by the user (ap/ap_cfg.c) and the probes of its scan (common/scan.c).
 * The functions are cut from the sources by tools/test_wifi_ui.py and pasted at IMPLEMENTATION. */
#include <assert.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define APCLI_SUPPORT
#define APCLI_AUTO_CONNECT_SUPPORT
#define IN
#define OUT
#define VOID void
typedef unsigned char UCHAR, *PUCHAR, BOOLEAN;
typedef char RTMP_STRING;
typedef int INT;
#define TRUE 1
#define FALSE 0
#define MAC_ADDR_LEN 6
#define MAX_LEN_OF_SSID 32
#define MAX_LEN_OF_BSS_TABLE 64
#define OPMODE_AP 1
#define INT_APCLI 3
#define INT_MBSSID 1
#define BW_40 1
#define SCAN_ACTIVE 1
#define MTWF_LOG(...) ((void)0)
#define simple_strtol strtol
#define NdisZeroMemory(d, n) memset(d, 0, n)
#define NdisMoveMemory(d, s, n) memmove(d, s, n)
#define COPY_MAC_ADDR(d, s) memcpy(d, s, MAC_ADDR_LEN)
#define MAC_ADDR_EQUAL(a, b) (!memcmp(a, b, MAC_ADDR_LEN))
#define SSID_EQUAL(s1, l1, s2, l2) (((l1) == (l2)) && !memcmp(s1, s2, l1))
static UCHAR ZERO_MAC_ADDR[MAC_ADDR_LEN];

typedef struct { UCHAR SsidLength; UCHAR Ssid[MAX_LEN_OF_SSID]; } NDIS_802_11_SSID;
typedef struct {
	UCHAR Bssid[MAC_ADDR_LEN];
	char Ssid[MAX_LEN_OF_SSID];
	UCHAR SsidLen, Channel;
	signed char Rssi;
	int AuthMode, AuthModeAux, WepStatus, WPA, WPA2;
	struct { struct { int RecomWidth, ExtChanOffset; } AddHtInfo; } AddHtInfo;
} BSS_ENTRY;
typedef struct { UCHAR BssNr; BSS_ENTRY BssEntry[MAX_LEN_OF_BSS_TABLE]; } BSS_TABLE;
typedef struct {
	BOOLEAN Enable, AutoConnectFlag;
	UCHAR CfgSsidLen;
	char CfgSsid[MAX_LEN_OF_SSID];
	UCHAR CfgApCliBssid[MAC_ADDR_LEN], WantedBssid[MAC_ADDR_LEN];
	struct { BSS_TABLE SsidBssTab; UCHAR after[sizeof(BSS_ENTRY)]; } MlmeAux;
} APCLI_STRUCT, *PAPCLI_STRUCT;
typedef struct { int ioctl_if, ioctl_if_type; } *POS_COOKIE, COOKIE;
typedef struct { APCLI_STRUCT ApCliTab[1]; BOOLEAN ApCliAutoConnectRunning; } AP_ADMIN_CONFIG;
typedef struct {
	void *OS_Cookie;
	AP_ADMIN_CONFIG ApCfg;
	BSS_TABLE ScanTab;
	struct { UCHAR Channel; struct { struct { int BW, EXTCHA; } field; } RegTransmitSetting; } CommonCfg;
	struct { struct { BOOLEAN bScanning; } PartialScan; UCHAR SsidLen; char Ssid[MAX_LEN_OF_SSID]; } ScanCtrl;
} RTMP_ADAPTER, *PRTMP_ADAPTER;

static int if_downs, channel_set;
static VOID ApCliIfDown(RTMP_ADAPTER *pAd) { (void)pAd; if_downs++; }
BOOLEAN ApCliSetIfState(PRTMP_ADAPTER pAd, UCHAR ifIndex, BOOLEAN state);
static VOID ApSiteSurvey(RTMP_ADAPTER *pAd, NDIS_802_11_SSID *ssid, int type, BOOLEAN sel)
{
	(void)type; (void)sel;
	pAd->ScanCtrl.SsidLen = ssid->SsidLength;
	memcpy(pAd->ScanCtrl.Ssid, ssid->Ssid, ssid->SsidLength);
}
static int by_rssi(const void *a, const void *b)
{
	return ((const BSS_ENTRY *)a)->Rssi - ((const BSS_ENTRY *)b)->Rssi;
}
static VOID BssTableSortByRssi(BSS_TABLE *tab, BOOLEAN inverse)
{
	(void)inverse;
	qsort(tab->BssEntry, tab->BssNr, sizeof(BSS_ENTRY), by_rssi);
}
static BOOLEAN ApcliCompareAuthEncryp(APCLI_STRUCT *e, int a, int b, int c, int d)
{
	(void)e; (void)a; (void)b; (void)c; (void)d;
	return TRUE;
}
static BOOLEAN apcli_ap_restart_needed(UCHAR channel, int extcha, UCHAR other, int width, int offset)
{
	(void)extcha; (void)width; (void)offset;
	return channel != other;
}
static INT Set_Channel_Proc(RTMP_ADAPTER *pAd, char *arg)
{
	pAd->CommonCfg.Channel = (UCHAR)atoi(arg);
	channel_set++;
	return TRUE;
}
static char *rstrtok(char *s, const char *d) { return strtok(s, d); }
static void AtoH(const char *src, UCHAR *dst, int len)
{
	unsigned v;
	(void)len;
	sscanf(src, "%2x", &v);
	*dst = (UCHAR)v;
}

static UCHAR probes[8];
static int probe_count, probe_fails;
static INT scan_active(RTMP_ADAPTER *pAd, UCHAR OpMode, UCHAR ScanType)
{
	(void)OpMode; (void)ScanType;
	probes[probe_count++] = pAd->ScanCtrl.SsidLen;
	return !probe_fails;
}

/* IMPLEMENTATION */

static RTMP_ADAPTER ad;
static COOKIE cookie;
#define UP (ad.ApCfg.ApCliTab[0])

/* the last driver command was for ra3: nothing of the auto connect may depend on it */
static void reset(const char *ssid)
{
	memset(&ad, 0, sizeof(ad));
	cookie.ioctl_if = 3;
	cookie.ioctl_if_type = INT_MBSSID;
	ad.OS_Cookie = &cookie;
	ad.CommonCfg.Channel = 1;
	UP.Enable = TRUE;
	UP.CfgSsidLen = (UCHAR)strlen(ssid);
	memcpy(UP.CfgSsid, ssid, strlen(ssid));
}

static void seen(const char *ssid, UCHAR id, UCHAR channel, int rssi)
{
	BSS_ENTRY *e = &ad.ScanTab.BssEntry[ad.ScanTab.BssNr++];

	memset(e, 0, sizeof(*e));
	e->SsidLen = (UCHAR)strlen(ssid);
	memcpy(e->Ssid, ssid, e->SsidLen);
	e->Bssid[5] = id;
	e->Channel = channel;
	e->Rssi = (signed char)rssi;
}

static void user_pin(const char *mac)
{
	char arg[32];
	COOKIE saved = cookie;

	strcpy(arg, mac);
	cookie.ioctl_if = 0;
	cookie.ioctl_if_type = INT_APCLI;
	assert(Set_ApCli_Bssid_Proc(&ad, arg));
	cookie = saved;
}

static void outage_with_cookie_on_another_interface(void)
{
	reset("Home");
	assert(ApCliAutoConnectStart(&ad, 0));
	assert(!UP.Enable && ad.ApCfg.ApCliAutoConnectRunning);
	/* the scan names the main router, which may be hidden */
	assert(ad.ScanCtrl.SsidLen == 4 && !memcmp(ad.ScanCtrl.Ssid, "Home", 4));
	/* a disconnection handled before the scan ends has no candidate to drop */
	ApCliSwitchCandidateAP(&ad);
	assert(!UP.Enable && ad.ApCfg.ApCliAutoConnectRunning && UP.MlmeAux.SsidBssTab.BssNr == 0);

	seen("Home", 0x11, 1, -70);
	seen("Home", 0x22, 6, -50);
	assert(ApCliAutoConnectExec(&ad));
	assert(UP.Enable && UP.CfgApCliBssid[5] == 0x22 && ad.CommonCfg.Channel == 6);

	/* the next candidate, on another channel, then none left */
	ApCliSwitchCandidateAP(&ad);
	assert(UP.Enable && UP.CfgApCliBssid[5] == 0x11 && ad.CommonCfg.Channel == 1);
	ApCliSwitchCandidateAP(&ad);
	assert(UP.Enable && !ad.ApCfg.ApCliAutoConnectRunning);

	/* nothing found: the uplink is turned on again */
	reset("Home");
	assert(ApCliAutoConnectStart(&ad, 0));
	assert(ApCliAutoConnectExec(&ad));
	assert(UP.Enable && !ad.ApCfg.ApCliAutoConnectRunning);

	/* the auto connect turned off while its scan runs */
	reset("Home");
	assert(ApCliAutoConnectStart(&ad, 0));
	cookie.ioctl_if = 0;
	cookie.ioctl_if_type = INT_APCLI;
	assert(Set_ApCli_AutoConnect_Proc(&ad, "0"));
	assert(UP.Enable && !ad.ApCfg.ApCliAutoConnectRunning);
	/* and with no scan running it does not turn a disabled uplink on */
	UP.Enable = FALSE;
	assert(Set_ApCli_AutoConnect_Proc(&ad, "0"));
	assert(!UP.Enable);
}

static void access_point_set_by_the_user(void)
{
	int round;

	reset("Home");
	user_pin("00:00:00:00:00:11");
	assert(UP.Enable && UP.WantedBssid[5] == 0x11 && UP.CfgApCliBssid[5] == 0x11);

	/* not in the scan: no other access point replaces it, and it is searched again */
	for (round = 0; round < 2; round++) {
		ad.ScanTab.BssNr = 0;
		seen("Home", 0x22, 6, -40);
		assert(ApCliAutoConnectStart(&ad, 0));
		assert(ApCliAutoConnectExec(&ad));
		assert(UP.Enable && !ad.ApCfg.ApCliAutoConnectRunning);
		assert(UP.CfgApCliBssid[5] == 0x11 && ad.CommonCfg.Channel == 1);
	}

	/* found, weaker than the other one, on a new channel */
	ad.ScanTab.BssNr = 0;
	seen("Home", 0x22, 6, -40);
	seen("Home", 0x11, 11, -80);
	assert(ApCliAutoConnectStart(&ad, 0));
	assert(ApCliAutoConnectExec(&ad));
	assert(UP.CfgApCliBssid[5] == 0x11 && ad.CommonCfg.Channel == 11);
	assert(UP.MlmeAux.SsidBssTab.BssNr == 1);
	ApCliSwitchCandidateAP(&ad);
	assert(UP.CfgApCliBssid[5] == 0x11 && UP.WantedBssid[5] == 0x11);

	/* removed: the strongest one again */
	user_pin("");
	assert(!memcmp(UP.WantedBssid, ZERO_MAC_ADDR, 6));
	assert(ApCliAutoConnectStart(&ad, 0));
	assert(ApCliAutoConnectExec(&ad));
	assert(UP.CfgApCliBssid[5] == 0x22);
}

/* a value of the right length that is not an address changes nothing: the uplink used to stay off */
static void access_point_not_an_address(void)
{
	static const char *bad[] = { "00:00:00:00:00:zz", "00-00-00-00-00-22", "00:00:00:00:0::22", "00:00:00:00:00 22" };
	unsigned i;

	reset("Home");
	user_pin("00:00:00:00:00:11");
	for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
		char arg[32];
		COOKIE saved = cookie;

		assert(strlen(bad[i]) == 17);
		strcpy(arg, bad[i]);
		cookie.ioctl_if = 0;
		cookie.ioctl_if_type = INT_APCLI;
		assert(!Set_ApCli_Bssid_Proc(&ad, arg));
		cookie = saved;
		assert(UP.Enable && UP.CfgApCliBssid[5] == 0x11 && UP.WantedBssid[5] == 0x11);
	}
}

static void whole_name(void)
{
	reset("Home");
	seen("Home-EXT", 0x33, 1, -30);
	seen("Hom", 0x44, 1, -35);
	seen("Home", 0x11, 1, -70);
	assert(ApCliAutoConnectStart(&ad, 0));
	assert(ApCliAutoConnectExec(&ad));
	assert(UP.MlmeAux.SsidBssTab.BssNr == 1 && UP.CfgApCliBssid[5] == 0x11);
}

static void full_candidate_table(void)
{
	int i;

	reset("Home");
	for (i = 0; i < MAX_LEN_OF_BSS_TABLE; i++)
		seen("Home", (UCHAR)i, 1, -90 + i);
	memset(UP.MlmeAux.after, 0xAA, sizeof(UP.MlmeAux.after));
	assert(ApCliAutoConnectStart(&ad, 0));
	assert(ApCliAutoConnectExec(&ad));
	assert(UP.MlmeAux.SsidBssTab.BssNr == MAX_LEN_OF_BSS_TABLE && UP.CfgApCliBssid[5] == 63);
	for (i = 0; i < (int)sizeof(UP.MlmeAux.after); i++)
		assert(UP.MlmeAux.after[i] == 0xAA);
}

static void scan_that_never_ends(void)
{
	int i, round;

	reset("Home");
	for (round = 0; round < 2; round++) {
		assert(ApCliAutoConnectStart(&ad, 0));
		for (i = 1; i < APCLI_SCAN_TIMEOUT_S; i++)
			apcli_auto_watchdog(&ad);
		assert(!UP.Enable && ad.ApCfg.ApCliAutoConnectRunning);
		apcli_auto_watchdog(&ad);
		assert(UP.Enable && !ad.ApCfg.ApCliAutoConnectRunning);
	}

	/* a scan that ended with candidates is left to the control state machine */
	seen("Home", 0x11, 1, -70);
	assert(ApCliAutoConnectStart(&ad, 0));
	assert(ApCliAutoConnectExec(&ad));
	UP.Enable = FALSE;
	for (i = 0; i < 3 * APCLI_SCAN_TIMEOUT_S; i++)
		apcli_auto_watchdog(&ad);
	assert(!UP.Enable && ad.ApCfg.ApCliAutoConnectRunning);
}

static void probes_of_the_scan(void)
{
	reset("Home");
	ad.ScanCtrl.SsidLen = 4;
	/* a scan asked by the page: one probe, as requested */
	probe_count = 0;
	assert(scan_probe(&ad, OPMODE_AP, SCAN_ACTIVE));
	assert(probe_count == 1 && probes[0] == 4);
	probe_fails = 1;
	assert(!scan_probe(&ad, OPMODE_AP, SCAN_ACTIVE));

	/* auto connect: named probe and broadcast probe, a failure does not end the scan */
	ad.ApCfg.ApCliAutoConnectRunning = TRUE;
	for (probe_fails = 0; probe_fails < 2; probe_fails++) {
		probe_count = 0;
		assert(scan_probe(&ad, OPMODE_AP, SCAN_ACTIVE));
		assert(probe_count == 2 && probes[0] == 4 && probes[1] == 0 && ad.ScanCtrl.SsidLen == 4);
	}
	probe_fails = 0;
	probe_count = 0;
	ad.ScanCtrl.SsidLen = 0;
	assert(scan_probe(&ad, OPMODE_AP, SCAN_ACTIVE));
	assert(probe_count == 1);
}

int main(void)
{
	outage_with_cookie_on_another_interface();
	access_point_set_by_the_user();
	access_point_not_an_address();
	whole_name();
	full_candidate_table();
	scan_that_never_ends();
	probes_of_the_scan();
	puts("apcli_auto_test OK");
	return 0;
}
