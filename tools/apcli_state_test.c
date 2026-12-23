/* Host test for the uplink state the Wi-Fi driver gives to the page and the health thread
 * (os/ecos/ap_ioctl.c): connected only with the port of the main router's entry open.
 * The functions are cut from the source by tools/test_wifi_ui.py and pasted at IMPLEMENTATION. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define APCLI_SUPPORT
typedef unsigned char UCHAR;
typedef char CHAR;
typedef unsigned long ULONG;
#define MAX_LEN_OF_MAC_TABLE 8
#define WPA_802_1X_PORT_SECURED 1
#define WPA_802_1X_PORT_NOT_SECURED 2
#define APCLI_CTRL_DISCONNECTED 0
#define APCLI_CTRL_CONNECTED 5
#define NdisZeroMemory(d, n) memset(d, 0, n)
#define NdisMoveMemory(d, s, n) memmove(d, s, n)
#define NdisAcquireSpinLock(l) ((void)(l))
#define NdisReleaseSpinLock(l) ((void)(l))

struct wifi_ui_uplink {
	unsigned char bssid[6];
	int rssi, channel;
	unsigned int rate_mbps, connected, tx_bytes, rx_bytes;
};
typedef struct { UCHAR Valid, MacTabWCID, SsidLen; int CtrlCurrState; } APCLI_STRUCT;
typedef struct {
	UCHAR Addr[6];
	struct { CHAR AvgRssi[2]; } RssiSample;
	int HTPhyMode;
	unsigned long StaConnectTime, TxBytes, RxBytes;
} MAC_TABLE_ENTRY;
typedef struct {
	struct { APCLI_STRUCT ApCliTab[1]; } ApCfg;
	struct { MAC_TABLE_ENTRY Content[MAX_LEN_OF_MAC_TABLE]; struct { UCHAR PortSecured; } tr_entry[MAX_LEN_OF_MAC_TABLE]; } MacTab;
	struct { UCHAR Channel; } CommonCfg;
	int MacTabLock;
} RTMP_ADAPTER;
typedef RTMP_ADAPTER *PNET_DEV;
#define RTMP_OS_NETDEV_GET_PRIV(dev) (dev)
static void getRate(int mode, ULONG *rate) { *rate = (ULONG)mode; }

/* IMPLEMENTATION */

static RTMP_ADAPTER ad;

static void expect(int connected, int pending)
{
	struct wifi_ui_uplink u;

	assert(rt28xx_apcli_connected(&ad) == connected);
	assert(rt28xx_apcli_auth_pending(&ad) == pending);
	assert(wifi_ui_get_uplink(&ad, &u) == connected);
}

int main(void)
{
	APCLI_STRUCT *ap = &ad.ApCfg.ApCliTab[0];

	expect(0, 0);
	/* associated, handshake not completed (wrong password) */
	ap->Valid = 1;
	ap->CtrlCurrState = APCLI_CTRL_CONNECTED;
	ap->SsidLen = 4;
	ap->MacTabWCID = 3;
	ad.MacTab.tr_entry[3].PortSecured = WPA_802_1X_PORT_NOT_SECURED;
	expect(0, 1);
	/* handshake completed, or open network */
	ad.MacTab.tr_entry[3].PortSecured = WPA_802_1X_PORT_SECURED;
	expect(1, 0);
	/* an entry number out of the table is not a connection */
	ap->MacTabWCID = MAX_LEN_OF_MAC_TABLE;
	expect(0, 1);
	/* link lost: the stale port state of the entry does not count */
	ap->MacTabWCID = 3;
	ap->Valid = 0;
	ap->CtrlCurrState = APCLI_CTRL_DISCONNECTED;
	assert(rt28xx_apcli_connected(&ad) == 0 && rt28xx_apcli_auth_pending(&ad) == 0);
	assert(rt28xx_apcli_connected(NULL) == -1 && rt28xx_apcli_auth_pending(NULL) == -1);

	puts("apcli_state_test OK");
	return 0;
}
