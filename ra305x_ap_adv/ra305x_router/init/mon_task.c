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
    mon_task.c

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
#include <stdio.h>
#include <cfg_def.h>
#include <network.h>
#include <cfg_net.h>
#include <sys_status.h>
#include <health.h>
#include <restart_reason.h>



//==============================================================================
//                               LOCAL VARIABLES
//==============================================================================
static cyg_mbox mon_tsk_mbox;
static cyg_handle_t mon_tsk_mbox_h;

static cyg_handle_t h_mon_t;
static cyg_thread mon_t;
static char stack[1024*8];

#if defined(CONFIG_WANIF)
char chk_link=0;
#endif

extern int config_ntp_save_time;

//==============================================================================
//                              EXTERNAL FUNCTIONS
//==============================================================================
extern void sys_reboot(void);
extern void CFG_save_before_reboot(void);
extern void CFG_save_reboot_cancel(void);
extern int ramboot_flash_busy(void);
extern int ramboot_fw_incomplete(void);
extern int ramboot_cal_incomplete(void);
extern void health_event(const char *fmt, ...);
extern void sched_reboot_refused(void);
extern int ifr_link_check(char * ifn);
extern void RT_staticrt_allset(void);
extern void RT_staticrt_flush(void);

#ifdef	CONFIG_RST
extern void swrst_init(void);
#endif
#ifdef	CONFIG_WATCHDOG
extern void watchdog_init(void);
#endif
#if (MODULE_WANIF == 1)	
extern int WAN_start(int cmd);
extern int Wan_stop_stage2(void);
#endif
#if (MODULE_LANIF == 1)
extern int LAN_start(int cmd);
extern void LAN_dhcp_retry(void);
#endif
#ifdef	CONFIG_DNS
extern void DNS_shutdown(void);
extern void DNS_update(void);
extern void DNS_config(void);
#endif
#ifdef	CONFIG_DHCPS
extern void DHCPD_init(void);
extern void DHCPD_down(void);
#endif
#if (MODULE_FW == 1)
extern void FW_init(void);
extern void FW_flush(void);
extern void FW_setrule(char *cmdbuf);
extern void net_extra_fw_rules(void (*set)(char *));
extern void flush_fcache(void);
extern void fw_reload_lock(void);
extern void fw_reload_unlock(void);
#endif
#if (MODULE_NAT == 1)
extern void NAT_init(void);
extern void NAT_flush(int);
#endif
#ifdef	CONFIG_DDNS
extern void DDNS_down(void);
extern void DDNS_update(void);
extern void DDNS_config(void);
extern void DDNS_corrtime(void);
#endif
#if (MODULE_HTTPD == 1)
extern void HTTPD_update(void);
#endif
#if (MODULE_UPNP == 1)	
extern void UPNP_init(void);
#endif
#if (MODULE_NTP ==1)
extern void ntp_update(int flag);
#endif

#ifdef	CONFIG_PPTP_PPPOE
extern int pptp_vpn_mon_down(void);
extern int pptp_vpn_mon(void);
extern int net_ping_test(unsigned int, int, int);
extern unsigned int nstr2ip(char *);
#endif

#ifdef CONFIG_L2TP_OVER_PPPOE
extern int l2tp_over_pppoe_flag;
extern int l2tp_over_pppoe_mon(void);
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
/* a restart that did not fit in the full mailbox (the mon thread busy with a WAN start or
 * DNS): taken by the mon thread with its next command, never lost */
static volatile int mon_reboot_lost;

/* A restart is allowed only when no firmware install is writing and the firmware area is
 * complete. Waits for a running install (bounded by the flash operations; no time cap: a
 * restart in the middle of the install would leave the same half-written firmware as a power
 * cut) and keeps the thread watchdog fed meanwhile. Returns 0, and logs, when the last
 * install did not complete: the area is erased or partial, so a restart would leave the
 * device without a bootable image. */
