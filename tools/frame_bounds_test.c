/* Lengths of received management frames: the functions of the driver, built from its sources by
 * tools/test_wifi_ui.py on buffers of the exact size of the frame, so that AddressSanitizer sees
 * a read past its end. The argument runs one part only. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lvwr_frame_bounds.h"

typedef unsigned char UCHAR, *PUCHAR, UINT8, BOOLEAN;
typedef char CHAR;
typedef unsigned short USHORT, UINT16;
typedef unsigned int UINT;
typedef unsigned long ULONG;
typedef int INT;
typedef void VOID;

#define IN
#define OUT
#define INOUT
#define TRUE 1
#define FALSE 0
#define GNU_PACKED __attribute__((packed))
#define MTWF_LOG(a, b, c, d) do { } while (0)
#define hex_dump(a, b, c) do { } while (0)
#define cpu2le16(x) (x)
#define cpu2le32(x) (x)
#define NdisMoveMemory(d, s, n) memcpy(d, s, n)
#define RTMPMoveMemory(d, s, n) memcpy(d, s, n)
#define NdisZeroMemory(d, n) memset(d, 0, n)
#define RTMPZeroMemory(d, n) memset(d, 0, n)
#define NdisEqualMemory(a, b, n) (!memcmp(a, b, n))
#define RTMPEqualMemory(a, b, n) (!memcmp(a, b, n))
#define COPY_MAC_ADDR(d, s) memcpy(d, s, 6)
#define os_alloc_mem(a, p, n) (*(void **)(p) = malloc(n))
#define os_free_mem(a, p) free(p)
#define min(a, b) ((a) < (b) ? (a) : (b))

enum { QID_AC_BE, QID_AC_BK, QID_AC_VI, QID_AC_VO };

/* CONSTANTS */

#define DOT11_N_SUPPORT
#define DOT11N_DRAFT3

typedef struct GNU_PACKED {
	UCHAR FC[2], Duration[2], Addr1[6], Addr2[6], Addr3[6];
	USHORT Sequence;
} HEADER_802_11;
typedef struct GNU_PACKED { HEADER_802_11 Hdr; UCHAR Octet[1]; } FRAME_802_11, *PFRAME_802_11;
typedef struct GNU_PACKED { UCHAR Eid, Len, Octet[1]; } EID_STRUCT, *PEID_STRUCT, NDIS_802_11_VARIABLE_IEs, *PNDIS_802_11_VARIABLE_IEs;
typedef struct GNU_PACKED { USHORT HtCapInfo; UCHAR rest[17]; USHORT ExtHtCapInfo; UCHAR tail[5]; } HT_CAPABILITY_IE;
typedef struct GNU_PACKED { UCHAR ControlChan, AddHtInfo; USHORT AddHtInfo2, AddHtInfo3; UCHAR MCSSet[16]; } ADD_HT_INFO_IE;
typedef struct { UCHAR Octet[8]; } EXT_CAP_INFO_ELEMENT;
typedef struct {
	BOOLEAN bValid, bQAck, bQueueRequest, bTxopRequest, bAPSDCapable;
	UCHAR EdcaUpdateCount, Aifsn[4], Cwmin[4], Cwmax[4], bACM[4];
	USHORT Txop[4];
} EDCA_PARM, *PEDCA_PARM;
typedef struct { UCHAR Addr2[6], ApAddr[6], Ssid[32], SupportedRates[12], RSN_IE[255];
	USHORT CapabilityInfo, ListenInterval; UCHAR SsidLen, SupportedRatesLen, RSNIE_Len, ht_cap_len;
	UINT RalinkIe; BOOLEAN bWmmCapable, bWscCapable;
	HT_CAPABILITY_IE HTCapability; EXT_CAP_INFO_ELEMENT ExtCapInfo; } IE_LISTS;
typedef struct { UCHAR func_tb_idx; } MAC_TABLE_ENTRY;
typedef struct {
	struct { struct { struct { int AuthMode; } wdev; } MBSSID[1]; } ApCfg;
	struct { struct { int BW; } field; } unused;
	struct { struct { struct { int BW; } field; } RegTransmitSetting; UCHAR Channel; } CommonCfg;
	struct { UCHAR Channel; } LatchRfRegs;
	UCHAR wmm_cw_min, wmm_cw_max;
} RTMP_ADAPTER, *PRTMP_ADAPTER;

