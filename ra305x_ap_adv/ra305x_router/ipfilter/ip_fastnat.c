/****************************************************************************
 * Ralink Tech Inc.
 * Taiwan, R.O.C.
 *
 * (c) Copyright 2002, Ralink Technology, Inc.
 *
 * All rights reserved. Ralink's source code is an unpublished work and the
 * use of a copyright notice does not imply otherwise. This source code
 * contains confidential trade secret material of Ralink Tech. Any attemp
 * or participation in deciphering, decoding, reverse engineering or in any
 * way altering the source code is stricitly prohibited, unless the prior
 * written consent of Ralink Technology, Inc. is obtained.
 ***************************************************************************/

#define FAST_PATH
#ifdef FAST_PATH

//==============================================================================
//                                INCLUDE FILES
//==============================================================================
#include <network.h>
#include <sys/socket.h>
#include <sys/mbuf.h>
#include <net/route.h>
#include <netinet/in.h>
#include <netinet/in_systm.h>
#include <netinet/ip.h>
#include <netinet/tcp.h>
#include <netinet/tcp_fsm.h>
#include <netinet/udp.h>
#include <ip_compat.h>
#include <ip_fil.h>
#include <ip_nat.h>
#include <ip_frag.h>
#include <cfg_net.h>
#include <sys_status.h>

/* defined in ipfilter/common.c and tcpip/sys/kern/uipc_mbuf.c */
extern char *getifname(void *ptr);
extern struct mbuf *m_pullup2(struct mbuf *n, int len);

//==============================================================================
//                                    MACROS
//==============================================================================

//==============================================================================
//                               TYPE DEFINITIONS
//==============================================================================

//==============================================================================
//                               LOCAL VARIABLES
//==============================================================================
/* Set by init/net_extra.c. In bridge-based setups (opmode 3) the routed
 * networks are translated to the device's address on the LAN bridge: their
 * sessions on that interface may use the fast path too. */
void *ip_fastpath_lan = NULL;
/* Inside interfaces of the networks sent through the WireGuard tunnel: their
 * Internet packets are routed per packet (ip_policy_nexthop), the route
 * cached in the session would be the wrong one. Never in the fast path. */
#define FASTPATH_NOIF_MAX	8
void *ip_fastpath_noif[FASTPATH_NOIF_MAX];

//==============================================================================
//                          LOCAL FUNCTION PROTOTYPES
//==============================================================================

//==============================================================================
//                              EXTERNAL FUNCTIONS
//==============================================================================
extern u_long fr_tcpidletimeout;
extern int (*ip_fastpath)();

#ifdef CONFIG_DROP_ILLEGAL_TCPRST
extern u_short	ip_id;
#endif

#ifdef CONFIG_NAT_FORCE_TCPWIN
extern void nat_adj_tcpwindow(tcphdr_t *, int, u_short *);
#endif


//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//  
// PARAMETERS
//
//  
// RETURN
//
//  
//------------------------------------------------------------------------------
int nat_set_fcache(fr_info_t *fin, nat_t *nat)
{
	struct sockaddr_in sin = {sizeof(sin), AF_INET };
	char interface_name[16];

if (strstr(getifname(nat->nat_ifp),"eth"))
	sprintf(interface_name,"%s%d",getifname(nat->nat_ifp),((struct ifnet *)nat->nat_ifp)->if_unit);
else
	sprintf(interface_name,"%s",getifname(nat->nat_ifp));
	/* through ALG can not set into cache */	
	if(	(nat->nat_aps != NULL) ||
		(nat->nat_flags & IPN_FASTCACHE))
		return -1;
	if((nat->nat_p != IPPROTO_TCP) && (nat->nat_p != IPPROTO_UDP))
		return -1;
	/* the WAN, or the LAN bridge of a bridge-based setup (never wg0) */
	if(strcmp(interface_name, SYS_wan_if) &&
	   ((ip_fastpath_lan == NULL) || (nat->nat_ifp != ip_fastpath_lan)))
		return -1;
	if(nat->nat_inip.s_addr == SYS_lan_ip)
		return -1;
	if(nat->nat_inip.s_addr == SYS_wan_ip)
		return -1;
	
	/* obtain destination route entry */
	sin.sin_addr = nat->nat_oip;
	nat->nat_rt = (struct rtentry *)rtalloc1((struct sockaddr *)&sin, 0, 0UL);
	if(nat->nat_rt == 0)
		return -1;
	/* obtain source route entry and interface */
	sin.sin_addr = nat->nat_inip;
	nat->nat_ort = (struct rtentry *)rtalloc1((struct sockaddr *)&sin, 0, 0UL);
	if(nat->nat_ort == 0)
	{
		rtfree(nat->nat_rt);
		nat->nat_rt = 0;
		return -1;
	}
	
	return 0;
}

