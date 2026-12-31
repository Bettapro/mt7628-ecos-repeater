/* Keys of the link to the main router: a key already in the hardware is not written again, and
 * it is written again whenever the hardware may have lost it. tools/test_wifi_ui.py puts the code
 * of the driver in place of the IMPLEMENTATION comment. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned char UCHAR, UINT8, BOOLEAN, *PUCHAR, *PUINT8;
typedef unsigned short USHORT;
typedef unsigned int UINT32, ULONG;
typedef int INT;
typedef void VOID;

#define TRUE			1
#define FALSE			0
#define IN
#define OUT
#define APCLI_SUPPORT
#define CONFIG_AP_SUPPORT
#define MT_MAC

#define MTWF_LOG(...)		do { } while (0)
#define NdisZeroMemory(d, n)	memset(d, 0, n)
#define NdisMoveMemory(d, s, n)	memcpy(d, s, n)
#define NdisEqualMemory(a, b, n)	(!memcmp(a, b, n))
#define RtmpusecDelay(n)	do { } while (0)
#define IF_DEV_CONFIG_OPMODE_ON_AP(pAd)

/* small table: the root link, two repeater clients, the group key */
#define MAX_NUMBER_OF_MAC	4
#define MAX_LEN_OF_MAC_TABLE	6
#define MAX_APCLI_NUM		1
#define MAX_MESH_NUM		0
#define APCLI_MCAST_WCID	9
#define MCAST_WCID		0
#define WCID_ALL		0xff
#define BSS0			0
#define OPMODE_AP		1
#define HIF_MT			2
#define ENTRY_APCLI		1
#define ENTRY_CLIENT		2
#define IS_ENTRY_APCLI(e)	((e)->EntryType == ENTRY_APCLI)
#define MAX_MBSSID_NUM(pAd)	4

#define LEN_PTK			64
#define LEN_TK			16
#define LEN_TKIP_MIC		8
#define LEN_WEP64		5
#define LEN_WEP128		13
#define LEN_WPA_TSC		6
#define OFFSET_OF_PTK_TK	32
#define OFFSET_OF_AP_TKIP_TX_MIC	48
#define OFFSET_OF_AP_TKIP_RX_MIC	56
#define OFFSET_OF_STA_TKIP_TX_MIC	56
#define OFFSET_OF_STA_TKIP_RX_MIC	48
#define PAIRWISEKEYTABLE	1
#define SHAREDKEYTABLE		0

enum { CIPHER_NONE, CIPHER_WEP64, CIPHER_WEP128, CIPHER_TKIP, CIPHER_AES, CIPHER_SMS4,
	CIPHER_WEP152, CIPHER_BIP };
enum { Ndis802_11GroupWEP40Enabled = 1, Ndis802_11GroupWEP104Enabled, Ndis802_11TKIPEnable,
	Ndis802_11AESEnable };

#define WTBL_OFF_WIUCR		0x10
#define WTBL1OR			0x14
#define PSM_W_FLAG		(1u << 31)
#define WLAN_IDX_MASK		0xff
#define WLAN_IDX(x)		(x)
#define IU_BUSY			(1 << 16)
#define RX_CNT_CLEAR		(1 << 14)
#define TX_CNT_CLEAR		(1 << 13)
#define ADM_CNT_CLEAR		(1 << 12)

typedef struct {
	UCHAR Key[16], RxMic[8], TxMic[8], TxTsc[6], RxTsc[6], CipherAlg, KeyLen;
} CIPHER_KEY, *PCIPHER_KEY;

union WTBL_1_DW0 { struct { UINT32 wm, addr_4, addr_5, rv, rkv, kid, rc_a2; } field; UINT32 word; };
union WTBL_1_DW1 { UINT32 word; };
union WTBL_1_DW2 { struct { UINT32 adm, cipher_suit; } field; UINT32 word; };
union WTBL_1_DW3 { struct { UINT32 wtbl2_fid, wtbl2_eid, wtbl4_fid, i_psm, du_i_psm; } field; UINT32 word; };
union WTBL_1_DW4 { struct { UINT32 wtbl3_fid, wtbl3_eid, wtbl4_eid; } field; UINT32 word; };

/* every word is as large as its bit fields here */
struct wtbl_entry {
	struct {
		union { union WTBL_1_DW0 all; UINT32 word; } wtbl_1_d0;
		union { union WTBL_1_DW1 all; UINT32 word; } wtbl_1_d1;
		union { union WTBL_1_DW2 all; UINT32 word; } wtbl_1_d2;
		union { union WTBL_1_DW3 all; UINT32 word; } wtbl_1_d3;
		union { union WTBL_1_DW4 all; UINT32 word; } wtbl_1_d4;
	} wtbl_1;
	struct { struct { UINT32 word; } wtbl_2_d15; } wtbl_2;
	UINT32 wtbl_addr[4];
	UCHAR wtbl_fid[4], wtbl_eid[4];
};

typedef struct {
	UCHAR EntryType, wcid, func_tb_idx, WepStatus, Addr[6], PTK[LEN_PTK];
	CIPHER_KEY PairwiseKey;
} MAC_TABLE_ENTRY, *PMAC_TABLE_ENTRY;

