/* MAT address tables of the repeater uplink (common/cmm_mat*.c): ageing, the node
 * limit, the destination of received frames with a shared address and with one MAC
 * per client, DHCP. The code under test is cut from the driver. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned char UCHAR, *PUCHAR;
typedef char *PCHAR;
typedef unsigned int UINT, UINT32;
typedef unsigned long ULONG;
typedef unsigned short USHORT, UINT16, *PUINT16;
typedef UINT *PUINT;
typedef void *PNDIS_PACKET;
typedef int INT, NDIS_STATUS, BOOLEAN;
typedef void VOID;
typedef int NDIS_SPIN_LOCK;
#define IN
#define TRUE 1
#define FALSE 0
#define OS_HZ 100
#define MAC_ADDR_LEN 6
#define IPV6_ADDR_LEN 16
#define ETH_P_IP 0x0800
#define ETH_P_IPV6 0x86dd
#define MAC_REPEATER_SUPPORT
#define MAX_LEN_OF_MAC_TABLE 32
#define MAX_EXT_MAC_ADDR_SIZE 4
#define VALID_WCID(w) ((w) > 0 && (w) < MAX_LEN_OF_MAC_TABLE)
#define ASSERT assert
#define ntohl __builtin_bswap32
#define OS_NTOHS __builtin_bswap16
#define OS_HTONS __builtin_bswap16
#define get_unaligned(p) ({ UINT16 _v; memcpy(&_v, p, 2); _v; })
#define get_unaligned32(p) ({ UINT _v; memcpy(&_v, p, 4); _v; })

static ULONG clock_now;
static int lock_depth, sweep_frees, live;
#define NdisGetSystemUpTime(p) (*(p) = clock_now)
#define RTMP_TIME_AFTER(a, b) ((long)((b) - (a)) < 0)
#define NdisAcquireSpinLock(l) ((void)(l), lock_depth++)
#define NdisReleaseSpinLock(l) ((void)(l), assert(lock_depth > 0), lock_depth--)
#define NdisMoveMemory memmove
#define NdisEqualMemory(a, b, n) (!memcmp(a, b, n))
#define NdisZeroMemory(p, n) memset(p, 0, n)
static int log_lines;
static void (*log_hook)(void); /* what another thread does while a line is printed */
#define MTWF_LOG(a, b, c, d) (assert((c) != DBG_LVL_OFF || lock_depth == 0), log_lines += (c) == DBG_LVL_OFF, \
	((c) == DBG_LVL_OFF && log_hook) ? log_hook() : (void)0)
enum { DBG_LVL_OFF, DBG_LVL_ERROR, DBG_LVL_TRACE };

