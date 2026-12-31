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
 ***************************************************************************

    Module Name:
    lan_start.c

    Abstract:

    Revision History:
    Who         When            What
    --------    ----------      ------------------------------------------
*/

//
//	LAN setup
//
//
#include <net_extra.h>
#include <wifi_acl.h>
#include <wifi_clients.h>
#include "uplink_rejoin.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pkgconf/system.h>
#include <pkgconf/net.h>
#include <network.h>
#include <arpa/inet.h>

#include <config.h>
#include <cfg_net.h>
#include <cfg_def.h>
#include <sys_status.h>
#include <dhcpc.h>

#include <cyg/io/eth/netdev.h>  // For struct eth_drv_sc
#include <cyg/io/eth/eth_drv.h> // For eth_drv_netde

/* Always-present management address, reachable with a cable and a static IP. */
#define	LAN_RESCUE_IP		"192.168.11.1"
#define	LAN_RESCUE_MASK		"255.255.255.0"
/* DHCP retries every 10 s; after this many misses the rescue address becomes primary. */
#define	LAN_DHCP_FAST_TRIES	12

#define	MY_ADDRS_IP 	 	192.168.1.228
#define	MY_ADDRS_NETMASK 	255.255.255.0
#define	MY_ADDRS_BROADCAST 	192.168.1.255
#define MY_ADDRS_GATEWAY 	192.168.1.253
#define MY_ADDRS_SERVER 	192.168.1.129

#define _string(s) #s
#define	STR(s)	_string(s)

extern void ra305x_restart(void);
extern void ra305x_close(void);

extern void long_loop_start();
extern void long_loop_stop();


#ifdef CONFIG_WIRELESS
#ifdef CONFIG_AP_SUPPORT
extern int rt28xx_ap_ioctl(
	struct eth_drv_sc	*pEndDev, 
	int			cmd, 
	caddr_t		pData);
#endif

#ifdef CONFIG_STA_SUPPORT
extern int rt28xx_sta_ioctl(
	struct eth_drv_sc	*pEndDev, 
	int			cmd, 
	caddr_t		pData);
#endif

//#define SIOCIWFIRSTPRIV 0x00
#define SIOCIWFIRSTPRIV	0x8BE0

#define RT_PRIV_IOCTL								(SIOCIWFIRSTPRIV + 0x01)
#define RTPRIV_IOCTL_SET							(SIOCIWFIRSTPRIV + 0x02)

struct iw_point
{
	void            *pointer;
	unsigned short  length;
	unsigned short  flags;
};
	
union iwreq_data
{
	struct iw_point data;
};

struct iwreq {
	union
	{
		char    ifrn_name[IFNAMSIZ];    /* if name, e.g. "eth0" */
	} ifr_ifrn;
	
	union   iwreq_data      u;
};
#endif // CONFIG_WIRELESS //

struct ip_set primary_lan_ip_set, dhcp_ip_set, lo_ip_set;
cyg_bool_t   lan_up = false;
char lan_name[IFNAMSIZ];
char lo_name[IFNAMSIZ]="lo0";


//==============================================================================
//                              EXTERNAL FUNCTIONS
//==============================================================================
extern void DHCPC_init(char *intf, struct ip_set *setp, unsigned int req_ip);
extern unsigned char DHCPC_state(const char *intf);
extern void health_event(const char *fmt, ...);

extern cyg_bool_t netif_alias_cfg(const char *intf, struct ip_set *setp);
extern void buid_ip_set(struct ip_set *setp,
                 const char *if_name,
                 unsigned int addrs_ip,
                 unsigned int addrs_netmask,
                 unsigned int addrs_broadcast,
                 unsigned int addrs_gateway,
                 unsigned int addrs_server,
                 unsigned int mtu,
                 unsigned char	mode,
                 const char *domain,
                 unsigned char	*data);

static int lan_rescue;	/* rescue address is the primary one (DHCP failed) */

/* for the status page: 1 if the primary address is the rescue address */
int lan_rescue_active(void)
{
	return lan_rescue;
}

/* for the bridge (tcpip/sys/net/bridge.c, bdg_own_echo) */
extern void *health_wifi_dev(void);
/* 1 while the page applies the Wi-Fi settings (websrc/cgi/cgi_v2/cgi_api.c) */
extern int wifi_ui_is_busy(void);

/* 1 with the Wi-Fi uplink connected */
int lan_uplink_connected(void)
{
	struct wifi_ui_uplink u;
	void *dev = health_wifi_dev();

	return dev != NULL && wifi_ui_get_uplink(dev, &u);
}

/* 1 if mac is the address the uplink uses for a client ("one MAC per client"). Another
 * repeater on the cable has the same first 3 bytes, so its entry keeps its real address:
 * an address that is also the real one of a client is not ours */
int lan_repeater_mac(const unsigned char *mac)
{
	extern void *RtmpOsGetNetDevPriv(void *dev);
	extern void *RTMPLookupRepeaterCliEntry(void *ad, unsigned char real, unsigned char *addr);
	void *dev = health_wifi_dev();
	void *ad = dev != NULL ? RtmpOsGetNetDevPriv(dev) : NULL;

	return ad != NULL && RTMPLookupRepeaterCliEntry(ad, 0, (unsigned char *)mac) != NULL &&
		RTMPLookupRepeaterCliEntry(ad, 1, (unsigned char *)mac) == NULL;
}

/* Rescue address: SYS_RESCUE_IP "a.b.c.d/prefix" chosen on the page,
 * empty or invalid = LAN_RESCUE_IP/LAN_RESCUE_MASK (192.168.11.1/24).
 * Returns the NAT network that uses the same range, 0 if none: that network keeps it. */
