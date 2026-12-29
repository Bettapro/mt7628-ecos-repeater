//==========================================================================
//
//      src/sys/net/if_ethersubr.c
//
//==========================================================================
// ####BSDCOPYRIGHTBEGIN####                                    
// -------------------------------------------                  
// This file is part of eCos, the Embedded Configurable Operating System.
//
// Portions of this software may have been derived from FreeBSD 
// or other sources, and if so are covered by the appropriate copyright
// and license included herein.                                 
//
// Portions created by the Free Software Foundation are         
// Copyright (C) 2002 Free Software Foundation, Inc.            
// -------------------------------------------                  
// ####BSDCOPYRIGHTEND####                                      
//==========================================================================

/*
 * Copyright (c) 1982, 1989, 1993
 *	The Regents of the University of California.  All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. All advertising materials mentioning features or use of this software
 *    must display the following acknowledgement:
 *	This product includes software developed by the University of
 *	California, Berkeley and its contributors.
 * 4. Neither the name of the University nor the names of its contributors
 *    may be used to endorse or promote products derived from this software
 *    without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE REGENTS AND CONTRIBUTORS ``AS IS'' AND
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
 *	@(#)if_ethersubr.c	8.1 (Berkeley) 6/10/93
 * $FreeBSD: src/sys/net/if_ethersubr.c,v 1.70.2.17 2001/08/01 00:47:49 fenner Exp $
 */

#include <sys/param.h>
#include <sys/malloc.h>
#include <sys/mbuf.h>
#include <sys/socket.h>
#include <sys/sockio.h>
#include <sys/sysctl.h>

#include <net/if.h>
#include <net/netisr.h>
#include <net/route.h>
#include <net/if_dl.h>
#include <net/if_types.h>
#include <net/ethernet.h>

#if defined(INET) || defined(INET6)
#include <netinet/in.h>
#include <netinet/in_var.h>
#include <netinet/if_ether.h>
#endif
#include <netinet/in_systm.h>	/* struct ip: traffic rules of bridged networks */
#include <netinet/ip.h>
#ifdef INET6
#include <netinet6/nd6.h>
#endif

#ifdef IPX
#include <netipx/ipx.h>
#include <netipx/ipx_if.h>
int (*ef_inputp)(struct ifnet*, struct ether_header *eh, struct mbuf *m);
int (*ef_outputp)(struct ifnet *ifp, struct mbuf **mp,
		struct sockaddr *dst, short *tp, int *hlen);
#endif

#ifdef NS
#include <netns/ns.h>
#include <netns/ns_if.h>
ushort ns_nettype;
int ether_outputdebug = 0;
int ether_inputdebug = 0;
#endif

#ifdef NETATALK
#include <netatalk/at.h>
#include <netatalk/at_var.h>
#include <netatalk/at_extern.h>

#define llc_snap_org_code llc_un.type_snap.org_code
#define llc_snap_ether_type llc_un.type_snap.ether_type

extern u_char	at_org_code[3];
extern u_char	aarp_org_code[3];
#endif /* NETATALK */


#ifdef BRIDGE
#include <net/bridge.h>
#endif

#define NVLAN 0
#if NVLAN > 0
#include <net/if_vlan_var.h>
#endif /* NVLAN > 0 */

#include <lib_packet.h> //Add by Eddy

#ifdef RALINK_ATE_SUPPORT
	extern bool ralink_ate_enable;
#endif // RALINK_ATE_SUPPORT //
#ifdef RALINK_1X_SUPPORT
	extern unsigned char dot1x_bss_mask;
#endif // RALINK_1X_SUPPORT //

/* netgraph node hooks for ng_ether(4) */
void	(*ng_ether_input_p)(struct ifnet *ifp,
		struct mbuf **mp, struct ether_header *eh);
void	(*ng_ether_input_orphan_p)(struct ifnet *ifp,
		struct mbuf *m, struct ether_header *eh);
int	(*ng_ether_output_p)(struct ifnet *ifp, struct mbuf **mp);
void	(*ng_ether_attach_p)(struct ifnet *ifp);
void	(*ng_ether_detach_p)(struct ifnet *ifp);

static	int ether_resolvemulti __P((struct ifnet *, struct sockaddr **,
				    struct sockaddr *));
