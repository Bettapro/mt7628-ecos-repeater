




#include <stdlib.h>
#include <stdio.h>
#include <unistd.h>
#include <string.h>
#include <signal.h>
#include <time.h>
#include <stdarg.h>


#ifndef __ECOS 
#include <net/if_arp.h>
#include <linux/if.h>			/* for IFNAMSIZ and co... */
#include <linux/wireless.h>
#include <syslog.h>
#include <netpacket/packet.h>
#include <sys/ioctl.h>
#include <netinet/in.h>
#include <sys/types.h>
#include <sys/socket.h>
#else
#include <network.h>
#include <sys/types.h>
#include <cyg/kernel/kapi.h>
#include <cyg/io/flash.h>
#include <cyg/infra/diag.h>
#include <ifaddrs.h>
#include <cyg/io/eth/eth_drv_stats.h>
#include <cyg/io/eth/eth_drv.h>
#include <cyg/io/eth/netdev.h>
#include <pkgconf/system.h>

#include <sys/mbuf.h>
#include <cyg/hal/hal_if.h>     // For CYGACC_CALL_IF_DELAY_US
#include <cyg/hal/hal_cache.h>  // For HAL_DCACHE_INVALIDATE
#include <cyg/io/eth/netdev.h>  // For struct eth_drv_sc
#include <cfg_id.h>
#include <net/netisr.h>
#endif

#include "rtdot1x.h"
#include "eloop.h"
#include "ieee802_1x.h"
#include "eapol_sm.h"
#include "ap.h"
#include "sta_info.h"
#include "radius_client.h"
#include "dot1xconfig.h"
#include "lvwr_dot1x.h"

//#define RT2860AP_SYSTEM_PATH   "/etc/Wireless/RT2860AP/RT2860AP.dat"

#define MemPool_TYPE_Header 3
#define MemPool_TYPE_CLUSTER 4
#define BUFFER_HEAD_RESVERD 64

extern	u_long mbtypes[];			/* XXX */
extern  struct	mbstat mbstat;
extern  union	mcluster *mclfree;
extern	char *mclrefcnt;


extern int rt28xx_ap_ioctl(
	PNET_DEV	pEndDev, 
	int			cmd, 
	caddr_t		pData);

struct hapd_interfaces {
	int count;
	rtapd **rtapd;
};
#ifdef LINUX
u32    RTDebugLevel = RT_DEBUG_ERROR;
#endif

#ifdef __ECOS
static Boolean Dot_Running=FALSE;
u32    DOT1X_RTDebugLevel = RT_DEBUG_ERROR;
#define STACK_SIZE 8192*2
//(CYGNUM_HAL_STACK_SIZE_MINIMUM)

//int Is_term;

/* the daemon runs only with WPA-Enterprise/802.1X: its stack is taken from
   the heap on start and given back once the thread is deleted */
static unsigned char	*Dot1x_main_stack;
static Boolean	dot1x_thread_created=FALSE;
cyg_handle_t dot1x_thread;
cyg_thread dot1x_thread_struct;

struct hapd_interfaces interfaces;

/* one bit per raN: networks with 802.1X security, and among them those with a RADIUS
   server while the daemon is serving (0 otherwise). Frames of other origin are dropped. */
static unsigned char	dot1x_ent_mask;
unsigned char	dot1x_bss_mask;
#endif
#ifdef __ECOS
/*
	Network thread. Every access to the daemon state belongs to the daemon
	thread, so the frames stay in dot1xintrq until Dot1x_poll() takes them.
	Frames are dropped here while nobody serves them.
*/
static void dot1xintr(void)
{
	struct mbuf *m;
	int s;

	while (!dot1x_bss_mask || lvwr_1x_queue_over(dot1xintrq.ifq_len))
	{
		s = splimp();
		IF_DEQUEUE(&dot1xintrq, m);
		splx(s);
		if (m == NULL)
			break;
		m_freem(m);
	}
}
#endif
#ifdef LINUX
u16	RTMPCompareMemory(void *pSrc1,void *pSrc2, u16 Length)
{
	char *pMem1;
	char *pMem2;
	u16	Index = 0;

	pMem1 = (char*) pSrc1;
	pMem2 = (char*) pSrc2;

	for (Index = 0; Index < Length; Index++)
	{
		if (pMem1[Index] > pMem2[Index])
			return (1);
		else if (pMem1[Index] < pMem2[Index])
			return (2);
	}

	// Equal
	return (0);
}
#endif //LINUX

