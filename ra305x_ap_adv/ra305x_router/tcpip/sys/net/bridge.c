/*
 * Copyright (c) 1998-2002 Luigi Rizzo
 *
 * Work partly supported by: Cisco Systems, Inc. - NSITE lab, RTP, NC
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE REGENTS OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 *
 * $FreeBSD: src/sys/net/bridge.c,v 1.16.2.26 2006/09/23 19:27:39 bms Exp $
 */

/*
 * This code implements bridging in FreeBSD. It only acts on ethernet
 * interfaces, including VLANs (others are still usable for routing).
 * A FreeBSD host can implement multiple logical bridges, called
 * "clusters". Each cluster is made of a set of interfaces, and
 * identified by a "cluster-id" which is a number in the range 1..2^16-1.
 *
 * Bridging is enabled by the sysctl variable
 *	net.link.ether.bridge
 * the grouping of interfaces into clusters is done with
 *	net.link.ether.bridge_cfg
 * containing a list of interfaces each optionally followed by
 * a colon and the cluster it belongs to (1 is the default).
 * Separators can be * spaces, commas or tabs, e.g.
 *	net.link.ether.bridge_cfg="fxp0:2 fxp1:2 dc0 dc1:1"
 * Optionally bridged packets can be passed through the firewall,
 * this is controlled by the variable
 *	net.link.ether.bridge_ipfw
 *
 * For each cluster there is a descriptor (cluster_softc) storing
 * the following data structures:
 * - a hash table with the MAC address and destination interface for each
 *   known node. The table is indexed using a hash of the source address.
 * - an array with the MAC addresses of the interfaces used in the cluster.
 *
 * Input packets are tapped near the beginning of ether_input(), and
 * analysed by bridge_in(). Depending on the result, the packet
 * can be forwarded to one or more output interfaces using bdg_forward(),
 * and/or sent to the upper layer (e.g. in case of multicast).
 *
 * Output packets are intercepted near the end of ether_output().
 * The correct destination is selected by bridge_dst_lookup(),
 * and then forwarding is done by bdg_forward().
 *
 * The arp code is also modified to let a machine answer to requests
 * irrespective of the port the request came from.
 *
 * In case of loops in the bridging topology, the bridge detects this
 * event and temporarily mutes output bridging on one of the ports.
 * Periodically, interfaces are unmuted by bdg_timeout().
 * Muting is only implemented as a safety measure, and also as
 * a mechanism to support a user-space implementation of the spanning
 * tree algorithm.
 *
 * To build a bridging kernel, use the following option
 *    option BRIDGE
 * and then at runtime set the sysctl variable to enable bridging.
 *
 * Only one interface per cluster is supposed to have addresses set (but
 * there are no substantial problems if you set addresses for none or
 * for more than one interface).
 * Bridging will act before routing, but nothing prevents a machine
 * from doing both (modulo bugs in the implementation...).
 *
 * THINGS TO REMEMBER
 *  - bridging is incompatible with multicast routing on the same
 *    machine. There is not an easy fix to this.
 *  - be very careful when bridging VLANs
 *  - loop detection is still not very robust.
 */

#ifndef BRIDGE_HOST_TEST
#include <sys/param.h>
#include <sys/mbuf.h>
#include <sys/malloc.h>
#include <sys/socket.h> /* for net/if.h */
#include <sys/ctype.h>	/* string functions */
#include <sys/sysctl.h>

#include <net/if.h>
#include <net/if_types.h>
#include <net/if_var.h>

#include <netinet/in.h> /* for struct arpcom */
#include <netinet/in_systm.h>
#include <netinet/in_var.h>
#include <netinet/ip.h>
#include <netinet/if_ether.h> /* for struct arpcom */

#include <net/route.h>
#include <netinet/ip_fw2.h>
#include <net/bridge.h>


typedef int16_t intptr_t;
typedef uint16_t uintptr_t;
#endif

/*--------------------*/
#define BDG_TIMEOUT 3*hz

/*
 * For each cluster, source MAC addresses are stored into a hash
 * table which locates the port they reside on.
 */
#define HASH_SIZE 512//8192	/* Table size, must be a power of 2 (12 bytes an entry, per cluster) */

typedef struct hash_table {		/* each entry.		*/
    struct ifnet *	name;
    u_char		etheraddr[6];
    u_int16_t		used;		/* also, padding	*/
} bdg_hash_table ;

/*
 * The hash function applied to MAC addresses: all 6 bytes, the last ones
 * (which vary more) in the low bits, mixed by a multiplication; the top bits
 * of the product index the table. Byte accesses: no alignment assumption.
 * An address has two possible slots, HASH_FN and HASH_FN ^ 1 (bridge_in).
 */
#define HASH_BITS 9			/* log2(HASH_SIZE) */
#define HASH_FN(addr)   (		\
    (u_int32_t)(((u_int32_t)(addr)[2] << 24 | (u_int32_t)(addr)[3] << 16 |	\
       (u_int32_t)(addr)[4] << 8 | (u_int32_t)(addr)[5]) ^		\
      ((u_int32_t)(addr)[0] << 7 | (u_int32_t)(addr)[1] << 15)) *	\
     (u_int32_t)0x9E3779B1U >> (32 - HASH_BITS))

/*
 * This is the data structure where local addresses are stored.
 */
struct bdg_addr {
    u_char	etheraddr[6] ;
    u_int16_t	_padding ;
};

/*
 * The configuration of each cluster includes the cluster id, a pointer to
 * the hash table, and an array of local MAC addresses (of size "ports").
 */
struct cluster_softc {
    u_int16_t	cluster_id;
    u_int16_t	ports;
    bdg_hash_table *ht;
    struct bdg_addr	*my_macs;	/* local MAC addresses */
};

//Eddy extern struct protosw inetsw[];			/* from netinet/ip_input.c */
extern u_char ip_protox[];			/* from netinet/ip_input.c */

static int n_clusters;				/* number of clusters */
static struct cluster_softc *clusters;

static int bridge_hwassmask = 0xFFFFFFFFUL;

#define BDG_MUTED(ifp) (ifp2sc[ifp->if_index].flags & (IFF_MUTE|IFF_CABLE_LOOP))
#define BDG_MUTE(ifp) ifp2sc[ifp->if_index].flags |= IFF_MUTE
#define BDG_CLUSTER(ifp) (ifp2sc[ifp->if_index].cluster)
/* Wi-Fi network of the device (ra0..ra6): a phone coming back from the main router moves here */
#define BDG_IS_RA(ifp) ((ifp)->if_name[0] == 'r' && (ifp)->if_name[1] == 'a' && !(ifp)->if_name[2])

#define BDG_SAMECLUSTER(ifp,src) \
	(src == NULL || BDG_CLUSTER(ifp) == BDG_CLUSTER(src) )