static int lan_rescue_addr(unsigned long *ip, unsigned long *mask)
{
	char v[CFG_STR_MAX_SZ + 1];

	v[0] = '\0';
	CFG_get_str(CFG_SYS_RESCUE_IP, v);
	if (!v[0] || net_extra_parse(v, ip, mask)) {
		*ip = inet_addr(LAN_RESCUE_IP);
		*mask = inet_addr(LAN_RESCUE_MASK);
	}
	return net_extra_rescue_net(*ip, *mask);
}

/* Address used instead of a rescue address in the range of a NAT network, when it must be the
 * device's address: the first of 192.168.21.1/24 ... 192.168.29.1/24, then 172.21-29.0.1 and
 * 10.21-29.0.1, not used by a NAT network or by WireGuard. Unchanged if none is free. */
static void lan_rescue_spare(unsigned long *ip, unsigned long *mask)
{
	unsigned long a, wip = 0, wmask = 0;
	const unsigned long m = inet_addr(LAN_RESCUE_MASK);
	char v[CFG_STR_MAX_SZ + 1];
	int i;

	v[0] = '\0';
	CFG_get_str(CFG_SYS_WG_ADDR, v);
	if (net_extra_wg_parse(v, &wip, &wmask) < 0)
		wip = 0;
	for (i = 0; i < 27; i++) {
		a = htonl(i < 9 ? 0xc0a80001UL + ((21UL + i) << 8) :
			(i < 18 ? 0xac000001UL : 0x0a000001UL) + ((21UL + i % 9) << 16));
		if (net_extra_rescue_net(a, m) || (wip && net_extra_same_range(a, m, wip, wmask)))
			continue;
		*ip = a;
		*mask = m;
		return;
	}
}

/* for the firewall: the rescue address in use or still to come (network order), 0 if a NAT
 * network has its range, or the device has another address of the same range (lan_rescue_alias) */
unsigned long lan_rescue_planned_ip(void)
{
	unsigned long ip, mask;
	int n = lan_rescue_addr(&ip, &mask);

	if (!lan_rescue && (primary_lan_ip_set.ip & mask) == (ip & mask))
		return primary_lan_ip_set.ip == ip ? ip : 0;
	if (n) {
		if (!lan_rescue)
			return 0;
		lan_rescue_spare(&ip, &mask);
	}
	return ip;
}

/* for the status page: the same, 0 also while the device has no address at all (no lease yet
 * and SYS_RESCUE_WAIT not elapsed, or "off") */
unsigned long lan_rescue_ip(void)
{
	return lan_up || lan_rescue ? lan_rescue_planned_ip() : 0;
}

/* The rescue address as the device's address. Returns the NAT network that has its range, 0 if
 * none: a free address is then used instead. */
static int lan_rescue_set(struct ip_set *setp)
{
	unsigned long ip, mask;
	struct in_addr a;
	char was[16];
	int n = lan_rescue_addr(&ip, &mask);

	if (n) {
		a.s_addr = ip;
		strcpy(was, inet_ntoa(a));
		lan_rescue_spare(&ip, &mask);
		a.s_addr = ip;
		health_event("Rescue address %s: range of network %d, %s used instead, change one", was, n, inet_ntoa(a));
	}
	buid_ip_set(setp, LAN_NAME, ip, mask, 0, 0, 0, 0, STATICMODE, NULL, NULL);
	return n;
}

/* Add the rescue address next to the primary address, unless it is already that subnet or the
 * range of a NAT network. */
static void lan_rescue_alias(void)
{
	struct ip_set rescue;
	struct in_addr a;
	unsigned long ip, mask;
	int n = lan_rescue_addr(&ip, &mask);

	if ((primary_lan_ip_set.ip & mask) == (ip & mask))
		return;
	a.s_addr = ip;
	if (n) {
		if (!lan_rescue)	/* otherwise lan_rescue_set told it */
			health_event("Rescue address %s not added: range of network %d, change one of them", inet_ntoa(a), n);
		return;
	}
	buid_ip_set(&rescue, LAN_NAME, ip, mask, 0, 0, 0, 0, STATICMODE, NULL, NULL);
	if (netif_alias_cfg(LAN_NAME, &rescue))
		diag_printf("LAN: rescue address %s added\n", inet_ntoa(a));
	else
		diag_printf("LAN: rescue address %s failed\n", inet_ntoa(a));
}

/* Seconds without a DHCP lease before the rescue address becomes the device's address
 * (SYS_RESCUE_WAIT): 0 = at once (default), 30 or 120, -1 = never. */
static int lan_rescue_wait(void)
{
	char v[CFG_STR_MAX_SZ + 1];

	v[0] = '\0';
	CFG_get_str(CFG_SYS_RESCUE_WAIT, v);
	if (!strcmp(v, "off"))
		return -1;
	if (!strcmp(v, "30"))
		return 30;
	if (!strcmp(v, "120"))
		return 120;
	return 0;
}

#ifdef	CONFIG_DHCPC
/*
 * Em bridge (opmode 3) e em opmode 2 sem uplink Wi-Fi (padrao de fabrica), a
 * tomada e um no da rede de cima, entao a LAN pede IP por DHCP mesmo com
 * LAN_IP_MODE=1 salvo. Em opmode 2 com apcli0 como WAN (roteador WISP) a LAN
 * e a rede local da tomada e segue LAN_IP_MODE (normalmente estatico).
 */
static int lan_ip_mode(int ipmode)
{
	int opmode = 0, apcli = 0;

	CFG_get(CFG_SYS_OPMODE, &opmode);
	CFG_get(CFG_WLN_ApCliEnable, &apcli);
	if (opmode == 3 || (opmode == 2 && !apcli))
		return 0;
	return ipmode;
}