int RT_ioctl(
		int 			sid, 
		int 			param, 
		char  			*data, 
		int 			data_len, 
		char 			*prefix_name, 
		unsigned char 	apidx, 
		int 			flags)
{
    char			name[12];
    int				ret = 1;
    struct iwreq	wrq;

#ifdef __ECOS
	cyg_netdevtab_entry_t *t;
	struct eth_drv_sc *sc;
	int found = 0;
#endif

	memset(name,'\0',12);
    	sprintf(name, "ra%d", apidx);
    	name[3] = '\0';
    	wrq.u.data.flags = flags;
	wrq.u.data.length = data_len;
    	wrq.u.data.pointer = (caddr_t) data;
#ifdef __ECOS
	for (t = &__NETDEVTAB__[0]; t != &__NETDEVTAB_END__; t++) 
	{
		sc = (struct eth_drv_sc *)t->device_instance;
		if (strcmp(sc->dev_name, name) == 0) {
			found =1;
			break;
	        }
	}

	if ( found == 1 )
	{
#ifdef CONFIG_AP_SUPPORT	
		if ((ret=rt28xx_ap_ioctl(sc, param, (caddr_t)&wrq)) < 0)
		{
			diag_printf("RTPRIV_IOCTL_SET has error.\n");
		}
#endif		
	}
	else
	{
		diag_printf("Can't find ra0.\n");
		ret=1;
	}
		
#endif//__ECOS
#ifdef LINUX
    ret = ioctl(sid, param, &wrq);	
 #endif
    return ret;
}

void dot1x_set_IdleTimeoutAction(
		rtapd *rtapd,
		struct sta_info *sta,
		u32		idle_timeout)
{
	DOT1X_IDLE_TIMEOUT dot1x_idle_time;

	memset(&dot1x_idle_time, 0, sizeof(DOT1X_IDLE_TIMEOUT));

	memcpy(dot1x_idle_time.StaAddr, sta->addr, MAC_ADDR_LEN);
	
	dot1x_idle_time.idle_timeout = 
		((idle_timeout < DEFAULT_IDLE_INTERVAL) ? DEFAULT_IDLE_INTERVAL : idle_timeout);

	if (RT_ioctl(rtapd->ioctl_sock, 
				 RT_PRIV_IOCTL, 
				 (char *)&dot1x_idle_time, 
				 sizeof(DOT1X_IDLE_TIMEOUT), 
				 rtapd->prefix_wlan_name, sta->ApIdx, 
				 RT_OID_802_DOT1X_IDLE_TIMEOUT))
	{				   
    	DBGPRINT(RT_DEBUG_ERROR,"Failed to RT_OID_802_DOT1X_IDLE_TIMEOUT\n");
    	return;
	}   

}

#ifdef __ECOS
/* one Ethernet frame received on raN, on the daemon thread */
static void Dot1x_handle_frame(rtapd *rtapd, u8 apidx, u8 *buf, int len)
{
	priv_rec *rec = (priv_rec*)buf;
	u8 *sa = rec->saddr, *pos = rec->xframe;
	size_t left = len - LVWR_1X_ETH_HLEN;
	u16 ethertype = (rec->ethtype[0] << 8) | rec->ethtype[1];

	/* WPA2 pre-authentication is not supported */
	if (ethertype != ETH_P_PAE)
		return;
	if (apidx >= rtapd->conf->SsidNum ||
		memcmp(rec->daddr, rtapd->own_addr[apidx], ETH_ALEN) != 0)
		return;

	if (lvwr_1x_is_command(pos, left))
	{
		struct sta_info *s;

		if (pos[5] != DOT1X_DISCONNECT_ENTRY)
			return;
		s = rtapd->sta_hash[STA_HASH(sa)];
		while (s != NULL && memcmp(s->addr, sa, 6) != 0)
			s = s->hnext;
		if (s)
		{
			DBGPRINT(RT_DEBUG_TRACE,"This station(%02x:%02x:%02x:%02x:%02x:%02x) is removed.\n", MAC2STR(sa));
			Ap_free_sta(rtapd, s);
		}
		return;
	}

	/* Process the general EAP packet */
	ieee802_1x_receive(rtapd, sa, &apidx, pos, left, ethertype, -1);
}