//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//  
// PARAMETERS
//
//  
// RETURN
//
//  
//------------------------------------------------------------------------------
void nat_unset_fcache(nat_t *nat)
{
	nat->nat_flags &= ~IPN_FASTCACHE;
}

//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//  
// PARAMETERS
//
//  
// RETURN
//
//  
//------------------------------------------------------------------------------
/* inside interface routed per packet (ip_fastpath_noif) */
static int fcache_noif(nat_t *nat)
{
	int i;

	for (i = 0; i < FASTPATH_NOIF_MAX && ip_fastpath_noif[i]; i++)
		if (nat->nat_ort->rt_ifp == ip_fastpath_noif[i])
			return 1;
	return 0;
}

/* The cached routes are up; a route deleted meanwhile (default route of a
 * new DHCP lease...) is looked up again. 0 if the session has none. */
static int fcache_routes(nat_t *nat)
{
	struct sockaddr_in sin = {sizeof(sin), AF_INET };
	struct rtentry *rt, *ort, *old_rt, *old_ort;

	if((nat->nat_rt == 0) || (nat->nat_ort == 0))
		return 0;
	if((nat->nat_rt->rt_flags & RTF_UP) && (nat->nat_ort->rt_flags & RTF_UP))
		return 1;
	/* off the fast path before the routes change: ipnat_fastpath reads them
	 * from the Wi-Fi receive task without a lock; the old ones are released
	 * only after the new ones are in place */
	nat->nat_flags &= ~IPN_FASTCACHE;
	old_rt = nat->nat_rt;
	old_ort = nat->nat_ort;
	sin.sin_addr = nat->nat_oip;
	rt = (struct rtentry *)rtalloc1((struct sockaddr *)&sin, 0, 0UL);
	sin.sin_addr = nat->nat_inip;
	ort = (struct rtentry *)rtalloc1((struct sockaddr *)&sin, 0, 0UL);
	if(!rt || !ort)
	{
		if(rt)
			rtfree(rt);
		if(ort)
			rtfree(ort);
		rt = 0;
		ort = 0;
	}
	nat->nat_rt = rt;
	nat->nat_ort = ort;
	rtfree(old_rt);
	rtfree(old_ort);
	return rt != 0;
}

void nat_check_fcache(nat_t *nat, tcphdr_t *tcp)
{
	frentry_t *fr;

	if (nat->nat_flags & IPN_FCRECHECK)
		return;
	/* only FW pass seesion can fast-out */
	if((fr = nat->nat_fstate.rule))
	{
		if(!(fr->fr_flags & FR_PASS))
			return;
	}

	if(!fcache_routes(nat) || fcache_noif(nat))
	{
		nat->nat_flags &= ~IPN_FASTCACHE;
		return;
	}

	if(nat->nat_rt && nat->nat_ort)
	{
		switch(nat->nat_p)
		{
			case IPPROTO_TCP:
				if((nat->nat_tcpstate[nat->nat_dir] >= TCPS_CLOSE_WAIT) || (nat->nat_tcpstate[1 - nat->nat_dir] >= TCPS_CLOSE_WAIT))
					nat->nat_flags &= ~IPN_FASTCACHE;
				else if((nat->nat_tcpstate[nat->nat_dir] > TCPS_SYN_RECEIVED) && (nat->nat_tcpstate[1 - nat->nat_dir] > TCPS_SYN_RECEIVED))
				{
					nat->nat_flags |= IPN_FASTCACHE;
				}
				
				break;
			case IPPROTO_UDP:
				/* the fast path would give it the full life again */
				if(!nat->nat_unreplied)
					nat->nat_flags |= IPN_FASTCACHE;
				break;
			default:
				break;
		}
		
	}
}