#ifdef __i386__
#define BDG_MATCH(a,b) ( \
    ((u_int16_t *)(a))[2] == ((u_int16_t *)(b))[2] && \
    *((u_int32_t *)(a)) == *((u_int32_t *)(b)) )
#define IS_ETHER_BROADCAST(a) ( \
	*((u_int32_t *)(a)) == 0xffffffff && \
	((u_int16_t *)(a))[2] == 0xffff )
#else
/* for machines that do not support unaligned access */
#define	BDG_MATCH(a,b)		(!bcmp(a, b, ETHER_ADDR_LEN) )
#define	IS_ETHER_BROADCAST(a)	(!bcmp(a, "\377\377\377\377\377\377", 6))
#endif


/*
 * For timing-related debugging, you can use the following macros.
 * remember, rdtsc() only works on Pentium-class machines

    quad_t ticks;
    DDB(ticks = rdtsc();)
    ... interesting code ...
    DDB(bdg_fw_ticks += (u_long)(rdtsc() - ticks) ; bdg_fw_count++ ;)

 *
 */

#define DDB(x) x
#define DEB(x)
#define PRINT_MAC(mac) mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]

static void parse_bdg_cfg(void);

static int bdg_ipf;		/* IPFilter enabled in bridge */
static int bdg_ipfw;

/*
 * For IPFilter, declared in ip_input.c
 */
extern int (*fr_checkp)(struct ip *, int, struct ifnet *, int, struct mbuf **);

static char *bdg_dst_names[] = {
	"BDG_NULL    ",
	"BDG_BCAST   ",
	"BDG_MCAST   ",
	"BDG_LOCAL   ",
	"BDG_DROP    ",
	"BDG_UNKNOWN ",
	"BDG_IN      ",
	"BDG_OUT     ",
	"BDG_FORWARD " };

/*
 * System initialization
 */

static struct bdg_stats bdg_stats ;

/*
 * Ethernet cable on the same network as the Wi-Fi uplink. A broadcast sent on
 * the uplink comes back on the port and would leave on the uplink again,
 * without end. The proof is the source address: only this device sends frames
 * with its own addresses, so many of them received on the port mean a loop.
 * The port is then not forwarded for BDG_LOOP_TICKS, and tried again after.
 */
#define BDG_LOOP_FRAMES	10	/* own frames in one BDG_TIMEOUT: a loop makes hundreds */
#define BDG_LOOP_TICKS	20	/* 60 s, in steps of BDG_TIMEOUT */
static struct ifnet *bdg_uplink ;	/* apcli0, NULL if not in the bridge */
static struct ifnet *bdg_cut ;		/* port not forwarded now */
static int bdg_cut_left ;		/* ticks before the next try */
static int bdg_own_seen ;		/* own frames received on the port in this tick */
static int bdg_loop_recent ;		/* ticks the condition is still reported for */
static int bdg_loop_report ;		/* to log at the next tick: 1 = again, 2 = new */
/* init/lan_start.c */
extern int lan_uplink_connected(void);
extern int lan_repeater_mac(const u_char *mac);
extern void health_event(const char *fmt, ...);
unsigned int bdg_timeout_h = 0;
//static struct callout_handle bdg_timeout_h ;

/*
 * Add an interface to a cluster, possibly creating a new entry in
 * the cluster table. This requires reallocation of the table and
 * updating pointers in ifp2sc.
 */
static struct cluster_softc *
add_cluster(u_int16_t cluster_id, struct arpcom *ac)
{
    struct cluster_softc *c = NULL;
    int i;

    for (i = 0; i < n_clusters ; i++)
	if (clusters[i].cluster_id == cluster_id)
	    goto found;

    /* Not found, need to reallocate */
    c = malloc((1+n_clusters) * sizeof (*c), M_IFADDR, M_DONTWAIT | M_ZERO);
    if (c == NULL) {/* malloc failure */
	printf("-- bridge: cannot add new cluster\n");
	return NULL;
    }
    Bzero(c, (1+n_clusters) * sizeof (*c));
    c[n_clusters].ht = (struct hash_table *)
	    malloc(HASH_SIZE * sizeof(struct hash_table),
		M_IFADDR, M_WAITOK | M_ZERO);
    if (c[n_clusters].ht == NULL) {
	printf("-- bridge: cannot allocate hash table for new cluster\n");
	free(c, M_IFADDR);
	return NULL;
    }
    Bzero(c[n_clusters].ht,HASH_SIZE * sizeof(struct hash_table));
    c[n_clusters].my_macs = (struct bdg_addr *)
	    malloc(BDG_MAX_PORTS * sizeof(struct bdg_addr),
		M_IFADDR, M_WAITOK | M_ZERO);
    if (c[n_clusters].my_macs == NULL) {
        printf("-- bridge: cannot allocate mac addr table for new cluster\n");
	free(c[n_clusters].ht, M_IFADDR);
        free(c, M_IFADDR);
        return NULL;
    }
    Bzero(c[n_clusters].my_macs,BDG_MAX_PORTS * sizeof(struct bdg_addr));

    c[n_clusters].cluster_id = cluster_id;
    c[n_clusters].ports = 0;
    /*
     * now copy old descriptors here
     */
    if (n_clusters > 0) {
	for (i=0; i < n_clusters; i++)
	    c[i] = clusters[i];
	/*
	 * and finally update pointers in ifp2sc
	 */
	for (i = 0 ; i < if_index && i < BDG_MAX_PORTS; i++)
	    if (ifp2sc[i].cluster != NULL)
		ifp2sc[i].cluster = c + (ifp2sc[i].cluster - clusters);
	free(clusters, M_IFADDR);
    }
    clusters = c;
    i = n_clusters;		/* index of cluster entry */
    n_clusters++;
found:
    c = clusters + i;		/* the right cluster ... */
    bcopy(ac->ac_enaddr, &(c->my_macs[c->ports]), 6);
    c->ports++;
    return c;
}


/*
 * Turn off bridging, by clearing promisc mode on the interface,
 * marking the interface as unused, and clearing the name in the
 * stats entry.
 * Also dispose the hash tables associated with the clusters.
 */