/* daemon thread, between two waits of the event loop */
void Dot1x_poll(void)
{
	struct mbuf *m;
	struct ifnet *ifp;
	unsigned char *buf;
	int s, n, len;

	if (!dot1x_bss_mask)
		return;

	/* a bounded batch, so that a flood does not starve the timers */
	for (n = 0; n < LVWR_1X_QUEUE_MAX; n++)
	{
		s = splimp();
		IF_DEQUEUE(&dot1xintrq, m);
		splx(s);
		if (m == NULL)
			break;

		ifp = (m->m_flags & M_PKTHDR) ? m->m_pkthdr.rcvif : NULL;
		len = ifp ? m->m_pkthdr.len : -1;
		if (ifp && len >= 0 && len <= LVWR_1X_BODY_MAX &&
			lvwr_1x_frame_wanted(dot1x_bss_mask, ifp->if_name, ifp->if_unit) &&
			(buf = malloc(LVWR_1X_ETH_HLEN + len)) != NULL)
		{
			/* the Ethernet header precedes the data of the first mbuf */
			memcpy(buf, mtod(m, unsigned char *) - LVWR_1X_ETH_HLEN, LVWR_1X_ETH_HLEN);
			m_copydata(m, 0, len, (caddr_t)(buf + LVWR_1X_ETH_HLEN));
			Dot1x_handle_frame(interfaces.rtapd[0], ifp->if_unit, buf, LVWR_1X_ETH_HLEN + len);
			free(buf);
		}
		m_freem(m);
	}
}
#endif


int Apd_init_sockets(rtapd *rtapd)
{
DBGPRINT(RT_DEBUG_TRACE, "===>Apd_init_sockets\n");
    struct ifreq ifr;
#ifndef __ECOS
	struct sockaddr_ll baddr;
#else
	struct protoent *p;
	struct sockaddr_in addr;
	char buf[6];
	//buf = (char *) malloc(6);

#endif
    int i;

	// 3. Get wireless interface MAC address
    for(i = 0; i < rtapd->conf->SsidNum; i++)
    {

    	memset(&ifr, 0, sizeof(ifr));
		sprintf(ifr.ifr_name, "%s%d",rtapd->prefix_wlan_name, i);
#ifdef LINUX 
		int s = -1;
	
		s = socket(AF_INET, SOCK_DGRAM, 0); 

		if (s < 0)
        {
            perror("socket[AF_INET,SOCK_DGRAM]");
    		return -1;
        }

    	//sprintf(ifr.ifr_name, "ra%d", i);
    
		// Get MAC address
    	if (ioctl(s, SIOCGIFHWADDR, &ifr) != 0)
    	{
        	perror("ioctl(SIOCGIFHWADDR)");
			close(s);
        	return -1;
    	}

    	DBGPRINT(RT_DEBUG_INFO," Device %s has ifr.ifr_hwaddr.sa_family %d\n",ifr.ifr_name, ifr.ifr_hwaddr.sa_family);
		if (ifr.ifr_hwaddr.sa_family != ARPHRD_ETHER)
    	{
			DBGPRINT(RT_DEBUG_ERROR,"IF-%s : Invalid HW-addr family 0x%04x\n", ifr.ifr_name, ifr.ifr_hwaddr.sa_family);
			close(s);
			return -1;
		}

		memcpy(rtapd->own_addr[i], ifr.ifr_hwaddr.sa_data, ETH_ALEN);
#endif

#ifdef __ECOS
    	memset(buf, 0, 6);
	if((RT_ioctl(0, RT_PRIV_IOCTL, buf, 6, rtapd->prefix_wlan_name, i, RT_OID_802_11_MAC_ADDRESS)) != 0)
	{
		DBGPRINT(RT_DEBUG_ERROR,"ioctl failed for RT_OID_802_11_MAC_ADDRESS(len=%d, ifname=%s%d)\n", 6, rtapd->prefix_wlan_name,i);
		//free(buf);
		return -1;
	}
	memcpy(rtapd->own_addr[i], buf, ETH_ALEN);
	//free(buf);
#endif
    	DBGPRINT(RT_DEBUG_TRACE, "IF-%s MAC Address = " MACSTR "\n", ifr.ifr_name, MAC2STR(rtapd->own_addr[i]));

#ifdef LINUX 
		close(s);
#endif
	}	

DBGPRINT(RT_DEBUG_TRACE, "<===Apd_init_sockets\n");
	return 0;
}