/*
 * Effective LAN address: like lan_ip_mode(), but in bridged mode
 * (repeater/AP) it uses the fixed address when explicitly chosen on the page
 * (SYS_LAN_STATIC=1). A leftover LAN_IP_MODE=1 is still ignored.
 */
static int lan_effective_mode(int ipmode)
{
	/* CFG_get_str copies without a limit: the buffer must hold the longest allowed value
	 * (a restored settings file may contain any string) */
	char v[CFG_STR_MAX_SZ + 1];

	if (lan_ip_mode(1) != 0)
		return lan_ip_mode(ipmode);
	v[0] = '\0';
	CFG_get_str(CFG_SYS_LAN_STATIC, v);
	return !strcmp(v, "1") ? 1 : 0;
}

extern void DHCPC_renew(const char *intf);
extern void DHCPC_free( char *intf);
extern void DHCPC_start_dhcp_mgt_thread(void);

/*
 * O 1o pedido de DHCP sai no boot antes da bridge/switch estarem prontos e
 * o cliente desiste (DHCPSTATE_FREE).  Renova a cada 10 s ate pegar IP.
 * Roda na thread do monitor (MON_CMD_LAN_DHCPC): chamado direto de um
 * timeout() o DHCPC_renew nao consegue mandar nada.
 */
/* The retries are a chain: each LAN_dhcp_retry schedules the next MON_CMD_LAN_DHCPC.
 * A command lost on a full mon mailbox, or a timeout() refused by a full table, used to
 * end the chain for good (no lease until a restart): the timer callback tries the
 * mailbox again, and LAN_dhcp_watch (health thread, every 30 s) restarts a chain that
 * should run but has nothing pending. */
static volatile int lan_dhcp_active;	/* the chain should keep running */
static volatile int lan_dhcp_armed;	/* a timeout is pending */
static volatile int lan_dhcp_queued;	/* MON_CMD_LAN_DHCPC is in the mailbox */

static void lan_dhcp_arm(int delay);

static void lan_dhcp_kick(void *arg)
{
	(void)arg;
	lan_dhcp_armed = 0;
	/* set before the send: the mon thread may run LAN_dhcp_retry (which clears it) at once */
	lan_dhcp_queued = 1;
	if (mon_snd_cmd(MON_CMD_LAN_DHCPC) != 0) {
		lan_dhcp_queued = 0;
		lan_dhcp_arm(100);	/* mailbox full: again in 1 s */
	}
}

static void lan_dhcp_arm(int delay)
{
	untimeout((timeout_fun *)lan_dhcp_kick, 0);
	lan_dhcp_armed = timeout((timeout_fun *)lan_dhcp_kick, 0, delay) != 0;
}

void LAN_dhcp_retry(void)
{
	static int n;
	int wait;

	lan_dhcp_queued = 0;
	lan_dhcp_active = 1;
	if (DHCPC_state(LAN_NAME) == DHCPSTATE_BOUND) {
		n = 0;
		/* A lease can arrive before mon_start creates its mailbox, or after the rescue fallback. */
		if (!lan_up || lan_rescue) {
			diag_printf("LAN: applying DHCP lease\n");
			if (mon_snd_cmd(MON_CMD_LAN_INIT)) {
				lan_dhcp_arm(100);	/* mailbox full: this check again in 1 s */
				return;
			}
		}
		lan_dhcp_active = 0;
		return;
	}
	/* one call every 10 s at first: the rescue address after the chosen wait */
	n++;
	wait = lan_rescue_wait();
	if (!lan_up && wait >= 0 && n * 10 >= wait) {
		/* No lease: keep the device reachable on the rescue address, keep asking. */
		lan_rescue_set(&primary_lan_ip_set);
		primary_lan_ip_set.up = CONNECTED;
		if (netif_cfg(LAN_NAME, &primary_lan_ip_set)) {
			lan_up = true;
			lan_rescue = 1;
			struct in_addr a;
			a.s_addr = lan_rescue_ip();
			diag_printf("LAN: no DHCP lease, using %s\n", inet_ntoa(a));
			/* the lease's address is gone: rules and DNS choice made again */
			net_extra_lan_changed();
		}
	}
	/* without a DHCP server this repeats forever: first 3 tries, then 1 in 10 */
	if (n <= 3 || (n % 10) == 0)
		diag_printf("LAN: DHCP de novo (%d)\n", n);
	DHCPC_renew(LAN_NAME);
	lan_dhcp_arm((n < LAN_DHCP_FAST_TRIES ? 10 : 60) * 100);
}
#endif

/* health thread, every 30 s: a retry chain that should run but has no timeout pending
 * and no command in the mailbox (both were refused) is started again */
void LAN_dhcp_watch(void)
{
#ifdef	CONFIG_DHCPC
	if (lan_dhcp_active && !lan_dhcp_armed && !lan_dhcp_queued) {
		diag_printf("LAN: DHCP retries restarted\n");
		lan_dhcp_arm(1);
	}
#endif
}

void RT_ifp_flush(char *ifname);
void RT_ifa_flush(unsigned int ipaddr);

extern cyg_bool_t netif_down(const char *intf);
extern cyg_bool_t netif_up(const char *intf);

extern void show_ip_set(struct ip_set *setp);

extern int ifr_link_cmd(char * ifn, int cmd, void *data);
extern int ifr_link_set(char * ifn, int mode);

int lan_set_phy(void)
{
    int mode=0;

	CFG_get( CFG_LAN_PHY, &mode ); 

	if (mode < 5) {
		return ifr_link_set(LAN_NAME, mode);
	}
	return -1;
}

#if MODULE_80211X_DAEMON
extern void Dot1x_Reboot(void);
#endif // MODULE_80211X_DAEMON //