//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//  
// PARAMETERS
//
//  
// RETURN
//
//  
//------------------------------------------------------------------------------
void flush_fcache(void)
{
	register struct nat *nat;
	for (nat = nat_instances; nat; nat = nat->nat_next)
	{
		// Simon test here...
		nat->nat_fstate.rule = 0;
		
		if(nat->nat_flags & IPN_FASTCACHE)
			nat->nat_flags &= ~IPN_FASTCACHE;
		nat->nat_flags |= IPN_FCRECHECK;
	}
}

//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//  
// PARAMETERS
//
//  
// RETURN
//
//  
//------------------------------------------------------------------------------
/* checksum of a 20-byte IP header (no options: checked below), 0 when it is correct: the
 * header is in the first mbuf and 4-byte aligned (the 32-bit address compares need that),
 * so ten 16-bit loads replace the generic mbuf walk of in_cksum on every packet */
static __inline u_short fastnat_hsum(const struct ip *ip)
{
	const u_short *w = (const u_short *)ip;
	u_int s = (u_int)w[0] + w[1] + w[2] + w[3] + w[4] + w[5] + w[6] + w[7] + w[8] + w[9];

	s = (s >> 16) + (s & 0xffff);
	s += s >> 16;
	return (u_short)(~s & 0xffff);
}