static void Apd_cleanup(rtapd *rtapd)
{
	int i;

	for (i = 0; i < MAX_MBSSID_NUM; i++)
	{
		if (rtapd->wlan_sock[i] >= 0)
			close(rtapd->wlan_sock[i]);
		if (rtapd->eth_sock[i] >= 0)
			close(rtapd->eth_sock[i]);	
		if (rtapd->radius && rtapd->radius->mbss_auth_serv_sock[i] >=0)
			close(rtapd->radius->mbss_auth_serv_sock[i] );
	}	
	if (rtapd->ioctl_sock >= 0)
		close(rtapd->ioctl_sock);
    
	Radius_client_deinit(rtapd);

	Config_free(rtapd->conf);
	rtapd->conf = NULL;

	free(rtapd->prefix_wlan_name);
}

static int Apd_setup_interface(rtapd *rtapd)
{   
#if MULTIPLE_RADIUS
	int		i;
#endif
	DBGPRINT(RT_DEBUG_TRACE, "===>Apd_setup_interface\n");
	if (Apd_init_sockets(rtapd))
		return -1;    
    
	if (Radius_client_init(rtapd))
    {
		DBGPRINT(RT_DEBUG_ERROR,"RADIUS client initialization failed.\n");
		return -1;
	}

	if (ieee802_1x_init(rtapd))
    {
		DBGPRINT(RT_DEBUG_ERROR,"IEEE 802.1X initialization failed.\n");
		return -1;
	}
#if MULTIPLE_RADIUS
	for (i = 0; i < rtapd->conf->SsidNum; i++)
		DBGPRINT(RT_DEBUG_TRACE,"auth_serv_sock[%d] = %d\n", i, rtapd->radius->mbss_auth_serv_sock[i]);
#else	
    DBGPRINT(RT_DEBUG_TRACE,"rtapd->radius->auth_serv_sock = %d\n",rtapd->radius->auth_serv_sock);
#endif

	DBGPRINT(RT_DEBUG_TRACE, "<===Apd_setup_interface\n");
	return 0;
}

#ifndef __ECOS
static void usage(void)
{
	DBGPRINT(RT_DEBUG_OFF, "USAGE :  	rtdot1xd [optional command]\n");
	DBGPRINT(RT_DEBUG_OFF, "[optional command] : \n");
	DBGPRINT(RT_DEBUG_OFF, "-i <card_number> : indicate which card is used\n");
	DBGPRINT(RT_DEBUG_OFF, "-d <debug_level> : set debug level\n");
	
	exit(1);
}
#endif
static rtapd * Apd_init(const char *prefix_name)
{
	rtapd *rtapd;
	int		i;
	DBGPRINT(RT_DEBUG_TRACE,"Enter Apd_init\n");
	rtapd = malloc(sizeof(*rtapd));
	if (rtapd == NULL)
    {
		DBGPRINT(RT_DEBUG_ERROR,"Could not allocate memory for rtapd data\n");
		goto fail;
	}
	memset(rtapd, 0, sizeof(*rtapd));

	rtapd->prefix_wlan_name = strdup(prefix_name);
	if (rtapd->prefix_wlan_name == NULL)
    {
		DBGPRINT(RT_DEBUG_ERROR,"Could not allocate memory for prefix_wlan_name\n");
		goto fail;
	}

    // init ioctl socket
    rtapd->ioctl_sock = socket(PF_INET, SOCK_DGRAM, 0);
    if (rtapd->ioctl_sock < 0)
    {
	    DBGPRINT(RT_DEBUG_ERROR,"Could not init ioctl socket \n");	
	    goto fail;
    }
   

	rtapd->conf = Config_read(rtapd->ioctl_sock, rtapd->prefix_wlan_name);
	if (rtapd->conf == NULL)
    {
		DBGPRINT(RT_DEBUG_ERROR,"Could not allocate memory for rtapd->conf \n");
		goto fail;
	}

	for (i = 0; i < MAX_MBSSID_NUM; i++)
	{
		rtapd->wlan_sock[i] = -1;
		rtapd->eth_sock[i] = -1;
	}
	return rtapd;

fail:
	if (rtapd) {		
		if (rtapd->conf)
			Config_free(rtapd->conf);

		if (rtapd->prefix_wlan_name)
			free(rtapd->prefix_wlan_name);

		free(rtapd);
	}
	return NULL;
	
}