//------------------------------------------------------------------------------
// FUNCTION
//		int lan_set_ip()
//
// DESCRIPTION
//  	This function was called by LAN_start(1) and do set WAN interface by "WAN_IPMODE"
//		LAN_IPMODE: 0 - NO defined, can use to disable WAN
//					1 - static 
//					2 - DHCP clinet
//
// PARAMETERS
//		NONE
//  
// RETURN
//		NONE
//  
//------------------------------------------------------------------------------
int lan_set_ip(void)
{
	char ipa[20];
	char mask[20];
	char gw[20];

#ifdef	CONFIG_DHCPC
    int ipmode;
    
    CFG_get( CFG_LAN_IP_MODE, &ipmode);
    ipmode = lan_effective_mode(ipmode);
	
    if (ipmode == 0) //use_dhcp
    {
		
        // Perform a complete initialization, using BOOTP/DHCP
        lan_up = true;
        if (DHCPC_state(LAN_NAME) != DHCPSTATE_BOUND)
		{
    		diag_printf("Getting IP from DHCP server, please wait...\n");
        DHCPC_init(LAN_NAME, &dhcp_ip_set, 0);
    		DHCPC_renew(LAN_NAME);
    		lan_dhcp_active = 1;
    		lan_dhcp_arm(10 * 100);
            
            lan_up = false;
	    primary_lan_ip_set.up = DISCONNECTED;
	    /* rescue address at once (the default): reachable with a cable from the start;
	     * the lease replaces it when it arrives (LAN_dhcp_retry) */
	    if (lan_rescue_wait() == 0) {
		lan_rescue_set(&primary_lan_ip_set);
		primary_lan_ip_set.up = CONNECTED;
		lan_up = true;
		lan_rescue = 1;
		diag_printf("LAN: no DHCP lease yet, using the rescue address meanwhile\n");
	    } else if (primary_lan_ip_set.ip && !lan_rescue) {
		/* a lost lease (at the start there is no address yet): it went with the
		 * interface and none comes for now (SYS_RESCUE_WAIT), so it is forgotten,
		 * and rules and DNS choice are made again without it */
		primary_lan_ip_set.ip = primary_lan_ip_set.netmask = 0;
		net_extra_lan_changed();
	    }
        }
        else
		{
        	memcpy(&primary_lan_ip_set, &dhcp_ip_set, sizeof(struct ip_set));
		primary_lan_ip_set.up = CONNECTED;
		lan_rescue = 0;
        }
        
    }
    else
#endif
    {
#ifdef	CONFIG_DHCPC
		/* static address: no DHCP chain (or watch) any more */
		lan_dhcp_active = 0;
		lan_dhcp_queued = 0;
		untimeout((timeout_fun *)lan_dhcp_kick, 0);
		lan_dhcp_armed = 0;
#endif
		lan_up = true;
	
		CFG_get_strn(CFG_LAN_IP, ipa, sizeof ipa);
		CFG_get_strn(CFG_LAN_MSK, mask, sizeof mask);
		CFG_get_strn(CFG_LAN_GW, gw, sizeof gw);
	
		buid_ip_set(&primary_lan_ip_set, LAN_NAME, inet_addr(ipa), inet_addr(mask)
			, 0, inet_addr(gw) , 0, 0, STATICMODE, NULL, NULL );
#ifdef INET6
		{
			char ipa_v6[40];
			char mask_v6[40];

			CFG_get_strn(CFG_LAN_IP_v6, ipa_v6, sizeof ipa_v6);
			CFG_get_strn(CFG_LAN_MSK_v6, mask_v6, sizeof mask_v6);

			diag_printf("LAN AF_INET6, %s\n", ipa_v6);
			inet_pton(AF_INET6, &ipa_v6[0], &primary_lan_ip_set.ip_v6);
			inet_pton(AF_INET6, &mask_v6[0], &primary_lan_ip_set.netmask_v6);
		}
#endif
		primary_lan_ip_set.up = CONNECTED;
		if (lan_ip_mode(1) == 0) {
			/* fixed address in bridged mode: without a DHCP lease nobody loads the DNS
			 * (main.c calls DNS_config only outside bridged mode); use the fixed ones saved
			 * on the page (DNS_FIX/DNS_SVR1), otherwise the device resolves no names */
			extern void DNS_config(void);
			DNS_config();
		}
	
    } // not use dhcp

    if (lan_up)
    {    
    	cyg_thread_delay(50); //without this, can not set interface??
    	if (!netif_cfg(LAN_NAME, &primary_lan_ip_set))
    	 	lan_up = false; 
    }

    if ( lan_up == true )
	{
    	lan_rescue_alias();
	net_extra_upstream_check();
	net_extra_lan_changed(); /* isolation rules use the LAN range */
	/* Opmode 2/3 with a DHCP LAN (factory default is 2 with no Wi-Fi uplink):
	 * the device is a host on the upstream network and needs the lease's
	 * gateway for its own traffic (SNTP, WireGuard). A static LAN
	 * without a gateway (future routed mode) adds nothing. */
	{
		extern cyg_bool_t RT_set_default(const char *intf, unsigned int gw);
		/* lan_ip_mode(1) == 0 exactly when the LAN is a bridge node; in
		 * WISP router mode the default route comes from the WAN (apcli0),
		 * and the LAN may report 255.255.255.255 as its gateway. */
		if (lan_ip_mode(1) == 0 && primary_lan_ip_set.gw_ip &&
		    primary_lan_ip_set.gw_ip != 0xffffffff &&
		    RT_set_default(LAN_NAME, primary_lan_ip_set.gw_ip))
			diag_printf("LAN: default route via %s\n", inet_ntoa(*(struct in_addr *)&primary_lan_ip_set.gw_ip));
	}
    	show_ip_set(&primary_lan_ip_set);
    	diag_printf("interface %s init_net successed!\n", LAN_NAME);
#ifdef RALINK_1X_SUPPORT
	Dot1x_Reboot();
#endif //RALINK_1X_SUPPORT
    }
    else
	{
    	diag_printf("Network initialization failed for %s\n",LAN_NAME );
    }
	
	return 0;
}