typedef struct {
	CIPHER_KEY SharedKey[4];
} APCLI_STRUCT, *PAPCLI_STRUCT;

typedef struct _RTMP_ADAPTER {
	UCHAR OpMode;
	struct { UCHAR hif_type; } chipCap;
	struct { UINT32 wtbl_base_addr[4], wtbl_entry_size[4]; } mac_ctrl;
	struct { MAC_TABLE_ENTRY Content[MAX_LEN_OF_MAC_TABLE]; } MacTab;
	struct { UCHAR BssidNum; APCLI_STRUCT ApCliTab[MAX_APCLI_NUM]; } ApCfg;
	CIPHER_KEY SharedKey[4][4];
} RTMP_ADAPTER, *PRTMP_ADAPTER;

static UCHAR BROADCAST_ADDR[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };

#define MAC_IO_READ32(pAd, reg, v)	(*(v) = 0)
#define MAC_IO_WRITE32(pAd, reg, v)	((void)(v))

/* the three words of WTBL1 and the key area of WTBL3, one after the other for each WCID */
static UINT32 wtbl1[256][8], wtbl3[256][8];
static int writes;
static int reset_during_write, lookup_fails;
/* another thread installs a key while the registers are being cleared */
static void (*install_during_write)(void);

static void hw_write(UINT32 addr, UINT32 value);
static UINT32 hw_read(UINT32 addr);
#define HW_IO_WRITE32(pAd, addr, v)	hw_write(addr, v)
#define HW_IO_READ32(pAd, addr, v)	(*(v) = hw_read(addr))

static BOOLEAN mt_wtbl_get_entry234(RTMP_ADAPTER *pAd, UCHAR wcid, struct wtbl_entry *e)
{
	(void)pAd;
	e->wtbl_addr[0] = 0x10000 + wcid * 32;
	e->wtbl_addr[2] = 0x30000 + wcid * 32;
	return !lookup_fails;
}

#define AsicAddPairwiseKeyEntry(pAd, wcid, key)		do { } while (0)
#define AsicAddSharedKeyEntry(pAd, bss, idx, key)	do { } while (0)
#define RTMPSetWcidSecurityInfo(pAd, b, k, c, w, t)	do { } while (0)

VOID lvwr_upkey_forget(UCHAR wcid);

static void hw_write(UINT32 addr, UINT32 value)
{
	UINT32 wcid = (addr & 0xffff) / 32, word = ((addr & 0xffff) % 32) / 4;

	assert(wcid < 256);
	if ((addr >> 16) == 1)
		wtbl1[wcid][word] = value;
	else if ((addr >> 16) == 3)
		wtbl3[wcid][word] = value;
	writes++;
	if (reset_during_write)
	{
		reset_during_write = 0;
		lvwr_upkey_forget(WCID_ALL);
	}
	if (install_during_write)
	{
		void (*install)(void) = install_during_write;

		install_during_write = NULL;
		install();
	}
}

static UINT32 hw_read(UINT32 addr)
{
	UINT32 wcid = (addr & 0xffff) / 32, word = ((addr & 0xffff) % 32) / 4;

	return (addr >> 16) == 1 ? wtbl1[wcid][word] : 0;
}

#define IS_PCI_INF(pAd)		0
#define IS_RBUS_INF(pAd)	0

/* IMPLEMENTATION */

static RTMP_ADAPTER ad;

static MAC_TABLE_ENTRY *entry(UCHAR wcid, UCHAR type, UCHAR cipher)
{
	MAC_TABLE_ENTRY *e = &ad.MacTab.Content[wcid];

	e->wcid = wcid;
	e->EntryType = type;
	e->WepStatus = cipher;
	e->Addr[5] = wcid;
	return e;
}

static void fill(UCHAR *p, int n, int seed)
{
	int i;

	for (i = 0; i < n; i++)
		p[i] = seed + i;
}

/* message 3 from the main router: the number of registers written */
static int msg3(MAC_TABLE_ENTRY *e)
{
	writes = 0;
	APCliInstallPairwiseKey(&ad, e);
	return writes;
}

/* group message 1 */
static int group(UCHAR cipher, UCHAR idx, UCHAR *gtk)
{
	writes = 0;
	WPAInstallSharedKey(&ad, cipher, BSS0, idx, APCLI_MCAST_WCID, FALSE, gtk,
		cipher == Ndis802_11TKIPEnable ? 32 : 16);
	return writes;
}

static void install_root(void)
{
	APCliInstallPairwiseKey(&ad, &ad.MacTab.Content[1]);
}