static void Handle_usr1(int sig, void *eloop_ctx, void *signal_ctx)
{
	struct hapd_interfaces *rtapds = (struct hapd_interfaces *) eloop_ctx;
	struct rtapd_config *newconf;
	int i;

	DBGPRINT(RT_DEBUG_TRACE,"Reloading configuration\n");
	for (i = 0; i < rtapds->count; i++)
    {
		rtapd *rtapd = rtapds->rtapd[i];
		newconf = Config_read(rtapd->ioctl_sock, rtapd->prefix_wlan_name);
		if (newconf == NULL)
        {
			DBGPRINT(RT_DEBUG_ERROR,"Failed to read new configuration file - continuing with old.\n");
			continue;
		}

		/* TODO: update dynamic data based on changed configuration
		 * items (e.g., open/close sockets, remove stations added to
		 * deny list, etc.) */
		Radius_client_flush(rtapd);
		Config_free(rtapd->conf);
		rtapd->conf = newconf;
        Apd_free_stas(rtapd);

#if MULTIPLE_RADIUS
		for (i = 0; i < MAX_MBSSID_NUM; i++)
			rtapd->radius->mbss_auth_serv_sock[i] = -1;
#else
		rtapd->radius->auth_serv_sock = -1;
#endif

	    if (Radius_client_init(rtapd))
        {
		    DBGPRINT(RT_DEBUG_ERROR,"RADIUS client initialization failed.\n");
		    return;
	    }
#if MULTIPLE_RADIUS
		for (i = 0; i < rtapd->conf->SsidNum; i++)
			DBGPRINT(RT_DEBUG_TRACE, "auth_serv_sock[%d] = %d\n", i, rtapd->radius->mbss_auth_serv_sock[i]);
#else
        DBGPRINT(RT_DEBUG_TRACE,"rtapd->radius->auth_serv_sock = %d\n",rtapd->radius->auth_serv_sock);
#endif
	}
}

void Handle_term(int sig, void *eloop_ctx, void *signal_ctx)
{
	//FILE    *f;
	//char    buf[256], *pos;
	//int     line = 0, i;
    //int     filesize,cur = 0;
    //char    *ini_buffer;             /* storage area for .INI file */

	DBGPRINT(RT_DEBUG_ERROR,"Signal %d received - terminating\n", sig);
	eloop_terminate();
}

#ifdef LINUX
int main(int argc, char *argv[])
#endif //LINUX//
#ifdef __ECOS
static void Cyg_DOT1X(cyg_addrword_t param)
#endif //__ECOS//
{
        int ret = 1, i;
        pid_t auth_pid=1;
        char prefix_name[IFNAMSIZ+1];


  	strcpy(prefix_name, "ra");
        DBGPRINT(RT_DEBUG_ERROR,"Start DOT1X Thread....\n");

        // set number of configuration file 1
        interfaces.count = 1;
        interfaces.rtapd = malloc(sizeof(rtapd *));
        if (interfaces.rtapd == NULL)
        {
            DBGPRINT(RT_DEBUG_ERROR,"malloc failed\n");
            cyg_thread_exit();
        }
        eloop_init(&interfaces);
        interfaces.rtapd[0] = Apd_init(prefix_name);
        if (!interfaces.rtapd[0])
            goto out;

        if (Apd_setup_interface(interfaces.rtapd[0]))
                goto out;

        if (!eloop_terminated())
        {
                rtapd *apd = interfaces.rtapd[0];
                unsigned char mask = 0;

                for (i = 0; i < apd->conf->SsidNum; i++)
                        if (apd->conf->mbss_auth_server[i] && apd->radius->mbss_auth_serv_sock[i] >= 0)
                                mask |= 1 << i;
                dot1x_bss_mask = mask & dot1x_ent_mask;
        }

        eloop_run();

        dot1x_bss_mask = 0;
        Apd_free_stas(interfaces.rtapd[0]);
        ret=0;
        
out:
        for (i = 0; i < interfaces.count; i++)
        {
                if (!interfaces.rtapd[i])
                        continue;

                Apd_cleanup(interfaces.rtapd[i]);
                free(interfaces.rtapd[i]);
        }

        free(interfaces.rtapd);
        interfaces.rtapd = NULL;
        eloop_destroy();
        dot1xintr();
        DBGPRINT(RT_DEBUG_ERROR,"DOT1X_exit\n");
        cyg_thread_exit();
        return 0;
}