int lan_del_ip(void)
{
#ifdef	CONFIG_DHCPC
	int ipmode;
	
	CFG_get( CFG_LAN_IP_MODE, &ipmode);
	ipmode = lan_effective_mode(ipmode);
    
    if (ipmode!=0) //use_dhcp
    	DHCPC_free(LAN_NAME); // if no dhcpc mode, free dhcpc data
#endif
    	
    if (!netif_del(LAN_NAME, NULL))
        printf("lan_del_ip failed\n");
	
    RT_ifp_flush(LAN_NAME);
    RT_ifa_flush(primary_lan_ip_set.ip);
	
	return 0;
}

extern int opmode;
int LAN_start(int cmd)
{
	if (strcmp(LAN_NAME, "") == 0)
		return -1;
		
    switch (cmd)
    {
	case 0:
#if	(MODULE_ETH_LONG_LOOP == 1)		
		long_loop_stop();
#endif
		lan_del_ip();
		netif_down(LAN_NAME);
		if ((opmode == 2) || (opmode == 3))
			netif_down(CONFIG_DEFAULT_WAN_NAME);
			//ra305x_close();	
		break;
		
	case 2:
		LAN_start(0);
		LAN_start(1);
		break;

	case 1:
	default:
		ra305x_close();//eth hardware reset
		ra305x_restart();
		lan_set_phy();
		lan_set_ip();
		netif_up(LAN_NAME);
		if ((opmode == 2) || (opmode == 3)) {
			int mode=0;
		    
			CFG_get( CFG_WAN_PHY, &mode ); 
			if (mode < 5) {
				ifr_link_set(CONFIG_DEFAULT_WAN_NAME, mode);
			}			
			netif_up(CONFIG_DEFAULT_WAN_NAME);
		}
#if	(MODULE_ETH_LONG_LOOP == 1)		
		long_loop_start();
#endif
		break;
    }
	
	return 0;
}

#ifdef CONFIG_WIRELESS
int Wireless_down()
{
	char str[16];
	char ifName[16];
	char *pEnd;
	int value = 0;
	int i;
	cyg_bool_t result;

	//Apcli
	CFG_get_strn(CFG_WLN_ApCliEnable, str, sizeof str);
	value = strtol(str, &pEnd, 10);
	if (value)
	{
		sprintf(ifName, "apcli0");
		result = netif_down(ifName);
	}

	//Wds
	CFG_get_strn(CFG_WLN_WdsEnable, str, sizeof str);
	value = strtol(str, &pEnd, 10);
	if (value)
	{
		for (i = 0; i < 4; i++)
		{
			sprintf(ifName, "wds%d", i);
			result = netif_down(ifName);
		}
	}

	//Multiple BSS    
	CFG_get_strn(CFG_WLN_BssidNum, str, sizeof str);
	value = strtol(str, &pEnd, 10);
	if(value > 16) return -1;
	for (i = 1; i < 4; i++)//make sure all mbss can be down
	{
		sprintf(ifName, "ra%d", i);
		result = netif_down(ifName);
	}
	
	result = netif_down("ra0");
	if (!result)
		return -1;
	
	return 0;
}

/* "Command=value" to the Wi-Fi driver for one interface (ra0..ra6), like "iwpriv raN set";
 * 0 if the interface exists */
int wlan_drv_set(const char *ifn, const char *cmd)
{
	char buf[160];
	struct iwreq param;
	cyg_netdevtab_entry_t *t;
	struct eth_drv_sc *sc;

	if (strlen(cmd) >= sizeof(buf))
		return -1;
	strcpy(buf, cmd);
	memset(&param, 0, sizeof(param));
	param.u.data.pointer = buf;
	param.u.data.length = strlen(buf);
	for (t = &__NETDEVTAB__[0]; t != &__NETDEVTAB_END__; t++) {
		sc = (struct eth_drv_sc *)t->device_instance;
		if (sc && sc->dev_name && strcmp(sc->dev_name, ifn) == 0) {
#ifdef CONFIG_AP_SUPPORT
			rt28xx_ap_ioctl(sc, RTPRIV_IOCTL_SET, (caddr_t)&param);
#endif
			return 0;
		}
	}
	return -1;
}

/* 1 if an address was seen in use for the client: DHCP, ARP, mDNS or NetBIOS
 * (tcpip/sys/net/if_ethersubr.c), otherwise the device's ARP table. A DHCP request with no
 * answer does not count: clients ask for their old address before the uplink is there */
static int lan_client_has_address(const unsigned char *mac)
{
	extern unsigned int dhcp_snoop_confirmed(const unsigned char *mac);
	unsigned int arp_ip = 0;
	char m[6];

	if (urj_has_address(ntohl(dhcp_snoop_confirmed(mac))))
		return 1;
	memcpy(m, mac, 6);
	netarp_get_one_by_mac(&arp_ip, m);
	return urj_has_address(ntohl(arp_ip));
}

/* Called every second by the button thread (init/btn_func.c): at the first uplink connection
 * after boot, the clients of the bridged networks still without an address join again */