static UCHAR BROADCAST_ADDR[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
typedef struct { UCHAR ipv6_addr[16]; } RT_IPV6_ADDR;
typedef struct { UCHAR fixed[8]; RT_IPV6_ADDR srcAddr, dstAddr; } RT_IPV6_HDR;

/* the parts of the adapter that hold the repeater entries */
typedef struct { UCHAR OriginalAddress[6], CurrentAddress[6]; BOOLEAN CliValid; } REPEATER_CLIENT_ENTRY, *PREPEATER_CLIENT_ENTRY;
typedef struct { BOOLEAN apcli, bReptCli; UCHAR func_tb_idx, MatchReptCliIdx; } MAC_TABLE_ENTRY, *PMAC_TABLE_ENTRY;
#define IS_ENTRY_APCLI(e) ((e)->apcli)
typedef struct {
	struct {
		BOOLEAN bMACRepeaterEn;
		int MACRepeaterOuiMode;
		struct { REPEATER_CLIENT_ENTRY RepeaterCli[MAX_EXT_MAC_ADDR_SIZE]; } ApCliTab[1];
	} ApCfg;
	struct { MAC_TABLE_ENTRY Content[MAX_LEN_OF_MAC_TABLE]; } MacTab;
} RTMP_ADAPTER, *PRTMP_ADAPTER;
static RTMP_ADAPTER ad;

typedef struct { int wcid; UCHAR data[600] __attribute__((aligned(4))); } PKT;
#define GET_OS_PKT_DATAPTR(p) (((PKT *)(p))->data + 2)	/* IP header aligned, as on the device */
#define RTMP_GET_PACKET_WCID(p) (((PKT *)(p))->wcid)

static REPEATER_CLIENT_ENTRY *RTMPLookupRepeaterCliEntry(void *priv, BOOLEAN real, PUCHAR addr)
{
	int i;

	assert(!real);
	for (i = 0; i < MAX_EXT_MAC_ADDR_SIZE; i++)
		if (((RTMP_ADAPTER *)priv)->ApCfg.ApCliTab[0].RepeaterCli[i].CliValid &&
		    !memcmp(((RTMP_ADAPTER *)priv)->ApCfg.ApCliTab[0].RepeaterCli[i].CurrentAddress, addr, 6))
			return &((RTMP_ADAPTER *)priv)->ApCfg.ApCliTab[0].RepeaterCli[i];
	return NULL;
}

static void ConvertMulticastIP2MAC(PUCHAR ip, PUCHAR *mac, UINT16 proto)
{
	(void)ip;
	(void)proto;
	memcpy(*mac, "\x01\0\x5e\0\0\xfb", 6);
}

static NDIS_STATUS os_alloc_mem(void *ad, PUCHAR *mem, ULONG size)
{
	(void)ad;
	*mem = malloc(size);
	live++;
	return 0;
}

static void os_free_mem(void *ad, void *mem)
{
	(void)ad;
	/* entries go away only with the table locked */
	assert(lock_depth > 0);
	live--;
	sweep_frees++;
	free(mem);
}

/* CONSTANTS */

typedef struct { void *IPMacTable, *IPv6MacTable; } MAT_TABLE;
typedef struct {
	NDIS_SPIN_LOCK MATDBLock;
	MAT_TABLE MatTableSet;
	UINT32 nodeCount;
	BOOLEAN bMACRepeaterEn;
	VOID *pPriv;
} MAT_STRUCT;

/* TYPES */

VOID *IPMacTableSweep(MAT_STRUCT *pMatCfg, ULONG now, ULONG *pIdle);
VOID *IPv6MacTableSweep(MAT_STRUCT *pMatCfg, ULONG now, ULONG *pIdle);
VOID IPMacEntryRemove(MAT_STRUCT *pMatCfg, VOID *pLink);
VOID IPv6MacEntryRemove(MAT_STRUCT *pMatCfg, VOID *pLink);
PUCHAR MATMissMacAddr(MAT_STRUCT *pMatCfg, PNDIS_PACKET pSkb);
static NDIS_STATUS IPMacTableUpdate(MAT_STRUCT *pMatCfg, PUCHAR pMacAddr, UINT ipAddr);

/* IMPLEMENTATION */

static IPMacMappingTable t4;
static IPv6MacMappingTable t6;
static MAT_STRUCT mat;
static UCHAR mac[6] = { 2, 0, 0, 0, 0, 1 };

/* the hashes XOR the address bytes: a repeated byte cancels out, so the last
 * one selects the bucket */
static UINT addr(int bucket, int n)
{
	return 10u | (n & 0xff) << 8 | (n & 0xff) << 16 | (UINT)(bucket ^ 10) << 24;
}

static int add4(int bucket, int n)
{
	return IPMacTableUpdate(&mat, mac, addr(bucket, n));
}

static int add6(int bucket, int n)
{
	UCHAR a[16] = { 0xfe, 0x80 };

	a[13] = a[14] = n;
	a[15] = bucket;
	return IPv6MacTableUpdate(&mat, mac, (PCHAR)a);
}

static void fill(void)
{
	int i;

	/* both tables, buckets 1..8: nothing in bucket 9 */
	for (i = 0; i < MAT_MAX_NODE_NUM; i++)
		assert((i & 1) ? add6(1 + (i / 2) % 8, i) : add4(1 + (i / 2) % 8, i));
	assert(mat.nodeCount == MAT_MAX_NODE_NUM && live == MAT_MAX_NODE_NUM);
}

#define MINUTES (60 * OS_HZ)
static UCHAR phone[6] = { 2, 0, 0, 0, 0, 0x11 }, tablet[6] = { 2, 0, 0, 0, 0, 0x22 };
static const UCHAR own[6] = { 0, 0xe0, 0x20, 0, 0, 1 }, rept[6] = { 0, 0xe0, 0x20, 0, 0, 9 };

static PUCHAR rx4(UINT ip, int wcid)
{
	static PKT p;

	memset(&p, 0, sizeof p);
	p.wcid = wcid;
	p.data[16 + 9] = 6;
	memcpy(p.data + 16 + 16, &ip, 4);
	return MATProto_IP_Rx(&mat, &p, p.data + 16, NULL);
}

static PUCHAR rx6(int bucket, int n, int wcid)
{
	static PKT p;
	RT_IPV6_HDR *h = (RT_IPV6_HDR *)(p.data + 16);

	memset(&p, 0, sizeof p);
	p.wcid = wcid;
	h->dstAddr.ipv6_addr[0] = 0xfe;
	h->dstAddr.ipv6_addr[1] = 0x80;
	h->dstAddr.ipv6_addr[13] = h->dstAddr.ipv6_addr[14] = n;
	h->dstAddr.ipv6_addr[15] = bucket;
	return MATProto_IPv6_Rx(&mat, &p, p.data + 16, NULL);
}

static PUCHAR rx_arp(UINT ip, int wcid, PUCHAR target)
{
	static PKT p;
	PUCHAR ret;

	memset(&p, 0, sizeof p);
	p.wcid = wcid;
	memcpy(p.data + 16 + 18, own, 6);
	memcpy(p.data + 16 + 24, &ip, 4);
	ret = MATProto_ARP_Rx(&mat, &p, p.data + 16, NULL);
	memcpy(target, p.data + 16 + 18, 6);
	return ret;
}

static int in4(UINT ip)
{
	IPMacMappingEntry *e;
	int i, n = 0;

	for (i = 0; i < MAT_MAX_HASH_ENTRY_SUPPORT; i++)
		for (e = t4.hash[i]; e; e = e->pNext)
			n += e->ipAddr == ip;
	return n;
}

static void clear(void)
{
	ULONG idle;

	lock_depth++;
	clock_now += MAT_IP_ENTRY_AGEOUT_TIME + 1;
	assert(!IPMacTableSweep(&mat, clock_now, &idle) && !IPv6MacTableSweep(&mat, clock_now, &idle));
	lock_depth--;
	assert(mat.nodeCount == 0 && live == 0);
}

static void ageing(void)
{
	int i;

	/* silent for 6 minutes while others in the same buckets are active */
	assert(IPMacTableUpdate(&mat, phone, addr(3, 1)) && add6(3, 1));
	for (i = 0; i < 6; i++) {
		clock_now += MINUTES;
		assert(add4(3, 2) && add6(3, 2));
	}
	assert(!memcmp(rx4(addr(3, 1), 0), phone, 6) && !memcmp(rx6(3, 1, 0), mac, 6));
	/* the lookup counts as use: 2 hours from there */
	clock_now += MAT_IP_ENTRY_AGEOUT_TIME;
	assert(add4(3, 2) && add6(3, 2) && mat.nodeCount == 4);
	clock_now += 1;
	/* freed by the next new address of the bucket */
	assert(add4(3, 3) && add6(3, 3) && mat.nodeCount == 4);
	assert(rx4(addr(3, 1), 0) == BROADCAST_ADDR && rx6(3, 1, 0) == BROADCAST_ADDR);
	clear();

	/* an aged entry ahead of the wanted one: never a second entry for it */
	assert(add4(3, 1));
	clock_now += 10;
	assert(add4(3, 2));
	assert(t4.hash[3]->ipAddr == addr(3, 2));
	clock_now += 10;
	assert(add4(3, 1));
	clock_now += MAT_IP_ENTRY_AGEOUT_TIME - 5;
	assert(add4(3, 1) && in4(addr(3, 1)) == 1 && in4(addr(3, 2)) == 0 && mat.nodeCount == 1);
	clear();
}

/* full of live entries: the least recently used goes, in whichever table it is */
static void full(void)
{
	int i;

	for (i = 0; i < MAT_MAX_NODE_NUM; i++, clock_now++)
		assert((i & 1) ? add6(1 + (i / 2) % 8, i) : add4(1 + (i / 2) % 8, i));
	/* 0 and 1 are the oldest: 0 is used again, so the IPv6 one goes first */
	assert(!memcmp(rx4(addr(1, 0), 0), mac, 6));
	clock_now++;
	assert(IPMacTableUpdate(&mat, phone, addr(9, 0)) && mat.nodeCount == MAT_MAX_NODE_NUM);
	assert(rx6(1, 1, 0) == BROADCAST_ADDR && in4(addr(1, 0)) == 1 && in4(addr(2, 2)) == 1);
	assert(!memcmp(rx4(addr(9, 0), 0), phone, 6));
	clock_now++;
	assert(add6(9, 1) && in4(addr(2, 2)) == 0 && mat.nodeCount == MAT_MAX_NODE_NUM && live == MAT_MAX_NODE_NUM);
	/* the victim in the very bucket that receives the new entry: 3 is the oldest now */
	clock_now++;
	assert(add6(2, 200) && mat.nodeCount == MAT_MAX_NODE_NUM && rx6(2, 3, 0) == BROADCAST_ADDR);
	/* a table full of entries of other kinds (PPPoE) still refuses */
	clear();
	mat.nodeCount = MAT_MAX_NODE_NUM;
	assert(!add4(1, 1) && !add6(1, 1) && live == 0);
	mat.nodeCount = 0;
}

static PUCHAR rx_dhcp(PKT *p, UINT ip, UINT ciaddr, int wcid)
{
	memset(p, 0, sizeof *p);
	p->wcid = wcid;
	p->data[16 + 9] = 0x11;
	memcpy(p->data + 16 + 16, &ip, 4);
	p->data[16 + 21] = 67;
	p->data[16 + 23] = 68;
	memcpy(p->data + 16 + 28 + 12, &ciaddr, 4);
	memcpy(p->data + 16 + 28 + 28, rept, 6);
	return MATProto_IP_Rx(&mat, p, p->data + 16, NULL);
}

static void devices(void)
{
	UINT ip = addr(5, 1);
	UCHAR target[6];
	PKT p;

	mat.pPriv = &ad;
	ad.MacTab.Content[1] = (MAC_TABLE_ENTRY){ TRUE, FALSE, 0, 0xff };	/* the shared address */
	ad.MacTab.Content[2] = (MAC_TABLE_ENTRY){ TRUE, TRUE, 0, 3 };	/* the tablet's own entry */
	ad.MacTab.Content[3] = (MAC_TABLE_ENTRY){ TRUE, TRUE, 0, 2 };	/* one just removed: address zero */
	memcpy(ad.ApCfg.ApCliTab[0].RepeaterCli[3].OriginalAddress, tablet, 6);
	memcpy(ad.ApCfg.ApCliTab[0].RepeaterCli[3].CurrentAddress, rept, 6);
	ad.ApCfg.ApCliTab[0].RepeaterCli[3].CliValid = TRUE;

	/* the address passes from the phone to the tablet: the DHCP answer does not go
	 * to the old owner, and the first packet of the new one moves the entry */
	assert(IPMacTableUpdate(&mat, phone, ip));
	assert(rx_dhcp(&p, ip, 0, 1) == BROADCAST_ADDR);
	/* renewal: the client has the address and uses it */
	assert(!memcmp(rx_dhcp(&p, ip, ip, 1), phone, 6));
	assert(IPMacTableUpdate(&mat, tablet, ip) && mat.nodeCount == 1);
	assert(!memcmp(rx4(ip, 1), tablet, 6));
	assert(IPMacTableUpdate(&mat, phone, ip));
	assert(IPv6MacTableUpdate(&mat, phone, (PCHAR)"\xfe\x80\0\0\0\0\0\0\0\0\0\0\0\1\1\5"));
	assert(!memcmp(rx6(5, 1, 1), phone, 6));
	assert(add6(5, 1) && !memcmp(rx6(5, 1, 1), mac, 6));

	/* unknown address, shared MAC: to all; the setting off, the entries do not count */
	assert(rx4(addr(6, 1), 1) == BROADCAST_ADDR && rx4(addr(6, 1), 2) == BROADCAST_ADDR);

	/* one MAC per client */
	ad.ApCfg.bMACRepeaterEn = mat.bMACRepeaterEn = TRUE;
	assert(!memcmp(rx4(addr(6, 1), 2), tablet, 6) && !memcmp(rx6(6, 1, 2), tablet, 6));
	assert(!memcmp(rx_arp(addr(6, 1), 2, target), tablet, 6) && !memcmp(target, tablet, 6));
	assert(rx4(addr(6, 1), 1) == BROADCAST_ADDR && rx6(6, 1, 1) == BROADCAST_ADDR);
	assert(rx4(addr(6, 1), 3) == BROADCAST_ADDR && rx4(addr(6, 1), 0) == BROADCAST_ADDR && rx4(addr(6, 1), 0xff) == BROADCAST_ADDR);
	assert(!memcmp(rx4(ip, 2), phone, 6)); /* a known address keeps its entry */
	/* the DHCP answer for the tablet, with the address the phone had */
	assert(!memcmp(rx_dhcp(&p, ip, 0, 2), tablet, 6) && !memcmp(p.data + 16 + 28 + 28, tablet, 6));
	assert(rx_dhcp(&p, ip, 0, 1) == BROADCAST_ADDR && !memcmp(p.data + 16 + 28 + 28, rept, 6));
	/* multicast unchanged */
	assert(rx4(0xfb0000e0, 2)[0] == 1);
	ad.ApCfg.bMACRepeaterEn = mat.bMACRepeaterEn = FALSE;
	clear();
}

/* returns the broadcast flag of a request that leaves with the address dev */
static int tx_dhcp(const UCHAR *dev, UINT16 flag, PUCHAR chaddr)
{
	PKT p;
	PUCHAR ip = p.data + 16, bootp = ip + 28;

	memset(&p, 0, sizeof p);
	memcpy(p.data + 2 + 6, phone, 6);
	ip[9] = 0x11;
	ip[21] = 68;
	ip[23] = 67;
	ip[24] = 1;
	bootp[10] = flag >> 8;
	memcpy(bootp + 28, phone, 6);
	memcpy(bootp + 236, "\x63\x82\x53\x63\x35\1\1\xff", 8);
	assert(!MATProto_IP_Tx(&mat, &p, ip, (PUCHAR)dev));
	memcpy(chaddr, bootp + 28, 6);
	return bootp[10] << 8 | bootp[11];
}

static void dhcp_request(void)
{
	UCHAR chaddr[6];

	/* shared MAC */
	assert(tx_dhcp(own, 0, chaddr) == 0x8000 && !memcmp(chaddr, phone, 6));
	assert(tx_dhcp(own, 0x8000, chaddr) == 0x8000);
	/* one MAC per client: with an entry of its own, and past the limit of the entries */
	ad.ApCfg.bMACRepeaterEn = mat.bMACRepeaterEn = TRUE;
	assert(tx_dhcp(rept, 0, chaddr) == 0 && !memcmp(chaddr, rept, 6));
	assert(tx_dhcp(rept, 0x8000, chaddr) == 0x8000);
	assert(tx_dhcp(own, 0, chaddr) == 0x8000 && !memcmp(chaddr, phone, 6));
	ad.ApCfg.bMACRepeaterEn = mat.bMACRepeaterEn = FALSE;
	assert(mat.nodeCount == 0); /* source 0.0.0.0 */
}

/* a new address on a full table frees an entry while the dump is printing */
static void drop_one(void)
{
	static int n;

	assert(lock_depth == 0);
	log_hook = NULL;
	assert(add4(9, 100 + n) && add6(9, 100 + n));
	n = (n + 1) % 50;
	clock_now++;
	log_hook = drop_one;
}

static void dump(void)
{
	fill();
	clock_now++;
	log_lines = 0;
	dumpIPMacTb(&mat, -1);
	assert(log_lines == 2 + 2 * (MAT_MAX_NODE_NUM / 2 + 1)); /* the broadcast entry too */
	log_lines = 0;
	dumpIPv6MacTb(&mat, -1);
	assert(log_lines == 2 + 2 * (MAT_MAX_NODE_NUM / 2 + 1));
	log_hook = drop_one;
	dumpIPMacTb(&mat, -1);
	dumpIPv6MacTb(&mat, -1);
	log_hook = NULL;
	assert(lock_depth == 0);
	clear();
}

int main(void)
{
	static IPMacMappingEntry bcast4;
	static IPv6MacMappingEntry bcast6;

	t4.valid = t6.valid = TRUE;
	t4.hash[MAT_MAX_HASH_ENTRY_SUPPORT] = &bcast4;
	t6.hash[MAT_MAX_HASH_ENTRY_SUPPORT] = &bcast6;
	mat.MatTableSet.IPMacTable = &t4;
	mat.MatTableSet.IPv6MacTable = &t6;
	assert(MAT_MAX_NODE_NUM == 256);

	clock_now = 1000;
	fill();

	/* all but one aged, none in the bucket of the new address */
	clock_now += 10;
	assert(add4(1, 0));
	clock_now = 1000 + MAT_IP_ENTRY_AGEOUT_TIME + 1;
	assert(add4(9, 5));
	assert(mat.nodeCount == 2 && live == 2 && sweep_frees == MAT_MAX_NODE_NUM - 1);
	assert(t4.hash[MAT_MAX_HASH_ENTRY_SUPPORT] == &bcast4 && t6.hash[MAT_MAX_HASH_ENTRY_SUPPORT] == &bcast6);
	assert(t4.hash[1] && t4.hash[1]->ipAddr == addr(1, 0) && !t4.hash[1]->pNext);
	assert(lock_depth == 0);
	clear();

	/* IPv6 as the new address, with the clock wrapping around */
	clock_now = (ULONG)-50;
	fill();
	clock_now += MAT_IP_ENTRY_AGEOUT_TIME + 1;
	assert(add6(9, 0) && mat.nodeCount == 1 && lock_depth == 0);
	clear();

	ageing();
	full();
	devices();
	dhcp_request();
	dump();
	assert(lock_depth == 0 && live == 0);

	puts("PASS: MAT tables: ageing, full table, address that changes device, unknown address, DHCP, dump");
	return 0;
}