#ifdef __ECOS
/* Cyg_Thread::EXITED (kernel thread.hxx), state reported by cyg_thread_get_info */
#define DOT1X_THREAD_EXITED	16

/*
	Delete the daemon thread and free its stack. Without force only a thread
	that has already exited is deleted; with force cyg_thread_delete kills it
	(what DOT1X_Stop always did after its 3 s wait). When the delete fails the
	thread may still run, so the stack and the thread struct are kept.
	Returns TRUE when no daemon thread is left.
*/
static Boolean dot1x_thread_reap(Boolean force)
{
	cyg_thread_info info;

	if (!dot1x_thread_created)
		return TRUE;
	if (!force && (!cyg_thread_get_info(dot1x_thread, cyg_thread_get_id(dot1x_thread), &info)
		|| info.state != DOT1X_THREAD_EXITED))
	{
		DBGPRINT(RT_DEBUG_ERROR,"dot1x_daemon still running\n");
		return FALSE;
	}
	if (!cyg_thread_delete(dot1x_thread))
	{
		DBGPRINT(RT_DEBUG_ERROR,"dot1x_daemon not deleted, stack kept\n");
		return FALSE;
	}
	dot1x_thread_created = FALSE;
	free(Dot1x_main_stack);
	Dot1x_main_stack = NULL;
	return TRUE;
}

/*
	A killed daemon did not run its cleanup: its sockets are closed and its
	state is abandoned (it may be inconsistent), so that it can start again.
*/
static void dot1x_forget_killed(void)
{
	rtapd *apd = interfaces.rtapd[0];
	int i;

	if (apd != NULL)
	{
		if (apd->radius != NULL)
			for (i = 0; i < MAX_MBSSID_NUM; i++)
				if (apd->radius->mbss_auth_serv_sock[i] >= 0)
					close(apd->radius->mbss_auth_serv_sock[i]);
		if (apd->ioctl_sock > 0)
			close(apd->ioctl_sock);
	}
	interfaces.rtapd = NULL;
	interfaces.count = 0;
}