void lan_rejoin_poll(void)
{
	static struct urj_state st;
	struct wifi_ui_client *c;
	unsigned long now_s = (unsigned long)(cyg_current_time() / 100);
	char ifn[8], cmd[40];
	int i, n, count = 0;

	/* the first seconds are left to the start of the Wi-Fi driver */
	if (st.phase == URJ_DONE || now_s < 10 || !urj_due(&st, lan_uplink_connected(), now_s))
		return;
	/* the page is applying the Wi-Fi settings: asked again the next second */
	if (wifi_ui_is_busy())
		return;
	c = malloc(sizeof(*c) * WIFI_UI_MAX_CLIENTS);
	if (!c)
		return;
	st.phase = URJ_DONE;
	/* in router modes the clients have the device's own DHCP */
	n = net_extra_bridge_base() ? wifi_ui_get_clients(health_wifi_dev(), c, WIFI_UI_MAX_CLIENTS) : 0;
	for (i = 0; i < n; i++) {
		if (!urj_pick(!net_extra_routed(c[i].apidx + 1, 0, 0), c[i].connected, now_s - st.up_s, 0) ||
		    lan_client_has_address(c[i].mac))
			continue;
		snprintf(ifn, sizeof(ifn), "ra%d", c[i].apidx);
		snprintf(cmd, sizeof(cmd), "DisConnectSta=%02x:%02x:%02x:%02x:%02x:%02x",
			c[i].mac[0], c[i].mac[1], c[i].mac[2], c[i].mac[3], c[i].mac[4], c[i].mac[5]);
		if (!wlan_drv_set(ifn, cmd))
			count++;
	}
	free(c);
	if (count)
		diag_printf("Wi-Fi uplink connected: %d clients without an address disconnected to join again\n", count);
}

/*
 * Settings for the clients of the device's Wi-Fi networks, applied with driver commands
 * after every Wi-Fi start and when they are saved on the page (no restart):
 * - devices list (init/wifi_acl.c): a network open only to the allowed devices gets the allowed
 *   devices that apply to it as "allow", the others the blocked devices that apply to it as
 *   "deny"; devices refused are also disconnected;
 * - minimum client signal per network (SYS_RSSI_NET, list of 7; while it is empty the older
 *   global SYS_RSSI_MIN applies to every network): new connections refused below it, connected
 *   clients disconnected 5 dB below it (hysteresis, so a client at the edge does not flap);
 * - speed limit per client (SYS_RATE_DOWN / SYS_RATE_UP, in the bridge).
 */
/* 1 if Wi-Fi network n (1-7) is switched off on the page (SYS_NET_OFF, e.g. "1,3") */
int wlan_net_off(int n)
{
	char v[CFG_STR_MAX_SZ + 1];

	if (n < 1 || n > 7)
		return 0;
	v[0] = 0;
	CFG_get_str(CFG_SYS_NET_OFF, v);
	return strchr(v, '0' + n) != NULL;
}

/* One run at a time: the access list is rebuilt with several driver commands (policy off, clear,
 * entries, policy on), so two runs at once (the web server, the group thread, the Wi-Fi start)
 * could interleave and leave a half-built list or a wrong policy.
 * Lock order: the settings lock (group_cfg_lock) and the web server POST lock come BEFORE this
 * mutex; this mutex is a leaf: the body takes no other mutex (no group_cfg_lock, no
 * fw_reload_lock, no cfg save lock), only the short scheduler lock inside CFG_get_str and the
 * driver's own locks, so no cycle is possible. It is created on first use under the scheduler
 * lock, so it exists before any caller (httpd, group, Wireless_start) runs the body. */
static cyg_mutex_t wlan_apply_mx;
static volatile int wlan_apply_mx_ok;

static void wlan_apply_runtime_locked(void);

void wlan_apply_runtime(void)
{
	cyg_scheduler_lock();
	if (!wlan_apply_mx_ok) {
		cyg_mutex_init(&wlan_apply_mx);
		wlan_apply_mx_ok = 1;
	}
	cyg_scheduler_unlock();
	cyg_mutex_lock(&wlan_apply_mx);
	wlan_apply_runtime_locked();
	cyg_mutex_unlock(&wlan_apply_mx);
}

