/* Lengths and counts received over the air, checked before they are used: WPS element of a
 * beacon (common/cmm_sanity.c), EAPOL-Key frames (common/cmm_wpa.c), WPA and RSN elements
 * (ap/ap_wpa.c, ap/ap_assoc.c, ap/ap_apcli.c), EAPOL before the handshake and fragments
 * (tx_rx/wdev_rx.c), suite lists of a beacon (common/mlme.c), frames shorter than their headers
 * or than the TKIP MIC, frames refused by rx_pkt_allowed, frames not decrypted by the hardware (CM bit, tx_rx/wdev_rx.c). The code under test is cut from the driver and built with the address
 * sanitizer; every limit is tried at the limit, one above it and with a normal frame. */
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned char UCHAR, UINT8, BOOLEAN, *PUCHAR, *PUINT8;
typedef char RTMP_STRING, CHAR;
typedef unsigned short USHORT, UINT16;
typedef unsigned int UINT, UINT32;
typedef unsigned long ULONG;
typedef int INT, NDIS_STATUS;
typedef void VOID, *PVOID, *PNDIS_PACKET;
#define IN
#define OUT
#define TRUE 1
#define FALSE 0
#define GNU_PACKED __attribute__((packed))
#define CONFIG_AP_SUPPORT
#define APCLI_SUPPORT
#define MT_MAC

#define ASSERT assert
#define MTWF_LOG(a, b, c, d)
#define DBGPRINT_RAW(a, b, c)
#define hex_dump(a, b, c)
#define dump_rxblk(a, b)
#define printk(...)
#define cpu2le16(x) (x)
#define le2cpu16(x) (x)
#define NdisMoveMemory memmove
#define NdisZeroMemory(p, n) memset(p, 0, n)
#define NdisEqualMemory(a, b, n) (!memcmp(a, b, n))
#define RTMPEqualMemory(a, b, n) (!memcmp(a, b, n))
#define MAC_ADDR_EQUAL(a, b) (!memcmp(a, b, 6))
#define RTMPCompareMemory(a, b, n) ({ int _r = memcmp(a, b, n); _r > 0 ? 1 : _r < 0 ? 2 : 0; })
#define os_free_mem(ad, p) free(p)
#define os_alloc_mem(ad, p, n) (*(p) = malloc(n))
#define RTMPSendWirelessEvent(a, b, c, d, e)
#define GetEapolMsgType(t) ""
#define GetAuthMode(t) ""
#define GetEncryptType(t) ""

#define MAC_ADDR_LEN 6
#define LENGTH_802_11 24
#define LENGTH_802_1_H 8
#define LENGTH_EAPOL_H 4
#define MAX_VIE_LEN 1024
#define MAX_LEN_OF_MAC_TABLE 4
#define MAX_APCLI_NUM 1
#define APCLI_MCAST_WCID 3
#define BSS0 0
#define WDEV_NUM_MAX 4
#define HW_BEACON_MAX_NUM 2
#define MIN_NET_DEVICE_FOR_APCLI 32
#define AES_KEY_WRAP_IV_LENGTH 8
#define AES_KEY_WRAP_BLOCK_SIZE 8
#define AES_BLOCK_SIZES 16
#define AES_KEY128_LENGTH 16
#define AES_KEY192_LENGTH 24
#define AES_KEY256_LENGTH 32
#define MD5_DIGEST_SIZE 16
#define SHA1_DIGEST_SIZE 20
#define MAX_FRAME_SIZE 2346
#define RX_BUFFER_NORMSIZE 3840
#define PEER_MSG1_RETRY_EXEC_INTV 0
#define PAIRWISEKEYTABLE 0
#define IE_WPA2 48
enum { HIF_RTMP, HIF_RLT, HIF_MT };
enum { NDIS_STATUS_SUCCESS = 0, SST_ASSOC = 1, NDIS_STATUS_FAILURE = 1, GROUP_MSG1_RETRY_TIMER_CTR = 1, PEER_MSG1_RETRY_TIMER_CTR = 1, WPA_802_1X_PORT_NOT_SECURED = 2, WPA_802_1X_PORT_SECURED = 1 };
enum { MLME_SUCCESS, MLME_UNSPECIFY_FAIL, MLME_INVALID_GROUP_CIPHER = 41, MLME_INVALID_PAIRWISE_CIPHER, MLME_INVALID_AKMP };
enum { CIPHER_NONE, CIPHER_WEP64, CIPHER_TKIP, CIPHER_AES };
enum { WDEV_TYPE_AP = 1 };

/* HEADERS */

/* RX_REASONS */
unsigned long lvwr_rx_drop_why[LVWR_RXDROP_REASONS];
#define MAX_LEN_OF_TR_TABLE MAX_LEN_OF_MAC_TABLE
#define LENGTH_802_3 14
#define COPY_MAC_ADDR(a, b) memcpy(a, b, 6)

static UCHAR WPA_OUI[] = { 0x00, 0x50, 0xf2, 0x01 }, RSN_OUI[] = { 0x00, 0x0f, 0xac }, OUI_WPA2[] = { 0x00, 0x0f, 0xac };
static UCHAR SES_OUI[] = { 0x00, 0x90, 0x4c };
static UCHAR SNAP_802_1H[] = { 0xaa, 0xaa, 0x03, 0, 0, 0 }, EAPOL[] = { 0x88, 0x8e };

typedef struct GNU_PACKED { UCHAR Eid, Len, Octet[1]; } EID_STRUCT, *PEID_STRUCT;
typedef struct { int PairCipher, PairCipherAux, GroupCipher; USHORT RsnCapability; BOOLEAN bMixMode; } CIPHER_SUITE;
struct wifi_dev { void *if_dev; int VLAN_VID, VLAN_Priority; int wdev_type, func_idx, wdev_idx, AuthMode, WepStatus, GroupKeyWepStatus, WpaMixPairCipher; UCHAR DefaultKeyId, bssid[6]; int (*rx_pkt_allowed)(); };
typedef struct { struct wifi_dev wdev; UCHAR GMK[32], GNonce[32], GTK[32], PMK[32], RSN_IE[2][255]; UCHAR RSNIE_Len[2]; ULONG RxDropCount, RxErrorCount; } BSS_STRUCT;
typedef struct {
	struct wifi_dev wdev;
	int PairCipher, GroupCipher;
	BOOLEAN bMixAuthMode, bMixCipher;
	struct { USHORT VarIELen; UCHAR VarIEs[MAX_VIE_LEN]; } MlmeAux;
	int Valid, MacTabWCID;
} APCLI_STRUCT, *PAPCLI_STRUCT;
typedef struct {
	BOOLEAN client, apcli;
	int AuthMode, WepStatus, Sst, WpaState, GTKState, PrivacyFilter, ReTryCounter, wcid, Aid, func_tb_idx;
	int StaConnectTime, BARecWcidArray[NUM_OF_TID];
	UCHAR Addr[6], PTK[80], R_Counter[8], SNonce[32], ANonce[32];
	int RetryTimer, PMKID_CacheIdx;
	CIPHER_KEY PairwiseKey;
	UCHAR RSN_IE[255], RSNIE_Len, after[4];
	struct wifi_dev *wdev;
} MAC_TABLE_ENTRY, *PMAC_TABLE_ENTRY;
typedef struct { int PortSecured, cacheSn[NUM_OF_TID + 1]; } STA_TR_ENTRY;
typedef struct { PNDIS_PACKET pFragPacket; ULONG RxSize; USHORT Sequence, LastFrag; ULONG Flags; } FRAGMENT_FRAME;
typedef struct {
	struct { MAC_TABLE_ENTRY Content[MAX_LEN_OF_MAC_TABLE]; STA_TR_ENTRY tr_entry[MAX_LEN_OF_MAC_TABLE]; } MacTab;
	struct { int BssidNum; BSS_STRUCT MBSSID[2]; APCLI_STRUCT ApCliTab[1]; } ApCfg;
	struct { int hif_type, RXWISize; } chipCap;
	struct wifi_dev *wdev_list[WDEV_NUM_MAX];
	FRAGMENT_FRAME FragFrame;
	int OpMode;
	struct { int OneSecRxARalinkCnt; } RalinkCounters;
} RTMP_ADAPTER, *PRTMP_ADAPTER;
typedef struct { ULONG MsgLen; USHORT Priv; UCHAR Msg[1700]; } MLME_QUEUE_ELEM;
typedef struct { int x; } RXWI_STRUC;
typedef struct { struct { int icv_err, cm, null_frm, ndata, clm, tkip_mic_err; } rxd_2; } RXD_BASE_STRUCT;
typedef struct { int BA, L2PAD, U2M; } RXINFO_STRUC;
typedef struct { struct { ULONG LowPart; } u; } COUNTER;
typedef struct { COUNTER RxAMSDUCount, MPDUInReceivedAMPDUCount; } COUNTER_RALINK;
typedef struct {
	BOOLEAN Privacy, bSES;
	int BssType, WepStatus, AuthMode, AuthModeAux;
	CIPHER_SUITE WPA, WPA2;
	USHORT VarIELen;
	PUCHAR VarIEs;
} BSS_ENTRY;
enum { fRX_EAP = 1, fRX_AMPDU = 2, fRX_AMSDU = 4, fRX_PAD = 8, fRX_ARALINK = 16, fRX_CM = 32 };
#define RX_BLK_SET_FLAG(b, f) ((b)->Flags |= (f))
#define RX_BLK_TEST_FLAG(b, f) ((b)->Flags & (f))
#define BSS_ADHOC 0
typedef struct {
	RXWI_STRUC *pRxWI;
	HEADER_802_11 *pHeader;
	UCHAR *pData;
	USHORT DataSize, MPDUtotalByteCnt;
	RXINFO_STRUC *pRxInfo;
	UCHAR bss_idx;
	UCHAR *rmac_info;
	int Flags, TID, UserPriority;
	PNDIS_PACKET pRxPacket;
	int wcid, OpMode;
	struct { CHAR raw_rssi[3]; } rx_signal;
} RX_BLK;
static RTMP_ADAPTER ad;
#define IS_ENTRY_CLIENT(e) ((e)->client)
#define IS_ENTRY_APCLI(e) ((e)->apcli)
#define IS_ENTRY_AP(e) 0

