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
    main.c

    Abstract:

    Revision History:
    Who         When            What
    --------    ----------      ------------------------------------------
*/

//==============================================================================
//                                INCLUDE FILES
//==============================================================================
#include <config.h>
#include <cyg/kernel/kapi.h>
#include <cfg_def.h> 
#include <cfg_id.h>
#include <sys/param.h>
#include <stdio.h>
#include <stdlib.h>
#include <version.h>
#include <network.h>
#include <sys_status.h>
#include <eventlog.h>
#include <led.h>
#include <tfq.h>
#include <restart_reason.h>
#ifdef BRIDGE
#include <net/bridge.h>
#endif

/* serial_communication.c (vendor AT commands on UART1 without a password) is no longer built */
//==============================================================================
//                              EXTERNAL FUNCTIONS
//==============================================================================
extern void CFG_start(int cmd);
extern void interface_config(void);
extern void mon_start(int cmd);
extern void ip_fastpath_init(void);
extern int  LAN_start(int cmd);
#ifdef	CONFIG_WIRELESS
extern int WLAN_start(int cmd);
#endif
extern void DNS_config(void);
extern void DHCPD_init(void);
extern void DDNS_init(void);
extern void DNS_init(void);
extern void RT_staticrt_allset(void);
extern void cyg_ntp_start(void);
extern int  HTTPD_init(void);
extern void wg_ecos_start(void);
extern void CLI_boot_start(void);
#ifdef CONFIG_USBHOST
extern int usb_test_init(void);
#endif
extern void UPNP_init(void);
extern void CLI_start(int cmd);
extern void rand_initialize(void);
extern void lo_set_ip(void);
#ifdef CONFIG_BRIDGE
extern int BRG_start(int cmd);
extern void BRG_show();
#endif /* CONFIG_BRIDGE */
#ifdef CONFIG_HARDWARE_WATCHDOG
extern void Watchdog_start(void);
#endif // CONFIG_HARDWARE_WATCHDOG	
extern void ra35xx_cpuload_init(void);
extern void usb_fs_dm_init(void);
extern void HELPERD_init(void);
extern void crypto_entropy_add(const void *d, size_t n);
extern void crypto_entropy_boot(void);


/* !!!! IMPORTANT !!!!
   reaper_mbox_handle is exposed to anyone who need a reaper!
*/
cyg_handle_t reaper_mbox_handle;
static cyg_mbox     reaper_mbox_info;


int opmode = 1; /*1:Gateway, 2:Apcli as WAN port, 3:Repeater Mode */

#if (MODULE_BRIDGE == 1)
extern struct ifnet *ifunit(const char *name);

/* The bridge needs the Wi-Fi interfaces: WLAN_start registers ra0 (and apcli0 with a Wi-Fi
 * uplink) before it returns (Wireless_start calls netif_up for each), so they are normally
 * there at once. Poll every 10 ticks instead of a fixed 2 s sleep, at most 200 ticks (the old
 * delay, if the driver is slow), and log the time really waited. */
static void wait_wifi_interfaces(void)
{
	char v[CFG_STR_MAX_SZ + 1];
	int waited, apcli, ready = 0;

	v[0] = 0;
	CFG_get_strn(CFG_WLN_ApCliEnable, v, sizeof v);
	apcli = atoi(v) != 0;
	for (waited = 0; ; waited += 10) {
		ready = ifunit("ra0") && (!apcli || ifunit("apcli0"));
		if (ready || waited >= 200)
			break;
		cyg_thread_delay(10);
	}
	diag_printf("boot: Wi-Fi interfaces %s after %d ticks\n", ready ? "ready" : "not found", waited);
}
#endif