static void
bridge_off(void)
{
    struct ifnet *ifp ;
    int i, s;

    DEB(printf("bridge_off: n_clusters %d\n", n_clusters);)
    TAILQ_FOREACH(ifp, &ifnet, if_link) {
	struct bdg_softc *b;

	if (ifp->if_index >= BDG_MAX_PORTS)
	    continue;	/* make sure we do not go beyond the end */
	b = &(ifp2sc[ifp->if_index]);

	if ( b->flags & IFF_BDG_PROMISC ) {
	    s = splimp();
	    ifpromisc(ifp, 0);
	    ifp->if_hwassist = b->hwassist;
	    splx(s);
	    b->flags &= ~(IFF_BDG_PROMISC|IFF_MUTE) ;
	    DEB(printf(">> now %s%d promisc OFF if_flags 0x%x bdg_flags 0x%x\n",
		    ifp->if_name, ifp->if_unit,
		    ifp->if_flags, b->flags);)
	}
	b->flags &= ~(IFF_USED|IFF_CABLE_LOOP) ;
	b->cluster = NULL;
	bdg_stats.s[ifp->if_index].name[0] = '\0';
    }
    bdg_uplink = bdg_cut = NULL;
    /* flush_tables */

    s = splimp();
    for (i=0; i < n_clusters; i++) {
	free(clusters[i].ht, M_IFADDR);
	free(clusters[i].my_macs, M_IFADDR);
    }
    if (clusters != NULL)
	free(clusters, M_IFADDR);
    clusters = NULL;
    n_clusters =0;
    splx(s);
}

/*
 * set promisc mode on the interfaces we use.
 */
static void
bridge_on(void)
{
        struct ifnet *ifp ;
        int s ;

        TAILQ_FOREACH(ifp, &ifnet, if_link) {
	struct bdg_softc *b = &ifp2sc[ifp->if_index];

	if ( !(b->flags & IFF_USED) )
	    continue ;
	if ( !( ifp->if_flags & IFF_UP) ) {
	    s = splimp();
	    if_up(ifp);
	    splx(s);
	}
	if ( !(b->flags & IFF_BDG_PROMISC) ) {
	    int ret ;
	    s = splimp();
	    b->hwassist = ifp->if_hwassist;
	    ifp->if_hwassist &= (u_long)bridge_hwassmask;
	    ret = ifpromisc(ifp, 1);
	    splx(s);
	    b->flags |= IFF_BDG_PROMISC ;
	    DEB(printf(">> now %s%d promisc ON if_flags 0x%x bdg_flags 0x%x\n",
		    ifp->if_name, ifp->if_unit,
		    ifp->if_flags, b->flags);)
	}
	if (b->flags & IFF_MUTE) {
	    DEB(printf(">> unmuting %s%d\n", ifp->if_name, ifp->if_unit);)
	    b->flags &= ~IFF_MUTE;
	}
    }
}

/**
 * reconfigure bridge.
 * This is also done every time we attach or detach an interface.
 * Main use is to make sure that we do not bridge on some old
 * (ejected) device. So, it would be really useful to have a
 * pointer to the modified device as an argument. Without it, we
 * have to scan all interfaces.
 */
static void
reconfigure_bridge(void)
{
    bridge_off();
    if (do_bridge) {
	if (if_index >= BDG_MAX_PORTS) {
	    printf("-- sorry too many interfaces (%d, max is %d),"
		" disabling bridging\n", if_index, BDG_MAX_PORTS);
	    do_bridge=0;
	    return;
	}
	parse_bdg_cfg();
	bridge_on();
    }
}

/* 256: with VLAN networks (init/lan_start.c) the list can pass 128 characters */
char bridge_cfg[256]; /* in BSS so initialized to all NULs */

/*
 * parse the config string, set IFF_USED, name and cluster_id
 * for all interfaces found.
 * The config string is a list of "if[:cluster]" with
 * a number of possible separators (see "sep"). In particular the
 * use of the space lets you set bridge_cfg with the output from
 * "ifconfig -l"
 */
static void
parse_bdg_cfg()
{
    char *p, *beg ;
    int l, cluster;
    static char *sep = ", \t";

    for (p = bridge_cfg; *p ; p++) {
	struct ifnet *ifp;
	int found = 0;
	char c;

	if (index(sep, *p))	/* skip separators */
	    continue ;
	/* names are lowercase and digits */
	for ( beg = p ; islower(*p) || isdigit(*p) ; p++ )
	    ;
	l = p - beg ;		/* length of name string */
	if (l == 0)		/* invalid name */
	    break ;
	if ( *p != ':' )	/* no ':', assume default cluster 1 */
	    cluster = 1 ;
	else			/* fetch cluster */
	    cluster = strtoul( p+1, &p, 10);
	c = *p;
	*p = '\0';
	/*
	 * now search in interface list for a matching name
	 */
	TAILQ_FOREACH(ifp, &ifnet, if_link) {
        char buf[IFNAMSIZ];
        snprintf(buf, sizeof(buf), "%s%d", ifp->if_name, ifp->if_unit);
        if (!strncmp(beg, buf, max(l, strlen(buf)))) {
		struct bdg_softc *b = &ifp2sc[ifp->if_index];
		if (ifp->if_type != IFT_ETHER && ifp->if_type != IFT_L2VLAN) {
		    printf("%s is not an ethernet, continue\n", buf);
		    continue;
		}
		if (b->flags & IFF_USED) {
		    printf("%s already used, skipping\n", buf);
		    break;
		}

		b->cluster = add_cluster(cluster, (struct arpcom *)ifp);
		b->flags |= IFF_USED ;
		if (!strcmp(ifp->if_name, "apcli"))
		    bdg_uplink = ifp ;
		sprintf(bdg_stats.s[ifp->if_index].name,
			"%s%d:%d", ifp->if_name, ifp->if_unit, cluster);
		DEB(printf("--++  found %s next c %d\n",
		    bdg_stats.s[ifp->if_index].name, c);)
		found = 1;
		break ;
	    }
	}
	if (!found)
	    printf("interface %s Not found in bridge\n", beg);
	*p = c;
	if (c == '\0')
	    break; /* no more */
    }
}


/*
 * handler for net.link.ether.bridge
 */
static int
sysctl_bdg(SYSCTL_HANDLER_ARGS)
{
    int error, oldval = do_bridge ;

    error = sysctl_handle_int(oidp, oidp->oid_arg1, oidp->oid_arg2, req);
    DEB( printf("called sysctl for bridge name %s arg2 %d val %d->%d\n",
	oidp->oid_name, oidp->oid_arg2,
	oldval, do_bridge); )

    if (oldval != do_bridge)
	reconfigure_bridge();
    return error ;
}

/*
 * handler for net.link.ether.bridge_cfg
 */
static int
sysctl_bdg_cfg(SYSCTL_HANDLER_ARGS)
{
    int error = 0 ;
    char old_cfg[1024] ;

    strcpy(old_cfg, bridge_cfg) ;

    error = sysctl_handle_string(oidp, bridge_cfg, oidp->oid_arg2, req);
    DEB(
	printf("called sysctl for bridge name %s arg2 %d err %d val %s->%s\n",
		oidp->oid_name, oidp->oid_arg2,
		error,
		old_cfg, bridge_cfg);
	)
    if (strcmp(old_cfg, bridge_cfg))
	reconfigure_bridge();
    return error ;
}

