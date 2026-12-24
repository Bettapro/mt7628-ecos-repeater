/* Frames received from a Wi-Fi client: back on the air, to the device and its bridge,
 * or both (ap_rx_foward_handle() of ap/ap_data.c, cut from the driver). */
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef int INT, BOOLEAN;
typedef unsigned char UCHAR;
typedef void *PNDIS_PACKET;
#define TRUE 1
#define FALSE 0
#define MAX_MBSSID_NUM(a) 8
#define HW_BEACON_MAX_NUM 8
#define MTWF_LOG(a, b, c, d)
enum { SST_ASSOC = 1, NUM_OF_TX_RING = 5, WCID_ALL = 0xff, MAX_TX_PROCESS = 8 };

struct wifi_dev { int func_idx, wdev_type, wdev_idx, tr_tb_idx, VLAN_VID; void *if_dev; };
typedef struct { UCHAR addr[6]; int Sst, wcid; struct wifi_dev *wdev; } MAC_TABLE_ENTRY;
typedef struct { int StaCount; unsigned long IsolateInterStaTraffic; } BSS_STRUCT;
typedef struct {
	struct { int Size; MAC_TABLE_ENTRY e[3]; } MacTab;
	struct { BSS_STRUCT MBSSID[8]; int IsolateInterStaTrafficBTNBSSID; } ApCfg;
} RTMP_ADAPTER;

#define GET_OS_PKT_DATAPTR(p) ((UCHAR *)(p))
#define RTMP_SET_PACKET_WDEV(p, i) (air_wdev = (i))
#define RTMP_SET_PACKET_WCID(p, i) (air_wcid = (i))
#define RTMP_SET_PACKET_MOREDATA(p, i)
#define DuplicatePacket(dev, p) (p)
#define APSendPacket(ad, p) (sent++)
#define RTMPDeQueuePacket(ad, a, b, c, d)

static int sent, air_wdev, air_wcid;

static MAC_TABLE_ENTRY *MacTableLookup(RTMP_ADAPTER *ad, UCHAR *addr)
{
	int i;

	for (i = 0; i < 3; i++)
		if (!memcmp(ad->MacTab.e[i].addr, addr, 6)) return &ad->MacTab.e[i];
	return NULL;
}

/* IMPLEMENTATION */

int main(void)
{
	static RTMP_ADAPTER ad;
	static struct wifi_dev ra0 = { 0, 0, 0, 100 }, ra1 = { 1, 0, 1, 101 };
	UCHAR bcast[64] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff }, mdns[64] = { 1, 0, 0x5e, 0, 0, 0xfb };
	UCHAR peer[64] = { 2, 0, 0, 0, 0, 2 }, other[64] = { 2, 0, 0, 0, 0, 3 }, gateway[64] = { 0, 0xe0, 0x20, 0, 0, 1 };

	ad.MacTab.Size = 3;
	ad.MacTab.e[0] = (MAC_TABLE_ENTRY){ { 2, 0, 0, 0, 0, 1 }, SST_ASSOC, 1, &ra1 };
	ad.MacTab.e[1] = (MAC_TABLE_ENTRY){ { 2, 0, 0, 0, 0, 2 }, SST_ASSOC, 2, &ra1 };
	ad.MacTab.e[2] = (MAC_TABLE_ENTRY){ { 2, 0, 0, 0, 0, 3 }, SST_ASSOC, 3, &ra0 };
	ad.ApCfg.MBSSID[0].StaCount = 2;
	ad.ApCfg.MBSSID[1].StaCount = 2;

	/* not isolated: broadcast and multicast to the device and to the others */
	assert(ap_rx_foward_handle(&ad, &ra1, bcast) == TRUE && sent == 1 && air_wdev == 1 && air_wcid == 101);
	assert(ap_rx_foward_handle(&ad, &ra1, mdns) == TRUE && sent == 2);
	assert(ap_rx_foward_handle(&ad, &ra1, peer) == FALSE && sent == 3 && air_wcid == 2);

	/* isolated: always to the device, never back on the air */
	ad.ApCfg.MBSSID[1].IsolateInterStaTraffic = 1;
	assert(ap_rx_foward_handle(&ad, &ra1, bcast) == TRUE && sent == 3);
	assert(ap_rx_foward_handle(&ad, &ra1, mdns) == TRUE && sent == 3);
	assert(ap_rx_foward_handle(&ad, &ra1, peer) == FALSE && sent == 3);
	assert(ap_rx_foward_handle(&ad, &ra1, gateway) == TRUE && ap_rx_foward_handle(&ad, &ra1, other) == TRUE && sent == 3);
	/* the setting is per network */
	assert(ap_rx_foward_handle(&ad, &ra0, bcast) == TRUE && sent == 4 && air_wdev == 0);
	/* one client in the network: nobody to forward to */
	ad.ApCfg.MBSSID[0].StaCount = 1;
	assert(ap_rx_foward_handle(&ad, &ra0, bcast) == TRUE && sent == 4);

	puts("PASS: broadcast and multicast of isolated clients stay off the air");
	return 0;
}