static MAC_TABLE_ENTRY entry;
static MAC_TABLE_ENTRY *MacTableLookup(RTMP_ADAPTER *pAd, UCHAR *addr) { (void)pAd; (void)addr; return &entry; }

/* the cipher and the checksum are stand-ins: what is under test is which bytes they are given */
typedef struct { UCHAR k; } ARC4_CTX_STRUC;
static void ARC4_INIT(ARC4_CTX_STRUC *c, UCHAR *seed, UINT len) { UINT i; c->k = 0; for (i = 0; i < len; i++) c->k += seed[i]; }
static void ARC4_Compute(ARC4_CTX_STRUC *c, UCHAR *in, UINT len, UCHAR *out) { UINT i; for (i = 0; i < len; i++) out[i] = in[i] ^ c->k; }
#define PPPINITFCS32 0xffffffff
static UINT RTMP_CALC_FCS32(UINT f, UCHAR *p, UINT n) { while (n--) f = f * 31 + *p++; return f; }

/* IMPLEMENTATION */

/* the loop of the BSS table, built with WPS to count what it reads; the parsers above are built without, as the firmware is */
#define WSC_INCLUDED
static void bss_elements(PNDIS_802_11_VARIABLE_IEs pVIE, USHORT LengthVIE, int *wps)
{
	struct { UCHAR WpsAP; USHORT WscDPIDFromWpsAP; } bss, *pBss = &bss;
	int pAd = 0;
	PEID_STRUCT pEid;
	USHORT Length = 0;
#define WscCheckWpsIeFromWpsAP(a, e, d) ((void)pAd, (*wps)++)
	/* BSS_ENTRY */
}

static int checks;
#define CHECK(c) do { checks++; assert(c); } while (0)

/* a copy that ends where the frame ends */
static void *exact(const void *data, size_t len)
{
	UCHAR *p = malloc(len ? len : 1);

	memcpy(p, data, len);
	return p;
}

/* management frame: header, then the body */
static size_t mgmt(UCHAR *f, const void *body, size_t len)
{
	memset(f, 0, 24);
	memcpy(f + 24, body, len);
	return 24 + len;
}

static void test_iterator(void)
{
	static const UCHAR ies[] = { 1, 2, 0xaa, 0xbb, 7, 0, 3, 1, 9, 5, 0 };
	size_t len, off;
	int n;

	for (len = 0; len <= sizeof(ies); len++)
	{
		UCHAR *p = exact(ies, len);

		for (off = 0, n = 0; lvwr_ie_fits(p + off, p + len); off += 2 + p[off + 1])
			n++;
		/* complete elements only: of 4, 2, 3 and 2 bytes, the second and last with no content */
		CHECK(n == (len >= 11) + (len >= 9) + (len >= 6) + (len >= 4));
		free(p);
	}
	puts("PASS: an element is read only when the frame holds all of it, an empty last one included");
}

static void test_wep_seed(void)
{
	UCHAR iv[3] = { 1, 2, 3 }, key[64];
	ARC4_CTX_STRUC ctx;
	int len;

	memset(key, 5, sizeof(key));
	for (len = 0; len <= 64; len++)
		RTMPInitWepEngine(iv, key, len, &ctx);
	CHECK(lvwr_wep_seed_key_len(5) == 5 && lvwr_wep_seed_key_len(13) == 13 && lvwr_wep_seed_key_len(16) == 13);
	puts("PASS: the WEP seed is never written past its end");
}

