/*
 * Copyright (C) 1993-2002 by Darren Reed.
 *
 * See the IPFILTER.LICENCE file for details on licencing.
 *
 * Added redirect stuff and a variety of bug fixes. (mcn@EnGarde.com)
 */

#include <stdio.h>
#include <string.h>
//#include <fcntl.h>
#include <errno.h>
#include <sys/types.h>

#include <sys/time.h>
#include <sys/param.h>
//#include <stdlib.h>
#include <unistd.h>
#include <stddef.h>
#include <sys/socket.h>
#include <sys/ioctl.h>

#include <netinet/in.h>
#include <netinet/in_systm.h>
#include <netinet/ip.h>
#include <netinet/tcp.h>
#include <net/if.h>

#include <netdb.h>
#include <arpa/nameser.h>
#include <arpa/inet.h>
//#include <resolv.h>
#include <ctype.h>
#include <ip_compat.h>
#include <ip_fil.h>
#include <ip_nat.h>
#include <ip_state.h>
#include <ip_proxy.h>
#include <ipf.h>

# define	STRERROR(x)	strerror(x)

#undef PRINTF
#undef FPRINTF
#define	PRINTF	(void)printf
#define	FPRINTF	(void)fprintf

extern	char	*optarg;
extern	ipnat_t	*natparse __P((char *, int));
extern	void	natparsefile __P((int, char *, int));
extern	void	printnat __P((ipnat_t *, int));
extern	void	printactivenat __P((nat_t *, int, int));
extern	void	printhostmap __P((hostmap_t *, u_int));
extern	char	*getsumd __P((u_32_t));

void	dostats __P((natstat_t *, int)), flushtable __P((int, int));
int	countbits __P((u_32_t));
int	main __P((int, char*[]));
void	printaps __P((ap_session_t *, int));


static void usage(void)
{
	PRINTF("ipnat: [-CFhlnrstv]\n");
}

int ipnat_cmd(int argc, char *argv[])
{
	natstat_t ns, *nsp = &ns;
	char	*file, *core, *kernel;
	int	fd, opts, mode, idx;
	char *optstr;

	fd = -1;
	opts = 0;
	file = NULL;
	core = NULL;
	kernel = NULL;
	mode = O_RDWR;
	
	idx = 0;
	
	if( argc < 1 )
	   usage();
	while( idx < argc ) {
		optstr = argv[idx];
		if( '-' == optstr[0]) {
			switch (optstr[1])
			{
			case 'C' :
				opts |= OPT_CLEAR;
				break;
			case 'd' :
				opts |= OPT_DEBUG;
				break;
			case 'F' :
				opts |= OPT_FLUSH;
				break;
			case 'h' :
				opts |=OPT_HITS;
				break;
			case 'l' :
				opts |= OPT_LIST;
				mode = O_RDONLY;
				break;
			case 'n' :
				opts |= OPT_NODO;
				mode = O_RDONLY;
				break;
			case 'r' :
				opts |= OPT_REMOVE;
				break;
			case 's' :
				opts |= OPT_STAT;
				mode = O_RDONLY;
				break;
			case 't':
				opts |= OPT_SESSION;
				break;
			case 'v' :
				opts |= OPT_VERBOSE;
			break;
			default :
				usage();
				return -1;
			}
		}
		else {
			usage();
			goto exit;
		}
		idx++;
	}

	bzero((char *)&ns, sizeof(ns));

	if( nat_ioctl(&nsp, SIOCGNATS, mode) == -1) {
		perror("ioctl(SIOCGNATS)");
		return -1;
	}

	if (opts & (OPT_FLUSH|OPT_CLEAR))
		flushtable(mode, opts);

	if (opts & (OPT_LIST|OPT_STAT|OPT_SESSION))
		dostats(nsp, opts);
exit:
	return 0;
}


extern	ipnat_t	*nat_list;
extern	nat_t	*nat_instances;

/*
 * A session as it was when copied. The rule may be removed at any time after that, so
 * its type is copied too: nat.nat_ptr must not be followed.
 */
typedef struct sess_copy_s {
	nat_t	nat;
	int	redir;	/* in_redir of the rule, 0 without a rule */
} sess_copy_t;

/*
 * Copy up to max sessions, starting from the current head of the list: the one returned
 * by SIOCGNATS is not protected after the ioctl, and once freed it leads into the free
 * list, longer than the table expected here.
 */
static int copy_sessions(sess_copy_t *tab, int max)
{
	nat_t *np;
	int s, n = 0;

	s = splnet();
	for (np = nat_instances; np && n < max; np = np->nat_next, n++) {
		memcpy((char *)&tab[n].nat, (char *)np, sizeof(nat_t));
		tab[n].redir = np->nat_ptr ? np->nat_ptr->in_redir : 0;
	}
	splx(s);
	return n;
}

/*
 * Copy the rule at position idx, 0 if there is none. Printing a rule takes long: a
 * pointer to the next one kept meanwhile may lead to a removed rule.
 */
static int copy_rule(int idx, ipnat_t *copy)
{
	ipnat_t *np;
	int s;

	s = splnet();
	for (np = nat_list; np && idx > 0; np = np->in_next)
		idx--;
	if (np)
		memcpy((char *)copy, (char *)np, sizeof(*copy));
	splx(s);
	return np != NULL;
}