int DOT1X_Start(void)
{
	NDIS_802_11_AUTHENTICATION_MODE     AuthMode = Ndis802_11AuthModeMax;
	int                             IEEE8021X=0;
	char str[20],ifName[IFNAMSIZ];
	char *pEnd;
	int value = 0;
	int i=0;
	bool need_trigger=FALSE;
	bool any_if_up=FALSE;
	int flag;

	if(interfaces.rtapd != NULL)
	{
		DBGPRINT(RT_DEBUG_ERROR,"DOT1X_Start already run\n");
		return;
        }

	/* registered also when the daemon is not needed: its queue gets emptied */
	dot1xintrq.ifq_maxlen = LVWR_1X_QUEUE_MAX;
	register_netisr(NETISR_1X,dot1xintr);
	dot1x_ent_mask = 0;

	CFG_get_str(CFG_WLN_BssidNum, str);
    	value = strtol(str, &pEnd, 10);
		
	for(i=0 ; i <value && i <16; i++)
	{
		memset(ifName,0x00,IFNAMSIZ);
		sprintf(ifName, "ra%d", i);
		if(netif_flag_get(ifName, &flag) && (flag&IFF_UP))
		{
			DBGPRINT(RT_DEBUG_ERROR,"%s is up ! \n",ifName);	
			any_if_up = TRUE;
		}
	}

	if(any_if_up == FALSE)
		return;
				

	
    	int ioctl_sock = socket(PF_INET, SOCK_DGRAM, 0);

	if (ioctl_sock < 0)
    	{
	    DBGPRINT(RT_DEBUG_ERROR,"Could not init ioctl socket \n");	
	    return;
    	}

	for(i=0 ; i <value ; i++)
	{
		AuthMode = Ndis802_11AuthModeOpen;
		IEEE8021X = 0;
		if((RT_ioctl(ioctl_sock, RT_PRIV_IOCTL, &AuthMode, sizeof(AuthMode), 0, i, OID_802_11_AUTHENTICATION_MODE)) != 0)
		{
			close(ioctl_sock);
			DBGPRINT(RT_DEBUG_ERROR,"ioctl failed for OID_802_11_AUTHENTICATION_MODE\n");
			return ;
		}

		if((RT_ioctl(ioctl_sock, RT_PRIV_IOCTL, &IEEE8021X, sizeof(IEEE8021X), 0, i, OID_802_11_SET_IEEE8021X)) != 0)
		{
			close(ioctl_sock);
			DBGPRINT(RT_DEBUG_ERROR,"ioctl failed for OID_802_11_SET_IEEE8021X\n");
			return ;
		}

		DBGPRINT(RT_DEBUG_ERROR,"AuthMode=%s, IEEE8021X=%d\n", GetAuthMode(AuthMode), IEEE8021X);
		if(AuthMode == Ndis802_11AuthModeWPA 
		|| AuthMode == Ndis802_11AuthModeWPA2 
		|| AuthMode == Ndis802_11AuthModeWPA1WPA2
		|| IEEE8021X == 1)
		{
			need_trigger = TRUE;
			if (i < MAX_MBSSID_NUM)
				dot1x_ent_mask |= 1 << i;
		}

	}
	close(ioctl_sock);
	if(need_trigger == TRUE)
	{
		/* a daemon that exited by itself (init failure) is reaped here */
		if (!dot1x_thread_reap(FALSE))
			return -1;
		Dot1x_main_stack = malloc(STACK_SIZE);
		if (Dot1x_main_stack == NULL)
		{
			DBGPRINT(RT_DEBUG_ERROR,"DOT1X_Start: no memory for the stack\n");
			return -1;
		}
		Dot_Running=TRUE;
                DBGPRINT(RT_DEBUG_ERROR,"Start DOT1X_Start.....(stack size=%d)\n",STACK_SIZE);
	    	cyg_thread_create(5,
	                       Cyg_DOT1X,
	                       0,
	                       "dot1x_daemon",
	                       Dot1x_main_stack,
	                       STACK_SIZE,
	                       &dot1x_thread,
	                       &dot1x_thread_struct);
		dot1x_thread_created = TRUE;

		cyg_thread_resume( dot1x_thread );
                cyg_thread_delay(100);
		return 0;
	}
	else
	{
		DBGPRINT(RT_DEBUG_ERROR,"Don't need trigger the 1x Daemon\n");
	}
}

int DOT1X_Stop(void)
{
	int i;

	DBGPRINT(RT_DEBUG_ERROR,"DOT1X_Stop\n");
	dot1x_bss_mask = 0;
	if(interfaces.rtapd != NULL)
	{
                eloop_terminate();
                cyg_thread_delay(300);
                /* killed if still running after 3 s; the stack is freed only
                   once the thread is gone */
                if (dot1x_thread_reap(TRUE) && interfaces.rtapd != NULL)
                        dot1x_forget_killed();
                dot1xintr();
	}
	else
	{
		DBGPRINT(RT_DEBUG_ERROR,"1x daemon not running interfaces.rtapd == NULL\n");
		/* a daemon that exited by itself (init failure) */
		dot1x_thread_reap(FALSE);
	}
}

void Dot1x_Reboot(void)
{
        DBGPRINT(RT_DEBUG_ERROR, "Dot1x_Reboot\n");
	DOT1X_Stop();
	DOT1X_Start();
}

void Dot1x_debug_level(int level)
{
        if (level >= 0)
                DOT1X_RTDebugLevel = level;

        DBGPRINT(RT_DEBUG_ERROR, "Dot1x debug level = %d\n", DOT1X_RTDebugLevel);
}
#endif//__ECOS//