static void test_wep_rx(void)
{
	static const int keys[] = { 5, 13, 16 };
	CIPHER_KEY key;
	UCHAR body[64], wire[64];
	int k, len;

	memset(&key, 0, sizeof(key));
	memset(key.Key, 7, sizeof(key.Key));
	memset(body, 0x5a, sizeof(body));
	for (k = 0; k < 3; k++)
		for (len = 0; len <= 9; len++)
		{
			UCHAR *p = exact(body, len);
			UINT16 n = len;

			key.KeyLen = keys[k];
			CHECK(lvwr_wep_rx_ok(len, keys[k]) == (len == 9 && keys[k] <= 13));
			CHECK(!RTMPSoftDecryptWEP(NULL, &key, p, &n));	/* the checksum is wrong at best */
			CHECK(n == len && !memcmp(p + 0, body, keys[k] <= 13 && len == 9 ? 0 : len));
			free(p);
		}
	/* a frame as the other end builds it */
	for (k = 0; k < 2; k++)
	{
		ARC4_CTX_STRUC ctx;
		UINT crc;
		UINT16 n = 4 + 10 + 4;
		UCHAR *p;

		key.KeyLen = keys[k];
		memcpy(body, "0123456789", 10);
		crc = RTMP_CALC_FCS32(PPPINITFCS32, body, 10) ^ 0xffffffff;
		memcpy(body + 10, &crc, 4);
		memset(wire, 3, 4);
		RTMPInitWepEngine(wire, key.Key, key.KeyLen, &ctx);
		ARC4_Compute(&ctx, body, 14, wire + 4);
		p = exact(wire, n);
		CHECK(RTMPSoftDecryptWEP(NULL, &key, p, &n) && n == 10 && !memcmp(p, "0123456789", 10));
		free(p);
	}
	puts("PASS: WEP frames with a long key or no room for IV, data and ICV are refused, regular ones decrypted");
}

static void test_fixed(void)
{
	static UCHAR chlg[136];
	UCHAR f[256], body[256], addr[6], a1[6], a3[6], text[CIPHER_TEXT_LEN];
	USHORT alg, seq, status, reason;
	UINT16 sn;
	AUTH_FRAME_INFO info;
	size_t len, full;
	int i;

	/* deauthentication and disassociation: a reason code */
	for (len = 0; len <= 2; len++)
	{
		UCHAR *p = exact(f, mgmt(f, "\x07\x00", len));
		BOOLEAN ok = len == 2;

		CHECK(PeerDeauthSanity(NULL, p, 24 + len, a1, addr, a3, &reason) == ok);
		CHECK(PeerDisassocSanity(NULL, p, 24 + len, addr, &reason) == ok);
		CHECK(PeerDeauthReqSanity(NULL, p, 24 + len, addr, &sn, &reason) == ok);
		CHECK(PeerDisassocReqSanity(NULL, p, 24 + len, addr, &sn, &reason) == ok);
		CHECK(!ok || reason == 7);
		free(p);
	}
	/* open authentication, request and response: 6 bytes and nothing else */
	for (i = 1; i <= 2; i++)
		for (len = 0; len <= 6; len++)
		{
			UCHAR b[6] = { 0, 0, i, 0, 0, 0 };
			UCHAR *p = exact(f, mgmt(f, b, len));

			CHECK(PeerAuthSanity(NULL, p, 24 + len, addr, &alg, &seq, &status, (CHAR *)text) == (len == 6));
			CHECK(APPeerAuthSanity(NULL, p, 24 + len, &info) == (len == 6));
			free(p);
		}
	/* shared key: the challenge is due at sequence 2 of a success and at sequence 3 */
	memset(chlg, 0x33, sizeof(chlg));
	chlg[0] = 1;
	chlg[1] = chlg[3] = chlg[4] = chlg[5] = 0;
	chlg[6] = 16;
	chlg[7] = 128;
	for (i = 2; i <= 3; i++)
	{
		chlg[2] = i;
		for (len = 6; len <= sizeof(chlg); len++)
		{
			UCHAR *p = exact(body, mgmt(body, chlg, len));

			CHECK(PeerAuthSanity(NULL, p, 24 + len, addr, &alg, &seq, &status, (CHAR *)text) == (len == 136));
			CHECK(APPeerAuthSanity(NULL, p, 24 + len, &info) == (len == 136));
			free(p);
		}
		CHECK(text[0] == 0x33 && text[127] == 0x33 && info.Chtxt[127] == 0x33);
	}
	/* shared key, sequences 1 and 4: no challenge */
	for (i = 1; i <= 4; i += 3)
		for (len = 0; len <= 6; len++)
		{
			UCHAR b[6] = { 1, 0, i, 0, 0, 0 };
			UCHAR *p = exact(f, mgmt(f, b, len));

			CHECK(PeerAuthSanity(NULL, p, 24 + len, addr, &alg, &seq, &status, (CHAR *)text) == (len == 6));
			CHECK(APPeerAuthSanity(NULL, p, 24 + len, &info) == (len == 6));
			free(p);
		}
	/* a refusal at sequence 2 has no challenge */
	{
		UCHAR b[6] = { 1, 0, 2, 0, 13, 0 };
		UCHAR *p = exact(f, full = mgmt(f, b, 6));

		CHECK(PeerAuthSanity(NULL, p, full, addr, &alg, &seq, &status, (CHAR *)text) && status == 13);
		CHECK(APPeerAuthSanity(NULL, p, full, &info) && info.auth_status == 13);
		free(p);
	}
	puts("PASS: fixed fields need the frame to hold them; open and shared key authentication still pass");
}