static int
sysctl_refresh(SYSCTL_HANDLER_ARGS)
{
    if (req->newptr)
	reconfigure_bridge();

    return 0;
}


SYSCTL_DECL(_net_link_ether);
SYSCTL_PROC(_net_link_ether, OID_AUTO, bridge_cfg, CTLTYPE_STRING|CTLFLAG_RW,
	    &bridge_cfg, sizeof(bridge_cfg), &sysctl_bdg_cfg, "A",
	    "Bridge configuration");

SYSCTL_PROC(_net_link_ether, OID_AUTO, bridge, CTLTYPE_INT|CTLFLAG_RW,
	    &do_bridge, 0, &sysctl_bdg, "I", "Bridging");

SYSCTL_INT(_net_link_ether, OID_AUTO, bridge_ipfw, CTLFLAG_RW,
	    &bdg_ipfw,0,"Pass bridged pkts through firewall");

SYSCTL_INT(_net_link_ether, OID_AUTO, bridge_ipf, CTLFLAG_RW,
	    &bdg_ipf, 0,"Pass bridged pkts through IPFilter");

SYSCTL_INT(_net_link_ether, OID_AUTO, bridge_hwassmask, CTLFLAG_RW,
	&bridge_hwassmask, 0,
	"Mask to apply to if_hwassist field for bridge interfaces");


/*
 * The follow macro declares a variable, and maps it to
 * a SYSCTL_INT entry with the same name.
 */
#define SY(parent, var, comment)			\
	static int var ;				\
	SYSCTL_INT(parent, OID_AUTO, var, CTLFLAG_RW, &(var), 0, comment);

int bdg_ipfw_drops;
SYSCTL_INT(_net_link_ether, OID_AUTO, bridge_ipfw_drop,
	CTLFLAG_RW, &bdg_ipfw_drops,0,"");

int bdg_ipfw_colls;
SYSCTL_INT(_net_link_ether, OID_AUTO, bridge_ipfw_collisions,
	CTLFLAG_RW, &bdg_ipfw_colls,0,"");

SYSCTL_PROC(_net_link_ether, OID_AUTO, bridge_refresh, CTLTYPE_INT|CTLFLAG_WR,
	    NULL, 0, &sysctl_refresh, "I", "iface refresh");

#if 1 /* diagnostic vars */

SY(_net_link_ether, verbose, "Be verbose");
SY(_net_link_ether, bdg_split_pkts, "Packets split in bdg_forward");

SY(_net_link_ether, bdg_thru, "Packets through bridge");

SY(_net_link_ether, bdg_copied, "Packets copied in bdg_forward");

SY(_net_link_ether, bdg_copy, "Force copy in bdg_forward");
SY(_net_link_ether, bdg_predict, "Correctly predicted header location");

SY(_net_link_ether, bdg_fw_avg, "Cycle counter avg");
SY(_net_link_ether, bdg_fw_ticks, "Cycle counter item");
SY(_net_link_ether, bdg_fw_count, "Cycle counter count");
#endif

SYSCTL_STRUCT(_net_link_ether, PF_BDG, bdgstats,
	CTLFLAG_RD, &bdg_stats , bdg_stats, "bridge statistics");

static int bdg_loops ;

/* for the status page: 1 while the cable and the uplink are on the same network */
int
bdg_cable_loop(void)
{
    return bdg_loop_recent > 0 ;
}

/* address of this device: a port of the cluster, or what the uplink uses for a client */
static int
bdg_own_mac(struct cluster_softc *c, const u_char *mac)
{
    int i ;

    for (i = 0; i < c->ports; i++)
	if (BDG_MATCH(c->my_macs[i].etheraddr, mac))
	    return 1 ;
    /* "one MAC per client": these addresses have the first 3 bytes of the uplink */
    return !bcmp(((struct arpcom *)bdg_uplink)->ac_enaddr, mac, 3) && lan_repeater_mac(mac) ;
}

/*
 * Broadcast or multicast received on the Ethernet port with the uplink in the
 * bridge: returns 1 if it is an echo to be dropped (own frame, port not
 * forwarded). Enough own frames stop the forwarding on the port.
 */
static int
bdg_own_echo(struct ifnet *ifp, struct ether_header *eh)
{
    struct cluster_softc *c = BDG_CLUSTER(ifp) ;
    int i, s ;

    if (c != BDG_CLUSTER(bdg_uplink) || !bdg_own_mac(c, eh->ether_shost))
	return 0 ;
    if (bdg_cut != NULL)
	return ifp == bdg_cut ;
    if (++bdg_own_seen < BDG_LOOP_FRAMES)
	return 0 ;
    bdg_own_seen = 0 ;
    if (!lan_uplink_connected())
	return 0 ;

    s = splimp();
    bdg_cut = ifp ;
    bdg_cut_left = BDG_LOOP_TICKS ;
    ifp2sc[ifp->if_index].flags |= IFF_CABLE_LOOP ;
    bdg_loop_report = bdg_loop_recent ? 1 : 2 ;
    bdg_loop_recent = 2*BDG_LOOP_TICKS ;
    /* the hosts of that network are reached through the uplink from now on */
    for (i = 0; i < HASH_SIZE; i++)
	if (c->ht[i].name == ifp) {
	    c->ht[i].name = NULL ;
	    c->ht[i].used = 0 ;
	}
    /* the loop also moved the Wi-Fi clients between ports: their ports are not to blame */
    bdg_loops = 0 ;
    bridge_on();
    splx(s);
    return 1 ;
}

/* every BDG_TIMEOUT */
static void
bdg_loop_tick(void)
{
    int s ;

    bdg_own_seen = 0 ;
    if (bdg_loop_recent > 0)
	bdg_loop_recent-- ;
    if (bdg_loop_report == 2)
	health_event("Ethernet cable on the same network as the Wi-Fi uplink: port not forwarded") ;
    else if (bdg_loop_report)
	printf("-- bridge: the cable is still on the network of the Wi-Fi uplink, port not forwarded for 60 s\n") ;
    bdg_loop_report = 0 ;
    if (bdg_cut != NULL && --bdg_cut_left <= 0) {
	s = splimp();
	if (bdg_cut != NULL)
	    ifp2sc[bdg_cut->if_index].flags &= ~IFF_CABLE_LOOP ;
	bdg_cut = NULL ;
	splx(s);
    }
}

/*
 * called periodically to flush entries etc.
 */