static int mon_reboot_allowed(void)
{
	if (ramboot_flash_busy()) {
		diag_printf("Restart: waiting for the firmware install\n");
		while (ramboot_flash_busy()) {
			wd_alive(WD_MON);
			cyg_thread_delay(10);
		}
	}
	if (ramboot_fw_incomplete()) {
		int cal = ramboot_cal_incomplete();
		diag_printf(cal ? "Restart refused: the calibration restore did not complete; run ramboot cal-restore again\n" :
			"Restart refused: the firmware install did not complete; install the firmware again\n");
		/* a scheduled restart (init/sched.c) may be sent again at its next due time */
		sched_reboot_refused();
		if (cal)
			health_event("Restart refused: calibration restore incomplete");
		else
			health_event("Restart refused: firmware install incomplete");
		return 0;
	}
	return 1;
}

/* A restart refused after its modules were already stopped: no reason is kept for it and the
 * modules start again (cmd carries the module bits of the restart) */
static void mon_reboot_refused(int cmd)
{
	restart_reason_cancel();
	if (mon_snd_cmd((cmd & ~0xff) | MON_CMD_INIT) < 0)
		diag_printf("Restart refused; modules not restarted (mailbox full)\n");
}

int mon_snd_cmd(int cmd)
{
        if (mon_tsk_mbox_h && cyg_mbox_tryput(mon_tsk_mbox_h, (void *)cmd))
                return 0;
        if (mon_tsk_mbox_h && cmd == MON_CMD_REBOOT) {
                mon_reboot_lost = 1;
                return 0;
        }
        return -1;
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
static void mon_main(void)
{
        int cmd, cmd2;
        int wancmd;


	mon_snd_cmd(MON_CMD_LINK_CHK);
	
#ifdef	CONFIG_RST
	swrst_init();
#endif
	
#ifdef	CONFIG_WATCHDOG
	watchdog_init();
#endif


    while(1)
    {
	wancmd = 0;
        cmd = (int) cyg_mbox_get(mon_tsk_mbox_h);
		if (mon_reboot_lost) {
			/* a restart was refused by the full mailbox: it goes first. If the restart is
			 * not allowed, the command just read is kept and runs as usual. */
			mon_reboot_lost = 0;
			if (mon_reboot_allowed())
				cmd = MON_CMD_REBOOT;
			else
				restart_reason_cancel();
		}
		if (cmd == MON_CMD_ALIVE) {
			/* liveness check sent by the sched thread: answer the watchdog */
			wd_alive(WD_MON);
			continue;
		}
//		diag_printf("mcmd:[%x]\n", cmd);
		
		// system command
        switch (cmd & 0xff)
        {
#if		MODULE_AP_CLIENT
		case 13:    // clone mac detect
			{
				int ap_mode;
				
				CFG_get( CFG_WLN_AP_MODE, &ap_mode);
				if (ap_mode == 1 || ap_mode == 2)
				{
					char clmac[6];
					int rc;
					
					rc=net_clone_mac_get(clmac);
					if (rc)
					{
						net_clone_mac_del(LAN_NAME);
						CFG_set(CFG_WLN_CLN_MAC, clmac);
						CFG_commit(0);
						
						cmd = (MON_CMD_UPDATE|MOD_WL);
					}
				}
			}
			break;
#endif

		case MON_CMD_LINK_CHK:
#ifdef CONFIG_WANIF
			{
				int link;
				

				static int link_check_cnt = 0;
				if (link_check_cnt < 8)
				{
					link_check_cnt++;
					timeout((timeout_fun *)mon_snd_cmd, (void *)MON_CMD_LINK_CHK, 50);
					break;
				}
				else
				{
					untimeout((timeout_fun *)mon_snd_cmd, (void *)MON_CMD_LINK_CHK);
					link_check_cnt = 6;
				}

				
				link = ifr_link_check(WAN_NAME);
				if (chk_link == 0 && link)
				{
					cmd = MON_CMD_WAN_INIT; /* 516 */
				}
				else if (chk_link == 1 && link == 0)
				{
					cmd = MON_CMD_WAN_STOP; /* 520 */
				}
				
				chk_link = (char)link;
			}
#endif //CONFIG_WANIF
			break;
				
		case MON_CMD_LAN_DHCPC:
			LAN_dhcp_retry();
			cmd = 0;
			break;

		case MON_CMD_REBOOT:
			/* refused before anything is stopped: the device keeps working */
			if (!mon_reboot_allowed()) {
				restart_reason_cancel();
				cmd = 0;
				break;
			}
			cmd |= MON_CMD_WAN_STOP;
			break;
        }
        
        /******* Modules down *******/
        if ((cmd & 0xff) & (MON_CMD_STOP | MON_CMD_DOWN))
        {
			cmd2 = cmd;
			if (cmd2 & MOD_LAN)
				cmd2 |= MOD_DHCPD|MOD_RIP|MOD_NAT|MOD_FW|MOD_UPNP|MOD_HTTPD|MOD_DNS|MOD_MROUTED;
			
			if (cmd2 & MOD_WAN)
				cmd2 |= MOD_RIP|MOD_NAT|MOD_FW|MOD_UPNP|MOD_DDNS|MOD_DNS|MOD_MROUTED;

#if (MODULE_WANIF == 1)	
			if ((cmd2 & MOD_WAN) && !(cmd2 & MON_CMD_DOWN))
			{
				if (chk_link && !(cmd2 & MON_CMD_CFGCHANGE)) {
					wancmd = 3;
					WAN_start(wancmd);
				}
				else
					WAN_start(0);
			}
#endif

#ifdef	CONFIG_DNS
			if (cmd2 & MOD_DNS)
			{
				DNS_shutdown();
			}
#endif
#if (MODULE_UPNP == 1)
			if (cmd2 & MOD_UPNP)
			{
				// Don't shutdown UPNP
			}
#endif
#if (MODULE_HTTPD == 1)
			if (cmd2 & MOD_HTTPD)
			{
				HTTPD_update();
			}	
#endif
			if ((cmd2 & MOD_SRT) || (cmd2 & MOD_RIP))
			{
				RT_staticrt_flush();
			}

#if (MODULE_DDNS == 1)
			if (cmd2 & MOD_DDNS)
			{
				DDNS_down();
			}
#endif
#if (MODULE_NAT == 1)
			if (cmd2 & MOD_NAT)
			{
				NAT_flush(wancmd);
				{
					/* after a lost lease the bridge setup keeps running: the
					 * translation of its NAT networks comes back at once
					 * (init/net_extra.c), as does the port forwarding, which does
					 * not need the uplink either (init/port_fwd.c) */
					extern void net_extra_nat_restore(void);
					extern void pf_nat_resync(void);
					net_extra_nat_restore();
					pf_nat_resync();
				}
			}
#endif
#if (MODULE_FW == 1)
			if (cmd2 & MOD_FW)
			{
				int s;
				fw_reload_lock();	/* fw_rules.c: one firewall reload at a time */
				FW_flush();
				/* the isolation and traffic rules of the networks come back at once:
				 * after a WAN stop FW_init runs again only when the WAN is up, and
				 * meanwhile a guest network would reach the LAN and the device
				 * (no-op if Wi-Fi is not up yet; FW_init does not add them twice) */
				s = splimp();
				net_extra_fw_rules(FW_setrule);
				flush_fcache();
				splx(s);
				fw_reload_unlock();
			}
#endif
#if (MODULE_DHCPS == 1)	
			if (cmd2 & MOD_DHCPD)
			{
				DHCPD_down();
			}
#endif
#if (MODULE_LANIF == 1)
			if (cmd2 & MOD_LAN)
			{
				LAN_start(0); 
			}
#endif
#ifdef	CONFIG_DNS
			if (cmd2 & MOD_DNS)
			{
				// Udate DNS after shutdown
				DNS_update();
			}
#endif
#if (MODULE_WANIF == 1)	
			if ((cmd2 & MOD_WAN) && !(cmd2 & MON_CMD_DOWN)) {
				Wan_stop_stage2();
			}
#endif
			//we need time to do shutdown
			cyg_thread_delay(100);
        } // if ((cmd&0xff) & (MON_CMD_STOP|MON_CMD_DOWN))
        
        /******* Modules up *******/
        if ((cmd & 0xff) & MON_CMD_INIT)
        {
        	cmd2 = cmd;
        	if (cmd2 & MOD_SYS)
			{
				// musterc+, 2006.05.03: when domain name changed (CFG_SYS_DOMAIN),
				// DHCPD should be restarted to get the correct domain name.
				cmd2 |= MOD_DHCPD;
				cmd2 |= MOD_HTTPD;
				cmd2 |= MOD_NTP;
			}

#if (MODULE_LANIF == 1)
			if (cmd2 & MOD_LAN)
			{
				if (LAN_start(1) != -1) 
					cmd2 |= MOD_NAT|MOD_FW|MOD_RIP|MOD_DHCPD|MOD_HTTPD|MOD_UPNP|MOD_DNS|MOD_SRT|MOD_NTP|MOD_MROUTED;
				else
					cmd2 &= ~(MOD_NAT|MOD_FW);
			}
#endif
#if (MODULE_WANIF == 1)	
			if (cmd2 & MOD_WAN)
			{
				if (chk_link) {
					switch(WAN_start(1)) {
					case 1:
					default:
						cmd2 |= MOD_NAT|MOD_FW|MOD_RIP|MOD_DDNS|MOD_DNS|MOD_HTTPD|MOD_SRT|MOD_DHCPD|MOD_NTP|MOD_MROUTED;
						#ifdef CONFIG_PPTP_PPPOE
						//for pppoe  + pptp case
						int ipmode,pptp_wanif;
				
						CFG_get(CFG_WAN_IP_MODE, &ipmode);
						CFG_get( CFG_PTP_WANIF, &pptp_wanif );
						//pppoe  + pptp case
						if(ipmode==4 && pptp_wanif==2)//pptp vpn over pppoe special mode.
							cmd2 |= MOD_VPN;
						#endif
						#ifdef CONFIG_L2TP_OVER_PPPOE
						  //pppoe finish, then l2tp follow.
						  if(l2tp_over_pppoe_flag){
						  	l2tp_over_pppoe_mon();	
						  	}
						#endif
						break;
					case 0:
						cmd2 |= MOD_NAT|MOD_FW|MOD_DNS|MOD_HTTPD|MOD_SRT|MOD_MROUTED;
						break;
					case -1:
						cmd2 &= ~(MOD_NAT|MOD_FW);
						break;
					}
				}
				else {
					cmd2 &= ~(MOD_NAT|MOD_FW);
				}
			}
#endif
#ifdef	CONFIG_PPTP_PPPOE
			if ((cmd2 & MOD_VPN)&&!(cmd2 & MOD_WAN))//means recieve MON_CMD_VPN_INIT
			{
				pptp_vpn_mon();
				cmd2 |= MOD_DNS;
			}

#endif
#if (MODULE_DNS == 1)
			if (cmd2 & MOD_DNS)
			{
				DNS_config();
				DNS_shutdown();
				DNS_update();	
				cmd2 |= MOD_DHCPD;
			}
#endif
#if (MODULE_DHCPS == 1)	
			if (cmd2 & MOD_DHCPD)
			{
				DHCPD_init();
			}
#endif
			if ((cmd2 & MOD_SRT) || (cmd2 & MOD_RIP))
			{
				// set static route
				RT_staticrt_allset();
			}
#if (MODULE_FW == 1)
			if (cmd2 & MOD_FW)
			{
				fw_reload_lock();
				/* the rules put back after the WAN stop are flushed again: FW_init loads
				 * everything in the order of a fresh boot (client and packet filter rules,
				 * then the isolation and traffic rules) */
				/* as fw_rules_reload: with the SDK firewall off no packet passes while the
				 * rule list is empty, and the connections in the NAT fast path go back
				 * through the filter */
				{
					int s, val = 1;
					CFG_get(CFG_FW_EN, &val);
					if (val == 0) {
						s = splimp();
						FW_flush();
						FW_init();
						flush_fcache();
						splx(s);
					} else {
						FW_flush();
						FW_init();
						s = splimp();
						flush_fcache();
						splx(s);
					}
				}
				fw_reload_unlock();
			}
#endif
#if (MODULE_NAT == 1)
			if (cmd2 & MOD_NAT)
			{
				NAT_init();
			}
#endif
#if (MODULE_DDNS == 1)
			if (cmd2 & MOD_DDNS)
			{
				if (cmd & MOD_DDNS)
					DDNS_config();
				else
					DDNS_update();
			}
#endif
#if (MODULE_HTTPD == 1)
			if (cmd2 & MOD_HTTPD)
			{
				HTTPD_update();
			}
#endif
#if (MODULE_UPNP == 1)	
			if (cmd2 & MOD_UPNP)
			{
				UPNP_init();
			}
#endif
#if (MODULE_NTP ==1)
			if (cmd2 & MOD_NTP)
			{
				if (cmd2 & MOD_SYS)
				{
					ntp_update(1);
				}
				else if ((cmd2 & MOD_LAN) || (cmd2 & MOD_WAN))
				{
					ntp_update(0);
				}
				else
				{
#ifdef	CONFIG_DHCPS
					DHCPD_init(); // adjust expired time
#endif
#ifdef	CONFIG_DDNS
					DDNS_corrtime();
#endif
				}
			}
#endif
#ifdef	CONFIG_PPTP_PPPOE
			int dsst,rtt;
			char *buf;
			if ((cmd2 & MOD_VPN) && (cmd2 & MOD_WAN))
			{	
				//if(cmd2 & MOD_WAN)
				//{
					//we need time to wait for other module finish
					cyg_thread_delay(300);
					//first down
					buf = NSTR(SYS_wan_serverip);//sys_wan_ip is pppoe ppp0 ip
					dsst = nstr2ip(buf);					
					if((rtt=net_ping_test(dsst, 1, 3000))<0)
						diag_printf("timeout\n");
					pptp_vpn_mon_down();
					//we need time to do shutdown
					cyg_thread_delay(100);	
				//}
				//then connect
				pptp_vpn_mon();
			}
#endif
        } //if ((cmd&0xff) & MON_CMD_INIT)

		if (cmd & MON_CMD_REBOOT)
        {
			/* never in the middle of a flash write: a firmware install finishes first (and an
			 * install that started after the first check is waited for here) */
			if (!mon_reboot_allowed()) {
				/* the modules were already stopped for the restart: start them again */
				mon_reboot_refused(cmd);
				continue;
			}
			/* nobody announced a reason: a restart from the page, the CLI or a configuration change */
			restart_reason_default(RR_REQUESTED);
			CFG_save_before_reboot();
			cyg_thread_delay(200);
			/* the save and the delay above take seconds: an install may have started in the
			 * meantime (the wait of this check ends with it, then an incomplete one refuses).
			 * Checked before the reset registers are written. */
			if (!mon_reboot_allowed()) {
				CFG_save_reboot_cancel();
				mon_reboot_refused(cmd);
				continue;
			}
#if 0 //def	CONFIG_WIRELESS
			WLAN_start(0);
#ifdef SECOND_WIFI
			WLAN_second_start(0);
#endif /* SECOND_WIFI */
#endif
			*((volatile cyg_uint32 *)0xb0000034) = 1<<26;//sht:note this is reg(0xb0000034) is mt7620 RST CTRL register,other chips may be diff addr,be care!!!
			/* Preserve watchdog routing and pulse width; do not clear W1C causes. */
			*((volatile cyg_uint32 *)0xb0000038) =
			    (*((volatile cyg_uint32 *)0xb0000038) & 0xffff0300U) | (1U << 9);
			cyg_thread_delay(20);
			sys_reboot();
			return;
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
void mon_start(int cmd)
{
	cyg_mbox_create(&mon_tsk_mbox_h, &mon_tsk_mbox);
	
	cyg_thread_create(5, 
					(cyg_thread_entry_t *)mon_main,
					(cyg_addrword_t) 0,
					"monitor_thread",
					(void *)&stack[0],
					sizeof(stack),
					&h_mon_t,
					&mon_t);
					  
	cyg_thread_resume(h_mon_t);
}