/* a network configured for WEP in any way, never an open or a WPA one */
static void test_wep_refused(void)
{
	enum { Ndis802_11AuthModeOpen, Ndis802_11AuthModeShared, Ndis802_11AuthModeAutoSwitch, Ndis802_11AuthModeWPA2PSK };
	enum { Ndis802_11WEPEnabled, Ndis802_11WEPDisabled, Ndis802_11AESEnable, Ndis802_11TKIPEnable };
	static const struct { int AuthMode, WepStatus, wep; } t[] = {
		{ Ndis802_11AuthModeOpen, Ndis802_11WEPEnabled, 1 }, { Ndis802_11AuthModeShared, Ndis802_11WEPEnabled, 1 },
		{ Ndis802_11AuthModeShared, Ndis802_11WEPDisabled, 1 }, { Ndis802_11AuthModeAutoSwitch, Ndis802_11WEPDisabled, 1 },
		{ Ndis802_11AuthModeWPA2PSK, Ndis802_11WEPEnabled, 1 }, { Ndis802_11AuthModeOpen, Ndis802_11WEPDisabled, 0 },
		{ Ndis802_11AuthModeWPA2PSK, Ndis802_11AESEnable, 0 }, { Ndis802_11AuthModeWPA2PSK, Ndis802_11TKIPEnable, 0 } };
	unsigned i;

	for (i = 0; i < sizeof(t) / sizeof(t[0]); i++)
		CHECK(!!lvwr_is_wep(&t[i]) == t[i].wep);
	puts("PASS: WEP is recognised in every form, open and WPA networks are not touched");
}

/* A-MSDU whose first destination is the LLC/SNAP header */
static void test_amsdu(void)
{
	static const UCHAR llc[14] = { 0xaa, 0xaa, 0x03, 0, 0, 0, 8, 0 }, sub[14] = { 0x02, 1, 2, 3, 4, 5 };
	UCHAR near[6] = { 0xaa, 0xaa, 0x03, 0, 0, 1 };
	unsigned int mark = 0, len;

	for (len = 0; len <= sizeof(llc); len++)
	{
		UCHAR *p = exact(llc, len);

		mark = 0;
		CHECK(lvwr_amsdu_refused(&mark, 100, 0, p, len) == (len >= 6));
		free(p);
	}
	mark = 0;
	CHECK(!lvwr_amsdu_refused(&mark, 100, 0, sub, sizeof(sub)));
	CHECK(!lvwr_amsdu_refused(&mark, 100, 0, near, sizeof(near)));
	/* the pieces the hardware splits off a refused frame go too, also when the frame is sent again */
	CHECK(lvwr_amsdu_refused(&mark, 4095, 7, llc, sizeof(llc)));
	CHECK(lvwr_amsdu_refused(&mark, 4095, 7, sub, sizeof(sub)));
	CHECK(lvwr_amsdu_refused(&mark, 4095, 7, llc, sizeof(llc)));
	CHECK(lvwr_amsdu_refused(&mark, 4095, 7, sub, sizeof(sub)));
	/* the next frame, or the same number in another queue, is not touched */
	CHECK(!lvwr_amsdu_refused(&mark, 4095, 6, sub, sizeof(sub)) && !mark);
	CHECK(lvwr_amsdu_refused(&mark, 0, 0, llc, sizeof(llc)));
	CHECK(!lvwr_amsdu_refused(&mark, 1, 0, sub, sizeof(sub)));
	CHECK(!lvwr_amsdu_refused(&mark, 0, 0, sub, sizeof(sub)));
	puts("PASS: an A-MSDU that starts with the LLC header is refused with all its pieces");
}