u_char	etherbroadcastaddr[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
#define senderr(e) do { error = (e); goto bad;} while (0)
#define IFP2AC(IFP) ((struct arpcom *)IFP)

int (*ip_fastpath)() = NULL; //Added by Eddy
extern int lvwr_rl_nat_drop(struct ifnet *, const u_char *, int, int);	/* bridge.c */

#ifdef CONFIG_QOS
	int (*qos_tfq)() = NULL;
#endif


#ifdef RALINK_LLTD_SUPPORT
extern struct	ifqueue lltdintrq ;
#endif  RALINK_LLTD_SUPPORT 

/*
 * Ethernet output routine.
 * Encapsulate a packet of type family for the local net.
 * Use trailer local net encapsulation if enough data in first
 * packet leaves a multiple of 512 bytes of data in remainder.
 * Assumes that ifp is actually pointer to arpcom structure.
 */
int
ether_output(ifp, m, dst, rt0)
	register struct ifnet *ifp;
	struct mbuf *m;
	struct sockaddr *dst;
	struct rtentry *rt0;
{
	short type;
	int error = 0, hdrcmplt = 0;
 	u_char esrc[6], edst[6];
	register struct rtentry *rt;
	register struct ether_header *eh;
	int off, loop_copy = 0;
	int hlen;	/* link layer header lenght */
	struct arpcom *ac = IFP2AC(ifp);

	if ((ifp->if_flags & (IFF_UP|IFF_RUNNING)) != (IFF_UP|IFF_RUNNING))
		senderr(ENETDOWN);
	rt = rt0;
	if (rt) {
		if ((rt->rt_flags & RTF_UP) == 0) {
			rt0 = rt = rtalloc1(dst, 1, 0UL);
			if (rt0)
				rt->rt_refcnt--;
			else
				senderr(EHOSTUNREACH);
		}
		if (rt->rt_flags & RTF_GATEWAY) {
			if (rt->rt_gwroute == 0)
				goto lookup;
			if (((rt = rt->rt_gwroute)->rt_flags & RTF_UP) == 0) {
				rtfree(rt); rt = rt0;
			lookup: rt->rt_gwroute = rtalloc1(rt->rt_gateway, 1,
							  0UL);
				if ((rt = rt->rt_gwroute) == 0)
					senderr(EHOSTUNREACH);
			}
		}
		if (rt->rt_flags & RTF_REJECT)
			if (rt->rt_rmx.rmx_expire == 0 ||
			    time_second < rt->rt_rmx.rmx_expire)
				senderr(rt == rt0 ? EHOSTDOWN : EHOSTUNREACH);
	}
	hlen = ETHER_HDR_LEN;
	switch (dst->sa_family) {
#ifdef INET
	case AF_INET:
		if (!arpresolve(ac, rt, m, dst, edst, rt0))
			return (0);	/* if not yet resolved */
		off = m->m_pkthdr.len - m->m_len;
		type = htons(ETHERTYPE_IP);
		break;
#endif
#ifdef INET6
	case AF_INET6:
		if (!nd6_storelladdr(&ac->ac_if, rt, m, dst, (u_char *)edst)) {
			/* Something bad happened */
			return(0);
		}
		off = m->m_pkthdr.len - m->m_len;
		type = htons(ETHERTYPE_IPV6);
		break;
#endif
#ifdef IPX
	case AF_IPX:
		if (ef_outputp) {
		    error = ef_outputp(ifp, &m, dst, &type, &hlen);
		    if (error)
			goto bad;
		} else
		    type = htons(ETHERTYPE_IPX);
 		bcopy((caddr_t)&(((struct sockaddr_ipx *)dst)->sipx_addr.x_host),
		    (caddr_t)edst, sizeof (edst));
		break;
#endif
#ifdef NETATALK
	case AF_APPLETALK:
	  {
	    struct at_ifaddr *aa;

	    if ((aa = at_ifawithnet((struct sockaddr_at *)dst)) == NULL) {
		    goto bad;
	    }
	    if (!aarpresolve(ac, m, (struct sockaddr_at *)dst, edst))
		    return (0);
	    /*
	     * In the phase 2 case, need to prepend an mbuf for the llc header.
	     * Since we must preserve the value of m, which is passed to us by
	     * value, we m_copy() the first mbuf, and use it for our llc header.
	     */
	    if ( aa->aa_flags & AFA_PHASE2 ) {
		struct llc llc;

		M_PREPEND(m, sizeof(struct llc), M_WAIT);
		llc.llc_dsap = llc.llc_ssap = LLC_SNAP_LSAP;
		llc.llc_control = LLC_UI;
		bcopy(at_org_code, llc.llc_snap_org_code, sizeof(at_org_code));
		llc.llc_snap_ether_type = htons( ETHERTYPE_AT );
		bcopy(&llc, mtod(m, caddr_t), sizeof(struct llc));
		type = htons(m->m_pkthdr.len);
		hlen = sizeof(struct llc) + ETHER_HDR_LEN;
	    } else {
		type = htons(ETHERTYPE_AT);
	    }
	    break;
	  }
#endif /* NETATALK */
#ifdef NS
	case AF_NS:
		switch(ns_nettype){
		default:
		case 0x8137: /* Novell Ethernet_II Ethernet TYPE II */
			type = 0x8137;
			break;
		case 0x0: /* Novell 802.3 */
			type = htons( m->m_pkthdr.len);
			break;
		case 0xe0e0: /* Novell 802.2 and Token-Ring */
			M_PREPEND(m, 3, M_WAIT);
			type = htons( m->m_pkthdr.len);
			cp = mtod(m, u_char *);
			*cp++ = 0xE0;
			*cp++ = 0xE0;
			*cp++ = 0x03;
			break;
		}
 		bcopy((caddr_t)&(((struct sockaddr_ns *)dst)->sns_addr.x_host),
		    (caddr_t)edst, sizeof (edst));
		/*
		 * XXX if ns_thishost is the same as the node's ethernet
		 * address then just the default code will catch this anyhow.
		 * So I'm not sure if this next clause should be here at all?
		 * [JRE]
		 */
		if (!bcmp((caddr_t)edst, (caddr_t)&ns_thishost, sizeof(edst))){
			m->m_pkthdr.rcvif = ifp;
			schednetisr(NETISR_NS);
			inq = &nsintrq;
			s = splimp();
			if (IF_QFULL(inq)) {
				IF_DROP(inq);
				m_freem(m);
			} else
				IF_ENQUEUE(inq, m);
			splx(s);
			return (error);
		}
		if (!bcmp((caddr_t)edst, (caddr_t)&ns_broadhost, sizeof(edst))){
			m->m_flags |= M_BCAST;
		}
		break;
#endif /* NS */

	case pseudo_AF_HDRCMPLT:
		hdrcmplt = 1;
		eh = (struct ether_header *)dst->sa_data;
		(void)memcpy(esrc, eh->ether_shost, sizeof (esrc));
		/* FALLTHROUGH */

	case AF_UNSPEC:
		loop_copy = -1; /* if this is for us, don't do it */
		eh = (struct ether_header *)dst->sa_data;
 		(void)memcpy(edst, eh->ether_dhost, sizeof (edst));
		type = eh->ether_type;
		break;

	default:
		printf("%s%d: can't handle af%d\n", ifp->if_name, ifp->if_unit,
			dst->sa_family);
		senderr(EAFNOSUPPORT);
	}

	/*
	 * Add local net header.  If no space in first mbuf,
	 * allocate another.
	 */
	M_PREPEND(m, sizeof (struct ether_header), M_DONTWAIT);
	if (m == 0)
		senderr(ENOBUFS);
	eh = mtod(m, struct ether_header *);
	(void)memcpy(&eh->ether_type, &type,
		sizeof(eh->ether_type));
 	(void)memcpy(eh->ether_dhost, edst, sizeof (edst));
	if (hdrcmplt)
		(void)memcpy(eh->ether_shost, esrc,
			sizeof(eh->ether_shost));
	else
		(void)memcpy(eh->ether_shost, ac->ac_enaddr,
			sizeof(eh->ether_shost));

	/*
	 * If a simplex interface, and the packet is being sent to our
	 * Ethernet address or a broadcast address, loopback a copy.
	 * XXX To make a simplex device behave exactly like a duplex
	 * device, we should copy in the case of sending to our own
	 * ethernet address (thus letting the original actually appear
	 * on the wire). However, we don't do that here for security
	 * reasons and compatibility with the original behavior.
	 */
	if ((ifp->if_flags & IFF_SIMPLEX) && (loop_copy != -1)) {
		if ((m->m_flags & M_BCAST) || (loop_copy > 0)) {
			struct mbuf *n = m_copy(m, 0, (int)M_COPYALL);
            
            if ( n == 0 ) {
                error = 0;
                goto bad;
            }

			(void) if_simloop(ifp, n, dst->sa_family, hlen);
		} else if (bcmp(eh->ether_dhost,
		    eh->ether_shost, ETHER_ADDR_LEN) == 0) {
			(void) if_simloop(ifp, m, dst->sa_family, hlen);
			return (0);	/* XXX */
		}
	}

	/* Handle ng_ether(4) processing, if any */
	if (ng_ether_output_p != NULL) {
		if ((error = (*ng_ether_output_p)(ifp, &m)) != 0) {
bad:			if (m != NULL)
				m_freem(m);
			return (error);
		}
		if (m == NULL)
			return (0);
	}

	/* Continue with link-layer output */
	return ether_output_frame(ifp, m);
}

/*
 * Ethernet link layer output routine to send a raw frame to the device.
 *
 * This assumes that the 14 byte Ethernet header is present and contiguous
 * in the first mbuf (if BRIDGE'ing).
 */
int
ether_output_frame(ifp, m)
	struct ifnet *ifp;
	struct mbuf *m;
{
	int s, len, error = 0;
	short mflags;
#ifdef ALTQ
	struct altq_pktattr pktattr;
#endif

#ifdef BRIDGE
	if (do_bridge && BDG_USED(ifp) ) {
		struct ether_header *eh; /* a ptr suffices */

		m->m_pkthdr.rcvif = NULL;
		eh = mtod(m, struct ether_header *);
		m_adj(m, ETHER_HDR_LEN);

		m = bdg_forward(m, eh, ifp);
                
		if (m != NULL)
			m_freem(m);
                
		return (0);
	}
	/* LV-WR01M: speed limit per client of a Wi-Fi network in NAT mode (not in the bridge),
	 * towards the client; also covers the fast path NAT, which sends through if_output */
	if (!(do_bridge && BDG_USED(ifp)) && m->m_len >= ETHER_HDR_LEN &&
	    lvwr_rl_nat_drop(ifp, mtod(m, struct ether_header *)->ether_dhost, 0,
	    m->m_pkthdr.len - ETHER_HDR_LEN)) {
		m_freem(m);
		return (0);
	}
#endif
#ifdef ALTQ
	if (ALTQ_IS_ENABLED(&ifp->if_snd))
		altq_etherclassify(&ifp->if_snd, m, &pktattr);
#endif
	mflags = m->m_flags;
	len = m->m_pkthdr.len;
	s = splimp();
	/*
	 * Queue message on interface, and start output if interface
	 * not yet active.
	 */
#ifdef ALTQ
	IFQ_ENQUEUE(&ifp->if_snd, m, &pktattr, error);
#else
	IFQ_ENQUEUE(&ifp->if_snd, m, error);
#endif
	if (error) {
		/* mbuf is already freed */
		splx(s);
		return (error);
	}
	ifp->if_obytes += len;
	if (mflags & M_MCAST)
		ifp->if_omcasts++;
	if ((ifp->if_flags & IFF_OACTIVE) == 0)
		(*ifp->if_start)(ifp);
	splx(s);
	return (error);
}
	
#ifdef CONFIG_SNIFFER_DAEMON
extern int sniffer_debug_level; 
#endif

/*
 * Process a received Ethernet packet;
 * the packet is in the mbuf chain m without
 * the ether header, which is provided separately.
 *
 * First we perform any link layer operations, then continue
 * to the upper layers with ether_demux().
 */
/* set by init/net_extra.c: the Ethernet port while it is in a routed network */
struct ifnet *net_extra_port;
/* the Wi-Fi interface of that network (bridged with the port in its own cluster) */
struct ifnet *net_extra_port_ra;

/*
 * Traffic rules for networks bridged into the LAN (router modes, init/fw_rules.c):
 * frames for the device itself (to it, or routed by it to the Internet or another
 * network) get the first interface as receiving interface below, so a rule "on raN"
 * would never see them. For the raN listed here (bridged networks with an active rule)
 * the IP packet goes through the IP filter first with its real interface, inbound.
 * Frames between ports of the bridge never come here: as on OpenWrt, traffic inside a
 * bridge is not filtered. The IP layer filters the packet again with the LAN interface
 * (the network 1 rules, as before).
 */
struct ifnet *fw_bridged_if[8];		/* by network 1..7, 0: not filtered */

/* Interfaces of the VLAN networks (init/lan_start.c): their bridge cluster is plain
 * layer 2 between the SSID and the tagged port, the device takes no frame from it (no
 * address there: its LAN address would answer ARP from any cluster otherwise). */
static struct ifnet *net_l2only_if[16];
void net_l2only_add(const char *ifname)
{
	extern struct ifnet *ifunit(const char *name);
	struct ifnet *ifp = ifunit(ifname);
	int i;
	if (ifp == NULL)
		return;
	for (i = 0; i < 16; i++)
		if (net_l2only_if[i] == ifp || net_l2only_if[i] == NULL) {
			net_l2only_if[i] = ifp;
			return;
		}
}
static __inline int net_l2only(struct ifnet *ifp)
{
	int i;
	for (i = 0; i < 16 && net_l2only_if[i]; i++)
		if (net_l2only_if[i] == ifp)
			return 1;
	return 0;
}
extern int (*fr_checkp)(struct ip *, int, struct ifnet *, int, struct mbuf **);

static __inline int
fw_bridged_if_listed(struct ifnet *ifp)
{
	int i;
	for (i = 1; i < 8; i++)
		if (fw_bridged_if[i] == ifp)
			return 1;
	return 0;
}

static __inline int
ether_type_ip(const struct ether_header *eh)
{
	return eh->ether_type == htons(ETHERTYPE_IP);
}

/* 1: the packet was dropped by a rule (or lost), *mp is gone; 0: go on with *mp */
static int
fw_bridged_check(struct ifnet *ifp, struct mbuf **mp)
{
	struct mbuf *m = *mp;
	struct ip *ip;
	int i, hl, len, s, blocked;

	for (i = 1; i < 8 && fw_bridged_if[i] != ifp; i++)
		;
	if (i == 8 || fr_checkp == NULL || !(m->m_flags & M_PKTHDR) ||
	    m->m_pkthdr.len < (int)sizeof(struct ip))
		return 0;
	if (m->m_len < (int)sizeof(struct ip) && (m = m_pullup(m, sizeof(struct ip))) == NULL) {
		*mp = NULL;
		return 1;
	}
	ip = mtod(m, struct ip *);
	hl = ip->ip_hl << 2;
	len = ntohs(ip->ip_len);
	/* malformed: left to ip_input, which drops it */
	if (ip->ip_v != IPVERSION || hl < (int)sizeof(struct ip) || len < hl || len > m->m_pkthdr.len) {
		*mp = m;
		return 0;
	}
	if (m->m_len < hl && (m = m_pullup(m, hl)) == NULL) {
		*mp = NULL;
		return 1;
	}
	ip = mtod(m, struct ip *);
	/* as ip_input before the filter: length and offset in host order */
	ip->ip_len = ntohs(ip->ip_len);
	ip->ip_off = ntohs(ip->ip_off);
	/* called from the Wi-Fi receive task without the network lock: the rules, the NAT,
	 * state and fragment tables and the route cache are shared with the network thread
	 * and a firewall reload */
	s = splnet();
	blocked = (*fr_checkp)(ip, hl, ifp, 0, &m) || m == NULL;
	splx(s);
	if (blocked) {
		*mp = NULL;
		return 1;
	}
	ip = mtod(m, struct ip *);
	ip->ip_len = htons(ip->ip_len);
	ip->ip_off = htons(ip->ip_off);
	*mp = m;
	return 0;
}

/*
 * Passive reading for the client list of the web UI (wifi_clients.h).
 * In repeater mode the main router assigns the addresses: here the IP address
 * and name of the clients are noted per MAC from the packets passing through:
 * - DHCP (ports 67/68, any interface): assigned IP and name (option 12);
 * - ARP (only from the raN Wi-Fi networks): sender IP, also with a fixed address;
 * - mDNS (port 5353) and NetBIOS (port 137), only from the raN Wi-Fi networks: the name
 *   the device announces itself, useful for fixed addresses.
 * Packets are neither modified nor held.
 */
#include <wifi_clients.h>
#include <lvwr_snoop_ip.h>
#define DHCP_SNOOP_MAX	64
/* name source, in order of reliability: a source does not replace a better one */
#define SNOOP_NAME_NETBIOS	1
#define SNOOP_NAME_MDNS		2
#define SNOOP_NAME_DHCP		3
static struct dhcp_snoop_entry {
	unsigned char mac[6];
	unsigned char name_src;	/* SNOOP_NAME_*, 0 if no name */
	unsigned char requested;	/* ip only asked for in a DHCP request, not seen in use */
	unsigned int ip;		/* network order, 0 if unknown */
	char name[33];
	unsigned int seen;	/* snoop_clock at the last update: the least recent is replaced */
} dhcp_snoop_tab[DHCP_SNOOP_MAX];
static unsigned int snoop_clock;
/* copy of the UDP payload. ether_input runs in more than one thread (Ethernet deliver,
 * Wi-Fi driver task): the parsing and the table are used under the scheduler lock */
static unsigned char snoop_buf[548];
extern void cyg_scheduler_lock(void);
extern void cyg_scheduler_unlock(void);

/* entry of the MAC; if missing and create is set, replaces the least recently updated one
 * (only packets from the device's Wi-Fi networks create entries: DHCP from the main
 * router's network would otherwise push the real clients out) */
static struct dhcp_snoop_entry *
snoop_entry(const unsigned char *mac, int create)
{
	struct dhcp_snoop_entry *e;
	int i, old = 0;

	for (i = 0; i < DHCP_SNOOP_MAX; i++) {
		if (!bcmp(dhcp_snoop_tab[i].mac, mac, 6)) {
			dhcp_snoop_tab[i].seen = ++snoop_clock;
			return &dhcp_snoop_tab[i];
		}
		if ((int)(dhcp_snoop_tab[i].seen - dhcp_snoop_tab[old].seen) < 0)
			old = i;
	}
	if (!create)
		return NULL;
	e = &dhcp_snoop_tab[old];
	bzero(e, sizeof(*e));
	bcopy(mac, e->mac, 6);
	e->seen = ++snoop_clock;
	return e;
}

/* printable name (without " and \ for JSON); ignored if empty or from a worse source */
static void
snoop_set_name(struct dhcp_snoop_entry *e, const unsigned char *name, int nlen, int src)
{
	char t[sizeof(e->name)];
	int i, j;

	if (name == NULL || nlen <= 0 || src < e->name_src)
		return;
	for (i = j = 0; i < nlen && j < (int)sizeof(t) - 1; i++)
		if (name[i] >= 0x20 && name[i] < 0x7f && name[i] != '"' && name[i] != '\\')
			t[j++] = name[i];
	if (j == 0)
		return;
	t[j] = 0;
	bcopy(t, e->name, j + 1);
	e->name_src = src;
}

static void
dhcp_snoop_store(const unsigned char *mac, int create, unsigned int ip, int set_ip, int requested,
	const unsigned char *name, int nlen)
{
	struct dhcp_snoop_entry *e = snoop_entry(mac, create);

	if (e == NULL)
		return;
	if (set_ip)
		lvwr_snoop_ip_set(&e->ip, &e->requested, ip, requested);
	snoop_set_name(e, name, nlen, SNOOP_NAME_DHCP);
}

/* interface of a Wi-Fi network of the device (ra0..ra6, not apcli0 or eth) */
static int
snoop_is_wifi(struct ifnet *ifp)
{
	const char *n = ifp->if_name;
	return n != NULL && n[0] == 'r' && n[1] == 'a' && (n[2] == 0 || (n[2] >= '0' && n[2] <= '9'));
}

/* DHCP: UDP payload starting at off0, n bytes long */
static void
dhcp_snoop(int create, struct mbuf *m, int off0, int n)
{
	unsigned char *b = snoop_buf;
	const unsigned char *name = NULL;
	int off, nlen = 0, type = 0;
	unsigned int req = 0, ciaddr, yiaddr;

	if (n < 240)
		return;
	if (n > (int)sizeof(snoop_buf))
		n = sizeof(snoop_buf);
	m_copydata(m, off0, n, (caddr_t)b);
	/* Ethernet BOOTP with the DHCP magic cookie */
	if (b[1] != 1 || b[2] != 6 || b[236] != 99 || b[237] != 130 || b[238] != 83 || b[239] != 99)
		return;
	bcopy(b + 12, &ciaddr, 4);
	bcopy(b + 16, &yiaddr, 4);
	for (off = 240; off < n; ) {
		int code = b[off], ol;
		if (code == 255)
			break;
		if (code == 0) { off++; continue; }
		if (off + 2 > n)
			break;
		ol = b[off + 1];
		if (off + 2 + ol > n)
			break;
		if (code == 53 && ol == 1)
			type = b[off + 2];
		else if (code == 12 && ol > 0) {
			name = b + off + 2;
			nlen = ol;
		} else if (code == 50 && ol == 4)
			bcopy(b + off + 2, &req, 4);
		off += 2 + ol;
	}
	switch (type) {
	case 5:		/* ACK: address confirmed by the server */
		dhcp_snoop_store(b + 28, create, yiaddr, yiaddr != 0, 0, name, nlen);
		break;
	case 3:		/* REQUEST: name and address in use or requested */
		dhcp_snoop_store(b + 28, create, ciaddr ? ciaddr : req, (ciaddr | req) != 0, !ciaddr, name, nlen);
		break;
	case 1:		/* DISCOVER: name only */
	case 8:		/* INFORM */
		dhcp_snoop_store(b + 28, create, ciaddr, ciaddr != 0, 0, name, nlen);
		break;
	case 7:		/* RELEASE: the address is no longer in use */
		dhcp_snoop_store(b + 28, 0, 0, 1, 0, NULL, 0);
		break;
	}
}

/*
 * DNS name (possibly compressed) starting at off: copies the first label into label
 * and tells whether the last one is "local". Returns the offset after the name, -1 if invalid.
 */
static int
dns_name(const unsigned char *b, int n, int off, char *label, int lmax, int *local)
{
	int hops = 0, end = -1, first = 1, l, k;

	label[0] = 0;
	*local = 0;
	for (;;) {
		if (off >= n)
			return -1;
		l = b[off];
		if ((l & 0xc0) == 0xc0) {
			if (off + 1 >= n || ++hops > 8)
				return -1;
			if (end < 0)
				end = off + 2;
			off = ((l & 0x3f) << 8) | b[off + 1];
			continue;
		}
		if (l & 0xc0)
			return -1;
		if (l == 0)
			return end < 0 ? off + 1 : end;
		if (off + 1 + l > n)
			return -1;
		if (first) {
			for (k = 0; k < l && k < lmax - 1; k++)
				label[k] = b[off + 1 + k];
			label[k] = 0;
			first = 0;
		}
		*local = l == 5 && (b[off + 1] | 0x20) == 'l' && (b[off + 2] | 0x20) == 'o' &&
			(b[off + 3] | 0x20) == 'c' && (b[off + 4] | 0x20) == 'a' && (b[off + 5] | 0x20) == 'l';
		off += 1 + l;
	}
}

/* mDNS: response or announcement with an A record "<name>.local" pointing at the sender itself */
static void
mdns_snoop(const unsigned char *mac, const unsigned char *src_ip, struct mbuf *m, int off0, int n)
{
	unsigned char *b = snoop_buf;
	char label[33];
	int off, i, local, qd, rr;

	if (n < 12)
		return;
	if (n > (int)sizeof(snoop_buf))
		n = sizeof(snoop_buf);
	m_copydata(m, off0, n, (caddr_t)b);
	if (!(b[2] & 0x80))	/* responses only */
		return;
	qd = b[4] << 8 | b[5];
	rr = (b[6] << 8 | b[7]) + (b[8] << 8 | b[9]) + (b[10] << 8 | b[11]);
	off = 12;
	for (i = 0; i < qd && i < 16; i++) {
		off = dns_name(b, n, off, label, sizeof(label), &local);
		if (off < 0)
			return;
		off += 4;
	}
	for (i = 0; i < rr && i < 32; i++) {
		int type, cls, rdlen;
		unsigned long ttl;
		off = dns_name(b, n, off, label, sizeof(label), &local);
		if (off < 0 || off + 10 > n)
			return;
		type = b[off] << 8 | b[off + 1];
		cls = (b[off + 2] << 8 | b[off + 3]) & 0x7fff;
		ttl = (unsigned long)b[off + 4] << 24 | (unsigned long)b[off + 5] << 16 | b[off + 6] << 8 | b[off + 7];
		rdlen = b[off + 8] << 8 | b[off + 9];
		off += 10;
		if (off + rdlen > n)
			return;
		if (type == 1 && cls == 1 && rdlen == 4 && ttl != 0 && local && label[0] && !bcmp(b + off, src_ip, 4)) {
			struct dhcp_snoop_entry *e = snoop_entry(mac, 1);
			bcopy(src_ip, &e->ip, 4);
			e->requested = 0;
			snoop_set_name(e, (const unsigned char *)label, strlen(label), SNOOP_NAME_MDNS);
			return;
		}
		off += rdlen;
	}
}

/* NetBIOS: registration or refresh of the computer name (suffix 0x00, not a group name) */
static void
nbns_snoop(const unsigned char *mac, const unsigned char *src_ip, struct mbuf *m, int off0, int n)
{
	unsigned char *b = snoop_buf, name[16];
	int i, op, len;

	if (n < 68)
		return;
	if (n > (int)sizeof(snoop_buf))
		n = sizeof(snoop_buf);
	m_copydata(m, off0, n, (caddr_t)b);
	op = (b[2] >> 3) & 15;
	/* request (R bit 0) for registration (5) or refresh (8, 9), one question, 32-byte name */
	if ((b[2] & 0x80) || (op != 5 && op != 8 && op != 9) || b[4] || b[5] != 1 || b[12] != 32)
		return;
	for (i = 0; i < 16; i++) {
		int hi = b[13 + 2 * i] - 'A', lo = b[14 + 2 * i] - 'A';
		if (hi < 0 || hi > 15 || lo < 0 || lo > 15)
			return;
		name[i] = (unsigned char)(hi << 4 | lo);
	}
	/* additional record: pointer 0xc00c, type NB, class IN, TTL, length 6, flags (G = group) and IP */
	if (name[15] != 0 || b[45] != 0 || b[50] != 0xc0 || b[51] != 0x0c || (b[62] & 0x80) || bcmp(b + 64, src_ip, 4))
		return;
	for (len = 15; len > 0 && name[len - 1] == ' '; len--)
		;
	if (len > 0) {
		struct dhcp_snoop_entry *e = snoop_entry(mac, 1);
		bcopy(src_ip, &e->ip, 4);
		e->requested = 0;
		snoop_set_name(e, name, len, SNOOP_NAME_NETBIOS);
	}
}

/* IPv4: dispatches DHCP, mDNS and NetBIOS; returns at once for everything else (TCP, fragments, ...) */
static void
ip_snoop(struct ifnet *ifp, struct ether_header *eh, struct mbuf *m)
{
	unsigned char hb[28], u[4];
	const unsigned char *h;
	int len, hl, sport, dport;

	if (!(m->m_flags & M_PKTHDR))
		return;
	len = m->m_pkthdr.len;
	if (len < 28)
		return;
	/* the IP total length, not the frame length: no Ethernet padding parsed as payload */
	{
		const unsigned char *t = m->m_len >= 4 ? mtod(m, const unsigned char *) : NULL;
		unsigned char tb[4];
		int iplen;
		if (t == NULL) {
			m_copydata(m, 0, 4, (caddr_t)tb);
			t = tb;
		}
		iplen = t[2] << 8 | t[3];
		if (iplen < len)
			len = iplen;
		if (len < 28)
			return;
	}
	/* the header is usually contiguous: no copy */
	if (m->m_len >= 28)
		h = mtod(m, const unsigned char *);
	else {
		m_copydata(m, 0, 28, (caddr_t)hb);
		h = hb;
	}
	/* IPv4, UDP, not fragmented */
	if ((h[0] >> 4) != 4 || h[9] != 17 || ((h[6] & 0x3f) | h[7]) != 0)
		return;
	hl = (h[0] & 15) * 4;
	if (hl < 20 || len < hl + 8)
		return;
	if (hl + 4 <= 28)
		bcopy(h + hl, u, 4);
	else
		m_copydata(m, hl, 4, (caddr_t)u);
	sport = u[0] << 8 | u[1];
	dport = u[2] << 8 | u[3];
	/* only these touch the shared table and snoop_buf: the lock is taken here, so
	 * TCP and forwarded traffic never takes it */
	if ((sport == 68 && dport == 67) || (sport == 67 && dport == 68)) {
		cyg_scheduler_lock();
		dhcp_snoop(snoop_is_wifi(ifp), m, hl + 8, len - hl - 8);
		cyg_scheduler_unlock();
	} else if (snoop_is_wifi(ifp) && (dport == 5353 || (sport == 137 && dport == 137))) {
		unsigned char src[4];
		bcopy(h + 12, src, 4);
		cyg_scheduler_lock();
		if (dport == 5353)
			mdns_snoop(eh->ether_shost, src, m, hl + 8, len - hl - 8);
		else
			nbns_snoop(eh->ether_shost, src, m, hl + 8, len - hl - 8);
		cyg_scheduler_unlock();
	}
}

/* ARP from a Wi-Fi network: sender IP, also for clients with a fixed address */
static void
arp_snoop(struct ifnet *ifp, struct ether_header *eh, struct mbuf *m)
{
	unsigned char ab[28];
	const unsigned char *a;
	struct dhcp_snoop_entry *e;

	if (!snoop_is_wifi(ifp) || !(m->m_flags & M_PKTHDR) || m->m_pkthdr.len < 28)
		return;
	if (m->m_len >= 28)
		a = mtod(m, const unsigned char *);
	else {
		m_copydata(m, 0, 28, (caddr_t)ab);
		a = ab;
	}
	/* Ethernet/IPv4, request or reply, sender with an address (not a probe) and
	 * with the same MAC as the frame (not an ARP on behalf of others) */
	if (a[0] != 0 || a[1] != 1 || a[2] != 8 || a[3] != 0 || a[4] != 6 || a[5] != 4 ||
	    a[6] != 0 || (a[7] != 1 && a[7] != 2) || (a[14] | a[15] | a[16] | a[17]) == 0 ||
	    bcmp(a + 8, eh->ether_shost, 6))
		return;
	cyg_scheduler_lock();
	e = snoop_entry(a + 8, 1);
	bcopy(a + 14, &e->ip, 4);
	e->requested = 0;
	cyg_scheduler_unlock();
}

/* For the CGI: IP (network order) and name seen for a MAC. Returns 0 if found. */
int
dhcp_snoop_lookup(const unsigned char *mac, unsigned int *ip, char *name, int name_len)
{
	int i, found = -1;

	cyg_scheduler_lock();
	for (i = 0; i < DHCP_SNOOP_MAX; i++) {
		if (!bcmp(dhcp_snoop_tab[i].mac, mac, 6)) {
			*ip = dhcp_snoop_tab[i].ip;
			if (name != NULL && name_len > 0) {
				strncpy(name, dhcp_snoop_tab[i].name, name_len - 1);
				name[name_len - 1] = 0;
			}
			found = 0;
			break;
		}
	}
	cyg_scheduler_unlock();
	return found;
}

/* address seen in use for a MAC (network order): one only asked for is left out. 0 if none */
unsigned int
dhcp_snoop_confirmed(const unsigned char *mac)
{
	unsigned int ip = 0;
	int i;

	cyg_scheduler_lock();
	for (i = 0; i < DHCP_SNOOP_MAX; i++) {
		if (!bcmp(dhcp_snoop_tab[i].mac, mac, 6)) {
			ip = lvwr_snoop_ip_confirmed(dhcp_snoop_tab[i].ip, dhcp_snoop_tab[i].requested);
			break;
		}
	}
	cyg_scheduler_unlock();
	return ip;
}

void
ether_input(ifp, eh, m)
	struct ifnet *ifp;
	struct ether_header *eh;
	struct mbuf *m;
{
#ifdef BRIDGE
	struct ether_header save_eh;
#endif

u_short ether_type;

#ifdef CONFIG_SNIFFER_DAEMON
if(!strcmp(ifp->if_name,"mon"))
{
	if(sniffer_debug_level > 4)
	{
		diag_printf("mon0 packet\n");
		sniffer_hex_dump("ether input Pkt content", m->m_data, 48);
	}
	/* Continue with upper layer processing */
	ether_demux(ifp, eh, m);	
	return;
}
#endif

ether_type = ntohs(eh->ether_type);

/* web UI: note client IP and name (DHCP, ARP, mDNS, NetBIOS) */
#if WIFI_UI_DHCP_SNOOP
/* the snoop functions filter first and lock only to update the table */
if (ether_type == ETHERTYPE_IP)
	ip_snoop(ifp, eh, m);
else if (ether_type == ETHERTYPE_ARP)
	arp_snoop(ifp, eh, m);
#endif


#ifdef BPF
	/* Check for a BPF tap */
	if (ifp->if_bpf != NULL) {
		struct m_hdr mh;

		/* This kludge is OK; BPF treats the "mbuf" as read-only */
		mh.mh_next = m;
		mh.mh_data = (char *)eh;
		mh.mh_len = ETHER_HDR_LEN;
		bpf_mtap(ifp, (struct mbuf *)&mh);
	}
#endif

	/* Handle ng_ether(4) processing, if any */
	if (ng_ether_input_p != NULL) {
		(*ng_ether_input_p)(ifp, &m, eh);
		if (m == NULL)
			return;
	}

#ifdef BRIDGE
	/* Check for bridging mode */
#ifdef RALINK_ATE_SUPPORT
	if(ether_type != ETHERTYPE_ATE)//added by haitao,for ATE daemon,bypass bridge handler.
#endif
	if (do_bridge && BDG_USED(ifp) ) {
		struct ifnet *bif;

		/* LV-WR01M: frames the bridge forwards or drops never reach the count in
		 * cyg_ether_demux(), so "received" on the Wi-Fi AP and the uplink showed
		 * only traffic for the device itself (the bridge counts the sending side
		 * in bdg_forward). Count them where they leave this branch. */
		u_long rx_len = m->m_pkthdr.len + sizeof (*eh);

		/* Check with bridging code */
		if ((bif = bridge_in(ifp, eh)) == BDG_DROP) {
			ifp->if_ibytes += rx_len;
			m_freem(m);
			return;
		}

		if (bif == BDG_LOCAL) { /* Add by Eddy */
			/* traffic rules of a bridged network: before the interface is replaced */
			if (ether_type_ip(eh) && fw_bridged_if_listed(ifp)) {
				struct mbuf *oldm = m;
				save_eh = *eh;	/* the header may live in the mbuf m_pullup frees */
				if (fw_bridged_check(ifp, &m)) {
					ifp->if_ibytes += rx_len;
					return;
				}
				if (m != oldm)
					eh = &save_eh;
			}
			m->m_pkthdr.rcvif = TAILQ_FIRST(&ifnet) ;
		}

		if (bif != BDG_LOCAL) {
			struct mbuf *oldm = m ;

			save_eh = *eh ; /* because it might change */
			m = bdg_forward(m, eh, bif);	/* needs forwarding */
			/*
			 * Do not continue if bdg_forward() processed our
			 * packet (and cleared the mbuf pointer m) or if
			 * it dropped (m_free'd) the packet itself.
			 */
			if (m == NULL) {
			    ifp->if_ibytes += rx_len;
			    return;
			}
			if (m != oldm) /* m changed! */
			    eh = &save_eh ;
			/* traffic rules of a bridged network for the device's own copy of a
			 * broadcast or multicast (DHCP, SSDP, mDNS, directed broadcast): the bridge
			 * gave it the first interface, so the rules on raN did not see it. Only the
			 * local copy: what the bridge forwards stays unfiltered, as for unicast. */
			if ((bif == BDG_BCAST || bif == BDG_MCAST) && ether_type_ip(eh) &&
			    fw_bridged_if_listed(ifp)) {
				oldm = m;
				if (fw_bridged_check(ifp, &m)) {
					ifp->if_ibytes += rx_len;
					return;
				}
				if (m != oldm)
					eh = &save_eh;
			}
		}
                
		if ((bif == BDG_LOCAL
		    || bif == BDG_BCAST
		    || bif == BDG_MCAST) && net_l2only_if[0] && net_l2only(ifp)) {
			/* VLAN network: forwarded only, never for the device */
			ifp->if_ibytes += rx_len;
			if (m != NULL)
				m_freem(m);
			return;
		}
		if (bif == BDG_LOCAL
		    || bif == BDG_BCAST
		    || bif == BDG_MCAST)
			goto recvLocal;			/* receive locally */

		/* If not local and not multicast, just drop it */
		ifp->if_ibytes += rx_len;
		if (m != NULL)
			m_freem(m);
		return;
       }

recvLocal:
#endif
	/* The driver marks every frame as received on eth0 (one device for both
	 * VLANs) and local bridge frames get the first interface; when the port
	 * (eth1) belongs to a routed network, keep it as the receiving interface
	 * so that network's DHCP, firewall rules and NAT see the frame. */
	if (net_extra_port && (ifp == net_extra_port || ifp == net_extra_port_ra))
		m->m_pkthdr.rcvif = ifp;
	/* Continue with upper layer processing */
	ether_demux(ifp, eh, m);
}
	
#ifdef CONFIG_SNIFFER_DAEMON
int Sniffer_Packet_In=0;
int Sniffer_Packet_Drop=0;
#endif

/*
 * Upper layer processing for a received Ethernet packet.
 */
void
ether_demux(ifp, eh, m)
	struct ifnet *ifp;
	struct ether_header *eh;
	struct mbuf *m;
{
	struct ifqueue *inq;
	u_short ether_type;
	int s;
      	int ret; //Add by Eddy        
#if defined(NETATALK)
	register struct llc *l;
#endif

#ifdef CONFIG_SNIFFER_DAEMON
if(!strcmp(ifp->if_name,"mon"))
{
	if(sniffer_debug_level > 4)
	{
		diag_printf("ether_demux mon0 packet\n");
		//sniffer_hex_dump("ether input Pkt content", m->m_data, 48);
	}
	
	schednetisr(NETISR_SNIFFER);
	inq = &mon0intrq;
	Sniffer_Packet_In++;
	s = splimp();
	if (IF_QFULL(inq)) {
		IF_DROP(inq);
		m_freem(m);
		Sniffer_Packet_Drop++;
	} else
	{
		IF_ENQUEUE(inq, m);
	}	
	splx(s);
	
	return;
}
#endif


#ifdef BRIDGE
    if (! (do_bridge && BDG_USED(ifp) ) )
#endif
	/* Discard packet if upper layers shouldn't see it because it was
	   unicast to a different Ethernet address. If the driver is working
	   properly, then this situation can only happen when the interface
	   is in promiscuous mode. */
	if ((ifp->if_flags & IFF_PROMISC) != 0
	    && (eh->ether_dhost[0] & 1) == 0
	    && bcmp(eh->ether_dhost,
	      IFP2AC(ifp)->ac_enaddr, ETHER_ADDR_LEN) != 0) {
		m_freem(m);
		return;
	}

	/* Discard packet if interface is not up */
	if ((ifp->if_flags & IFF_UP) == 0) {
		m_freem(m);
		return;
	}
	if (eh->ether_dhost[0] & 1) {
		/*
		 * If this is not a simplex interface, drop the packet
		 * if it came from us.
		 */
		if ((ifp->if_flags & IFF_SIMPLEX) == 0) {
			struct ifaddr *ifa;
			struct sockaddr_dl *sdl = NULL;

			/* find link-layer address */
			TAILQ_FOREACH(ifa, &ifp->if_addrhead, ifa_link)
				if ((sdl = (struct sockaddr_dl *)ifa->ifa_addr) &&
				    sdl->sdl_family == AF_LINK)
					break;

			if (sdl && bcmp(LLADDR(sdl), eh->ether_shost,
			    ETHER_ADDR_LEN) == 0) {
				m_freem(m);
				return;
			}
		}
		if (bcmp((caddr_t)etherbroadcastaddr, (caddr_t)eh->ether_dhost,
			 sizeof(etherbroadcastaddr)) == 0)
			m->m_flags |= M_BCAST;
		else
			m->m_flags |= M_MCAST;
	}
	if (m->m_flags & (M_BCAST|M_MCAST))
		ifp->if_imcasts++;

	ifp->if_ibytes += m->m_pkthdr.len + sizeof (*eh);

	ether_type = ntohs(eh->ether_type);

#if NVLAN > 0
	if (ether_type == vlan_proto) {
		if (vlan_input(eh, m) < 0)
			ifp->if_data.ifi_noproto++;
		return;
	}
#endif /* NVLAN > 0 */

	switch (ether_type) {
#ifdef INET //Eddy
	case ETHERTYPE_IP:
                if((ret=LIB_ether_input_func(ifp, eh, m, FORWARDQ))) 
		{
			switch(ret)
			{
				case 2: // no free, mbuf belongs to application
					break;
				case 1:
				default:
					m_freem(m);
					break;
			}
			return;
		}

		
#ifdef CONFIG_QOS
					if (qos_tfq && (*qos_tfq)( m, eh) != 0) {
						m_freem(m);
						return;
					}	
#endif


#ifdef BRIDGE
		/* LV-WR01M: speed limit per Wi-Fi client, from the client: networks in NAT mode (not
		 * in the bridge) and unicast frames for the device from a bridged one (broadcasts are
		 * exempt there, as in the bridge); before the fast path NAT, which consumes the frame */
		if ((!(eh->ether_dhost[0] & 1) || !(do_bridge && BDG_USED(ifp))) &&
		    lvwr_rl_nat_drop(ifp, eh->ether_shost, 1, m->m_pkthdr.len)) {
			m_freem(m);
			return;
		}
#endif


		//Added by Eddy
		if (ip_fastpath && (*ip_fastpath)(ifp, &m) != 0)
			return;

                if((ret=LIB_ether_input_func(ifp, eh, m, HOSTQ))) 
                {
			switch(ret)
			{
				case 2: // no free, mbuf belongs to application
					break;
				case 1:
				default:
					m_freem(m);
					break;
			}
			return;
		}
				
		schednetisr(NETISR_IP);
		inq = &ipintrq;
		break;

	case ETHERTYPE_ARP:
		if (ifp->if_flags & IFF_NOARP) {
			/* Discard packet if ARP is disabled on interface */
			m_freem(m);
			return;
		}
		schednetisr(NETISR_ARP);
		inq = &arpintrq;
		break;

#ifdef RALINK_LLTD_SUPPORT
	case ETHERTYPE_LLTD:
		schednetisr(NETISR_LLTD);
		inq = &lltdintrq;
		break;
#endif /* RALINK_LLTD_SUPPORT */

#ifdef RALINK_1X_SUPPORT
	case ETHERTYPE_EAPOL:
		/* only from a Wi-Fi network with a RADIUS server, and without messages:
		 * LAN hosts can send these frames */
		if (ifp->if_name[0] != 'r' || ifp->if_name[1] != 'a' || ifp->if_name[2] ||
		    ifp->if_unit >= 8 || !((dot1x_bss_mask >> ifp->if_unit) & 1))
		{
			m_freem(m);
			return;
		}
		/* a bridged frame carries the first interface here: the daemon needs raN */
		m->m_pkthdr.rcvif = ifp;
		schednetisr(NETISR_1X);
		inq = &dot1xintrq;
		break;
#endif /* RALINK_1X_SUPPORT */

#ifdef RALINK_ATE_SUPPORT
	case ETHERTYPE_ATE:
	if(ralink_ate_enable == 1)
	{
		schednetisr(NETISR_ATE);
		inq = &ateintrq;
		break;
	}
	else
	{
		m_freem(m);
		return;
	}
#endif /* RALINK_ATE_SUPPORT */
#ifdef CONFIG_PPPOE
	/* PPPoE entry */
	case ETHERTYPE_PPPOE_DISCOVERY:
	case ETHERTYPE_PPPOE_SESSION:
		if(!(pppoe_InputRtn((struct arpcom *)ifp, eh, m, m->m_pkthdr.len)))
		   m_freem(m);
	        return;
#endif /* CONFIG_PPPOE */
#endif	//INET
#ifdef IPX
	case ETHERTYPE_IPX:
		if (ef_inputp && ef_inputp(ifp, eh, m) == 0)
			return;
		schednetisr(NETISR_IPX);
		inq = &ipxintrq;
		break;
#endif
#ifdef INET6
	case ETHERTYPE_IPV6:
		schednetisr(NETISR_IPV6);
		inq = &ip6intrq;
		break;
#endif
#ifdef NS
	case 0x8137: /* Novell Ethernet_II Ethernet TYPE II */
		schednetisr(NETISR_NS);
		inq = &nsintrq;
		break;

#endif /* NS */
#ifdef NETATALK
        case ETHERTYPE_AT:
                schednetisr(NETISR_ATALK);
                inq = &atintrq1;
                break;
        case ETHERTYPE_AARP:
		/* probably this should be done with a NETISR as well */
                aarpinput(IFP2AC(ifp), m); /* XXX */
                return;
#endif /* NETATALK */
	default:
#ifdef IPX
		if (ef_inputp && ef_inputp(ifp, eh, m) == 0)
			return;
#endif /* IPX */
#ifdef NS
		checksum = mtod(m, ushort *);
		/* Novell 802.3 */
		if ((ether_type <= ETHERMTU) &&
			((*checksum == 0xffff) || (*checksum == 0xE0E0))){
			if(*checksum == 0xE0E0) {
				m->m_pkthdr.len -= 3;
				m->m_len -= 3;
				m->m_data += 3;
			}
				schednetisr(NETISR_NS);
				inq = &nsintrq;
				break;
		}
#endif /* NS */
#if defined(NETATALK)
		if (ether_type > ETHERMTU)
			goto dropanyway;
		l = mtod(m, struct llc *);
		switch (l->llc_dsap) {
		case LLC_SNAP_LSAP:
		    switch (l->llc_control) {
		    case LLC_UI:
			if (l->llc_ssap != LLC_SNAP_LSAP)
			    goto dropanyway;
	
			if (Bcmp(&(l->llc_snap_org_code)[0], at_org_code,
				   sizeof(at_org_code)) == 0 &&
			     ntohs(l->llc_snap_ether_type) == ETHERTYPE_AT) {
			    inq = &atintrq2;
			    m_adj( m, sizeof( struct llc ));
			    schednetisr(NETISR_ATALK);
			    break;
			}

			if (Bcmp(&(l->llc_snap_org_code)[0], aarp_org_code,
				   sizeof(aarp_org_code)) == 0 &&
			     ntohs(l->llc_snap_ether_type) == ETHERTYPE_AARP) {
			    m_adj( m, sizeof( struct llc ));
			    aarpinput(IFP2AC(ifp), m); /* XXX */
			    return;
			}
		
		    default:
			goto dropanyway;
		    }
		    break;
		dropanyway:
		default:
			if (ng_ether_input_orphan_p != NULL)
				(*ng_ether_input_orphan_p)(ifp, m, eh);
			else
				m_freem(m);
			return;
		}
#else /* NETATALK */
		if (ng_ether_input_orphan_p != NULL)
			(*ng_ether_input_orphan_p)(ifp, m, eh);
		else
			m_freem(m);
		return;
#endif /* NETATALK */
	}

	s = splimp();
	if (IF_QFULL(inq)) {
		IF_DROP(inq);
		m_freem(m);
	} else
		IF_ENQUEUE(inq, m);
	splx(s);
}

/*
 * Perform common duties while attaching to interface list
 */
void
ether_ifattach(ifp, bpf)
	register struct ifnet *ifp;
	int bpf;
{
	register struct ifaddr *ifa;
	register struct sockaddr_dl *sdl;

	if_attach(ifp);
	ifp->if_type = IFT_ETHER;
	ifp->if_addrlen = 6;
	ifp->if_hdrlen = 14;
	ifp->if_mtu = ETHERMTU;
	ifp->if_resolvemulti = ether_resolvemulti;
	if (ifp->if_baudrate == 0)
	    ifp->if_baudrate = 10000000;
	ifa = ifnet_addrs[ifp->if_index - 1];
	sdl = (struct sockaddr_dl *)ifa->ifa_addr;
	sdl->sdl_type = IFT_ETHER;
	sdl->sdl_alen = ifp->if_addrlen;
	bcopy((IFP2AC(ifp))->ac_enaddr, LLADDR(sdl), ifp->if_addrlen);
#ifdef BPF
	if (bpf)
		bpfattach(ifp, DLT_EN10MB, sizeof(struct ether_header));
#endif
	if (ng_ether_attach_p != NULL)
		(*ng_ether_attach_p)(ifp);
}

void
ether_ifsetmac( struct ifnet *ifp)
{
	register struct ifaddr *ifa;
	register struct sockaddr_dl *sdl;

	ifp->if_type = IFT_ETHER;
	ifp->if_addrlen = 6;
	ifp->if_hdrlen = 14;
	ifp->if_mtu = ETHERMTU;
	ifp->if_resolvemulti = ether_resolvemulti;
	if (ifp->if_baudrate == 0)
		ifp->if_baudrate = 10000000;
	ifa = ifnet_addrs[ifp->if_index - 1];
	sdl = (struct sockaddr_dl *)ifa->ifa_addr;
	sdl->sdl_type = IFT_ETHER;
	sdl->sdl_alen = ifp->if_addrlen;
	bcopy((IFP2AC(ifp))->ac_enaddr, LLADDR(sdl), ifp->if_addrlen);
	if (ng_ether_attach_p != NULL)
		(*ng_ether_attach_p)(ifp);
}

/*
 * Perform common duties while detaching an Ethernet interface
 */
void
ether_ifdetach(ifp, bpf)
	struct ifnet *ifp;
	int bpf;
{
	if (ng_ether_detach_p != NULL)
		(*ng_ether_detach_p)(ifp);
#ifdef BPF
	if (bpf)
		bpfdetach(ifp);
#endif
	if_detach(ifp);
}

SYSCTL_DECL(_net_link);
SYSCTL_NODE(_net_link, IFT_ETHER, ether, CTLFLAG_RW, 0, "Ethernet");


int
ether_ioctl(ifp, command, data)
	struct ifnet *ifp;
	int command;
	caddr_t data;
{
	struct ifaddr *ifa = (struct ifaddr *) data;
	struct ifreq *ifr = (struct ifreq *) data;
	int error = 0;

	switch (command) {
	case SIOCSIFADDR:
		ifp->if_flags |= IFF_UP;

		switch (ifa->ifa_addr->sa_family) {
#ifdef INET
		case AF_INET:
			ifp->if_init(ifp->if_softc);	/* before arpwhohas */
			arp_ifinit(IFP2AC(ifp), ifa);
			break;
#endif
#ifdef IPX
		/*
		 * XXX - This code is probably wrong
		 */
		case AF_IPX:
			{
			register struct ipx_addr *ina = &(IA_SIPX(ifa)->sipx_addr);
			struct arpcom *ac = IFP2AC(ifp);

			if (ipx_nullhost(*ina))
				ina->x_host =
				    *(union ipx_host *)
			            ac->ac_enaddr;
			else {
				bcopy((caddr_t) ina->x_host.c_host,
				      (caddr_t) ac->ac_enaddr,
				      sizeof(ac->ac_enaddr));
			}

			/*
			 * Set new address
			 */
			ifp->if_init(ifp->if_softc);
			break;
			}
#endif
#ifdef NS
		/*
		 * XXX - This code is probably wrong
		 */
		case AF_NS:
		{
			register struct ns_addr *ina = &(IA_SNS(ifa)->sns_addr);
			struct arpcom *ac = IFP2AC(ifp);

			if (ns_nullhost(*ina))
				ina->x_host =
				    *(union ns_host *) (ac->ac_enaddr);
			else {
				bcopy((caddr_t) ina->x_host.c_host,
				      (caddr_t) ac->ac_enaddr,
				      sizeof(ac->ac_enaddr));
			}

			/*
			 * Set new address
			 */
			ifp->if_init(ifp->if_softc);
			break;
		}
#endif
		default:
			ifp->if_init(ifp->if_softc);
			break;
		}
		break;

	case SIOCGIFADDR:
		{
			struct sockaddr *sa;

			sa = (struct sockaddr *) & ifr->ifr_data;
			bcopy(IFP2AC(ifp)->ac_enaddr,
			      (caddr_t) sa->sa_data, ETHER_ADDR_LEN);
		}
		break;

	case SIOCSIFMTU:
		/*
		 * Set the interface MTU.
		 */
		if (ifr->ifr_mtu > ETHERMTU) {
			error = EINVAL;
		} else {
			ifp->if_mtu = ifr->ifr_mtu;
		}
		break;
	}
	return (error);
}

int
ether_resolvemulti(ifp, llsa, sa)
	struct ifnet *ifp;
	struct sockaddr **llsa;
	struct sockaddr *sa;
{
	struct sockaddr_dl *sdl;
	struct sockaddr_in *sin;
#ifdef INET6
	struct sockaddr_in6 *sin6;
#endif
	u_char *e_addr;

	switch(sa->sa_family) {
	case AF_LINK:
		/*
		 * No mapping needed. Just check that it's a valid MC address.
		 */
		sdl = (struct sockaddr_dl *)sa;
		e_addr = (u_char *)LLADDR(sdl);
		if ((e_addr[0] & 1) != 1)
			return EADDRNOTAVAIL;
		*llsa = 0;
		return 0;

#ifdef INET
	case AF_INET:
		sin = (struct sockaddr_in *)sa;
		if (!IN_MULTICAST(ntohl(sin->sin_addr.s_addr)))
			return EADDRNOTAVAIL;
		MALLOC(sdl, struct sockaddr_dl *, sizeof *sdl, M_IFMADDR,
		       M_WAITOK|M_ZERO);
		if (sdl == NULL)
			{
			diag_printf("%s %d:malloc fail\n",__FUNCTION__,__LINE__);
			*llsa = 0;
			return 0;

			}
		sdl->sdl_len = sizeof *sdl;
		sdl->sdl_family = AF_LINK;
		sdl->sdl_index = ifp->if_index;
		sdl->sdl_type = IFT_ETHER;
		sdl->sdl_nlen	 = 0;
		sdl->sdl_alen = ETHER_ADDR_LEN;
		sdl->sdl_slen = 0;
		e_addr = (u_char *)LLADDR(sdl);
		ETHER_MAP_IP_MULTICAST(&sin->sin_addr, e_addr);
		*llsa = (struct sockaddr *)sdl;
		return 0;
#endif
#ifdef INET6
	case AF_INET6:
		sin6 = (struct sockaddr_in6 *)sa;
		if (IN6_IS_ADDR_UNSPECIFIED(&sin6->sin6_addr)) {
			/*
			 * An IP6 address of 0 means listen to all
			 * of the Ethernet multicast address used for IP6.
			 * (This is used for multicast routers.)
			 */
			ifp->if_flags |= IFF_ALLMULTI;
			*llsa = 0;
			return 0;
		}
		if (!IN6_IS_ADDR_MULTICAST(&sin6->sin6_addr))
			return EADDRNOTAVAIL;
		MALLOC(sdl, struct sockaddr_dl *, sizeof *sdl, M_IFMADDR,
		       M_WAITOK|M_ZERO);
		if (sdl == NULL)
			{
			diag_printf("%s %d:malloc fail\n",__FUNCTION__,__LINE__);
			*llsa = 0;
			return 0;
			}
		sdl->sdl_len = sizeof *sdl;
		sdl->sdl_family = AF_LINK;
		sdl->sdl_index = ifp->if_index;
		sdl->sdl_type = IFT_ETHER;
		sdl->sdl_nlen	 = 0;
		sdl->sdl_alen = ETHER_ADDR_LEN;
		sdl->sdl_slen = 0;
		e_addr = LLADDR(sdl);
		ETHER_MAP_IPV6_MULTICAST(&sin6->sin6_addr, e_addr);
		*llsa = (struct sockaddr *)sdl;
		return 0;
#endif

	default:
		/*
		 * Well, the text isn't quite right, but it's the name
		 * that counts...
		 */
		return EAFNOSUPPORT;
	}
}
