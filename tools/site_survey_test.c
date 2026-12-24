/* Host test of the Wi-Fi scan list (Jedi_7628/embedded/common/cmm_info.c): a full table of 64
 * networks with 32-character names stays inside its buffer, and a list cut short by the
 * caller's buffer ends with a whole line. The functions are cut from the source by
 * tools/test_wifi_ui.py and pasted at IMPLEMENTATION; built with the address sanitizer. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define IN
#define VOID void
#define __ECOS
typedef char CHAR, RTMP_STRING, *PCHAR;
typedef unsigned char UCHAR, BOOLEAN, *PUCHAR;
typedef int INT;
typedef unsigned int UINT, UINT32;
#define TRUE 1
#define FALSE 0
#define MAX_LEN_OF_SSID 32
#define MAX_LEN_OF_BSS_TABLE 64
#define IW_SCAN_MAX_DATA 8192
#define AP_SCAN_SUPPORT
#define BSS_ADHOC 0
#define EXTCHA_ABOVE 1
#define EXTCHA_BELOW 3
#define min(_a, _b) (((_a) < (_b)) ? (_a) : (_b))
#define MTWF_LOG(...) do { } while (0)
#define NdisZeroMemory(d, n) memset(d, 0, n)
#define RTMPZeroMemory(d, n) memset(d, 0, n)
#define NdisMoveMemory(d, s, n) memmove(d, s, n)
#define os_alloc_mem(a, p, n) (*(p) = malloc(n))
#define os_free_mem(a, p) free(p)
#define copy_to_user(d, s, n) memcpy(d, s, n)
#define OS_WAIT(ms) do { } while (0)
#define ScanRunning(a) FALSE

/* order of include/oid.h: the code compares them */
typedef enum { Ndis802_11AuthModeOpen, Ndis802_11AuthModeShared, Ndis802_11AuthModeAutoSwitch, Ndis802_11AuthModeWPA,
	Ndis802_11AuthModeWPAPSK, Ndis802_11AuthModeWPANone, Ndis802_11AuthModeWPA2, Ndis802_11AuthModeWPA2PSK,
	Ndis802_11AuthModeWPA1WPA2, Ndis802_11AuthModeWPA1PSKWPA2PSK } NDIS_802_11_AUTHENTICATION_MODE;
typedef enum { Ndis802_11WEPEnabled, Ndis802_11WEPDisabled, Ndis802_11TKIPEnable, Ndis802_11AESEnable,
	Ndis802_11TKIPAESMix, Ndis802_11EncryptionDisabled = Ndis802_11WEPDisabled } NDIS_802_11_ENCRYPTION_STATUS;
typedef enum { Ndis802_11FH, Ndis802_11DS, Ndis802_11OFDM5, Ndis802_11OFDM24, Ndis802_11OFDM5_N, Ndis802_11OFDM24_N } NDIS_802_11_NETWORK_TYPE;
struct cipher { int PairCipher, PairCipherAux; };
typedef struct {
	UCHAR Channel, Ssid[MAX_LEN_OF_SSID], SsidLen, Bssid[6], BssType;
	int AuthMode, AuthModeAux, WepStatus, AddHtInfoLen;
	struct cipher WPA, WPA2;
	signed char Rssi;
	struct { struct { int ExtChanOffset; } AddHtInfo; } AddHtInfo;
	UCHAR WpsAP;
	int WscDPIDFromWpsAP;
} BSS_ENTRY;
#define DEV_PASS_ID_PIN 0
#define DEV_PASS_ID_PBC 4
typedef struct { struct { UCHAR BssNr; BSS_ENTRY BssEntry[MAX_LEN_OF_BSS_TABLE]; } ScanTab; } RTMP_ADAPTER, *PRTMP_ADAPTER;
typedef struct { union { struct { void *pointer; unsigned short length, flags; } data; } u; } RTMP_IOCTL_INPUT_STRUCT;
static NDIS_802_11_NETWORK_TYPE NetworkTypeInUseSanity(BSS_ENTRY *b) { (void)b; return Ndis802_11OFDM24_N; }
static BOOLEAN RTMPCheckStrPrintAble(CHAR *s, UCHAR n) { while (n--) if (s[n] < 0x20 || s[n] > 0x7e) return FALSE; return TRUE; }

/* IMPLEMENTATION */

static RTMP_ADAPTER ad;

/* the lines after the titles; every one must be whole (as long as the titles) */
static int scan(int nets, unsigned short room, int space)
{
	RTMP_IOCTL_INPUT_STRUCT w;
	char *out = malloc(space), *p, *e;
	int n = 0, width;

	ad.ScanTab.BssNr = nets;
	memset(&w, 0, sizeof w);
	w.u.data.pointer = out;
	w.u.data.length = room;
	RTMPIoctlGetSiteSurvey(&ad, &w);
	assert(w.u.data.length < space && (!room || w.u.data.length < room));
	out[w.u.data.length] = 0;
	assert(out[0] == '\n' && !strncmp(out + 1, "Ch  SSID", 8));
	p = strchr(out + 1, '\n');
	width = p - out;
	for (p++; *p; p = e + 1, n++) {
		e = strchr(p, '\n');
		assert(e && e - p + 1 == width);
		assert(atoi(p) == ad.ScanTab.BssEntry[n].Channel);
	}
	free(out);
	return n;
}

int main(void)
{
	int i, title = 1 + 139, line = 139;

	for (i = 0; i < MAX_LEN_OF_BSS_TABLE; i++) {
		BSS_ENTRY *b = &ad.ScanTab.BssEntry[i];
		b->Channel = 1 + i % 13;
		memset(b->Ssid, 'a' + i % 26, 32);
		b->SsidLen = 32;
		b->BssType = 1;
		b->Rssi = -40;
		b->AuthMode = Ndis802_11AuthModeWPA2PSK;	/* the longest security text */
		b->AuthModeAux = Ndis802_11AuthModeWPAPSK;
		b->WPA.PairCipher = Ndis802_11TKIPEnable;
		b->WPA2.PairCipher = Ndis802_11AESEnable;
		if (i % 2) b->Ssid[5] = 0xe9;	/* not printable: 0x and 62 digits */
	}
#ifdef WSC_INCLUDED
	title += 9; line += 9;
#endif
	/* the page (cgi_api.c): the whole table */
	assert(scan(64, 10239, 10240) == 64);
	/* the console: 8192 bytes, whole lines only */
	assert(scan(64, 0, 8192) == (8191 - title) / line);
	assert(scan(48, 0, 8192) == 48 && scan(0, 0, 8192) == 0);
	/* any room: never past it */
	for (i = title + 1; i < title + 3 * line; i++)
		assert(scan(64, i, i) == (i - 1 - title) / line);
	puts("PASS: Wi-Fi scan list, 64 networks with 32-character names inside the buffer, whole lines only");
	return 0;
}