/*
 * Display NAT statistics.
 */
void dostats(nsp, opts)
natstat_t *nsp;
int opts;
{
	sess_copy_t *shownat;
	ipnat_t	ipn;
	int idx, j;
	extern int	nat_table_max;
	
	/*
	 * Show statistics ?
	 */
	if (opts & OPT_STAT) {
		printf("mapped\tin\t%lu\tout\t%lu\n",
			nsp->ns_mapped[0], nsp->ns_mapped[1]);
		printf("added\t%lu\texpired\t%lu\n",
			nsp->ns_added, nsp->ns_expire);
		printf("no memory\t%lu\tbad nat\t%lu\n",
			nsp->ns_memfail, nsp->ns_badnat);
		printf("inuse\t%lu\nrules\t%lu\n",
			nsp->ns_inuse, nsp->ns_rules);
		printf("wilds\t%u\n", nsp->ns_wilds);
		printf("maxuse\t%u\n", nsp->ns_maxuse);
		if (opts & OPT_VERBOSE)
			printf("table %p list %p\n",
				nsp->ns_table, nsp->ns_list);
	}

	/*
	 * Show list of NAT rules and NAT sessions ?
	 */
	if ((opts & OPT_LIST) || (opts & OPT_SESSION)) {
		if (opts & OPT_LIST)
			printf("List of active MAP/Redirect filters:\n");
		for (j = 0; (opts & OPT_LIST) && copy_rule(j, &ipn); j++) {
			if (opts & OPT_HITS)
				printf("%d ", ipn.in_hits);
			printnat(&ipn, opts & (OPT_DEBUG|OPT_VERBOSE));
		}

		if (opts & OPT_LIST)
			printf("\nList of active sessions:\n");
		if((shownat = malloc(sizeof(*shownat)*nat_table_max)) == 0)
			return;
		idx = copy_sessions(shownat, nat_table_max);
		if (opts & OPT_LIST)
		{
			for(j=0; j<idx; j++)
				printactivenat(&shownat[j].nat, shownat[j].redir, opts);
		}
		free(shownat);
		printf("Total %d active sessions\n", idx);
	}
}


/*
 * Issue an ioctl to flush either the NAT rules table or the active mapping
 * table or both.
 */
void flushtable(mode, opts)
int mode, opts;
{
	int n = 0, s, rc;
	/* locked: nat_ioctl does not do it, and the lists are read by other threads */
	if (opts & OPT_FLUSH) {
		n = 0;
		s = splnet();
		rc = (opts & OPT_NODO) ? 0 : nat_ioctl(&n, SIOCIPFFL, mode);
		splx(s);
		if (rc == -1)
			perror("ioctl(SIOCFLNAT)");
		else
			diag_printf("%d entries flushed from NAT table\n", n);
	}
	
	if (opts & OPT_CLEAR) {
		n = 1;
		s = splnet();
		rc = (opts & OPT_NODO) ? 0 : nat_ioctl(&n, SIOCIPFFL, mode);
		splx(s);
		if (rc == -1)
			perror("ioctl(SIOCCNATL)");
		else
			diag_printf("%d entries flushed from NAT list\n", n);
	}
}

typedef struct nat_sessinfo_s {
	uint32_t sip;
	uint32_t dip;
	uint16_t sport;
	uint16_t dport;
	uint16_t prot;
	uint8_t s_tcpstate;
	uint8_t d_tcpstate;
	uint32_t age;
} nat_sessinfo_t;


int ipnat_session_list(void *buf, int buflen)
{
	int i, sess_num;
	sess_copy_t *pnat;
	nat_sessinfo_t *pinfo;
	int retval;
	extern int	nat_table_max;

	if ((pnat = malloc(sizeof(*pnat)*nat_table_max)) == NULL)
		return 0;
	/*  Get a copy of NAT table  */
	sess_num = copy_sessions(pnat, nat_table_max);

	retval = sess_num * sizeof(nat_sessinfo_t);
	if (buf != NULL && buflen >= retval) {
		for (i=0, pinfo = (nat_sessinfo_t *)buf; i<sess_num; i++, pinfo++) {
			/*  Client IP  */
			pinfo->sip = ntohl(pnat[i].nat.nat_inip.s_addr);
			/*  Dst IP  */
			pinfo->dip = ntohl(pnat[i].nat.nat_oip.s_addr);
			if (pnat[i].nat.nat_flags & IPN_TCPUDP) {
				/*  Client port  */
				pinfo->sport = ntohs(pnat[i].nat.nat_inport);
				/*  Dst port  */
				pinfo->dport = ntohs(pnat[i].nat.nat_oport);
			}
			else
				pinfo->sport = pinfo->dport = 0;
			pinfo->prot = pnat[i].nat.nat_p;
			if (pinfo->prot == 6) {
				/*  TCP  */
				pinfo->s_tcpstate = pnat[i].nat.nat_tcpstate[0];
				pinfo->d_tcpstate = pnat[i].nat.nat_tcpstate[1];
			}
			else
				pinfo->s_tcpstate = pinfo->d_tcpstate = 0;

			/*  Convert to age in seconds  */
			pinfo->age = (pnat[i].nat.nat_age+1)/2 ;
		}
	}
	else
		retval = -retval;
	
	free(pnat);
	return retval;	
}