static void
bdg_timeout(void *dummy)
{
    static int slowtimer; /* in BSS so initialized to 0 */

    bdg_loop_tick() ;
    if (do_bridge) {
	static int age_index = 0 ; /* index of table position to age */
	int l = age_index + HASH_SIZE/4 ;
	int i, j;
	/*
	 * age entries in the forwarding table: the same quarter in every
	 * cluster (age_index used to run to the end in the first one only,
	 * so the others were never aged)
	 */
	if (l > HASH_SIZE)
	    l = HASH_SIZE ;

	for (i=0; i<n_clusters; i++) {
	    bdg_hash_table *bdg_table = clusters[i].ht;
	    for (j = age_index; j < l ; j++)
		if (bdg_table[j].used)
		    bdg_table[j].used = 0 ;
		else if (bdg_table[j].name) {
		    /* printf("xx flushing stale entry %d\n", j); */
		    bdg_table[j].name = NULL ;
		}
	}
	age_index = l ;
	if (age_index >= HASH_SIZE)
	    age_index = 0 ;

	if (--slowtimer <= 0 ) {
	    slowtimer = 5 ;

	    bridge_on() ; /* we just need unmute, really */
	    bdg_loops = 0 ;
	}
    }

    timeout(bdg_timeout, bdg_timeout_h, BDG_TIMEOUT);
}

/*
 * Find the right pkt destination:
 *	BDG_BCAST	is a broadcast
 *	BDG_MCAST	is a multicast
 *	BDG_LOCAL	is for a local address
 *	BDG_DROP	must be dropped
 *	other		ifp of the dest. interface (incl.self)
 *
 * We assume this is only called for interfaces for which bridging
 * is enabled, i.e. BDG_USED(ifp) is true.
 */
static __inline
struct ifnet *
bridge_dst_lookup(struct ether_header *eh, struct cluster_softc *c)
{
    struct ifnet *dst ;
    int index ;
    struct bdg_addr *p ;
    bdg_hash_table *bt;		/* pointer to entry in hash table */

    if (IS_ETHER_BROADCAST(eh->ether_dhost))
	return BDG_BCAST ;
    if (eh->ether_dhost[0] & 1)
	return BDG_MCAST ;
    /*
     * Lookup local addresses in case one matches.
     */
    for (index = c->ports, p = c->my_macs; index ; index--, p++ )
	if (BDG_MATCH(p->etheraddr, eh->ether_dhost) )
	    return BDG_LOCAL ;
    /*
     * Look for a possible destination in table (both slots of the address)
     */
    index= HASH_FN( eh->ether_dhost );
    bt = &(c->ht[index]);
    dst = bt->name;
    if ( dst && BDG_MATCH( bt->etheraddr, eh->ether_dhost) )
	return dst ;
    bt = &(c->ht[index ^ 1]);
    dst = bt->name;
    if ( dst && BDG_MATCH( bt->etheraddr, eh->ether_dhost) )
	return dst ;
    return BDG_UNKNOWN ;
}

/**
 * bridge_in() is invoked to perform bridging decision on input packets.
 *
 * On Input:
 *   eh		Ethernet header of the incoming packet.
 *   ifp	interface the packet is coming from.
 *
 * On Return: destination of packet, one of
 *   BDG_BCAST	broadcast
 *   BDG_MCAST  multicast
 *   BDG_LOCAL  is only for a local address (do not forward)
 *   BDG_DROP   drop the packet
 *   ifp	ifp of the destination interface.
 *
 * Forwarding is not done directly to give a chance to some drivers
 * to fetch more of the packet, or simply drop it completely.
 */
struct ifnet *
bridge_in(struct ifnet *ifp, struct ether_header *eh)
{
    int index;
    struct ifnet *dst , *old ;
    bdg_hash_table *bt;			/* location in hash table */
    int dropit ;

    if (bdg_uplink != NULL && ifp->if_name[0] == 'e' && (eh->ether_dhost[0] & 1) &&
	bdg_own_echo(ifp, eh))
	return BDG_DROP ;
    dropit = BDG_MUTED(ifp) ;
    if (dropit)		/* a muted port does not say where a host is */
	goto lookup ;

    /*
     * hash the source address: its entry is in one of its two slots; a new
     * address takes a free slot, else one not used since the last aging
     * pass, else the first one (collision: that address is learnt again)
     */
    index= HASH_FN(eh->ether_shost);
    bt = &(ifp2sc[ifp->if_index].cluster->ht[index]);
    if (!(bt->name && BDG_MATCH( eh->ether_shost, bt->etheraddr))) {
	bdg_hash_table *bt2 = &(ifp2sc[ifp->if_index].cluster->ht[index ^ 1]);
	if ((bt2->name && BDG_MATCH( eh->ether_shost, bt2->etheraddr)) ||
	    (bt->name && (!bt2->name || (bt->used && !bt2->used))))
	    bt = bt2 ;
    }
    bt->used = 1 ;
    old = bt->name ;

    if ( old ) { /* the entry is valid. */
	if (!BDG_MATCH( eh->ether_shost, bt->etheraddr) ) {
	    bdg_ipfw_colls++ ;
	    bt->name = NULL ;
	} else if (old != ifp) {
	    /*
	     * Found a loop. Either a machine has moved, or there
	     * is a misconfiguration/reconfiguration of the network.
	     * First, do not forward this packet!
	     * Record the relocation anyways; then, if loops persist,
	     * suspect a reconfiguration and disable forwarding
	     * from the old interface (never the uplink: the other one).
	     * A move to a Wi-Fi network is a phone that joined it: its first
	     * frame, often DHCP or ARP, goes through. In a real loop the
	     * address also moves back, and those moves count.
	     */
	    bt->name = ifp ; /* relocate address */
	    if (BDG_IS_RA(ifp))
		goto lookup ;
	    printf("-- loop (%d) %X:%X:%X:%X:%X:%X to %s%d from %s%d (%s)\n",
			bdg_loops, PRINT_MAC(eh->ether_shost),
			ifp->if_name, ifp->if_unit,
			old->if_name, old->if_unit,
			BDG_MUTED(old) ? "muted":"active");
	    dropit = 1 ;
	    if ( !BDG_MUTED(old) ) {
		if (++bdg_loops > 10) {
		    if (old != bdg_uplink)
			BDG_MUTE(old) ;
		    else
			BDG_MUTE(ifp) ;
		}
	    }
        }

        
    }

    /*
     * now write the source address into the table
     */
    if (bt->name == NULL) {
	DEB(printf("new addr %X:%X:%X:%X:%X:%X at %d for %s%d\n",
	    PRINT_MAC(eh->ether_shost), index, ifp->if_name, ifp->if_unit);)
	bcopy(eh->ether_shost, bt->etheraddr, 6);
	bt->name = ifp ;
    }

lookup:
    dst = bridge_dst_lookup(eh, ifp2sc[ifp->if_index].cluster);
    /*
     * bridge_dst_lookup can return the following values:
     *   BDG_BCAST, BDG_MCAST, BDG_LOCAL, BDG_UNKNOWN, BDG_DROP, ifp.
     * For muted interfaces, or when we detect a loop, the first 3 are
     * changed in BDG_LOCAL (we still listen to incoming traffic),
     * and others to BDG_DROP (no use for the local host).
     * Also, for incoming packets, ifp is changed to BDG_DROP if ifp == src.
     * These changes are not necessary for outgoing packets from ether_output().
     */
    BDG_STAT(ifp, BDG_IN);
    switch ((uintptr_t)dst) {
    case (uintptr_t)BDG_BCAST:
    case (uintptr_t)BDG_MCAST:
    case (uintptr_t)BDG_LOCAL:
    case (uintptr_t)BDG_UNKNOWN:
    case (uintptr_t)BDG_DROP:
	BDG_STAT(ifp, dst);
	break ;
    default :
	if (dst == ifp || dropit)
	    BDG_STAT(ifp, BDG_DROP);
	else
	    BDG_STAT(ifp, BDG_FORWARD);
	break ;
    }

    if ( dropit ) {
	if (dst == BDG_BCAST || dst == BDG_MCAST || dst == BDG_LOCAL)
	    dst = BDG_LOCAL ;
	else
	    dst = BDG_DROP ;
    } else {
	if (dst == ifp)
	    dst = BDG_DROP;
    }

    DEB(printf("bridge_in %X:%X:%X:%X:%X:%X -> %X:%X:%X:%X:%X:%X type 0x%04x dst %s%d\n",
	PRINT_MAC(eh->ether_shost),
	PRINT_MAC(eh->ether_dhost),
	ntohs(eh->ether_type),
	(dst <= BDG_FORWARD) ? bdg_dst_names[(int)dst] :
		dst->if_name,
	(dst <= BDG_FORWARD) ? 0 : dst->if_unit); )

    return dst ;
}