#if (MODULE_WIRELESSIF == 1)
/* random generator: saved seed (empty if never saved), MAC, short timer jitter */
static void entropy_boot(void)
{
	char seed[48];
	unsigned char mac[6];
	cyg_tick_count_t start = cyg_current_time();

	seed[0] = 0;
	CFG_get_strn(CFG_SYS_RND_SEED, seed, sizeof seed);
	crypto_entropy_add(seed, strlen(seed));
	memset(seed, 0, sizeof seed);
	CFG_get_mac(0, (char *)mac);
	crypto_entropy_add(mac, sizeof mac);
	crypto_entropy_boot();
	diag_printf("boot: random generator ready after %d ticks\n", (int)(cyg_current_time() - start));
}
#endif
int main(void)
{
	restart_reason_take(0);	/* first: the record is in RAM that nothing else has used yet */
	{
		extern void logbuf_capture(void);
		logbuf_capture(); /* console log kept in RAM (GET /log.html) */
	}
	diag_printf("\n*******************Starting system init****************************\n");
	{
		int rr_detail, rr = restart_reason_last(&rr_detail);
		diag_printf("restart reason: %s (%d)\n", restart_reason_text(rr), rr_detail);
		{
			struct restart_crash c;

			if (restart_crash_last(&c))
				diag_printf("crash record: except %u pc %08x ra %08x cause %08x badvaddr %08x\n",
					c.except, c.pc, c.ra, c.cause, c.badvaddr);
		}
	}
	//board_init();

#ifdef CONFIG_CPULOAD
	ra35xx_cpuload_init();
#endif
	CFG_start(1);		

#ifdef CONFIG_HARDWARE_WATCHDOG
	Watchdog_start();
#endif // CONFIG_WATCHDOG_SUPPORT
	interface_config();

#ifdef CONFIG_USBHOST
		MUSB_Init(1);
#endif
#if (MODULE_QOS == 1)
	if (opmode != 3)
		tfq_load_config();
#endif

#if MODULE_NAT
	if (opmode != 3)
		ip_fastpath_init();
#endif

	
#if (MODULE_LANIF == 1)
	LAN_start(1);
#endif

#if (MODULE_WIRELESSIF == 1)
	entropy_boot();	/* the Wi-Fi group keys are made while the networks start */
    WLAN_start(1);
#endif

#if (MODULE_BRIDGE == 1)
    wait_wifi_interfaces();
    bdginit();
    BRG_start(1);
    BRG_show();
#endif

	if (opmode != 3)	
		DNS_config();

#if (MODULE_DHCPS == 1)
	if (opmode != 3)
		DHCPD_init();
#endif

#if (MODULE_DDNS == 1)	
	if (opmode != 3)
		DDNS_init();
#endif

#if (MODULE_DNS == 1)
	if (opmode != 3)
		DNS_init();	
#endif 

	if (opmode != 3)	
		RT_staticrt_allset(); // set static route
	
#if (MODULE_NTP == 1)
    cyg_ntp_start();
#endif    
	
#if (MODULE_HTTPD == 1)
	HTTPD_init();
#endif	
	wg_ecos_start();   /* WireGuard client; does nothing unless enabled */
	{
		extern void mdns_start(void);
		mdns_start(); /* <name>.local; does nothing while the name is empty */
	}
	{
		extern void logbuf_start(void);
		logbuf_start(); /* remote syslog; does nothing while SYS_LOG_SERVER is empty */
	}
	{
		extern void sched_start(void);
		sched_start(); /* networks 2..7 on only inside their SYS_NETn_SCHED window */
	}
	{
		extern void client_watch_start(void);
		client_watch_start(); /* joined / left / refused Wi-Fi clients as the driver reports them */
	}
	{
		extern void group_start(void);
		group_start(); /* group of nodes with shared settings; nothing without a role */
	}
#ifdef CONFIG_FILE_SYSTEM
	usb_fs_dm_init();
#endif
	

#ifdef CONFIG_SUPPORT_FTPD
    cyg_mbox_create(&reaper_mbox_handle, &reaper_mbox_info);

    FTPD_Init();
#endif
	SysLog(LOG_USER|SYS_LOG_NOTICE|LOGM_SYSTEM,STR_System_start);

	// start the CLI
    {
        char build[80] ;
        CFG_get_str(CFG_STS_FMW_INFO, build);	/* build time, with a leading space */
        SysLog(LOG_USER|SYS_LOG_INFO|LOGM_SYSTEM, "Firmware " SYS_INTERNEL_VER_STR ", built%s", build);
    }

	CLI_start(1);
	CLI_boot_start(); /* startup script (SYS_BOOT1..8), after the LAN is up */
#ifdef CONFIG_USBHOST
	usb_test_init();
#endif
#if (MODULE_UPNP == 1)
	UPNP_init() ;
#endif
#ifdef RALINK_LLTD_SUPPORT
	LLTP_Start();
#endif//RALINK_LLTD_SUPPORT

#ifdef RALINK_1X_SUPPORT
	{
		Dot1x_Reboot();
	}
#endif //RALINK_1X_SUPPORT
	mon_start(1);

	/* Add by Lea, for some dirty jobs */
	HELPERD_init();

	/* mjh_start(1); modulo do fabricante, nao incluido no SDK */
	
	/* Add by Shawn, use for serial console /dev/tty2 */
	return 0;
}