static void wlan_apply_runtime_locked(void)
{
	extern void bdg_ratelimit_set(unsigned int down_mbps, unsigned int up_mbps);
	char v[CFG_STR_MAX_SZ + 1], ifn[8], cmd[48], nets_txt[16], rnet[CFG_STR_MAX_SZ + 1], rlog[ACL_NETS * 4 + 1];
	struct dev_ent *dev;
	unsigned char (*macs)[6];
	int n, count, rssi, ndev = 0, i, nmac, policy = 0;
	unsigned int down, up, nets;
	/* static: the caller's mutex keeps one run at a time, and thread stacks are small */
	static char hidden_list[CFG_STR_MAX_SZ + 1], isolate_list[CFG_STR_MAX_SZ + 1];
	const char *hp = hidden_list, *ip = isolate_list;

	v[0] = 0;
	CFG_get_str(CFG_WLN_BssidNum, v);
	count = atoi(v);
	if (count < 1 || count > 7)
		count = 1;
	dev = malloc(DEV_MAX * sizeof(*dev));
	macs = malloc(DEV_MAX * sizeof(*macs));
	if (dev && macs)
		ndev = dev_load(dev);
	else
		diag_printf("Wi-Fi clients: no memory for the devices list, access lists left as they were\n");
	nets = acl_allow_nets();
	v[0] = 0;
	CFG_get_str(CFG_SYS_RSSI_MIN, v);
	rnet[0] = 0;
	CFG_get_str(CFG_SYS_RSSI_NET, rnet);
	rlog[0] = 0;
	/* "0;0;..." one item per network, the first = network 1; a missing one is 0 */
	hidden_list[0] = isolate_list[0] = 0;
	CFG_get_str(CFG_WLN_HideSSID, hidden_list);
	CFG_get_str(CFG_WLN_NoForwarding, isolate_list);
	for (n = 0; n < count; n++) {
		int hide = hp && atoi(hp), isolate = ip && atoi(ip);

		if (hp && (hp = strchr(hp, ';')))
			hp++;
		if (ip && (ip = strchr(ip, ';')))
			ip++;
		snprintf(ifn, sizeof(ifn), "ra%d", n);
		rssi = rssi_net_get(rnet, v, n + 1);
		snprintf(rlog + strlen(rlog), sizeof(rlog) - strlen(rlog), "%s%d", n ? ";" : "", rssi);
		/* policy off while the list is rebuilt: the driver checks the connected clients at
		 * every change, so clearing the list of an "allow" network would drop them all */
		/* without the list the driver keeps its list and policy: touching either could admit
		 * blocked devices. Network 1 switched off needs no list: it must be empty */
		if ((dev && macs) || (n == 0 && wlan_net_off(1))) {
			wlan_drv_set(ifn, "AccessPolicy=0");
			wlan_drv_set(ifn, "ACLClearAll=1");
		}
		/* clients of the network isolated from each other */
		wlan_drv_set(ifn, isolate ? "NoForwarding=1" : "NoForwarding=0");
		if (n == 0) {
			/* network 1 switched off: ra0 must stay up for the Wi-Fi uplink (apcli0),
			 * so it becomes a hidden network with an empty "allow" list: nobody can
			 * join, connected clients are dropped. The beacon is rebuilt at every
			 * interval, so the hidden name applies at once. Networks 2-7 are taken
			 * down instead (sched_net_apply). */
			if (wlan_net_off(1)) {
				wlan_drv_set(ifn, "HideSSID=1");
				wlan_drv_set(ifn, "AccessPolicy=1");
				continue;
			}
		}
		wlan_drv_set(ifn, hide ? "HideSSID=1" : "HideSSID=0");
		/* the devices that apply to this network: policy 1 "allow" with the allowed ones (even
		 * none: then nobody joins) on a network open only to them, else policy 2 "deny" with
		 * the blocked ones, off (0) when none is blocked */
		nmac = dev && macs ? dev_acl_build(dev, ndev, n + 1, nets, macs, &policy) : 0;
		for (i = 0; i < nmac; i++) {
			char mac[18];
			acl_mac_format(macs[i], mac);
			snprintf(cmd, sizeof(cmd), "ACLAddEntry=%s", mac);
			wlan_drv_set(ifn, cmd);
		}
		snprintf(cmd, sizeof(cmd), "AccessPolicy=%d", policy);
		if (dev && macs)
			wlan_drv_set(ifn, cmd);
		snprintf(cmd, sizeof(cmd), "AssocReqRssiThres=%d", rssi);
		wlan_drv_set(ifn, cmd);
		snprintf(cmd, sizeof(cmd), "KickStaRssiLow=%d", rssi ? rssi - 5 : 0);
		wlan_drv_set(ifn, cmd);
	}
	v[0] = 0;
	CFG_get_str(CFG_SYS_RATE_DOWN, v);
	down = (unsigned int)atoi(v);
	v[0] = 0;
	CFG_get_str(CFG_SYS_RATE_UP, v);
	up = (unsigned int)atoi(v);
	bdg_ratelimit_set(down <= 1000 ? down : 0, up <= 1000 ? up : 0);
	acl_nets_format(nets, nets_txt);
	diag_printf("Wi-Fi clients: %d devices listed, networks only for the allowed devices: %s, minimum signal per network %s dBm (0 = off), speed limit %u/%u Mbps (0 = none)\n",
		ndev, nets_txt[0] ? nets_txt : "none", rlog, down, up);
	free(dev);
	free(macs);
}

extern void sched_net_reset(void);

/* The driver connects again to a main router whose broadcasts stop arriving, unless the unit
 * says otherwise: a router that keeps its devices isolated never sends the probes back */
static void wlan_uplink_rejoin(void)
{
	char v[CFG_STR_MAX_SZ + 1];	/* CFG_get_str copies without a limit */

	v[0] = 0;
	CFG_get_str(CFG_WAN_UPLINK_REJOIN, v);
	wlan_drv_set("ra0", strcmp(v, "0") ? "UplinkRejoin=1" : "UplinkRejoin=0");
}