/* RX_CM_COUNTER */

/* what the code under test calls */
static int calls[8], report_counter_measure, handshakes, removed_keys, to_mlme_n, to_lan_n;
static UCHAR group_key[64], group_key_len;
enum { CALL_MSG1, CALL_MSG2, CALL_MSG3, CALL_MSG4, CALL_GROUP1, CALL_GROUP2 };
#define PeerPairMsg1Action(a, e, m) (calls[CALL_MSG1]++)
#define PeerPairMsg2Action(a, e, m) (calls[CALL_MSG2]++)
#define PeerPairMsg3Action(a, e, m) (calls[CALL_MSG3]++)
#define PeerPairMsg4Action(a, e, m) (calls[CALL_MSG4]++)
#define PeerGroupMsg1Action(a, e, m) (calls[CALL_GROUP1]++)
#define PeerGroupMsg2Action(a, e, m, l) (calls[CALL_GROUP2]++)
#define RTMP_HANDLE_COUNTER_MEASURE(a, e) (report_counter_measure++)
#define WPAStart4WayHS(a, e, t) (handshakes++)
#define WPAStart2WayGroupHS(a, e) (handshakes++)
#define AsicRemovePairwiseKeyEntry(a, w) (removed_keys++)
#define CmdProcAddRemoveKey(...) (removed_keys++)
#define GenRandom(a, b, c)
#define WpaDeriveGTK(a, b, c, d, e)
#define GET_GroupKey_WCID(a, w, i) ((w) = 0)
#define APCliInstallSharedKey(...) 1
#define RTMPMakeRSNIE(...)
#define RT_HMAC_MD5(k, kl, d, dl, mic, n) memset(mic, 0, n)
#define RT_HMAC_SHA1(k, kl, d, dl, mic, n) memset(mic, 0, n)
#define AES_CMAC(d, dl, k, kl, mic, n) memset(mic, 0, 16)
#define TKIP_GTK_KEY_UNWRAP(key, iv, in, len, out) memcpy(out, in, len)
#define RT_AES_Decrypt(in, il, k, kl, out, ol) memcpy(out, in, 16)
int wpa_fail_report(const unsigned char *mac, int bss) { return 0; }

static void WPAInstallSharedKey(RTMP_ADAPTER *a, int cipher, int bss, int idx, int wcid, int ae, UCHAR *key, int len)
{
	assert(len <= 32);
	memcpy(group_key, key, len);
	group_key_len = len;
}

static MAC_TABLE_ENTRY *MacTableLookup(RTMP_ADAPTER *a, UCHAR *addr) { return &a->MacTab.Content[1]; }

#define GET_OS_PKT_DATAPTR(p) ((UCHAR *)(p))
#define RELEASE_NDIS_PACKET(a, p, s) free(p)
#define RTMP_AllocateFragPacketBuffer(a, n) calloc(1, n)
#define REPORT_MGMT_FRAME_TO_MLME(a, w, buf, len, ...) (to_mlme_n++)
static void Indicate_Legacy_Packet(RTMP_ADAPTER *a, RX_BLK *b, UCHAR w) { to_lan_n++; free(b->pRxPacket); }
static void Indicate_AMSDU_Packet(RTMP_ADAPTER *a, RX_BLK *b, UCHAR w) { to_lan_n++; free(b->pRxPacket); }
/* ---- Ralink aggregation: stubs around the real function, which is renamed ---- */
static UCHAR *agg_end;
static int agg_first, agg_second;
#define TPID 0x8100
#define RTMP_802_11_REMOVE_LLC_AND_CONVERT_TO_802_3(b, h) \
	do { (void)(h); if (!memcmp((b)->pData, SNAP_802_1H, 6)) { (b)->pData += 8; (b)->DataSize -= 8; } } while (0)
#define RT_80211_TO_8023_PACKET(a, v, p, b, h, w, t) \
	do { assert((b)->pData + (b)->DataSize <= agg_end); agg_first = (b)->DataSize; } while (0)
#define Announce_or_Forward_802_3_Packet(a, p, w, o) free(p)
static PNDIS_PACKET duplicate_pkt_vlan(void *dev, int vid, int pri, UCHAR *hdr, int hlen, UCHAR *data, int len, int tpid)
{
	assert(hdr + hlen == data && len >= 0 && data + len <= agg_end);
	agg_second = len;
	return malloc(1);
}
#define Indicate_ARalink_Packet real_ARalink_Packet
/* RX_ARALINK */
#undef Indicate_ARalink_Packet
#define Indicate_ARalink_Packet(a, e, b, w) Indicate_Legacy_Packet(a, b, w)
/* an EAPOL frame is never held for reordering: an A-MSDU is split and sent on (common/ba_action.c) */
static int ampdu_n;
static void Indicate_AMPDU_Packet(RTMP_ADAPTER *a, RX_BLK *b, UCHAR w) { ampdu_n++; to_lan_n++; free(b->pRxPacket); }
#define RTMPCheckWPAframe(a, e, d, l, w, eth) (!memcmp(d, SNAP_802_1H, 6) && !memcmp((d) + 6, EAPOL, 2))
static int deauth_n;
#define MlmeDeAuthAction(a, e, r, x) (deauth_n++)
/* RX_DUPLICATE */
static int mic_size;
static BOOLEAN rtmp_chk_tkip_mic(RTMP_ADAPTER *a, MAC_TABLE_ENTRY *e, RX_BLK *b) { mic_size = b->DataSize; free(b->pRxPacket); return FALSE; }

/* ---- message 2, message 3 retry and message 4 of the authenticator: the real functions ---- */
#define LEN_PTK 64
#define ADD_ONE_To_64BIT_VAR(c) do { int _i = 8; while (_i-- && !++(c)[_i]) ; } while (0)
#define IF_DEV_CONFIG_OPMODE_ON_AP(a) if (1)
#define DBGPRINT(level, msg)
#define TX_EAPOL_BUFFER 1500
#define PEER_MSG3_RETRY_TIMER_CTR 5
#define VALID_WCID(w) ((w) < MAX_LEN_OF_MAC_TABLE)
static int installed_keys, sent_msg3;
static UCHAR installed_key;
/* the PTK of the test carries the SNonce it comes from; the MIC of a good frame is all zero */
#define WpaDerivePTK(a, pmk, an, aa, sn, sa, out, len) memset(out, (sn)[0], len)
#define AsicGetTxTsc(a, i, tsc) memset(tsc, 0, 6)
#define ConstructEapolMsg(e, c, type, k, n, tsc, gtk, ie, len, frame) ((void)(k), (void)(n))
#define MAKE_802_3_HEADER(h, d, s, t) ((void)(h))
#define RTMPToWirelessSta(a, e, h, hl, d, l, clear) (sent_msg3++)
#define RTMPCancelTimer(t, c) (*(c) = TRUE)
#define RTMPSetTimer(t, i) ((void)0)
#define WPAInstallPairwiseKey(a, bss, e, ae) (installed_keys++, installed_key = (e)->PTK[0])
void MtAsicApCliHwDump(RTMP_ADAPTER *pAd, UCHAR wcid, const char *why) { }

/* IMPLEMENTATION */

/* ---- WPS element rebuilt after the elements of a beacon ---- */
static int wps_append(int vie_len, int wps_len, UCHAR **out)
{
	UCHAR *pVIE = calloc(1, MAX_VIE_LEN), *pPeerWscIe = malloc(512), *Ptr;
	USHORT len = vie_len, *LengthVIE = &len;
	int PeerWscIeLen = wps_len, bWscCheck = TRUE;

	memset(pPeerWscIe, 0x5a, 512);
	/* WPS_APPEND */
	free(pPeerWscIe);
	*out = pVIE;
	return len;
}

static void test_wps(void)
{
	UCHAR *vie;

	assert(wps_append(100, 60, &vie) == 166);	/* normal */
	assert(vie[100] == 0xdd && vie[101] == 64 && !memcmp(vie + 102, "\x00\x50\xf2\x04\x5a", 5) && vie[165] == 0x5a);
	free(vie);
	assert(wps_append(100, 251, &vie) == 357 && vie[101] == 255);	/* longest element */
	free(vie);
	assert(wps_append(100, 252, &vie) == 100);
	free(vie);
	assert(wps_append(MAX_VIE_LEN - 206, 200, &vie) == MAX_VIE_LEN);	/* buffer exactly full */
	free(vie);
	assert(wps_append(MAX_VIE_LEN - 205, 200, &vie) == MAX_VIE_LEN - 205);
	free(vie);
	assert(wps_append(970, 502, &vie) == 970);	/* the worst frame that a receiver accepts */
	free(vie);
}

/* ---- EAPOL-Key frames ---- */
static MLME_QUEUE_ELEM elem;
static MAC_TABLE_ENTRY *const sta = &ad.MacTab.Content[1];

/* frame with the given key information; data_len bytes of Key Data really present */
static EAPOL_PACKET *key_frame(KEY_INFO info, int data_len)
{
	EAPOL_PACKET *p = (EAPOL_PACKET *)&elem.Msg[32];

	memset(&elem, 0, sizeof(elem));
	p->ProVer = 1;
	p->ProType = 3;
	SET_UINT16_TO_ARRARY(p->Body_Len, (95 + data_len));
	p->KeyDesc.Type = WPA2_KEY_DESC;
	p->KeyDesc.KeyInfo = info;
	SET_UINT16_TO_ARRARY(p->KeyDesc.KeyDataLen, data_len);
	elem.MsgLen = 32 + 4 + 95 + data_len;
	return p;
}

