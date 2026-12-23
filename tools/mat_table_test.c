/* MAT address tables of the repeater uplink (common/cmm_mat*.c): the node limit
 * and the sweep of aged entries. The code under test is cut from the driver. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned char UCHAR, *PUCHAR;
typedef char *PCHAR;
typedef unsigned int UINT, UINT32;
typedef unsigned long ULONG;
typedef int INT, NDIS_STATUS, BOOLEAN;
typedef void VOID;
typedef int NDIS_SPIN_LOCK;
#define IN
#define TRUE 1
#define FALSE 0
#define OS_HZ 100
#define MAC_ADDR_LEN 6
#define IPV6_ADDR_LEN 16

static ULONG clock_now;
static int lock_depth, sweep_frees, live;
#define NdisGetSystemUpTime(p) (*(p) = clock_now)
#define RTMP_TIME_AFTER(a, b) ((long)((b) - (a)) < 0)
#define NdisAcquireSpinLock(l) ((void)(l), lock_depth++)
#define NdisReleaseSpinLock(l) ((void)(l), assert(lock_depth > 0), lock_depth--)
#define NdisMoveMemory memmove
#define NdisEqualMemory(a, b, n) (!memcmp(a, b, n))
#define MTWF_LOG(a, b, c, d) assert(lock_depth == 0)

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
	ULONG lastSweep;
} MAT_STRUCT;

/* TYPES */

VOID IPMacTableSweep(MAT_STRUCT *pMatCfg, ULONG now);
VOID IPv6MacTableSweep(MAT_STRUCT *pMatCfg, ULONG now);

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

	/* full of live entries: refused, and one walk a second at most */
	clock_now += 10;
	assert(!add4(9, 0) && mat.lastSweep == clock_now);
	assert(!add4(9, 1) && !add6(9, 2));
	clock_now += OS_HZ - 1;
	assert(!add4(9, 3) && mat.lastSweep == clock_now - (OS_HZ - 1));
	clock_now += 1;
	assert(!add4(9, 4) && mat.lastSweep == clock_now);
	assert(sweep_frees == 0 && mat.nodeCount == MAT_MAX_NODE_NUM);
	/* a known address is still refreshed */
	assert(add4(1, 0));

	/* all but the refreshed one aged, none in the bucket of the new address */
	clock_now = 1000 + MAT_TB_ENTRY_AGEOUT_TIME + 1;
	assert(add4(9, 5));
	assert(mat.nodeCount == 2 && live == 2 && sweep_frees == MAT_MAX_NODE_NUM - 1);
	assert(t4.hash[MAT_MAX_HASH_ENTRY_SUPPORT] == &bcast4 && t6.hash[MAT_MAX_HASH_ENTRY_SUPPORT] == &bcast6);
	assert(t4.hash[1] && t4.hash[1]->ipAddr == addr(1, 0) && !t4.hash[1]->pNext);
	assert(lock_depth == 0);

	/* IPv6 as the new address, with the clock wrapping around */
	lock_depth++;
	clock_now += MAT_TB_ENTRY_AGEOUT_TIME + 1;
	IPMacTableSweep(&mat, clock_now);
	IPv6MacTableSweep(&mat, clock_now);
	lock_depth--;
	assert(mat.nodeCount == 0 && live == 0);
	clock_now = (ULONG)-50;
	mat.lastSweep = clock_now - 10 * OS_HZ;
	fill();
	clock_now += MAT_TB_ENTRY_AGEOUT_TIME + 1;
	assert(add6(9, 0) && mat.nodeCount == 1 && lock_depth == 0);

	puts("PASS: MAT tables sweep aged entries when full");
	return 0;
}