/* the A-MSDU check of the data path, as it stands there: 1 when it drops the frame */
#define MT_MAC
#define HIF_MT 2
#define fRX_AMSDU 1
#define fRX_CM 2
#define RX_BLK_TEST_FLAG(b, f) ((b)->flags & (f))
#define LVWR_RXDROP_REFUSED 1
enum { Ndis802_11WEPDisabled = 1, Ndis802_11AESEnable = 6 };
struct rxd_base_struc { struct { unsigned int hdr_offset, payload_format, hdr_trans; } rxd_1; };
typedef struct { int flags; UCHAR *pData; UINT DataSize; void *rmac_info; } AMSDU_BLK;

static int amsdu_rx(unsigned int *mark, int WepStatus, int flags, unsigned int seq, const UCHAR *data, UINT len, int padded)
{
	struct { struct { int hif_type; } chipCap; } ad = { { HIF_MT } }, *pAd = &ad;
	struct { unsigned int AmsduBad; int WepStatus; } e = { *mark, WepStatus }, *pEntry = &e;
	struct { unsigned int Sequence; } hdr = { seq }, *pHeader = &hdr;
	struct rxd_base_struc rxd = { { padded, padded, 0 } };
	AMSDU_BLK blk = { flags, (UCHAR *)data, len, &rxd }, *pRxBlk = &blk;
	UCHAR UserPriority = 0;
	int drop_why = 0;

	/* AMSDU_RX */
drop:
	*mark = e.AmsduBad;
	return drop_why == LVWR_RXDROP_REFUSED;
}

static void test_amsdu_rx(void)
{
	static const UCHAR llc[14] = { 0xaa, 0xaa, 0x03, 0, 0, 0, 8, 0 }, sub[14] = { 0x02, 1, 2, 3, 4, 5 };
	static const UCHAR padded[16] = { 0, 0, 0xaa, 0xaa, 0x03, 0, 0, 0, 8, 0 };
	unsigned int mark = 0;

	/* forged, not decrypted, on an encrypted link: the genuine frame with that number gets through */
	CHECK(!amsdu_rx(&mark, Ndis802_11AESEnable, fRX_AMSDU | fRX_CM, 5, llc, sizeof(llc), 0) && !mark);
	CHECK(!amsdu_rx(&mark, Ndis802_11AESEnable, fRX_AMSDU, 5, sub, sizeof(sub), 0));
	CHECK(amsdu_rx(&mark, Ndis802_11AESEnable, fRX_AMSDU, 6, llc, sizeof(llc), 0));
	CHECK(amsdu_rx(&mark, Ndis802_11AESEnable, fRX_AMSDU, 6, sub, sizeof(sub), 0));
	/* on an open network the flag changes nothing */
	mark = 0;
	CHECK(amsdu_rx(&mark, Ndis802_11WEPDisabled, fRX_AMSDU | fRX_CM, 7, llc, sizeof(llc), 0));
	/* the two bytes of padding in front of the subframe */
	mark = 0;
	CHECK(amsdu_rx(&mark, Ndis802_11AESEnable, fRX_AMSDU, 8, padded, sizeof(padded), 1));
	puts("PASS: the data path refuses the A-MSDU only when the hardware decrypted it, or the network is open");
}

#define IE(b, n, eid, data) do { (b)[n] = (eid); (b)[(n) + 1] = sizeof(data) - 1; \
	memcpy((b) + (n) + 2, data, sizeof(data) - 1); n += 2 + sizeof(data) - 1; } while (0)
#define SSID	"net"
#define RATES	"\x82\x84\x8b\x96\x0c\x12\x18\x24"
#define XRATES	"\x30\x48\x60\x6c"
#define HTCAP	"\x2d\x11\x17\xff\xff\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00"
#define RSN	"\x01\x00\x00\x0f\xac\x04\x01\x00\x00\x0f\xac\x04\x01\x00\x00\x0f\xac\x02\x00\x00"
#define WMM	"\x00\x50\xf2\x02\x00\x01\x00"
#define RALINK	"\x00\x0c\x43\x08\x00\x00\x00"
#define WPS	"\x00\x50\xf2\x04\x10\x4a\x00\x01\x10"