/*
 * Forward a packet to dst -- which can be a single interface or
 * an entire cluster. The src port and muted interfaces are excluded.
 *
 * If src == NULL, the pkt comes from ether_output, and dst is the real
 * interface the packet is originally sent to. In this case, we must forward
 * it to the whole cluster.
 * We never call bdg_forward from ether_output on interfaces which are
 * not part of a cluster.
 *
 * If possible (i.e. we can determine that the caller does not need
 * a copy), the packet is consumed here, and bdg_forward returns NULL.
 * Otherwise, a pointer to a copy of the packet is returned.
 *
 * XXX be careful with eh, it can be a pointer into *m
 */
#if 1
int fw_one_pass = 0;
#endif

/*
 * LV-WR01M: group frames from a port are not repeated with too many clusters in use (rules in
 * lvwr_mcgate.h); the protocols are looked at only above the lowest limit. The counters are for
 * the health log and the web page: all the frames held, and the vital ones among them.
 */
#include <lvwr_mcgate.h>
extern void net_cl_usage(unsigned int *used, unsigned int *total);	/* os/support.c */
unsigned long lvwr_mc_held, lvwr_mc_held_prio;

static int
bdg_mc_held(struct mbuf *m, const struct ether_header *eh)
{
	unsigned char b[LVWR_MC_PEEK];
	unsigned int used, total;
	int len, class;

	net_cl_usage(&used, &total);
	if (!lvwr_mc_refused(used, total, LVWR_MC_REST))
		return 0;
	len = min(m->m_pkthdr.len, LVWR_MC_PEEK);
	m_copydata(m, 0, len, (caddr_t)b);
	class = lvwr_mc_class(ntohs(eh->ether_type), b, len);
	if (!lvwr_mc_refused(used, total, class))
		return 0;
	lvwr_mc_held++;
	if (class == LVWR_MC_VITAL)
		lvwr_mc_held_prio++;
	return 1;
}

/*
 * Speed limit per Wi-Fi client (SYS_RATE_DOWN / SYS_RATE_UP, page: Network > Wi-Fi clients).
 * The token bucket is in lvwr_ratelimit.h, shared with the Wi-Fi networks in NAT mode
 * (if_ethersubr.c). Here: towards the client when the bridge forwards a unicast frame to a raN
 * interface (destination address), from the client when the frame came from raN (source address).
 * When the device routes for a bridged raN, its frames to and from the device are counted too:
 * to the client here (frames from ether_output), from it in ether_demux (lvwr_rl_nat_drop).
 */
extern unsigned long long cyg_current_time(void);
extern void cyg_scheduler_lock(void);
extern void cyg_scheduler_unlock(void);
#define LVWR_RL_LOCK()		cyg_scheduler_lock()
#define LVWR_RL_UNLOCK()	cyg_scheduler_unlock()
#include <lvwr_ratelimit.h>
#include <cfg_def.h>
#include <cfg_id.h>
extern struct ifnet *net_extra_port_ra;	/* if_ethersubr.c */

static int rl_router;			/* router modes: the device routes for the LAN bridge */

/* the device routes for this bridged interface: router modes, or the Wi-Fi network that
 * shares a routed network with the Ethernet port */
static int
rl_routed(struct ifnet *ifp)
{
	return rl_router || ifp == net_extra_port_ra;
}

/* limits in Mbps (0 = off); the counters start again */
void
bdg_ratelimit_set(u_int down_mbps, u_int up_mbps)
{
	int opmode = 0, apcli = 0;

	CFG_get(CFG_SYS_OPMODE, &opmode);
	CFG_get(CFG_WLN_ApCliEnable, &apcli);
	/* opmode 2 without a Wi-Fi uplink is a node of the upstream network, as opmode 3 */
	rl_router = opmode == 1 || (opmode == 2 && apcli);
	lvwr_rl_set(down_mbps, up_mbps);
}

/* frames dropped for a client towards it and from it; 0 if the client is known */
int
bdg_ratelimit_drops(const u_char *mac, u_long *down, u_long *up)
{
	return lvwr_rl_drops_get(mac, down, up);
}

/* interface of a Wi-Fi network of the device (ra0..ra6, not apcli0 or eth) */
static int
rl_is_wifi(struct ifnet *ifp)
{
	return lvwr_rl_name_is_wifi(ifp ? ifp->if_name : NULL);
}

/* 1 if the frame goes over the client's limit and has to be dropped */
static int
bdg_ratelimit_drop(struct ifnet *src, struct ifnet *dst, struct ether_header *eh, int len)
{
	int dir;
	const u_char *mac;

	if (!(lvwr_rl_rate[0] | lvwr_rl_rate[1]))	/* no limit set (the default): nothing to do */
		return 0;
	/* from ether_output (src == NULL): a node of the upstream network does not limit its own frames */
	if (src == NULL && !rl_routed(dst))
		return 0;
	if (rl_is_wifi(dst)) {
		dir = 0;
		mac = eh->ether_dhost;
	} else if (rl_is_wifi(src)) {
		dir = 1;
		mac = eh->ether_shost;
	} else
		return 0;
	return lvwr_rl_account(mac, dir, len, (u_long)cyg_current_time());
}