int main(void)
{
	MAC_TABLE_ENTRY *root, *rept, *client;
	UCHAR gtk[32], gtk2[32];

	ad.OpMode = OPMODE_AP;
	ad.chipCap.hif_type = HIF_MT;
	ad.mac_ctrl.wtbl_base_addr[2] = 0x30000;
	ad.mac_ctrl.wtbl_entry_size[2] = 32;
	root = entry(1, ENTRY_APCLI, Ndis802_11AESEnable);
	rept = entry(2, ENTRY_APCLI, Ndis802_11AESEnable);
	client = entry(3, ENTRY_CLIENT, Ndis802_11AESEnable);
	fill(root->PTK, LEN_PTK, 1);
	fill(rept->PTK, LEN_PTK, 101);
	fill(client->PTK, LEN_PTK, 201);
	fill(gtk, 32, 40);
	fill(gtk2, 32, 80);

	/* first install */
	assert(msg3(root) > 0);
	assert(!memcmp(wtbl3[1], root->PTK + OFFSET_OF_PTK_TK, LEN_TK));
	/* message 3 again: nothing is written, the key stays */
	assert(msg3(root) == 0);
	assert(msg3(root) == 0);
	assert(!memcmp(wtbl3[1], root->PTK + OFFSET_OF_PTK_TK, LEN_TK));
	/* a new SNonce gives another key */
	root->PTK[OFFSET_OF_PTK_TK] ^= 1;
	assert(msg3(root) > 0);
	assert(!memcmp(wtbl3[1], root->PTK + OFFSET_OF_PTK_TK, LEN_TK));
	root->PTK[OFFSET_OF_PTK_TK + LEN_TK - 1] ^= 1;
	assert(msg3(root) > 0);
	assert(msg3(root) == 0);

	/* a repeater client has its own key */
	assert(msg3(rept) > 0);
	assert(msg3(root) == 0 && msg3(rept) == 0);

	/* group key: same, other index, other key, other cipher */
	assert(group(Ndis802_11AESEnable, 1, gtk) > 0);
	assert(group(Ndis802_11AESEnable, 1, gtk) == 0);
	assert(group(Ndis802_11AESEnable, 2, gtk) > 0);
	assert(group(Ndis802_11AESEnable, 2, gtk) == 0);
	assert(group(Ndis802_11AESEnable, 1, gtk) > 0);
	assert(group(Ndis802_11AESEnable, 1, gtk2) > 0);
	assert(!memcmp(wtbl3[APCLI_MCAST_WCID], gtk2, LEN_TK));
	assert(group(Ndis802_11TKIPEnable, 1, gtk2) > 0);
	assert(group(Ndis802_11TKIPEnable, 1, gtk2) == 0);
	/* the MIC keys of TKIP count too */
	gtk2[31] ^= 1;
	assert(group(Ndis802_11TKIPEnable, 1, gtk2) > 0);

	/* disconnection: the WTBL entry is cleared, the same key is written on the new association */
	assert(msg3(root) == 0);
	MtAsicDelWcidTab(&ad, root->wcid);
	assert(wtbl3[1][0] == 0);
	assert(msg3(root) > 0);
	assert(!memcmp(wtbl3[1], root->PTK + OFFSET_OF_PTK_TK, LEN_TK));
	assert(msg3(rept) == 0);
	MtAsicDelWcidTab(&ad, APCLI_MCAST_WCID);
	assert(group(Ndis802_11TKIPEnable, 1, gtk2) > 0);
	/* all the entries cleared (the repeater's networks restarted) */
	MtAsicDelWcidTab(&ad, WCID_ALL);
	assert(msg3(root) > 0 && msg3(rept) > 0);
	assert(group(Ndis802_11TKIPEnable, 1, gtk2) > 0);

	/* a key installed while its entry is being cleared is wiped with it: not remembered */
	install_during_write = install_root;
	MtAsicDelWcidTab(&ad, root->wcid);
	assert(wtbl3[1][0] == 0);
	assert(msg3(root) > 0);
	assert(msg3(root) == 0);

	/* radio off, as for the chip and radio resets */
	MlmeRadioOff(&ad);
	assert(msg3(root) > 0 && msg3(rept) > 0);
	assert(group(Ndis802_11TKIPEnable, 1, gtk2) > 0);
	assert(msg3(root) == 0);

	/* a reset while the key is being written: not remembered */
	lvwr_upkey_forget(WCID_ALL);
	reset_during_write = 1;
	assert(msg3(root) > 0);
	assert(msg3(root) > 0);
	assert(msg3(root) == 0);

	/* a write that could not be done: not remembered */
	root->PTK[OFFSET_OF_PTK_TK] ^= 1;
	lookup_fails = 1;
	assert(msg3(root) == 0);
	lookup_fails = 0;
	assert(msg3(root) > 0);

	/* the clients of the repeater's networks are written as ever */
	writes = 0;
	WPAInstallPairwiseKey(&ad, 0, client, TRUE);
	assert(writes > 0);
	writes = 0;
	WPAInstallPairwiseKey(&ad, 0, client, TRUE);
	assert(writes > 0);

	/* the WCID of a repeater client taken by one of them */
	msg3(rept);
	assert(msg3(rept) == 0);
	rept->EntryType = ENTRY_CLIENT;
	writes = 0;
	WPAInstallPairwiseKey(&ad, 0, rept, TRUE);
	assert(writes > 0);

	puts("PASS: keys of the link to the main router written once, and again after every loss");
	return 0;
}