/* every truncation of the frame, each in a buffer of its own size */
static void test_assoc(void)
{
	RTMP_ADAPTER ad;
	IE_LISTS ie;
	UCHAR b[256], f[300];
	int n, len, reassoc;

	memset(&ad, 0, sizeof(ad));
	ad.ApCfg.MBSSID[0].wdev.AuthMode = 100;
	for (reassoc = 0; reassoc <= 1; reassoc++)
	{
		memset(b, 0, sizeof(b));
		n = reassoc ? 10 : 4;
		IE(b, n, IE_SUPP_RATES, RATES);
		IE(b, n, IE_EXT_SUPP_RATES, XRATES);
		IE(b, n, IE_HT_CAP, HTCAP);
		IE(b, n, IE_RSN, RSN);
		IE(b, n, IE_VENDOR_SPECIFIC, WMM);
		IE(b, n, IE_VENDOR_SPECIFIC, RALINK);
		IE(b, n, IE_VENDOR_SPECIFIC, "\x00\x50");
		IE(b, n, IE_SSID, "");
		for (len = 0; len <= n; len++)
		{
			UCHAR *p = exact(f, mgmt(f, b, len));
			BOOLEAN ok;

			memset(&ie, 0, sizeof(ie));
			ok = PeerAssocReqCmmSanity(&ad, reassoc, p, 24 + len, &ie);
			/* the empty SSID closes the frame */
			CHECK(ok == (len == n));
			free(p);
		}
		CHECK(ie.SupportedRatesLen == 12 && ie.ht_cap_len == 26 && ie.RSNIE_Len == 22 &&
		      ie.bWmmCapable && ie.RalinkIe == 8 && ie.SsidLen == 0);
	}
	puts("PASS: (re)association requests are read element by element up to the last complete one");
}

static void test_probe_req(void)
{
	PEER_PROBE_REQ_PARAM param;
	UCHAR b[256], f[300];
	int n = 0, len;

	IE(b, n, IE_SSID, SSID);
	IE(b, n, IE_SUPP_RATES, RATES);
	IE(b, n, IE_VENDOR_SPECIFIC, WPS);
	IE(b, n, IE_EXT_SUPP_RATES, "");
	for (len = 0; len <= n; len++)
	{
		UCHAR *p = exact(f, mgmt(f, b, len));

		CHECK(PeerProbeReqSanity(NULL, p, 24 + len, &param) == (len >= 5));
		CHECK(len < 5 || (param.SsidLen == 3 && !memcmp(param.Ssid, SSID, 3)));
		free(p);
	}
	puts("PASS: probe requests need a complete SSID element, truncated ones after it end the reading");
}

static void test_assoc_rsp(void)
{
	UCHAR b[256], f[300], addr[6], rate[12], xrate[12], rl, xl, htl, addl, newch, ckip;
	USHORT cap, status, aid;
	HT_CAPABILITY_IE ht;
	ADD_HT_INFO_IE add;
	EDCA_PARM edca;
	int n = 6, len, rates_end;

	memset(b, 0, sizeof(b));
	b[4] = 1;
	IE(b, n, IE_SUPP_RATES, RATES);
	rates_end = n;
	IE(b, n, IE_EXT_SUPP_RATES, XRATES);
	IE(b, n, IE_HT_CAP, HTCAP);
	IE(b, n, IE_VENDOR_SPECIFIC, "\x00\x50\xf2\x02\x01\x01\x01\x00\x03\xa4\x00\x00\x27\xa4\x00\x00\x42\x43\x5e\x00\x62\x32\x2f\x00");
	IE(b, n, IE_VENDOR_SPECIFIC, "");
	for (len = 0; len <= n; len++)
	{
		UCHAR *p = exact(f, mgmt(f, b, len));
		BOOLEAN ok = ApCliPeerAssocRspSanity(NULL, p, 24 + len, addr, &cap, &status, &aid, rate, &rl,
			xrate, &xl, &ht, &add, &htl, &addl, &newch, &edca, &ckip, NULL);

		CHECK(ok == (len >= rates_end));
		free(p);
	}
	CHECK(aid == 1 && rl == 8 && xl == 4 && htl == 26 && edca.bValid);
	/* a refusal: capability and status are enough */
	b[2] = 17;
	for (len = 0; len <= 6; len++)
	{
		UCHAR *p = exact(f, mgmt(f, b, len));

		CHECK(ApCliPeerAssocRspSanity(NULL, p, 24 + len, addr, &cap, &status, &aid, rate, &rl,
			xrate, &xl, &ht, &add, &htl, &addl, &newch, &edca, &ckip, NULL) == (len >= 4));
		free(p);
	}
	puts("PASS: association responses are read within their length");
}