static int handled(void)
{
	int i, n = 0;

	memset(calls, 0, sizeof(calls));
	report_counter_measure = handshakes = removed_keys = 0;
	WpaEAPOLKeyAction(&ad, &elem);
	for (i = 0; i < 8; i++)
		n += calls[i];
	return n;
}

static void station(int auth, int client)
{
	memset(&ad, 0, sizeof(ad));
	ad.chipCap.hif_type = HIF_MT;
	ad.ApCfg.BssidNum = 1;
	sta->client = client;
	sta->apcli = !client;
	sta->AuthMode = auth;
	sta->WepStatus = Ndis802_11AESEnable;
	sta->Sst = SST_ASSOC;
	sta->WpaState = AS_PTKINITDONE;
	sta->wcid = 1;
	sta->wdev = &ad.ApCfg.MBSSID[0].wdev;
	ad.ApCfg.ApCliTab[0].GroupCipher = Ndis802_11AESEnable;
}

static void test_key_frames(void)
{
	const KEY_INFO msg2 = { .KeyMic = 1, .KeyDescVer = KEY_DESC_AES, .KeyType = PAIRWISEKEY };
	const KEY_INFO msg4 = { .KeyMic = 1, .Secure = 1, .KeyDescVer = KEY_DESC_AES, .KeyType = PAIRWISEKEY };
	KEY_INFO info;
	EAPOL_PACKET *p;

	station(Ndis802_11AuthModeWPA2PSK, 1);
	key_frame(msg2, 22);
	assert(handled() == 1 && calls[CALL_MSG2] == 1);
	key_frame(msg4, 0);	/* the shortest frame */
	assert(handled() == 1 && calls[CALL_MSG4] == 1);
	/* bytes after the EAPOL body (padding) are allowed */
	key_frame(msg2, 22);
	elem.MsgLen += 10;
	assert(handled() == 1);
	/* a frame shorter than its body */
	key_frame(msg2, 22);
	elem.MsgLen--;
	assert(handled() == 0);
	/* Key Data one byte longer than the body, and the largest value of the field */
	p = key_frame(msg2, 22);
	SET_UINT16_TO_ARRARY(p->KeyDesc.KeyDataLen, 23);
	assert(handled() == 0);
	SET_UINT16_TO_ARRARY(p->KeyDesc.KeyDataLen, 65535);
	assert(handled() == 0);
	/* a body without room for the key descriptor */
	p = key_frame(msg4, 0);
	SET_UINT16_TO_ARRARY(p->Body_Len, 94);
	assert(handled() == 0);
	/* a frame shorter than the headers does not wrap around */
	key_frame(msg2, 22);
	elem.MsgLen = 31;
	assert(handled() == 0);

	/* Request bit: rekey request (pairwise, group) and MIC failure report, from a client and as the uplink */
	for (int client = 0; client < 2; client++)
		for (int kind = 0; kind < 4; kind++) {
			station(Ndis802_11AuthModeWPA2PSK, client);
			info = msg4;
			info.Request = 1;
			info.Error = kind >> 1;
			info.KeyType = kind & 1;
			sta->PrivacyFilter = Ndis802_11PrivFilterAcceptAll;
			key_frame(info, 0);
			assert(handled() == 0 && !report_counter_measure && !handshakes && !removed_keys);
			assert(sta->WpaState == AS_PTKINITDONE && sta->PrivacyFilter == Ndis802_11PrivFilterAcceptAll);
		}
}

/* the received message is checked and parsed as a whole: 1 accepted, 0 refused */
static int message(int type, int ver, int data_len, const UCHAR *data, int n)
{
	KEY_INFO info = { .KeyMic = 1, .KeyDescVer = ver };
	EAPOL_PACKET *p = key_frame(info, data_len);

	assert(n <= data_len);
	memcpy(p->KeyDesc.KeyData, data, n);
	group_key_len = 0;
	if (type == EAPOL_PAIR_MSG_2)
		lvwr_wpa_hs_msg1(&lvwr_hs[sta->wcid], 0);	/* message 1 sent with this counter */
	return PeerWpaMessageSanity(&ad, p, elem.MsgLen - 32, type, sta);
}

static void test_key_data(void)
{
	/* 8 bytes taken by the unwrap, then the group key with index 1 */
	static const UCHAR kde[] = "\0\0\0\0\0\0\0\0" "\xdd\x16\x00\x0f\xac\x01\x01\x00" "0123456789abcdef";
	static const UCHAR kde32[] = "\0\0\0\0\0\0\0\0" "\xdd\x26\x00\x0f\xac\x01\x01\x00" "0123456789abcdef0123456789abcdef";

	/* message 2: clear, any passphrase holder can send it */
	station(Ndis802_11AuthModeWPA2PSK, 1);
	assert(message(EAPOL_PAIR_MSG_2, KEY_DESC_AES, 22, kde, 0));
	assert(message(EAPOL_PAIR_MSG_2, KEY_DESC_AES, 255, kde, 0));
	assert(!message(EAPOL_PAIR_MSG_2, KEY_DESC_AES, 256, kde, 0));
	assert(!message(EAPOL_PAIR_MSG_2, KEY_DESC_AES, 1400, kde, 0));

	/* message 3 and group message from the main router, AES unwrap */
	station(Ndis802_11AuthModeWPA2PSK, 0);
	for (int type = EAPOL_PAIR_MSG_3; type <= EAPOL_GROUP_MSG_1; type += 2) {
		assert(message(type, KEY_DESC_AES, 32, kde, 32));
		assert(group_key_len == 16 && !memcmp(group_key, "0123456789abcdef", 16));
		assert(message(type, KEY_DESC_AES, 48, kde32, 48) && group_key_len == 32);
		assert(message(type, KEY_DESC_AES, 256, kde, 32) && group_key_len == 16);
		assert(message(type, KEY_DESC_AES, 263, kde, 32) && group_key_len == 16);
		assert(!message(type, KEY_DESC_AES, 264, kde, 32));
		assert(!message(type, KEY_DESC_AES, 1400, kde, 32));
		/* no group key in the data: not answered */
		assert(!message(type, KEY_DESC_AES, 16, kde, 8));
		assert(!message(type, KEY_DESC_AES, 15, kde, 8));
		assert(!message(type, KEY_DESC_AES, 7, kde, 7));
		/* RC4 */
		assert(message(type, KEY_DESC_TKIP, 24, kde + 8, 24) && group_key_len == 16);
		assert(message(type, KEY_DESC_TKIP, 255, kde + 8, 24) && group_key_len == 16);
		assert(!message(type, KEY_DESC_TKIP, 256, kde + 8, 24));
	}

	/* WPA: message 3 in clear, group key without a KDE */
	station(Ndis802_11AuthModeWPAPSK, 0);
	assert(message(EAPOL_PAIR_MSG_3, KEY_DESC_TKIP, 24, kde, 0));
	assert(message(EAPOL_PAIR_MSG_3, KEY_DESC_TKIP, 255, kde, 0));
	assert(!message(EAPOL_PAIR_MSG_3, KEY_DESC_TKIP, 256, kde, 0));
	assert(message(EAPOL_GROUP_MSG_1, KEY_DESC_AES, 24, kde, 24) && group_key_len == 16);
	assert(message(EAPOL_GROUP_MSG_1, KEY_DESC_TKIP, 32, kde, 32) && group_key_len == 32);
	assert(!message(EAPOL_GROUP_MSG_1, KEY_DESC_TKIP, 33, kde, 32));
	assert(!message(EAPOL_GROUP_MSG_1, KEY_DESC_TKIP, 255, kde, 32));
}

/* group key KDE with the given length byte, alone in a buffer of the exact size */
static int parse_kde(int kde_len, int total)
{
	UCHAR *d = calloc(1, total ? total : 1);
	int ok;

	if (total > 1) {
		d[0] = 0xdd;
		d[1] = kde_len;
	}
	if (total >= 6)
		memcpy(d + 2, "\x00\x0f\xac\x01", 4);
	group_key_len = 0xff;
	ok = RTMPParseEapolKeyData(&ad, d, total, 0, EAPOL_GROUP_MSG_1, TRUE, sta);
	free(d);
	return ok ? group_key_len : -1;
}

static void test_group_key(void)
{
	station(Ndis802_11AuthModeWPA2PSK, 0);
	assert(parse_kde(22, 24) == 16);
	assert(parse_kde(38, 40) == 32);
	assert(parse_kde(39, 41) == -1);
	assert(parse_kde(253, 255) == -1);
	assert(parse_kde(11, 13) == -1);	/* 5 bytes: too short for the cipher */
	assert(parse_kde(10, 12) == -1);
	assert(parse_kde(5, 7) == -1);	/* the length minus 6 used to wrap around to 255 */
	assert(parse_kde(4, 6) == -1);
	/* no complete element: nothing is read past the data, and there is no key */
	assert(parse_kde(0, 1) == -1);
	assert(parse_kde(0, 2) == -1);
	assert(parse_kde(1, 2) == -1);
}

/* ---- WPA and RSN elements ---- */