/*
 * Called from if_ethersubr.c for the frames bdg_forward does not count: Wi-Fi networks in NAT
 * mode (not in the bridge), fast path NAT included, and the unicast frames for the device from
 * a bridged network it routes for: dir 0 = towards the client (mac = destination
 * address, ether_output_frame), 1 = from it (mac = source address, ether_input). len without the
 * Ethernet header, as in bdg_forward. 1 = drop the frame; the caller frees it.
 */
int
lvwr_rl_nat_drop(struct ifnet *ifp, const u_char *mac, int dir, int len)
{
	if (!lvwr_rl_rate[dir])			/* limit off (the default): one test */
		return 0;
	return lvwr_rl_nat(ifp->if_name, do_bridge && BDG_USED(ifp) && !rl_routed(ifp), mac, dir, len,
	    (u_long)cyg_current_time());
}

struct mbuf *
bdg_forward(struct mbuf *m0, struct ether_header *const eh, struct ifnet *dst)
{
    struct ifnet *src;
    struct ifnet *ifp, *last;
    int shared = bdg_copy ; /* someone else is using the mbuf */
    int once = 0;      /* loop only once */
    int skip = IFF_MUTE|IFF_CABLE_LOOP; /* ports not used for this packet */
    struct ifnet *real_dst = dst ; /* real dst from ether_output */
    struct ip_fw_args args;
    int s, error;
#ifdef ALTQ
    struct altq_pktattr pktattr;
#endif

    /*
     * XXX eh is usually a pointer within the mbuf (some ethernet drivers
     * do that), so we better copy it before doing anything with the mbuf,
     * or we might corrupt the header.
     */
    struct ether_header save_eh = *eh ;

	memset(&args,0,sizeof(args));
    src = m0->m_pkthdr.rcvif;
    if (src == NULL)			/* packet from ether_output */
	dst = bridge_dst_lookup(eh, ifp2sc[real_dst->if_index].cluster);
    /* the device still answers a PC on a port with a cable loop: its own unicast
     * frames do not go round (broadcasts would come back through the uplink) */
    if (src == NULL && dst != BDG_BCAST && dst != BDG_MCAST)
	skip = IFF_MUTE ;

    if (dst == BDG_DROP) { /* this should not happen */
	printf("xx bdg_forward for BDG_DROP\n");
	m_freem(m0);
	return NULL;
    }
    if (dst == BDG_LOCAL) { /* this should not happen as well */
	printf("xx ouch, bdg_forward for local pkt\n");
	return m0;
    }
    if (dst == BDG_BCAST || dst == BDG_MCAST || dst == BDG_UNKNOWN) {
	ifp = TAILQ_FIRST(&ifnet) ; /* scan all ports */
	once = 0 ;
	if (dst != BDG_UNKNOWN) /* need a copy for the local stack */
	    shared = 1 ;
    } else {
	ifp = dst ;
	once = 1 ;
    }
    if ( (uintptr_t)(ifp) <= (u_int)BDG_FORWARD )
	panic("bdg_forward: bad dst");

    /* speed limit per Wi-Fi client: unicast frames between interfaces only */
    if (once && bdg_ratelimit_drop(src, dst, &save_eh, m0->m_pkthdr.len)) {
	if (shared)
	    return m0 ;	/* the caller still owns the packet */
	m_freem(m0);
	return NULL ;
    }

    /*
     * Do filtering in a very similar way to what is done in ip_output.
     * Only if firewall is loaded, enabled, and the packet is not
     * from ether_output() (src==NULL, or we would filter it twice).
     * Additional restrictions may apply e.g. non-IP, short packets,
     * and pkts already gone through a pipe.
     */
    if (src != NULL && (
	(fr_checkp != NULL && bdg_ipf != 0) ||
	(IPFW_LOADED && bdg_ipfw != 0))) {

	int i;

	if (args.rule != NULL && fw_one_pass)
	    goto forward; /* packet already partially processed */
	/*
	 * i need some amt of data to be contiguous, and in case others need
	 * the packet (shared==1) also better be in the first mbuf.
	 */
	i = min(m0->m_pkthdr.len, max_protohdr) ;
	if ( shared || m0->m_len < i) {
	    m0 = m_pullup(m0, i) ;
	    if (m0 == NULL) {
		printf("-- bdg: pullup failed.\n") ;
		return NULL ;
	    }
	}

	/*
	 * IP Filter hook.
	 */
	if (fr_checkp != NULL && bdg_ipf &&
	    m0->m_pkthdr.len >= sizeof(struct ip) &&
	    ntohs(save_eh.ether_type) == ETHERTYPE_IP) {
	    /*
	     * before calling the firewall, swap fields the same as IP does.
	     * here we assume the pkt is an IP one and the header is contiguous
	     */
	    struct ip *ip = mtod(m0, struct ip *);

	    ip->ip_len = ntohs(ip->ip_len);
	    ip->ip_off = ntohs(ip->ip_off);

	    if ((*fr_checkp)(ip, ip->ip_hl << 2, src, 0, &m0) || m0 == NULL)
		return m0;

	    /*
	     * If we get here, the firewall has passed the pkt, but the mbuf
	     * pointer might have changed. Restore ip and the fields ntohs()'d.
	     */
	    ip = mtod(m0, struct ip *);
	    ip->ip_len = htons(ip->ip_len);
	    ip->ip_off = htons(ip->ip_off);
	}

	/*
	 * Prepare arguments and call the firewall.
	 */
	if (!IPFW_LOADED || bdg_ipfw == 0)
	    goto forward;	/* not using ipfw, accept the packet */

	/*
	 * XXX The following code is very similar to the one in
	 * if_ethersubr.c:ether_ipfw_chk()
	 */
	args.m = m0;		/* the packet we are looking at		*/
	args.oif = NULL;	/* this is an input packet		*/
	args.divert_rule = 0;	/* we do not support divert yet		*/
	args.next_hop = NULL;	/* we do not support forward yet	*/
	args.eh = &save_eh;	/* MAC header for bridged/MAC packets	*/
	i = ip_fw_chk_ptr(&args);
	m0 = args.m;		/* in case the firewall used the mbuf	*/

	if ( (i & IP_FW_PORT_DENY_FLAG) || m0 == NULL) /* drop */
	    return m0 ;

	if (i == 0) /* a PASS rule.  */
	    goto forward ;
	/*
	 * XXX at some point, add support for divert/forward actions.
	 * If none of the above matches, we have to drop the packet.
	 */
	bdg_ipfw_drops++ ;
	return m0 ;
    }
forward:        
    /*
     * Again, bring up the headers in case of shared bufs to avoid
     * corruptions in the future.
     */
    if ( shared ) {
	int i = min(m0->m_pkthdr.len, max_protohdr) ;

	m0 = m_pullup(m0, i) ;
	if (m0 == NULL)
	    return NULL ;
    }
    /*
     * now real_dst is used to determine the cluster where to forward.
     * For packets coming from ether_input, this is the one of the 'src'
     * interface, whereas for locally generated packets (src==NULL) it
     * is the cluster of the original destination interface, which
     * was already saved into real_dst.
     */
    if (src != NULL)
	real_dst = src ;

    /* no copies to the ports: the local stack still gets the packet, as at the end */
    if (src != NULL && (dst == BDG_BCAST || dst == BDG_MCAST) && bdg_mc_held(m0, &save_eh))
	ifp = NULL ;

    last = NULL;
    for (;;) {
	if (last) { /* need to forward packet leftover from previous loop */
	    struct mbuf *m ;
	    if (shared == 0 && once ) { /* no need to copy */
		m = m0 ;
		m0 = NULL ; /* original is gone */
	    } else {
		m = m_copypacket(m0, M_DONTWAIT);
		if (m == NULL) {
		    printf("bdg_forward: sorry, m_copypacket failed!\n");
		    return m0 ; /* the original is still there... */
		}
	    }
	    /*
	     * Add header (optimized for the common case of eh pointing
	     * already into the mbuf) and execute last part of ether_output:
	     * queue pkt and start output if interface not yet active.
	     */
	    if ( (void *)(eh + 1) == (void *)m->m_data) {
		m->m_data -= ETHER_HDR_LEN ;
		m->m_len += ETHER_HDR_LEN ;
		m->m_pkthdr.len += ETHER_HDR_LEN ;
		bdg_predict++;
	    } else {
		M_PREPEND(m, ETHER_HDR_LEN, M_DONTWAIT);
		if (!m && verbose)
		    printf("M_PREPEND failed\n");
		if (m == NULL)
		    return m0;
		bcopy(&save_eh, mtod(m, struct ether_header *), ETHER_HDR_LEN);
	    }

#ifdef ALTQ
	    if (ALTQ_IS_ENABLED(&last->if_snd))
		altq_etherclassify(&last->if_snd, m, &pktattr);
#endif
	    s = splimp();
	    /*
	    * Queue message on interface, and start output if interface
	    * not yet active.
	    */
#ifdef ALTQ
	    IFQ_ENQUEUE(&last->if_snd, m, &pktattr, error);
#else
	    IFQ_ENQUEUE(&last->if_snd, m, error);           
#endif
	    if (error == 0) {
        	last->if_obytes += m->m_pkthdr.len;
        	if (m->m_flags & M_MCAST)
        		last->if_omcasts++;
        	if ((last->if_flags & IFF_OACTIVE) == 0)
        		(*last->if_start)(last);//(ifp);

        	//eth_drv_tickle_devices(); //Add by Eddy
	    }
	    splx(s);                        

	    BDG_STAT(last, BDG_OUT);
	    last = NULL ;
	    if (once)
		break ;
	}
        
	if (ifp == NULL)
	    break ;
	/*
	 * If the interface is used for bridging, not muted, not full,
	 * up and running, is not the source interface, and belongs to
	 * the same cluster as the 'real_dst', then send here.
	 */
	if ( BDG_USED(ifp) && !(ifp2sc[ifp->if_index].flags & skip) && !IF_QFULL(&ifp->if_snd)  &&
	     (ifp->if_flags & (IFF_UP|IFF_RUNNING)) == (IFF_UP|IFF_RUNNING) &&
	     ifp != src && BDG_SAMECLUSTER(ifp, real_dst) )
	    last = ifp ;
	ifp = TAILQ_NEXT(ifp, if_link) ;
	if (ifp == NULL)
	    once = 1 ;
    }

    if (shared) { /* for BDG_BCAST &  BDG_MCAST, Add by Eddy */		
        m0->m_pkthdr.rcvif = TAILQ_FIRST(&ifnet) ;
    }

    return m0 ;
}