static void test_beacon(void)
{
	RTMP_ADAPTER ad;
	BCN_IE_LIST ie;
	OVERLAP_BSS_SCAN_IE scan;
	UCHAR b[512], f[600], vie[MAX_VIE_LEN], reg;
	USHORT vielen;
	int n = 12, len, wps, complete;

	memset(&ad, 0, sizeof(ad));
	memset(b, 0, sizeof(b));
	b[10] = 1;	/* ESS */
	IE(b, n, IE_SSID, SSID);
	IE(b, n, IE_SUPP_RATES, RATES);
	IE(b, n, IE_DS_PARM, "\x06");
	complete = n;
	IE(b, n, IE_SUPP_REG_CLASS, "\x51");
	IE(b, n, IE_HT_CAP, HTCAP);
	IE(b, n, IE_RSN, RSN);
	IE(b, n, IE_VENDOR_SPECIFIC, "\x00\x50\xf2\x02\x01\x01\x01\x00\x03\xa4\x00\x00\x27\xa4\x00\x00\x42\x43\x5e\x00\x62\x32\x2f\x00");
	IE(b, n, IE_VENDOR_SPECIFIC, WPS);
	IE(b, n, IE_EXT_SUPP_RATES, XRATES);
	IE(b, n, IE_VENDOR_SPECIFIC, "\x00\x50");
	IE(b, n, IE_ERP, "");
	for (len = 0; len <= n; len++)
	{
		UCHAR *p = exact(f, mgmt(f, b, len));

		memset(&ie, 0, sizeof(ie));
		vielen = 99;
		CHECK(PeerBeaconAndProbeRspSanity(&ad, p, 24 + len, 6, &ie, &vielen, (void *)vie, FALSE) == (len >= complete));
		CHECK(len >= complete || vielen == 0 || len >= 12);
		PeerBeaconAndProbeRspSanity2(&ad, p, 24 + len, &scan, &reg);
		free(p);
	}
	CHECK(reg == 0x51 && ie.Channel == 6 && ie.SupRateLen == 8 && ie.ExtRateLen == 4 &&
	      ie.HtCapabilityLen == 26 && ie.EdcaParm.bValid);
	/* RSN element (22 bytes) and the WPS one, put back together */
	CHECK(vielen == 22 + 2 + sizeof(WPS) - 1);
	for (len = 0; len <= vielen; len++)
	{
		UCHAR *p = exact(vie, len);

		wps = 0;
		bss_elements((void *)p, len, &wps);
		CHECK(wps == (len == vielen));	/* the WPS element closes the list */
		free(p);
	}
	puts("PASS: beacons and probe responses are read within their length, well formed ones completely");
}

int main(int argc, char **argv)
{
	static const struct { const char *name; void (*run)(void); } part[] = {
		{ "iterator", test_iterator }, { "wep_seed", test_wep_seed }, { "wep_rx", test_wep_rx }, { "wep_refused", test_wep_refused }, { "amsdu", test_amsdu }, { "amsdu_rx", test_amsdu_rx },
		{ "fixed", test_fixed }, { "assoc", test_assoc }, { "probe_req", test_probe_req },
		{ "assoc_rsp", test_assoc_rsp }, { "beacon", test_beacon } };
	unsigned i;

	for (i = 0; i < sizeof(part) / sizeof(part[0]); i++)
		if (argc < 2 || !strcmp(argv[1], part[i].name))
			part[i].run();
	printf("%d checks\n", checks);
	return 0;
}