/* element with ucount/acount written in the counts and u/a suites really present */
static int suite_ie(UCHAR *ie, int eid, int ucount, int u, int acount, int a, int tail)
{
	UCHAR *p = ie + 2;
	const UCHAR *oui = (const UCHAR *)(eid == IE_RSN ? "\x00\x0f\xac" : "\x00\x50\xf2");
	int i;

	ie[0] = eid;
	if (eid == IE_WPA) { memcpy(p, "\x00\x50\xf2\x01", 4); p += 4; }
	*p++ = 1; *p++ = 0;
	memcpy(p, oui, 3); p[3] = 4; p += 4;
	*p++ = ucount; *p++ = ucount >> 8;
	for (i = 0; i < u; i++) { memcpy(p, oui, 3); p[3] = i == u - 1 ? 4 : 9; p += 4; }
	*p++ = acount; *p++ = acount >> 8;
	for (i = 0; i < a; i++) { memcpy(p, oui, 3); p[3] = i == a - 1 ? 2 : 9; p += 4; }
	memset(p, 0, tail); p += tail;
	return ie[1] = p - ie - 2;
}

/* the element is copied to a block of its exact size: a read past it is reported */
static int ap_validate(int eid, int ucount, int u, int acount, int a, int tail)
{
	UCHAR ie[600], *copy;
	int len = suite_ie(ie, eid, ucount, u, acount, a, tail) + 2, st;

	copy = malloc(len);
	memcpy(copy, ie, len);
	st = APValidateRSNIE(&ad, sta, copy, len);
	free(copy);
	return st;
}

static int apcli_validate(int auth, int eid, int ucount, int u, int acount, int a, int before)
{
	UCHAR ie[900], *copy;
	int len = 0, ok;

	/* unknown elements before it, to reach the 256 bytes of a one-byte length */
	while (before > 0) {
		int n = before > 100 ? 50 : before;
		ie[len] = 11; ie[len + 1] = n - 2; memset(ie + len + 2, 0, n - 2);
		len += n; before -= n;
	}
	len += suite_ie(ie + len, eid, ucount, u, acount, a, 2) + 2;
	copy = malloc(len);
	memcpy(copy, ie, len);
	ad.ApCfg.ApCliTab[0].wdev.AuthMode = auth;
	ad.ApCfg.ApCliTab[0].wdev.WepStatus = Ndis802_11AESEnable;
	ok = ApCliValidateRSNIE(&ad, (PEID_STRUCT)copy, len, 0);
	free(copy);
	return ok;
}

typedef struct { UCHAR RSN_IE[255], RSNIE_Len, bWmmCapable; } ASSOC_IES;
static int assoc_rsn(ASSOC_IES *ie_lists, PEID_STRUCT eid_ptr)
{
	do {
		/* ASSOC_RSN */
	} while (0);
	return TRUE;
}

static void link_up(int ifIndex)
{
	APCLI_STRUCT *pApCliEntry = &ad.ApCfg.ApCliTab[ifIndex];
	MAC_TABLE_ENTRY *pMacEntry = sta;
	/* LINKUP_RSN */
}

/* uplink element of len bytes after `before` bytes of other elements */
static int link_up_rsn(int eid, int len, int before)
{
	APCLI_STRUCT *c = &ad.ApCfg.ApCliTab[0];
	UCHAR *p = c->MlmeAux.VarIEs;

	memset(p, 0, MAX_VIE_LEN);
	c->MlmeAux.VarIELen = before + 2 + len;
	for (; before > 0; before -= 32, p += 32) { p[0] = 11; p[1] = 30; }
	suite_ie(p, eid, 1, 1, 1, 1, 2);
	p[1] = len;
	sta->RSNIE_Len = 0;
	memset(sta->after, 0x77, 4);
	link_up(0);
	assert(!memcmp(sta->after, "\x77\x77\x77\x77", 4));
	return sta->RSNIE_Len;
}

static void test_rsn(void)
{
	for (int wpa1 = 0; wpa1 < 2; wpa1++) {
		int eid = wpa1 ? IE_WPA : IE_RSN, auth = wpa1 ? Ndis802_11AuthModeWPAPSK : Ndis802_11AuthModeWPA2PSK;
		BSS_STRUCT *b = &ad.ApCfg.MBSSID[0];
		UCHAR own[300];
		ASSOC_IES out;
		UCHAR *big;

		station(auth, 1);
		b->wdev.AuthMode = auth;
		b->wdev.WepStatus = Ndis802_11AESEnable;
		suite_ie(own, eid, 1, 1, 1, 1, 0);
		memcpy(b->RSN_IE[0], own + 2, 40);

		/* one suite, several, with the capabilities, with none after the lists */
		assert(ap_validate(eid, 1, 1, 1, 1, 2) == MLME_SUCCESS);
		assert(ap_validate(eid, 1, 1, 1, 1, 0) == MLME_SUCCESS);
		assert(ap_validate(eid, 3, 3, 4, 4, 2) == MLME_SUCCESS);
		/* counts of one suite more than those present, and the largest */
		assert(ap_validate(eid, 1, 1, 2, 1, 0) != MLME_SUCCESS);
		assert(ap_validate(eid, 3, 2, 1, 1, 0) != MLME_SUCCESS);
		assert(ap_validate(eid, 65535, 1, 1, 1, 2) != MLME_SUCCESS);
		assert(ap_validate(eid, 1, 1, 65535, 1, 2) != MLME_SUCCESS);
		assert(ap_validate(eid, 0, 0, 65535, 2, 2) != MLME_SUCCESS);

		assert(apcli_validate(auth, eid, 1, 1, 1, 1, 0));
		assert(apcli_validate(auth, eid, 2, 2, 2, 2, 0));
		assert(!apcli_validate(auth, eid, 1, 1, 3, 1, 0));
		assert(!apcli_validate(auth, eid, 4, 1, 1, 1, 0));
		assert(!apcli_validate(auth, eid, 65535, 1, 1, 1, 0));
		assert(!apcli_validate(auth, eid, 1, 1, 65535, 1, 0));
		/* malformed or not, a protected network is refused by an open uplink */
		assert(!apcli_validate(Ndis802_11AuthModeOpen, eid, 1, 1, 1, 1, 0));
		assert(!apcli_validate(Ndis802_11AuthModeOpen, eid, 65535, 1, 1, 1, 0));
		/* elements for 255, 256 and 257 bytes in all */
		for (int total = 255; total <= 257; total++) {
			int own_len = suite_ie(own, eid, 1, 1, 1, 1, 2) + 2;
			assert(apcli_validate(auth, eid, 1, 1, 1, 1, total - own_len));
		}

		/* association: the element and its 2 bytes of header fit in 255 */
		big = calloc(1, 257);
		suite_ie(big, eid, 1, 1, 1, 1, 0);
		memset(&out, 0, sizeof(out));
		assert(assoc_rsn(&out, (PEID_STRUCT)big) && out.RSNIE_Len == big[1] + 2 && !memcmp(out.RSN_IE, big, out.RSNIE_Len));
		big[1] = 253;
		assert(assoc_rsn(&out, (PEID_STRUCT)big) && out.RSNIE_Len == 255);
		big[1] = 254;
		assert(!assoc_rsn(&out, (PEID_STRUCT)big) && out.RSNIE_Len == 0);
		big[1] = 255;
		big[256] = 0x99;
		out.bWmmCapable = 1;
		assert(!assoc_rsn(&out, (PEID_STRUCT)big) && out.bWmmCapable == 1);
		free(big);

		station(auth, 0);
		assert(link_up_rsn(eid, 24, 0) == 26);
		assert(link_up_rsn(eid, 253, 0) == 255);
		assert(link_up_rsn(eid, 254, 0) == 0);
		assert(link_up_rsn(eid, 255, 0) == 0);
		assert(link_up_rsn(eid, 30, 224) == 32);	/* 256 bytes of elements */
		assert(link_up_rsn(eid, 30, 256) == 32);
	}
}

/* ---- suite lists of a beacon ---- */
static BSS_ENTRY bss;

/* the element alone, in a block of its exact size */
static void parse_beacon_ie(int eid, int ucount, int acount)
{
	UCHAR ie[600];
	int len = suite_ie(ie, eid, ucount, 1, acount, 1, 2) + 2;

	memset(&bss, 0, sizeof(bss));
	bss.Privacy = 1;
	bss.BssType = 1;
	bss.VarIELen = len;
	bss.VarIEs = malloc(len);
	memcpy(bss.VarIEs, ie, len);
	BssCipherParse(&bss);
	free(bss.VarIEs);
}

static void test_beacon(void)
{
	for (int wpa1 = 0; wpa1 < 2; wpa1++) {
		int eid = wpa1 ? IE_WPA : IE_RSN, auth = wpa1 ? Ndis802_11AuthModeWPAPSK : Ndis802_11AuthModeWPA2PSK;
		CIPHER_SUITE *s = wpa1 ? &bss.WPA : &bss.WPA2;

		parse_beacon_ie(eid, 1, 1);
		assert(bss.AuthMode == auth && s->PairCipher == Ndis802_11AESEnable && s->GroupCipher == Ndis802_11AESEnable);
		parse_beacon_ie(eid, 65535, 1);
		assert(bss.AuthMode == Ndis802_11AuthModeOpen && s->PairCipher == Ndis802_11WEPDisabled && s->GroupCipher == Ndis802_11WEPDisabled);
		parse_beacon_ie(eid, 1, 65535);
		assert(bss.AuthMode == Ndis802_11AuthModeOpen && s->PairCipher == Ndis802_11WEPDisabled);
	}
}

/* the elements in a block of their exact size: the sanitizer stops any read past them */
static void parse_elements(const UCHAR *ies, int len)
{
	memset(&bss, 0, sizeof(bss));
	bss.Privacy = 1;
	bss.BssType = 1;
	bss.VarIELen = len;
	bss.VarIEs = malloc(len);
	memcpy(bss.VarIEs, ies, len);
	BssCipherParse(&bss);
	free(bss.VarIEs);
	bss.VarIEs = NULL;
}