int ipnat_fastpath(struct ifnet *ifp, struct mbuf **mp)
{
	register struct mbuf *m = *mp;
	register struct ip *ip;
	register tcphdr_t *tcp;
	register nat_t *nat;
	struct ifnet *difp;
	struct rtentry *drt;
	struct sockaddr_in sin = {sizeof(sin), AF_INET };
	struct sockaddr_in *dst;
	u_short *csump = NULL;
	u_int hlen, hv;
	/* the interface the IP layer sees: frames for the device from a bridge
	 * port carry the bridge's interface (if_ethersubr.c), as for its NAT */
	struct ifnet *rif = m->m_pkthdr.rcvif ? m->m_pkthdr.rcvif : ifp;
	
	if(m->m_pkthdr.len < 40)
		 goto out;
		
	ip = mtod(m, struct ip *);

	/* 40: the IP header and the 20 bytes of TCP read or written below (th_flags,
	 * th_sum, uh_sum) are in the first mbuf; 24 let a short first mbuf of a chain get the
	 * checksum written past its data */
	if ((m->m_len < 40) ||
        (ip->ip_v != 4) ||
        (ip->ip_hl != sizeof(struct ip)/4) ||
        (m->m_pkthdr.len < ntohs(ip->ip_len)) ||
        ((ntohs(ip->ip_off) & 0x3fff) != 0) ||
        (ip->ip_ttl <= IPTTLDEC))
    {
        goto out;
    }

	
	hlen = ip->ip_hl << 2;
	tcp = (tcphdr_t *)((char *)ip + hlen);
	
	/* inbound */
#ifdef CONFIG_NAT_PORT_RESTRICTED_CONE
	/* Port Restricted NAT */
	hv = NAT_HASH_FN(ip->ip_dst.s_addr, tcp->th_dport, ipf_nattable_sz);
#else
	/*  Symmertic NAT  */
	hv = NAT_HASH_FN(ip->ip_dst.s_addr, tcp->th_dport, 0xffffffff);
	hv = NAT_HASH_FN(ip->ip_src.s_addr, hv + tcp->th_sport, ipf_nattable_sz);
#endif
	nat = nat_table[1][hv];
	//diag_printf("[hv=%d, ip_dst=%x, dport=%x, ip_src=%x, sport=%x]\n", hv, ip->ip_dst.s_addr, tcp->th_dport, ip->ip_src.s_addr, tcp->th_sport);
	for (; nat; nat = nat->nat_hnext[1]) 
	{
		if (nat->nat_flags & IPN_DELETE)
			continue;

		if(	((nat->nat_flags & IPN_FASTCACHE)==0) ||
			(rif != nat->nat_ifp) ||
			(nat->nat_oip.s_addr != ip->ip_src.s_addr) ||
			(nat->nat_outip.s_addr != ip->ip_dst.s_addr) ||
			(ip->ip_p != nat->nat_p) ||
			(tcp->th_sport != nat->nat_oport) ||
			(tcp->th_dport != nat->nat_outport))
			continue;
		
		/* we do not deal with wrong IP checksum */
		if(fastnat_hsum(ip) != 0)
			goto out;
		if(((drt = nat->nat_ort) == NULL) || !(drt->rt_flags & RTF_UP))
			goto out;
		difp = drt->rt_ifp;
		/* we do not deal packet need to fragment */
		if(difp->if_mtu < ntohs(ip->ip_len))
			goto out;
		switch(ip->ip_p)
		{
			case IPPROTO_TCP:
				if (tcp->th_flags & (TH_RST | TH_FIN | TH_SYN))
        			goto out;
				
				csump = &(tcp->th_sum);
				tcp->th_dport = nat->nat_inport;
				nat->nat_age = fr_tcpidletimeout;
				break;
			case IPPROTO_UDP:
				if(((udphdr_t *)tcp)->uh_sum)
					csump = &(((udphdr_t *)tcp)->uh_sum);
				tcp->th_dport = nat->nat_inport;
				nat->nat_age = fr_defnatage;
				break;
			default:
				goto out;
		}
		
		if (csump) 
		{
			if (nat->nat_dir == NAT_OUTBOUND)
				fix_incksum((ip->ip_len-hlen), csump, nat->nat_sumd[0]);
			else
				fix_outcksum((ip->ip_len-hlen), csump, nat->nat_sumd[0]);
		}
		//diag_printf("inbound >> nat:%x\n", nat);
		ip->ip_dst = nat->nat_inip;
		break;
	}
	
	if(nat)
		goto fastout;
	/* outbound */	

#ifdef CONFIG_NAT_PORT_RESTRICTED_CONE
	/*  Port Restricted NAT  */
	hv = NAT_HASH_FN(ip->ip_src.s_addr, tcp->th_sport, ipf_nattable_sz);
#else
	/*  Symmertic NAT  */
	//hv = NAT_HASH_FN(ip->ip_src.s_addr, tcp->th_sport, 0xffffffff);
	//hv = NAT_HASH_FN(ip->ip_dst.s_addr, hv +  tcp->th_dport, ipf_nattable_sz);
#endif
	nat = nat_table[0][hv];
	//diag_printf("[out: hv=%d, nat=%x, ip_src=%x, sport=%x, ip_dst=%x, dport=%x]\n", hv, nat, ip->ip_src.s_addr, tcp->th_sport, ip->ip_dst.s_addr, tcp->th_dport);
	for (; nat; nat = nat->nat_hnext[0]) 
	{
		//diag_printf("@@@@@ IPN_FASTCACHE:%x, ifp:%x, nat->nat_ort->rt_ifp:%x\n", (nat->nat_flags & IPN_FASTCACHE), ifp, nat->nat_ort->rt_ifp);
		if (nat->nat_flags & IPN_DELETE)
			continue;
		if(	((nat->nat_flags & IPN_FASTCACHE)==0) ||
			(nat->nat_ort == NULL) ||
			(rif != nat->nat_ort->rt_ifp) ||
			(nat->nat_inip.s_addr != ip->ip_src.s_addr) ||
			(nat->nat_oip.s_addr != ip->ip_dst.s_addr) ||
			(ip->ip_p != nat->nat_p) ||
			(tcp->th_sport != nat->nat_inport) ||
			(tcp->th_dport != nat->nat_oport))
			continue;
		
		if(fastnat_hsum(ip) != 0)
			goto out;
		if(((drt = nat->nat_rt) == NULL) || !(drt->rt_flags & RTF_UP))
			goto out;
		difp = drt->rt_ifp;
		/* we do not deal packet need to fragment */
		if(difp->if_mtu < ntohs(ip->ip_len))
			goto out;
		switch(ip->ip_p)
		{
			case IPPROTO_TCP:
				if (tcp->th_flags & (TH_RST | TH_FIN | TH_SYN))
					goto out;
				csump = &(tcp->th_sum);
				tcp->th_sport = nat->nat_outport;
				nat->nat_age = fr_tcpidletimeout;
#ifdef CONFIG_NAT_FORCE_TCPWIN
				nat_adj_tcpwindow(tcp, (ip->ip_len-hlen), csump);
#endif
				break;
			case IPPROTO_UDP:
				if(((udphdr_t *)tcp)->uh_sum)
					csump = &(((udphdr_t *)tcp)->uh_sum);
				tcp->th_sport = nat->nat_outport;
				nat->nat_age = fr_defnatage;
				break;
			default:
				goto out;
					
		}
#ifdef CONFIG_DROP_ILLEGAL_TCPRST
		ip->ip_id = htons(ip_id++);
#endif
		if (csump) 
		{
			if (nat->nat_dir == NAT_OUTBOUND)
				fix_outcksum((ip->ip_len-hlen), csump, nat->nat_sumd[1]);
			else
				fix_incksum((ip->ip_len-hlen), csump, nat->nat_sumd[1]);
		}

		//diag_printf("outbound >> nat:%x\n", nat);
		ip->ip_src = nat->nat_outip;
		//difp = nat->nat_ifp;
		//sin.sin_addr = nat->nat_oip;
		//*(unsigned long *)0xb4000090 = 'O';
		break;
	}	
	
	if(nat == NULL)
		goto out;	
fastout:
	//nat->nat_bytes += ip->ip_len;
	//nat->nat_pkts++;
	
	if (drt->rt_flags & RTF_GATEWAY)
		dst = (struct sockaddr_in *)(drt->rt_gateway);
	else
	{
		sin.sin_addr = ip->ip_dst;
		dst = &sin;
	}
	ip->ip_ttl -= IPTTLDEC;
	ip->ip_sum = 0;
	ip->ip_sum = fastnat_hsum(ip);
	//diag_printf("+++++difp:%x, ip->ip_sum:%x\n", difp, ip->ip_sum);

	(*difp->if_output)(difp, m, (struct sockaddr *)dst, drt);
	
	return 1;
	
out:
	/* we have to ensure only one Mbuf */
	if(m->m_next)
	{
		//diag_printf("WARNING: pull up to one mbuf!\n");
		*mp = m_pullup2(m, m->m_pkthdr.len);
		if(*mp == NULL)
			return 2;
	}
	return 0;
}

//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//  
// PARAMETERS
//
//  
// RETURN
//
//  
//------------------------------------------------------------------------------
void ip_fastpath_init(void)
{
	ip_fastpath = ipnat_fastpath;
}

//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//  
// PARAMETERS
//
//  
// RETURN
//
//  
//------------------------------------------------------------------------------
void ip_fastpath_remove(void)
{
	ip_fastpath = NULL;
}

#endif // FAST_PATH