/*
 * initialization of bridge code.
 */
int
bdginit(void)
{
    printf("BRIDGE 020214 loaded\n");

    ifp2sc = malloc(BDG_MAX_PORTS * sizeof(struct bdg_softc),
		M_IFADDR, M_WAITOK | M_ZERO );

    if (ifp2sc == NULL)
	return ENOMEM ;

    n_clusters = 0;
    clusters = NULL;
    do_bridge=0;

    bzero(&ifp2sc[0], BDG_MAX_PORTS * sizeof(struct bdg_softc));
    bzero(&bdg_stats, sizeof(bdg_stats) );
    bdg_timeout(0);

    return 0 ;
}

int BRG_start(int cmd)
{
        if (strcmp(bridge_cfg, "") == 0)
                return -1;

        switch (cmd)
        {
        case 0:
                do_bridge = 0;
                bridge_off();
		break;
		
	case 2:
                reconfigure_bridge();
		break;

	case 1:
	default:
                parse_bdg_cfg();
                bridge_on();                
                do_bridge = 1;
        }

        return 0;
}

void BRG_show()
{
	struct cluster_softc *c = NULL;
	struct ifnet *ifp;
	bdg_hash_table bt;
	int i, j, s;

	diag_printf("-----------------------------------------\n");	
	for (i = 0; i < n_clusters ; i++) {
		c = clusters + i;
		diag_printf("Bridge Id: %d\n", c->cluster_id);

		for (j = 0; j < c->ports ; j++) {
			TAILQ_FOREACH(ifp, &ifnet, if_link) {
				struct arpcom *ac = (struct arpcom *) ifp;
				if (BDG_MATCH(ac->ac_enaddr, &(c->my_macs[j])) ) {
					struct bdg_softc *b = &ifp2sc[ifp->if_index];
					diag_printf("  %s%d: if_flags=0x%x bdg_flags=0x%x\n", ifp->if_name, ifp->if_unit, ifp->if_flags, b->flags);
					break;
				}
			}
		}
		diag_printf("(max cache: %d, timeout: %d)\n", HASH_SIZE, BDG_TIMEOUT);
		for (j = 0; j < HASH_SIZE ; j++) {
			/* a copy: the entry may be aged out (name = NULL) between the check and the use */
			s = splimp();
			bt = c->ht[j];
			splx(s);
			if (bt.name)
				diag_printf("\t%02X:%02X:%02X:%02X:%02X:%02X\t%s%d\n",PRINT_MAC(bt.etheraddr),bt.name->if_name,bt.name->if_unit);
		}
		
	}
	diag_printf("-----------------------------------------\n");	
}