static void test_beacon_truncated(void)
{
	for (int wpa1 = 0; wpa1 < 2; wpa1++) {
		int eid = wpa1 ? IE_WPA : IE_RSN;
		UCHAR ie[600], two[1200];
		int len = suite_ie(ie, eid, 1, 1, 1, 1, 2) + 2;
		BSS_ENTRY empty, valid;

		parse_elements(ie, 0);
		empty = bss;
		parse_elements(ie, len);
		valid = bss;

		/* cut short, with the length byte still claiming the whole element */
		for (int k = 1; k < len; k++) {
			parse_elements(ie, k);
			assert(!memcmp(&bss, &empty, offsetof(BSS_ENTRY, VarIELen)));
			assert(bss.AuthMode == Ndis802_11AuthModeOpen);
		}
		/* a whole element that ends early, at every length */
		for (int n = 0; n <= len - 2; n++) {
			memcpy(two, ie, len);
			two[1] = n;
			parse_elements(two, n + 2);
		}
		/* a valid element followed by a truncated one, of either kind */
		for (int other = 0; other < 2; other++) {
			UCHAR bad[600];
			int blen = suite_ie(bad, other ? IE_WPA : IE_RSN, 1, 1, 1, 1, 2) + 2;

			for (int k = 1; k < blen; k++) {
				memcpy(two, ie, len);
				memcpy(two + len, bad, k);
				parse_elements(two, len + k);
				assert(bss.AuthMode == valid.AuthMode && bss.WepStatus == valid.WepStatus);
				assert(!memcmp(&bss.WPA, &valid.WPA, sizeof(valid.WPA)) && !memcmp(&bss.WPA2, &valid.WPA2, sizeof(valid.WPA2)));
			}
		}
		/* no AKM suite at the very end of the element */
		len = suite_ie(ie, eid, 1, 1, 0, 0, 0) + 2;
		parse_elements(ie, len);
		assert(bss.AuthMode == Ndis802_11AuthModeOpen && (wpa1 ? bss.WPA : bss.WPA2).PairCipher == Ndis802_11AESEnable);
		/* no RSN capability field */
		len = suite_ie(ie, eid, 1, 1, 1, 1, 0) + 2;
		parse_elements(ie, len);
		assert(bss.AuthMode == valid.AuthMode && (wpa1 ? bss.WPA : bss.WPA2).RsnCapability == 0);
	}
}

/* ---- frames refused by rx_pkt_allowed ---- */
static BOOLEAN APChkCls2Cls3Err(RTMP_ADAPTER *a, int wcid, HEADER_802_11 *h) { return FALSE; }
static int allow_len, passed_n, no_sender;

static int allow_stub()
{
	return allow_len;
}

