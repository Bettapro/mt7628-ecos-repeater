/* Host test of the NAT session hash chains (ipfilter/ip_nat.c): sessions appended to a bucket
 * (ESP) and prepended ones can be deleted in any order. nat_insert and the unlink lines of
 * nat_delete are cut from the source by tools/test_wifi_ui.py and pasted at IMPLEMENTATION and
 * UNLINK. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef unsigned int u_int, u_32_t;
struct addr { u_32_t s_addr; };
struct nat {
	int nat_lock, nat_age;
	u_int nat_flags;
	struct nat *nat_next, *nat_hnext[2], **nat_phnext[2];
	struct addr nat_inip, nat_outip, nat_oip;
	unsigned short nat_inport, nat_outport, nat_oport;
};
typedef struct nat nat_t;

#define FI_W_SPORT 0x100
#define FI_W_DPORT 0x200
#define FI_W_DADDR 0x800
#define FI_WILDP 0x300
#define FI_WILDA 0xc00
#define NAT_HASH_FN(k, l, m) (((u_int)(k) + (u_int)(l) + (u_int)(m)) * 0)	/* one bucket */
#define MUTEX_INIT(a, b, c) ((void)0)

static nat_t *table[2][1], **nat_table[2] = { table[0], table[1] }, *nat_instances;
static struct { int ns_wilds, ns_added, ns_inuse, ns_maxuse; } nat_stats;
static int fr_defnatage = 10, ipf_nattable_sz = 1;

/* IMPLEMENTATION */

static void unlink_nat(nat_t *natd)
{
/* UNLINK */
}

#define N 3

/* bucket of side s holds exactly the entries of want, in that order, and each back pointer
 * names the link that leads to its entry */
static void check(int s, nat_t *const *want, int n)
{
	nat_t **link = &nat_table[s][0];
	int i;

	for (i = 0; i < n; i++) {
		assert(*link == want[i] && want[i]->nat_phnext[s] == link);
		link = &want[i]->nat_hnext[s];
	}
	assert(!*link);
}

int main(void)
{
	static nat_t e[N];
	int appended, order, i, k;

	for (appended = 0; appended < 1 << N; appended++)
		for (order = 0; order < N * (N - 1); order++) {
			nat_t *chain[N], *gone;
			int n = 0;

			memset(e, 0, sizeof e);
			memset(table, 0, sizeof table);
			for (i = 0; i < N; i++) {
				int append = appended >> i & 1;

				nat_insert(&e[i], append);
				if (append)
					chain[n++] = &e[i];
				else {
					memmove(chain + 1, chain, n++ * sizeof *chain);
					chain[0] = &e[i];
				}
				check(0, chain, n);
				check(1, chain, n);
			}
			/* delete them one by one: order picks the first and the second */
			for (k = order; n; k /= n + 1) {
				i = k % n;
				gone = chain[i];
				unlink_nat(gone);
				memmove(chain + i, chain + i + 1, (--n - i) * sizeof *chain);
				check(0, chain, n);
				check(1, chain, n);
			}
		}
	puts("PASS: NAT session chains: appended and prepended sessions deleted in any order");
	return 0;
}