int Wireless_start()
{
	char str[20];
	char ifName[IFNAMSIZ];
    char *pEnd;
    int value = 0;
    int i;
    cyg_bool_t result;
    cyg_netdevtab_entry_t *t;
    struct eth_drv_sc *sc;
    struct iwreq param;
    int debugMode = 0;    
#ifdef CONFIG_BRIDGE
	char temp_cfg[256];
	extern char bridge_cfg[256];
	extern int net_vlan_id(int n);
	extern void net_l2only_add(const char *ifname);
#endif
    
	result = netif_up("ra0");
    if (!result)
                return -1;
    
#ifdef CONFIG_BRIDGE
	/* network 1 as its own NAT network (bridge-based setups) stays out */
	if (!net_extra_routed(1, 0, 0)) {
		sprintf(temp_cfg, "%s, %s", bridge_cfg, "ra0");
		sprintf(bridge_cfg, "%s", temp_cfg);
	}
#endif

    //Multiple BSS    
    CFG_get_strn(CFG_WLN_BssidNum, str, sizeof str);
    value = strtol(str, &pEnd, 10);
	if(value > 16) return -1;
    for (i = 1; i < value; i++)
    {
        sprintf(ifName, "ra%d", i);
        result = netif_up(ifName);
#ifdef CONFIG_BRIDGE
	/* routed extra networks (net_extra.c) stay out of the LAN bridge; the
	 * one the Ethernet port belongs to forms its own cluster with the port */
	if (result && net_vlan_id(i + 1)) {
		/* 802.1Q VLAN on the Ethernet port (eth_ra305x vlanN): the SSID and the
		 * tagged interface form a cluster of their own (10 + network, apart from
		 * the routed ones), plain layer 2 towards the main router: the device
		 * keeps no address there and takes no frame for itself from it */
		char vif[8];
		snprintf(vif, sizeof vif, "vlan%d", i + 1);
		if (netif_up(vif)) {
			snprintf(temp_cfg, sizeof temp_cfg, "%s, ra%d:%d, %s:%d", bridge_cfg, i, 10 + i + 1, vif, 10 + i + 1);
			snprintf(bridge_cfg, sizeof bridge_cfg, "%s", temp_cfg);
			snprintf(ifName, sizeof ifName, "ra%d", i);
			net_l2only_add(ifName);
			net_l2only_add(vif);
			diag_printf("net: network %d bridged with %s (VLAN %d)\n", i + 1, vif, net_vlan_id(i + 1));
		} else
			diag_printf("net: network %d: %s missing, VLAN %d not applied\n", i + 1, vif, net_vlan_id(i + 1));
	} else if (result && !net_extra_routed(i + 1, 0, 0)) {
		sprintf(temp_cfg, "%s, ra%d", bridge_cfg, i);
		sprintf(bridge_cfg, "%s", temp_cfg);
	} else if (result && net_extra_eth_net() == i + 1) {
		sprintf(temp_cfg, "%s, ra%d:%d, %s:%d", bridge_cfg, i, i + 1, NET_EXTRA_ETH, i + 1);
		sprintf(bridge_cfg, "%s", temp_cfg);
	}
#endif
    }

    //Apcli
    CFG_get_strn(CFG_WLN_ApCliEnable, str, sizeof str);
    value = strtol(str, &pEnd, 10);
    if (value)
    {
        sprintf(ifName, "apcli0");
        result = netif_up(ifName);
        if (result) {
            /* The driver reads ApCliBssid only as a runtime command, never
             * from the profile: without this the uplink is chosen by name
             * alone and may join (or stay stuck on) another access point. */
            extern int CmdIwpriv(int argc, char *argv[]);
            char bssid[40], arg[64];
            char *av[3];
            bssid[0] = 0;
            CFG_get_strn(CFG_WLN_ApCliBssid, bssid, sizeof bssid);
            if (strlen(bssid) == 17) {
                snprintf(arg, sizeof arg, "ApCliBssid=%s", bssid);
                av[0] = "apcli0"; av[1] = "set"; av[2] = arg;
                CmdIwpriv(3, av);
            }
        }
#ifdef CONFIG_BRIDGE
    if ((result) && ((opmode == 1) || (opmode == 3))) {
			sprintf(temp_cfg, "%s, %s", bridge_cfg, "apcli0");
			sprintf(bridge_cfg, "%s", temp_cfg);
	}
#endif
    }

    //Wds
    CFG_get_strn(CFG_WLN_WdsEnable, str, sizeof str);
    value = strtol(str, &pEnd, 10);
    if (value)
    {
        for (i = 0; i < 4; i++)
        {
            sprintf(ifName, "wds%d", i);
            result = netif_up(ifName);
#ifdef CONFIG_BRIDGE
	if (result) {
			sprintf(temp_cfg, "%s wds%d", bridge_cfg, i);
			sprintf(bridge_cfg, "%s", temp_cfg);
	}								 
#endif
        }
    }

    //Debug Mode
    CFG_get_strn(CFG_LOG_MODE, str, sizeof str);
    value = strtol(str, &pEnd, 10);
    if  (value & 0x02)
        debugMode = 3;
    else
        debugMode = 1;
    /* level chosen on the page (SYS_DRV_LOG "0".."4") takes precedence and stays
     * until changed there: also kept when the Wi-Fi restarts */
    {
        char lv[CFG_STR_MAX_SZ + 1];	/* CFG_get_str copies without a limit */
        lv[0] = 0;
        CFG_get_str(CFG_SYS_DRV_LOG, lv);
        if (lv[0] >= '0' && lv[0] <= '4' && !lv[1])
            debugMode = lv[0] - '0';
    }

    sprintf(ifName, "Debug=%d", debugMode);
	param.u.data.pointer = ifName;
	param.u.data.length = strlen(ifName);    
	for (t = &__NETDEVTAB__[0]; t != &__NETDEVTAB_END__; t++) 
	{
		sc = (struct eth_drv_sc *)t->device_instance;
		if (strcmp(sc->dev_name, "ra0") == 0) {
#ifdef CONFIG_AP_SUPPORT			
    		rt28xx_ap_ioctl(sc, RTPRIV_IOCTL_SET, (caddr_t)&param);
#endif
#ifdef CONFIG_STA_SUPPORT			
			rt28xx_sta_ioctl(sc, RTPRIV_IOCTL_SET, (caddr_t)&param);
#endif

			break;
        }
	}

	wlan_uplink_rejoin();
	wlan_apply_runtime(); /* blocked devices, minimum signal, speed limit */
	net_extra_apply(); /* addresses and DHCP of routed extra networks */
	{
		/* port forwarding from the networks whose interfaces are up only now */
		extern void pf_nat_sync(void);
		pf_nat_sync();
	}
	/* the networks above are all up again: the next schedule pass switches off the ones that must stay off */
	sched_net_reset();
	return 0;
}

int WLAN_start(int cmd)
{
	switch (cmd)
	{
		case 0:
			Wireless_down();
			break;

		case 2:
			Wireless_down();
			Wireless_start();
			break;

		case 1:
		default:
			Wireless_start();
			break;
	}

	return 0;
}
#endif // CONFIG_WIRELESS //

int LAN_show(void)
{
	return 0;
}


void lo_set_ip(void)
{
	buid_ip_set(&lo_ip_set, lo_name, inet_addr("127.0.0.1"), inet_addr("255.0.0.0")
			, 0, 0 , 0, 0, STATICMODE, NULL, NULL );
			
	netif_cfg(lo_name, &lo_ip_set);
}