static void dispatch(int hdr_len, int subtype, int to_ap)
{
	UCHAR *pRxPacket = calloc(1, 64);
	HEADER_802_11 header = { 0 }, *pHeader = &header;
	FRAME_CONTROL *pFmeCtrl = &pHeader->FC;
	RXINFO_STRUC info = { 0, 0, 1 }, *pRxInfo = &info;
	RX_BLK b = { .pHeader = pHeader, .pRxPacket = pRxPacket, .pRxInfo = pRxInfo, .wcid = 1 }, *pRxBlk = &b;
	RTMP_ADAPTER *pAd = &ad;
	MAC_TABLE_ENTRY *pEntry = no_sender ? NULL : sta;
	BOOLEAN drop_err = TRUE;
	UCHAR drop_why = LVWR_RXDROP_OTHER;

	pFmeCtrl->SubType = subtype;
	pFmeCtrl->ToDs = to_ap;
	pFmeCtrl->FrDs = !to_ap;
	allow_len = hdr_len;
	hdr_len = LENGTH_802_11;
	/* RX_ALLOW */
	assert(hdr_len == allow_len && hdr_len != 0);
	passed_n++;
	free(pRxPacket);
	return;

/* RX_DROP */

static void test_refused(void)
{
	BSS_STRUCT *mbss = &ad.ApCfg.MBSSID[0];

	station(Ndis802_11AuthModeWPA2PSK, 1);
	sta->wdev = &mbss->wdev;
	sta->wdev->rx_pkt_allowed = allow_stub;
	ad.ApCfg.BssidNum = 1;
	mbss->RxDropCount = mbss->RxErrorCount = 0;

	/* accepted: goes on, not released by the dispatch, nothing counted */
	passed_n = 0;
	dispatch(24, 0, 1);
	dispatch(30, 8, 1);
	assert(passed_n == 2 && mbss->RxDropCount == 0);
	/* refused: released once (twice or never is caught by the sanitizer) */
	passed_n = 0;
	dispatch(0, 0, 1);
	dispatch(0, 8, 1);
	assert(passed_n == 0 && mbss->RxDropCount == 2 && mbss->RxErrorCount == 2);
	/* refused frames without data, or from the uplink, are not a loss of the BSS */
	dispatch(0, 4, 1);
	dispatch(0, 12, 1);
	dispatch(0, 0, 0);
	assert(passed_n == 0 && mbss->RxDropCount == 2);
}

/* ---- "ra0 rx dropped" by reason ---- */
static void test_drop_reasons(void)
{
	BSS_STRUCT *mbss = &ad.ApCfg.MBSSID[0];

	station(Ndis802_11AuthModeWPA2PSK, 1);
	sta->wdev = &mbss->wdev;
	sta->wdev->rx_pkt_allowed = allow_stub;
	ad.ApCfg.BssidNum = 1;
	mbss->RxDropCount = 0;
	memset(lvwr_rx_drop_why, 0, sizeof(lvwr_rx_drop_why));

	dispatch(0, 8, 1);
	assert(mbss->RxDropCount == 1 && lvwr_rx_drop_why[LVWR_RXDROP_REFUSED] == 1);
	dispatch(0, 12, 1);	/* no data: counted nowhere */
	assert(mbss->RxDropCount == 1 && lvwr_rx_drop_why[LVWR_RXDROP_REFUSED] == 1);
	no_sender = 1;
	dispatch(0, 8, 1);
	no_sender = 0;
	assert(mbss->RxDropCount == 2 && lvwr_rx_drop_why[LVWR_RXDROP_UNKNOWN] == 1);
	assert(lvwr_rx_drop_why[LVWR_RXDROP_DUP] == 0 && lvwr_rx_drop_why[LVWR_RXDROP_SHORT] == 0);
}

/* what skip_headers() receives besides the lengths, and how it dropped the frame */
static int in_subtype = -1, in_tid, in_hw_tid, in_sn, in_retry, out_why, out_err;

/* ---- frames with the CM bit: marked here, judged by rx_data_frm_announce ---- */
static RX_BLK *cm_block;
#define cm_flag (cm_block->Flags & fRX_CM)

static int check_cm(int icv, int cm, int null_frm, int ndata, int clm)
{
	RXD_BASE_STRUCT rxd = { .rxd_2 = { icv, cm, null_frm, ndata, clm, 0 } }, *rxd_base = &rxd;
	static RX_BLK b;
	RX_BLK *pRxBlk = &b;

	cm_block = &b;
	b.Flags = 0;
	/* RX_CM */
	return -1;	/* goes on with the other checks */
}

static void test_cm_flag(void)
{
	lvwr_rx_cm_seen = 0;
	assert(check_cm(0, 0, 0, 0, 0) == -1 && !cm_flag && lvwr_rx_cm_seen == 0);
	assert(check_cm(0, 1, 0, 0, 0) == NDIS_STATUS_SUCCESS && cm_flag && lvwr_rx_cm_seen == 1);
	assert(check_cm(0, 1, 0, 0, 1) == NDIS_STATUS_SUCCESS && cm_flag && lvwr_rx_cm_seen == 2);
	assert(check_cm(1, 1, 0, 0, 0) == NDIS_STATUS_FAILURE);
	assert(check_cm(0, 1, 1, 0, 0) == -1);
	assert(check_cm(0, 1, 0, 1, 0) == -1);
	assert(check_cm(0, 0, 0, 0, 1) == NDIS_STATUS_FAILURE);
	assert(lvwr_rx_cm_seen == 2);
}

/* ---- EAPOL before the handshake ---- */
static void eapol(int filter, int to_ap)
{
	UCHAR *pkt = calloc(1, 200);
	RX_BLK b = { .pHeader = (HEADER_802_11 *)pkt, .pData = pkt + 24, .DataSize = 107, .pRxPacket = pkt, .wcid = 1 };

	sta->PrivacyFilter = filter;
	memcpy(pkt + 24, SNAP_802_1H, 6);
	memcpy(pkt + 30, EAPOL, 2);
	pkt[33] = 3;
	memcpy(b.pHeader->Addr3, to_ap ? "\x02\0\0\0\0\x01" : "\x02\0\0\0\0\x99", 6);
	to_mlme_n = to_lan_n = 0;
	rx_eapol_frm_handle(&ad, sta, &b, 0);
}

static void test_eapol_forward(void)
{
	station(Ndis802_11AuthModeWPA2PSK, 1);
	ad.wdev_list[0] = &ad.ApCfg.MBSSID[0].wdev;
	ad.wdev_list[0]->wdev_type = WDEV_TYPE_AP;
	memcpy(ad.wdev_list[0]->bssid, "\x02\0\0\0\0\x01", 6);
	eapol(Ndis802_11PrivFilter8021xWEP, 1);
	assert(to_mlme_n == 1 && to_lan_n == 0);
	eapol(Ndis802_11PrivFilterAcceptAll, 1);
	assert(to_mlme_n == 1 && to_lan_n == 0);
	/* for another address: to the LAN only once the client is authenticated */
	eapol(Ndis802_11PrivFilter8021xWEP, 0);
	assert(to_mlme_n == 1 && to_lan_n == 0);
	eapol(Ndis802_11PrivFilterAcceptAll, 0);
	assert(to_mlme_n == 1 && to_lan_n == 1);
}

/* ---- frames shorter than their headers ---- */
/* returns the data size left after the headers, -1 when the frame is dropped */
static int skip_headers(int mpdu, int hdr_len, int qos, int order)
{
	UCHAR *pkt = calloc(1, 200), *pData = pkt;
	RXINFO_STRUC info = { 0, 0 }, *pRxInfo = &info;
	HEADER_802_11 *pHeader = (HEADER_802_11 *)pkt;
	FRAME_CONTROL *pFmeCtrl = &pHeader->FC;
	RX_BLK b = { .pHeader = pHeader, .DataSize = mpdu, .MPDUtotalByteCnt = mpdu, .pRxPacket = pkt, .pRxInfo = pRxInfo, .wcid = 1 }, *pRxBlk = &b;
	COUNTER_RALINK counter = { 0 }, *pCounter = &counter;
	RTMP_ADAPTER *pAd = &ad;
	UCHAR UserPriority = 0;
	BOOLEAN drop_err = TRUE;
	UCHAR drop_why = LVWR_RXDROP_OTHER;
	int size;

	pFmeCtrl->SubType = in_subtype >= 0 ? in_subtype : qos ? 8 : 0;
	pFmeCtrl->Order = order;
	pFmeCtrl->Retry = in_retry;
	pHeader->Sequence = in_sn;
	pRxBlk->TID = in_hw_tid;
	if (qos)
		pkt[hdr_len] = in_tid;
#define DOT11_N_SUPPORT
	/* HEADER_SKIP */
#undef DOT11_N_SUPPORT
	assert(pRxBlk->pData - pkt == hdr_len + (qos ? 2 : 0) + (order ? 4 : 0));
	size = pRxBlk->DataSize;
	free(pkt);
	return size;
drop:
	out_why = drop_why;
	out_err = drop_err;
	free(pkt);
	return -1;
}

/* a QoS frame of 130 bytes: the data size left, -1 when dropped */
static int qos_frame(int subtype, int tid, int sn, int retry)
{
	int size;

	in_subtype = subtype;
	in_tid = in_hw_tid = tid;
	in_sn = sn;
	in_retry = retry;
	out_why = out_err = -1;
	size = skip_headers(130, 24, 1, 0);
	in_subtype = -1;
	in_tid = in_hw_tid = in_sn = in_retry = 0;
	return size;
}

/* ---- TIDs 8-15 in a data frame ---- */
static void test_data_tid(void)
{
	int tid;

	station(Ndis802_11AuthModeWPA2PSK, 1);
	memset(ad.MacTab.tr_entry, 0, sizeof(ad.MacTab.tr_entry));
	assert(qos_frame(8, 7, 1, 0) == 104);
	for (tid = 8; tid <= 15; tid += 7) {
		assert(qos_frame(8, tid, 1, 0) == -1 && out_err && out_why == LVWR_RXDROP_REFUSED);
		/* the same, retried: never looked up */
		assert(qos_frame(8, tid, 1, 1) == -1 && out_why == LVWR_RXDROP_REFUSED);
	}
}

/* ---- duplicates and frames without data ---- */
static void test_duplicates(void)
{
	station(Ndis802_11AuthModeWPA2PSK, 1);
	memset(ad.MacTab.tr_entry, 0, sizeof(ad.MacTab.tr_entry));
	assert(qos_frame(8, 0, 5, 0) == 104);
	assert(qos_frame(8, 0, 5, 1) == -1 && out_err && out_why == LVWR_RXDROP_DUP);
	/* an empty frame, repeated: not a loss, and the last data sequence number stays */
	assert(qos_frame(12, 0, 9, 0) == -1 && !out_err);
	assert(qos_frame(12, 0, 9, 1) == -1 && !out_err);
	assert(ad.MacTab.tr_entry[1].cacheSn[0] == 5);
	assert(qos_frame(8, 0, 5, 1) == -1 && out_why == LVWR_RXDROP_DUP);
	assert(qos_frame(8, 0, 6, 1) == 104);
	assert(skip_headers(25, 24, 1, 0) == -1 && out_why == LVWR_RXDROP_SHORT);
}

/* ---- Ralink aggregation: length of the second frame ---- */
static int aggregate(int second, int size, int llc)
{
	UCHAR *buf = calloc(1, size > 2 ? size : 2), *pkt = malloc(1);
	struct wifi_dev dev = { 0 };
	RX_BLK b = { .pData = buf, .DataSize = size, .pRxPacket = pkt }, *pRxBlk = &b;

	buf[0] = second & 0xff;
	buf[1] = second >> 8;
	if (llc)
		memcpy(buf + 2, SNAP_802_1H, 6);
	agg_end = buf + size;
	agg_first = agg_second = -1;
	ad.wdev_list[0] = &dev;
	real_ARalink_Packet(&ad, sta, pRxBlk, 0);
	ad.wdev_list[0] = NULL;
	free(buf);
	return agg_second;
}

static void test_aggregation(void)
{
	station(Ndis802_11AuthModeWPA2PSK, 1);
	assert(aggregate(0, 200, 0) == -1);
	assert(aggregate(13, 200, 0) == -1);
	assert(aggregate(14, 200, 0) == 0 && agg_first == 184);
	assert(aggregate(100, 200, 1) == 86 && agg_first == 90);
	assert(aggregate(1536, 1538, 0) == 1522 && agg_first == 0);
	assert(aggregate(1537, 1600, 0) == -1);
	/* more than what is left after the length, then after the LLC header */
	assert(aggregate(199, 200, 0) == -1);
	assert(aggregate(191, 200, 1) == -1);
	assert(aggregate(190, 200, 1) == 176 && agg_first == 0);
	assert(aggregate(14, 15, 0) == -1);
	assert(aggregate(14, 1, 0) == -1);
}

/* ---- TID of the Block Ack messages ---- */
static int bar_torn_down;
#define BARecSessionTearDown(a, w, t, p) (bar_torn_down = (t))

static int block_ack_request(int tid, int compressed)
{
	struct { struct { int Compressed, TID; } BARControl; } frame = { { compressed, tid } }, *bar = &frame;
	RX_BLK b = { .wcid = 1 }, *pRxBlk = &b;
	RTMP_ADAPTER *pAd = &ad;

	bar_torn_down = -1;
	/* BAR_TID */
	return bar_torn_down;
}

static void test_block_ack_tid(void)
{
	UCHAR buf[128], addr[6];
	PFRAME_ADDBA_REQ req = (PFRAME_ADDBA_REQ)buf;
	PFRAME_ADDBA_RSP rsp = (PFRAME_ADDBA_RSP)buf;
	PFRAME_DELBA_REQ del = (PFRAME_DELBA_REQ)buf;
	int tid;

	for (tid = 7; tid <= 15; tid += tid == 7 ? 1 : 7) {
		memset(buf, 0, sizeof(buf));
		req->BaParm.BAPolicy = IMMED_BA;
		req->BaParm.TID = tid;
		assert(PeerAddBAReqActionSanity(&ad, buf, sizeof(*req), addr) == (tid < 8));
		memset(buf, 0, sizeof(buf));
		rsp->BaParm.BAPolicy = IMMED_BA;
		rsp->BaParm.TID = tid;
		assert(PeerAddBARspActionSanity(&ad, buf, sizeof(*rsp)) == (tid < 8));
		memset(buf, 0, sizeof(buf));
		del->DelbaParm.TID = tid;
		assert(PeerDelBAActionSanity(&ad, 1, buf, sizeof(*del)) == (tid < 8));
		assert(block_ack_request(tid, 0) == (tid < 8 ? tid : -1));
	}
}

/* ---- channel busy share (os/ecos/ap_ioctl.c) ---- */
static int busy_percent(int enabled, int value)
{
	struct { struct { int FlgQloadEnable, QloadChanUtil; } phy_ctrl; } a = { { enabled, value } }, *pAd = &a;
	struct { int chan_busy; } out, *r = &out;

	/* CHAN_BUSY */
	return r->chan_busy;
}

static void test_short_frames(void)
{
	station(Ndis802_11AuthModeWPA2PSK, 1);
	assert(skip_headers(130, 24, 1, 1) == 100);
	assert(skip_headers(30, 24, 1, 1) == 0);
	assert(skip_headers(29, 24, 1, 1) == -1);	/* used to leave 65535 */
	assert(skip_headers(26, 24, 1, 1) == -1);
	assert(skip_headers(26, 24, 1, 0) == 0);
	assert(skip_headers(25, 24, 1, 0) == -1);
	assert(skip_headers(24, 24, 0, 0) == 0);
	assert(skip_headers(23, 24, 0, 0) == -1);
	assert(skip_headers(30, 30, 0, 0) == 0);	/* four addresses */
	assert(skip_headers(29, 30, 0, 0) == -1);
}

/* ---- TKIP MIC of a reassembled frame ---- */
static void tkip_mic(int size)
{
	UCHAR *pRxPacket = calloc(1, 100);
	FRAME_CONTROL fc = { .Wep = 1 }, *pFmeCtrl = &fc;
	RX_BLK b = { .DataSize = size, .pRxPacket = pRxPacket }, *pRxBlk = &b;
	MAC_TABLE_ENTRY *pEntry = sta;
	RTMP_ADAPTER *pAd = &ad;
	BOOLEAN bFragment = TRUE;

	mic_size = -1;
	pEntry->WepStatus = Ndis802_11TKIPEnable;
	/* TKIP_MIC */
	free(pRxPacket);	/* not reached: the stub check refuses every MIC */
}

static void test_tkip_mic(void)
{
	station(Ndis802_11AuthModeWPAPSK, 1);
	tkip_mic(100);
	assert(mic_size == 92);
	tkip_mic(8);
	assert(mic_size == 0);
	tkip_mic(7);
	assert(mic_size == -1);
	tkip_mic(0);
	assert(mic_size == -1);
}

/* ---- A-MSDU that looks like EAPOL ---- */
static void announce(int client, int filter, int flags)
{
	UCHAR *pkt = calloc(1, 200);
	RX_BLK b = { .pHeader = (HEADER_802_11 *)pkt, .pData = pkt + 24, .DataSize = 107, .pRxPacket = pkt, .wcid = 1, .Flags = flags };

	station(Ndis802_11AuthModeWPA2PSK, client);
	sta->PrivacyFilter = filter;
	sta->WpaState = AS_AUTHENTICATION;
	ad.ApCfg.MBSSID[0].wdev.wdev_type = WDEV_TYPE_AP;
	ad.wdev_list[0] = &ad.ApCfg.MBSSID[0].wdev;
	memcpy(pkt + 24, SNAP_802_1H, 6);
	memcpy(pkt + 30, EAPOL, 2);
	pkt[33] = 3;
	to_mlme_n = to_lan_n = ampdu_n = 0;
	rx_data_frm_announce(&ad, sta, &b, &ad.ApCfg.MBSSID[0].wdev);
}

static void test_amsdu_eapol(void)
{
	/* refused, with or without A-MPDU, and the handshake state does not move */
	for (int ampdu = 0; ampdu <= fRX_AMPDU; ampdu += fRX_AMPDU) {
		announce(1, Ndis802_11PrivFilter8021xWEP, fRX_AMSDU | ampdu);
		assert(!to_lan_n && !to_mlme_n && !ampdu_n && sta->WpaState == AS_AUTHENTICATION);
	}
	/* a plain EAPOL frame of the handshake */
	announce(1, Ndis802_11PrivFilter8021xWEP, 0);
	assert(to_mlme_n == 1 && !to_lan_n && sta->WpaState == AS_AUTHENTICATION2);
	announce(1, Ndis802_11PrivFilter8021xWEP, fRX_AMPDU);
	assert(ampdu_n == 1);
	/* authenticated client, and the main router: as before */
	announce(1, Ndis802_11PrivFilterAcceptAll, fRX_AMSDU | fRX_AMPDU);
	assert(ampdu_n == 1);
	announce(0, Ndis802_11PrivFilter8021xWEP, fRX_AMSDU | fRX_AMPDU);
	assert(ampdu_n == 1);
}

/* ---- frames not decrypted by the hardware (CM bit) ---- */
static int cm_frame(int client, int cipher, int filter, int flags, int wep, int eapol_type)
{
	UCHAR *pkt = calloc(1, 200);
	RX_BLK b = { .pHeader = (HEADER_802_11 *)pkt, .pData = pkt + 24, .DataSize = 107, .pRxPacket = pkt, .wcid = 1, .Flags = flags };

	station(Ndis802_11AuthModeWPA2PSK, client);
	sta->WepStatus = cipher;
	sta->PrivacyFilter = filter;
	sta->StaConnectTime = 10;
	if (filter == Ndis802_11PrivFilter8021xWEP)
		sta->WpaState = AS_AUTHENTICATION;
	ad.ApCfg.MBSSID[0].wdev.wdev_type = WDEV_TYPE_AP;
	ad.wdev_list[0] = &ad.ApCfg.MBSSID[0].wdev;
	b.pHeader->FC.Wep = wep;
	memcpy(pkt + 24, SNAP_802_1H, 6);
	memcpy(pkt + 30, eapol_type ? EAPOL : (UCHAR *)"\x08\x00", 2);
	pkt[33] = 3;
	to_mlme_n = to_lan_n = ampdu_n = deauth_n = 0;
	lvwr_rx_cm_dropped = 0;
	rx_data_frm_announce(&ad, sta, &b, &ad.ApCfg.MBSSID[0].wdev);
	return to_lan_n + to_mlme_n;
}

static void test_not_decrypted(void)
{
	const int aes = Ndis802_11AESEnable, open = Ndis802_11WEPDisabled, all = Ndis802_11PrivFilterAcceptAll;
	int client, wep, flags;

	for (client = 0; client <= 1; client++)
		for (wep = 0; wep <= 1; wep++)
			for (flags = 0; flags < 8; flags += 2) {	/* plain, A-MPDU, A-MSDU, both */
				/* decrypted, or a link without encryption: goes on */
				assert(cm_frame(client, aes, all, flags, wep, 0) == 1 && !lvwr_rx_cm_dropped);
				assert(cm_frame(client, open, all, flags | fRX_CM, wep, 0) == 1 && !lvwr_rx_cm_dropped);
				/* not decrypted: dropped, in clear or not */
				assert(cm_frame(client, aes, all, flags | fRX_CM, wep, 0) == 0 && lvwr_rx_cm_dropped == 1);
			}
	/* EAPOL in clear with the keys in place: allowed, but not in an A-MSDU */
	assert(cm_frame(1, aes, all, fRX_CM, 0, 1) == 1 && to_mlme_n == 1 && !lvwr_rx_cm_dropped);
	assert(cm_frame(1, aes, all, fRX_CM | fRX_AMPDU, 0, 1) == 1 && ampdu_n == 1 && !lvwr_rx_cm_dropped);
	assert(cm_frame(1, aes, all, fRX_CM | fRX_AMSDU, 0, 1) == 0 && lvwr_rx_cm_dropped == 1);
	assert(cm_frame(0, aes, all, fRX_CM | fRX_AMSDU | fRX_AMPDU, 0, 1) == 0 && lvwr_rx_cm_dropped == 1);
	/* a client that sends with old keys before its handshake is still de-authenticated */
	assert(cm_frame(1, aes, Ndis802_11PrivFilter8021xWEP, fRX_CM, 1, 0) == 0 && deauth_n == 1);
}

/* ---- fragments ---- */
typedef struct { int seq, frag, more, wep, to, from, room, size, cm; } FRAG;
static RX_BLK last;

/* returns the size of the frame when this fragment completes it, -1 when not */
static int fragment(FRAG f)
{
	UCHAR *pkt = calloc(1, 4000);
	PNDIS_PACKET ret;
	int n;

	memset(&last, 0, sizeof(last));
	last.pRxWI = (RXWI_STRUC *)pkt;
	last.pHeader = (HEADER_802_11 *)pkt;
	last.pData = pkt + f.room;
	last.DataSize = f.size;
	last.pRxPacket = pkt;
	last.Flags = f.cm ? fRX_CM : 0;
	last.pHeader->Sequence = f.seq;
	last.pHeader->Frag = f.frag;
	last.pHeader->FC.MoreFrag = f.more;
	last.pHeader->FC.Wep = f.wep;
	memset(last.pHeader->Addr1, f.to, 6);
	memset(last.pHeader->Addr2, f.from, 6);
	/* a wrapped size claims more than the frame holds */
	memset(last.pData, 'a' + f.frag, f.size < 4000 - f.room ? f.size : 4000 - f.room);
	ret = RTMPDeFragmentDataFrame(&ad, &last);
	if (!ret)
		return -1;
	n = last.DataSize;
	assert(last.pRxPacket == ret);
	if (n > 0 && n < 4000)
		assert(last.pData[0] == 'a' && last.pData[n - 1] == 'a' + f.frag);
	free(ret);
	return n;
}

static void test_fragments(void)
{
	station(Ndis802_11AuthModeWPA2PSK, 1);
	ad.FragFrame.pFragPacket = calloc(1, RX_BUFFER_NORMSIZE);
	/* two and three fragments */
	assert(fragment((FRAG){ 7, 0, 1, 1, 1, 2, 26, 1000 }) == -1);
	assert(fragment((FRAG){ 7, 1, 0, 1, 1, 2, 26, 500 }) == 1500);
	assert(fragment((FRAG){ 8, 0, 1, 1, 1, 2, 24, 700 }) == -1);
	assert(fragment((FRAG){ 8, 1, 1, 1, 1, 2, 24, 700 }) == -1);
	assert(fragment((FRAG){ 8, 2, 0, 1, 1, 2, 24, 100 }) == 1500);
	/* another sender, another receiver (one MAC per client), clear after encrypted, encrypted after clear */
	assert(fragment((FRAG){ 9, 0, 1, 1, 1, 2, 26, 100 }) == -1);
	assert(fragment((FRAG){ 9, 1, 0, 1, 1, 3, 26, 100 }) == -1);
	assert(fragment((FRAG){ 9, 0, 1, 1, 1, 2, 26, 100 }) == -1);
	assert(fragment((FRAG){ 9, 1, 0, 1, 4, 2, 26, 100 }) == -1);
	assert(fragment((FRAG){ 9, 0, 1, 1, 1, 2, 26, 100 }) == -1);
	assert(fragment((FRAG){ 9, 1, 0, 0, 1, 2, 26, 100 }) == -1);
	assert(fragment((FRAG){ 9, 0, 1, 0, 1, 2, 26, 100 }) == -1);
	assert(fragment((FRAG){ 9, 1, 0, 1, 1, 2, 26, 100 }) == -1);
	/* sequence 0, fragment 1 right after a reset: there is no first fragment. The addresses of
	 * the one left in the buffer are the same */
	assert(ad.FragFrame.RxSize == 0 && ad.FragFrame.Sequence == 0);
	assert(fragment((FRAG){ 0, 1, 0, 0, 1, 2, 26, 10 }) == -1);
	/* a fragment that follows a frame already complete */
	ad.FragFrame.LastFrag = 0;
	assert(fragment((FRAG){ 5, 0, 1, 0, 0, 0, 26, 100 }) == -1);
	assert(fragment((FRAG){ 5, 1, 0, 0, 0, 0, 26, 100 }) == 200);
	assert(ad.FragFrame.LastFrag == 1);
	assert(fragment((FRAG){ 5, 2, 0, 0, 0, 0, 26, 100 }) == -1);
	/* a longer header in the last fragment: total equal to its room, one byte less */
	assert(fragment((FRAG){ 6, 0, 1, 1, 1, 2, 24, 0 }) == -1);
	assert(fragment((FRAG){ 6, 1, 0, 1, 1, 2, 30, 6 }) == 0);
	assert(fragment((FRAG){ 6, 0, 1, 1, 1, 2, 24, 0 }) == -1);
	assert(fragment((FRAG){ 6, 1, 0, 1, 1, 2, 30, 5 }) == -1);
	/* the largest frame and one byte more */
	assert(fragment((FRAG){ 6, 0, 1, 1, 1, 2, 26, 1300 }) == -1);
	assert(fragment((FRAG){ 6, 1, 0, 1, 1, 2, 26, MAX_FRAME_SIZE - 1326 }) == MAX_FRAME_SIZE - 26);
	assert(fragment((FRAG){ 6, 0, 1, 1, 1, 2, 26, 1300 }) == -1);
	assert(fragment((FRAG){ 6, 1, 0, 1, 1, 2, 26, MAX_FRAME_SIZE - 1325 }) == -1);
	/* first fragment: up to the whole buffer, not one byte more, nor a wrapped size */
	assert(fragment((FRAG){ 10, 0, 1, 1, 1, 2, 26, RX_BUFFER_NORMSIZE - 26 }) == -1);
	assert(ad.FragFrame.RxSize == RX_BUFFER_NORMSIZE);
	assert(fragment((FRAG){ 11, 0, 1, 1, 1, 2, 26, RX_BUFFER_NORMSIZE - 25 }) == -1);
	assert(ad.FragFrame.RxSize == 0);
	assert(fragment((FRAG){ 12, 0, 1, 1, 1, 2, 26, 100 }) == -1);
	assert(fragment((FRAG){ 13, 0, 1, 1, 1, 2, 30, 65532 }) == -1);
	assert(ad.FragFrame.RxSize == 0);
	assert(fragment((FRAG){ 13, 1, 0, 1, 1, 2, 30, 10 }) == -1);
	assert(fragment((FRAG){ 14, 0, 1, 1, 1, 2, 26, 100 }) == -1);
	assert(fragment((FRAG){ 14, 1, 0, 1, 1, 2, 26, 100 }) == 200);
	/* one fragment not decrypted, wherever it is, marks the frame */
	for (int bad = 0; bad < 3; bad++) {
		assert(fragment((FRAG){ 15, 0, 1, 1, 1, 2, 26, 100, bad == 0 }) == -1);
		assert(fragment((FRAG){ 15, 1, 1, 1, 1, 2, 26, 100, bad == 1 }) == -1);
		assert(fragment((FRAG){ 15, 2, 0, 1, 1, 2, 26, 100, bad == 2 }) == 300);
		assert(last.Flags & fRX_CM);
	}
	/* the mark does not reach the next frame */
	assert(fragment((FRAG){ 16, 0, 1, 1, 1, 2, 26, 100, 1 }) == -1);
	assert(fragment((FRAG){ 17, 0, 1, 1, 1, 2, 26, 100 }) == -1);
	assert(fragment((FRAG){ 17, 1, 0, 1, 1, 2, 26, 100 }) == 200);
	assert(!(last.Flags & fRX_CM));
	free(ad.FragFrame.pFragPacket);
}

/* message 1 goes out, as WPAStart4WayHS does before the port opens */
static void hs_msg1(int retry)
{
	ADD_ONE_To_64BIT_VAR(sta->R_Counter);
	lvwr_wpa_hs_msg1(&lvwr_hs[sta->wcid], retry);
	sta->WpaState = AS_PTKSTART;
}

static void hs_start(void)
{
	station(Ndis802_11AuthModeWPA2PSK, 1);
	sta->WpaState = AS_PTKSTART;
	ad.MacTab.tr_entry[1].PortSecured = WPA_802_1X_PORT_NOT_SECURED;
	lvwr_wpa_hs_close(&lvwr_hs[1]);
	installed_keys = sent_msg3 = 0;
	installed_key = 0;
	hs_msg1(0);		/* counter 1 */
}

/* a message 2 or 4 from the client; snonce 0: message 4 */
static void hs_answer(int counter, int snonce, int good_mic)
{
	KEY_INFO info = { .KeyMic = 1, .KeyDescVer = KEY_DESC_AES, .KeyType = PAIRWISEKEY };
	EAPOL_PACKET *p = key_frame(info, snonce ? 22 : 0);

	p->KeyDesc.ReplayCounter[LEN_KEY_DESC_REPLAY - 1] = counter;
	memset(p->KeyDesc.KeyNonce, snonce, LEN_KEY_DESC_NONCE);
	p->KeyDesc.KeyMic[0] = !good_mic;
	if (snonce)
		PeerPairMsg2Action(&ad, sta, &elem);
	else
		PeerPairMsg4Action(&ad, sta, &elem);
}

/* SNonce, PTK and installed key of the client are those of snonce; msg3 messages 3 sent */
static int hs_keys(int snonce, int msg3, int installs)
{
	return sta->SNonce[0] == snonce && sta->PTK[0] == snonce && installed_key == snonce &&
		sent_msg3 == msg3 && installed_keys == installs;
}

static void test_late_msg2(void)
{
	int counter, state_before;

	/* a new SNonce for every message 1, the answers one after the other */
	hs_start();
	hs_msg1(1);			/* 2 */
	hs_msg1(1);			/* 3 */
	hs_answer(1, 11, 1);		/* message 3 is 4 */
	assert(hs_keys(11, 1, 1));
	hs_answer(2, 22, 1);		/* 5 */
	assert(hs_keys(22, 2, 2));
	hs_answer(3, 33, 1);		/* 6 */
	assert(hs_keys(33, 3, 3));
	hs_answer(6, 0, 1);
	assert(sta->WpaState == AS_PTKINITDONE && ad.MacTab.tr_entry[1].PortSecured == WPA_802_1X_PORT_SECURED);

	/* the same SNonce again: no new key, no new message 3 */
	hs_start();
	hs_msg1(1);
	hs_answer(1, 11, 1);
	hs_answer(2, 11, 1);
	assert(hs_keys(11, 1, 1) && sta->R_Counter[7] == 3);

	/* late answer with a bad MIC, and with a counter never sent: nothing changes */
	hs_start();
	hs_msg1(1);
	hs_answer(1, 11, 1);
	counter = sta->R_Counter[7];
	state_before = sta->ReTryCounter;
	hs_answer(2, 22, 0);
	assert(hs_keys(11, 1, 1) && sta->R_Counter[7] == counter && sta->ReTryCounter == state_before);
	hs_answer(9, 22, 1);
	assert(hs_keys(11, 1, 1) && sta->WpaState == AS_PTKINIT_NEGOTIATING);
	/* the pending message 3 is still answered, and the good late answer still taken before that */
	hs_answer(2, 22, 1);
	assert(hs_keys(22, 2, 2));

	/* message 2 after the good message 4 */
	hs_start();
	hs_msg1(1);
	hs_answer(1, 11, 1);
	hs_answer(3, 0, 1);
	assert(sta->WpaState == AS_PTKINITDONE);
	hs_answer(2, 22, 1);
	assert(hs_keys(11, 1, 1) && sta->WpaState == AS_PTKINITDONE);

	/* new pairwise key with the port open: only the current counter */
	hs_start();
	ad.MacTab.tr_entry[1].PortSecured = WPA_802_1X_PORT_SECURED;
	hs_msg1(0);			/* 2 */
	hs_answer(1, 11, 1);
	assert(!sent_msg3);
	hs_answer(2, 22, 1);		/* 3 */
	assert(hs_keys(22, 1, 1));
	WPAPairMsg3Retry(&ad, sta, 0);	/* 4 */
	hs_answer(3, 0, 1);
	assert(sta->WpaState == AS_PTKINIT_NEGOTIATING);
	hs_answer(4, 0, 1);
	assert(sta->WpaState == AS_PTKINITDONE);
}

int main(void)
{
	test_wps();
	puts("PASS: a WPS element that does not fit is left out of the beacon elements");
	test_key_frames();
	puts("PASS: EAPOL-Key frames: Key Data within the body, requests ignored");
	test_key_data();
	test_group_key();
	puts("PASS: EAPOL Key Data and group key within their buffers");
	test_rsn();
	puts("PASS: WPA and RSN elements: suite counts and length, from clients and main router");
	test_eapol_forward();
	puts("PASS: EAPOL of a client not authenticated stays off the LAN");
	test_fragments();
	puts("PASS: fragments of one frame only from the same sender, with the same protection");
	test_beacon();
	test_beacon_truncated();
	test_refused();
	test_cm_flag();
	puts("PASS: suite lists of a beacon within their element");
	test_short_frames();
	test_tkip_mic();
	puts("PASS: frames shorter than their headers or than the TKIP MIC are dropped");
	test_amsdu_eapol();
	puts("PASS: an A-MSDU that looks like EAPOL is refused before the handshake");
	test_not_decrypted();
	puts("PASS: data not decrypted by the hardware is dropped on encrypted links, EAPOL in clear is not");
	test_aggregation();
	puts("PASS: a Ralink aggregate with impossible lengths is refused");
	test_block_ack_tid();
	test_data_tid();
	puts("PASS: TIDs above 7 are refused in Block Ack messages and data frames");
	test_duplicates();
	test_drop_reasons();
	puts("PASS: frames without data stay out of the duplicate check, drops counted by reason");
	test_late_msg2();
	puts("PASS: a late message 2 of a newer message 1 replaces the keys only before message 4");
	assert(busy_percent(1, 0) == 0 && busy_percent(1, 128) == 50 && busy_percent(1, 255) == 100);
	assert(busy_percent(0, 128) == -1);
	puts("PASS: channel busy share in percent, -1 when not measured");
	return 0;
}
