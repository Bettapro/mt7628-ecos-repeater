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
    cfg_api.c

    Abstract:

    Revision History:
    Who         When            What
    --------    ----------      ------------------------------------------
*/

//==============================================================================
//                                INCLUDE FILES
//==============================================================================
// begin
#include <sys/types.h>
#include <network.h>
#include <stdio.h>
#include <ctype.h>
#include <netinet/if_ether.h>
#include <sys/mbuf.h>
#include <sys/types.h>
#include <cyg/kernel/kapi.h>
#include <cyg/io/flash.h>
#include <cyg/infra/diag.h>
#include <ifaddrs.h>
#include <cyg/io/eth/eth_drv_stats.h>
#include <cyg/io/eth/eth_drv.h>
#include <cyg/io/eth/netdev.h>

#include <config.h>
#include <http_proc.h>
#include <http_conf.h>
#include <cfg_net.h>
#include <sys_status.h>
#include <wifi_clients.h>
#include <led_func.h>
#include <health.h>
#include <btn_func.h>
#include <wifi_acl.h>
#include <ipv4_strict.h>
#include <time_server.h>
#include <net_extra.h>
#include <net/route.h>
#include <net/if.h>
#include <stdlib.h>
#include <cfg_id.h>

#include <cfg_def.h>
#include <cfg_net.h>
#include <time.h>
#include <cgi_api.h>
#include <restart_reason.h>

#if defined(RT3052) || defined(RT3352) || defined(RT6352) || defined(MT7620)||defined(CONFIG_MT7628_ASIC)
#define	SYS_TX_ANTENNA	2
#define	SYS_RX_ANTENNA	2
#else
#define	SYS_TX_ANTENNA	1
#define	SYS_RX_ANTENNA	1
#endif

//==============================================================================
//                                    MACROS
//==============================================================================

//==============================================================================
//                               TYPE DEFINITIONS
//==============================================================================

//==============================================================================
//                               Porting from APSoC
//==============================================================================

static int	security_index = 0;
static int	bssid_index = 0;
static int	ssid_index = 0;
static int	current_ssid_num = 1;
int 		g_wsc_configured = 0;
static multi_ssid_s	mBSSID[4];
static wds_tbl_s	mWDS[4];

static int g_new_version;
int		site_survey_count = 0;
char		if_addr[16] = {0};
char		if_net[16] = {0};
char		if_hw[18] = {0};

time_t wps_status_start_time = 0;
time_t system_start_time = 0;
int wps_status_flag = 0;

//==============================================================================
//                               LOCAL VARIABLES
//==============================================================================
char *upgrade_file=0;
//char *upgrade_mem=0;
http_upload_content *upgrade_mem=0;
int upgrade_file_len=0;
unsigned int upgrade_time_stamp=0;
unsigned char	wlan_tx_rx_count[100];


char PING_Result[350];
extern char SavePingResult[60];
//==============================================================================
//                          LOCAL FUNCTION PROTOTYPES
//==============================================================================


//==============================================================================
//                              EXTERNAL FUNCTIONS
//==============================================================================
#ifdef	CONFIG_ZWEB
extern int zweb_location;
#endif
extern int opmode; /*1:Gateway, 2:Apcli as WAN port, 3:Repeater Mode */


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

extern struct	radix_node_head *rt_tables[AF_MAX+1];

typedef	struct cgi_cmd_t
{
	char * cmd;
	int (*func)(http_req *req);
} cgi_cmd;

int CGI_do_wan_connect(http_req *req);
int CGI_do_rt_add(http_req *req);
int system2(char *str);
int CGI_do_wireless_simple_config_device(http_req *req);
int CGI_do_wireless_security(http_req *req);
/*add by seen*/
void CGI_do_update_mac(http_req *req);

/*end add*/
//add by rong
int IsHexChar(char ch);
unsigned char CharToValue(char c);
unsigned char TwoCharToByte(char h,char l);
//end add
int CGI_do_sys_config(http_req *req);
int CGI_do_sys_chk_pass(http_req *req);
int CGI_do_lan_dhcp_clients(http_req *req);
int CGI_set_ap_only(http_req *req);
int CGI_do_ntp_config(http_req *req);
int CGI_upgrade(http_req *req);
int CGI_upgrade_upload(http_req *req);
int CGI_upgrade_save(http_req *req);
void CGI_upgrade_free(void);
int CGI_do_vpn_connect(http_req *req);
int OidQueryInformation(unsigned short OidQueryCode, char *DeviceName, void *ptr, unsigned long PtrLength);
int  parse_config_file(void);
int save_mbss_value_to_flash(int save_level);
void ConverterStringToDisplay(char *str);
void ConverterStringToDisplay2(char *str);

struct cfgobj_list_t;

/* Open file descriptors (sockets included) out of CYGNUM_FILEIO_NFD; shown
 * in the state to catch descriptor leaks ("Too many open files"). */
#include <cyg/fileio/fileio.h>
#include <board_profile.h>
int wifi_ui_open_fds(void)
{
    int fd, n = 0;
    for (fd = 0; fd < CYGNUM_FILEIO_NFD; fd++) {
        cyg_file *fp = cyg_fp_get(fd);
        if (fp) { n++; cyg_fp_free(fp); }
    }
    return n;
}

/* English AP/repeater UI. Explicit saves or volatile previews. */
static volatile int wifi_ui_busy;
/* for the button thread (init/btn_func.c): no driver commands while the page applies Wi-Fi settings */
int wifi_ui_is_busy(void) { return wifi_ui_busy; }
static unsigned int wifi_ui_revision;
static volatile int wifi_ui_error;
static int wifi_ui_save_pending;
static int wifi_ui_saved;
extern int CFG_save_user(void);
extern volatile int cfg_user_unsaved; /* cleared by any CFG_save_user that works */
static const char *wifi_ui_stage = "idle";
static cyg_handle_t wifi_ui_handle;
static cyg_thread wifi_ui_thread;
static char wifi_ui_stack[16384];
static cyg_sem_t wifi_ui_wake;

static int wifi_ui_restart(void);
static int wifi_ui_is_router(void);
static int wifi_ui_is_gateway(void);
static int wg_ui_saved(unsigned long *ip, unsigned long *mask);
static void net_state(http_req *req);
extern int CFG_telnet_allowed(void);
static int wifi_ui_uplink_connected(void);
extern int wg_ecos_state(void);
extern const char *wg_ecos_status(void);
extern int wg_ecos_public_key(char b64[45]);
extern long wg_ecos_handshake_age(void);
extern void wg_seed_for_save(void);
extern void wg_ecos_counters(unsigned long *rx, unsigned long *tx);
extern int wg_b64_decode32(unsigned char out[32], const char *s);
extern const char *CLI_boot_result(int n);
#ifndef CLI_BOOT_LINES
#define CLI_BOOT_LINES 16 /* cli/cmd_boot.h */
#endif
extern const int CLI_boot_ids[CLI_BOOT_LINES];
extern const char *ramboot_web_state(void);
extern const char *ramboot_web_error(void);
extern int ramboot_web_busy(void);
extern int ramboot_fw_incomplete(void);
extern int ramboot_cal_incomplete(void);

/* a group controller waiting for its members: a second change of what they need to reach it
 * would leave behind the ones that already restarted with the first */
#define GROUP_BUSY_ERR "ERROR: the group members are still receiving the previous Wi-Fi change; wait a few seconds and save again"
static int wifi_ui_differs(int id, const char *value)
{
    char cur[256];
    cur[0] = 0; CFG_get_str(id, cur);
    return strcmp(cur, value) != 0;
}

/* the uplink settings a save is about to write; with the uplink off only the switch counts */
static int wifi_ui_uplink_differs(int on, const char *ssid, const char *bssid, const char *security, const char *key)
{
    char cur[256];
    int open;
    cur[0] = 0; CFG_get_str(CFG_WLN_ApCliEnable, cur);
    if (!strcmp(cur, "1") != on) return 1;
    if (!on) return 0;
    open = !strcmp(security, "open");
    return wifi_ui_differs(CFG_WLN_ApCliSsid, ssid) || wifi_ui_differs(CFG_WLN_ApCliBssid, bssid) ||
           wifi_ui_differs(CFG_WLN_ApCliAuthMode, open ? "OPEN" : !strcmp(security, "mixed") ? "WPAPSKWPA2PSK" : "WPA2PSK") ||
           wifi_ui_differs(CFG_WLN_ApCliEncrypType, open ? "NONE" : !strcmp(security, "mixed") ? "TKIPAES" : "AES") ||
           wifi_ui_differs(CFG_WLN_ApCliWPAPSK, open ? "" : key);
}

static void wifi_ui_save(void)
{
    extern void group_cfg_lock(void);
    extern void group_cfg_unlock(void);
    extern void group_cfg_precommit(void);
    wifi_ui_stage="saving_config";
    /* as every POST: never in the middle of a group package being applied */
    group_cfg_lock();
    group_cfg_precommit();	/* a group controller: its new generation in this save */
    wg_seed_for_save();
    if (CFG_save_user()) wifi_ui_error=-3;
    else wifi_ui_saved=1;
    group_cfg_unlock();
}

static void wifi_ui_worker(cyg_addrword_t arg)
{
    for (;;) {
        cyg_semaphore_wait(&wifi_ui_wake);
        cyg_thread_delay(100); /* Let HTTP return before disconnecting Wi-Fi. */
        {
            extern int group_wait_left(void);
            /* a group controller with members on its Wi-Fi: saved and announced first, the
             * radio takes the new password only when they have it */
            int first = wifi_ui_save_pending && group_wait_left();

            if (first) {
                wifi_ui_save();
                wifi_ui_stage="waiting_group";
                while (!wifi_ui_error && group_wait_left())
                    cyg_thread_delay(50);
                if (wifi_ui_restart() && !wifi_ui_error) wifi_ui_error = -2;
            } else {
                wifi_ui_error = wifi_ui_restart();
                if (!wifi_ui_error && wifi_ui_save_pending)
                    wifi_ui_save();
            }
        }
        wifi_ui_stage = wifi_ui_error ? "failed" : "idle";
        wifi_ui_busy = 0;
    }
}

static int wifi_ui_text(const char *s, int min, int max)
{
    int n = 0;
    if (!s) return 0;
    while (*s) {
        unsigned char ch = (unsigned char)*s++;
        if (ch < 32 || ch == 127) return 0;
        n++;
    }
    return n >= min && n <= max;
}

static int wifi_ui_key(const char *s)
{
    int i;
    if (!wifi_ui_text(s, 8, 63)) return 0;
    for (i=0; s[i]; i++) if ((unsigned char)s[i] > 126) return 0;
    return 1;
}

static void wifi_ui_json(http_req *req, const char *s);

/* a valid device name: 1-63 ASCII letters, digits or '-', not at the ends (a host name for DHCP and mDNS) */
static int device_name_valid(const char *name)
{
    int i, n = name ? (int)strlen(name) : 0;
    if (n < 1 || n > 63 || name[0] == '-' || name[n - 1] == '-') return 0;
    for (i = 0; i < n; i++)
        if (!((name[i] >= 'a' && name[i] <= 'z') || (name[i] >= 'A' && name[i] <= 'Z') || (name[i] >= '0' && name[i] <= '9') || name[i] == '-')) return 0;
    return 1;
}
/* END device name */

/* the devices list (init/wifi_acl.c) and its use of the settings:
 * "devices":[{"mac":"..","name":"..","acc":"ABDDDDD","ip":{"2":"a.b.c.d"},"off":{"3":"nonat"|"out"},"lost":"a.b.c.d"}]
 * acc: access on networks 1-7; ip: the fixed addresses in use; off: networks with a stored address that is
 * not usable; lost: address of an old entry in no NAT network. "addr_nets": networks that take an address */
static void wifi_ui_devices_json(http_req *req)
{
    struct dev_ent *e = malloc(DEV_MAX * sizeof(*e));
    struct dev_nets nets;
    unsigned char a[4];
    char m[18], ip[16], acc[ACL_NETS + 1];
    int i, k, first, r, n = e ? dev_load(e) : 0;

    dev_nets_load(&nets);
    WEB_printf(req, ",\"devices\":[");
    for (i = 0; i < n; i++) {
        acl_mac_format(e[i].mac, m);
        for (k = 0; k < ACL_NETS; k++)
            acc[k] = (e[i].allow >> k) & 1 ? 'A' : (e[i].block >> k) & 1 ? 'B' : 'D';
        acc[ACL_NETS] = 0;
        WEB_printf(req, "%s{\"mac\":\"%s\",\"name\":", i ? "," : "", m);
        wifi_ui_json(req, e[i].name);
        WEB_printf(req, ",\"acc\":\"%s\",\"ip\":{", acc);
        for (k = 0, first = 1; k < ACL_NETS; k++)
            if (e[i].host[k] && dev_host_addr(&nets, k + 1, e[i].host[k], a) == DEV_ADDR_OK) {
                dev_ip_format(a, ip);
                WEB_printf(req, "%s\"%d\":\"%s\"", first ? "" : ",", k + 1, ip);
                first = 0;
            }
        WEB_printf(req, "},\"off\":{");
        for (k = 0, first = 1; k < ACL_NETS; k++)
            if (e[i].host[k] && (r = dev_host_addr(&nets, k + 1, e[i].host[k], a)) != DEV_ADDR_OK) {
                WEB_printf(req, "%s\"%d\":\"%s\"", first ? "" : ",", k + 1, r == DEV_ADDR_NONAT ? "nonat" : "out");
                first = 0;
            }
        WEB_printf(req, "}");
        if (e[i].lost[0]) {
            dev_ip_format(e[i].lost, ip);
            WEB_printf(req, ",\"lost\":\"%s\"", ip);
        }
        WEB_printf(req, "}");
    }
    WEB_printf(req, "],\"devices_max\":%d,\"devices_full\":%d,\"devices_space\":%d,\"addr_nets\":[", DEV_MAX, DEV_FULL, e ? dev_space(e, n) : 0);
    for (k = 0, first = 1; k < ACL_NETS; k++) {
        unsigned int mask = nets.n[k].mask, base = nets.n[k].ip & mask;
        int bits;

        if (!mask) continue;
        for (bits = 0; bits < 32 && (mask & (0x80000000u >> bits)); bits++);
        WEB_printf(req, "%s{\"n\":%d,\"subnet\":\"%u.%u.%u.%u/%d\"}", first ? "" : ",", k + 1,
            base >> 24, (base >> 16) & 255, (base >> 8) & 255, base & 255, bits);
        first = 0;
    }
    WEB_printf(req, "]");
    free(e);
}

/* JSON escaping also prevents an SSID from closing the enclosing script. */
static void wifi_ui_json(http_req *req, const char *s)
{
    /* escaped into a buffer and sent in pieces: every WEB_printf is a send (fflush),
     * one call per character meant hundreds of small packets for the client list */
    const unsigned char *p = (const unsigned char *)s;
    char out[160];
    int n = 0;

    out[n++] = '"';
    for (; *p; p++) {
        if (n > (int)sizeof(out) - 8) {
            out[n] = 0;
            WEB_printf(req, "%s", out);
            n = 0;
        }
        if (*p == '"' || *p == '\\') {
            out[n++] = '\\';
            out[n++] = *p;
        } else if (*p < 32 || *p == '<' || *p == '>' || *p == '&')
            n += sprintf(out + n, "\\u%04x", *p);
        else
            out[n++] = *p;
    }
    out[n++] = '"';
    out[n] = 0;
    WEB_printf(req, "%s", out);
}

/* the "crash" member: registers of the exception that ended the previous run, only when there
 * was one; to be decoded with the .elf of the image that was running then */
static void wifi_ui_crash_json(http_req *req)
{
    struct restart_crash c;

    if (restart_crash_last(&c))
        WEB_printf(req, ",\"crash\":{\"except\":%u,\"pc\":\"%08x\",\"ra\":\"%08x\",\"cause\":\"%08x\",\"badvaddr\":\"%08x\"}",
            c.except, c.pc, c.ra, c.cause, c.badvaddr);
}

void CGI_wifi_state(http_req *req)
{
    char val[256];
    CFG_get_str(CFG_WLN_ApCliEnable, val);
    WEB_printf(req, "{\"busy\":%d,\"revision\":%u,\"error\":%d,\"saved\":%d,\"stage\":\"%s\",\"mode\":\"%s\",\"ssid\":", wifi_ui_busy, wifi_ui_revision, wifi_ui_error, wifi_ui_saved, wifi_ui_stage,
               wifi_ui_is_gateway() ? "gateway" : wifi_ui_is_router() ? "router" : atoi(val) ? "repeater" : "ap");
    CFG_get_str(CFG_WLN_SSID1, val); wifi_ui_json(req,val);
    WEB_printf(req, ",\"uplink\":");
    CFG_get_str(CFG_WLN_ApCliSsid, val); wifi_ui_json(req,val);
    WEB_printf(req, ",\"uplink_bssid\":");
    CFG_get_str(CFG_WLN_ApCliBssid, val); wifi_ui_json(req,val);
    CFG_get_str(CFG_WLN_Channel, val);
    WEB_printf(req, ",\"channel\":%d,\"security\":", atoi(val));
    CFG_get_str(CFG_WLN_ApCliAuthMode, val); wifi_ui_json(req,val);
    CFG_get_str(CFG_WLN_AuthMode, val);
    WEB_printf(req, ",\"device_security\":\"%s\"", strncmp(val,"OPEN",4) ? "wpa2" : "open");
    CFG_get_str(CFG_SYS_USERS, val);
    WEB_printf(req, ",\"admin_user\":"); wifi_ui_json(req,val);
    CFG_get_str(CFG_SYS_ADMPASS, val);
    WEB_printf(req, ",\"admin_password_set\":%d,\"telnet\":%d", val[0] != '\0', CFG_telnet_allowed());
    val[0] = '\0'; CFG_get_str(CFG_SYS_TELNET_OFF, val);
    WEB_printf(req, ",\"telnet_off\":%d", !strcmp(val, "1"));
    {
        /* group of nodes (init/group.c): the role and, on a member, what the controller
         * manages there (the page marks those settings as coming from the group) */
        extern int group_restart_pending(void);
        extern void group_health(int *offline, int *no_controller);
        int offline, no_controller;
        char g[96];
        g[0] = '\0'; CFG_get_strn(CFG_SYS_GROUP_ROLE, g, sizeof g);
        WEB_printf(req, ",\"group_role\":"); wifi_ui_json(req, g[0] ? g : "off");
        if (strcmp(g, "member")) g[0] = '\0';
        else CFG_get_strn(CFG_SYS_GROUP_MANAGED, g, sizeof g);
        WEB_printf(req, ",\"group_managed\":"); wifi_ui_json(req, g);
        WEB_printf(req, ",\"group_restart_pending\":%d", group_restart_pending());
        group_health(&offline, &no_controller);
        WEB_printf(req, ",\"group_offline\":%d,\"group_no_controller\":%d", offline, no_controller);
    }
    {
        /* network conflicts for the status page: the cable on the uplink's network (bridge.c) and
         * the NAT networks with addresses of the main router (bit n - 1 = network n) */
        extern int bdg_cable_loop(void);
        extern unsigned net_extra_upstream_overlap(void);
        WEB_printf(req, ",\"cable_loop\":%d,\"net_overlap\":%u", bdg_cable_loop(), net_extra_upstream_overlap());
    }
    {
        /* logging: quiet serial console (init/logbuf.c) and Wi-Fi driver message level */
        extern int logbuf_serial_quiet_get(void);
        extern int logbuf_serial_sleeping(void);
        extern unsigned long RTDebugLevel;
        WEB_printf(req, ",\"serial_quiet\":%d,\"serial_sleeping\":%d,\"drv_log\":%lu",
            logbuf_serial_quiet_get(), logbuf_serial_sleeping(), RTDebugLevel);
    }
    /* device address in bridged mode: DHCP or fixed (saved values) */
    {
        /* radio and scheduled restart (saved values) */
        char r[CFG_STR_MAX_SZ + 1];	/* CFG_get_str copies without a limit */
        r[0] = '\0'; CFG_get_str(CFG_WLN_TxPower, r);
        WEB_printf(req, ",\"tx_power\":%d", r[0] ? atoi(r) : 100);
        r[0] = '\0'; CFG_get_str(CFG_WLN_HT_BW, r);
        WEB_printf(req, ",\"ht_bw\":%d", atoi(r));
        r[0] = '\0'; CFG_get_str(CFG_SYS_REBOOT_AT, r);
        WEB_printf(req, ",\"reboot_at\":"); wifi_ui_json(req, r);
        {
            /* LEDs: saved setting (empty = on) and whether they are off now (init/sched.c) */
            extern int sched_led_off_now(void);
            r[0] = '\0'; CFG_get_str(CFG_SYS_LED, r);
            WEB_printf(req, ",\"led\":"); wifi_ui_json(req, r);
            WEB_printf(req, ",\"led_off\":%d", sched_led_off_now());
        }
        {
            /* LED functions SYS_LED1..5 (init/led_func.c; pin null: unused) and the pins
             * usable now (GPIO39..44 and plain GPIOs that are free) */
            static const int led_ids[LED_ENTRIES] = { CFG_SYS_LED1, CFG_SYS_LED2, CFG_SYS_LED3, CFG_SYS_LED4, CFG_SYS_LED5 };
            unsigned long g1 = led_gpio1_mode();
            struct led_entry le;
            int i, n = 0;
            WEB_printf(req, ",\"leds\":[");
            for (i = 0; i < LED_ENTRIES; i++) {
                r[0] = '\0'; CFG_get_str(led_ids[i], r);
                led_entry_parse(r, &le);	/* invalid: unused */
                if (le.pin < 0)
                    WEB_printf(req, "%s{\"pin\":null,\"level\":\"high\",\"function\":\"hardware\"}", i ? "," : "");
                else
                    WEB_printf(req, "%s{\"pin\":%d,\"level\":\"%s\",\"function\":\"%s\"}", i ? "," : "",
                        le.pin, le.high ? "high" : "low", led_func_names[le.func]);
            }
            WEB_printf(req, "],\"led_pins\":[");
            for (i = 0; i <= LED_PIN_MAX; i++)
                if (!led_pin_reject(i, g1))
                    WEB_printf(req, "%s%d", n++ ? "," : "", i);
            WEB_printf(req, "]");
        }
        {
            /* buttons (init/btn_func.c): short press of the reset button (empty = reboot),
             * extra buttons SYS_BTN1..2 (pin null: unused) and the pins usable now */
            static const int btn_ids[BTN_ENTRIES] = { CFG_SYS_BTN1, CFG_SYS_BTN2 };
            unsigned long g1 = btn_gpio1_mode();
            struct btn_entry be;
            int i, n = 0, a;
            r[0] = '\0'; CFG_get_str(CFG_SYS_BTN_RST, r);
            a = r[0] ? btn_action_parse(r) : BTN_A_REBOOT;
            WEB_printf(req, ",\"btn_rst\":\"%s\",\"buttons\":[", btn_action_names[a < 0 ? BTN_A_REBOOT : a]);
            for (i = 0; i < BTN_ENTRIES; i++) {
                r[0] = '\0'; CFG_get_str(btn_ids[i], r);
                btn_entry_parse(r, &be);	/* invalid: unused */
                if (be.pin < 0)
                    WEB_printf(req, "%s{\"pin\":null,\"level\":\"low\",\"short\":\"none\",\"long\":\"none\"}", i ? "," : "");
                else
                    WEB_printf(req, "%s{\"pin\":%d,\"level\":\"%s\",\"short\":\"%s\",\"long\":\"%s\"}", i ? "," : "",
                        be.pin, be.high ? "high" : "low", btn_action_names[be.short_act], btn_action_names[be.long_act]);
            }
            WEB_printf(req, "],\"btn_pins\":[");
            for (i = 0; i <= BTN_PIN_MAX; i++)
                if (!btn_pin_reject(i, g1))
                    WEB_printf(req, "%s%d", n++ ? "," : "", i);
            WEB_printf(req, "]");
        }
        /* radio mode (9 b/g/n, 7 g/n, 6 n only), protection (0 auto, 1 on, 2 off),
         * short guard interval (1 on, 0 off) */
        r[0] = '\0'; CFG_get_str(CFG_WLN_WirelessMode, r);
        WEB_printf(req, ",\"radio_mode\":%d", r[0] ? atoi(r) : 9);
        r[0] = '\0'; CFG_get_str(CFG_WLN_BGProtection, r);
        WEB_printf(req, ",\"bg_protection\":%d", atoi(r));
        r[0] = '\0'; CFG_get_str(CFG_WLN_HT_GI, r);
        WEB_printf(req, ",\"ht_gi\":%d", r[0] ? atoi(r) : 1);
        /* clients of the device's networks: minimum signal, speed limit, devices list */
        {
            /* minimum signal per network (0 = off); the older global value stands in for the
             * networks until the list is first saved */
            char g[CFG_STR_MAX_SZ + 1];
            int k;
            g[0] = '\0'; CFG_get_str(CFG_SYS_RSSI_MIN, g);
            r[0] = '\0'; CFG_get_str(CFG_SYS_RSSI_NET, r);
            WEB_printf(req, ",\"rssi_net\":[");
            for (k = 1; k <= ACL_NETS; k++)
                WEB_printf(req, "%s%d", k > 1 ? "," : "", rssi_net_get(r, g, k));
            WEB_printf(req, "]");
        }
        r[0] = '\0'; CFG_get_str(CFG_SYS_RATE_DOWN, r);
        WEB_printf(req, ",\"rate_down\":%d", atoi(r));
        r[0] = '\0'; CFG_get_str(CFG_SYS_RATE_UP, r);
        WEB_printf(req, ",\"rate_up\":%d", atoi(r));
        wifi_ui_devices_json(req);
        {
            unsigned int nets = acl_allow_nets();
            int k, first = 1;
            WEB_printf(req, ",\"allow_nets\":[");
            for (k = 1; k <= ACL_NETS; k++)
                if (nets & (1u << (k - 1))) { WEB_printf(req, "%s%d", first ? "" : ",", k); first = 0; }
            WEB_printf(req, "]");
        }
    }
    val[0] = '\0'; CFG_get_str(CFG_SYS_LAN_STATIC, val);
    WEB_printf(req, ",\"lan_static\":%d,\"lan_ip\":", !strcmp(val, "1"));
    val[0] = '\0'; CFG_get_str(CFG_LAN_IP, val); wifi_ui_json(req, val);
    WEB_printf(req, ",\"lan_mask\":");
    val[0] = '\0'; CFG_get_str(CFG_LAN_MSK, val); wifi_ui_json(req, val);
    WEB_printf(req, ",\"lan_gw\":");
    val[0] = '\0'; CFG_get_str(CFG_LAN_GW, val); wifi_ui_json(req, val);
    WEB_printf(req, ",\"lan_dns\":");
    val[0] = '\0'; CFG_get_str(CFG_DNS_SVR + 1, val); wifi_ui_json(req, val);
    WEB_printf(req, ",\"rescue_address\":");
    val[0] = '\0'; CFG_get_str(CFG_SYS_RESCUE_IP, val); wifi_ui_json(req, val);
    WEB_printf(req, ",\"rescue_wait\":");
    val[0] = '\0'; CFG_get_str(CFG_SYS_RESCUE_WAIT, val); wifi_ui_json(req, val);
    WEB_printf(req, ",\"uplink_wd\":");
    val[0] = '\0'; CFG_get_str(CFG_SYS_UPLINK_WD, val); wifi_ui_json(req, val);
    val[0] = '\0'; CFG_get_str(CFG_WLN_CountryRegion, val);
    WEB_printf(req, ",\"country_region\":%d,\"country_code\":", atoi(val));
    val[0] = '\0'; CFG_get_str(CFG_WLN_CountryCode, val); wifi_ui_json(req, val);
    WEB_printf(req, ",\"chip\":\"MT7628KN\",\"board\":\"" BOARD_NAME "\",\"version\":"); wifi_ui_json(req,sys_cust_ver);
    { extern int health_ram_trial(void); WEB_printf(req, ",\"ram_run\":%d", health_ram_trial()); }
    WEB_printf(req, ",\"build\":%u,\"uptime\":%u,\"last_restart\":\"%s\"", sys_build_time, (unsigned int)(cyg_current_time()/100),
        restart_reason_text(restart_reason_last(0)));
    { extern unsigned int CFG_revision(void); WEB_printf(req, ",\"settings_rev\":\"%08x\"", CFG_revision()); }
    wifi_ui_crash_json(req);
    CFG_get_str(CFG_WLN_ApCliEnable, val);
    if (atoi(val)) {
        int up = wifi_ui_uplink_connected();
        WEB_printf(req, ",\"uplink_status\":\"%s\"", up == 2 ? "authenticating" : up > 0 ? "connected" : up == 0 ? "disconnected" : "unknown");
    }
    {
        static const char *const names[] = { "off", "starting", "clock", "handshake", "connected", "error" };
        char pub[45];
        unsigned long rx, tx;
        int st = wg_ecos_state();
        CFG_get_str(CFG_SYS_WG_EN, val);
        WEB_printf(req, ",\"wireguard\":{\"enabled\":%d,\"address\":", atoi(val) == 1);
        CFG_get_str(CFG_SYS_WG_ADDR, val); wifi_ui_json(req, val);
        WEB_printf(req, ",\"peer_public_key\":");
        CFG_get_str(CFG_SYS_WG_PEER, val); wifi_ui_json(req, val);
        WEB_printf(req, ",\"endpoint\":");
        CFG_get_str(CFG_SYS_WG_HOST, val); wifi_ui_json(req, val);
        CFG_get_str(CFG_SYS_WG_PORT, val);
        WEB_printf(req, ",\"port\":%d", atoi(val));
        CFG_get_str(CFG_SYS_WG_KEEPALIVE, val);
        {
            extern int wg_ecos_watchdog_minutes(void);
            char wd[8];
            wd[0] = '\0'; CFG_get_strn(CFG_SYS_WG_WATCHDOG, wd, sizeof wd);
            WEB_printf(req, ",\"watchdog\":%d", atoi(wd));
        }
        WEB_printf(req, ",\"keepalive\":%d,\"dns\":", atoi(val));
        val[0] = '\0'; CFG_get_str(CFG_SYS_WG_DNS, val); wifi_ui_json(req, val[0] ? val : "1.1.1.1");
        val[0] = '\0'; CFG_get_str(CFG_SYS_WG_TRANSPORT, val);
        WEB_printf(req, ",\"transport\":\"%s\",\"wss_path\":", strcmp(val, "wss") ? "udp" : "wss");
        val[0] = '\0'; CFG_get_str(CFG_SYS_WG_WSS_PATH, val); wifi_ui_json(req, val);
        WEB_printf(req, ",\"wss_name\":");
        val[0] = '\0'; CFG_get_str(CFG_SYS_WG_WSS_NAME, val); wifi_ui_json(req, val);
        WEB_printf(req, ",\"wss_key\":");
        val[0] = '\0'; CFG_get_str(CFG_SYS_WG_WSS_KEY, val); wifi_ui_json(req, val);
        CFG_get_str(CFG_SYS_WG_PSK, val);
        WEB_printf(req, ",\"preshared_key_set\":%d,\"public_key\":", val[0] != '\0');
        wg_ecos_public_key(pub); wifi_ui_json(req, pub);
        wg_ecos_counters(&rx, &tx);
        WEB_printf(req, ",\"state\":\"%s\",\"status\":", st >= 0 && st <= 5 ? names[st] : "error");
        wifi_ui_json(req, wg_ecos_status());
        WEB_printf(req, ",\"handshake_age\":%ld,\"rx_bytes\":%lu,\"tx_bytes\":%lu", wg_ecos_handshake_age(), rx, tx);
        {
            extern int netif_totals(const char *name, unsigned long *rx_hi, unsigned long *rx_lo,
                unsigned long *tx_hi, unsigned long *tx_lo);
            unsigned long rh = 0, rl = 0, th = 0, tl = 0;
            if (netif_totals("wg0", &rh, &rl, &th, &tl)) { rh = th = 0; rl = rx; tl = tx; }
            WEB_printf(req, ",\"rx_total\":[%lu,%lu],\"tx_total\":[%lu,%lu]}", rh, rl, th, tl);
        }
        {
            extern int wifi_ui_open_fds(void);
            WEB_printf(req, ",\"open_fds\":%d", wifi_ui_open_fds());
            {
                extern const char *wg_ecos_wss_error(void);
                WEB_printf(req, ",\"wss_error\":"); wifi_ui_json(req, wg_ecos_wss_error());
            }
        }
    }
    {
        int n;
        WEB_printf(req, ",\"startup\":[");
        for (n = 0; n < CLI_BOOT_LINES; n++) {
            val[0] = '\0';
            CFG_get_str(CLI_boot_ids[n], val);
            WEB_printf(req, "%s{\"command\":", n ? "," : "");
            wifi_ui_json(req, val);
            WEB_printf(req, ",\"result\":");
            wifi_ui_json(req, val[0] ? CLI_boot_result(n) : "");
            WEB_printf(req, "}");
        }
        WEB_printf(req, "]");
    }
    val[0] = '\0'; CFG_get_str(CFG_SYS_MDNS_NAME, val);
    WEB_printf(req, ",\"mdns_name\":"); wifi_ui_json(req, val);
    /* the device name: the mDNS name if it is valid, else SYS_NAME if valid, else empty (the page shows its default) */
    if (!device_name_valid(val)) { val[0] = '\0'; CFG_get_str(CFG_SYS_NAME, val); if (!device_name_valid(val)) val[0] = '\0'; }
    WEB_printf(req, ",\"device_name\":"); wifi_ui_json(req, val);
    {
        extern unsigned long wg_ecos_unix_time(int sync);
        extern int sched_tz(void);
        extern int sched_minute(unsigned long unix_time, int tz_minutes);
        unsigned long t = wg_ecos_unix_time(0);
        int m = t ? sched_minute(t, sched_tz()) : 0;
        if (t) WEB_printf(req, ",\"time\":\"%02d:%02d\"", m / 60, m % 60);
        else WEB_printf(req, ",\"time\":\"\"");
        WEB_printf(req, ",\"tz_offset\":%d", sched_tz());
        /* saved value: fixed minutes or "EU:<minutes>" with automatic summer time */
        val[0] = '\0'; CFG_get_str(CFG_SYS_TZ_OFFSET, val);
        WEB_printf(req, ",\"tz_setting\":"); wifi_ui_json(req, val);
        val[0] = '\0'; CFG_get_strn(CFG_SYS_NTPSRV, val, sizeof val);
        WEB_printf(req, ",\"ntp_server\":"); wifi_ui_json(req, val);
    }
    val[0] = '\0'; CFG_get_str(CFG_SYS_LOG_SERVER, val);
    WEB_printf(req, ",\"log_server\":"); wifi_ui_json(req, val);
    {
        extern void mdns_status(const char **state, unsigned *queries, unsigned *answers, unsigned *noaddr);
        const char *ms; unsigned q, an, na;
        mdns_status(&ms, &q, &an, &na);
        WEB_printf(req, ",\"mdns\":{\"state\":\"%s\",\"queries\":%u,\"answers\":%u,\"no_address\":%u}", ms, q, an, na);
    }
    net_state(req);
    WEB_printf(req, ",\"firmware\":{\"busy\":%d,\"state\":", ramboot_web_busy());
    wifi_ui_json(req, ramboot_web_state());
    WEB_printf(req, ",\"error\":");
    wifi_ui_json(req, ramboot_web_error());
    WEB_printf(req, ",\"incomplete\":%d,\"cal_incomplete\":%d}}", ramboot_fw_incomplete(), ramboot_cal_incomplete());
}

/* append s to out (size bytes), cut at the end of out */
static void wifi_ui_cat(char *out, int size, const char *s)
{
    int n = (int)strlen(out);
    while (*s && n < size - 1) out[n++] = *s++;
    out[n] = 0;
}

/* Per-SSID lists such as "WPA2PSK;OPEN;OPEN;OPEN": replace item 0, keep the
 * others, pad to 4 items with pad. Cut at size bytes: the stored list can be
 * up to 255 characters (CLI, restored settings). */
static void wifi_ui_list_first(char *out, int size, const char *cur, const char *first, const char *pad)
{
    const char *p = strchr(cur, ';');
    int items = 1, i;
    out[0] = 0;
    wifi_ui_cat(out, size, first);
    if (p) {
        wifi_ui_cat(out, size, p);
        for (; *p; p++) if (*p == ';') items++;
    }
    for (i = items; i < 4; i++) { wifi_ui_cat(out, size, ";"); wifi_ui_cat(out, size, pad); }
}

/* "aa:bb:cc:dd:ee:ff" */
static int wifi_ui_mac(const char *s)
{
    int i;
    if (!s || strlen(s) != 17) return 0;
    for (i = 0; i < 17; i++) {
        char c = s[i];
        if (i % 3 == 2) { if (c != ':') return 0; }
        else if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return 0;
    }
    return 1;
}

/* Wi-Fi uplink with bridged networks: 1 = one MAC address for every client (driver MAT),
 * 0 = MAC repeater (one station per client towards the main router; default). With MAC
 * repeater the MT7628 can fail the main router's group key rekey (reason 16). */
static int wifi_uplink_mat(void)
{
    char v[CFG_STR_MAX_SZ + 1];	/* CFG_get_str copies without a limit */
    v[0] = 0;
    CFG_get_str(CFG_SYS_UPLINK_MAT, v);
    return !strcmp(v, "1");
}

/* 0 = the unit does not connect again when the main router's broadcasts stop arriving */
static int wifi_uplink_rejoin(void)
{
    char v[CFG_STR_MAX_SZ + 1];	/* CFG_get_str copies without a limit */
    v[0] = 0;
    CFG_get_str(CFG_WAN_UPLINK_REJOIN, v);
    return strcmp(v, "0") != 0;
}

/* The UPLINK_BSSID to save. The pin belongs to one uplink SSID: when the parameter is
 * absent (sent == NULL) the saved one is kept only for the saved SSID. Empty clears it. */
static char *wifi_uplink_bssid(char *sent, const char *ssid, char *buf, int size)
{
    char cur[64];
    if (sent) return sent;
    cur[0] = buf[0] = 0;
    CFG_get_strn(CFG_WLN_ApCliSsid, cur, sizeof cur);
    if (!strcmp(cur, ssid)) CFG_get_strn(CFG_WLN_ApCliBssid, buf, size);
    return buf;
}

/* Gateway mode: opmode 1, Ethernet is the WAN, Wi-Fi the LAN behind NAT. */
static int wifi_ui_is_gateway(void)
{
    char v[16];
    v[0] = 0; CFG_get_strn(CFG_SYS_OPMODE, v, sizeof v);
    return atoi(v) == 1;
}

/* Router (WISP) mode: opmode 2 with apcli0 as WAN. */
static int wifi_ui_is_router(void)
{
    char v[16];
    v[0] = 0; CFG_get_strn(CFG_SYS_OPMODE, v, sizeof v);
    if (atoi(v) != 2) return 0;
    v[0] = 0; CFG_get_strn(CFG_WLN_ApCliEnable, v, sizeof v);
    return atoi(v) != 0;
}

static int wifi_ui_net_differs(int n, const char *ssid, const char *security, const char *key);

/* The page sends the revision of the settings it shows (X-Settings-Rev, from wifi_state): if
 * they changed since, its values are old and nothing is written. Requests without it (scripts)
 * are not checked. Called by every handler that saves, before anything else */
static int cfg_page_stale(http_req *req)
{
    extern unsigned int CFG_revision(void);
    char now[12];
    if (!req->settings_rev || !*req->settings_rev) return 0;
    snprintf(now, sizeof now, "%08x", CFG_revision());
    if (!strcmp(req->settings_rev, now)) return 0;
    WEB_printf(req,"ERROR: the settings changed since this page was loaded: reload the page, then make the change again");
    return 1;
}

/* Saved rescue address, for the saves that must keep the NAT networks out of its range. text (24
 * bytes): as a.b.c.d/prefix. lan: address of the LAN in the router modes, 0 if it is bridged.
 * Returns 0 if the LAN is already in that range: the rescue address is not added (init/lan_start.c) */
static int wifi_ui_rescue(unsigned long lan, char *text, unsigned long *ip, unsigned long *mask)
{
    extern int net_extra_parse(const char *s, unsigned long *ip, unsigned long *mask);
    text[0] = 0; CFG_get_strn(CFG_SYS_RESCUE_IP, text, 24);
    if (!text[0] || net_extra_parse(text, ip, mask)) { strcpy(text, "192.168.11.1/24"); net_extra_parse(text, ip, mask); }
    return !lan || (lan & *mask) != (*ip & *mask);
}

void CGI_wifi_apply(http_req *req)
{
    extern int group_wait_left(void);
    extern unsigned group_shared_nets(void);
    struct wifi_change { int id; const char *value; char old[256]; };
    struct wifi_change *changes;
    char *mode, *ssid, *key, *uplink, *upkey, *security, *channel, *end, *save, *dsec;
    char *lanaddr, *landhcp, *bssid;
    char curkey[256], curup[256], curupkey[256], curauth[256], curbssid[64];
    char authl[256], encl[256], hidel[256], curl[256];
    char lanip[20], lanmask[20], dstart[20], dend[20];
    int repeater, router, gateway, routed, was_routed, open_ap, ch, count = 0, i;
    unsigned long lan = 0;
    static int created;
    if (req->method != METHOD_POST) { WEB_printf(req,"ERROR: POST required"); return; }
    if (cfg_page_stale(req)) return;
    if (wifi_ui_busy) { WEB_printf(req, group_wait_left() ? GROUP_BUSY_ERR : "ERROR: configuration is busy"); return; }
    mode = WEB_query(req,"MODE"); ssid = WEB_query(req,"SSID");
    key = WEB_query(req,"PASSWORD"); uplink = WEB_query(req,"UPLINK_SSID");
    upkey = WEB_query(req,"UPLINK_PASSWORD"); security = WEB_query(req,"UPLINK_SECURITY");
    channel = WEB_query(req,"CHANNEL");
    save = WEB_query(req,"SAVE");
    dsec = WEB_query(req,"DEVICE_SECURITY");
    if (save && strcmp(save,"0") && strcmp(save,"1")) goto invalid;
    if (!mode || (strcmp(mode,"ap") && strcmp(mode,"repeater") && strcmp(mode,"router") && strcmp(mode,"gateway"))) goto invalid;
    repeater = !strcmp(mode,"repeater");
    router = !strcmp(mode,"router");
    gateway = !strcmp(mode,"gateway");
    routed = router || gateway;
    was_routed = wifi_ui_is_router() || wifi_ui_is_gateway();
    lanaddr = WEB_query(req,"LAN_ADDRESS"); landhcp = WEB_query(req,"LAN_DHCP"); bssid = WEB_query(req,"UPLINK_BSSID");
    if (routed) {
        extern int net_extra_parse(const char *s, unsigned long *ip, unsigned long *mask);
        unsigned long lip, lmask, base;
        struct in_addr a;
        if (!lanaddr || !*lanaddr) lanaddr = gateway ? "192.168.11.1/24" : "10.0.1.1/24";
        if (net_extra_parse(lanaddr, &lip, &lmask)) { WEB_printf(req,"ERROR: LAN_ADDRESS must be IPv4/prefix (8-30), for example 10.0.1.1/24"); return; }
        if (landhcp && strcmp(landhcp,"0") && strcmp(landhcp,"1")) goto invalid;
        lan = lip;
        {
            /* the saved NAT networks 2-7 stay as they are: the LAN must not take their range
             * (setup_apply and networks_apply refuse it too) */
            extern int net_extra_rescue_net_in(int bridge, unsigned long ip, unsigned long mask);
            if ((i = net_extra_rescue_net_in(0, lip, lmask)) != 0) { WEB_printf(req,"ERROR: LAN_ADDRESS overlaps network %d: choose another, or change the range of network %d first", i, i); return; }
        }
        {
            extern int net_extra_same_range(unsigned long ip, unsigned long mask, unsigned long ip2, unsigned long mask2);
            unsigned long wip, wmask;
            char en[8];
            en[0] = 0; CFG_get_strn(CFG_SYS_WG_EN, en, sizeof en);
            if (atoi(en) == 1 && wg_ui_saved(&wip, &wmask) >= 0 && net_extra_same_range(lip, lmask, wip, wmask)) { WEB_printf(req,"ERROR: LAN_ADDRESS overlaps the WireGuard network"); return; }
        }
        a.s_addr = lip; strcpy(lanip, inet_ntoa(a));
        a.s_addr = lmask; strcpy(lanmask, inet_ntoa(a));
        base = ntohl(lip & lmask);
        a.s_addr = htonl(base + 100); strcpy(dstart, inet_ntoa(a));
        a.s_addr = htonl(base + 199 < ntohl(lip | ~lmask) ? base + 199 : ntohl(lip | ~lmask) - 1); strcpy(dend, inet_ntoa(a));
    }
    if (bssid && *bssid && !wifi_ui_mac(bssid)) { WEB_printf(req,"ERROR: UPLINK_BSSID must be aa:bb:cc:dd:ee:ff or empty"); return; }
    /* DEVICE_SECURITY=wpa2 with an empty PASSWORD keeps the current key.
     * Without DEVICE_SECURITY, an empty PASSWORD makes the network open. */
    if (dsec && !strcmp(dsec,"open")) open_ap = 1;
    else if (dsec && !strcmp(dsec,"wpa2")) {
        open_ap = 0;
        if (!key || !*key) {
            CFG_get_str(CFG_WLN_AuthMode,curauth);
            CFG_get_str(CFG_WLN_WPAPSK1,curkey);
            if (strncmp(curauth,"WPA2PSK",7) || !wifi_ui_key(curkey)) goto invalid;
            key = curkey;
        }
    } else if (dsec) goto invalid;
    else open_ap = !key || !*key;
    if (!wifi_ui_text(ssid,1,32) || (!open_ap && !wifi_ui_key(key)) || !channel) goto invalid;
    ch = strtol(channel,&end,10);
    if (*end || ch < 1 || ch > 13) goto invalid;
    if (repeater || router) {
        if (!wifi_ui_text(uplink,1,32) || !security) goto invalid;
        if (strcmp(security,"open") && strcmp(security,"wpa2") && strcmp(security,"mixed")) goto invalid;
        if (strcmp(security,"open") && (!upkey || !*upkey)) {
            /* Same uplink SSID: keep its stored password. */
            CFG_get_str(CFG_WLN_ApCliSsid,curup);
            CFG_get_str(CFG_WLN_ApCliWPAPSK,curupkey);
            if (!strcmp(curup,uplink)) upkey = curupkey;
        }
        if (strcmp(security,"open") && !wifi_ui_key(upkey)) goto invalid;
        bssid = wifi_uplink_bssid(bssid, uplink, curbssid, sizeof curbssid);
    }
    /* another mode: the NAT networks stay as saved, network 1 becomes the LAN or a NAT network again */
    curl[0] = 0; CFG_get_str(CFG_SYS_OPMODE, curl);
    if (atoi(curl) != (gateway ? 1 : router ? 2 : 3)) {
        extern int net_extra_rescue_net_in(int bridge, unsigned long ip, unsigned long mask);
        unsigned long rip, rmask;
        char rescue[24];
        if (wifi_ui_rescue(lan, rescue, &rip, &rmask) && (i = net_extra_rescue_net_in(!routed, rip, rmask)) != 0) { WEB_printf(req,"ERROR: network %d is in the range of the rescue address %s: change the range of network %d, or the rescue address, before the mode", i, rescue, i); return; }
    }
    if (group_wait_left() &&
        (wifi_ui_uplink_differs(repeater || router, uplink, bssid, security, upkey) ||
         ((group_shared_nets() & 1) && wifi_ui_net_differs(0, ssid, open_ap ? "open" : "wpa2", open_ap ? "" : key)))) {
        WEB_printf(req, GROUP_BUSY_ERR); return;
    }
    curl[0] = 0; CFG_get_str(CFG_WLN_AuthMode, curl);
    wifi_ui_list_first(authl, sizeof authl, curl, open_ap ? "OPEN" : "WPA2PSK", "OPEN");
    curl[0] = 0; CFG_get_str(CFG_WLN_EncrypType, curl);
    wifi_ui_list_first(encl, sizeof encl, curl, open_ap ? "NONE" : "AES", "NONE");
    curl[0] = 0; CFG_get_str(CFG_WLN_HideSSID, curl);
    /* this form has no field for it: network 1 stays hidden if it was */
    wifi_ui_list_first(hidel, sizeof hidel, curl, curl[0] == '1' ? "1" : "0", "0");
    changes = calloc(40,sizeof(*changes));
    if (!changes) { WEB_printf(req,"ERROR: insufficient memory"); return; }
#define WIFI_CHANGE(k,v) do { changes[count].id=(k); changes[count++].value=(v); } while(0)
    /* Opmode 3 bridges Ethernet and Wi-Fi; ApCliEnable selects the uplink.
     * Router: opmode 2, apcli0 is the WAN, the LAN gets its own address.
     * Gateway: opmode 1, Ethernet is the WAN (DHCP), Wi-Fi the LAN. */
    WIFI_CHANGE(CFG_SYS_OPMODE,gateway ? "1" : router ? "2" : "3");
    WIFI_CHANGE(CFG_LAN_IP_MODE,routed ? "1" : "0");
    WIFI_CHANGE(CFG_LAN_DHCPD_EN,routed && !(landhcp && !strcmp(landhcp,"0")) ? "1" : "0");
    if (gateway) WIFI_CHANGE(CFG_WAN_IP_MODE,"2");
    if (routed) {
        WIFI_CHANGE(CFG_LAN_IP,lanip);
        WIFI_CHANGE(CFG_LAN_MSK,lanmask);
        WIFI_CHANGE(CFG_LAN_DHCPD_START,dstart);
        WIFI_CHANGE(CFG_LAN_DHCPD_END,dend);
    }
    WIFI_CHANGE(CFG_WLN_EN,"1");
    WIFI_CHANGE(CFG_WLN_SSID1,ssid);
    WIFI_CHANGE(CFG_WLN_AutoSSID,"1");
    /* only SSID1's entries: the extra networks keep theirs */
    WIFI_CHANGE(CFG_WLN_AuthMode,authl);
    WIFI_CHANGE(CFG_WLN_EncrypType,encl);
    WIFI_CHANGE(CFG_WLN_WPAPSK1,open_ap ? "" : key);
    WIFI_CHANGE(CFG_WLN_HideSSID,hidel);
    {
        /* radio mode and channel width are chosen in the Wi-Fi radio section: kept here
         * (they used to be reset to b/g/n and 20 MHz by every save of this form) */
        static char rm[CFG_STR_MAX_SZ + 1], bwv[CFG_STR_MAX_SZ + 1];	/* CFG_get_str copies without a limit */
        rm[0] = bwv[0] = '\0';
        CFG_get_str(CFG_WLN_WirelessMode, rm);
        CFG_get_str(CFG_WLN_HT_BW, bwv);
        WIFI_CHANGE(CFG_WLN_WirelessMode, !strcmp(rm,"6") ? "6" : !strcmp(rm,"7") ? "7" : "9");
        WIFI_CHANGE(CFG_WLN_HT_BW, !strcmp(bwv,"1") ? "1" : "0");
    }
    WIFI_CHANGE(CFG_WLN_AutoChannelSelect,"0");
    WIFI_CHANGE(CFG_WLN_Channel,channel);
    WIFI_CHANGE(CFG_WLN_ApCliEnable,repeater || router ? "1" : "0");
    WIFI_CHANGE(CFG_WLN_MACRepeaterEn,repeater && !wifi_uplink_mat() ? "1" : "0");
    if (repeater || router) {
        WIFI_CHANGE(CFG_WLN_ApCliSsid,uplink);
        WIFI_CHANGE(CFG_WLN_ApCliBssid,bssid);
        WIFI_CHANGE(CFG_WLN_ApCliAuthMode,!strcmp(security,"open") ? "OPEN" :
                    (!strcmp(security,"mixed") ? "WPAPSKWPA2PSK" : "WPA2PSK"));
        WIFI_CHANGE(CFG_WLN_ApCliEncrypType,!strcmp(security,"open") ? "NONE" :
                    (!strcmp(security,"mixed") ? "TKIPAES" : "AES"));
        WIFI_CHANGE(CFG_WLN_ApCliWPAPSK,!strcmp(security,"open") ? "" : upkey);
    }
#undef WIFI_CHANGE
    for (i=0; i<count; i++) CFG_get_str(changes[i].id,changes[i].old);
    for (i=0; i<count; i++) {
        if (CFG_set_str(changes[i].id,(char *)changes[i].value) < 0) {
            int j;
            for (j=0; j<=i; j++) CFG_set_str(changes[j].id,changes[j].old);
            CFG_commit(CFG_NO_EVENT);
            free(changes); WEB_printf(req,"ERROR: settings could not be applied"); return;
        }
    }
    free(changes);
    /* Suppress automatic monitor events: this worker applies without reboot. */
    CFG_commit(CFG_NO_EVENT);
    cfg_user_unsaved = 1; /* until saved: stays so with SAVE=0 or a failed restart or save */
    {
        /* a group controller: the new generation is set now, so the group thread does not publish
         * and save it before the worker (or the save below) writes the change: one save */
        extern void group_cfg_lock(void);
        extern void group_cfg_unlock(void);
        extern void group_cfg_precommit(void);
        group_cfg_lock();
        group_cfg_precommit();
        group_cfg_unlock();
    }
    if (routed || was_routed) {
        /* the LAN address and the WAN change only at boot: save and restart */
        wg_seed_for_save();
        if (CFG_save_user()) { WEB_printf(req,"ERROR: saving to flash failed"); return; }
        WEB_printf(req,"OK");
        { extern void group_reboot(void); group_reboot(); }
        return;
    }
    /* Settings are saved unless SAVE=0 (kept for older clients). */
    wifi_ui_save_pending=!save || !strcmp(save,"1");
    wifi_ui_saved=0;
    wifi_ui_revision++;
    wifi_ui_error = 0;
    wifi_ui_stage = "queued";
    wifi_ui_busy = 1;
    if (!created) {
        cyg_semaphore_init(&wifi_ui_wake,0);
        cyg_thread_create(12,wifi_ui_worker,0,"wifi apply",wifi_ui_stack,
                          sizeof(wifi_ui_stack),&wifi_ui_handle,&wifi_ui_thread);
        created = 1;
        cyg_thread_resume(wifi_ui_handle);
    }
    cyg_semaphore_post(&wifi_ui_wake);
    WEB_printf(req,"OK");
    return;
invalid:
    WEB_printf(req,"ERROR: check mode, SSIDs, channel and passwords (empty for an open network, or 8-63 ASCII characters)");
}

static int wifi_ui_restart(void)
{
    extern int CFG_parse_wlan(struct cfgobj_list_t *cfg_lp);
    extern struct cfgobj_list_t cfg_list;
    extern int Wireless_down(void);
    extern int Wireless_start(void);
    int rc = 0;
#if (MODULE_DHCPS == 1)
    extern void DHCPD_down(void);
    /* The factory profile starts a DHCP server. Updating its config alone
     * leaves that daemon serving the old subnet until the next cold boot. */
    wifi_ui_stage = "stopping_dhcp_server";
    DHCPD_down();
#endif
#ifdef CONFIG_BRIDGE
    extern int BRG_start(int cmd);
    wifi_ui_stage = "stopping_bridge";
    BRG_start(0);
#endif
    /* Keep Ethernet, its DHCP lease and management sockets alive. */
    wifi_ui_stage = "stopping_wifi";
    netif_down("apcli0"); /* Also stop the OLD uplink when selecting AP. */
    Wireless_down();
    wifi_ui_stage = "parsing_config";
    if (CFG_parse_wlan(&cfg_list) < 0) rc = -1;
    interface_config(); /* Rebuild bridge members; does not reset Ethernet. */
    wifi_ui_stage = "starting_wifi";
    if (Wireless_start() < 0) rc = -2;
#ifdef CONFIG_BRIDGE
    wifi_ui_stage = "starting_bridge";
    BRG_start(1);
#endif
    return rc;
}

void sc_convert(char *instr)
{
	char *p;	
	
    p = instr;
    while(*p)
    {
    	if((*p == '"') || (*p == '\'') || (*p == '\\'))
    	{
    		memmove(p+1, p, strlen(p)+1);
    		*p = '\\';
    		p++; 
    	}
    	p++;
    }
}

void CGI_var_map(http_req *req, char *name, int id)
{
	char val[512] = {0};
	CFG_get_str(id, val);
	sc_convert(val);
	WEB_printf(req, "addCfg('%s',0x%08x,'%s');\n",name,id,val);
}

void CGI_var_map_array(http_req *req, char *name, int id, int num)
{
	char val[512] = {0};
	int i;
	for( i=0; i<num ; i++)
	{
		val[0]='\0';
		CFG_get_str(id+i, val);
		sc_convert(val);
		WEB_printf(req, "addCfg('%s%d',0x%08x,'%s');\n",name,i+1,id+i,val);
	}
}

char * CGI_put_var(http_req *req, char *var)
{
    char *val;
    val=WEB_query(req, var);
    if (val)
        WEB_printf(req, "%s", val );
	return val;
}


// 4
int CGI_do_wan_connect(http_req *req) { 

   char *action ;
   char *argv[1];
	int rc=CGI_RC_CONNECTING;
        
   action = WEB_query(req,"action");
   if (!action) return -1;

   	switch (*action)
	{
#if	(MODULE_WANIF==0)
	case '1': // call release function here
     	DHCPC_release_one(SYS_lan_if);
		rc=8;
     	break ;
	case '2': // call renew function here
    	DHCPC_renew(SYS_lan_if);
     	break ;
#else
#if (MODULE_DHCPC == 1)	
     case '1': // call release function here
     	DHCPC_release_one(SYS_wan_if);
		rc=8;
     	break ;
     case '2': // call renew function here
     	DHCPC_renew(SYS_wan_if);
     	break ;
#endif
#if (MODULE_PPPOE == 1)	
     case '3': // call connection function here
     	argv[0] = "up";
     	pppoe_cmd(1, argv);
    	 break ;
     case '4': // call disconnected function here
     	argv[0] = "down";
     	pppoe_cmd(1, argv);
		rc=8;
    	 break ;
#endif
#if (MODULE_PPTP == 1)	
     case '5': // call pptp connection function here
     	argv[0] = "up";
     	pptp_cmd(1, argv);
        break;
        
     case '6': // call disconnected function here
     	argv[0] = "down";
     	pptp_cmd(1, argv);
		rc=8;
        break;    
#endif
#if (MODULE_L2TP == 1)	 
     case '7': // call pptp connection function here
     	argv[0] = "up";
     	l2tp_cmd(1, argv);
        break;
      
     case '8': // call disconnected function here
     	argv[0] = "down";
     	l2tp_cmd(1, argv);
		rc=8;
        break;   
#endif    	 
#endif
   }                                        
    return rc;
} 

void CGI_reset_default(void)
{
	diag_printf("CGI_reset_default----->\n");
	
	CFG_reset_default();
	
	mon_snd_cmd(MON_CMD_REBOOT);
}
//add by rong
int IsHexChar(char ch)
{
if((ch>='0' && ch<='9') || (ch>='a' && ch<='f') ||(ch>='A' && ch<='F'))
return 1;
else
return 0;
}
unsigned char CharToValue(char c)
{
if(c>='0' && c<='9')
{
return c-'0';
}
if(c>='A' && c<='F')
{
return c-'A'+10;
}
if(c>='a' && c<='f')
{
return c-'a'+10;
}
}
unsigned char TwoCharToByte(char h,char l)
{
return (unsigned char)(CharToValue(h)*16 + CharToValue(l));
}
//add by seen
void CGI_do_update_mac(http_req *req)
{
	char *mac_addr,mac4[7],mac6[7],mac8[7];
	char mac2E[8],mac30[8],mac32[8];
	unsigned char mac_adrr1;
	int i = 0,j=0;
	if ((mac_addr = WEB_query(req,"UMAC"))==0)
		return -1;
	/*解析mac*/
	diag_printf("[MAC]%s\n",mac_addr);
	for(i=0,j=0;i<17;i++){
		if((i+1)%3 == 0){
			j += 1;
			continue;
		}

		if(i < 5){
			(j==1)?(mac2E[i-j-2+3] = mac_addr[i]):(mac2E[i-j+2+3] = mac_addr[i]);
		}else if(i < 11){
			(j==3)?(mac30[i-j-4-2+3] = mac_addr[i]):(mac30[i-j-4+2+3] = mac_addr[i]);
		}else if(i < 17){
			(j==5)?(mac32[i-j-8-2+3] = mac_addr[i]):(mac32[i-j-8+2+3] = mac_addr[i]);
		}
	}
	for(i=0,j=0;i<17;i++){
		if((i+1)%3 == 0){
			j += 1;
			continue;
		}

		if(i < 5){
			(j==1)?(mac4[i-j-2+2] = mac_addr[i]):(mac4[i-j+2+2] = mac_addr[i]);
		}else if(i < 11){
			(j==3)?(mac6[i-j-4-2+2] = mac_addr[i]):(mac6[i-j-4+2+2] = mac_addr[i]);
		}else if(i < 17){
			(j==5)?(mac8[i-j-8-2+2] = mac_addr[i]):(mac8[i-j-8+2+2] = mac_addr[i]);
		}
	}
	mac4[0] = '4';
	mac4[1] = '=';
	mac4[6] = '\0';

	mac6[0] = '6';
	mac6[1] = '=';
	mac6[6] = '\0';

	mac8[0] = '8';
	mac8[1] = '=';
	mac8[6] = '\0';
	diag_printf("Mac4=%s,Mac6=%s,Mac8=%s\n",mac4,mac6,mac8);
//add by rong
	diag_printf("%c\n",mac8[2]);
	diag_printf("%c\n",mac8[3]);
	mac_adrr1=TwoCharToByte(mac8[2],mac8[3]);
	
	mac_adrr1=mac_adrr1+1;
	diag_printf("%d\n",mac_adrr1);
	int aa=mac_adrr1/16;
	int bb=mac_adrr1%16;
	if(aa>=0&&aa<=9){
		aa=aa+0x30;
		
		}
	if(aa>=10&&aa<=15){
		aa=aa-10+'A';
		
		}
	if(bb>=0&&bb<=9){
		bb=bb+0x30;
		
		}
	if(bb>=10&&bb<=15){
		bb=bb-10+'A';
		
		}
	mac32[3]=aa;
	mac32[4]=bb;
	diag_printf("%s",mac32);

	mac2E[0] = '2';
	mac2E[1] = 'E';
	mac2E[2] = '=';
	mac2E[7] = '\0';

	mac30[0] = '3';
	mac30[1] = '0';
	mac30[2] = '=';
	mac30[7] = '\0';

	mac32[0] = '3';
	mac32[1] = '2';
	mac32[2] = '=';
	mac32[7] = '\0';
	diag_printf("Mac2E=%s,Mac30=%s,Mac32=%s\n",mac2E,mac30,mac32);
//add by rong

	extern int CmdIwpriv(int argc, char *argv[]);
	{	
		char *string4[]={
			"ra0",
			"e2p",
			mac4
		};
		char *string6[]={
			"ra0",
			"e2p",
			mac6
		};
		char *string8[]={
			"ra0",
			"e2p",
			mac8
		};

		CmdIwpriv(3,string4);
		cyg_thread_delay(3);
		CmdIwpriv(3,string6);
		cyg_thread_delay(3);
		CmdIwpriv(3,string8);
		cyg_thread_delay(5);
	}
	extern int CmdIwpriv(int argc, char *argv[]);
	{	
		char *string2E[]={
			"ra0",
			"e2p",
			mac2E
		};
		char *string30[]={
			"ra0",
			"e2p",
			mac30
		};
		char *string32[]={
			"ra0",
			"e2p",
			mac32
		};

		CmdIwpriv(3,string2E);
		cyg_thread_delay(3);
		CmdIwpriv(3,string30);
		cyg_thread_delay(3);
		CmdIwpriv(3,string32);
		cyg_thread_delay(5);
	}
	diag_printf("[UPDATE MAC]Sucessful...\n");
	diag_printf("[UPDATE MAC]reboot...\n");
	mon_snd_cmd(MON_CMD_REBOOT);
}
//end add
// 8
int CGI_do_sys_config(http_req *req)
{
   char *CCMD, *file,*ping;
   int len,rc, dst;
   int rtt, i;	
   int loop = 5;
   if ((CCMD = WEB_query(req,"CCMD"))==0)
        return -1;

	switch (CCMD[0])
	{
	case '3':
		file = WEB_query(req, "files");
		if( !file )
			return CFG_ERANGE;
		
		file = WEB_upload_file(req, "files", &len);

		//rc=CFG_put_file(0, file, len) ;
        rc=http_put_file(0, req->content, file, len);
		if (rc)
			return CGI_RC_FILE_INVALID;
		
		mon_snd_cmd(MON_CMD_REBOOT);
		return CGI_RC_FACTORY_DEFAULT;
			
	case '1':
		//diag_printf("doing Restore Factory Default\n");
		CFG_reset_default();
		mon_snd_cmd(MON_CMD_REBOOT);
		return CGI_RC_FACTORY_DEFAULT;
		
	case '0':
		//diag_printf("doing Restart System\n");
		/*add by seen*/
		//delay for getting more time jump to count.html
		cyg_thread_delay(10);
		/*end add*/
		mon_snd_cmd(MON_CMD_REBOOT);
		return CGI_RC_REBOOT;
			
	case '4':
	{
		int  ping_len=0;
		ping = WEB_query(req,"PING");
		diag_printf("ping %s\n",ping);
		memset(PING_Result,0,sizeof(PING_Result));
		if ((ping!=NULL)&&((dst = nstr2ip(ping)) != 0))
		{
			for(i=1; i<=loop; i++)
			{
				if((rtt = net_ping_test(dst, i, 300)) < 0)
					{
					ping_len=strlen(PING_Result);
					sprintf(&PING_Result[ping_len]," %d: timeout<BR>", i);
					}
				else if (strlen(SavePingResult) > 0)
					{
					ping_len=strlen(PING_Result);
					sprintf(&PING_Result[ping_len], "%d: %s<BR>",  i, SavePingResult);
					}
		
				sprintf(SavePingResult,"");
			}

			return CGI_RC_PING_OK;
		} else {
			sprintf(PING_Result,"PING %s Failed<BR>",ping);
			return CGI_RC_PING_TIMEOUT;
		}
	}
		
	case '5':
		netif_clear_cnt(WAN_NAME);
		netif_clear_cnt(LAN_NAME);
		return 0;
		
	default:
		break;
	}
	
	return 0;
}

int CGI_do_sys_chk_pass(http_req *req) {
	char *CPW;
	char cpw[256];
   	if ((CPW = WEB_query(req,"CPW"))==0)
        return 0; // no password update
	// if same , ok
	CFG_get(CFG_SYS_ADMPASS, cpw);
	if (!strcmp(CPW,cpw)) return 0;

    return -1;
}

// 9
// 17
#if		MODULE_DHCPS
int CGI_do_lan_dhcp_clients(http_req *req) 
{ 
	char dhcpc_lname[8], *dhcpc_lvar;
	int i = 1;
	
	do 
	{
		sprintf(dhcpc_lname, "list%d", i);
		dhcpc_lvar = WEB_query(req, dhcpc_lname);
		
		DHCPD_leases_set(dhcpc_lvar);
	}
	while(i++ <256);
	
    return 0;                        
}
#endif

// 27
int CGI_do_rt_add(http_req *req) 
{ 
	int i=0, rc = 0;
	char *cmd,*entstr;
	char rtent[100];
	
	cmd = WEB_getvar(req,"cmd","");    
	entstr= WEB_getvar(req,"str","");    
       
    if (atoi(cmd) == 1) // delete
    {
		while (CFG_get(CFG_RT_ENTRY+i+1, rtent) != -1)
		{
			if(!strcmp(entstr, rtent))
			{
				CFG_del(CFG_RT_ENTRY+i+1);
				rc = RT_del_staticrt(entstr);
			}
			i++;
		}  
	}
	else // add
	{
		while (CFG_get(CFG_RT_ENTRY+i+1, rtent) != -1)
			i++;
		
		rc = RT_add_staticrt(entstr);
		if (rc != -1)
			CFG_set(CFG_RT_ENTRY+i+1, entstr);
	}                                           

	// Force to save configuration   
	if (rc == 0)
		rc = CGI_RC_CFG_OK;
                                                   
    return rc;           
}

int system2(char *str)
{
	struct iwreq iwr;
	struct eth_drv_sc 		*sc;
	cyg_netdevtab_entry_t 	*t;
	int	found = 0;

#ifdef CONFIG_WIRELESS
	memset(&iwr, 0, sizeof(iwr));
	//strncpy(iwr.ifr_name, "ra0", IFNAMSIZ);
	iwr.u.data.pointer = (caddr_t) str;

	for (t = &__NETDEVTAB__[0]; t != &__NETDEVTAB_END__; t++) 
	{
		sc = (struct eth_drv_sc *)t->device_instance;
		
		if (strcmp(sc->dev_name, "ra0") == 0) 
		{
			found = 1;
			break;
	       }
	}

	if (found == 1)	
	{
#ifdef CONFIG_AP_SUPPORT		
		if(rt28xx_ap_ioctl(sc, RTPRIV_IOCTL_SET, (caddr_t)&iwr) < 0)
		{
			diag_printf("RTPRIV_IOCTL_SET has error.\n");
		}
#endif
#ifdef CONFIG_STA_SUPPORT		
		if(rt28xx_sta_ioctl(sc, RTPRIV_IOCTL_SET, (caddr_t)&iwr) < 0)
		{
			diag_printf("RTPRIV_IOCTL_SET has error.\n");
		}
#endif

	}	
	else
	{
		diag_printf("Can't find ra0.\n");
		return -1;
	}

	return 0;
#else
	diag_printf("Wireless IF does not init.\n");
        return -1;
#endif
}

int CGI_do_wireless_simple_config_device(http_req *req) 
{
	int i, ret, id, id2, rc = 0;
	int WscPinCode, WscMode, WscConfMode, WscConfStatus;
	char cmdi[8], cmdi2[8];
	char *cmdv, *val, *cmdv2, *val2;
	char	wlanbuf[128];
	char WscPinCodeTemp[255]; 
	char WscModeTemp[10];
	char WscConfModeTemp[10];
	char WscConfStatusTemp[10];

	WscPinCodeTemp[0]='\0';
	WscModeTemp[0]='\0';
	WscConfModeTemp[0] = '\0';
	WscConfStatusTemp[0] = '\0';
	
	CFG_get_str(CFG_WLN_WscPinCode, WscPinCodeTemp);
	CFG_get_str(CFG_WLN_WscModeOption, WscModeTemp);
	CFG_get_str(CFG_WLN_WscConfMode, WscConfModeTemp);
	CFG_get_str(CFG_WLN_WscConfStatus, WscConfStatusTemp);
	
	WscPinCode = atoi(&WscPinCodeTemp[0]);
	WscMode = atoi(&WscModeTemp[0]);
	WscConfMode = atoi(&WscConfModeTemp[0]);
	WscConfStatus = atoi(&WscConfStatusTemp[0]);

	for (i = 0; i < 10; i++)
	{
		sprintf(cmdi2,"SET%d",i);
		cmdv2 = WEB_query(req,cmdi2);
		if (cmdv2 == 0)
			continue;
		
		val2 = strchr(cmdv2,'=');
		
		if ((unsigned int)val2 <= (unsigned int)cmdv2)
		{
			rc = CGI_RC_CFG_ERR;
			continue;
		}
		
		val2++;
		id2 = atoi(cmdv2);

		if (id2 == 0x4720100) //if update WscPinCode
			WscPinCode = atoi(val2);
		else if(id2 == 0x4700100) // if update WscModeOption
			WscMode = atoi(val2);
	}

	CFG_set(CFG_WLN_WscPinCode, &WscPinCode);
	CFG_set(CFG_WLN_WscModeOption, &WscMode);

	diag_printf("WscPinCode=%d\n", WscPinCode);
	diag_printf("WscMode=%d\n", WscMode);
	diag_printf("WscConfMode=%d\n", WscConfMode);
	diag_printf("WscConfStatus=%d\n", WscConfStatus);

	memset(wlanbuf, 0, 128);
	sprintf(wlanbuf, "WscGetConf=0");
	ret = system2(wlanbuf);

	memset(wlanbuf, 0, 128);
	sprintf(wlanbuf, "WscConfMode=%d", WscConfMode);
	ret = system2(wlanbuf);

	/* snowpin recommands that below is unnecessary. */
	memset(wlanbuf, 0, 128);
	sprintf(wlanbuf, "WscConfStatus=%d", WscConfStatus);
	ret = system2(wlanbuf);
	
	memset(wlanbuf, 0, 128);
	sprintf(wlanbuf, "WscMode=%d", WscMode);
	ret = system2(wlanbuf);

	if(WscMode == 1)
	{
		memset(wlanbuf, 0, 128);
		sprintf(wlanbuf, "WscPinCode=%d", WscPinCode);
		ret = system2(wlanbuf);	
	}

	memset(wlanbuf, 0, 128);
	sprintf(wlanbuf, "WscGetConf=1");
	ret = system2(wlanbuf);
	
	rc = CGI_RC_CFG_OK;

	return rc;
}

int CGI_do_wireless_security(http_req *req) 
{
	int i, id, id2, rc = 0;
	int ssid_index_num = 0;
	char cmdi[8], cmdi2[8];
	char SSIDIndexTemp[255]; 
	char *cmdv, *val, *cmdv2, *val2;

	SSIDIndexTemp[0]='\0';
	
	CFG_get_str(CFG_WLN_SSIDIndex, SSIDIndexTemp);
	
	ssid_index_num = atoi(&SSIDIndexTemp[0]);

	for (i = 0; i < 50; i++)
	{
		sprintf(cmdi2,"SET%d",i);

		cmdv2 = WEB_query(req,cmdi2);

		if (cmdv2 == 0)
			continue;
		
		val2 = strchr(cmdv2,'=');
		
		if ((unsigned int)val2 <= (unsigned int)cmdv2)
		{
			rc = CGI_RC_CFG_ERR;
			continue;
		}
		
		val2++;
		id2 = atoi(cmdv2);

		if (id2 == 0x4E90100) // search for SSIDIndex
		{
			ssid_index_num = atoi(val2);
			break;
		}
	}
	
	for (i = 0; i < 50; i++)
	{
		sprintf(cmdi,"SET%d",i);
		
		cmdv=WEB_query(req,cmdi);
		
		if (cmdv == 0)
			break;
		
		val = strchr(cmdv,'=');
		
		if (( (unsigned int)val <= (unsigned int)cmdv)||val == NULL)
		{
			rc=CGI_RC_CFG_ERR;
			break;
		}
		
		*val = 0;
		val++;
		id = atoi(cmdv);
		
		if (id != 0)
		{
			if((CFG_ID_TYPE(id) == CFG_TYPE_STR) && (id != CFG_POE_USER) && (id != CFG_POE_PASS))
			{
				/* we don't want to see '\n' and '\r'*/
				char *c = 0;
				if((c = strpbrk(val, "\n\r")))
					*c = '\0';
			}

			char * var = CFG_id2str(id);
   			int len = strlen(var);
			int lastByte;

			memmove(&lastByte, var+len-1, 1);

    			if (len == 0)
        			break;
	
			if (!isdigit(var[len-1]) ) 
			{
				/* Only when SSID index == 0, WscNewKey, WscAuthType,WscEncrypType, and WscConfigured can be modified */
				if(!((ssid_index_num != 0) && (id == 0x4920200 || id == 0x4900100 || id == 0x4910100 || id == 0x4710100)))
					rc = CFG_set_str(id,val);
			}
			else 
			{
				/* AccessControlList0, AccessControlList1, AccessControlList2, AccessControlList3, AccessPolicy0, AccessPolicy1,
				    AccessPolicy2, and AccessPolicy3 are the special cases since the index is counted from 0 not from 1 */			  
				if(id == 0x4A60200 || id == 0x4A70200 || id == 0x4A80200 || id == 0x4A90200 ||
					id == 0x46A0100 || id == 0x46B0100 || id == 0x46C0100 || id == 0x46D0100)
				{
					if(atoi(&lastByte) == ssid_index_num)
						rc = CFG_set_str(id,val);
				}
				else if(atoi(&lastByte) == (ssid_index_num + 1))
					rc = CFG_set_str(id,val);
			}
			
			if (rc >= 0) 
				rc = CGI_RC_CFG_OK;		
		}
	}

	return rc; 
}

void CGI_get_cfg(http_req *req, int tag) 
{ 
	char val[255];  

	val[0]='\0';
	CFG_get_str(tag, val);
	
	if (CFG_ID_TYPE(tag) == CFG_TYPE_STR)
	{	
		char seperators[] = "\"";
		char *start = &val[0];
		char * end = NULL;
		char temp[255];
		char temp2[255];
		int lencnt = 0;

		memset(temp, 0x0, 255);
#if 1
		int i = 0;

		while (val[i] != 0)
		{
			if (val[i] == '\"')
			{
				strcpy(temp2, temp);
				sprintf(temp, "%s%s", temp2, "&quot;");
			}
			else if (val[i] == '\\')
			{
				strcpy(temp2, temp);
				sprintf(temp, "%s%s", temp2, "\\\\");
			}			
			else
			{
				strcpy(temp2, temp);
				sprintf(temp, "%s%c", temp2, val[i]);
			}
			i++;
		}

#else
		while ((end = strpbrk(start , seperators)) != NULL)
		{ 
			if ((end != NULL) && (*end == '\"'))
			{
				diag_printf("%s  %d\n", end, end-start);
				if (end != start)
				{
					strncpy(&temp[lencnt], start, end-start);
					lencnt += (end - start);
				}
				strcat(&temp[lencnt], "&quot;");
				lencnt += strlen("&quot;");
			} 
			start = end + 1;
		}
		
		if ((start - &val[0]) < strlen(val))
			strncpy(&temp[lencnt], start, strlen(start)+1);	
#endif
		
		WEB_printf( req, "%s", temp);
	}
	else	
		WEB_printf( req, "%s", val);
}

#if		MODULE_WANIF
int get_wan_state_value(http_req *req, struct ip_set *ip_point, int term)
{
  struct ip_set *wan_ipset = ip_point;
  int type, dns;
  int time_diff; 
  char strbuf[50];
  char *buffer = 0;

  CFG_get(CFG_WAN_IP_MODE, &type);
  switch(term)
	{	
	case 1:
		switch(wan_ipset->up)
		{
		case DISCONNECTED:
			buffer = "0";
			break;
		case CONNECTED:
			buffer = "1";
			break;
		case CONNECTING:
			buffer = "2";
			break;
		}
		break;
		
	case 2:
		buffer = NSTR(wan_ipset->ip);
		break;
		
	case 3:
		buffer = NSTR(wan_ipset->netmask);
		break
		;
	case 4:
		buffer = NSTR(wan_ipset->gw_ip);
		break;
		
	case 5:
		dns = SYS_dns_1;
		buffer = NSTR(dns);
		break;
		
	case 6:
		dns = SYS_dns_2;
		buffer = NSTR(dns);
		break;
		
	case 7:
		buffer = ESTR(SYS_wan_mac);
		break;
		
	case 8:		                		
		buffer = wan_ipset->domain;
		break;
		
	case 9:
		if (wan_ipset->conn_time)
			time_diff = time(0) - wan_ipset->conn_time;
		else
			time_diff = 0;
			
		sprintf(strbuf, "%d", time_diff);
		buffer=strbuf;
		break;
		
	case 10:
		/* only DHCP mode */
		if (type == 2)
			time_diff = DHCPC_remaining_time(wan_ipset->ifname);
		else
			time_diff = 0;
		
		sprintf(strbuf, "%d", time_diff);
		buffer=strbuf;
		break;
	}  

	if (buffer != NULL)
	  WEB_printf( req, "%s", buffer);
  return 0;
}

void CGI_get_wan_state(http_req *req, int term)
{
  int ipmode;
  CFG_get(CFG_WAN_IP_MODE, &ipmode);
  
  if (opmode == 3)
  {
  	if (term == 1)
  		WEB_printf( req, "0");
  	else
  		WEB_printf( req, "");
  	return;
  }

  #ifdef CONFIG_PPTP_PPPOE
  extern struct ip_set ppp_ip_set[CONFIG_PPP_NUM_SESSIONS];
  int pptp_wanif;
  if(ipmode == PPTPMODE){
    CFG_get(CFG_PTP_WANIF, &pptp_wanif);
    if(pptp_wanif == 2)
	  ipmode = 9;//pppoe mode for pptp vpn
  }
  #endif

  #ifdef CONFIG_L2TP_OVER_PPPOE
  extern struct ip_set l2tp_wan_ip_set[CONFIG_PPP_NUM_SESSIONS];
  int l2tp_wanif;
  if(ipmode == L2TPMODE){
    CFG_get(CFG_L2T_WANIF, &l2tp_wanif);
    if(l2tp_wanif == 2)
	  ipmode = 10;//pppoe mode for l2tp
  }
  #endif

  switch(ipmode){
  	#ifdef CONFIG_PPTP_PPPOE
  	case 9:
	  get_wan_state_value(req, &ppp_ip_set[0], term);
	  break;
    #endif

    #ifdef CONFIG_L2TP_OVER_PPPOE
	case 10:
	  get_wan_state_value(req, &l2tp_wan_ip_set[0], term);
	  break;
    #endif

	default:
      get_wan_state_value(req, &primary_wan_ip_set[0], term);
	  break;
  }
}
#endif	//MODULE_WANIF

void CGI_get_time(http_req *req)
{
	WEB_printf( req, "%d", GMTtime(0));
}

void CGI_get_uptime(http_req *req)
{
	WEB_printf( req, "%d", time(0));
}

void CGI_get_ntpinfo(http_req *req)
{
	int te,now;
	struct tm TM;
	
	te = get_ntp_type();
	now = ntp_getlocaltime(0);
	gmtime_r(&now,&TM);
	WEB_printf( req, "\"%d\",\"0\",\"%d/%d/%d\",\"%d:%d:%d\",\"\",\"\",\"\",\"\"",te,
				TM.tm_mon+1,TM.tm_mday,TM.tm_year+1900,TM.tm_hour,TM.tm_min,TM.tm_sec);
}


static void _mask(struct sockaddr *sa, char *buf, int _len)
{
    unsigned char *cp = ((char *)sa) + 4;
    int len = sa->sa_len - 4;
    int tot = 0;

    while (len-- > 0) {
        if (tot) *buf++ = '.';
        buf += diag_sprintf(buf, "%d", *cp++);
        tot++;
    }

    while (tot < 4) {
        if (tot) *buf++ = '.';
        buf += diag_sprintf(buf, "%d", 0);
        tot++;
    }
}

// routing table entry, format: d.d.d.d,n.n.n.n,g.g.g.g,metric,if
// routing table entry number
static int rte_num;
static int CGI_routing_entry(struct radix_node *rn, void *vw)
{
    struct rtentry *rt = (struct rtentry *)rn;
    struct sockaddr *dst, *gate, *netmask, *genmask;
    char addr[32]={0}, addr1[32]={0}, addr2[32]={0};
    http_req *req = (http_req *)vw;

    dst = rt_key(rt);
    gate = rt->rt_gateway;
    netmask = rt_mask(rt);
    genmask = rt->rt_genmask;
    if ((rt->rt_flags & (RTF_UP | RTF_LLINFO)) == RTF_UP) 
	{
        _inet_ntop(dst, addr, sizeof(addr));

        if (netmask != NULL) {
            _mask(netmask, addr2, sizeof(addr2));
        } else {
        	if(rt->rt_flags & RTF_HOST) 
        		sprintf(addr2, "255.255.255.255");
        	else
            	sprintf(addr2, " ");
        }
       
        if (gate != NULL && gate->sa_family == AF_INET) {
            _inet_ntop(gate, addr1, sizeof(addr1));
        } else if(gate != NULL && gate->sa_family == AF_LINK) {
        	_inet_ntop((struct sockaddr *)rt_key(rt), addr1, sizeof(addr1));
        } else {
            sprintf(addr1,"unknown");
        }
		if (rte_num++!=0)
			WEB_printf(req,",");
        WEB_printf(req, "\n'%s,%s,%s,%d,", addr,addr2,addr1,rt->rt_rmx.rmx_hopcount);
        if_indextoname(rt->rt_ifp->if_index, addr);
        WEB_printf(req, "%s'", addr);
    }
    return 0;
}

void CGI_show_routing_table(http_req *req)
{
	struct radix_node_head *rnh;
	int i;

	rte_num=0;
	for (i = 1; i <= AF_MAX; i++) {
        if ((rnh = rt_tables[i]) != NULL) {
           rnh->rnh_walktree(rnh, CGI_routing_entry, req);
        }
    }
}

#if		MODULE_DHCPS
static void dhcpd_entry(char *buf, int id, void *arg1)
{
	http_req *req = (http_req *)arg1;
	
	//if (id>1)
		//WEB_printf(req, ",");
		
	WEB_printf(req, "%s", buf);
}

inline void CGI_show_dhcpd_clist(http_req *req)
{
	DHCPD_dumplease(dhcpd_entry, 0x3, req);
}

inline void CGI_show_dhcpd_dyn_clist(http_req *req)
{
	DHCPD_dumplease(dhcpd_entry, 0x1, req);
}

void CGI_show_dhcpd_leases_num(http_req *req)
{
	int num=0;
	num = DHCPD_dumplease(NULL, 0x3);
	WEB_printf(req, "%d", num);
}
#endif	//MODULE_DHCPS

#if		MODULE_UPNP
void CGI_show_upnp_pmap(http_req *req)
{
	int i=0;
	int maxNum=portmap_num() ;
	char entry[100];
	
	for( i=0; i<maxNum ; i++) {	
	   	getUpnpPmapEntry(i,entry) ;	
		if (i)
			WEB_printf(req, ",");
	   WEB_printf(req, "\n'%s'", entry);
	}
}
#endif

char * CGI_get_client_mac(http_req *req)
{
	static char macstr[20];
	struct sockaddr_in addr;
	socklen_t len;
	len = sizeof(addr);
	char mac[6];
	
	if(getpeername(req->conn_fd, (struct sockaddr*)&addr,  &len) < 0)
		return 0;
	
	netarp_get_one(addr.sin_addr.s_addr, mac);
	sprintf( macstr, "%s", ether_ntoa(mac));
	return macstr;
}

int CGI_upgrade(http_req *req)
{  
	/*  
	char *file;
	int len,rc;
	
	file = WEB_upload_file(req, "files", &len);
	
   	//rc = CFG_put_file(1, file, len) ;
    rc = http_put_file(1, req->content, file, len);
	
	upgrade_mem = req->content;
	req->content = 0;
	CGI_upgrade_free();
	if (rc)
		return CGI_RC_FILE_INVALID;
	
#ifdef	CONFIG_ZWEB
	zweb_location = 0;
#endif*/
	return CGI_RC_UPGRADE;
}

int CGI_upgrade_upload(http_req *req)
{
	int len;
	
	upgrade_file = WEB_upload_file(req, "files", &len);
	if (!upgrade_file) 
		return -1;
	
	if (upgrade_mem) 
		return -1; // if previous request are not finished, skip
	
	upgrade_time_stamp=time(0);
	upgrade_file_len = len;
	upgrade_mem = req->content;
	req->content = 0;
	
	timeout(&CGI_upgrade_free, upgrade_time_stamp, 300);
	return 0;
}

int CGI_upgrade_save(http_req *req)
{ 
	int rc;
	
	if (!upgrade_mem) 
		return CGI_RC_FILE_INVALID; // avoid incorrect cgi call
	
	untimeout(&CGI_upgrade_free,upgrade_time_stamp);
	//rc = CFG_put_file(1, upgrade_file, upgrade_file_len);
    rc = http_put_file(1, upgrade_mem, upgrade_file, upgrade_file_len);
	
	CGI_upgrade_free();
	if (rc)
		return CGI_RC_FILE_INVALID;
	
#ifdef	CONFIG_ZWEB
	zweb_location = 0;
#endif
	return CGI_RC_UPGRADE;
}

void CGI_upgrade_free(void)
{
	if (upgrade_mem)
	{
		diag_printf("CGI_upgrade_free() be called!!!\n");
		
        CGI_free_content(upgrade_mem);
        upgrade_mem = 0;
	}
}

#ifdef CONFIG_NTP
int CGI_do_ntp_config(http_req *req)
{
	char *cmd;
	int  c_time;
	
	if ((cmd=WEB_query(req,"TIMES"))==0)
		return 0;
	
	c_time = atol(cmd);
	if(c_time)
		non_ntp_update(c_time);
	
	return CGI_RC_CFG_OK;
}
#endif



char *cgiFunc(webpage_entry* fileptr, http_req *req)
{
	char * cmd;

	/* the legacy CMD=... (CGI_do_cmd: any setting with any value, Wi-Fi and LAN restarted
	 * in this thread) is refused: the page uses the *_apply.html endpoints, which check
	 * every value */
	cmd=WEB_query(req,"CMD");
	if (cmd) {
		static time_t last_cmd;
		time_t now = time(0);
		if (!last_cmd || now - last_cmd >= 10 || now < last_cmd) {
			last_cmd = now ? now : 1;
			diag_printf("[HTTPD]: legacy CMD request ignored\n");
		}
	}

	return 0;
}

int	cgiFileMiss(http_req *req)
{
	/* the legacy CMD_PAGE (CGI_do_cmd: any setting, no checks) is not served any more */
	(void)req;
	return -1;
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

typedef struct nat_brif_s {
	uint32_t sip;
	uint16_t tcpnum;
	uint16_t udpnum;
} nat_brif_t;

#define MAX_NATBRIF_NUM		512
int CGI_get_nat_session_brief(http_req *req)
{
	nat_sessinfo_t *pnatinfo;
	int buflen, sess_num;
	extern int nat_table_max;
	int sidx, bridx, brifnum;
	nat_brif_t *pbrif;

	buflen = sizeof(nat_sessinfo_t)*nat_table_max +
		 MAX_NATBRIF_NUM*sizeof(nat_brif_t);
	if ((pnatinfo=malloc(buflen)) == NULL) {
		return -1;
	}
	memset(pnatinfo,0,buflen);
	/*  Get NAT session info  */
	if ((sess_num = ipnat_session_list(pnatinfo, buflen)) <= 0)
		goto brif_exit;
	sess_num /= sizeof(nat_sessinfo_t);
	pbrif = (nat_brif_t *) &pnatinfo[nat_table_max];

	/*  Prepare NAT session brief */
	for (sidx=0, brifnum=0; sidx<sess_num; sidx++) {
		for (bridx=0; bridx<brifnum; bridx++) {
			if (pnatinfo[sidx].sip == pbrif[bridx].sip) {
				if (pnatinfo[sidx].prot == 6) {
					/*  TCP  */
					pbrif[bridx].tcpnum ++;
				} else if (pnatinfo[sidx].prot == 17) {
					/*  UDP  */
					pbrif[bridx].udpnum ++;
				}
				break;
			}
		}
		if (bridx == brifnum) {
			pbrif[bridx].sip = pnatinfo[sidx].sip;
			pbrif[bridx].tcpnum = pbrif[bridx].udpnum = 0;
			brifnum ++;
			if (pnatinfo[sidx].prot == 6)
				pbrif[bridx].tcpnum = 1;
			else if (pnatinfo[sidx].prot == 17)
				pbrif[bridx].udpnum = 1;
		}
	}

	/*  Output brief  */
	for (bridx=0; bridx<brifnum; bridx++) {
		if (bridx>0)
			WEB_printf(req, ",");
		WEB_printf(req, "\n'%s;%d;%d'", NSTR(pbrif[bridx].sip), 
				pbrif[bridx].tcpnum, pbrif[bridx].udpnum);
	}

brif_exit:
	free(pnatinfo);
	return 0;
}

CGI_get_nat_session_list(http_req *req)
{
	nat_sessinfo_t *pnatinfo;
	int buflen, sess_num;
	extern int nat_table_max;
	uint32_t client_ip;
	char *pval, *protnamelist[]={"TCP","UDP"}, *protname=NULL;
	int i, cnt;
	struct in_addr claddr;

	if ((pval = WEB_query(req, "client")) == NULL)
		return -1;
	if (inet_aton(pval, &claddr) == 0)
		return -1;
	client_ip = ntohl(claddr.s_addr);

	buflen = sizeof(nat_sessinfo_t)*nat_table_max;
	if ((pnatinfo=malloc(buflen)) == NULL) {
		return -1;
	}
	/*  Get NAT session info  */
	if ((sess_num = ipnat_session_list(pnatinfo, buflen)) <= 0)
		goto sess_exit;
	sess_num /= sizeof(nat_sessinfo_t);

	for (i=0, cnt=0; i<sess_num; i++) {
		if (pnatinfo[i].sip == client_ip) {
			if (pnatinfo[i].prot==6)
				protname = protnamelist[0];
			else if (pnatinfo[i].prot==17)
				protname = protnamelist[1];
			else
				continue;
			if (cnt >0)
				WEB_printf(req, ",");
			WEB_printf(req, "\n'%s;%s;%d;%s;%d;%d'",
					protname, pval, pnatinfo[i].sport, 
					NSTR(pnatinfo[i].dip),
					pnatinfo[i].dport, pnatinfo[i].age);
			cnt++;
		}
	}
	
sess_exit:
	free(pnatinfo);
	return 0;
}

extern int Oray_DDNS_Webshow(int x, unsigned char *buf, int *status);
void CGI_get_ddns_oray_list(http_req *req, char *name)
{
	int x = 0;
	int status = 0;
	unsigned char buf[50], buf_temp[2];
	char val[200];

	//char *name = "Oray_DDNS_LIST";

	do
	{
		Oray_DDNS_Webshow(x, buf, &status);
		if (status > 0)
		{
			memset(val,0,sizeof(val));
			sprintf(buf_temp, "%d", status);
			strcat(val, buf_temp);
			strcat(val, ",");
			strcat(val, buf);
			WEB_printf(req, "<input name='%s%d' value='%s' type='hidden'>", name, x, val);
		}
		x++;
	}while(status > 0);
}

#ifdef CONFIG_DUALWAN
void CGI_get_dwan(http_req *req)
{
	char *buf;
	
	buf=inet_ntoa(*(struct in_addr *)&primary_wan_ip_set[1].ip);
	WEB_printf( req, "%s", buf);
}
#endif

int OidQueryInformation(unsigned short OidQueryCode, char *DeviceName, void *ptr, unsigned long PtrLength)
{
    struct iwreq wrq;

    //strcpy(wrq.ifr_ifrn.ifrn_name, DeviceName);
    wrq.u.data.length = PtrLength;
    wrq.u.data.pointer = (caddr_t) ptr;
    wrq.u.data.flags = OidQueryCode;

	struct eth_drv_sc 		*sc;
	cyg_netdevtab_entry_t 	*t;
	int	found = 0;

#ifdef CONFIG_WIRELESS
	for (t = &__NETDEVTAB__[0]; t != &__NETDEVTAB_END__; t++) 
	{
		sc = (struct eth_drv_sc *)t->device_instance;
		
		if (strcmp(sc->dev_name, "ra0") == 0) 
		{
			found = 1;
			break;
	       }
	}

	if (found == 1)	
#ifdef CONFIG_AP_SUPPORT		
		return(rt28xx_ap_ioctl(sc, RT_PRIV_IOCTL, (caddr_t)&wrq));
#endif
#ifdef CONFIG_STA_SUPPORT		
		return(rt28xx_sta_ioctl(sc, RT_PRIV_IOCTL, (caddr_t)&wrq));
#endif
	else
		return -1;
#else
	diag_printf("Wireless IF does not init.\n");
	return -1;
#endif   
}

int  parse_config_file(void)
{
	char	tmp_buffer[260];
	char val[255];     
	val[0] = '\0';
	char	*tok = NULL;
	int		i, new_driver, s, idx, wake_up_dot1x = 0;
	int		bssid_num;
	int		start_uam = 0;
	unsigned char version_number[8] = {0};
	int		wake_up_wapid = 0;

	new_driver = 0;

	if ( OidQueryInformation(RT_OID_QUERY_DRIVER_VERSION, "ra0", &version_number, sizeof(unsigned char)*8) < 0 )
	{
		if ( OidQueryInformation(RT_OID_VERSION_INFO,"ra0", &version_number, sizeof(unsigned char)*8) < 0 )
		{
			new_driver = 0;
		}
	}

	version_number[7] = '\0';

	if (version_number[0] >= '1')
	{
		if (version_number[2] == '5')
		{
			new_driver = 1;
			CFG_set(CFG_WLN_NewVersion, "1");
		}
		else if (version_number[2] >= '6')
		{
			new_driver = 2;
			CFG_set(CFG_WLN_NewVersion, "2");
		}
		else
		{
			new_driver = 0;
			CFG_set(CFG_WLN_NewVersion, "0");
		}
	}
	else
	{
		new_driver = 0;
		CFG_set(CFG_WLN_NewVersion, "0");
	}

	new_driver = 2;
	CFG_set(CFG_WLN_NewVersion, "2");

	g_new_version = new_driver;

	CFG_get_str(CFG_WLN_BssidNum, val);
	
	if (strcmp(val, "") == 0)
	{
		idx = 1;
		bssid_num = 1;
	}
	else
	{
		idx = atoi(val);
		bssid_num = atoi(val);
		if (idx >4)idx =4; //eCos just support 4 mbss
		if(bssid_num >4)bssid_num =4;
	}

	/* SSID */
	if (new_driver == 0)
	{
   		bzero(tmp_buffer, sizeof(tmp_buffer));
		memset(val, 0 ,sizeof(val));
		CFG_get_str(CFG_WLN_SSID, val);

		if (strcmp(val, "") == 0)
			strcpy(tmp_buffer, "Ralink11nInitAP");
		else
			strncpy(tmp_buffer, val, strlen(val));
   		if (strlen(tmp_buffer) < sizeof(tmp_buffer))
			tmp_buffer[strlen(tmp_buffer) -1] = '\0';
		else
			tmp_buffer[sizeof(tmp_buffer) -1]='\0';
		for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
		{
			mBSSID[i].enable = 1;
			sprintf(mBSSID[i].SSID, "%s", tok);
		}
	}
	else
	{
		for (i = 0; i < bssid_num; i++)
		{
			switch(i)
			{
				memset(val, 0 ,255);
				
				case 0:
					CFG_get_str(CFG_WLN_SSID1, val);
					break;
				case 1:
					CFG_get_str(CFG_WLN_SSID2, val);
					break;
				case 2:
					CFG_get_str(CFG_WLN_SSID3, val);
					break;
				case 3:
					CFG_get_str(CFG_WLN_SSID4, val);
					break;
				default:
					break;
			}
			mBSSID[i].enable = 1;
			if (strcmp(val, "") == 0)
				sprintf(mBSSID[i].SSID, "%s%d", "Ralink-eCosAP", i+1);
			else
				sprintf(mBSSID[i].SSID, "%s", val);
		}
	}

	/* HideSSID */
	bzero(tmp_buffer, sizeof(tmp_buffer));
	memset(val, 0 ,sizeof(val));
	CFG_get_str(CFG_WLN_HideSSID, val);

	if (strcmp(val, "") == 0)
		strcpy(tmp_buffer, "0");
	else
	{
		strncpy(tmp_buffer, val, strlen(val));
		if(strlen(val) > sizeof(tmp_buffer))
			tmp_buffer[sizeof(tmp_buffer) -1] = '\0';
		else
			tmp_buffer[strlen(val)] = '\0';
	}	
	
	if (strlen(tmp_buffer) < sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer)] = '\0';
	else
		tmp_buffer[sizeof(tmp_buffer)-1]='\0';
	
	for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
	{
		if (i < bssid_num)
		mBSSID[i].HideSSID = atoi(tok);
	}

	/* TxRate */
	bzero(tmp_buffer, sizeof(tmp_buffer));
	memset(val, 0 ,sizeof(val));
	CFG_get_str(CFG_WLN_TxRate, val);

	if (strcmp(val, "") == 0)
		strcpy(tmp_buffer, "0");
	else
		strncpy(tmp_buffer, val, strlen(val));
	
	if (strlen(tmp_buffer) < sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) -1] = '\0';
	else
		tmp_buffer[sizeof(tmp_buffer) -1]='\0';
	

	for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
	{
		if (i < bssid_num)
		mBSSID[i].TxRate = atoi(tok);
	}

	/* SecurityMode */
	bzero(tmp_buffer, sizeof(tmp_buffer));
	memset(val, 0 ,sizeof(val));
	CFG_get_str(CFG_WLN_SecurityMode, val);

	if (strcmp(val, "") == 0)
		strcpy(tmp_buffer, "0");
	else
		strncpy(tmp_buffer, val, strlen(val));
	
	if (strlen(tmp_buffer) < sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) -1] = '\0';
	else
		tmp_buffer[sizeof(tmp_buffer) -1]='\0';
	

	for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
	{
		if (i < bssid_num)
		{
			mBSSID[i].SecurityMode = atoi(tok);
			if (mBSSID[i].SecurityMode == 4)
				start_uam = 1;
		}
	}

	/* AuthMode */
	bzero(tmp_buffer, sizeof(tmp_buffer));
	memset(val, 0 ,sizeof(val));
	CFG_get_str(CFG_WLN_AuthMode, val);

	if (strcmp(val, "") == 0)
		strcpy(tmp_buffer, "OPEN");
	else
		strncpy(tmp_buffer, val, strlen(val));
	
	if (strlen(tmp_buffer) < sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) -1] = '\0';
	else
		tmp_buffer[sizeof(tmp_buffer) -1]='\0';
	

	for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
	{
		if (i < bssid_num)
		{
			sprintf(mBSSID[i].AuthMode, "%s", tok);
			if ((strcmp(tok, "WPA") == 0) || (strcmp(tok, "WPA2") == 0) || (strcmp(tok, "WPA1WPA2") == 0))
				wake_up_dot1x = 1;
				else if ((strcmp(tok, "WAIPSK") == 0) || (strcmp(tok, "WAICERT") == 0))
					wake_up_wapid = 1;
		}
	}

	/* EncrypType */
	bzero(tmp_buffer, sizeof(tmp_buffer));
	memset(val, 0 ,sizeof(val));
	CFG_get_str(CFG_WLN_EncrypType, val);

	if (strcmp(val, "") == 0)
		strcpy(tmp_buffer, "NONE");
	else
		strncpy(tmp_buffer, val, strlen(val));
	
	if (strlen(tmp_buffer) < sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) -1] = '\0';
	else
		tmp_buffer[sizeof(tmp_buffer) -1]='\0';
	

	for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
	{
		if (i < bssid_num)
			sprintf(mBSSID[i].EncrypType, "%s", tok);
	}

	/* WPAPSK */
	if (new_driver == 0)
	{
		bzero(tmp_buffer, sizeof(tmp_buffer));
		memset(val, 0 ,sizeof(val));
		CFG_get_str(CFG_WLN_WPAPSK, val);

		if (strcmp(val, "") == 0)
		{
			sprintf(mBSSID[0].WPAPSK, "%s", "");
		}
		else
		{
			strncpy(tmp_buffer, val, strlen(val));
			
			
			if (strlen(tmp_buffer) < sizeof(tmp_buffer))
				tmp_buffer[strlen(tmp_buffer) -1] = '\0';
			else
				tmp_buffer[sizeof(tmp_buffer) -1]='\0';
			
			for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
				sprintf(mBSSID[i].WPAPSK, "%s", tok);
		}
	}
	else
	{
		for (i = 0; i < idx; i++)
		{
			if (i < bssid_num)
			{
				switch(i)
				{
					memset(val, 0 ,sizeof(val));
					
					case 0:
						CFG_get_str(CFG_WLN_WPAPSK1, val);
						break;
					case 1:
						CFG_get_str(CFG_WLN_WPAPSK2, val);
						break;
					case 2:
						CFG_get_str(CFG_WLN_WPAPSK3, val);
						break;
					case 3:
						CFG_get_str(CFG_WLN_WPAPSK4, val);
						break;
					default:
						break;
				}
				if (strcmp(val, "") == 0)
					strcpy(mBSSID[i].WPAPSK, "");
				else
					sprintf(mBSSID[i].WPAPSK, "%s", val);
			}
		}
	}

	/* DefaultKeyID */
	bzero(tmp_buffer, sizeof(tmp_buffer));
	memset(val, 0 ,sizeof(val));
	CFG_get_str(CFG_WLN_DefaultKeyID, val);

	if (strcmp(val, "") == 0)
		strcpy(tmp_buffer, "1");
	else
		strncpy(tmp_buffer, val, strlen(val));
	
	if (strlen(tmp_buffer) < sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) -1] = '\0';
	else
		tmp_buffer[sizeof(tmp_buffer) -1]='\0';
	

	for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
	{
		if (i < bssid_num)
			mBSSID[i].DefaultKeyID = atoi(tok);
	}

	/* Key1Type */
	bzero(tmp_buffer, sizeof(tmp_buffer));
	memset(val, 0 ,sizeof(val));
	CFG_get_str(CFG_WLN_Key1Type, val);

	if (strcmp(val, "") == 0)
		strcpy(tmp_buffer, "0");
	else
		strncpy(tmp_buffer, val, strlen(val));
	
	if (strlen(tmp_buffer) < sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) -1] = '\0';
	else
		tmp_buffer[sizeof(tmp_buffer) -1]='\0';
	

	for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
	{
		if (i < bssid_num)
			mBSSID[i].Key1Type = atoi(tok);
	}

	/* Key1Str */
	if (new_driver == 0)
	{
		bzero(tmp_buffer, sizeof(tmp_buffer));
		memset(val, 0 ,sizeof(val));
		CFG_get_str(CFG_WLN_Key1Str, val);

		if (strcmp(val, "") == 0)
		{
			sprintf(mBSSID[0].Key1Str, "%s", "");
		}
		else
		{
			strncpy(tmp_buffer, val, strlen(val));
			
			
			if (strlen(tmp_buffer) < sizeof(tmp_buffer))
				tmp_buffer[strlen(tmp_buffer) -1] = '\0';
			else
				tmp_buffer[sizeof(tmp_buffer) -1]='\0';
			
			for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
				sprintf(mBSSID[i].Key1Str, "%s", tok);
		}
	}
	else
	{
		for (i = 0; i < idx; i++)
		{
			if (i < bssid_num)
			{
				switch(i)
				{
					memset(val, 0 ,255);
					
					case 0:
						CFG_get_str(CFG_WLN_Key1Str1, val);
						break;
					case 1:
						CFG_get_str(CFG_WLN_Key1Str2, val);
						break;
					case 2:
						CFG_get_str(CFG_WLN_Key1Str3, val);
						break;
					case 3:
						CFG_get_str(CFG_WLN_Key1Str4, val);
						break;
					default:
						break;
				}
				if (strcmp(val, "") == 0)
					strcpy(mBSSID[i].Key1Str, "");
				else
					sprintf(mBSSID[i].Key1Str, "%s", val);
			}
		}
	}

	/* Key2Type */
	bzero(tmp_buffer, sizeof(tmp_buffer));
	memset(val, 0 ,sizeof(val));
	CFG_get_str(CFG_WLN_Key2Type, val);

	if (strcmp(val, "") == 0)
		strcpy(tmp_buffer, "0");
	else
		strncpy(tmp_buffer, val, strlen(val));
	
	if (strlen(tmp_buffer) < sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) -1] = '\0';
	else
		tmp_buffer[sizeof(tmp_buffer) -1]='\0';
	

	for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
	{
		if (i < bssid_num)
			mBSSID[i].Key2Type = atoi(tok);
	}

	/* Key2Str */
	if (new_driver == 0)
	{
		bzero(tmp_buffer, sizeof(tmp_buffer));
		memset(val, 0 ,sizeof(val));
		CFG_get_str(CFG_WLN_Key2Str, val);

		if (strcmp(val, "") == 0)
		{
			sprintf(mBSSID[0].Key2Str, "%s", "");
		}
		else
		{
			strncpy(tmp_buffer, val, strlen(val));
			
			
			if (strlen(tmp_buffer) < sizeof(tmp_buffer))
				tmp_buffer[strlen(tmp_buffer) -1] = '\0';
			else
				tmp_buffer[sizeof(tmp_buffer) -1]='\0';
			
			for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
				sprintf(mBSSID[i].Key2Str, "%s", tok);
		}
	}
	else
	{
		for (i = 0; i < idx; i++)
		{
			if (i < bssid_num)
			{
				switch(i)
				{
					memset(val, 0 ,255);
					
					case 0:
						CFG_get_str(CFG_WLN_Key2Str1, val);
						break;
					case 1:
						CFG_get_str(CFG_WLN_Key2Str2, val);
						break;
					case 2:
						CFG_get_str(CFG_WLN_Key2Str3, val);
						break;
					case 3:
						CFG_get_str(CFG_WLN_Key2Str4, val);
						break;
					default:
						break;
				}

				if (strcmp(val, "") == 0)
					sprintf(mBSSID[i].Key2Str, "%s", "");
				else
					sprintf(mBSSID[i].Key2Str, "%s", val);
			}
		}
	}

	/* Key3Type */
	bzero(tmp_buffer, sizeof(tmp_buffer));
	memset(val, 0 ,sizeof(val));
	CFG_get_str(CFG_WLN_Key3Type, val);

	if (strcmp(val, "") == 0)
		strcpy(tmp_buffer, "0");
	else
		strncpy(tmp_buffer, val, strlen(val));
	
	if (strlen(tmp_buffer) < sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) -1] = '\0';
	else
		tmp_buffer[sizeof(tmp_buffer) -1]='\0';
	

	for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
	{
		if (i < bssid_num)
			mBSSID[i].Key3Type = atoi(tok);
	}

	/* Key3Str */
	if (new_driver == 0)
	{
		bzero(tmp_buffer, sizeof(char)*260);
		memset(val, 0 ,sizeof(val));
		CFG_get_str(CFG_WLN_Key3Str, val);

		if (strcmp(val, "") == 0)
		{
			sprintf(mBSSID[0].Key3Str, "%s", "");
		}
		else
		{
			strncpy(tmp_buffer, val, strlen(val));
			
			
			if (strlen(tmp_buffer) < sizeof(tmp_buffer))
				tmp_buffer[strlen(tmp_buffer) -1] = '\0';
			else
				tmp_buffer[sizeof(tmp_buffer) -1]='\0';
			
			for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
				sprintf(mBSSID[i].Key3Str, "%s", tok);
		}
	}
	else
	{
		for (i = 0; i < idx; i++)
		{
			if (i < bssid_num)
			{
				switch(i)
				{
					memset(val, 0 ,255);
					
					case 0:
						CFG_get_str(CFG_WLN_Key3Str1, val);
						break;
					case 1:
						CFG_get_str(CFG_WLN_Key3Str2, val);
						break;
					case 2:
						CFG_get_str(CFG_WLN_Key3Str3, val);
						break;
					case 3:
						CFG_get_str(CFG_WLN_Key3Str4, val);
						break;
					default:
						break;
				}

				if (strcmp(val, "") == 0)
					sprintf(mBSSID[i].Key3Str, "%s", "");
				else
					sprintf(mBSSID[i].Key3Str, "%s", val);
			}
		}
	}

	/* Key4Type */
	bzero(tmp_buffer, sizeof(tmp_buffer));
	memset(val, 0 ,sizeof(val));
	CFG_get_str(CFG_WLN_Key4Type, val);

	if (strcmp(val, "") == 0)
		strcpy(tmp_buffer, "0");
	else
		strncpy(tmp_buffer, val, strlen(val));
	
	if (strlen(tmp_buffer) < sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) -1] = '\0';
	else
		tmp_buffer[sizeof(tmp_buffer) -1]='\0';
	

	for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
	{
		if (i < bssid_num)
			mBSSID[i].Key4Type = atoi(tok);
	}

	/* Key4Str */
	if (new_driver == 0)
	{
		bzero(tmp_buffer, sizeof(char)*260);
		memset(val, 0 ,sizeof(val));
		CFG_get_str(CFG_WLN_Key4Str, val);

		if (strcmp(val, "") == 0)
		{
			sprintf(mBSSID[0].Key4Str, "%s", "");
		}
		else
		{
			strncpy(tmp_buffer, val, strlen(val));
			
			
			if (strlen(tmp_buffer) < sizeof(tmp_buffer))
				tmp_buffer[strlen(tmp_buffer) -1] = '\0';
			else
				tmp_buffer[sizeof(tmp_buffer) -1]='\0';
			
			for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
				sprintf(mBSSID[i].Key4Str, "%s", tok);
		}
	}
	else
	{
		for (i = 0; i < idx; i++)
		{
			if (i < bssid_num)
			{
				switch(i)
				{
					memset(val, 0 ,255);
					
					case 0:
						CFG_get_str(CFG_WLN_Key4Str1, val);
						break;
					case 1:
						CFG_get_str(CFG_WLN_Key4Str2, val);
						break;
					case 2:
						CFG_get_str(CFG_WLN_Key4Str3, val);
						break;
					case 3:
						CFG_get_str(CFG_WLN_Key4Str4, val);
						break;
					default:
						break;
				}

				if (strcmp(val, "") == 0)
					sprintf(mBSSID[i].Key4Str, "%s", "");
				else
					sprintf(mBSSID[i].Key4Str, "%s", val);
			}
		}
	}

	/* WapiPskType */
	bzero(tmp_buffer, sizeof(tmp_buffer));
	memset(val, 0 ,sizeof(val));
	CFG_get_str(CFG_WLN_WapiPskType, val);

	if (strcmp(val, "") == 0)
		strcpy(tmp_buffer, "0");
	else
		strncpy(tmp_buffer, val, strlen(val));
	
	if (strlen(tmp_buffer) < sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) -1] = '\0';
	else
		tmp_buffer[sizeof(tmp_buffer) -1]='\0';
	

	for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
	{
		if (i < bssid_num)
			mBSSID[i].WapiKeyType = atoi(tok);
	}

	/* Wapi Psk key */
	for (i = 0; i < idx; i++)
	{
		if (i < bssid_num)
		{
			switch(i)
			{
				memset(val, 0 ,255);
				
				case 0:
					CFG_get_str(CFG_WLN_WapiPsk1, val);
					break;
				case 1:
					CFG_get_str(CFG_WLN_WapiPsk2, val);
					break;
				case 2:
					CFG_get_str(CFG_WLN_WapiPsk3, val);
					break;
				case 3:
					CFG_get_str(CFG_WLN_WapiPsk4, val);
					break;
				default:
					break;
			}
			if (strcmp(val, "") == 0)
				strcpy(mBSSID[i].WapiKey, "");
			else
				sprintf(mBSSID[i].WapiKey, "%s", val);
		}
	}

	/* IEEE8021X */
	bzero(tmp_buffer, sizeof(tmp_buffer));
	memset(val, 0 ,sizeof(val));
	CFG_get_str(CFG_WLN_IEEE8021X, val);

	if (strcmp(val, "") == 0)
		strcpy(tmp_buffer, "0");
	else
		strncpy(tmp_buffer, val, strlen(val));
	
	if (strlen(tmp_buffer) < sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) -1] = '\0';
	else
		tmp_buffer[sizeof(tmp_buffer) -1]='\0';
	

	for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
	{
		if (i < bssid_num)
		{
			mBSSID[i].IEEE8021X = atoi(tok);
			if (atoi(tok) == 1)
				wake_up_dot1x = 1;
		}
	}

	/* PreAuth */
	bzero(tmp_buffer, sizeof(tmp_buffer));
	memset(val, 0 ,sizeof(val));
	CFG_get_str(CFG_WLN_PreAuth, val);

	if (strcmp(val, "") == 0)
		strcpy(tmp_buffer, "0");
	else
		strncpy(tmp_buffer, val, strlen(val));
	
	if (strlen(tmp_buffer) < sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) -1] = '\0';
	else
		tmp_buffer[sizeof(tmp_buffer) -1]='\0';
	

	for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
	{
		if (i < bssid_num)
			mBSSID[i].PreAuth = atoi(tok);
	}

	/* PMKCachePeriod */
	bzero(tmp_buffer, sizeof(tmp_buffer));
	memset(val, 0 ,sizeof(val));
	CFG_get_str(CFG_WLN_PMKCachePeriod, val);

	if (strcmp(val, "") == 0)
		strcpy(tmp_buffer, "10");
	else
		strncpy(tmp_buffer, val, strlen(val));
	
	if (strlen(tmp_buffer) < sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) -1] = '\0';
	else
		tmp_buffer[sizeof(tmp_buffer) -1]='\0';
	

	for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
	{
		if (i < bssid_num)
			mBSSID[i].PMKCachePeriod = atoi(tok);
	}

	/* RekeyMethod */
	bzero(tmp_buffer, sizeof(tmp_buffer));
	memset(val, 0 ,sizeof(val));
	CFG_get_str(CFG_WLN_RekeyMethod, val);

	if (strcmp(val, "") == 0)
		strcpy(tmp_buffer, "DISABLE");
	else
		strncpy(tmp_buffer, val, strlen(val));
	
	if (strlen(tmp_buffer) < sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) -1] = '\0';
	else
		tmp_buffer[sizeof(tmp_buffer) -1]='\0';
	

	for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
	{
		if (i < bssid_num)
			sprintf(mBSSID[i].RekeyMethod, "%s", tok);
	}

	/* RekeyInterval */
	bzero(tmp_buffer, sizeof(tmp_buffer));
	memset(val, 0 ,sizeof(val));
	CFG_get_str(CFG_WLN_RekeyInterval, val);

	if (strcmp(val, "") == 0)
		strcpy(tmp_buffer, "3600");
	else
		strncpy(tmp_buffer, val, strlen(val));
	
	if (strlen(tmp_buffer) < sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) -1] = '\0';
	else
		tmp_buffer[sizeof(tmp_buffer) -1]='\0';
	

	for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
	{
		if (i < bssid_num)
			mBSSID[i].RekeyInterval = atoi(tok);
	}

	/* Vlan Name */
	bzero(tmp_buffer, sizeof(tmp_buffer));
	memset(val, 0 ,sizeof(val));
	CFG_get_str(CFG_WLN_VLANName, val);

	if (strcmp(val, "") == 0)
		strcpy(tmp_buffer, "ralink-vlan0");
	else
		strncpy(tmp_buffer, val, strlen(val));
	
	if (strlen(tmp_buffer) < sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) -1] = '\0';
	else
		tmp_buffer[sizeof(tmp_buffer) -1]='\0';
	

	for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
	{
		sprintf(mBSSID[i].VlanName, "%s", tok);
	}

	/* Vlan ID */
	bzero(tmp_buffer, sizeof(tmp_buffer));
	memset(val, 0 ,sizeof(val));
	CFG_get_str(CFG_WLN_VLANID, val);

	if (strcmp(val, "") == 0)
		strcpy(tmp_buffer, "0");
	else
		strncpy(tmp_buffer, val, strlen(val));
	
	if (strlen(tmp_buffer) < sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) -1] = '\0';
	else
		tmp_buffer[sizeof(tmp_buffer) -1]='\0';
	

	for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
	{
		mBSSID[i].VlanId = atoi(tok);
	}

	/* Vlan Priority */
	bzero(tmp_buffer, sizeof(tmp_buffer));
	memset(val, 0 ,sizeof(val));
	CFG_get_str(CFG_WLN_VLANPriority, val);

	if (strcmp(val, "") == 0)
		strcpy(tmp_buffer, "0");
	else
		strncpy(tmp_buffer, val, strlen(val));
	
	if (strlen(tmp_buffer) < sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) -1] = '\0';
	else
		tmp_buffer[sizeof(tmp_buffer) -1]='\0';
	

	for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
	{
		mBSSID[i].VlanPriority = atoi(tok);
	}

	if (new_driver == 2)
	{
		/* Radius Server */
		bzero(tmp_buffer, sizeof(tmp_buffer));
		memset(val, 0 ,sizeof(val));
		CFG_get_str(CFG_WLN_RADIUS_Server, val);

		if (strcmp(val, "") == 0)
		{
			sprintf(mBSSID[0].radius_server, "%s", "");
		}
		else
		{
			strncpy(tmp_buffer, val, strlen(val));
			
			if (strlen(tmp_buffer) < sizeof(tmp_buffer))
				tmp_buffer[strlen(tmp_buffer) -1] = '\0';
			else
				tmp_buffer[sizeof(tmp_buffer) -1]='\0';
			

			for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
			{
				if (i < bssid_num)
					sprintf(mBSSID[i].radius_server, "%s", tok);
			}
		}

		/* Radius Port */
		bzero(tmp_buffer, sizeof(tmp_buffer));
		memset(val, 0 ,sizeof(val));
		CFG_get_str(CFG_WLN_RADIUS_Port, val);

		if (strcmp(val, "") == 0)
		{
			mBSSID[0].radius_port = 1812;
		}
		else
		{
			strncpy(tmp_buffer, val, strlen(val));
			
			if (strlen(tmp_buffer) < sizeof(tmp_buffer))
				tmp_buffer[strlen(tmp_buffer) -1] = '\0';
			else
				tmp_buffer[sizeof(tmp_buffer) -1]='\0';
			

			for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
			{
				if (i < bssid_num)
					mBSSID[i].radius_port = atoi(tok);
			}
		}

		/* Radius Secret */
		for (i = 0; i < idx; i++)
		{
			if (i < bssid_num)
			{
				switch(i)
				{
					memset(val, 0 ,255);
					
					case 0:
						CFG_get_str(CFG_WLN_RADIUS_Key1, val);
						break;
					case 1:
						CFG_get_str(CFG_WLN_RADIUS_Key2, val);
						break;
					case 2:
						CFG_get_str(CFG_WLN_RADIUS_Key3, val);
						break;
					case 3:
						CFG_get_str(CFG_WLN_RADIUS_Key4, val);
						break;
					default:
						break;
				}

				if (strcmp(val, "") == 0)
					sprintf(mBSSID[i].radius_secret, "%s", "");
				else
					sprintf(mBSSID[i].radius_secret, "%s", val);
			}
		}
#if 0 
		bzero(mFT, sizeof(ft_tbl_s)*4);
		/* FtSupport */
		bzero(tmp_buffer, sizeof(char)*260);
		wordlist = nvram_get("FtSupport");
		if ((wordlist == NULL) || (strcmp(wordlist, "") == 0))
			strcpy(tmp_buffer, "0");
		else
			strncpy(tmp_buffer, wordlist, strlen(wordlist));

		for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
		{
			if (i < bssid_num)
			mFT[i].FtSupport = atoi(tok);
		}

		/* FtRic */
		bzero(tmp_buffer, sizeof(char)*260);
		wordlist = nvram_get("FtRic");
		if ((wordlist == NULL) || (strcmp(wordlist, "") == 0))
			strcpy(tmp_buffer, "0");
		else
			strncpy(tmp_buffer, wordlist, strlen(wordlist));

		for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
		{
			if (i < bssid_num)
				mFT[i].FtRic = atoi(tok);
		}

		/* FtOtd */
		bzero(tmp_buffer, sizeof(char)*260);
		wordlist = nvram_get("FtOtd");
		if ((wordlist == NULL) || (strcmp(wordlist, "") == 0))
			strcpy(tmp_buffer, "0");
		else
			strncpy(tmp_buffer, wordlist, strlen(wordlist));
	
		for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
		{
			if (i < bssid_num)
				mFT[i].FtOtd = atoi(tok);
		}

		/* FtMdId */
		for (i = 0; i < idx; i++)
		{
			if (i < bssid_num)
			{
				switch(i)
				{
					case 0:
						wordlist = nvram_get("FtMdId1");
						break;
					case 1:
						wordlist = nvram_get("FtMdId2");
						break;
					case 2:
						wordlist = nvram_get("FtMdId3");
						break;
					case 3:
						wordlist = nvram_get("FtMdId4");
						break;
					default:
						break;
				}
				if ((wordlist == NULL) || (strcmp(wordlist, "") == 0))
					strcpy(mFT[i].FtMdId, "");
				else
					sprintf(mFT[i].FtMdId, "%s", wordlist);
				fprintf(stderr, "FtMdId%d = %s\n", i, wordlist);
			}
		}

		/* FtR0khId */
		for (i = 0; i < idx; i++)
		{
			if (i < bssid_num)
			{
				switch(i)
				{
					case 0:
						wordlist = nvram_get("FtR0khId1");
						break;
					case 1:
						wordlist = nvram_get("FtR0khId2");
						break;
					case 2:
						wordlist = nvram_get("FtR0khId3");
						break;
					case 3:
						wordlist = nvram_get("FtR0khId4");
						break;
					default:
						break;
				}
				if ((wordlist == NULL) || (strcmp(wordlist, "") == 0))
					strcpy(mFT[i].FtR0khId, "");
				else
					sprintf(mFT[i].FtR0khId, "%s", wordlist);
			}
		}
	
		/* FtKeyLifeTime */
		bzero(tmp_buffer, sizeof(char)*260);
		wordlist = nvram_get("FtKeyLifeTime");
		if ((wordlist == NULL) || (strcmp(wordlist, "") == 0))
			strcpy(tmp_buffer, "3600");
		else
			strncpy(tmp_buffer, wordlist, strlen(wordlist));
	
		for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
		{
			if (i < bssid_num)
				mFT[i].FtKeyLifeTime = atoi(tok);
		}
	
		/* FtReassociateDealine */
		bzero(tmp_buffer, sizeof(char)*260);
		wordlist = nvram_get("FtReassociateDealine");
		if ((wordlist == NULL) || (strcmp(wordlist, "") == 0))
			strcpy(tmp_buffer, "100");
		else
			strncpy(tmp_buffer, wordlist, strlen(wordlist));
	
		for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
		{
			if (i < bssid_num)
				mFT[i].FtReassociateDealine = atoi(tok);
		}
#endif
		bzero(mWDS, sizeof(wds_tbl_s)*4);

		/* WDS Peer Link MAC Address */
		bzero(tmp_buffer, sizeof(tmp_buffer));
		memset(val, 0 ,sizeof(val));
		CFG_get_str(CFG_WLN_WdsList, val);

		idx = 0;
		if (!(strcmp(val, "") == 0))
		{
			strncpy(tmp_buffer, val, strlen(val));
			
			if (strlen(tmp_buffer) < sizeof(tmp_buffer))
				tmp_buffer[strlen(tmp_buffer) -1] = '\0';
			else
				tmp_buffer[sizeof(tmp_buffer) -1]='\0';
			

			for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
			{
				sprintf(mWDS[i].PeerMac, "%s", tok);
				mWDS[i].enable = 1;
				idx++;
			}
		}

		/* WDS Peer Link Phy Mode */
		bzero(tmp_buffer, sizeof(tmp_buffer));
		memset(val, 0 ,sizeof(val));
		CFG_get_str(CFG_WLN_WdsPhyMode, val);

		if (!(strcmp(val, "") == 0))
		{
			strncpy(tmp_buffer, val, strlen(val));
			
			if (strlen(tmp_buffer) < sizeof(tmp_buffer))
				tmp_buffer[strlen(tmp_buffer) -1] = '\0';
			else
				tmp_buffer[sizeof(tmp_buffer) -1]='\0';
			

			for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
				sprintf(mWDS[i].PhyMode, "%s", tok);
		}

		/* WDS Peer Link EncrypType */
		bzero(tmp_buffer, sizeof(tmp_buffer));
		memset(val, 0 ,sizeof(val));
		CFG_get_str(CFG_WLN_WdsEncrypType, val);

		if (!(strcmp(val, "") == 0))
		{
			strncpy(tmp_buffer, val, strlen(val));
			
			if (strlen(tmp_buffer) < sizeof(tmp_buffer))
				tmp_buffer[strlen(tmp_buffer) -1] = '\0';
			else
				tmp_buffer[sizeof(tmp_buffer) -1]='\0';
			

			for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
				sprintf(mWDS[i].EncrypType, "%s", tok);
		}

		/* WDS Peer Link Default KeyID */
		bzero(tmp_buffer, sizeof(tmp_buffer));
		memset(val, 0 ,sizeof(val));
		CFG_get_str(CFG_WLN_WdsDefaultKeyID, val);

		if (!(strcmp(val, "") == 0))
		{
			strncpy(tmp_buffer, val, strlen(val));
			
			if (strlen(tmp_buffer) < sizeof(tmp_buffer))
				tmp_buffer[strlen(tmp_buffer) -1] = '\0';
			else
				tmp_buffer[sizeof(tmp_buffer) -1]='\0';
			

			for (i = 0, tok = strtok(tmp_buffer,";"); tok; tok = strtok(NULL,";"), i++)
				mWDS[i].DefaultKeyID = atoi(tok);
		}

		/* WDS Peer Link Encryption Key */
		for (i = 0; i < idx; i++)
		{
			switch(i)
			{
				memset(val, 0 ,255);
				
				case 0:
					CFG_get_str(CFG_WLN_Wds1Key, val);
					break;
				case 1:
					CFG_get_str(CFG_WLN_Wds2Key, val);
					break;
				case 2:
					CFG_get_str(CFG_WLN_Wds3Key, val);
					break;
				case 3:
					CFG_get_str(CFG_WLN_Wds4Key, val);
					break;
				default:
					break;
			}

			if (strcmp(val, "") == 0)
				sprintf(mWDS[i].Key, "%s", "");
			else
				sprintf(mWDS[i].Key, "%s", val);
		}
	}

	if ((wake_up_dot1x == 1) && (start_uam == 0) && (wake_up_wapid == 0))
		return 2;
	else if ((wake_up_dot1x == 0) && (start_uam == 1) && (wake_up_wapid == 0))
		return 3;
	else if ((wake_up_dot1x == 0) && (start_uam == 0) && (wake_up_wapid == 1))
		return 5;
	else if ((wake_up_dot1x == 1) && (start_uam == 1) && (wake_up_wapid == 0))
		return 4;
	else if ((wake_up_wapid == 1) && (wake_up_dot1x == 1) && (start_uam == 0))
		return 6;
	else
		return 1;
}

void CGI_get_wlan_mac_address(http_req *req)
{
	char if_hw[18] = {0};
	struct ifreq ifr;
	char *ptr;
	int skfd;

	memset(if_hw, 0, 18);

	if((skfd = socket(AF_INET, SOCK_DGRAM, 0)) < 0) 
	{
		perror("socket");
		exit(EXIT_FAILURE);
	}

	/* hardware address */
	strncpy(ifr.ifr_name, "ra0", IF_NAMESIZE);
	if(ioctl(skfd, SIOCGIFHWADDR, &ifr) < 0)
	{
		perror("SIOCGIFHWADDR");
		close(skfd);
		return;
	}

	ptr = (char *)&ifr.ifr_addr.sa_data;
	sprintf(if_hw, "%02X:%02X:%02X:%02X:%02X:%02X",
			(ptr[0] & 0377), (ptr[1] & 0377), (ptr[2] & 0377),
			(ptr[3] & 0377), (ptr[4] & 0377), (ptr[5] & 0377));

	(void) close(skfd);

	WEB_printf( req, "%s", if_hw);

	return;
}
void CGI_get_wlan_mac_address1(http_req *req)
{
	char if_hw[18] = {0};
	struct ifreq ifr;
	char *ptr;
	int skfd;

	memset(if_hw, 0, 18);

	if((skfd = socket(AF_INET, SOCK_DGRAM, 0)) < 0) 
	{
		perror("socket");
		exit(EXIT_FAILURE);
	}

	/* hardware address */
	strncpy(ifr.ifr_name, "eth1", IF_NAMESIZE);
	if(ioctl(skfd, SIOCGIFHWADDR, &ifr) < 0) 
	{
		perror("SIOCGIFHWADDR");
		close(skfd);
		return;
	}

	ptr = (char *)&ifr.ifr_addr.sa_data;
	sprintf(if_hw, "%02X:%02X:%02X:%02X:%02X:%02X",
			(ptr[0] & 0377), (ptr[1] & 0377), (ptr[2] & 0377),
			(ptr[3] & 0377), (ptr[4] & 0377), (ptr[5] & 0377));

	(void) close(skfd);
	
	WEB_printf( req, "%s", if_hw);

	return;
}
void CGI_get_wlan_11a_channel_list(http_req *req)
{
	int  idx = 0;	
	char val[255];     
	
	val[0] = '\0';
	
	CFG_get_str(CFG_WLN_CountryCode, val);

	if ((val == "") || (strcmp(val, "") == 0) || (strcmp(val, "US") == 0) || (strcmp(val, "FR") == 0) ||
		(strcmp(val, "IE") == 0) || (strcmp(val, "JP") == 0) || (strcmp(val, "HK") == 0))
	{
		for (idx = 0; idx < 4; idx++)
		{
			if (idx == 0)
				WEB_printf(req, "<option value=%d>%dMHz (Channel %d)</option>\n", 36 + 4*idx, 5180 + 20*idx, 36 + 4*idx);
			else
				WEB_printf(req, "<option value=%d>%dMHz (Channel %d)</option>\n", 36 + 4*idx, 5180 + 20*idx, 36 + 4*idx);
		}
	}

	if ((val == "") || (strcmp(val, "") == 0) || (strcmp(val, "US") == 0) || (strcmp(val, "FR") == 0) ||
		(strcmp(val, "IE") == 0) || (strcmp(val, "TW") == 0) || (strcmp(val, "HK") == 0))
	{
		for (idx = 4; idx < 8; idx++)
			WEB_printf(req, "<option value=%d>%dMHz (Channel %d)</option>\n", 36 + 4*idx, 5180 + 20*idx, 36 + 4*idx);
    }

	if ((val == "") || (strcmp(val, "") == 0))
	{
		for (idx = 16; idx < 27; idx++)
			WEB_printf(req, "<option value=%d>%dMHz (Channel %d)</option>\n", 36 + 4*idx, 5180 + 20*idx, 36 + 4*idx);
	}

	if ((val == "") || (strcmp(val, "") == 0) || (strcmp(val, "US") == 0) || (strcmp(val, "TW") == 0) ||
        (strcmp(val, "CN") == 0) || (strcmp(val, "HK") == 0))
	{
		for (idx = 28; idx < 32; idx++)
			WEB_printf(req, "<option value=%d>%dMHz (Channel %d)</option>\n", 36 + 4*idx + 1, 5180 + 20*idx + 5, 36 + 4*idx + 1);
	}

	if ((val == "") || (strcmp(val, "") == 0) || (strcmp(val, "US") == 0) ||
		(strcmp(val, "CN") == 0) || (strcmp(val, "HK") == 0))
	{
		WEB_printf(req, "<option value=165>5825MHz (Channel 165)</option>\n");
	}

	return;
}

void CGI_get_wlan_11b_channel_list(http_req *req)
{
	int  idx = 0;	
	char val[255]; 
	
	val[0] = '\0';
	
	CFG_get_str(CFG_WLN_CountryCode, val);

	if ((val == "") || (strcmp(val, "") == 0) || (strcmp(val, "US") == 0) || (strcmp(val, "JP") == 0) || (strcmp(val, "FR") == 0) ||
		(strcmp(val, "IE") == 0) || (strcmp(val, "TW") == 0) || (strcmp(val, "CN") == 0) || (strcmp(val, "HK") == 0))
	{
		for (idx = 0; idx < 11; idx++)
		{
			if (idx == 5)
				WEB_printf(req, "<option value=%d selected>%dMHz (Channel %d)</option>\n", idx + 1, 2412 + 5*idx, idx+1);
			else
				WEB_printf(req, "<option value=%d>%dMHz (Channel %d)</option>\n", idx + 1, 2412 + 5*idx, idx+1);
		}
	}

	if ((val == "") || (strcmp(val, "") == 0) || (strcmp(val, "JP") == 0) || (strcmp(val, "TW") == 0) || (strcmp(val, "FR") == 0) ||
		(strcmp(val, "IE") == 0) || (strcmp(val, "CN") == 0) || (strcmp(val, "HK") == 0))
	{
		for (idx = 11; idx < 13; idx++)
			WEB_printf(req, "<option value=%d>%dMHz (Channel %d)</option>\n", idx + 1, 2412 + 5*idx, idx+1);
	}

	if ((val == "") || (strcmp(val, "") == 0) || (strcmp(val, "JP") == 0))
	{
		WEB_printf(req, "<option value=14>2484MHz (Channel 14)</option>\n");
	}

	return;
}

void CGI_get_wlan_11g_channel_list(http_req *req)
{
	int  idx = 0;	
	char val[255];    
	
	val[0] = '\0';
	
	CFG_get_str(CFG_WLN_CountryCode, val);

	if ((val == "") || (strcmp(val, "") == 0) || (strcmp(val, "US") == 0) || (strcmp(val, "JP") == 0) || (strcmp(val, "FR") == 0) ||
		(strcmp(val, "IE") == 0) || (strcmp(val, "TW") == 0) || (strcmp(val, "CN") == 0) || (strcmp(val, "HK") == 0))
	{
		for (idx = 0; idx < 11; idx++)
		{
			if (idx == 5)
				WEB_printf(req, "<option value=%d selected>%dMHz (Channel %d)</option>\n", idx + 1, 2412 + 5*idx, idx+1);
			else
				WEB_printf(req, "<option value=%d>%dMHz (Channel %d)</option>\n", idx + 1, 2412 + 5*idx, idx+1);
		}
	}

	if ((val == "") || (strcmp(val, "") == 0) || (strcmp(val, "JP") == 0) || (strcmp(val, "TW") == 0) || (strcmp(val, "FR") == 0) ||
		(strcmp(val, "IE") == 0) || (strcmp(val, "CN") == 0) || (strcmp(val, "HK") == 0))
	{
			for (idx = 11; idx < 13; idx++)
				WEB_printf(req, "<option value=%d>%dMHz (Channel %d)</option>\n", idx + 1, 2412 + 5*idx, idx+1);
	}

	if ((val == "") || (strcmp(val, "") == 0))
	{
		WEB_printf(req, "<option value=14>2484MHz (Channel 14)</option>\n");
	}

	return;
}

void CGI_get_wlan_channel(http_req *req)
{
	char val[255];  

	val[0] = '\0';
	
	CFG_get_str(CFG_WLN_AutoChannelSelect, val);

	if (val == "")
		WEB_printf(req, "%s", "9");
	else
	{
		if (strcmp(val, "1") == 0)
			WEB_printf(req, "%s", "0");
		else
		{
			CFG_get_str(CFG_WLN_Channel, val);
			
			if (val == "")
				WEB_printf(req, "%s", "9");
			else
				WEB_printf(req, "%s", val);
		}
	}

	return;
}

void CGI_get_wlan_wds_default_key(http_req *req)
{
	char val[255];  

	val[0] = '\0';
	
	int wdsmode = 0;

	CFG_get_str(CFG_WLN_WdsEnable, val);
	
	wdsmode = atoi(val);

	memset(val, 0, 255);

	CFG_get_str(CFG_WLN_WdsDefaultKeyID, val);

	if (g_new_version == 2)
	{
		if ((val == NULL) || (strcmp(val, "") == 0))
			WEB_printf(req, "%s", "");
		else
		{
			if (wdsmode == 4)
			{
				wdsmode = atoi(val);
				WEB_printf(req, "%d", wdsmode);
			}
			else
				WEB_printf(req, "%s", val);
		}
	}
	else
	{
		WEB_printf(req, "%s", val);
	}

	return;
}

void CGI_get_wlan_wds_encryp_key(http_req *req)
{
	char val[255];  
	char tmp_buffer[260];
	int wdsmode = 0;

	val[0] = '\0';
	
	if (g_new_version == 2)
	{
		bzero(tmp_buffer, sizeof(tmp_buffer));

		CFG_get_str(CFG_WLN_WdsEnable, val);
		wdsmode = atoi(val);

		if (wdsmode == 0)
		{
			WEB_printf(req, "%s", "");
			return;
		}
		else if (wdsmode == 4)
		{
			CFG_get_str(CFG_WLN_Wds1Key, val);

			if ((val == "") || (strcmp(val, "") == 0))
				WEB_printf(req, "%s", "");
			else
				WEB_printf(req, "%s", val);

			return;
		}

		CFG_get_str(CFG_WLN_Wds1Key, val);
		if ((val == "") || (strcmp(val, "") == 0))
		{
			sprintf(tmp_buffer+strlen(tmp_buffer),"%d", 0);
			sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
		}
		else
		{
			sprintf(tmp_buffer+strlen(tmp_buffer),"%s", val);
			sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
		}

		CFG_get_str(CFG_WLN_Wds2Key, val);
		if ((val == "") || (strcmp(val, "") == 0))
		{
			sprintf(tmp_buffer+strlen(tmp_buffer),"%d", 0);
			sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
		}
		else
		{
			sprintf(tmp_buffer+strlen(tmp_buffer),"%s", val);
			sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
		}

		CFG_get_str(CFG_WLN_Wds3Key, val);
		if ((val == "") || (strcmp(val, "") == 0))
		{
			sprintf(tmp_buffer+strlen(tmp_buffer),"%d", 0);
			sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
		}
		else
		{
			sprintf(tmp_buffer+strlen(tmp_buffer),"%s", val);
			sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
		}

		CFG_get_str(CFG_WLN_Wds4Key, val);
		if ((val == "") || (strcmp(val, "") == 0))
		{
			sprintf(tmp_buffer+strlen(tmp_buffer),"%d", 0);
			sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
		}
		else
		{
			sprintf(tmp_buffer+strlen(tmp_buffer),"%s", val);
			sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
		}

		if (strlen(tmp_buffer) <= sizeof(tmp_buffer) && strlen(tmp_buffer) >0)
			tmp_buffer[strlen(tmp_buffer) - 1] = '\0';
		else 
			tmp_buffer[sizeof(tmp_buffer) - 1] = '\0';
		WEB_printf(req, "%s", tmp_buffer);
	}
	else
	{
		CFG_get_str(CFG_WLN_WdsKey, val);
	}

	if (val == "")
	   WEB_printf(req, "%s", "");
	else
	   WEB_printf(req, "%s", val);

	return;
}

void CGI_get_wlan_all_bss_tkip_or_wep(http_req *req)
{
	char val[255];  
	char *tmpp = NULL;

	val[0] = '\0';

	CFG_get_str(CFG_WLN_EncrypType, val);

	if (val == "")
	   	WEB_printf(req, "%s", "0");
	else
	{
		tmpp = strstr(val, "TKIP");
		if (tmpp == NULL)
			tmpp = strstr(val, "WEP");

		if (tmpp == NULL)
			WEB_printf(req, "%s", "0");
		else
			WEB_printf(req, "%s", "1");
	}

	return;
}

/* save_level 0: only change SSID and HideSSID 1: SSID Number change or Security change */
int save_mbss_value_to_flash(int save_level)
{
	int  idx, s, new_driver;
	char tmp_buffer[260];
	unsigned char version_number[8] = {0};

	new_driver = 0;

	if ( OidQueryInformation(RT_OID_QUERY_DRIVER_VERSION, "ra0", &version_number, sizeof(unsigned char)*8) < 0 )
	{
		if ( OidQueryInformation(RT_OID_VERSION_INFO,"ra0", &version_number, sizeof(unsigned char)*8) < 0 )
		{
			new_driver = 0;
		}
	}

	new_driver = 2;
	CFG_set(CFG_WLN_NewVersion, "2");
	
	g_new_version = new_driver;

	/* SSID */
	bzero(tmp_buffer, sizeof(char)*260);
	for (idx = 0; idx < 4; idx++)
	{
		if (mBSSID[idx].enable == 1)
		{
			if (new_driver == 0)
			{
				sprintf(tmp_buffer+strlen(tmp_buffer),"%s", mBSSID[idx].SSID);
				sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
			}
			else
			{
				switch(idx)
				{
					case 0:
						CFG_set(CFG_WLN_SSID1, mBSSID[idx].SSID);
						break;
					case 1:
						CFG_set(CFG_WLN_SSID2, mBSSID[idx].SSID);
						break;
					case 2:
						CFG_set(CFG_WLN_SSID3, mBSSID[idx].SSID);
						break;
					case 3:
						CFG_set(CFG_WLN_SSID4, mBSSID[idx].SSID);
						break;
					default:
						break;
				}
			}
		}
	}

	if (new_driver == 0)
	{
		if (strlen(tmp_buffer)>0 &&strlen(tmp_buffer)<sizeof(tmp_buffer))
			tmp_buffer[strlen(tmp_buffer) - 1] = '\0';
		else 
			{
			tmp_buffer[sizeof(tmp_buffer)-1]='\0';
			diag_printf("[%s %d]tmp_buffer maybe overflow\n",__FUNCTION__,__LINE__);
			}
		CFG_set(CFG_WLN_SSID, tmp_buffer);
		CFG_set(CFG_WLN_SSID1, "");
		CFG_set(CFG_WLN_SSID2, "");
		CFG_set(CFG_WLN_SSID3, "");
		CFG_set(CFG_WLN_SSID4, "");
	}

	/* TxRate */
/*
	bzero(tmp_buffer, sizeof(char)*260);
	for (idx = 0; idx < 4; idx++)
	{
		if (mBSSID[idx].enable == 1)
		{
			sprintf(tmp_buffer+strlen(tmp_buffer),"%d", mBSSID[idx].TxRate);
			sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
		}
	}
	tmp_buffer[strlen(tmp_buffer) - 1] = '\0';
	nvram_bufset("TxRate", tmp_buffer);
*/

	/* HideSSID */
	bzero(tmp_buffer, sizeof(char)*260);
	for (idx = 0; idx < 4; idx++)
	{
		if (mBSSID[idx].enable == 1)
		{
			sprintf(tmp_buffer+strlen(tmp_buffer),"%d", mBSSID[idx].HideSSID);
			sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
		}
	}
	if (strlen(tmp_buffer) >= sizeof(tmp_buffer))
		tmp_buffer[sizeof(tmp_buffer) -1] = '\0';
	else if (strlen(tmp_buffer) > 0)
		tmp_buffer[strlen(tmp_buffer) - 1] = '\0';
	CFG_set(CFG_WLN_HideSSID, tmp_buffer);

	/* VlanName */
	bzero(tmp_buffer, sizeof(char)*260);
	for (idx = 0; idx < 4; idx++)
	{
		if (mBSSID[idx].enable == 1)
		{
			sprintf(tmp_buffer+strlen(tmp_buffer),"%s", mBSSID[idx].VlanName);
			sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
		}
	}
	if (strlen(tmp_buffer)>0 &&strlen(tmp_buffer)<sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) - 1] = '\0';
	else 
	{
		tmp_buffer[sizeof(tmp_buffer)-1]='\0';
		diag_printf("[%s %d]tmp_buffer maybe overflow\n",__FUNCTION__,__LINE__);
	}
	CFG_set(CFG_WLN_VLANName, tmp_buffer);

	/* Vlan ID */
	bzero(tmp_buffer, sizeof(char)*260);
	for (idx = 0; idx < 4; idx++)
	{
		if (mBSSID[idx].enable == 1)
		{
			sprintf(tmp_buffer+strlen(tmp_buffer),"%d", mBSSID[idx].VlanId);
			sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
		}
	}
	if (strlen(tmp_buffer)>0 &&strlen(tmp_buffer)<sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) - 1] = '\0';
	else 
		{
		tmp_buffer[sizeof(tmp_buffer)-1]='\0';
		diag_printf("[%s %d]tmp_buffer maybe overflow\n",__FUNCTION__,__LINE__);
		}
	CFG_set(CFG_WLN_VLANID, tmp_buffer);

	/* Vlan Priority */
	bzero(tmp_buffer, sizeof(char)*260);
	for (idx = 0; idx < 4; idx++)
	{
		if (mBSSID[idx].enable == 1)
		{
			sprintf(tmp_buffer+strlen(tmp_buffer),"%d", mBSSID[idx].VlanPriority);
			sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
		}
	}
	if (strlen(tmp_buffer)>0 &&strlen(tmp_buffer)<sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) - 1] = '\0';
	else 
		{
		tmp_buffer[sizeof(tmp_buffer)-1]='\0';
		diag_printf("[%s %d]tmp_buffer maybe overflow\n",__FUNCTION__,__LINE__);
		}
	CFG_set(CFG_WLN_VLANPriority, tmp_buffer);
	
	if (save_level == 0)
	{
		CFG_commit(0);
		return 1;
	}

	/* SecurityMode */
	bzero(tmp_buffer, sizeof(char)*260);
	for (idx = 0; idx < 4; idx++)
	{
		if (mBSSID[idx].enable == 1)
		{
			sprintf(tmp_buffer+strlen(tmp_buffer),"%d", mBSSID[idx].SecurityMode);
			sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
		}
	}
	if (strlen(tmp_buffer)>0 &&strlen(tmp_buffer)<sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) - 1] = '\0';
	else 
		{
		tmp_buffer[sizeof(tmp_buffer)-1]='\0';
		diag_printf("[%s %d]tmp_buffer maybe overflow\n",__FUNCTION__,__LINE__);
		}
	CFG_set(CFG_WLN_SecurityMode, tmp_buffer);

	/* AuthMode */
	bzero(tmp_buffer, sizeof(char)*260);
	for (idx = 0; idx < 4; idx++)
	{
		if (mBSSID[idx].enable == 1)
		{
			sprintf(tmp_buffer+strlen(tmp_buffer),"%s", mBSSID[idx].AuthMode);
			sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
		}
	}
	if (strlen(tmp_buffer)>0 &&strlen(tmp_buffer)<sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) - 1] = '\0';
	else 
		{
		tmp_buffer[sizeof(tmp_buffer)-1]='\0';
		diag_printf("[%s %d]tmp_buffer maybe overflow\n",__FUNCTION__,__LINE__);
		}
	CFG_set(CFG_WLN_AuthMode, tmp_buffer);

	/* EncrypType */
	bzero(tmp_buffer, sizeof(char)*260);
	for (idx = 0; idx < 4; idx++)
	{
		if (mBSSID[idx].enable == 1)
		{
			sprintf(tmp_buffer+strlen(tmp_buffer),"%s", mBSSID[idx].EncrypType);
			sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
		}
	}
	if (strlen(tmp_buffer)>0 &&strlen(tmp_buffer)<sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) - 1] = '\0';
	else 
		{
		tmp_buffer[sizeof(tmp_buffer)-1]='\0';
		diag_printf("[%s %d]tmp_buffer maybe overflow\n",__FUNCTION__,__LINE__);
		}
	CFG_set(CFG_WLN_EncrypType, tmp_buffer);

	/* WPAPSK */
	bzero(tmp_buffer, sizeof(char)*260);
	for (idx = 0; idx < 4; idx++)
	{
		if (mBSSID[idx].enable == 1)
		{
			if (new_driver == 0)
			{
				if (strcmp(mBSSID[idx].WPAPSK, "") == 0)
					sprintf(tmp_buffer+strlen(tmp_buffer),"%s", "0");
				else
					sprintf(tmp_buffer+strlen(tmp_buffer),"%s", mBSSID[idx].WPAPSK);
				sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
			}
			else
			{
				switch(idx)
				{
					case 0:
						if (strcmp(mBSSID[idx].WPAPSK, "") == 0)
							CFG_set(CFG_WLN_WPAPSK1, "0");
						else
							CFG_set(CFG_WLN_WPAPSK1, mBSSID[idx].WPAPSK);
						break;
					case 1:
						if (strcmp(mBSSID[idx].WPAPSK, "") == 0)
							CFG_set(CFG_WLN_WPAPSK2, "0");
						else
							CFG_set(CFG_WLN_WPAPSK2, mBSSID[idx].WPAPSK);
						break;
					case 2:
						if (strcmp(mBSSID[idx].WPAPSK, "") == 0)
							CFG_set(CFG_WLN_WPAPSK3, "0");
						else
							CFG_set(CFG_WLN_WPAPSK3, mBSSID[idx].WPAPSK);
						break;
					case 3:
						if (strcmp(mBSSID[idx].WPAPSK, "") == 0)
							CFG_set(CFG_WLN_WPAPSK4, "0");
						else
							CFG_set(CFG_WLN_WPAPSK4, mBSSID[idx].WPAPSK);
						break;
					default:
						break;
				}
			}
		}
	}

	if (new_driver == 0)
	{
		if (strlen(tmp_buffer)>0 &&strlen(tmp_buffer)<sizeof(tmp_buffer))
			tmp_buffer[strlen(tmp_buffer) - 1] = '\0';
		else 
			{
			tmp_buffer[sizeof(tmp_buffer)-1]='\0';
			diag_printf("[%s %d]tmp_buffer maybe overflow\n",__FUNCTION__,__LINE__);
			}
		CFG_set(CFG_WLN_WPAPSK, tmp_buffer);
		CFG_set(CFG_WLN_WPAPSK1, "");
		CFG_set(CFG_WLN_WPAPSK2, "");
		CFG_set(CFG_WLN_WPAPSK3, "");
		CFG_set(CFG_WLN_WPAPSK4, "");
	}

	/* DefaultKeyID */
	bzero(tmp_buffer, sizeof(char)*260);
	for (idx = 0; idx < 4; idx++)
	{
		if (mBSSID[idx].enable == 1)
		{
			sprintf(tmp_buffer+strlen(tmp_buffer),"%d", mBSSID[idx].DefaultKeyID);
			sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
		}
	}
	if (strlen(tmp_buffer)>0 &&strlen(tmp_buffer)<sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) - 1] = '\0';
	else 
		{
		tmp_buffer[sizeof(tmp_buffer)-1]='\0';
		diag_printf("[%s %d]tmp_buffer maybe overflow\n",__FUNCTION__,__LINE__);
		}
	CFG_set(CFG_WLN_DefaultKeyID, tmp_buffer);

	/* Key1Type */
	bzero(tmp_buffer, sizeof(char)*260);
	for (idx = 0; idx < 4; idx++)
	{
		if (mBSSID[idx].enable == 1)
		{
			sprintf(tmp_buffer+strlen(tmp_buffer),"%d", mBSSID[idx].Key1Type);
			sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
		}
	}
	if (strlen(tmp_buffer)>0 &&strlen(tmp_buffer)<sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) - 1] = '\0';
	else 
		{
		tmp_buffer[sizeof(tmp_buffer)-1]='\0';
		diag_printf("[%s %d]tmp_buffer maybe overflow\n",__FUNCTION__,__LINE__);
		}
	CFG_set(CFG_WLN_Key1Type, tmp_buffer);

	/* Key1Str */
	bzero(tmp_buffer, sizeof(char)*260);
	for (idx = 0; idx < 4; idx++)
	{
		if (mBSSID[idx].enable == 1)
		{
			if (new_driver == 0)
			{
				if (strcmp(mBSSID[idx].Key1Str, "") == 0)
					sprintf(tmp_buffer+strlen(tmp_buffer),"%s", "0");
				else
					sprintf(tmp_buffer+strlen(tmp_buffer),"%s", mBSSID[idx].Key1Str);
				sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
			}
			else
			{
				switch(idx)
				{
					case 0:
						if (strcmp(mBSSID[idx].Key1Str, "") == 0)
							CFG_set(CFG_WLN_Key1Str1, "0");
						else
							CFG_set(CFG_WLN_Key1Str1, mBSSID[idx].Key1Str);
						break;
					case 1:
						if (strcmp(mBSSID[idx].Key1Str, "") == 0)
							CFG_set(CFG_WLN_Key1Str2, "0");
						else
							CFG_set(CFG_WLN_Key1Str2, mBSSID[idx].Key1Str);
						break;
					case 2:
						if (strcmp(mBSSID[idx].Key1Str, "") == 0)
							CFG_set(CFG_WLN_Key1Str3, "0");
						else
							CFG_set(CFG_WLN_Key1Str3, mBSSID[idx].Key1Str);
						break;
					case 3:
						if (strcmp(mBSSID[idx].Key1Str, "") == 0)
							CFG_set(CFG_WLN_Key1Str4, "0");
						else
							CFG_set(CFG_WLN_Key1Str4, mBSSID[idx].Key1Str);
						break;
					default:
						break;
				}
			}
		}
	}

	if (new_driver == 0)
	{
		if (strlen(tmp_buffer)>0 &&strlen(tmp_buffer)<sizeof(tmp_buffer))
			tmp_buffer[strlen(tmp_buffer) - 1] = '\0';
		else 
			{
			tmp_buffer[sizeof(tmp_buffer)-1]='\0';
			diag_printf("[%s %d]tmp_buffer maybe overflow\n",__FUNCTION__,__LINE__);
			}
		CFG_set(CFG_WLN_Key1Str, tmp_buffer);
		CFG_set(CFG_WLN_Key1Str1, "");
		CFG_set(CFG_WLN_Key1Str2, "");
		CFG_set(CFG_WLN_Key1Str3, "");
		CFG_set(CFG_WLN_Key1Str4, "");
	}

	/* Key2Type */
	bzero(tmp_buffer, sizeof(char)*260);
	for (idx = 0; idx < 4; idx++)
	{
		if (mBSSID[idx].enable == 1)
		{
			sprintf(tmp_buffer+strlen(tmp_buffer),"%d", mBSSID[idx].Key2Type);
			sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
		}
	}
	if (strlen(tmp_buffer)>0 &&strlen(tmp_buffer)<sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) - 1] = '\0';
	else 
		{
		tmp_buffer[sizeof(tmp_buffer)-1]='\0';
		diag_printf("[%s %d]tmp_buffer maybe overflow\n",__FUNCTION__,__LINE__);
		}
	CFG_set(CFG_WLN_Key2Type, tmp_buffer);

	/* Key2Str */
	bzero(tmp_buffer, sizeof(char)*260);
	for (idx = 0; idx < 4; idx++)
	{
		if (mBSSID[idx].enable == 1)
		{
			if (new_driver == 0)
			{
				if (strcmp(mBSSID[idx].Key2Str, "") == 0)
					sprintf(tmp_buffer+strlen(tmp_buffer),"%s", "0");
				else
					sprintf(tmp_buffer+strlen(tmp_buffer),"%s", mBSSID[idx].Key2Str);
				sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
			}
			else
			{
				switch(idx)
				{
					case 0:
						if (strcmp(mBSSID[idx].Key2Str, "") == 0)
							CFG_set(CFG_WLN_Key2Str1, "0");
						else
							CFG_set(CFG_WLN_Key2Str1, mBSSID[idx].Key2Str);
						break;
					case 1:
						if (strcmp(mBSSID[idx].Key2Str, "") == 0)
							CFG_set(CFG_WLN_Key2Str2, "0");
						else
							CFG_set(CFG_WLN_Key2Str2, mBSSID[idx].Key2Str);
						break;
					case 2:
						if (strcmp(mBSSID[idx].Key2Str, "") == 0)
							CFG_set(CFG_WLN_Key2Str3, "0");
						else
							CFG_set(CFG_WLN_Key2Str3, mBSSID[idx].Key2Str);
						break;
					case 3:
						if (strcmp(mBSSID[idx].Key2Str, "") == 0)
							CFG_set(CFG_WLN_Key2Str4, "0");
						else
							CFG_set(CFG_WLN_Key2Str4, mBSSID[idx].Key2Str);
						break;
					default:
						break;
				}
			}
		}
	}

	if (new_driver == 0)
	{
		if (strlen(tmp_buffer)>0 &&strlen(tmp_buffer)<sizeof(tmp_buffer))
			tmp_buffer[strlen(tmp_buffer) - 1] = '\0';
		else 
			{
			tmp_buffer[sizeof(tmp_buffer)-1]='\0';
			diag_printf("[%s %d]tmp_buffer maybe overflow\n",__FUNCTION__,__LINE__);
			}
		CFG_set(CFG_WLN_Key2Str, tmp_buffer);
		CFG_set(CFG_WLN_Key2Str1, "");
		CFG_set(CFG_WLN_Key2Str2, "");
		CFG_set(CFG_WLN_Key2Str3, "");
		CFG_set(CFG_WLN_Key2Str4, "");
	}

	/* Key3Type */
	bzero(tmp_buffer, sizeof(char)*260);
	for (idx = 0; idx < 4; idx++)
	{
		if (mBSSID[idx].enable == 1)
		{
			sprintf(tmp_buffer+strlen(tmp_buffer),"%d", mBSSID[idx].Key3Type);
			sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
		}
	}
	if (strlen(tmp_buffer)>0 &&strlen(tmp_buffer)<sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) - 1] = '\0';
	else 
		{
		tmp_buffer[sizeof(tmp_buffer)-1]='\0';
		diag_printf("[%s %d]tmp_buffer maybe overflow\n",__FUNCTION__,__LINE__);
		}
	CFG_set(CFG_WLN_Key3Type, tmp_buffer);

	/* Key3Str */
	bzero(tmp_buffer, sizeof(char)*260);
	for (idx = 0; idx < 4; idx++)
	{
		if (mBSSID[idx].enable == 1)
		{
			if (new_driver == 0)
			{
				if (strcmp(mBSSID[idx].Key3Str, "") == 0)
					sprintf(tmp_buffer+strlen(tmp_buffer),"%s", "0");
				else
					sprintf(tmp_buffer+strlen(tmp_buffer),"%s", mBSSID[idx].Key3Str);
				sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
			}
			else
			{
				switch(idx)
				{
					case 0:
						if (strcmp(mBSSID[idx].Key3Str, "") == 0)
							CFG_set(CFG_WLN_Key3Str1, "0");
						else
							CFG_set(CFG_WLN_Key3Str1, mBSSID[idx].Key3Str);
						break;
					case 1:
						if (strcmp(mBSSID[idx].Key3Str, "") == 0)
							CFG_set(CFG_WLN_Key3Str2, "0");
						else
							CFG_set(CFG_WLN_Key3Str2, mBSSID[idx].Key3Str);
						break;
					case 2:
						if (strcmp(mBSSID[idx].Key3Str, "") == 0)
							CFG_set(CFG_WLN_Key3Str3, "0");
						else
							CFG_set(CFG_WLN_Key3Str3, mBSSID[idx].Key3Str);
						break;
					case 3:
						if (strcmp(mBSSID[idx].Key3Str, "") == 0)
							CFG_set(CFG_WLN_Key3Str4, "0");
						else
							CFG_set(CFG_WLN_Key3Str4, mBSSID[idx].Key3Str);
						break;
					default:
						break;
				}
			}
		}
	}

	if (new_driver == 0)
	{
		if (strlen(tmp_buffer)>0 &&strlen(tmp_buffer)<sizeof(tmp_buffer))
			tmp_buffer[strlen(tmp_buffer) - 1] = '\0';
		else 
		{
			tmp_buffer[sizeof(tmp_buffer)-1]='\0';
			diag_printf("[%s %d]tmp_buffer maybe overflow\n",__FUNCTION__,__LINE__);
		}
		CFG_set(CFG_WLN_Key3Str, tmp_buffer);
		CFG_set(CFG_WLN_Key3Str1, "");
		CFG_set(CFG_WLN_Key3Str2, "");
		CFG_set(CFG_WLN_Key3Str3, "");
		CFG_set(CFG_WLN_Key3Str4, "");
	}

	/* Key4Type */
	bzero(tmp_buffer, sizeof(char)*260);
	for (idx = 0; idx < 4; idx++)
	{
		if (mBSSID[idx].enable == 1)
		{
			sprintf(tmp_buffer+strlen(tmp_buffer),"%d", mBSSID[idx].Key4Type);
			sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
		}
	}
	if (strlen(tmp_buffer)>0 &&strlen(tmp_buffer)<sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) - 1] = '\0';
	else 
		{
		tmp_buffer[sizeof(tmp_buffer)-1]='\0';
		diag_printf("[%s %d]tmp_buffer maybe overflow\n",__FUNCTION__,__LINE__);
		}
	CFG_set(CFG_WLN_Key4Type, tmp_buffer);

	/* Key4Str */
	bzero(tmp_buffer, sizeof(char)*260);
	for (idx = 0; idx < 4; idx++)
	{
		if (mBSSID[idx].enable == 1)
		{
			if (new_driver == 0)
			{
				if (strcmp(mBSSID[idx].Key4Str, "") == 0)
					sprintf(tmp_buffer+strlen(tmp_buffer),"%s", "0");
				else
					sprintf(tmp_buffer+strlen(tmp_buffer),"%s", mBSSID[idx].Key4Str);
				sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
			}
			else
			{
				switch(idx)
				{
					case 0:
						if (strcmp(mBSSID[idx].Key4Str, "") == 0)
							CFG_set(CFG_WLN_Key4Str1, "0");
						else
							CFG_set(CFG_WLN_Key4Str1, mBSSID[idx].Key4Str);
						break;
					case 1:
						if (strcmp(mBSSID[idx].Key4Str, "") == 0)
							CFG_set(CFG_WLN_Key4Str2, "0");
						else
							CFG_set(CFG_WLN_Key4Str2, mBSSID[idx].Key4Str);
						break;
					case 2:
						if (strcmp(mBSSID[idx].Key4Str, "") == 0)
							CFG_set(CFG_WLN_Key4Str3, "0");
						else
							CFG_set(CFG_WLN_Key4Str3, mBSSID[idx].Key4Str);
						break;
					case 3:
						if (strcmp(mBSSID[idx].Key4Str, "") == 0)
							CFG_set(CFG_WLN_Key4Str4, "0");
						else
							CFG_set(CFG_WLN_Key4Str4, mBSSID[idx].Key4Str);
						break;
					default:
						break;
				}
			}
		}
	}

	if (new_driver == 0)
	{
		if (strlen(tmp_buffer)>0 &&strlen(tmp_buffer)<sizeof(tmp_buffer))
			tmp_buffer[strlen(tmp_buffer) - 1] = '\0';
		else 
			{
			tmp_buffer[sizeof(tmp_buffer)-1]='\0';
			diag_printf("[%s %d]tmp_buffer maybe overflow\n",__FUNCTION__,__LINE__);
			}
		CFG_set(CFG_WLN_Key4Str, tmp_buffer);
		CFG_set(CFG_WLN_Key4Str1, "");
		CFG_set(CFG_WLN_Key4Str2, "");
		CFG_set(CFG_WLN_Key4Str3, "");
		CFG_set(CFG_WLN_Key4Str4, "");
	}

	/* WAPI Key Type */
	bzero(tmp_buffer, sizeof(char)*260);
	for (idx = 0; idx < 4; idx++)
	{
		if (mBSSID[idx].enable == 1)
		{
			sprintf(tmp_buffer+strlen(tmp_buffer),"%d", mBSSID[idx].WapiKeyType);
			sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
		}
	}
	if (strlen(tmp_buffer)>0 &&strlen(tmp_buffer)<sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) - 1] = '\0';
	else 
		{
		tmp_buffer[sizeof(tmp_buffer)-1]='\0';
		diag_printf("[%s %d]tmp_buffer maybe overflow\n",__FUNCTION__,__LINE__);
		}
	CFG_set(CFG_WLN_WapiPskType, tmp_buffer);

	/* WAPI Key */
	for (idx = 0; idx < 4; idx++)
	{
		if (mBSSID[idx].enable == 1)
		{
			switch(idx)
			{
				case 0:
					if (strcmp(mBSSID[idx].WapiKey, "") == 0)
						CFG_set(CFG_WLN_WapiPsk1, "0");
					else
						CFG_set(CFG_WLN_WapiPsk1, mBSSID[idx].WapiKey);
					break;
				case 1:
					if (strcmp(mBSSID[idx].WapiKey, "") == 0)
						CFG_set(CFG_WLN_WapiPsk2, "0");
					else
						CFG_set(CFG_WLN_WapiPsk2, mBSSID[idx].WapiKey);
					break;
				case 2:
					if (strcmp(mBSSID[idx].WapiKey, "") == 0)
						CFG_set(CFG_WLN_WapiPsk3, "0");
					else
						CFG_set(CFG_WLN_WapiPsk3, mBSSID[idx].WapiKey);
					break;
				case 3:
					if (strcmp(mBSSID[idx].WapiKey, "") == 0)
						CFG_set(CFG_WLN_WapiPsk4, "0");
					else
						CFG_set(CFG_WLN_WapiPsk4, mBSSID[idx].WapiKey);
					break;
				default:
					break;
			}
		}
	}

	/* IEEE8021X */
	bzero(tmp_buffer, sizeof(char)*260);
	for (idx = 0; idx < 4; idx++)
	{
		if (mBSSID[idx].enable == 1)
		{
			sprintf(tmp_buffer+strlen(tmp_buffer),"%d", mBSSID[idx].IEEE8021X);
			sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
		}
	}
	if (strlen(tmp_buffer)>0 &&strlen(tmp_buffer)<sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) - 1] = '\0';
	else 
		{
		tmp_buffer[sizeof(tmp_buffer)-1]='\0';
		diag_printf("[%s %d]tmp_buffer maybe overflow\n",__FUNCTION__,__LINE__);
		}
	CFG_set(CFG_WLN_IEEE8021X, tmp_buffer);

	/* PreAuth */
	bzero(tmp_buffer, sizeof(char)*260);
	for (idx = 0; idx < 4; idx++)
	{
		if (mBSSID[idx].enable == 1)
		{
			sprintf(tmp_buffer+strlen(tmp_buffer),"%d", mBSSID[idx].PreAuth);
			sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
		}
	}
	if (strlen(tmp_buffer)>0 &&strlen(tmp_buffer)<sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) - 1] = '\0';
	else 
		{
		tmp_buffer[sizeof(tmp_buffer)-1]='\0';
		diag_printf("[%s %d]tmp_buffer maybe overflow\n",__FUNCTION__,__LINE__);
		}
	CFG_set(CFG_WLN_PreAuth, tmp_buffer);

	/* PMKCachePeriod */
	bzero(tmp_buffer, sizeof(char)*260);
	for (idx = 0; idx < 4; idx++)
	{
		if (mBSSID[idx].enable == 1)
		{
			sprintf(tmp_buffer+strlen(tmp_buffer),"%d", mBSSID[idx].PMKCachePeriod);
			sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
		}
	}
	if (strlen(tmp_buffer)>0 &&strlen(tmp_buffer)<sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) - 1] = '\0';
	else 
		{
		tmp_buffer[sizeof(tmp_buffer)-1]='\0';
		diag_printf("[%s %d]tmp_buffer maybe overflow\n",__FUNCTION__,__LINE__);
		}
	CFG_set(CFG_WLN_PMKCachePeriod, tmp_buffer);

	/* RekeyMethod */
	bzero(tmp_buffer, sizeof(char)*260);
	for (idx = 0; idx < 4; idx++)
	{
		if (mBSSID[idx].enable == 1)
		{
			if (strcmp(mBSSID[idx].RekeyMethod, "") == 0)
				sprintf(tmp_buffer+strlen(tmp_buffer),"%s", "DISABLE");
			else
				sprintf(tmp_buffer+strlen(tmp_buffer),"%s", mBSSID[idx].RekeyMethod);
			sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
		}
	}
	if (strlen(tmp_buffer)>0 &&strlen(tmp_buffer)<sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) - 1] = '\0';
	else 
		{
		tmp_buffer[sizeof(tmp_buffer)-1]='\0';
		diag_printf("[%s %d]tmp_buffer maybe overflow\n",__FUNCTION__,__LINE__);
		}
	CFG_set(CFG_WLN_RekeyMethod, tmp_buffer);

	/* RekeyInterval */
	bzero(tmp_buffer, sizeof(char)*260);
	for (idx = 0; idx < 4; idx++)
	{
		if (mBSSID[idx].enable == 1)
		{
			sprintf(tmp_buffer+strlen(tmp_buffer),"%d", mBSSID[idx].RekeyInterval);
			sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
		}
	}
	if (strlen(tmp_buffer)>0 &&strlen(tmp_buffer)<sizeof(tmp_buffer))
		tmp_buffer[strlen(tmp_buffer) - 1] = '\0';
	else 
		{
		tmp_buffer[sizeof(tmp_buffer)-1]='\0';
		diag_printf("[%s %d]tmp_buffer maybe overflow\n",__FUNCTION__,__LINE__);
		}
	CFG_set(CFG_WLN_RekeyInterval, tmp_buffer);

	if (new_driver == 2)
	{
		/* Radius Server */
		bzero(tmp_buffer, sizeof(char)*260);
		for (idx = 0; idx < 4; idx++)
		{
			if (mBSSID[idx].enable == 1)
			{
				if (strcmp(mBSSID[idx].radius_server, "") == 0)
					sprintf(tmp_buffer+strlen(tmp_buffer),"%s", "0");
				else
					sprintf(tmp_buffer+strlen(tmp_buffer),"%s", mBSSID[idx].radius_server);
				sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
			}
		}
		if (strlen(tmp_buffer)>0 &&strlen(tmp_buffer)<sizeof(tmp_buffer))
			tmp_buffer[strlen(tmp_buffer) - 1] = '\0';
		else 
			{
			tmp_buffer[sizeof(tmp_buffer)-1]='\0';
			diag_printf("[%s %d]tmp_buffer maybe overflow\n",__FUNCTION__,__LINE__);
			}
		CFG_set(CFG_WLN_RADIUS_Server, tmp_buffer);

		/* Radius Port */
		bzero(tmp_buffer, sizeof(char)*260);
		for (idx = 0; idx < 4; idx++)
		{
			if (mBSSID[idx].enable == 1)
			{
				sprintf(tmp_buffer+strlen(tmp_buffer),"%d", mBSSID[idx].radius_port);
				sprintf(tmp_buffer+strlen(tmp_buffer),"%c", ';');
			}
		}
		if (strlen(tmp_buffer)>0 &&strlen(tmp_buffer)<sizeof(tmp_buffer))
			tmp_buffer[strlen(tmp_buffer) - 1] = '\0';
		else 
			{
			tmp_buffer[sizeof(tmp_buffer)-1]='\0';
			diag_printf("[%s %d]tmp_buffer maybe overflow\n",__FUNCTION__,__LINE__);
			}
		CFG_set(CFG_WLN_RADIUS_Port, tmp_buffer);

		/* Radius Secret */
		bzero(tmp_buffer, sizeof(char)*260);
		for (idx = 0; idx < 4; idx++)
		{
			if (mBSSID[idx].enable == 1)
			{
				switch(idx)
				{
					case 0:
						if (strcmp(mBSSID[idx].radius_secret, "") == 0)
							CFG_set(CFG_WLN_RADIUS_Key1, "");
						else
							CFG_set(CFG_WLN_RADIUS_Key1, mBSSID[idx].radius_secret);
						break;
					case 1:
						if (strcmp(mBSSID[idx].radius_secret, "") == 0)
							CFG_set(CFG_WLN_RADIUS_Key2, "");
						else
							CFG_set(CFG_WLN_RADIUS_Key2, mBSSID[idx].radius_secret);
						break;
					case 2:
						if (strcmp(mBSSID[idx].radius_secret, "") == 0)
							CFG_set(CFG_WLN_RADIUS_Key3, "");
						else
							CFG_set(CFG_WLN_RADIUS_Key3, mBSSID[idx].radius_secret);
						break;
					case 3:
						if (strcmp(mBSSID[idx].radius_secret, "") == 0)
							CFG_set(CFG_WLN_RADIUS_Key4, "");
						else
							CFG_set(CFG_WLN_RADIUS_Key4, mBSSID[idx].radius_secret);
						break;
					default:
						break;
				}
			}
		}
	}

	CFG_commit(0);

	return 1;
}

void CGI_get_wlan_wsc_config_state(http_req *req)
{
	char val[255];  
	int s, temp_config;
	struct iwreq iwr;
	struct _WSC_CONFIGURED_VALUE wsc_value;
	struct eth_drv_sc 		*sc;
	cyg_netdevtab_entry_t 	*t;
	int	found = 0;

	val[0] = '\0';

#ifdef CONFIG_WIRELESS
	memset(&wsc_value, 0, sizeof(wsc_value));
	memset(&iwr, 0, sizeof(iwr));
	//strncpy(iwr.ifr_name, "ra0", IFNAMSIZ);
	iwr.u.data.pointer = (caddr_t) &wsc_value;

	for (t = &__NETDEVTAB__[0]; t != &__NETDEVTAB_END__; t++) 
	{
		sc = (struct eth_drv_sc *)t->device_instance;
		
		if (strcmp(sc->dev_name, "ra0") == 0) 
		{
			found = 1;
			break;
	       }
	}

	if (found == 1)	
	{
#ifdef CONFIG_AP_SUPPORT	
		if(rt28xx_ap_ioctl(sc, RTPRIV_IOCTL_WSC_PROFILE, (caddr_t)&iwr) < 0)
		{
			diag_printf("Query RTPRIV_IOCTL_WSC_PROFILE has error.\n");
			WEB_printf(req, "%s", "1");
			return;
		}
#endif	
#ifdef CONFIG_STA_SUPPORT	
		if(rt28xx_sta_ioctl(sc, RTPRIV_IOCTL_WSC_PROFILE, (caddr_t)&iwr) < 0)
		{
			diag_printf("Query RTPRIV_IOCTL_WSC_PROFILE has error.\n");
			WEB_printf(req, "%s", "1");
			return;
		}
#endif
	}	
	else
	{
		diag_printf("Can't find ra0.\n");
		WEB_printf(req, "%s", "1");
		return;
	}
#else
	diag_printf("Wireless IF does not init.\n");
	return;
#endif	

	CFG_get_str(CFG_WLN_WscConfigured, val);
	
	temp_config = atoi(val);

	if (wsc_value.WscConfigured == 1)
		WEB_printf(req, "%s", "1");
	else if (wsc_value.WscConfigured == 2)
		WEB_printf(req, "%s", "2");
	else
		WEB_printf(req, "%s", "1");

#if 0
	if ((temp_config == 0) && (wsc_value.WscConfigured == 2))
	{
		char wsc_tmp[33];
		char wsc_key_tmp[65];

		CFG_set(CFG_WLN_WscConfigured, "1");

		g_wsc_configured = 1;

		sprintf(mBSSID[0].SSID, "%s", wsc_value.WscSsid);
		memset(wsc_tmp , 0, 33);
		sprintf(wsc_tmp, "%s", wsc_value.WscSsid);

		CFG_set(CFG_WLN_WscSSID, &wsc_tmp[0]);

		if (wsc_value.WscAuthMode == 0x0001)
		{
			CFG_set(CFG_WLN_WscAuthType, "1");
			sprintf(mBSSID[0].AuthMode, "%s", "OPEN");
		}
		else if (wsc_value.WscAuthMode == 0x0002)
		{
			CFG_set(CFG_WLN_WscAuthType, "2");
			sprintf(mBSSID[0].AuthMode, "%s", "WPAPSK");
		}
		else if (wsc_value.WscAuthMode == 0x0004)
		{
			CFG_set(CFG_WLN_WscAuthType, "4");
			sprintf(mBSSID[0].AuthMode, "%s", "SHARED");
		}
		else if (wsc_value.WscAuthMode == 0x0008)
		{
			CFG_set(CFG_WLN_WscAuthType, "8");
			sprintf(mBSSID[0].AuthMode, "%s", "WPA");
		}
		else if (wsc_value.WscAuthMode == 0x0010)
		{
			CFG_set(CFG_WLN_WscAuthType, "16");
			sprintf(mBSSID[0].AuthMode, "%s", "WPA2");
		}
		else if (wsc_value.WscAuthMode == 0x0020)
		{
			CFG_set(CFG_WLN_WscAuthType, "32");
			sprintf(mBSSID[0].AuthMode, "%s", "WPA2PSK");
		}
		else if (wsc_value.WscAuthMode == 0x0022)
		{
			CFG_set(CFG_WLN_WscAuthType, "34");
			sprintf(mBSSID[0].AuthMode, "%s", "WPAPSKWPA2PSK");
		}
		else
		{
			CFG_set(CFG_WLN_WscAuthType, "1");
			sprintf(mBSSID[0].AuthMode, "%s", "OPEN");
		}

		if (wsc_value.WscEncrypType == 0x0001)
		{
			CFG_set(CFG_WLN_WscEncrypType, "1");
			sprintf(mBSSID[0].EncrypType, "%s", "NONE");
			mBSSID[0].DefaultKeyID = 1;
			mBSSID[0].SecurityMode = 0;
		}
		else if (wsc_value.WscEncrypType == 0x0002)
		{
			CFG_set(CFG_WLN_WscEncrypType, "2");
			sprintf(mBSSID[0].EncrypType, "%s", "WEP");

			memset(wsc_key_tmp , 0, 65);
			sprintf(wsc_key_tmp, "%s", wsc_value.WscWPAKey);

			if ((strlen(wsc_key_tmp) == 5) || (strlen(wsc_key_tmp) == 13))
			{
				/* Key Entry Method == ASCII */
				mBSSID[0].Key1Type = 1;
				mBSSID[0].Key2Type = 1;
				mBSSID[0].Key3Type = 1;
				mBSSID[0].Key4Type = 1;
			}
			else if ((strlen(wsc_key_tmp) == 10) || (strlen(wsc_key_tmp) == 26))
			{
				/* Key Entry Method == HEX */
				mBSSID[0].Key1Type = 0;
				mBSSID[0].Key2Type = 0;
				mBSSID[0].Key3Type = 0;
				mBSSID[0].Key4Type = 0;
			}
			else
			{
				/* Key Entry Method == ASCII */
				mBSSID[0].Key1Type = 1;
				mBSSID[0].Key2Type = 1;
				mBSSID[0].Key3Type = 1;
				mBSSID[0].Key4Type = 1;
			}

			if (wsc_value.DefaultKeyIdx == 1)
				sprintf(mBSSID[0].Key1Str, "%s", wsc_value.WscWPAKey);
			else if (wsc_value.DefaultKeyIdx == 2)
				sprintf(mBSSID[0].Key2Str, "%s", wsc_value.WscWPAKey);
			else if (wsc_value.DefaultKeyIdx == 3)
				sprintf(mBSSID[0].Key3Str, "%s", wsc_value.WscWPAKey);
			else if (wsc_value.DefaultKeyIdx == 4)
				sprintf(mBSSID[0].Key4Str, "%s", wsc_value.WscWPAKey);

			mBSSID[0].DefaultKeyID = wsc_value.DefaultKeyIdx;
			mBSSID[0].SecurityMode = 1;
		}
		else if (wsc_value.WscEncrypType == 0x0004)
		{
			CFG_set(CFG_WLN_WscEncrypType, "4");
			sprintf(mBSSID[0].EncrypType, "%s", "TKIP");
			mBSSID[0].DefaultKeyID = 2;
			mBSSID[0].SecurityMode = 3;
			sprintf(mBSSID[0].WPAPSK, "%s", wsc_value.WscWPAKey);
			mBSSID[0].WPAPSK[64] = '\0';
		}
		else if (wsc_value.WscEncrypType == 0x0008)
		{
			CFG_set(CFG_WLN_WscEncrypType, "8");
			sprintf(mBSSID[0].EncrypType, "%s", "AES");
			mBSSID[0].DefaultKeyID = 2;
			mBSSID[0].SecurityMode = 3;
			sprintf(mBSSID[0].WPAPSK, "%s", wsc_value.WscWPAKey);
			mBSSID[0].WPAPSK[64] = '\0';
		}
		else if (wsc_value.WscEncrypType == 0x000c)
		{
			CFG_set(CFG_WLN_WscEncrypType, "12");
			sprintf(mBSSID[0].EncrypType, "%s", "TKIPAES");
			mBSSID[0].DefaultKeyID = 2;
			mBSSID[0].SecurityMode = 3;
			sprintf(mBSSID[0].WPAPSK, "%s", wsc_value.WscWPAKey);
			mBSSID[0].WPAPSK[64] = '\0';
		}
		else
		{
			CFG_set(CFG_WLN_WscEncrypType, "1");
			sprintf(mBSSID[0].EncrypType, "%s", "NONE");
			mBSSID[0].DefaultKeyID = 1;
			mBSSID[0].SecurityMode = 0;
		}
		
		memset(wsc_key_tmp , 0, 65);
		if (wsc_value.WscEncrypType >= 0x0002)
		{
			sprintf(wsc_key_tmp, "%s", wsc_value.WscWPAKey);
			CFG_set(CFG_WLN_WscNewKey, &wsc_key_tmp[0]);
		}
		mBSSID[0].IEEE8021X = 0;

		CFG_commit(0);

		//save_mbss_value_to_flash(1);
	}
	else if ((temp_config == 1) && (wsc_value.WscConfigured == 1))
	{
		CFG_set(CFG_WLN_WscConfigured, "0");
		g_wsc_configured = 0;

		CFG_commit(0);
	}
#endif

	return;
}

void CGI_get_wlan_ssid_num(http_req *req)
{
	char val[255];  

	val[0] = '\0';

	CFG_get_str(CFG_WLN_BssidNum, val);

	if (val == "")
		WEB_printf(req, "%s", "1");
	else
		WEB_printf(req, "%s", val);

	return;
}

void CGI_get_wlan_wds_phy_mode(http_req *req)
{
	char val[255];  

	val[0] = '\0';

	CFG_get_str(CFG_WLN_WdsPhyMode, val);

	if (val == "")
		WEB_printf(req, "%s", "0");
	else if (strcmp(val, "CCK") == 0)
		WEB_printf(req, "%s", "0");
	else if (strcmp(val, "OFDM") == 0)
		WEB_printf(req, "%s", "1");
	else if (strcmp(val, "HTMIX") == 0)
		WEB_printf(req, "%s", "2");
	else if (strcmp(val, "GREENFIELD") == 0)
		WEB_printf(req, "%s", "3");

	return;
}

void CGI_get_wlan_apcli_include(http_req *req)
{
	struct ifreq ifr;
	int s;

	s = socket(AF_INET, SOCK_DGRAM, 0);
	
	if (s < 0)
	{
		WEB_printf(req, "%s", "0");
		return;
	}
	
	strcpy(ifr.ifr_name, "apcli0");

	if (ioctl(s, SIOCGIFFLAGS, &ifr))
		WEB_printf(req, "%s", "0");
	else
		WEB_printf(req, "%s", "1");

	close(s);
	return;
}

void CGI_get_wlan_ht_sta_associate_list(http_req *req)
{
	int s, idx = 0;
	struct iwreq iwr;
	RT_802_11_MAC_TABLE MacTab;
	struct eth_drv_sc 		*sc;
	cyg_netdevtab_entry_t 	*t;
	int	found = 0;

#ifdef CONFIG_WIRELESS
	memset(&iwr, 0, sizeof(iwr));
	memset(&MacTab, 0, sizeof(RT_802_11_MAC_TABLE));
	//strncpy(iwr.ifr_name, "ra0", IFNAMSIZ);
	iwr.u.data.pointer = (caddr_t) &MacTab;

	for (t = &__NETDEVTAB__[0]; t != &__NETDEVTAB_END__; t++) 
	{
		sc = (struct eth_drv_sc *)t->device_instance;

		if (strcmp(sc->dev_name, "ra0") == 0) 
		{
			found = 1;
			break;
		}
	}

	if (found == 1)
	{
#ifdef CONFIG_AP_SUPPORT	
		if(rt28xx_ap_ioctl(sc, RTPRIV_IOCTL_GET_MAC_TABLE, (caddr_t)&iwr) < 0)
		{
			diag_printf("RTPRIV_IOCTL_GET_MAC_TABLE sock fail!!\n");
			return;	
		}
#endif		
#ifdef CONFIG_STA_SUPPORT	
		if(rt28xx_sta_ioctl(sc, RTPRIV_IOCTL_GET_MAC_TABLE, (caddr_t)&iwr) < 0)
		{
			diag_printf("RTPRIV_IOCTL_GET_MAC_TABLE sock fail!!\n");
			return; 
		}
#endif	

	}
	else
	{
		diag_printf("Can't find ra0!!\n");
		return;	
	}

	for (idx = 0; idx < MacTab.Num; idx++)
	{
		if (MacTab.Entry[idx].TxRate.field.MODE >= 2)
		{
			WEB_printf(req, "<tr style=\"Font-SIZE: 10pt; BACKGROUND: #ffffff\" onClick=\"SelectRow(this, '%02X:%02X:%02X:%02X:%02X:%02X');\"><td align=\"center\" nowrap>",
															MacTab.Entry[idx].Addr[0], MacTab.Entry[idx].Addr[1],
															MacTab.Entry[idx].Addr[2], MacTab.Entry[idx].Addr[3],
															MacTab.Entry[idx].Addr[4], MacTab.Entry[idx].Addr[5]);

			WEB_printf(req, "%02X:%02X:%02X:%02X:%02X:%02X</td>",  MacTab.Entry[idx].Addr[0], MacTab.Entry[idx].Addr[1],
																MacTab.Entry[idx].Addr[2], MacTab.Entry[idx].Addr[3],
																MacTab.Entry[idx].Addr[4], MacTab.Entry[idx].Addr[5]);

			WEB_printf(req, "<td align=\"center\" nowrap>");
			WEB_printf(req, "%d</td>", MacTab.Entry[idx].Aid);
			WEB_printf(req, "<td align=\"center\" nowrap>");
			if ( MacTab.Entry[idx].Psm == 1)
				WEB_printf(req, "YES</td>");
			else
				WEB_printf(req, "NO</td>");
			
			WEB_printf(req, "</tr>");
		}
	}

	return;
#else
	diag_printf("Wireless IF does not init.\n");
	return;
#endif
}

void CGI_get_wlan_ht_ba_ori_sta_info(http_req *req)
{
	int s, tid, idx = 0;
	struct iwreq iwr;
	QUERYBA_TABLE BAT;
	struct eth_drv_sc 		*sc;
	cyg_netdevtab_entry_t 	*t;
	int found = 0;

#ifdef CONFIG_WIRELESS
	memset(&iwr, 0, sizeof(iwr));
	memset(&BAT, 0, sizeof(BAT));
	iwr.u.data.pointer = (caddr_t) &BAT;

	for (t = &__NETDEVTAB__[0]; t != &__NETDEVTAB_END__; t++) 
	{
		sc = (struct eth_drv_sc *)t->device_instance;

		if (strcmp(sc->dev_name, "ra0") == 0) 
		{
			found = 1;
			break;
		}
	}

	if (found == 1)
	{
#ifdef CONFIG_AP_SUPPORT	
		if(rt28xx_ap_ioctl(sc, RTPRIV_IOCTL_QUERY_BATABLE, (caddr_t)&iwr) < 0)
		{
			diag_printf("RTPRIV_IOCTL_QUERY_BATABLE  fail!!!!!\n");
			return;	
		}
#endif	
#ifdef CONFIG_STA_SUPPORT	
		if(rt28xx_sta_ioctl(sc, RTPRIV_IOCTL_QUERY_BATABLE, (caddr_t)&iwr) < 0)
		{
			diag_printf("RTPRIV_IOCTL_QUERY_BATABLE  fail!!!!!\n");
			return; 
		}
#endif
	}
	else
	{
		diag_printf("Can't find ra0!!!!!\n");
		return;	
	}
	
	for (idx = 0; idx < BAT.OriNum; idx++)
	{
		WEB_printf(req, "<tr><td align=\"center\" nowrap>");
		WEB_printf(req, "%02X:%02X:%02X:%02X:%02X:%02X</td>",  BAT.BAOriEntry[idx].MACAddr[0], BAT.BAOriEntry[idx].MACAddr[1],
															BAT.BAOriEntry[idx].MACAddr[2], BAT.BAOriEntry[idx].MACAddr[3],
															BAT.BAOriEntry[idx].MACAddr[4], BAT.BAOriEntry[idx].MACAddr[5]);
		for (tid = 0; tid < 8; tid++)
		{
			WEB_printf(req, "<td align=\"center\" nowrap>");
			if (BAT.BAOriEntry[idx].BufSize[tid] == 0)
			WEB_printf(req, "-</td>");
			else
				WEB_printf(req, "%d</td>", BAT.BAOriEntry[idx].BufSize[tid]);
		}
		WEB_printf(req, "</tr>");
	}

	return;
#else
	diag_printf("Wireless IF does not init.\n");
	return;
#endif
}

void CGI_get_wlan_ht_ba_rec_sta_info(http_req *req)
{
	int s, tid, idx = 0;
	struct iwreq iwr;
	QUERYBA_TABLE BAT;
	struct eth_drv_sc 		*sc;
	cyg_netdevtab_entry_t 	*t;
	int found = 0;

#ifdef CONFIG_WIRELESS
	memset(&iwr, 0, sizeof(iwr));
	memset(&BAT, 0, sizeof(BAT));
	iwr.u.data.pointer = (caddr_t) &BAT;

	for (t = &__NETDEVTAB__[0]; t != &__NETDEVTAB_END__; t++) 
	{
		sc = (struct eth_drv_sc *)t->device_instance;

		if (strcmp(sc->dev_name, "ra0") == 0) 
		{
			found = 1;
			break;
		}
	}

	if (found == 1)
	{
#ifdef CONFIG_AP_SUPPORT	
		if(rt28xx_ap_ioctl(sc, RTPRIV_IOCTL_QUERY_BATABLE, (caddr_t)&iwr) < 0)
		{
			diag_printf("RTPRIV_IOCTL_QUERY_BATABLE  fail!!!!!\n");
			return;	
		}
#endif	
#ifdef CONFIG_STA_SUPPORT	
		if(rt28xx_sta_ioctl(sc, RTPRIV_IOCTL_QUERY_BATABLE, (caddr_t)&iwr) < 0)
		{
			diag_printf("RTPRIV_IOCTL_QUERY_BATABLE  fail!!!!!\n");
			return; 
		}
#endif	

	}
	else
	{
		diag_printf("Can't find ra0!!!!!\n");
		return;	
	}

	for (idx = 0; idx < BAT.RecNum; idx++)
	{
		WEB_printf(req, "<tr><td align=\"center\" nowrap>");
		WEB_printf(req, "%02X:%02X:%02X:%02X:%02X:%02X</td>",  BAT.BARecEntry[idx].MACAddr[0], BAT.BARecEntry[idx].MACAddr[1],
															BAT.BARecEntry[idx].MACAddr[2], BAT.BARecEntry[idx].MACAddr[3],
															BAT.BARecEntry[idx].MACAddr[4], BAT.BARecEntry[idx].MACAddr[5]);
		for (tid = 0; tid < 8; tid++)
		{
			WEB_printf(req, "<td align=\"center\" nowrap>");
			if (BAT.BARecEntry[idx].BufSize[tid] == 0)
				WEB_printf(req, "-</td>");
			else
				WEB_printf(req, "%d</td>", BAT.BARecEntry[idx].BufSize[tid]);
		}
		WEB_printf(req, "</tr>");
	}

	return;
#else
	diag_printf("Wireless IF does not init.\n");
	return;
#endif
}

void CGI_get_wlan_wsc_use_proxy(http_req *req)
{
	char val[255];  

	val[0] = '\0';

	CFG_get_str(CFG_WLN_WscConfMode, val);

	if (val == "")
		WEB_printf(req, "%s", "0");
	else
	{
		if ((strcmp(val, "2") == 0) || (strcmp(val, "3") == 0) || (strcmp(val, "6") == 0) || (strcmp(val, "7") == 0))
			WEB_printf(req, "%s", "1");
		else
			WEB_printf(req, "%s", "0");
	}

	return;
}

void CGI_get_wlan_wsc_use_internal_reg(http_req *req)
{
	char val[255];  

	val[0] = '\0';

	CFG_get_str(CFG_WLN_WscConfMode, val);

	if (val == "")
		WEB_printf(req, "%s", "0");
	else
	{
		if ((strcmp(val, "4") == 0) || (strcmp(val, "5") == 0) || (strcmp(val, "6") == 0) || (strcmp(val, "7") == 0))
			WEB_printf(req, "%s", "1");
		else
			WEB_printf(req, "%s", "0");
	}

	return;
}

void CGI_get_wlan_wsc_pin_code(http_req *req)
{
	struct iwreq iwr;
	unsigned long WscPinCode = 0;
	
#ifdef CONFIG_WIRELESS
	memset(&iwr, 0, sizeof(iwr));
	//strncpy(iwr.ifr_name, "ra0", IFNAMSIZ);
	iwr.u.data.pointer = (caddr_t) &WscPinCode;
	iwr.u.data.flags = RT_OID_WSC_PIN_CODE;

	struct eth_drv_sc 		*sc;
	cyg_netdevtab_entry_t 	*t;
	int	found = 0;

	for (t = &__NETDEVTAB__[0]; t != &__NETDEVTAB_END__; t++) 
	{
		sc = (struct eth_drv_sc *)t->device_instance;

		if (strcmp(sc->dev_name, "ra0") == 0) 
		{
			found = 1;
			break;
		}
	}

	if (found == 1)
	{
#ifdef CONFIG_AP_SUPPORT	
		if(rt28xx_ap_ioctl(sc, RT_PRIV_IOCTL, (caddr_t)&iwr) < 0)
		{
			diag_printf("RT_PRIV_IOCTL sock fail!!\n");
			WEB_printf(req, "%s", "00000000");
			return;	
		}
#endif	
#ifdef CONFIG_STA_SUPPORT	
		if(rt28xx_sta_ioctl(sc, RT_PRIV_IOCTL, (caddr_t)&iwr) < 0)
		{
			diag_printf("RT_PRIV_IOCTL sock fail!!\n");
			WEB_printf(req, "%s", "00000000");
			return; 
		}
#endif

	}
	else
	{
		diag_printf("Can't find ra0!!\n");
		WEB_printf(req, "%s", "00000000");
		return;	
	}

	WEB_printf(req, "%08d", (int)WscPinCode);

	return;
#else
	diag_printf("Wireless IF does not init.\n");
	return;
#endif
}

void CGI_get_wlan_wsc_uuid(http_req *req)
{
	struct iwreq	iwr;
	unsigned char	Wsc_Uuid_Str[37];
	struct eth_drv_sc 		*sc;
	cyg_netdevtab_entry_t 	*t;
	int	found = 0;

#ifdef CONFIG_WIRELESS
	memset(Wsc_Uuid_Str, 0, 37);
	memset(&iwr, 0, sizeof(iwr));
	
	//strncpy(iwr.ifr_name, "ra0", IFNAMSIZ);
	iwr.u.data.pointer = (caddr_t) &Wsc_Uuid_Str;
	iwr.u.data.flags = RT_OID_WSC_UUID;

	for (t = &__NETDEVTAB__[0]; t != &__NETDEVTAB_END__; t++) 
	{
		sc = (struct eth_drv_sc *)t->device_instance;

		if (strcmp(sc->dev_name, "ra0") == 0) 
		{
			found = 1;
			break;
		}
	}

	if (found == 1)
	{
#ifdef CONFIG_AP_SUPPORT	
		if(rt28xx_ap_ioctl(sc, RT_PRIV_IOCTL, (caddr_t)&iwr) < 0)
		{
			diag_printf("RT_PRIV_IOCTL sock fail!!\n");
			WEB_printf(req, "%s", "");
			return;	
		}
#endif	
#ifdef CONFIG_STA_SUPPORT	
		if(rt28xx_sta_ioctl(sc, RT_PRIV_IOCTL, (caddr_t)&iwr) < 0)
		{
			diag_printf("RT_PRIV_IOCTL sock fail!!\n");
			WEB_printf(req, "%s", "");
			return; 
		}
#endif

	}
	else
	{
		diag_printf("Can't find ra0!!\n");
		WEB_printf(req, "%s", "");
		return;	
	}

	WEB_printf(req, "%s", Wsc_Uuid_Str);

	return;
#else
	diag_printf("Wireless IF does not init.\n");
	return;
#endif
}

void CGI_get_wlan_wsc_dev_pin_code(http_req *req)
{
	struct iwreq iwr;
	struct eth_drv_sc 		*sc;
	cyg_netdevtab_entry_t 	*t;
	char val[255];  
	unsigned long WscPinCode = 0;
	int	found = 0;
	
	val[0] = '\0';

#ifdef CONFIG_WIRELESS
	memset(&iwr, 0, sizeof(iwr));
	//strncpy(iwr.ifr_name, "ra0", IFNAMSIZ);
	iwr.u.data.pointer = (caddr_t) &WscPinCode;
	iwr.u.data.flags = RT_OID_WSC_PIN_CODE;

	for (t = &__NETDEVTAB__[0]; t != &__NETDEVTAB_END__; t++) 
	{
		sc = (struct eth_drv_sc *)t->device_instance;

		if (strcmp(sc->dev_name, "ra0") == 0) 
		{
			found = 1;
			break;
		}
	}

	if (found == 1)
	{
#ifdef CONFIG_AP_SUPPORT	
		if(rt28xx_ap_ioctl(sc, RT_PRIV_IOCTL, (caddr_t)&iwr) < 0)
		{
			diag_printf("RT_PRIV_IOCTL sock fail!!\n");
			WEB_printf(req, "%s", "00000000");
			return;	
		}
#endif		
#ifdef CONFIG_STA_SUPPORT	
		if(rt28xx_sta_ioctl(sc, RT_PRIV_IOCTL, (caddr_t)&iwr) < 0)
		{
			diag_printf("RT_PRIV_IOCTL sock fail!!\n");
			WEB_printf(req, "%s", "00000000");
			return; 
		}
#endif	

	}
	else
	{
		diag_printf("Can't find ra0!!\n");
		WEB_printf(req, "%s", "00000000");
		return;	
	}

	CFG_get_str(CFG_WLN_WscPinCode, val);

	if ( (strcmp(val, "0") == 0) || (strcmp(val, "") == 0))
		WEB_printf(req, "%08d", (int)WscPinCode);  
	else
		WEB_printf(req, "%s", val); 

	return;
#else
	diag_printf("Wireless IF does not init.\n");
	return;
#endif
}

void CGI_get_wlan_wsc_current_status(http_req *req)
{
	struct iwreq iwr;
	int WscStatus = 0; 
	struct eth_drv_sc 		*sc;
	cyg_netdevtab_entry_t 	*t;
	int	found = 0;

#ifdef CONFIG_WIRELESS
	memset(&iwr, 0, sizeof(iwr));
	//strncpy(iwr.ifr_name, "ra0", IFNAMSIZ);
	iwr.u.data.pointer = (caddr_t) &WscStatus;
	iwr.u.data.flags = RT_OID_WSC_QUERY_STATUS;

	for (t = &__NETDEVTAB__[0]; t != &__NETDEVTAB_END__; t++) 
	{
		sc = (struct eth_drv_sc *)t->device_instance;

		if (strcmp(sc->dev_name, "ra0") == 0) 
		{
			found = 1;
			break;
		}
	}

	if (found == 1)
	{
#ifdef CONFIG_AP_SUPPORT	
		if(rt28xx_ap_ioctl(sc, RT_PRIV_IOCTL, (caddr_t)&iwr) < 0)
		{
			diag_printf("RT_PRIV_IOCTL sock fail!!!!!\n");
			WEB_printf(req, "%d", WscStatus);
			return;	
		}
#endif	
#ifdef CONFIG_STA_SUPPORT	
		if(rt28xx_sta_ioctl(sc, RT_PRIV_IOCTL, (caddr_t)&iwr) < 0)
		{
			diag_printf("RT_PRIV_IOCTL sock fail!!!!!\n");
			WEB_printf(req, "%d", WscStatus);
			return; 
		}
#endif	

	}
	else
	{
		diag_printf("Can't find ra0!!!!!\n");
		WEB_printf(req, "%d", 0);
		return;	
	}

	if (WscStatus == STATUS_WSC_FAIL)
	{
		memset(&iwr, 0, sizeof(iwr));
		//strncpy(iwr.ifr_name, "ra0", IFNAMSIZ);
		iwr.u.data.pointer = (caddr_t) &WscStatus;
		iwr.u.data.flags = RT_OID_WSC_QUERY_STATUS; 
#ifdef CONFIG_AP_SUPPORT 
		if(rt28xx_ap_ioctl(sc, RT_PRIV_IOCTL, (caddr_t)&iwr) < 0)
		{
			diag_printf("RT_PRIV_IOCTL sock fail!!!!!\n");
			WEB_printf(req, "%d", WscStatus);
			return;	
		} 
#endif		
#ifdef CONFIG_STA_SUPPORT 
		if(rt28xx_sta_ioctl(sc, RT_PRIV_IOCTL, (caddr_t)&iwr) < 0)
		{
			diag_printf("RT_PRIV_IOCTL sock fail!!!!!\n");
			WEB_printf(req, "%d", WscStatus);
			return; 
		} 
#endif	

	}

	WEB_printf(req, "%d", WscStatus);

	return;
#else
	diag_printf("Wireless IF does not init.\n");
	return;
#endif
}

void CGI_get_wlan_wsc_encr_type(http_req *req)
{
}

void CGI_get_wlan_wsc_auth_mode(http_req *req)
{
}

void CGI_get_wlan_wsc_ssid(http_req *req)
{
	char val[255];  

	val[0]='\0'; 

	CFG_get_str(CFG_WLN_WscSSID, val);

	if (val == "")
		WEB_printf(req, "%s", "WscNewAP");
	else
		WEB_printf(req, "%s", val);

	return;
}

void CGI_get_wlan_wsc_pass_phrase(http_req *req)
{ 	
	char val[255];  

	val[0] = '\0'; 

	CFG_get_str(CFG_WLN_WscNewKey, val);

	if (val == "")
		WEB_printf(req, "%s", "");
	else
		WEB_printf(req, "%s", val);

	return;
}

void CGI_get_wlan_wps_process_status(http_req *req)
{ 
	struct iwreq iwr;
	int WscStatus = 0;
	int during=0;
	time_t now_time; 
	struct eth_drv_sc 		*sc;
	cyg_netdevtab_entry_t 	*t;
	int	found = 0;

#ifdef CONFIG_WIRELESS
	memset(&iwr, 0, sizeof(iwr));
	//rncpy(iwr.ifr_name, "ra0", IFNAMSIZ);
	iwr.u.data.pointer = (caddr_t) &WscStatus;
	iwr.u.data.flags = RT_OID_WSC_QUERY_STATUS; 

	for (t = &__NETDEVTAB__[0]; t != &__NETDEVTAB_END__; t++) 
	{
		sc = (struct eth_drv_sc *)t->device_instance;

		if (strcmp(sc->dev_name, "ra0") == 0) 
		{
			found = 1;
			break;
		}
	}

	if (found == 1)
	{
#ifdef CONFIG_AP_SUPPORT	
		if(rt28xx_ap_ioctl(sc, RT_PRIV_IOCTL, (caddr_t)&iwr) < 0)
		{
			diag_printf("RT_PRIV_IOCTL sock fail!!!!!\n");
			WEB_printf(req, "%d", 0);
			return;	
		}
#endif	
#ifdef CONFIG_STA_SUPPORT	
		if(rt28xx_sta_ioctl(sc, RT_PRIV_IOCTL, (caddr_t)&iwr) < 0)
		{
			diag_printf("RT_PRIV_IOCTL sock fail!!!!!\n");
			WEB_printf(req, "%d", 0);
			return; 
		}
#endif	

	}
	else
	{
		diag_printf("Can't find ra0!!!!!\n");
		WEB_printf(req, "%d", WscStatus);
		return;	
	} 

	time(&now_time);
	during = now_time - wps_status_start_time;

	switch (WscStatus)
	{
		case STATUS_WSC_NOTUSED:
			WEB_printf(req, "%s", "WSC NOT USED");
			break;
		case STATUS_WSC_LINK_UP:
			WEB_printf(req, "%s", "WPS AP already Trigger");
			wps_status_flag = 0;
			break;
		case STATUS_WSC_EAPOL_START_SENT:
			WEB_printf(req, "%s", "Sending EAPOL-Start");
			break;
		case STATUS_WSC_EAP_REQ_ID_SENT:
			WEB_printf(req, "%s", "Sending EAP-Rsp(ID)");
			break; 
		//Enrollee
		case STATUS_WSC_EAP_M1_SENT:
			WEB_printf(req, "%s", "Sending M1");
			break;
		case STATUS_WSC_EAP_M2_RECEIVED:
			WEB_printf(req, "%s", "Received M2");
			break;
		case STATUS_WSC_EAP_M2D_RECEIVED:
			WEB_printf(req, "%s", "Received M2D");
			break;
		case STATUS_WSC_EAP_M3_SENT:
			WEB_printf(req, "%s", "Sending M3>");
			break;
		case STATUS_WSC_EAP_M4_RECEIVED:
			WEB_printf(req, "%s", "Received M4");
			break;
		case STATUS_WSC_EAP_M5_SENT:
			WEB_printf(req, "%s", "Sending M5");
			break;
		case STATUS_WSC_EAP_M6_RECEIVED:
			WEB_printf(req, "%s", "Received M6");
			break;
		case STATUS_WSC_EAP_M7_SENT:
			WEB_printf(req, "%s", "Sending M7");
			break;
		case STATUS_WSC_EAP_M8_RECEIVED:
			WEB_printf(req, "%s", "Received M8");
			break; 
		//Registrar
		case STATUS_WSC_EAP_M1_RECEIVED:
			WEB_printf(req, "%s", "Received M1");
			break;
		case STATUS_WSC_EAP_M2_SENT:	
			WEB_printf(req, "%s", "Sending M2");
			break;
		case STATUS_WSC_EAP_M3_RECEIVED:
			WEB_printf(req, "%s", "Received M3");
			break;
		case STATUS_WSC_EAP_M4_SENT:
			WEB_printf(req, "%s", "Sending M4");
			break;
		case STATUS_WSC_EAP_M5_RECEIVED:
			WEB_printf(req, "%s", "Received M5");
			break;
		case STATUS_WSC_EAP_M6_SENT:
			WEB_printf(req, "%s", "Sending M6");
			break;
		case STATUS_WSC_EAP_M7_RECEIVED:
			WEB_printf(req, "%s", "Received M7");
			break;
		case STATUS_WSC_EAP_M8_SENT:
			WEB_printf(req, "%s", "Sending M8");
			break;
		case STATUS_WSC_EAP_RSP_DONE_SENT:
			WEB_printf(req, "%s", "Sending EAP Response (Done)");
			break;
		case STATUS_WSC_CONFIGURED:
			WEB_printf(req, "%s", "Configured");
			break;
		case STATUS_WSC_IDLE:
			if (during >= 119)
			{
				if (wps_status_flag == 0)
				{
					WEB_printf(req, "WPS 2 Mins Timeout !! <br>");
				}

				WEB_printf(req, "<input type=\"button\" value=\"Close Window\" onClick=\"window.close()\">");
			}
			else
				WEB_printf(req, "WPS IDLE!");
			break;
		case STATUS_WSC_FAIL:	
			WEB_printf(req, "WPS FAIL!");
			wps_status_flag = 1;
			break;
		default:
			WEB_printf(req, "%s", "No Suitable message");
			break;
	} 

	return;
#else
	diag_printf("Wireless IF does not init.\n");
	return;
#endif
}

void ConverterStringToDisplay(char *str)
{
	int  len, i;
	char buffer[193];
	char *pOut;

	memset(buffer,0,193);
	len = strlen(str);
	pOut = &buffer[0];

	for (i = 0; i < len; i++)
	{
		/* check special character */

		switch (str[i])
		{
			case '&':
				strcpy (pOut, "&amp;");
				pOut += 5;
				break;

			case '<': 
				strcpy (pOut, "&lt;");
				pOut += 4;
				break;

			case '>': 
				strcpy (pOut, "&gt;");
				pOut += 4;
				break;

			case '"':
				strcpy (pOut, "&quot;");
				pOut += 6;
				break;

			//case ' ':
				//strcpy (pOut, "&nbsp;");
				//pOut += 6;
				//break;

			default:
				if (str[i] <= 31)
				{
					//Device Control Characters
					sprintf(pOut, "&#%02d;", str[i]);
					pOut += 5;
				}
				else if ((str[i]==39) || (str[i]==47) || (str[i]==59) || (str[i]==92))
				{
					// ' / ; (backslash)
					sprintf(pOut, "&#%02d;", str[i]);
					pOut += 5;
				}
				else if (str[i] >= 127)
				{
					//Device Control Characters
					sprintf(pOut, "&#%03d;", str[i]);
					pOut += 6;
				}
				else
				{
					*pOut = str[i];
					pOut++;
				}
				break;
		}
    }

	*pOut = '\0';
	strcpy(str, buffer);

	return;
}

void ConverterStringToDisplay2(char *str)
{
	int  len, i;
	char buffer[193];
	char *pOut;

	memset(buffer,0,193);
	len = strlen(str);
	pOut = &buffer[0];

	for (i = 0; i < len; i++)
	{
		/* check special character */

		switch (str[i])
		{
			case '&':
				strcpy (pOut, "&amp;");
				pOut += 5;
				break;

			case '<':
				strcpy (pOut, "&lt;");
				pOut += 4;
				break;

			case '>':
				strcpy (pOut, "&gt;");
				pOut += 4;
				break;

			case '"':
				strcpy (pOut, "&quot;");
				pOut += 6;
				break;

			case ' ':
				strcpy (pOut, "&nbsp;");
				pOut += 6;
				break;

			default:
				if (str[i] <= 31)
				{
					//Device Control Characters
					sprintf(pOut, "&#%02d;", str[i]);
					pOut += 5;
				}
				else if ((str[i]==39) || (str[i]==47) || (str[i]==59) || (str[i]==92))
				{
					// ' / ; (backslash)
					sprintf(pOut, "&#%02d;", str[i]);
					pOut += 5;
				}
				else if (str[i] >= 127)
				{
					//Device Control Characters
					sprintf(pOut, "&#%03d;", str[i]);
					pOut += 6;
				}
				else
				{
					*pOut = str[i];
					pOut++;
				}
				break;
		}
    }

	*pOut = '\0';
	strcpy(str, buffer);

	return;
}

void CGI_get_wlan_mainssid_for_overview(http_req *req)
{
	char val[255];  

	val[0] = '\0';
	
	CFG_get_str(CFG_WLN_SSID1, val);

	if (val == "")
		WEB_printf(req, "%s", "");
	else
		WEB_printf(req, "%s", val);

	return;
}

void CGI_get_wlan_multissid1_for_overview(http_req *req)
{
	char val[255];  

	val[0] = '\0';
	
	CFG_get_str(CFG_WLN_SSID2, val);

	if (val == "")
		WEB_printf(req, "%s", "");
	else
		WEB_printf(req, "%s", val);

	return;
}

void CGI_get_wlan_multissid2_for_overview(http_req *req)
{
	char val[255];  

	val[0] = '\0';
	
	CFG_get_str(CFG_WLN_SSID3, val);

	if (val == "")
		WEB_printf(req, "%s", "");
	else
		WEB_printf(req, "%s", val);

	return;
}

void CGI_get_wlan_multissid3_for_overview(http_req *req)
{	
	char val[255];  

	val[0] = '\0';
	
	CFG_get_str(CFG_WLN_SSID4, val);

	if (val == "")
		WEB_printf(req, "%s", "");
	else
		WEB_printf(req, "%s", val);

	return;
}

void CGI_get_wlan_driver_version(http_req *req)
{
	unsigned char version_number[16] = {0};

	if (OidQueryInformation(RT_OID_VERSION_INFO, "ra0", &version_number, sizeof(unsigned char)*16) < 0)
	{
		diag_printf("Query RT_OID_VERSION_INFO has error!!!!!\n");
		WEB_printf(req, "Driver not found");
		return;
	}

	WEB_printf(req, "%s", version_number);
	return;
}

void CGI_get_wlan_rc_type(http_req *req)
{
	unsigned char rc_type = -1;

	if (OidQueryInformation(OID_802_11_NETWORK_TYPES_SUPPORTED, "ra0", &rc_type, sizeof(unsigned char)) < 0)
	{
		diag_printf("Query OID_802_11_NETWORK_TYPES_SUPPORTED has error!!!!!\n");
		WEB_printf(req, "Unknow type");
		return;
	}

	if (((int)rc_type == RFIC_2820) || ((int)rc_type == RFIC_2720) 
		|| ((int)rc_type == RFIC_3020) || ((int)rc_type == RFIC_2020)
		|| ((int)rc_type == RFIC_3021) || ((int)rc_type == RFIC_3022)
		|| ((int)rc_type == RFIC_3053) || ((int)rc_type == RFIC_3853))
	{
		WEB_printf(req, "%s", "2.4G Single Band");
	}
	else if (((int)rc_type == RFIC_2850) || ((int)rc_type == RFIC_2750) 
		|| ((int)rc_type == RFIC_3052) || ((int)rc_type == RFIC_2853)
		|| ((int)rc_type == RFIC_3053) || ((int)rc_type == RFIC_3853))
	{
		WEB_printf(req, "%s", "2.4G/5G Dual Band");
	}
	else
	{
		//WEB_printf(req, "%s", "Unknow Type");
		WEB_printf(req, "%s", "2.4G Single Band");
	}

	return;
}

void CGI_get_wlan_current_wireless_mode(http_req *req)
{
	char val[255];  	
	int  w_mode = 2561;

	val[0] = '\0';

	CFG_get_str(CFG_WLN_ModuleName, val);

	if (strcmp(val, "RT2860") == 0 || strcmp(val, "RT2870") == 0)  
		w_mode = 2860;
	else if (strcmp(val, "RT2561") == 0)
		w_mode = 2561;	
	else if (strcmp(val, "RT3090") == 0)
		w_mode = 3090;
	else if (strcmp(val, "RT3070") == 0)
		w_mode = 3070;
	else if (strcmp(val, "RT2070") == 0)
		w_mode = 2070;
	
	CFG_get_str(CFG_WLN_WirelessMode, val);

	if (val == "")
	{
		WEB_printf(req, "%s", "11b/g WiFi");
		return;
	}

	if (strcmp(val, "0") == 0)
	{
		WEB_printf(req, "%s", "11b/g WiFi");
	}
	else if (strcmp(val, "5") == 0)
	{
		WEB_printf(req, "%s", "11b/g Performance");
	}
	else if (strcmp(val, "1") == 0)
	{
		WEB_printf(req, "%s", "11b");
	}
	else if (strcmp(val, "2") == 0)
	{
		if (w_mode == 2860)
			WEB_printf(req, "%s", "11a");
		else
			WEB_printf(req, "%s", "11g Only");
	}
	else if (strcmp(val, "3") == 0)
		WEB_printf(req, "%s", "11a");
	else if (strcmp(val, "4") == 0)
		WEB_printf(req, "%s", "11g Only");
	else if (strcmp(val, "8") == 0)
		WEB_printf(req, "%s", "11a/n Mixed");
	else if (strcmp(val, "9") == 0)
		WEB_printf(req, "%s", "11b/g/n Mixed");
	else
		WEB_printf(req, "%s", "11b/g WiFi");

	return;
}

void CGI_get_wlan_current_channel(http_req *req)
{
	int  channel_index = 0;
	int  module_name = 2561;
	char val[255];  	

	val[0] = '\0';

	CFG_get_str(CFG_WLN_ModuleName, val);

	if (strcmp(val, "RT2860") == 0 || strcmp(val, "RT2870") == 0 )
		module_name = 2860;
	else if (strcmp(val, "RT3090") == 0)
		module_name = 3090;
	else if (strcmp(val, "RT3070") == 0)
		module_name = 3070;
	else if (strcmp(val, "RT2070") == 0)
		module_name = 2070;
	else
		module_name = 2561;

	CFG_get_str(CFG_WLN_AutoChannelSelect, val);

	if ((strcmp(val, "1") == 0) || ((strcmp(val, "2") == 0)))
	{
		WEB_printf(req, "%s", "Auto Select");
		return;
	}

	memset(val, 0, 255);
	CFG_get_str(CFG_WLN_WirelessMode, val);

	if (module_name == 2561)
	{
		if (strcmp(val, "3") == 0)
		{
			memset(val, 0, 255);
			CFG_get_str(CFG_WLN_Channel, val);
			channel_index = atoi(val);
			WEB_printf(req, "%d MHz(Channel %d)", 5000 + (5*channel_index), channel_index);
		}
		else
		{
			memset(val, 0, 255);
			CFG_get_str(CFG_WLN_Channel, val);

			if (val == "")
			{
				WEB_printf(req, "2452MHz (Channel %d)", 9);
				return;
			}

			channel_index = atoi(val);
			if (channel_index == 14)
				WEB_printf(req, "2484 MHz(Channel %d)", channel_index);
			else
				WEB_printf(req, "%d MHz(Channel %d)", 2407 + (5*channel_index), channel_index);
		}
	}
	else
	{
		if ((strcmp(val, "2") == 0) || (strcmp(val, "8") == 0))
		{
			memset(val, 0, 255);
			CFG_get_str(CFG_WLN_Channel, val);
			channel_index = atoi(val);
			WEB_printf(req, "%d MHz(Channel %d)", 5000 + (5*channel_index), channel_index);
		}
		else
		{
			memset(val, 0, 255);
			CFG_get_str(CFG_WLN_Channel, val);

			if (val == "")
			{
				WEB_printf(req, "2452MHz (Channel %d)", 9);
				return;
			}

			channel_index = atoi(val);
			if (channel_index == 14)
				WEB_printf(req, "2484 MHz(Channel %d)", channel_index);
			else
				WEB_printf(req, "%d MHz(Channel %d)", 2407 + (5*channel_index), channel_index);
		}
	}

	return;
}

void CGI_get_wlan_current_broadcast_ssid(http_req *req)
{	
	char val[255];  
	char	*tok = NULL;
	int HideSSIDTemp;

	val[0] = '\0';
	
	CFG_get_str(CFG_WLN_HideSSID, val);

	if (val == "")
	{
		WEB_printf(req, "%s", "");
		return;
	}

	tok = strtok(val,";");
	if (tok)
	HideSSIDTemp = atoi(tok);
	else
	{
		diag_printf("%s :%d  tok =NULL\n",__FUNCTION__,__LINE__);
		HideSSIDTemp=0;
	}
	
	if (HideSSIDTemp == 0)
		WEB_printf(req, "%s", "Enable");
	else if (HideSSIDTemp == 1)
		WEB_printf(req, "%s", "Disable");
		
	return;
}

void CGI_get_wlan_apclient_bssid(http_req *req)
{
	char val[255]={0};

	val[0] = '\0';
	
	CFG_get_str(CFG_WLN_ApCliBssid, val);
	
	WEB_printf( req, "%s",val );
	
	if (val == "")
		WEB_printf(req, "%s", "");
	else
		WEB_printf(req, "%s", val);

	return;
}

void CGI_get_wlan_apclient_auth(http_req *req)
{
	char val[255]={0};

	val[0] = '\0';
	
	CFG_get_str(CFG_WLN_ApCliAuthMode, val);
	
	WEB_printf( req, "%s",val );

	if (val == "")
		WEB_printf(req, "%s", "OPEN");
	else
		WEB_printf(req, "%s", val);

	return;
}

void CGI_get_wlan_apclient_encryp_type(http_req *req)
{
	char val[255];  

	val[0] = '\0';
	
	CFG_get_str(CFG_WLN_ApCliEncrypType, val);
	
	WEB_printf( req, "%s",val );

	if (val == "")
		WEB_printf(req, "%s", "NONE");
	else
		WEB_printf(req, "%s", val);

	return;
}

void CGI_get_wlan_apclient_wep_key_type(http_req *req)
{
	char val[255];  

	val[0]='\0';
	
	CFG_get_str(CFG_WLN_ApCliKey1Type, val);
	
	WEB_printf( req, "%s",val );
	
	if (val == "")
		WEB_printf(req, "%s", "0");
	else
		WEB_printf(req, "%s", val);

	return;
}

void CGI_get_wlan_apclient_wep_key1(http_req *req)
{
	char val[255];  

	val[0] = '\0';
	
	CFG_get_str(CFG_WLN_ApCliKey1Str, val);
	
	WEB_printf( req, "%s",val );
	
	if (val == "")
		WEB_printf(req, "%s", "");
	else
		WEB_printf(req, "%s", val);

	return;
}

void CGI_get_wlan_apclient_wep_key2(http_req *req)
{
	char val[255];  

	val[0] = '\0';
	
	CFG_get_str(CFG_WLN_ApCliKey2Str, val);
	
	WEB_printf( req, "%s",val );
	
	if (val == "")
		WEB_printf(req, "%s", "");
	else
		WEB_printf(req, "%s", val);

	return;
}

void CGI_get_wlan_apclient_wep_key3(http_req *req)
{
	char val[255];  

	val[0] = '\0';
	
	CFG_get_str(CFG_WLN_ApCliKey3Str, val);
	
	WEB_printf( req, "%s",val );
	
	if (val == "")
		WEB_printf(req, "%s", "");
	else
		WEB_printf(req, "%s", val);

	return;
}

void CGI_get_wlan_apclient_wep_key4(http_req *req)
{
	char val[255];  

	val[0] = '\0';
	
	CFG_get_str(CFG_WLN_ApCliKey4Str, val);
	
	WEB_printf( req, "%s",val );
	
	if (val == "")
		WEB_printf(req, "%s", "");
	else
		WEB_printf(req, "%s", val);

	return;
}

void CGI_get_wlan_apclient_default_key(http_req *req)
{
	char val[255];  

	val[0] = '\0';
	
	CFG_get_str(CFG_WLN_ApCliDefaultKeyID, val);
	
	WEB_printf( req, "%s",val );
	
	if (val == "")
		WEB_printf(req, "%s", "1");
	else
		WEB_printf(req, "%s", val);

	return;
}

void CGI_get_wlan_apclient_wpapsk(http_req *req)
{
	char val[255];  

	val[0] = '\0';
	
	CFG_get_str(CFG_WLN_ApCliWPAPSK, val);
	
	WEB_printf( req, "%s",val );
	
	if (val == "")
		WEB_printf(req, "%s", "");
	else
		WEB_printf(req, "%s", val);

	return;
}

void CGI_get_wlan_apclient_ssid(http_req *req)
{
	char val[255];  
	char str_buffer[193] = {0};

	val[0] = '\0';
	
	CFG_get_str(CFG_WLN_ApCliSsid, val);
	
	if (val == "")
		WEB_printf(req, "%s", "RalinkAPClient");
	else
		WEB_printf(req, "%s", val);

	return;
}

void CGI_get_wlan_wan_connection_mode(http_req *req)
{
	char val[255];  

	val[0] = '\0';
	
	CFG_get_str(CFG_WLN_wanConnectionMode, val);

	if (val == "")
		WEB_printf(req, "%s", "STATIC");
	else
		WEB_printf(req, "%s", val);

	return;
}

void CGI_get_wlan_station_associate_list(http_req *req)
{
	int s, idx = 0;
	struct iwreq iwr;
	RT_802_11_MAC_TABLE MacTab;
#if 0
	char *cck_mode[8] = {"1", "2", "5.5", "11", "1", "2", "5.5", "11"};
	char *ofdm_mode[8] = {"6", "9", "12", "18", "24", "36", "48", "54"};
	char *ht_mode[80]={"6.5" ,"13.0" ,"19.5" ,"26.0" ,"39.0" ,"52.0" ,"58.5" ,"65.0" ,"78" ,"N/A" , // BW=20, GI=800(long)
						"7.2" ,"14.4" ,"21.7" ,"28.9" ,"43.3" ,"57.8" ,"65.0" ,"72.2" ,"86.7" ,"N/A" , // BW=20, GI=400(short)
						"13.5" ,"27.0" ,"40.5" ,"54.0" ,"81.0" ,"108.0" ,"121.5" ,"135.0" ,"162" ,"180"  , // BW=40, GI=800(long)
						"15.0" ,"30.0" ,"45.0" ,"60.0" ,"90.0" ,"120.0" ,"135.0" ,"150.0" ,"180.0" ,"200.0" , // BW=40, GI=400(short)
						"29.3" ,"58.5" ,"87.8" ,"117" ,"175.5" ,"234" ,"263.3" ,"292.5" ,"351" ,"390"  , // BW=80, GI=800(long)
						"32.5" ,"65" ,"97.5" ,"130" ,"195" ,"260" ,"292.5" ,"325" ,"390" ,"433.3" , // BW=80, GI=400(short)
						"58.5" ,"117" ,"175.5" ,"234" ,"351" ,"468" ,"526.5" ,"585" ,"702" ,"780"  , // BW=160, GI=800(long)
						"65" ,"130" ,"195" ,"260" ,"390" ,"520" ,"585" ,"650" ,"780" ,"866.7"  // BW=160, GI=400(short)
						};
#endif
	int during=0;
	time_t now_time; 
	struct eth_drv_sc		*sc;
	cyg_netdevtab_entry_t	*t;
	int found = 0;
	unsigned long TXRate;

#ifdef CONFIG_WIRELESS	

	memset(&iwr, 0, sizeof(iwr));
	memset(&MacTab, 0, sizeof(RT_802_11_MAC_TABLE));
	//srncpy(iwr.ifr_name, "ra0", IFNAMSIZ);
	iwr.u.data.pointer = (caddr_t) &MacTab;

	for (t = &__NETDEVTAB__[0]; t != &__NETDEVTAB_END__; t++) 
	{
		sc = (struct eth_drv_sc *)t->device_instance;

		if (strcmp(sc->dev_name, "ra0") == 0) 
		{
			found = 1;
			break;
		}
	}

	if (found == 1)
	{
#ifdef CONFIG_AP_SUPPORT	
		if(rt28xx_ap_ioctl(sc, RTPRIV_IOCTL_GET_MAC_TABLE, (caddr_t)&iwr) < 0)
		{
			diag_printf("RT_PRIV_IOCTL fail!!\n");
			return; 
		}
#endif	
#ifdef CONFIG_STA_SUPPORT	
		if(rt28xx_sta_ioctl(sc, RTPRIV_IOCTL_GET_MAC_TABLE, (caddr_t)&iwr) < 0)
		{
			diag_printf("RT_PRIV_IOCTL fail!!\n");
			return; 
		}
#endif

	}
	else
	{
		diag_printf("Can't find ra0!!\n");
		return; 
	} 

	for (idx = 0; idx < MacTab.Num; idx++)
	{
		WEB_printf(req, "<tr><td align=\"center\" bgcolor=\"#FFFFFF\" nowrap>");
		WEB_printf(req, "<input type=radio name=sta_mac value=1 onClick=\"del_associate_onClick('%02X:%02X:%02X:%02X:%02X:%02X');\"></td>", MacTab.Entry[idx].Addr[0], MacTab.Entry[idx].Addr[1],
																									MacTab.Entry[idx].Addr[2], MacTab.Entry[idx].Addr[3],
																									MacTab.Entry[idx].Addr[4], MacTab.Entry[idx].Addr[5]);
		WEB_printf(req, "<td align=\"center\" bgcolor=\"#FFFFFF\" nowrap>");
		WEB_printf(req, "%02X:%02X:%02X:%02X:%02X:%02X</td>",	MacTab.Entry[idx].Addr[0], MacTab.Entry[idx].Addr[1],
															MacTab.Entry[idx].Addr[2], MacTab.Entry[idx].Addr[3],
															MacTab.Entry[idx].Addr[4], MacTab.Entry[idx].Addr[5]);

		WEB_printf(req, "<td align=\"center\" bgcolor=\"#FFFFFF\" nowrap>");

		if (MacTab.Entry[idx].TxRate.field.MODE == MODE_CCK)
			WEB_printf(req, "CCK</td>");
		else if (MacTab.Entry[idx].TxRate.field.MODE == MODE_OFDM)
			WEB_printf(req, "OFDM</td>");
		else if (MacTab.Entry[idx].TxRate.field.MODE == MODE_HTMIX)
			WEB_printf(req, "HT Mixed</td>");
		else if (MacTab.Entry[idx].TxRate.field.MODE == MODE_HTGREENFIELD)
			WEB_printf(req, "HT GreenField</td>");


		WEB_printf(req, "<td align=\"center\" bgcolor=\"#FFFFFF\" nowrap>");
		WEB_printf(req, "%d</td>", MacTab.Entry[idx].Aid);

		WEB_printf(req, "<td align=\"center\" bgcolor=\"#FFFFFF\" nowrap>");
		if ( MacTab.Entry[idx].Psm == 1)
			WEB_printf(req, "YES</td>");
		else
			WEB_printf(req, "NO</td>");

		WEB_printf(req, "<td align=\"center\" bgcolor=\"#FFFFFF\" nowrap>");
		//WEB_printf(req, "%d</td>", (int)MacTab.Entry[idx].MimoPs);
		if (MacTab.Entry[idx].TxRate.field.MODE >= MODE_HTMIX)
		{
			if ((int)MacTab.Entry[idx].MimoPs == 0)
				WEB_printf(req, "STATIC</td>");
			else if ((int)MacTab.Entry[idx].MimoPs == 1)
				WEB_printf(req, "DYNAMIC</td>");
			else if ((int)MacTab.Entry[idx].MimoPs == 3)
				WEB_printf(req, "NO_LIMIT</td>");
		}
		else
		{
			WEB_printf(req, "NONE</td>");
		}

		WEB_printf(req, "<td align=\"center\" bgcolor=\"#FFFFFF\" nowrap>");
		if (MacTab.Entry[idx].TxRate.field.MODE >= MODE_HTMIX)
		{
			if (MacTab.Entry[idx].TxRate.field.BW == 0)
				WEB_printf(req, "20</td>");
			else if (MacTab.Entry[idx].TxRate.field.BW == 1)
				WEB_printf(req, "40</td>");
			else  if (MacTab.Entry[idx].TxRate.field.BW == 2)
			WEB_printf(req, "80</td>");
			else if (MacTab.Entry[idx].TxRate.field.BW == 3) 
			WEB_printf(req, "160</td>");

		}
		else
		{
			WEB_printf(req, "NONE</td>");
		}
		
		WEB_printf(req, "<td align=\"center\" bgcolor=\"#FFFFFF\" nowrap>");
#if 0
		
		WEB_printf(req, "<td align=\"center\" bgcolor=\"#FFFFFF\" nowrap>");
		if (MacTab.Entry[idx].TxRate.field.MODE >= MODE_HTMIX)
		{
			if (MacTab.Entry[idx].TxRate.field.BW == 0)
			{
				if (MacTab.Entry[idx].TxRate.field.ShortGI == 0)
				{
					switch (MacTab.Entry[idx].TxRate.field.MCS)
					{
						case 0: 	WEB_printf(req, "%s Mbps</td>", ht_mode[0]);	break;
						case 1: 	WEB_printf(req, "%s Mbps</td>", ht_mode[1]);	break;
						case 2: 	WEB_printf(req, "%s Mbps</td>", ht_mode[2]);	break;
						case 3: 	WEB_printf(req, "%s Mbps</td>", ht_mode[3]);	break;
						case 4: 	WEB_printf(req, "%s Mbps</td>", ht_mode[4]);	break;
						case 5: 	WEB_printf(req, "%s Mbps</td>", ht_mode[5]);	break;
						case 6: 	WEB_printf(req, "%s Mbps</td>", ht_mode[6]);	break;
						case 7: 	WEB_printf(req, "%s Mbps</td>", ht_mode[7]);	break;
						case 8: 	WEB_printf(req, "%s Mbps</td>", ht_mode[8]);	break;
						case 9: 	WEB_printf(req, "%s Mbps</td>", ht_mode[9]);	break;
						case 10:		WEB_printf(req, "%s Mbps</td>", ht_mode[10]);	break;
						case 11:		WEB_printf(req, "%s Mbps</td>", ht_mode[11]);	break;
						case 12:		WEB_printf(req, "%s Mbps</td>", ht_mode[12]);	break;
						case 13:		WEB_printf(req, "%s Mbps</td>", ht_mode[13]);	break;
						case 14:		WEB_printf(req, "%s Mbps</td>", ht_mode[14]);	break;
						case 15:		WEB_printf(req, "%s Mbps</td>", ht_mode[15]);	break;
						default:		WEB_printf(req, "Auto</td>");	break;
					}
				}
				else if (MacTab.Entry[idx].TxRate.field.ShortGI == 1)
				{
					switch (MacTab.Entry[idx].TxRate.field.MCS)
					{
						case 0: 	WEB_printf(req, "%s Mbps</td>", ht_mode[16]);	break;
						case 1: 	WEB_printf(req, "%s Mbps</td>", ht_mode[17]);	break;
						case 2: 	WEB_printf(req, "%s Mbps</td>", ht_mode[18]);	break;
						case 3: 	WEB_printf(req, "%s Mbps</td>", ht_mode[19]);	break;
						case 4: 	WEB_printf(req, "%s Mbps</td>", ht_mode[20]);	break;
						case 5: 	WEB_printf(req, "%s Mbps</td>", ht_mode[21]);	break;
						case 6: 	WEB_printf(req, "%s Mbps</td>", ht_mode[22]);	break;
						case 7: 	WEB_printf(req, "%s Mbps</td>", ht_mode[23]);	break;
						case 8: 	WEB_printf(req, "%s Mbps</td>", ht_mode[24]);	break;
						case 9: 	WEB_printf(req, "%s Mbps</td>", ht_mode[25]);	break;
						case 10:		WEB_printf(req, "%s Mbps</td>", ht_mode[26]);	break;
						case 11:		WEB_printf(req, "%s Mbps</td>", ht_mode[27]);	break;
						case 12:		WEB_printf(req, "%s Mbps</td>", ht_mode[28]);	break;
						case 13:		WEB_printf(req, "%s Mbps</td>", ht_mode[29]);	break;
						case 14:		WEB_printf(req, "%s Mbps</td>", ht_mode[30]);	break;
						case 15:		WEB_printf(req, "%s Mbps</td>", ht_mode[31]);	break;
						default:		WEB_printf(req, "Auto</td>");	break;
					}
				}
			}
			else if (MacTab.Entry[idx].TxRate.field.BW == 1)
			{
				if (MacTab.Entry[idx].TxRate.field.ShortGI == 0)
				{
					switch (MacTab.Entry[idx].TxRate.field.MCS)
					{
						case 0: 	WEB_printf(req, "%s Mbps</td>", ht_mode[32]);	break;
						case 1: 	WEB_printf(req, "%s Mbps</td>", ht_mode[33]);	break;
						case 2: 	WEB_printf(req, "%s Mbps</td>", ht_mode[34]);	break;
						case 3: 	WEB_printf(req, "%s Mbps</td>", ht_mode[35]);	break;
						case 4: 	WEB_printf(req, "%s Mbps</td>", ht_mode[36]);	break;
						case 5: 	WEB_printf(req, "%s Mbps</td>", ht_mode[37]);	break;
						case 6: 	WEB_printf(req, "%s Mbps</td>", ht_mode[38]);	break;
						case 7: 	WEB_printf(req, "%s Mbps</td>", ht_mode[39]);	break;
						case 8: 	WEB_printf(req, "%s Mbps</td>", ht_mode[40]);	break;
						case 9: 	WEB_printf(req, "%s Mbps</td>", ht_mode[41]);	break;
						case 10:		WEB_printf(req, "%s Mbps</td>", ht_mode[42]);	break;
						case 11:		WEB_printf(req, "%s Mbps</td>", ht_mode[43]);	break;
						case 12:		WEB_printf(req, "%s Mbps</td>", ht_mode[44]);	break;
						case 13:		WEB_printf(req, "%s Mbps</td>", ht_mode[45]);	break;
						case 14:		WEB_printf(req, "%s Mbps</td>", ht_mode[46]);	break;
						case 15:		WEB_printf(req, "%s Mbps</td>", ht_mode[47]);	break;
						default:		WEB_printf(req, "Auto</td>");	break;
					}
				}
				else if (MacTab.Entry[idx].TxRate.field.ShortGI == 1)
				{
					switch (MacTab.Entry[idx].TxRate.field.MCS)
					{
						case 0: 	WEB_printf(req, "%s Mbps</td>", ht_mode[50]);	break;
						case 1: 	WEB_printf(req, "%s Mbps</td>", ht_mode[51]);	break;
						case 2: 	WEB_printf(req, "%s Mbps</td>", ht_mode[52]);	break;
						case 3: 	WEB_printf(req, "%s Mbps</td>", ht_mode[53]);	break;
						case 4: 	WEB_printf(req, "%s Mbps</td>", ht_mode[54]);	break;
						case 5: 	WEB_printf(req, "%s Mbps</td>", ht_mode[55]);	break;
						case 6: 	WEB_printf(req, "%s Mbps</td>", ht_mode[56]);	break;
						case 7: 	WEB_printf(req, "%s Mbps</td>", ht_mode[57]);	break;
						case 8: 	WEB_printf(req, "%s Mbps</td>", ht_mode[58]);	break;
						case 9: 	WEB_printf(req, "%s Mbps</td>", ht_mode[59]);	break;
						case 10:		WEB_printf(req, "%s Mbps</td>", ht_mode[60]);	break;
						case 11:		WEB_printf(req, "%s Mbps</td>", ht_mode[61]);	break;
						case 12:		WEB_printf(req, "%s Mbps</td>", ht_mode[62]);	break;
						case 13:		WEB_printf(req, "%s Mbps</td>", ht_mode[63]);	break;
						case 14:		WEB_printf(req, "%s Mbps</td>", ht_mode[64]);	break;
						case 15:		WEB_printf(req, "%s Mbps</td>", ht_mode[65]);	break;
						default:		WEB_printf(req, "Auto</td>");	break;
					}
				}
			}
		}
		else if (MacTab.Entry[idx].TxRate.field.MODE == MODE_OFDM)
		{
			switch (MacTab.Entry[idx].TxRate.field.MCS)
			{
				case 0: 	WEB_printf(req, "%s Mbps</td>", ofdm_mode[0]);	break;
				case 1: 	WEB_printf(req, "%s Mbps</td>", ofdm_mode[1]);	break;
				case 2: 	WEB_printf(req, "%s Mbps</td>", ofdm_mode[2]);	break;
				case 3: 	WEB_printf(req, "%s Mbps</td>", ofdm_mode[3]);	break;
				case 4: 	WEB_printf(req, "%s Mbps</td>", ofdm_mode[4]);	break;
				case 5: 	WEB_printf(req, "%s Mbps</td>", ofdm_mode[5]);	break;
				case 6: 	WEB_printf(req, "%s Mbps</td>", ofdm_mode[6]);	break;
				case 7: 	WEB_printf(req, "%s Mbps</td>", ofdm_mode[7]);	break;
				default:		WEB_printf(req, "Auto</td>");	break;
			}
		}
		else
		{
			switch (MacTab.Entry[idx].TxRate.field.MCS)
			{
				case 0: 	WEB_printf(req, "%s Mbps</td>", cck_mode[0]);	break;
				case 1: 	WEB_printf(req, "%s Mbps</td>", cck_mode[1]);	break;
				case 2: 	WEB_printf(req, "%s Mbps</td>", cck_mode[2]);	break;
				case 3: 	WEB_printf(req, "%s Mbps</td>", cck_mode[3]);	break;
				case 8: 	WEB_printf(req, "%s Mbps</td>", cck_mode[4]);	break;
				case 9: 	WEB_printf(req, "%s Mbps</td>", cck_mode[5]);	break;
				case 10:		WEB_printf(req, "%s Mbps</td>", cck_mode[6]);	break;
				case 11:		WEB_printf(req, "%s Mbps</td>", cck_mode[7]);	break;
				default:		WEB_printf(req, "Auto</td>");	break;
			}
		}
		WEB_printf(req, "</tr>");
#else		
	  getRate(MacTab.Entry[idx].TxRate, &TXRate);
	  WEB_printf(req, "%d Mbps</td>", TXRate);
	  WEB_printf(req, "</tr>");
#endif

   }

   return;
#else
	diag_printf("Wireless IF does not init.\n");
	return;
#endif
}


void getWlanMacAddress(char *ifname, char *if_hw)
{
	struct ifreq ifr;
	char *ptr;
	int skfd;
	
	if((skfd = socket(AF_INET, SOCK_DGRAM, 0)) < 0) 
	{
		diag_printf("Open socket fail!!!!!\n");
		return;
	}

	/* hardware address */
	strncpy(ifr.ifr_name, ifname, IF_NAMESIZE);
	if(ioctl(skfd, SIOCGIFHWADDR, &ifr) < 0) 
	{
		diag_printf("SIOCGIFHWADDR fail!!!!!\n");
		close(skfd);
		return;
	}

	ptr = (char *)&ifr.ifr_addr.sa_data;
	
	sprintf(if_hw, "%02X:%02X:%02X:%02X:%02X:%02X",
	(ptr[0] & 0377), (ptr[1] & 0377), (ptr[2] & 0377),
	(ptr[3] & 0377), (ptr[4] & 0377), (ptr[5] & 0377));

	(void) close(skfd);
}

void CGI_get_wlan_current_mac_address(http_req *req)
{
	memset(if_hw, 0, 18);
	
	getWlanMacAddress("ra0", if_hw);
	
	WEB_printf(req, "%s", if_hw);

	return;
}

char * CGI_get_wlan_tx_rx_count(void)
{
	struct iwreq	iwr;
	NDIS_802_11_STATISTICS pStatistics;
	struct eth_drv_sc 		*sc;
	cyg_netdevtab_entry_t 	*t;
	int found = 0;
	int i;

#ifdef CONFIG_WIRELESS
	memset(&pStatistics, 0, sizeof(pStatistics));
	memset(wlan_tx_rx_count, 0, 100);
	memset(&iwr, 0, sizeof(iwr));
	
	iwr.u.data.pointer = (caddr_t) &pStatistics;
	iwr.u.data.flags = OID_802_11_STATISTICS;
	
	for (t = &__NETDEVTAB__[0]; t != &__NETDEVTAB_END__; t++) 
	{
		sc = (struct eth_drv_sc *)t->device_instance;

		if (strcmp(sc->dev_name, "ra0") == 0) 
		{
			found = 1;
			break;
		}
	}
	
	if (found == 1)
	{
#ifdef CONFIG_AP_SUPPORT	
		if(rt28xx_ap_ioctl(sc, RT_PRIV_IOCTL, (caddr_t)&iwr) < 0)
		{
			diag_printf("RT_PRIV_IOCTL sock fail!!\n");
			return NULL;	
		}
#endif		
#ifdef CONFIG_STA_SUPPORT	
		if(rt28xx_sta_ioctl(sc, RT_PRIV_IOCTL, (caddr_t)&iwr) < 0)
		{
			diag_printf("RT_PRIV_IOCTL sock fail!!\n");
			return NULL;	
		}
#endif

	}
	else
	{
		diag_printf("Can't find ra0!!\n");
		return NULL;	
	}

	sprintf(wlan_tx_rx_count, "%lld\n%lld\n", pStatistics.ReceivedFragmentCount.QuadPart, pStatistics.TransmittedFragmentCount.QuadPart);
	return &wlan_tx_rx_count[0];
#else
	diag_printf("Wireless IF does not init.\n");
	return NULL;
#endif
}

void CGI_get_wlan_mcs_list(http_req *req)
{
	int idx;

	for (idx = 0; idx < SYS_TX_ANTENNA*8; idx++)
	{
		WEB_printf(req, "<option value = %d>%d</option>\n", idx, idx);		
	}

	if (SYS_TX_ANTENNA != 1)
		WEB_printf(req, "<option value = %d>%d</option>\n", 32, 32);

	WEB_printf(req, "<option value = %d selected>%s</option>\n", 33, "Auto");

	return;
}

void CGI_get_wlan_tx_stream_list(http_req *req)
{
	int idx;

	for (idx = 1; idx < SYS_TX_ANTENNA + 1; idx++)
	{
		WEB_printf(req, "<option value = %d>%d</option>\n", idx, idx);
	}
	
	return;	
}

void CGI_get_wlan_rx_stream_list(http_req *req)
{
	int idx;

	for (idx = 1; idx < SYS_RX_ANTENNA + 1; idx++)
	{
		WEB_printf(req, "<option value = %d>%d</option>\n", idx, idx);
	}
	
	return;	
}

void CGI_get_wlan_antenna_type(http_req *req)
{
	WEB_printf(req, "%d", SYS_TX_ANTENNA);

	return;
}


void CGI_get_ping_test(http_req *req,char *ip)
{
	int value=-1;
	int dsst;

	if ((dsst = nstr2ip(ip)) != 0)
		value=net_ping_test(dsst, 1, 3000);
	WEB_printf( req, "%d and ip=%s and dsst=%d", value,ip,dsst);
}

void CGI_get_ping_result(http_req *req)
{
	char val[255];  	

	if (PING_Result == "" || PING_Result[0]=='\0')
	{
		WEB_printf(req, "%s", "");
	}
	else
	{

		WEB_printf(req, "%s", PING_Result);
	}

	PING_Result[0] = '\0';

	return;
}

#define SIOCIWFIRSTPRIV							0x8BE0

#define RTPRIV_IOCTL_STATISTICS (SIOCIWFIRSTPRIV + 0x09)
#define RTPRIV_IOCTL_GSITESURVEY (SIOCIWFIRSTPRIV + 0x0D)
#define RTPRIV_IOCTL_GET_MAC_TABLE (SIOCIWFIRSTPRIV + 0x0F)
#define RTPRIV_IOCTL_FLAG_UI 0x0001	/* Notidy this private cmd send by UI. */
#define RTPRIV_IOCTL_FLAG_NODUMPMSG 0x0002	/* Notify driver cannot dump msg to stdio/stdout when run this private ioctl cmd */
#define RTPRIV_IOCTL_FLAG_NOSPACE 0x0004	/* Notify driver didn't need copy msg to caller due to the caller didn't reserve space for this cmd */


void CGI_get_conn_stat(http_req *req)
{
#ifdef CONFIG_WIRELESS
	extern int CmdIwpriv(int argc, char *argv[]);
	{	char *string[]={
		"apcli0",
		"show",
		"connStatus"
		};
		CmdIwpriv(3,string);
		cyg_thread_delay(3);
	}
#endif /* CONFIG_WIRELESS */
	extern char *connectStat;

	WEB_printf( req, "%s",connectStat);
	diag_printf("connectStat:%s", connectStat);
}

/* Printable ASCII, no spaces or colons: Basic auth splits user:password. */
static int admin_ui_text(const char *s, int min, int max, int allow_colon)
{
    int n = 0;
    if (!s) return 0;
    for (; *s; s++, n++)
        if (*s < 33 || *s > 126 || (!allow_colon && *s == ':')) return 0;
    return n >= min && n <= max;
}

/* Commit and save the settings changed by a request. Nothing is written when no value
 * changed (the same form saved again): no flash write or sector erase, the request
 * ends at once. CFG_save clears the change count also when it fails, so after a
 * failed save the next one is written even without changes, and so it is while the
 * settings in RAM are not in the flash (cfg_user_unsaved). 0: saved or nothing to save. */
static int cfg_save_failed;
static int cfg_commit_save(void)
{
    /* one save at a time: the group thread (init/group.c) also commits and saves */
    extern void group_cfg_lock(void);
    extern void group_cfg_unlock(void);
    extern void group_cfg_precommit(void);
    int rc;
    group_cfg_lock();
    /* a group controller: the new generation of the package goes into this same save */
    group_cfg_precommit();
    if (!CFG_commit(CFG_NO_EVENT) && !cfg_save_failed && !cfg_user_unsaved) {
        group_cfg_unlock();
        return 0;
    }
    wg_seed_for_save();	/* only in a save that is written anyway */
    rc = CFG_save_user();
    cfg_save_failed = rc != 0;
    group_cfg_unlock();
    return rc;
}

/* Settings written by one request: cfg_undo_set keeps the value a key had and writes the new
 * one. After a failure cfg_undo_run puts all of them back, or a later save would write the half
 * already changed; once all are set, cfg_undo_free drops the old values. They are on the heap:
 * the thread stack has no room for them. */
struct cfg_undo { struct cfg_undo *next; int id; char old[CFG_STR_MAX_SZ + 1]; };

static int cfg_undo_set(struct cfg_undo **undo, int id, const char *val)
{
    struct cfg_undo *u = malloc(sizeof(*u));

    if (!u) return -1;
    u->id = id;
    u->old[0] = '\0';
    CFG_get_str(id, u->old);
    u->next = *undo;
    *undo = u;
    return CFG_set_str(id, (char *)val);
}

static void cfg_undo_free(struct cfg_undo **undo)
{
    struct cfg_undo *u;

    while ((u = *undo) != NULL) { *undo = u->next; free(u); }
}

/* the last one set first; the commit leaves no change pending for the next save */
static void cfg_undo_run(struct cfg_undo **undo)
{
    struct cfg_undo *u;

    for (u = *undo; u; u = u->next) CFG_set_str(u->id, u->old);
    cfg_undo_free(undo);
    CFG_commit(CFG_NO_EVENT);
}

void CGI_admin_apply(http_req *req)
{
    char cur[256], olduser[256], oldpass[256];
    char *user, *pass, *confirm, *current;
    if (req->method != METHOD_POST) { WEB_printf(req,"ERROR: POST required"); return; }
    if (cfg_page_stale(req)) return;
    user = WEB_query(req,"USER"); pass = WEB_query(req,"PASSWORD");
    confirm = WEB_query(req,"CONFIRM"); current = WEB_query(req,"CURRENT");
    if (!pass) pass = "";
    if (!confirm) confirm = "";
    if (!admin_ui_text(user,1,31,0)) { WEB_printf(req,"ERROR: user name must be 1-31 printable ASCII characters, without spaces or colons"); return; }
    if (*pass && !admin_ui_text(pass,8,63,1)) { WEB_printf(req,"ERROR: password must be 8-63 printable ASCII characters, without spaces"); return; }
    if (strcmp(pass,confirm)) { WEB_printf(req,"ERROR: passwords do not match"); return; }
    cur[0] = '\0';
    CFG_get_str(CFG_SYS_ADMPASS, cur);
    if (cur[0] && (!current || strcmp(current,cur))) { WEB_printf(req,"ERROR: current password is incorrect"); return; }
    CFG_get_str(CFG_SYS_USERS, olduser);
    strcpy(oldpass, cur);
    if (CFG_set_str(CFG_SYS_USERS,user) < 0 || CFG_set_str(CFG_SYS_ADMPASS,pass) < 0) {
        CFG_set_str(CFG_SYS_USERS,olduser); CFG_set_str(CFG_SYS_ADMPASS,oldpass);
        CFG_commit(CFG_NO_EVENT);
        WEB_printf(req,"ERROR: settings could not be applied"); return;
    }
    if (cfg_commit_save()) { WEB_printf(req,"ERROR: saving to flash failed"); return; }
    {
        /* Reload HTTP credentials; telnet reads the configuration directly. */
        extern int HTTPD_reconf;
        HTTPD_reconf = 1;
    }
    WEB_printf(req,"OK");
}

/* Host name or IPv4 address: letters, numbers, dots, hyphens; 1-63. */
static int net_ui_host(const char *s)
{
    int n = 0;
    if (!s) return 0;
    for (; *s; s++, n++)
        if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || *s == '.' || *s == '-')) return 0;
    return n >= 1 && n <= 63;
}

/* WireGuard client. Saving restarts the device; the device key
 * is generated by the firmware and never accepted or returned here. */
static int wg_ui_cidr(const char *s)
{
    int dots = 0, num = 0, val = 0, bits;
    const char *p;
    if (!s || !*s) return 0;
    for (p = s; *p && *p != '/'; p++) {
        if (*p == '.') { if (!num || ++dots > 3) return 0; num = 0; val = 0; continue; }
        if (*p < '0' || *p > '9') return 0;
        val = val * 10 + (*p - '0');
        if (++num > 3 || val > 255) return 0;
    }
    if (dots != 3 || !num || *p != '/') return 0;
    bits = atoi(p + 1);
    if (!p[1] || strlen(p + 1) > 2 || bits < 8 || bits > 32) return 0;
    for (p++; *p; p++) if (*p < '0' || *p > '9') return 0;
    return 1;
}

/* The saved tunnel address for the checks of the other saves (kinds as net_extra_wg_parse).
 * The /24 that stands for a /31 or /32 counts only while WireGuard is on. */
static int wg_ui_saved(unsigned long *ip, unsigned long *mask)
{
    char v[64];
    int kind;

    v[0] = 0; CFG_get_strn(CFG_SYS_WG_ADDR, v, sizeof v);
    kind = net_extra_wg_parse(v, ip, mask);
    if (kind == 1) {
        v[0] = 0; CFG_get_strn(CFG_SYS_WG_EN, v, sizeof v);
        if (atoi(v) != 1) kind = -1;
    }
    if (kind < 0) *ip = *mask = 0;
    return kind;
}

/* The tunnel network of the address being enabled: it must not take the addresses of the LAN,
 * of the main router's network or of a NAT network. Writes the error and returns -1 if it does. */
static int wg_ui_range_check(http_req *req, const char *addr)
{
    extern int net_extra_upstream(unsigned long *ip, unsigned long *mask);
    extern int net_extra_same_range(unsigned long ip, unsigned long mask, unsigned long ip2, unsigned long mask2);
    extern int net_extra_rescue_net_in(int bridge, unsigned long ip, unsigned long mask);
    unsigned long ip, mask, m, uip = 0, umask = 0;
    char range[24], a[20], b[20];
    struct in_addr in;
    int n, bits = 0, routed = wifi_ui_is_router() || wifi_ui_is_gateway();

    if (net_extra_wg_parse(addr, &ip, &mask) < 0) {
        WEB_printf(req,"ERROR: address must be a host address of its prefix, not the network or broadcast address");
        return -1;
    }
    for (m = ntohl(mask); m & 0x80000000UL; m <<= 1) bits++;
    in.s_addr = ip & mask;
    snprintf(range, sizeof range, "%s/%d", inet_ntoa(in), bits);
    if (routed) {
        a[0] = b[0] = 0;
        CFG_get_strn(CFG_LAN_IP, a, sizeof a); CFG_get_strn(CFG_LAN_MSK, b, sizeof b);
        if (a[0] && b[0] && net_extra_same_range(ip, mask, inet_addr(a), inet_addr(b))) {
            WEB_printf(req,"ERROR: address: the tunnel network %s overlaps the LAN", range);
            return -1;
        }
    }
    if (net_extra_upstream(&uip, &umask) && net_extra_same_range(ip, mask, uip, umask)) {
        WEB_printf(req,"ERROR: address: the tunnel network %s overlaps the main router's network", range);
        return -1;
    }
    if ((n = net_extra_rescue_net_in(!routed, ip, mask)) != 0) {
        WEB_printf(req,"ERROR: address: the tunnel network %s overlaps network %d", range, n);
        return -1;
    }
    return 0;
}

void CGI_wg_apply(http_req *req)
{
    char cur[256], *en, *addr, *peer, *host, *port, *ka, *psk, *dns, *end, *tr, *wpath, *wname, *wkey, *wd;
    unsigned char tmp[32];
    long p, k;
    struct cfg_undo *undo = NULL;
    if (req->method != METHOD_POST) { WEB_printf(req,"ERROR: POST required"); return; }
    if (cfg_page_stale(req)) return;
    en = WEB_query(req,"ENABLED"); addr = WEB_query(req,"ADDRESS"); peer = WEB_query(req,"PEER_PUBLIC_KEY");
    host = WEB_query(req,"ENDPOINT"); port = WEB_query(req,"PORT"); ka = WEB_query(req,"KEEPALIVE");
    psk = WEB_query(req,"PRESHARED_KEY");
    dns = WEB_query(req,"DNS");
    wd = WEB_query(req,"WATCHDOG");
    if (wd && *wd) {
        long w = strtol(wd, &end, 10);
        if (*end || (w != 0 && (w < 5 || w > 1440))) { WEB_printf(req,"ERROR: WATCHDOG must be 0 (off) or 5-1440 minutes"); return; }
    }
    tr = WEB_query(req,"TRANSPORT"); wpath = WEB_query(req,"WSS_PATH"); wname = WEB_query(req,"WSS_NAME"); wkey = WEB_query(req,"WSS_KEY");
    if (tr && strcmp(tr,"udp") && strcmp(tr,"wss")) { WEB_printf(req,"ERROR: TRANSPORT must be udp or wss"); return; }
    if (wpath && *wpath) {
        const char *c;
        if (wpath[0] != '/' || strlen(wpath) > 95) { WEB_printf(req,"ERROR: WSS path must start with / (at most 95 characters)"); return; }
        for (c = wpath; *c; c++) if (*c <= ' ' || *c > '~') { WEB_printf(req,"ERROR: WSS path must be printable ASCII without spaces"); return; }
    }
    if (wname && *wname && !net_ui_host(wname)) { WEB_printf(req,"ERROR: WSS TLS name must be a host name"); return; }
    if (wkey && *wkey && (strlen(wkey) != 64 || strspn(wkey, "0123456789abcdefABCDEF") != 64)) { WEB_printf(req,"ERROR: WSS key must be the server's Ed25519 public key in hex (64 characters)"); return; }
    if (dns && *dns) {
        struct in_addr a;
        if (!ipv4_aton_strict(dns, &a) || !a.s_addr || a.s_addr == 0xffffffffUL) { WEB_printf(req,"ERROR: DNS must be an IPv4 address, for example 1.1.1.1"); return; }
    }
    if (!en || (strcmp(en,"0") && strcmp(en,"1"))) { WEB_printf(req,"ERROR: ENABLED must be 0 or 1"); return; }
    if (!addr) addr = "";
    if (!peer) peer = "";
    if (!host) host = "";
    if (*addr && !wg_ui_cidr(addr)) { WEB_printf(req,"ERROR: address must be IPv4/prefix, for example 10.8.0.30/24"); return; }
    if (*peer && wg_b64_decode32(tmp, peer)) { WEB_printf(req,"ERROR: peer public key must be a WireGuard key (44 base64 characters)"); return; }
    if (*host && !net_ui_host(host)) { WEB_printf(req,"ERROR: endpoint must be a host name or IPv4 address"); return; }
    p = port ? strtol(port,&end,10) : 0;
    if (!port || *end || p < 1 || p > 65535) { WEB_printf(req,"ERROR: port must be 1-65535"); return; }
    k = ka ? strtol(ka,&end,10) : 25;
    if ((ka && *end) || k < 0 || k > 3600) { WEB_printf(req,"ERROR: keepalive must be 0-3600 seconds"); return; }
    if (psk && *psk && strcmp(psk,"keep") && wg_b64_decode32(tmp, psk)) { WEB_printf(req,"ERROR: preshared key must be 44 base64 characters, empty, or keep"); return; }
    if (!strcmp(en,"1")) {
        if (!*addr || !*peer || !*host) { WEB_printf(req,"ERROR: address, peer public key and endpoint are required to enable WireGuard"); return; }
        cur[0] = '\0';
        CFG_get_str(CFG_SYS_ADMPASS, cur);
        if (!cur[0]) { WEB_printf(req,"ERROR: set an admin password before enabling WireGuard"); return; }
        if (wg_ui_range_check(req, addr)) return;
        cur[0] = '\0';
        if (tr) strcpy(cur, tr); else CFG_get_str(CFG_SYS_WG_TRANSPORT, cur);
        if (!strcmp(cur,"wss")) {
            cur[0] = '\0';
            if (wkey) strcpy(cur, wkey); else CFG_get_str(CFG_SYS_WG_WSS_KEY, cur);
            if (!cur[0]) { WEB_printf(req,"ERROR: WSS needs the server's Ed25519 key"); return; }
            cur[0] = '\0';
            if (wpath) strcpy(cur, wpath); else CFG_get_str(CFG_SYS_WG_WSS_PATH, cur);
            if (!cur[0]) { WEB_printf(req,"ERROR: WSS needs a path"); return; }
        }
    }
    sprintf(cur, "%ld", k);
    if (cfg_undo_set(&undo, CFG_SYS_WG_EN,en) < 0 || cfg_undo_set(&undo, CFG_SYS_WG_ADDR,addr) < 0 ||
        cfg_undo_set(&undo, CFG_SYS_WG_PEER,peer) < 0 || cfg_undo_set(&undo, CFG_SYS_WG_HOST,host) < 0 ||
        cfg_undo_set(&undo, CFG_SYS_WG_PORT,port) < 0 || cfg_undo_set(&undo, CFG_SYS_WG_KEEPALIVE,cur) < 0 ||
        (psk && strcmp(psk,"keep") && cfg_undo_set(&undo, CFG_SYS_WG_PSK,psk) < 0) ||
        (dns && cfg_undo_set(&undo, CFG_SYS_WG_DNS, *dns ? dns : "1.1.1.1") < 0) ||
        (wd && cfg_undo_set(&undo, CFG_SYS_WG_WATCHDOG, *wd ? wd : "0") < 0) ||
        (tr && cfg_undo_set(&undo, CFG_SYS_WG_TRANSPORT,tr) < 0) || (wpath && cfg_undo_set(&undo, CFG_SYS_WG_WSS_PATH,wpath) < 0) ||
        (wname && cfg_undo_set(&undo, CFG_SYS_WG_WSS_NAME,wname) < 0) || (wkey && cfg_undo_set(&undo, CFG_SYS_WG_WSS_KEY,wkey) < 0)) { cfg_undo_run(&undo); WEB_printf(req,"ERROR: settings could not be applied"); return; }
    cfg_undo_free(&undo);
    if (cfg_commit_save()) { WEB_printf(req,"ERROR: saving to flash failed"); return; }
    WEB_printf(req,"OK");
    mon_snd_cmd(MON_CMD_REBOOT);
}

/* Startup script: COMMAND1..COMMAND8, console commands run at the next boot.
 * Saved without restarting; absent fields keep their stored line. */
void CGI_startup_apply(http_req *req)
{
    static char empty[1];
    char key[12], *v[CLI_BOOT_LINES], *script;
    int n, i;
    struct cfg_undo *undo = NULL;
    if (req->method != METHOD_POST) { WEB_printf(req,"ERROR: POST required"); return; }
    if (cfg_page_stale(req)) return;
    script = WEB_query(req, "SCRIPT");
    if (script) {
        /* the whole script, one command per line (\n or \r\n); missing lines are cleared.
         * The lines are cut in place in the request buffer: no copy */
        char *p = script;
        for (n = 0; n < CLI_BOOT_LINES; n++) v[n] = empty;
        for (n = 0; *p; n++) {
            char *e = p;
            size_t len;
            int last;
            while (*e && *e != '\n') e++;
            last = !*e;
            len = e - p;
            if (len && p[len - 1] == '\r') len--;
            if (n >= CLI_BOOT_LINES) {
                /* trailing empty lines are fine, more commands are not */
                if (len) { WEB_printf(req,"ERROR: the script has more than %d lines", CLI_BOOT_LINES); return; }
            } else {
                if (len > 200) { WEB_printf(req,"ERROR: line %d is longer than 200 characters", n + 1); return; }
                p[len] = 0;
                v[n] = p;
            }
            p = last ? e : e + 1;
        }
    } else {
        for (n = 0; n < CLI_BOOT_LINES; n++) {
            sprintf(key, "COMMAND%d", n + 1);
            v[n] = WEB_query(req, key);
        }
    }
    for (n = 0; n < CLI_BOOT_LINES; n++) {
        if (!v[n]) continue;
        if (strlen(v[n]) > 200) { WEB_printf(req,"ERROR: COMMAND%d is longer than 200 characters", n + 1); return; }
        for (i = 0; v[n][i]; i++)
            if ((unsigned char)v[n][i] < 32 || (unsigned char)v[n][i] > 126) { WEB_printf(req,"ERROR: line %d must be printable ASCII", n + 1); return; }
    }
    for (n = 0; n < CLI_BOOT_LINES; n++)
        if (v[n] && cfg_undo_set(&undo, CLI_boot_ids[n], v[n]) < 0) { cfg_undo_run(&undo); WEB_printf(req,"ERROR: settings could not be applied"); return; }
    cfg_undo_free(&undo);
    if (cfg_commit_save()) { WEB_printf(req,"ERROR: saving to flash failed"); return; }
    WEB_printf(req,"OK");
}

/* ---- Wi-Fi networks 1..7 (SSID1..SSID7 on ra0..ra6; the radio has 8 beacons
 * and a Wi-Fi uplink takes one). Network 1 is the main one; 2..7 are bridged
 * with it or, in router mode, routed (init/net_extra.c). */
#define NET_MAX 7
static const int net_ssid_ids[NET_MAX] = { CFG_WLN_SSID1, CFG_WLN_SSID2, CFG_WLN_SSID3, CFG_WLN_SSID4, CFG_WLN_SSID5, CFG_WLN_SSID6, CFG_WLN_SSID7 };
static const int net_key_ids[NET_MAX] = { CFG_WLN_WPAPSK1, CFG_WLN_WPAPSK2, CFG_WLN_WPAPSK3, CFG_WLN_WPAPSK4, CFG_WLN_WPAPSK5, CFG_WLN_WPAPSK6, CFG_WLN_WPAPSK7 };
#define NET_RESCUE_ERR "ERROR: ADDRESS%d is in the range of the rescue address %s: choose another range for network %d, or change the rescue address first"
static const int net_ip_ids[NET_MAX - 1] = { CFG_SYS_NET2_IP, CFG_SYS_NET3_IP, CFG_SYS_NET4_IP, CFG_SYS_NET5_IP, CFG_SYS_NET6_IP, CFG_SYS_NET7_IP };
static const int net_reach_ids[NET_MAX - 1] = { CFG_SYS_NET2_REACH, CFG_SYS_NET3_REACH, CFG_SYS_NET4_REACH, CFG_SYS_NET5_REACH, CFG_SYS_NET6_REACH, CFG_SYS_NET7_REACH };
static const int net_inet_ids[NET_MAX - 1] = { CFG_SYS_NET2_INTERNET, CFG_SYS_NET3_INTERNET, CFG_SYS_NET4_INTERNET, CFG_SYS_NET5_INTERNET, CFG_SYS_NET6_INTERNET, CFG_SYS_NET7_INTERNET };
static const int net_via_ids[NET_MAX - 1] = { CFG_SYS_NET2_VIA, CFG_SYS_NET3_VIA, CFG_SYS_NET4_VIA, CFG_SYS_NET5_VIA, CFG_SYS_NET6_VIA, CFG_SYS_NET7_VIA };
static const int net_sched_ids[NET_MAX - 1] = { CFG_SYS_NET2_SCHED, CFG_SYS_NET3_SCHED, CFG_SYS_NET4_SCHED, CFG_SYS_NET5_SCHED, CFG_SYS_NET6_SCHED, CFG_SYS_NET7_SCHED };
static const int net_vlan_ids[NET_MAX - 1] = { CFG_SYS_NET2_VLAN, CFG_SYS_NET3_VLAN, CFG_SYS_NET4_VLAN, CFG_SYS_NET5_VLAN, CFG_SYS_NET6_VLAN, CFG_SYS_NET7_VLAN };
static const int net_pool_ids[NET_MAX] = { CFG_SYS_NET1_POOL, CFG_SYS_NET2_POOL, CFG_SYS_NET3_POOL, CFG_SYS_NET4_POOL, CFG_SYS_NET5_POOL, CFG_SYS_NET6_POOL, CFG_SYS_NET7_POOL };
static const int net_dns_ids[NET_MAX] = { CFG_SYS_NET1_DNS, CFG_SYS_NET2_DNS, CFG_SYS_NET3_DNS, CFG_SYS_NET4_DNS, CFG_SYS_NET5_DNS, CFG_SYS_NET6_DNS, CFG_SYS_NET7_DNS };

/* DNSn of a save: one or two servers the clients of NAT network n (0-based) can use with the
 * settings of the same save (init/net_extra.c). Writes the error and returns -1 if not */
static int net_dns_check(http_req *req, const struct net_dns_site *s, int n, const char *val,
                         int internet, int via_wg, int isolated, const char *reach)
{
    unsigned long a[NET_DNS_MAX];
    int i, count = net_extra_dns_parse(val, a);

    if (count < 0) {
        WEB_printf(req, "ERROR: DNS%d must be one IPv4 address, or two separated by a comma", n + 1);
        return -1;
    }
    for (i = 0; i < count; i++) {
        const char *why = net_extra_dns_refused(s, n + 1, a[i], internet, via_wg, isolated, reach);
        struct in_addr in;

        if (!why) continue;
        in.s_addr = a[i];
        WEB_printf(req, "ERROR: DNS%d: %s %s", n + 1, inet_ntoa(in), why);
        return -1;
    }
    return 0;
}

/* 802.1Q VLAN ID of a bridged network: 3-4094, digits without a leading zero
 * (1 and 2 are the Ethernet driver's own VLANs) */
static int net_vlan_ok(const char *s)
{
    int i, v = 0;
    if (!s || s[0] < '1' || s[0] > '9') return 0;
    for (i = 0; s[i]; i++) {
        if (i >= 4 || s[i] < '0' || s[i] > '9') return 0;
        v = v * 10 + s[i] - '0';
    }
    return v >= 3 && v <= 4094;
}

/* item idx of a ';' list into out ("" when missing); out has NET_ITEM_SZ bytes at least,
 * longer items are cut (a stored list can hold one item of up to 255 characters) */
#define NET_ITEM_SZ 64
#define NET_LIST_SZ 256
static void net_list_get(char *out, const char *list, int idx)
{
    const char *p = list, *e;
    while (idx-- > 0 && p) { p = strchr(p, ';'); if (p) p++; }
    if (!p) { out[0] = 0; return; }
    e = strchr(p, ';');
    if (!e) e = p + strlen(p);
    if (e - p > NET_ITEM_SZ - 1) e = p + NET_ITEM_SZ - 1;
    memcpy(out, p, e - p);
    out[e - p] = 0;
}

/* network n (0 based) as a save is about to write it; key NULL: the stored one stays */
static int wifi_ui_net_differs(int n, const char *ssid, const char *security, const char *key)
{
    char list[256], item[256];
    int open = !strcmp(security, "open");
    if (wifi_ui_differs(net_ssid_ids[n], ssid) || (key && wifi_ui_differs(net_key_ids[n], key))) return 1;
    list[0] = 0; CFG_get_str(CFG_WLN_AuthMode, list);
    net_list_get(item, list, n);
    if (strcmp(item[0] ? item : "OPEN", open ? "OPEN" : "WPA2PSK")) return 1;
    list[0] = 0; CFG_get_str(CFG_WLN_EncrypType, list);
    net_list_get(item, list, n);
    return strcmp(item[0] ? item : "NONE", open ? "NONE" : "AES") != 0;
}

/* list with item idx replaced; padded to NET_MAX items with pad; out has NET_LIST_SZ bytes */
static void net_list_set(char *out, const char *list, int idx, const char *val, const char *pad)
{
    char item[NET_ITEM_SZ];
    int i;
    out[0] = 0;
    for (i = 0; i < NET_MAX; i++) {
        if (i) wifi_ui_cat(out, NET_LIST_SZ, ";");
        if (i == idx) { wifi_ui_cat(out, NET_LIST_SZ, val); continue; }
        net_list_get(item, list, i);
        wifi_ui_cat(out, NET_LIST_SZ, item[0] ? item : pad);
    }
}

static int net_reach_ok(const char *s)
{
    char buf[80], *t, *save;
    if (strlen(s) >= sizeof buf) return 0;
    strcpy(buf, s);
    for (t = strtok_r(buf, ",", &save); t; t = strtok_r(0, ",", &save))
        if (strcmp(t,"device") && strcmp(t,"lan") && strcmp(t,"wg") &&
            !(t[0] == 'n' && t[1] == 'e' && t[2] == 't' && t[3] >= '1' && t[3] <= '0' + NET_MAX && !t[4])) return 0;
    return 1;
}

static void net_state(http_req *req)
{
    char val[256], list[256], nofw[256], hidden[256], item[64];
    int n, count;
    val[0] = 0; CFG_get_str(CFG_WLN_BssidNum, val);
    count = atoi(val);
    if (wifi_ui_is_router() || wifi_ui_is_gateway()) {
        char ip[20], mask[20];
        unsigned long m;
        int bits = 0;
        CFG_get_str(CFG_LAN_IP, ip);
        CFG_get_str(CFG_LAN_MSK, mask);
        m = ntohl(inet_addr(mask));
        while (m & 0x80000000UL) { bits++; m <<= 1; }
        CFG_get_str(CFG_LAN_DHCPD_EN, val);
        WEB_printf(req, ",\"lan\":{\"address\":\"%s/%d\",\"dhcp\":%d}", ip, bits, atoi(val) == 1);
    }
    if (wifi_ui_is_gateway()) {
        struct in_addr w;
        w.s_addr = SYS_wan_ip;
        /* address the Ethernet WAN got by DHCP; empty until it has one */
        WEB_printf(req, ",\"wan_address\":\"%s\"", SYS_wan_ip ? inet_ntoa(w) : "");
    }
    {
        /* unified view: where the Internet comes from and where Ethernet is */
        int op;
        val[0] = 0; CFG_get_str(CFG_SYS_OPMODE, val); op = atoi(val);
        val[0] = 0; CFG_get_str(CFG_WLN_ApCliEnable, val);
        {
            extern int net_extra_eth_net(void);
            int e = net_extra_eth_net();
            char en[8];
            sprintf(en, "net%d", e);
            WEB_printf(req, ",\"uplink_type\":\"%s\",\"ethernet\":\"%s\",\"uplink_mat\":%d,\"uplink_rejoin\":%d", atoi(val) ? "wifi" : "cable",
                       op == 1 ? "wan" : e ? en : op == 2 ? "net1" : "internet", wifi_uplink_mat(), wifi_uplink_rejoin());
        }
    }
    {
        /* layout: nat (every active network NAT), bridge (all bridged) or mixed */
        int nat = 0, br = 0, op;
        char v2[64];
        v2[0] = 0; CFG_get_strn(CFG_SYS_OPMODE, v2, sizeof v2); op = atoi(v2);
        for (n = 0; n < count && n < NET_MAX; n++) {
            v2[0] = 0;
            if (n == 0) { if (op == 1 || op == 2) v2[0] = 'x'; else CFG_get_strn(CFG_SYS_NET1_IP, v2, sizeof v2); }
            else CFG_get_strn(net_ip_ids[n - 1], v2, sizeof v2);
            if (v2[0]) nat++; else br++;
        }
        WEB_printf(req, ",\"layout\":\"%s\"", !br ? "nat" : !nat ? "bridge" : "mixed");
    }
    WEB_printf(req, ",\"networks\":[");
    /* the per-network lists read once, not once per network */
    list[0] = 0; CFG_get_str(CFG_WLN_AuthMode, list);
    nofw[0] = 0; CFG_get_str(CFG_WLN_NoForwarding, nofw);
    hidden[0] = 0; CFG_get_str(CFG_WLN_HideSSID, hidden);
    for (n = 0; n < NET_MAX; n++) {
        val[0] = 0; CFG_get_str(net_ssid_ids[n], val);
        WEB_printf(req, "%s{\"id\":%d,\"enabled\":%d,\"ssid\":", n ? "," : "", n + 1, n < count);
        wifi_ui_json(req, val);
        net_list_get(item, list, n);
        WEB_printf(req, ",\"security\":\"%s\"", strncmp(item, "WPA2PSK", 7) ? "open" : "wpa2");
        net_list_get(item, nofw, n);
        WEB_printf(req, ",\"isolate\":%d", atoi(item) == 1);
        net_list_get(item, hidden, n);
        WEB_printf(req, ",\"hidden\":%d", item[0] == '1');
        if (!n) {
            /* network 1: the LAN in gateway/router setups, or a NAT network of
             * its own (SYS_NET1_IP) / bridged in bridge-based setups */
            char a[64];
            int bridge_base = wifi_ui_is_router() || wifi_ui_is_gateway() ? 0 : 1;
            a[0] = 0;
            if (!bridge_base) {
                char ip[20], mask[20];
                unsigned long mm;
                int bits = 0;
                CFG_get_strn(CFG_LAN_IP, ip, sizeof ip); CFG_get_strn(CFG_LAN_MSK, mask, sizeof mask);
                mm = ntohl(inet_addr(mask));
                while (mm & 0x80000000UL) { bits++; mm <<= 1; }
                snprintf(a, sizeof a, "%s/%d", ip, bits);
            } else CFG_get_strn(CFG_SYS_NET1_IP, a, sizeof a);
            WEB_printf(req, ",\"type\":\"%s\",\"address\":", a[0] ? "nat" : "bridge"); wifi_ui_json(req, a);
            val[0] = 0; CFG_get_str(CFG_SYS_NET1_REACH, val);
            WEB_printf(req, ",\"reach\":"); wifi_ui_json(req, val);
            val[0] = 0; CFG_get_str(CFG_SYS_NET1_INTERNET, val);
            WEB_printf(req, ",\"internet\":%d", strcmp(val, "0") != 0);
            val[0] = 0; CFG_get_str(CFG_SYS_NET1_VIA, val);
            WEB_printf(req, ",\"via\":\"%s\"", strcmp(val, "wg") ? "wan" : "wg");
        }
        if (n) {
            val[0] = 0; CFG_get_str(net_ip_ids[n - 1], val);
            WEB_printf(req, ",\"type\":\"%s\",\"address\":", val[0] ? "nat" : "bridge"); wifi_ui_json(req, val);
            val[0] = 0; CFG_get_str(net_reach_ids[n - 1], val);
            WEB_printf(req, ",\"reach\":"); wifi_ui_json(req, val);
            val[0] = 0; CFG_get_str(net_inet_ids[n - 1], val);
            WEB_printf(req, ",\"internet\":%d", strcmp(val, "0") != 0);
            val[0] = 0; CFG_get_str(net_via_ids[n - 1], val);
            WEB_printf(req, ",\"via\":\"%s\"", strcmp(val, "wg") ? "wan" : "wg");
            {
                extern int sched_is_off(int n);
                val[0] = 0; CFG_get_str(net_sched_ids[n - 1], val);
                WEB_printf(req, ",\"schedule\":"); wifi_ui_json(req, val);
                extern int wlan_net_off(int n);
                WEB_printf(req, ",\"off_by_schedule\":%d", sched_is_off(n + 1) && !wlan_net_off(n + 1));
            }
        }
        /* 802.1Q VLAN ID on the Ethernet port (bridged networks 2-7, cable uplink; "" = none) */
        val[0] = 0;
        if (n) CFG_get_str(net_vlan_ids[n - 1], val);
        WEB_printf(req, ",\"vlan\":"); wifi_ui_json(req, val);
        /* DHCP address range of the network when it is NAT ("" = automatic) */
        val[0] = 0; CFG_get_str(net_pool_ids[n], val);
        WEB_printf(req, ",\"pool\":"); wifi_ui_json(req, val);
        /* DNS servers of the network when it is NAT ("" = the default) */
        val[0] = 0; CFG_get_str(net_dns_ids[n], val);
        WEB_printf(req, ",\"dns\":"); wifi_ui_json(req, val);
        {
            /* switched off on the page (network 1: hidden and closed; 2-7: down) */
            extern int wlan_net_off(int n);
            WEB_printf(req, ",\"off\":%d", wlan_net_off(n + 1));
        }
        WEB_printf(req, "}");
    }
    WEB_printf(req, "]");
}

#define NET1_WG_ERR "ERROR: VIA1=wg: with every network NAT, network 1 is the LAN, which cannot go through WireGuard; use VIA1=wan"
#define NET1_INET_ERR "ERROR: INTERNET1=0: with every network NAT, network 1 is the LAN, which cannot be cut off from the Internet; use INTERNET1=1"

/* POST /networks_apply.html: COUNT (1-7); ISOLATE1; for networks 2..COUNT:
 * SSIDn, SECURITYn (open|wpa2), PASSWORDn (empty keeps a stored WPA2 key),
 * ADDRESSn (IPv4/prefix to route it, router mode only; empty bridges it),
 * INTERNETn (1|0), REACHn (comma list), ISOLATEn (1|0), POOLn (DHCP range of a routed network,
 * first-last; empty clears it, absent keeps it), DNSn (DNS servers of a routed network, one
 * IPv4 address or two separated by a comma; empty clears it, absent keeps it). Saves and restarts.
 * The VLAN IDs (SYS_NETn_VLAN) are left as they are: setup_apply sets them. */
void CGI_networks_apply(http_req *req)
{
    extern int net_extra_parse(const char *s, unsigned long *ip, unsigned long *mask);
    extern int net_extra_pool_parse(const char *s, unsigned long ip, unsigned long mask, unsigned long *first, unsigned long *last);
    char key[16], *v, auth[256], enc[256], nofw[256], tmp[256], cur[256], countstr[4];
    char *ssid[NET_MAX], *sec[NET_MAX], *pw[NET_MAX], *addr[NET_MAX], *inet[NET_MAX], *reach[NET_MAX], *iso[NET_MAX], *via[NET_MAX], *pool[NET_MAX], *dns[NET_MAX];
    unsigned long ip[NET_MAX], mask[NET_MAX], first, last;
    struct cfg_undo *undo = NULL;
    int count, n, m, router = wifi_ui_is_router();
    if (req->method != METHOD_POST) { WEB_printf(req,"ERROR: POST required"); return; }
    if (cfg_page_stale(req)) return;
    /* VIA1 is a field of setup_apply: here it is only refused where it could never work */
    v = WEB_query(req, "VIA1");
    if (v && !strcmp(v,"wg") && (router || wifi_ui_is_gateway())) { WEB_printf(req, NET1_WG_ERR); return; }
    v = WEB_query(req, "INTERNET1");
    if (v && !strcmp(v,"0") && (router || wifi_ui_is_gateway())) { WEB_printf(req, NET1_INET_ERR); return; }
    v = WEB_query(req, "COUNT");
    if (!v || strlen(v) != 1 || *v < '1' || *v > '0' + NET_MAX) { WEB_printf(req,"ERROR: COUNT must be 1-7"); return; }
    count = *v - '0';
    for (n = 0; n < NET_MAX; n++) {
        ip[n] = mask[n] = 0;
        sprintf(key, "ISOLATE%d", n + 1); iso[n] = WEB_query(req, key);
        if (iso[n] && strcmp(iso[n],"0") && strcmp(iso[n],"1")) { WEB_printf(req,"ERROR: ISOLATE%d must be 0 or 1", n + 1); return; }
        if (n == 0 || n >= count) continue;
        sprintf(key, "SSID%d", n + 1); ssid[n] = WEB_query(req, key);
        sprintf(key, "SECURITY%d", n + 1); sec[n] = WEB_query(req, key);
        sprintf(key, "PASSWORD%d", n + 1); pw[n] = WEB_query(req, key);
        sprintf(key, "ADDRESS%d", n + 1); addr[n] = WEB_query(req, key);
        sprintf(key, "INTERNET%d", n + 1); inet[n] = WEB_query(req, key);
        sprintf(key, "REACH%d", n + 1); reach[n] = WEB_query(req, key);
        sprintf(key, "VIA%d", n + 1); via[n] = WEB_query(req, key);
        sprintf(key, "POOL%d", n + 1); pool[n] = WEB_query(req, key);
        sprintf(key, "DNS%d", n + 1); dns[n] = WEB_query(req, key);
        if (via[n] && strcmp(via[n],"wan") && strcmp(via[n],"wg")) { WEB_printf(req,"ERROR: VIA%d must be wan or wg", n + 1); return; }
        if (!wifi_ui_text(ssid[n],1,32)) { WEB_printf(req,"ERROR: SSID%d must be 1-32 bytes", n + 1); return; }
        if (!sec[n] || (strcmp(sec[n],"open") && strcmp(sec[n],"wpa2"))) { WEB_printf(req,"ERROR: SECURITY%d must be open or wpa2", n + 1); return; }
        if (!strcmp(sec[n],"wpa2") && (!pw[n] || !*pw[n])) {
            /* keep the stored key if this network already used WPA2 */
            cur[0] = 0; CFG_get_str(CFG_WLN_AuthMode, cur);
            net_list_get(tmp, cur, n);
            cur[0] = 0; CFG_get_str(net_key_ids[n], cur);
            if (strncmp(tmp,"WPA2PSK",7) || !wifi_ui_key(cur)) { WEB_printf(req,"ERROR: PASSWORD%d is required (8-63 ASCII characters)", n + 1); return; }
            pw[n] = 0;
        } else if (!strcmp(sec[n],"wpa2") && !wifi_ui_key(pw[n])) { WEB_printf(req,"ERROR: PASSWORD%d must be 8-63 ASCII characters", n + 1); return; }
        if (addr[n] && *addr[n]) {
            if (!router) { WEB_printf(req,"ERROR: routed networks (ADDRESS%d) need router mode", n + 1); return; }
            if (net_extra_parse(addr[n], &ip[n], &mask[n])) { WEB_printf(req,"ERROR: ADDRESS%d must be IPv4/prefix (8-30), for example 10.0.%d.1/24", n + 1, n + 1); return; }
            if (pool[n] && *pool[n] && net_extra_pool_parse(pool[n], ip[n], mask[n], &first, &last)) { WEB_printf(req,"ERROR: POOL%d must be first-last inside the network", n + 1); return; }
        }
        if (inet[n] && strcmp(inet[n],"0") && strcmp(inet[n],"1")) { WEB_printf(req,"ERROR: INTERNET%d must be 0 or 1", n + 1); return; }
        if (reach[n] && !net_reach_ok(reach[n])) { WEB_printf(req,"ERROR: REACH%d: comma list of device, lan, net2 ... net7, wg", n + 1); return; }
    }
    /* no overlapping ranges: LAN, routed networks, WireGuard, the rescue address */
    {
        extern int net_extra_same_range(unsigned long ip, unsigned long mask, unsigned long ip2, unsigned long mask2);
        unsigned long lip = 0, lmask = 0, wip = 0, wmask = 0, rip = 0, rmask = 0;
        char a[20], b[20], rescue[24];
        if (router) { CFG_get_str(CFG_LAN_IP, a); CFG_get_str(CFG_LAN_MSK, b); lip = inet_addr(a); lmask = inet_addr(b); }
        wg_ui_saved(&wip, &wmask);
        if (!wifi_ui_rescue(lip, rescue, &rip, &rmask)) rip = 0;
        for (n = 1; n < count; n++) {
            unsigned long mm;
            if (!ip[n]) continue;
            mm = mask[n] & lmask;
            if (lip && (ip[n] & mm) == (lip & mm)) { WEB_printf(req,"ERROR: ADDRESS%d overlaps the LAN", n + 1); return; }
            mm = mask[n] & wmask;
            if (wip && (ip[n] & mm) == (wip & mm)) { WEB_printf(req,"ERROR: ADDRESS%d overlaps the WireGuard network", n + 1); return; }
            if (rip && net_extra_same_range(ip[n], mask[n], rip, rmask)) { WEB_printf(req,NET_RESCUE_ERR, n + 1, rescue, n + 1); return; }
            for (m = 1; m < n; m++) {
                mm = mask[n] & mask[m];
                if (ip[m] && (ip[n] & mm) == (ip[m] & mm)) { WEB_printf(req,"ERROR: ADDRESS%d overlaps ADDRESS%d", n + 1, m + 1); return; }
            }
        }
        {
            struct net_dns_site s;
            memset(&s, 0, sizeof s);
            for (n = 1; n < count; n++) { s.ip[n] = ip[n]; s.mask[n] = mask[n]; }
            s.lan = lip; s.lan_mask = lmask;
            if (router && !net_extra_upstream(&s.wan, &s.wan_mask)) s.wan = s.wan_mask = 0;
            s.wg = wip; s.wg_mask = wmask;
            s.rescue = rip;
            cur[0] = 0; CFG_get_str(CFG_WLN_NoForwarding, cur);
            for (n = 1; n < count; n++) {
                if (!ip[n] || !dns[n] || !*dns[n]) continue;
                net_list_get(tmp, cur, n);
                if (net_dns_check(req, &s, n, dns[n], !inet[n] || strcmp(inet[n],"0"), via[n] && !strcmp(via[n],"wg"),
                                  atoi(iso[n] ? iso[n] : tmp) != 0, reach[n] ? reach[n] : "")) return;
            }
        }
    }
    {
        extern int group_wait_left(void);
        extern unsigned group_shared_nets(void);
        if (group_wait_left())
            for (n = 1; n < count; n++)
                if ((group_shared_nets() >> n & 1) &&
                    wifi_ui_net_differs(n, ssid[n], sec[n], !pw[n] ? NULL : strcmp(sec[n],"open") ? pw[n] : "")) {
                    WEB_printf(req, GROUP_BUSY_ERR); return;
                }
    }
    /* apply */
    auth[0] = enc[0] = nofw[0] = 0;
    CFG_get_str(CFG_WLN_AuthMode, auth);
    CFG_get_str(CFG_WLN_EncrypType, enc);
    CFG_get_str(CFG_WLN_NoForwarding, nofw);
    for (n = 0; n < NET_MAX; n++) {
        if (iso[n]) { net_list_set(tmp, nofw, n, iso[n], "0"); strcpy(nofw, tmp); }
        if (n == 0 || n >= count) continue;
        net_list_set(tmp, auth, n, strcmp(sec[n],"open") ? "WPA2PSK" : "OPEN", "OPEN"); strcpy(auth, tmp);
        net_list_set(tmp, enc, n, strcmp(sec[n],"open") ? "AES" : "NONE", "NONE"); strcpy(enc, tmp);
        if (cfg_undo_set(&undo, net_ssid_ids[n], ssid[n]) < 0 ||
            (pw[n] && cfg_undo_set(&undo, net_key_ids[n], strcmp(sec[n],"open") ? pw[n] : "") < 0) ||
            cfg_undo_set(&undo, net_ip_ids[n - 1], addr[n] ? addr[n] : "") < 0 ||
            cfg_undo_set(&undo, net_inet_ids[n - 1], inet[n] ? inet[n] : "1") < 0 ||
            cfg_undo_set(&undo, net_reach_ids[n - 1], reach[n] ? reach[n] : "") < 0 ||
            cfg_undo_set(&undo, net_via_ids[n - 1], via[n] ? via[n] : "wan") < 0 ||
            (pool[n] && (!*pool[n] || ip[n]) && cfg_undo_set(&undo, net_pool_ids[n], pool[n]) < 0) ||
            (dns[n] && (!*dns[n] || ip[n]) && cfg_undo_set(&undo, net_dns_ids[n], dns[n]) < 0)) { cfg_undo_run(&undo); WEB_printf(req,"ERROR: settings could not be applied"); return; }
    }
    sprintf(countstr, "%d", count);
    if (cfg_undo_set(&undo, CFG_WLN_BssidNum, countstr) < 0 || cfg_undo_set(&undo, CFG_WLN_AuthMode, auth) < 0 ||
        cfg_undo_set(&undo, CFG_WLN_EncrypType, enc) < 0 || cfg_undo_set(&undo, CFG_WLN_NoForwarding, nofw) < 0) { cfg_undo_run(&undo); WEB_printf(req,"ERROR: settings could not be applied"); return; }
    cfg_undo_free(&undo);
    if (cfg_commit_save()) { WEB_printf(req,"ERROR: saving to flash failed"); return; }
    WEB_printf(req,"OK");
    { extern void group_reboot(void); group_reboot(); }
}

/* 2.4 GHz channels allowed by the saved Wi-Fi region (CountryRegion of the MediaTek driver).
 * The maximum stays 13 as in the rest of the page, also for region 5 (Japan). */
static void wifi_region_channels(int *first, int *last)
{
    static const unsigned char range[8][2] = {
        { 1, 11 }, { 1, 13 }, { 10, 11 }, { 10, 13 }, { 14, 14 }, { 1, 14 }, { 3, 9 }, { 5, 13 },
    };
    char v[CFG_STR_MAX_SZ + 1];
    int r;

    v[0] = '\0';
    CFG_get_str(CFG_WLN_CountryRegion, v);
    r = v[0] ? atoi(v) : 1;
    if (r < 0 || r > 7)
        r = 1;
    *first = range[r][0];
    *last = range[r][1] > 13 ? 13 : range[r][1];
    if (*first > *last)
        *first = *last;
}

/* POST /setup_apply.html: the whole Wi-Fi/network setup in one request.
 * UPLINK cable|wifi (wifi: UPLINK_SSID, UPLINK_SECURITY, UPLINK_PASSWORD,
 * optional UPLINK_BSSID); CHANNEL; ETHERNET net1|internet (Wi-Fi uplink);
 * COUNT 1-7; for each network n: SSIDn, SECURITYn, PASSWORDn, TYPEn
 * (nat|bridge), and for NAT networks ADDRESSn, INTERNETn, REACHn, VIAn and
 * POOLn (DHCP range first-last; empty clears it, absent keeps it);
 * ISOLATEn; HIDDENn (name not broadcast; absent keeps it); DHCP1 (network 1 when it is the main LAN); SCHEDn and VLANn
 * (networks 2-7, empty or absent = none). VLANn (3-4094, distinct) tags a
 * bridged network on the Ethernet port, cable uplink only.
 * Without any bridged network the SDK's gateway (cable) or router (Wi-Fi)
 * mode runs with network 1 as its LAN; otherwise opmode 3 bridges the
 * uplink with the bridged networks and the NAT networks (network 1
 * included) are routed out of the bridge (init/net_extra.c). Saves and
 * restarts. With LIVE=1 it saves and applies at once, without a restart, only
 * when every change can be applied that way (setup_live_diff); else
 * "ERROR: restart needed" and nothing is written. */

/* item n of the ';' lists a and b differs, a missing item counting as def */
static int setup_list_differs(const char *a, const char *b, int count, const char *def)
{
    char x[NET_ITEM_SZ], y[NET_ITEM_SZ];
    int n;

    for (n = 0; n < count; n++) {
        net_list_get(x, a, n);
        net_list_get(y, b, n);
        if (strcmp(x[0] ? x : def, y[0] ? y : def)) return 1;
    }
    return 0;
}

/* LIVE=1: what writing val into key id changes in the settings in use: 0 nothing (the key
 * is then not written), LIVE_* the groups to apply at once, LIVE_RESTART a restart is needed */
static unsigned setup_live_diff(int id, const char *val, int count, int wifi)
{
    char old[256];
    const char *def = "";
    unsigned group = LIVE_RESTART;
    int n;

    /* DHCPD_START/END: rewritten by init/wan_start.c, they change only with LAN_IP/MSK.
     * With a Wi-Fi uplink the channel is the uplink's one */
    if (id == CFG_LAN_DHCPD_START || id == CFG_LAN_DHCPD_END || (id == CFG_WLN_Channel && wifi)) return 0;
    old[0] = 0;
    CFG_get_str(id, old);
    if (id == CFG_WLN_AuthMode) return setup_list_differs(old, val, count, "OPEN") ? LIVE_RESTART : 0;
    if (id == CFG_WLN_EncrypType) return setup_list_differs(old, val, count, "NONE") ? LIVE_RESTART : 0;
    /* isolation is in the driver and in the firewall rules */
    if (id == CFG_WLN_NoForwarding) return setup_list_differs(old, val, count, "0") ? LIVE_WIFI | LIVE_NET : 0;
    if (id == CFG_WLN_HideSSID) return setup_list_differs(old, val, count, "0") ? LIVE_WIFI : 0;
    /* forced by every save: an item never saved is not a change */
    if (!old[0] && (id == CFG_WLN_EN || id == CFG_WLN_AutoSSID || id == CFG_WLN_WirelessMode || id == CFG_WLN_HT_BW)) return 0;
    if (id == CFG_SYS_RSSI_NET || id == CFG_SYS_RSSI_MIN) group = LIVE_WIFI;
    if (id == CFG_SYS_NET1_INTERNET) { def = "1"; group = LIVE_NET; }
    if (id == CFG_SYS_NET1_REACH) { def = "device"; group = LIVE_NET; }
    if (id == CFG_SYS_NET1_VIA) def = "wan";
    for (n = 0; n < NET_MAX - 1; n++) {
        if (id == net_inet_ids[n]) { def = "1"; group = LIVE_NET; }
        if (id == net_reach_ids[n]) group = LIVE_NET;
        if (id == net_via_ids[n]) def = "wan";
        if (id == net_sched_ids[n]) group = LIVE_SCHED;
    }
    return strcmp(old[0] ? old : def, val[0] ? val : def) ? group : 0;
}

/* 1 if the minimum signal of some network is not the saved one with the list rlist */
static int setup_live_rssi(const char *rlist)
{
    char list[256], glob[256];
    int n;

    list[0] = glob[0] = 0;
    CFG_get_str(CFG_SYS_RSSI_NET, list);
    CFG_get_str(CFG_SYS_RSSI_MIN, glob);
    for (n = 1; n <= NET_MAX; n++)
        if (rssi_net_get(list, glob, n) != rssi_net_get(rlist, "", n)) return 1;
    return 0;
}

void CGI_setup_apply(http_req *req)
{
    extern int net_extra_parse(const char *s, unsigned long *ip, unsigned long *mask);
    extern int net_extra_pool_parse(const char *s, unsigned long ip, unsigned long mask, unsigned long *first, unsigned long *last);
    char key[16], *v, *uplink, *upssid, *upsec, *upkey, *bssid, *channel, *eth, *dhcp1, *mat, *rejoin, *end;
    char *ssid[NET_MAX], *sec[NET_MAX], *pw[NET_MAX], *type[NET_MAX], *addr[NET_MAX], *inet[NET_MAX], *reach[NET_MAX], *iso[NET_MAX], *via[NET_MAX], *sched[NET_MAX], *vlan[NET_MAX], *rssi[NET_MAX], *pool[NET_MAX], *hid[NET_MAX], *dns[NET_MAX];
    unsigned long first, last;
    char hidden[256], item[NET_ITEM_SZ];
    char rlist[256], rglob[16], rtmp[ACL_NETS * 4 + 1];
    int rssi_any = 0;
    unsigned long ip[NET_MAX], mask[NET_MAX];
    char auth[256], enc[256], nofw[256], tmp[256], cur[256], curup[64], curupkey[80], curbssid[64], countstr[4];
    char lanip[20], lanmask[20], dstart[20], dend[20];
    int count, n, m, wifi, nat[NET_MAX], bridged = 0, ch, eth_net = 0;
    char eth_str[4];
    struct setup_old { int id; char old[256]; } *olds;
    int nold = 0, live, dry;
    unsigned changed = 0;
    if (req->method != METHOD_POST) { WEB_printf(req,"ERROR: POST required"); return; }
    if (cfg_page_stale(req)) return;
    if (wifi_ui_busy) { WEB_printf(req,"ERROR: configuration is busy"); return; }
    v = WEB_query(req,"LIVE");
    live = dry = v && !strcmp(v,"1");
    uplink = WEB_query(req,"UPLINK");
    if (!uplink || (strcmp(uplink,"cable") && strcmp(uplink,"wifi"))) { WEB_printf(req,"ERROR: UPLINK must be cable or wifi"); return; }
    wifi = !strcmp(uplink,"wifi");
    channel = WEB_query(req,"CHANNEL");
    ch = channel ? strtol(channel,&end,10) : 0;
    if (!channel || *end || ch < 1 || ch > 13) { WEB_printf(req,"ERROR: CHANNEL must be 1-13 (with a Wi-Fi uplink, the uplink's channel)"); return; }
    if (!wifi) {
        /* cable uplink: among the channels of the saved Wi-Fi region, as the radio save checks it
         * (with a Wi-Fi uplink the channel follows the uplink and is only informative) */
        int first, last;
        wifi_region_channels(&first, &last);
        if (ch < first || ch > last) { WEB_printf(req,"ERROR: CHANNEL must be %d-%d (Wi-Fi region)", first, last); return; }
    }
    upssid = WEB_query(req,"UPLINK_SSID"); upsec = WEB_query(req,"UPLINK_SECURITY");
    upkey = WEB_query(req,"UPLINK_PASSWORD"); bssid = WEB_query(req,"UPLINK_BSSID");
    eth = WEB_query(req,"ETHERNET"); dhcp1 = WEB_query(req,"DHCP1"); mat = WEB_query(req,"UPLINK_MAT");
    rejoin = WEB_query(req,"UPLINK_REJOIN");
    if (wifi) {
        if (!wifi_ui_text(upssid,1,32)) { WEB_printf(req,"ERROR: UPLINK_SSID must be 1-32 bytes"); return; }
        if (!upsec || (strcmp(upsec,"open") && strcmp(upsec,"wpa2") && strcmp(upsec,"mixed"))) { WEB_printf(req,"ERROR: UPLINK_SECURITY must be wpa2, mixed or open"); return; }
        if (strcmp(upsec,"open") && (!upkey || !*upkey)) {
            curup[0] = curupkey[0] = 0;
            CFG_get_strn(CFG_WLN_ApCliSsid, curup, sizeof curup);
            CFG_get_strn(CFG_WLN_ApCliWPAPSK, curupkey, sizeof curupkey);
            if (!strcmp(curup,upssid)) upkey = curupkey;
        }
        if (strcmp(upsec,"open") && !wifi_ui_key(upkey)) { WEB_printf(req,"ERROR: UPLINK_PASSWORD must be 8-63 ASCII characters"); return; }
        if (bssid && *bssid && !wifi_ui_mac(bssid)) { WEB_printf(req,"ERROR: UPLINK_BSSID must be aa:bb:cc:dd:ee:ff or empty"); return; }
        bssid = wifi_uplink_bssid(bssid, upssid, curbssid, sizeof curbssid);
        if (eth && strcmp(eth,"internet") && !(eth[0] == 'n' && eth[1] == 'e' && eth[2] == 't' && eth[3] >= '1' && eth[3] <= '0' + NET_MAX && !eth[4])) { WEB_printf(req,"ERROR: ETHERNET must be net1 ... net7 or internet"); return; }
        if (eth && !strcmp(eth,"internet")) bridged = 1;
    }
    if (dhcp1 && strcmp(dhcp1,"0") && strcmp(dhcp1,"1")) { WEB_printf(req,"ERROR: DHCP1 must be 0 or 1"); return; }
    if (mat && *mat && strcmp(mat,"0") && strcmp(mat,"1")) { WEB_printf(req,"ERROR: UPLINK_MAT must be 0 (MAC repeater) or 1 (one MAC address)"); return; }
    if (mat && !*mat) mat = NULL;
    if (rejoin && strcmp(rejoin,"0") && strcmp(rejoin,"1")) { WEB_printf(req,"ERROR: UPLINK_REJOIN must be 0 or 1"); return; }
    v = WEB_query(req, "COUNT");
    if (!v || strlen(v) != 1 || *v < '1' || *v > '0' + NET_MAX) { WEB_printf(req,"ERROR: COUNT must be 1-7"); return; }
    count = *v - '0';
    for (n = 0; n < count; n++) {
        ip[n] = mask[n] = 0;
        sprintf(key, "SSID%d", n + 1); ssid[n] = WEB_query(req, key);
        sprintf(key, "SECURITY%d", n + 1); sec[n] = WEB_query(req, key);
        sprintf(key, "PASSWORD%d", n + 1); pw[n] = WEB_query(req, key);
        sprintf(key, "TYPE%d", n + 1); type[n] = WEB_query(req, key);
        sprintf(key, "ADDRESS%d", n + 1); addr[n] = WEB_query(req, key);
        sprintf(key, "INTERNET%d", n + 1); inet[n] = WEB_query(req, key);
        sprintf(key, "REACH%d", n + 1); reach[n] = WEB_query(req, key);
        sprintf(key, "ISOLATE%d", n + 1); iso[n] = WEB_query(req, key);
        sprintf(key, "VIA%d", n + 1); via[n] = WEB_query(req, key);
        sprintf(key, "SCHED%d", n + 1); sched[n] = WEB_query(req, key);
        sprintf(key, "RSSI%d", n + 1); rssi[n] = WEB_query(req, key);
        sprintf(key, "POOL%d", n + 1); pool[n] = WEB_query(req, key);
        sprintf(key, "DNS%d", n + 1); dns[n] = WEB_query(req, key);
        sprintf(key, "HIDDEN%d", n + 1); hid[n] = WEB_query(req, key);
        if (hid[n] && strcmp(hid[n],"0") && strcmp(hid[n],"1")) { WEB_printf(req,"ERROR: HIDDEN%d must be 0 or 1", n + 1); return; }
        if (rssi[n] && *rssi[n]) {
            long rv = strtol(rssi[n], &end, 10);
            if (*end || (rv != 0 && (rv < -90 || rv > -60))) { WEB_printf(req,"ERROR: RSSI%d must be 0 (off) or -90 to -60 dBm", n + 1); return; }
            rssi_any = 1;
        } else rssi[n] = NULL;
        if (sched[n] && *sched[n]) {
            extern int sched_parse(const char *s, int *from, int *to);
            int f, t;
            if (!n) { WEB_printf(req,"ERROR: network 1 always stays on; SCHED is for networks 2-7"); return; }
            if (sched_parse(sched[n], &f, &t)) { WEB_printf(req,"ERROR: SCHED%d must be HH:MM-HH:MM (local time), or empty", n + 1); return; }
        }
        sprintf(key, "VLAN%d", n + 1); vlan[n] = WEB_query(req, key);
        if (vlan[n] && !*vlan[n]) vlan[n] = NULL;
        if (vlan[n]) {
            if (!n) { WEB_printf(req,"ERROR: network 1 has no VLAN (it stays untagged); VLAN is for networks 2-7"); return; }
            if (!net_vlan_ok(vlan[n])) { WEB_printf(req,"ERROR: VLAN%d must be 3-4094 (1 and 2 are reserved), or empty", n + 1); return; }
        }
        if (!wifi_ui_text(ssid[n],1,32)) { WEB_printf(req,"ERROR: SSID%d must be 1-32 bytes", n + 1); return; }
        if (!sec[n] || (strcmp(sec[n],"open") && strcmp(sec[n],"wpa2"))) { WEB_printf(req,"ERROR: SECURITY%d must be open or wpa2", n + 1); return; }
        if (!strcmp(sec[n],"wpa2") && (!pw[n] || !*pw[n])) {
            cur[0] = 0; CFG_get_str(CFG_WLN_AuthMode, cur);
            net_list_get(tmp, cur, n);
            cur[0] = 0; CFG_get_str(net_key_ids[n], cur);
            if (strncmp(tmp,"WPA2PSK",7) || !wifi_ui_key(cur)) { WEB_printf(req,"ERROR: PASSWORD%d is required (8-63 ASCII characters)", n + 1); return; }
            pw[n] = 0;
        } else if (!strcmp(sec[n],"wpa2") && !wifi_ui_key(pw[n])) { WEB_printf(req,"ERROR: PASSWORD%d must be 8-63 ASCII characters", n + 1); return; }
        if (!type[n] || (strcmp(type[n],"nat") && strcmp(type[n],"bridge"))) { WEB_printf(req,"ERROR: TYPE%d must be nat or bridge", n + 1); return; }
        nat[n] = !strcmp(type[n],"nat");
        if (!nat[n]) bridged = 1;
        if (nat[n]) {
            if (!addr[n] || net_extra_parse(addr[n], &ip[n], &mask[n])) { WEB_printf(req,"ERROR: ADDRESS%d must be IPv4/prefix (8-30), for example 10.0.%d.1/24", n + 1, n + 1); return; }
            if (pool[n] && *pool[n] && net_extra_pool_parse(pool[n], ip[n], mask[n], &first, &last)) { WEB_printf(req,"ERROR: POOL%d must be first-last inside the network", n + 1); return; }
            if (inet[n] && strcmp(inet[n],"0") && strcmp(inet[n],"1")) { WEB_printf(req,"ERROR: INTERNET%d must be 0 or 1", n + 1); return; }
            if (reach[n] && !net_reach_ok(reach[n])) { WEB_printf(req,"ERROR: REACH%d: comma list of device, lan, net1 ... net7, wg", n + 1); return; }
            if (via[n] && strcmp(via[n],"wan") && strcmp(via[n],"wg")) { WEB_printf(req,"ERROR: VIA%d must be wan or wg", n + 1); return; }
        }
        if (iso[n] && strcmp(iso[n],"0") && strcmp(iso[n],"1")) { WEB_printf(req,"ERROR: ISOLATE%d must be 0 or 1", n + 1); return; }
    }
    /* without a bridged network, network 1 is the LAN: the firmware routes only the other NAT
     * networks into the tunnel, so its traffic would leave by the main router in clear */
    if (!bridged && via[0] && !strcmp(via[0],"wg")) { WEB_printf(req, NET1_WG_ERR); return; }
    if (!bridged && inet[0] && !strcmp(inet[0],"0")) { WEB_printf(req, NET1_INET_ERR); return; }
    /* VLANs: bridged networks with the cable uplink (the Ethernet port is then the
     * uplink, never a routed network's port: ETHERNET applies only to a Wi-Fi uplink) */
    for (n = 1; n < count; n++) {
        if (!vlan[n]) continue;
        if (wifi) { WEB_printf(req,"ERROR: VLAN%d needs UPLINK=cable (the VLAN is tagged on the Ethernet uplink)", n + 1); return; }
        if (nat[n]) { WEB_printf(req,"ERROR: VLAN%d needs TYPE%d=bridge (the main router handles that network)", n + 1, n + 1); return; }
        for (m = 1; m < n; m++)
            if (vlan[m] && !strcmp(vlan[m], vlan[n])) { WEB_printf(req,"ERROR: VLAN%d repeats VLAN%d: each network needs its own VLAN ID", n + 1, m + 1); return; }
    }
    if (wifi && eth && !strcmp(eth,"net1") && bridged) { WEB_printf(req,"ERROR: ETHERNET=net1 needs network 1 as NAT and no bridged network; use ETHERNET=internet"); return; }
    /* the port in network 2..7: that network must be active and NAT */
    eth_net = wifi && eth && eth[3] >= '2' && eth[0] == 'n' ? eth[3] - '0' : 0;
    if (eth_net && (eth_net > count || !nat[eth_net - 1])) { WEB_printf(req,"ERROR: ETHERNET=net%d needs network %d active and TYPE%d=nat", eth_net, eth_net, eth_net); return; }
    /* no overlapping ranges among NAT networks, WireGuard, the rescue address and
     * the main router's network (known only while the uplink stays the same; init/net_extra.c
     * checks again at each address) */
    {
        extern int net_extra_upstream(unsigned long *ip, unsigned long *mask);
        extern int net_extra_same_range(unsigned long ip, unsigned long mask, unsigned long ip2, unsigned long mask2);
        unsigned long wip = 0, wmask = 0, uip = 0, umask = 0, rip = 0, rmask = 0;
        char rescue[24];
        wg_ui_saved(&wip, &wmask);
        if (!wifi_ui_rescue(bridged ? 0 : ip[0], rescue, &rip, &rmask)) rip = 0;
        tmp[0] = 0; CFG_get_str(CFG_WLN_ApCliEnable, tmp);
        cur[0] = 0; CFG_get_str(CFG_WLN_ApCliSsid, cur);
        if ((atoi(tmp) != 0) != wifi || (wifi && strcmp(cur, upssid)) || !net_extra_upstream(&uip, &umask)) uip = 0;
        for (n = 0; n < count; n++) {
            unsigned long mm;
            if (!ip[n]) continue;
            mm = mask[n] & wmask;
            if (wip && (ip[n] & mm) == (wip & mm)) { WEB_printf(req,"ERROR: ADDRESS%d overlaps the WireGuard network", n + 1); return; }
            if (uip && net_extra_same_range(ip[n], mask[n], uip, umask)) { WEB_printf(req,"ERROR: ADDRESS%d is in the range of the main router's network: choose another, for example %s.%d.1/24", n + 1, ntohl(uip) >> 24 == 10 ? "192.168" : "10.0", ntohl(uip) >> 24 == 10 ? n + 101 : n + 1); return; }
            /* without bridged networks, network 1 is the LAN: it may have the range of the rescue address */
            if (rip && (n || bridged) && net_extra_same_range(ip[n], mask[n], rip, rmask)) { WEB_printf(req,NET_RESCUE_ERR, n + 1, rescue, n + 1); return; }
            for (m = 0; m < n; m++) {
                mm = mask[n] & mask[m];
                if (ip[m] && (ip[n] & mm) == (ip[m] & mm)) { WEB_printf(req,"ERROR: ADDRESS%d overlaps ADDRESS%d", n + 1, m + 1); return; }
            }
        }
        /* DNS servers of the NAT networks; without a bridged network, network 1 is the LAN */
        {
            struct net_dns_site s;
            memset(&s, 0, sizeof s);
            for (n = bridged ? 0 : 1; n < count; n++) { s.ip[n] = ip[n]; s.mask[n] = mask[n]; }
            /* the main router's network, when known: bridged, the LAN is part of it */
            if (bridged) { s.lan = uip; s.lan_mask = uip ? umask : 0; }
            else { s.lan = ip[0]; s.lan_mask = mask[0]; s.wan = uip; s.wan_mask = uip ? umask : 0; }
            s.wg = wip; s.wg_mask = wmask;
            s.rescue = rip;
            for (n = 0; n < count; n++) {
                if (!nat[n] || !dns[n] || !*dns[n]) continue;
                if (!n && !bridged) { WEB_printf(req,"ERROR: DNS1: with every network NAT, network 1 is the LAN: it has no DNS setting"); return; }
                if (net_dns_check(req, &s, n, dns[n], !inet[n] || strcmp(inet[n],"0"), via[n] && !strcmp(via[n],"wg"),
                                  iso[n] && !strcmp(iso[n],"1"), reach[n] ? reach[n] : "")) return;
            }
        }
    }
    if (nat[0] && !bridged) {
        /* network 1 is the SDK LAN: address, mask and its DHCP pool */
        struct in_addr a;
        unsigned long base = ntohl(ip[0] & mask[0]);
        a.s_addr = ip[0]; strcpy(lanip, inet_ntoa(a));
        a.s_addr = mask[0]; strcpy(lanmask, inet_ntoa(a));
        a.s_addr = htonl(base + 100); strcpy(dstart, inet_ntoa(a));
        a.s_addr = htonl(base + 199 < ntohl(ip[0] | ~mask[0]) ? base + 199 : ntohl(ip[0] | ~mask[0]) - 1); strcpy(dend, inet_ntoa(a));
    }
    {
        extern int group_wait_left(void);
        extern unsigned group_shared_nets(void);
        if (group_wait_left()) {
            int differs = wifi_ui_uplink_differs(wifi, upssid, bssid, upsec, upkey);
            for (n = 0; n < count; n++)
                if (group_shared_nets() >> n & 1)
                    differs |= wifi_ui_net_differs(n, ssid[n], sec[n], !pw[n] ? NULL : strcmp(sec[n],"open") ? pw[n] : "");
            if (differs) { WEB_printf(req, GROUP_BUSY_ERR); return; }
        }
    }
    /* apply; on a failed set every changed item gets its old value back */
    /* up to 98 items (Wi-Fi uplink, 7 routed networks with passwords, address ranges and DNS) */
    olds = calloc(104, sizeof(*olds));
    if (!olds) { WEB_printf(req,"ERROR: insufficient memory"); return; }
#define SET(k,val) do { if (live) { unsigned g_ = setup_live_diff((k), (val), count, wifi); if (dry) { changed |= g_; break; } if (!g_) break; } \
                        if (nold >= 104) goto fail; olds[nold].id = (k); olds[nold].old[0] = 0; CFG_get_str((k), olds[nold].old); nold++; \
                        if (CFG_set_str((k),(char *)(val)) < 0) goto fail; } while (0)
    /* with LIVE=1 this runs twice: first nothing is written, only the changes are collected */
write_settings:
    if (!bridged) {
        SET(CFG_SYS_OPMODE, wifi ? "2" : "1");
        SET(CFG_LAN_IP_MODE, "1");
        SET(CFG_LAN_IP, lanip);
        SET(CFG_LAN_MSK, lanmask);
        SET(CFG_LAN_DHCPD_START, dstart);
        SET(CFG_LAN_DHCPD_END, dend);
        SET(CFG_LAN_DHCPD_EN, dhcp1 && !strcmp(dhcp1,"0") ? "0" : "1");
        if (!wifi) SET(CFG_WAN_IP_MODE, "2");
        SET(CFG_SYS_NET1_IP, "");
    } else {
        SET(CFG_SYS_OPMODE, "3");
        SET(CFG_LAN_IP_MODE, "0");
        SET(CFG_LAN_DHCPD_EN, "0");
        SET(CFG_SYS_NET1_IP, nat[0] ? addr[0] : "");
    }
    SET(CFG_WLN_ApCliEnable, wifi ? "1" : "0");
    eth_str[0] = 0;
    if (eth_net) sprintf(eth_str, "%d", eth_net);
    SET(CFG_SYS_ETH_NET, eth_str);
    /* bridged clients behind a Wi-Fi uplink: the driver's MAC repeater (one station per
     * client) or MAT (one MAC address for all, UPLINK_MAT=1) */
    if (wifi && mat) SET(CFG_SYS_UPLINK_MAT, !strcmp(mat, "1") ? "1" : "");
    if (wifi && rejoin) SET(CFG_WAN_UPLINK_REJOIN, !strcmp(rejoin, "0") ? "0" : "");
    /* the request's MAT, not yet saved in the first LIVE pass */
    SET(CFG_WLN_MACRepeaterEn, wifi && bridged && !(mat ? !strcmp(mat, "1") : wifi_uplink_mat()) ? "1" : "0");
    if (wifi) {
        SET(CFG_WLN_ApCliSsid, upssid);
        SET(CFG_WLN_ApCliBssid, bssid);
        SET(CFG_WLN_ApCliAuthMode, !strcmp(upsec,"open") ? "OPEN" : !strcmp(upsec,"mixed") ? "WPAPSKWPA2PSK" : "WPA2PSK");
        SET(CFG_WLN_ApCliEncrypType, !strcmp(upsec,"open") ? "NONE" : !strcmp(upsec,"mixed") ? "TKIPAES" : "AES");
        if (!(live && !strcmp(upsec,"open"))) SET(CFG_WLN_ApCliWPAPSK, !strcmp(upsec,"open") ? "" : upkey);
    }
    SET(CFG_WLN_EN, "1");
    SET(CFG_WLN_AutoSSID, "1");
    {
        /* radio mode and channel width belong to the Wi-Fi radio section
         * (ACTION=radio, which also sets the matching BasicRate): kept here,
         * as in CGI_wifi_apply (they used to be reset to b/g/n and 20 MHz) */
        char rm[4], bwv[4];
        rm[0] = bwv[0] = '\0';
        CFG_get_strn(CFG_WLN_WirelessMode, rm, sizeof rm);
        CFG_get_strn(CFG_WLN_HT_BW, bwv, sizeof bwv);
        SET(CFG_WLN_WirelessMode, !strcmp(rm,"6") ? "6" : !strcmp(rm,"7") ? "7" : "9");
        SET(CFG_WLN_HT_BW, !strcmp(bwv,"1") ? "1" : "0");
    }
    SET(CFG_WLN_AutoChannelSelect, "0");
    SET(CFG_WLN_Channel, channel);
    auth[0] = enc[0] = nofw[0] = 0;
    CFG_get_str(CFG_WLN_AuthMode, auth);
    CFG_get_str(CFG_WLN_EncrypType, enc);
    CFG_get_str(CFG_WLN_NoForwarding, nofw);
    hidden[0] = 0;
    CFG_get_str(CFG_WLN_HideSSID, hidden);
    rlist[0] = rglob[0] = 0;
    CFG_get_str(CFG_SYS_RSSI_NET, rlist);
    CFG_get_str(CFG_SYS_RSSI_MIN, rglob);
    for (n = 0; n < count; n++) {
        net_list_set(tmp, auth, n, strcmp(sec[n],"open") ? "WPA2PSK" : "OPEN", "OPEN"); strcpy(auth, tmp);
        net_list_set(tmp, enc, n, strcmp(sec[n],"open") ? "AES" : "NONE", "NONE"); strcpy(enc, tmp);
        net_list_set(tmp, nofw, n, iso[n] && !strcmp(iso[n],"1") ? "1" : "0", "0"); strcpy(nofw, tmp);
        /* always all seven items, so that the driver reads one for every network */
        net_list_get(item, hidden, n);
        net_list_set(tmp, hidden, n, hid[n] ? hid[n] : item[0] ? item : "0", "0"); strcpy(hidden, tmp);
        SET(net_ssid_ids[n], ssid[n]);
        /* LIVE: the key left over on an open network has no effect */
        if (pw[n] && !(live && !strcmp(sec[n],"open"))) SET(net_key_ids[n], strcmp(sec[n],"open") ? pw[n] : "");
        if (n) SET(net_ip_ids[n - 1], nat[n] ? addr[n] : "");
        if (n) SET(net_sched_ids[n - 1], sched[n] ? sched[n] : "");
        if (pool[n] && (!*pool[n] || nat[n])) SET(net_pool_ids[n], pool[n]);
        if (dns[n] && (!*dns[n] || nat[n])) SET(net_dns_ids[n], dns[n]);
        if (rssi[n]) {
            rssi_net_set(rlist, rglob, n + 1, atoi(rssi[n]), rtmp, sizeof(rtmp)); /* value checked above */
            strcpy(rlist, rtmp);
        }
        SET(n ? net_inet_ids[n - 1] : CFG_SYS_NET1_INTERNET, nat[n] && inet[n] ? inet[n] : "1");
        /* network 1 as the LAN always reaches the device: its REACH means nothing there */
        SET(n ? net_reach_ids[n - 1] : CFG_SYS_NET1_REACH, nat[n] && reach[n] && (n || bridged) ? reach[n] : (n ? "" : "device"));
        SET(n ? net_via_ids[n - 1] : CFG_SYS_NET1_VIA, nat[n] && via[n] ? via[n] : "wan");
    }
    if (rssi_any && (!live || setup_live_rssi(rlist))) {
        SET(CFG_SYS_RSSI_NET, rlist);
        SET(CFG_SYS_RSSI_MIN, "");
    }
    /* VLAN IDs: networks past COUNT get none */
    for (n = 1; n < NET_MAX; n++) SET(net_vlan_ids[n - 1], n < count && vlan[n] ? vlan[n] : "");
    sprintf(countstr, "%d", count);
    SET(CFG_WLN_BssidNum, countstr);
    SET(CFG_WLN_AuthMode, auth);
    SET(CFG_WLN_EncrypType, enc);
    SET(CFG_WLN_NoForwarding, nofw);
    SET(CFG_WLN_HideSSID, hidden);
#undef SET
    if (dry) {
        extern int group_restart_pending(void);
        /* a schedule could bring up a network whose new password waits for the restart */
        if ((changed & LIVE_RESTART) || ((changed & LIVE_SCHED) && group_restart_pending())) { free(olds); WEB_printf(req,"ERROR: restart needed"); return; }
        dry = 0;
        goto write_settings;
    }
    free(olds);
    if (live) {
        /* also after a failed save: the new values are already the current ones */
        int failed = cfg_commit_save();
        live_apply(changed);
        WEB_printf(req, failed ? "ERROR: saving to flash failed" : "OK");
        return;
    }
    if (cfg_commit_save()) { WEB_printf(req,"ERROR: saving to flash failed"); return; }
    WEB_printf(req,"OK");
    { extern void group_reboot(void); group_reboot(); }
    return;
fail:
    while (nold-- > 0) CFG_set_str(olds[nold].id, olds[nold].old);
    free(olds);
    CFG_commit(CFG_NO_EVENT);
    WEB_printf(req,"ERROR: settings could not be applied");
}

/* POST /wifi_key.html, NET=1-7: what is needed to join one network of this device, with its
 * saved password (the eye and QR code buttons of the page). The index is the only input: only
 * the seven keys of net_key_ids can be answered, never the uplink, page, VPN or group secrets.
 * Refused without an admin password, when anyone could ask. Nothing of it goes to the log */
void CGI_wifi_key(http_req *req)
{
    char val[256], list[256], item[NET_ITEM_SZ], *v;
    int n;
    if (req->method != METHOD_POST) { WEB_printf(req,"ERROR: POST required"); return; }
    val[0] = 0; CFG_get_str(CFG_SYS_ADMPASS, val);
    if (!val[0]) { WEB_printf(req,"ERROR: Set an admin password first"); return; }
    v = WEB_query(req, "NET");
    if (!v || strlen(v) != 1 || *v < '1' || *v > '0' + NET_MAX) { WEB_printf(req,"ERROR: NET must be 1-7"); return; }
    n = *v - '1';
    list[0] = 0; CFG_get_str(CFG_WLN_AuthMode, list);
    net_list_get(item, list, n);
    if (strncmp(item, "WPA2PSK", 7)) { WEB_printf(req,"ERROR: this network is open: it has no password"); return; }
    val[0] = 0; CFG_get_str(net_key_ids[n], val);
    if (!val[0]) { WEB_printf(req,"ERROR: no password is saved for this network"); return; }
    list[0] = 0; CFG_get_str(CFG_WLN_HideSSID, list);
    net_list_get(item, list, n);
    WEB_printf(req, "{\"net\":%d,\"hidden\":%d,\"password\":", n + 1, item[0] == '1');
    wifi_ui_json(req, val);
    val[0] = 0; CFG_get_str(net_ssid_ids[n], val);
    WEB_printf(req, ",\"ssid\":");
    wifi_ui_json(req, val);
    WEB_printf(req, "}");
}

/* Site survey as JSON; the page parses the driver's fixed-width table. POST only: the scan
 * holds the only request thread for 3 s, and a GET could come from an <img> on any site
 * with the browser's cached credentials (a POST has the Origin/Referer check). */
void CGI_wifi_scan(http_req *req)
{
    extern int CmdIwpriv(int argc, char *argv[]);
    char *survey[] = { "ra0", "set", "SiteSurvey=" };
    struct iwreq param;
    cyg_netdevtab_entry_t *t;
    struct eth_drv_sc *sc = NULL;
    char *text;

    for (t = &__NETDEVTAB__[0]; t != &__NETDEVTAB_END__; t++) {
        struct eth_drv_sc *c = (struct eth_drv_sc *)t->device_instance;
        if (!strcmp(c->dev_name, "ra0")) { sc = c; break; }
    }
    if (req->method != METHOD_POST) { WEB_printf(req,"ERROR: POST required"); return; }
    if (!sc || wifi_ui_busy) { WEB_printf(req, "{\"error\":\"busy\",\"raw\":\"\"}"); return; }
    text = malloc(10240);
    if (!text) { WEB_printf(req, "{\"error\":\"memory\",\"raw\":\"\"}"); return; }
    CmdIwpriv(3, survey);
    cyg_thread_delay(300); /* Let the survey visit all channels. */
    text[0] = '\0';
    memset(&param, 0, sizeof(param));
    param.u.data.flags = RTPRIV_IOCTL_FLAG_NOSPACE | RTPRIV_IOCTL_FLAG_NODUMPMSG;
    param.u.data.pointer = text;
    param.u.data.length = 10239;	/* room for the driver's whole table (64 networks, 9036 bytes); 0 would mean 8192 */
    rt28xx_ap_ioctl(sc, RTPRIV_IOCTL_GSITESURVEY, (caddr_t)&param);
    if (param.u.data.length > 0 && param.u.data.length < 10240) text[param.u.data.length] = '\0';
    else text[0] = '\0';
    WEB_printf(req, "{\"error\":\"%s\",\"raw\":", text[0] ? "" : "memory");	/* always a title line, unless the driver had no memory */
    wifi_ui_json(req, text);
    WEB_printf(req, "}");
    free(text);
}

/* The device this request comes from: its address in mac (ARP table) and the Wi-Fi network
 * of this device it is connected to (1-7); 0 if it is not a Wi-Fi client of this device (cable,
 * main router side), -1 if its address is unknown (e.g. through WireGuard or a router). */
static int wifi_ui_requester(http_req *req, unsigned char mac[6])
{
    static const unsigned char zero[6];
    struct sockaddr_in addr;
    socklen_t len = sizeof(addr);
    cyg_netdevtab_entry_t *t;
    struct wifi_ui_client *c;
    int i, n = 0, net = 0;

    memset(mac, 0, 6);
    if (getpeername(req->conn_fd, (struct sockaddr *)&addr, &len) < 0)
        return -1;
    netarp_get_one(addr.sin_addr.s_addr, (char *)mac);
    if (!memcmp(mac, zero, 6))
        return -1;
    c = malloc(sizeof(*c) * WIFI_UI_MAX_CLIENTS);
    if (!c)
        return 0;
    for (t = &__NETDEVTAB__[0]; t != &__NETDEVTAB_END__; t++) {
        struct eth_drv_sc *sc = (struct eth_drv_sc *)t->device_instance;
        if (!strcmp(sc->dev_name, "ra0")) { n = WIFI_UI_CLIENT_LIST ? wifi_ui_get_clients(sc, c, WIFI_UI_MAX_CLIENTS) : 0; break; }
    }
    for (i = 0; i < n; i++)
        if (!memcmp(c[i].mac, mac, 6))
            net = c[i].apidx + 1;
    free(c);
    return net;
}

/* Devices list (init/wifi_acl.c), saved and applied at once: the Wi-Fi access (wlan_apply_runtime)
 * and the DHCP servers' fixed addresses. A change is refused if it would shut out the device the
 * page is used from, or leave nobody allowed on a network open only to the allowed devices. */
static int devices_ui_save(http_req *req, struct dev_ent *e, int n)
{
    extern void wlan_apply_runtime(void);
    extern void DHCPD_reservations_reload(void);
    char err[160];
    unsigned char me[6];
    int me_net = wifi_ui_requester(req, me), rc;
    char *old;

    if (acl_lockout(acl_allow_nets(), e, n, me_net, me, err, sizeof(err))) { WEB_printf(req,"ERROR: %s", err); return -1; }
    old = malloc(DEV_KEYS * (ACL_KEY_LEN + 1));
    if (!old) { WEB_printf(req,"ERROR: insufficient memory"); return -1; }
    dev_keys_get((char (*)[ACL_KEY_LEN + 1])old);
    rc = dev_save(e, n);	/* puts the old keys back itself if one cannot be written */
    if (rc == -1) { free(old); WEB_printf(req,"ERROR: the list does not fit in the settings: shorten names, remove fixed addresses or devices"); return -1; }
    if (rc) { free(old); WEB_printf(req,"ERROR: settings could not be applied"); return -1; }
    if (cfg_commit_save()) {
        /* the save failed: the new list must not stay in RAM, a later save would write it */
        dev_keys_set((char (*)[ACL_KEY_LEN + 1])old);
        CFG_commit(CFG_NO_EVENT);
        free(old);
        WEB_printf(req,"ERROR: saving to flash failed");
        return -1;
    }
    free(old);
    wlan_apply_runtime();
    DHCPD_reservations_reload();
    return 0;
}

/* ACTION=devices&LIST="aa:bb:cc:dd:ee:ff|name|access|n=a.b.c.d,n=*;...": replaces the list
 * (dev_api_parse); validated as a whole (the reply names the first bad entry), one save */
static void devices_ui_list(http_req *req)
{
    char *list = WEB_query(req,"LIST"), err[160];
    struct dev_ent *e, *cur;
    struct dev_nets nets;
    int n, ncur;

    if (!list) { WEB_printf(req,"ERROR: LIST must be aa:bb:cc:dd:ee:ff|name|access|addresses entries separated by ';'"); return; }
    e = malloc(DEV_MAX * sizeof(*e));
    cur = malloc(DEV_MAX * sizeof(*cur));	/* for the addresses the page keeps as they are */
    if (!e || !cur) { free(e); free(cur); WEB_printf(req,"ERROR: insufficient memory"); return; }
    ncur = dev_load(cur);
    dev_nets_load(&nets);
    n = dev_api_parse(list, e, DEV_MAX, &nets, cur, ncur, err, sizeof(err));
    free(cur);
    if (n < 0) { free(e); WEB_printf(req,"ERROR: %s", err); return; }
    if (devices_ui_save(req, e, n)) { free(e); return; }
    free(e);
    diag_printf("Devices list: %d devices saved from the page\n", n);
    WEB_printf(req,"OK");
}

/* ACTION=client&OP=disconnect|allow|block|default|access|name|fixip|remove&MAC=aa:bb:cc:dd:ee:ff[&NAME=..][&IP=..]
 * [&ACC=..][&NET=1-7, the network the client is on] */
static void devices_ui_client(http_req *req)
{
    extern int wlan_drv_set(const char *ifn, const char *cmd);
    char *op = WEB_query(req,"OP"), *mac = WEB_query(req,"MAC"), *name = WEB_query(req,"NAME"), *ip = WEB_query(req,"IP");
    char *acc = WEB_query(req,"ACC"), *net = WEB_query(req,"NET");
    struct dev_nets nets;
    char ms[18], cmd[40], ifn[8], err[160];
    struct dev_ent *e;
    unsigned char m[6];
    int i, n;

    if (!op || (strcmp(op,"disconnect") && strcmp(op,"allow") && strcmp(op,"block") && strcmp(op,"default") &&
        strcmp(op,"access") && strcmp(op,"name") && strcmp(op,"fixip") && strcmp(op,"remove"))) { WEB_printf(req,"ERROR: OP must be disconnect, allow, block, default, access, name, fixip or remove"); return; }
    if (acl_mac_parse(mac, m)) { WEB_printf(req,"ERROR: MAC must be aa:bb:cc:dd:ee:ff"); return; }
    acl_mac_format(m, ms);
    if (!strcmp(op,"disconnect")) {
        for (i = 0; i < ACL_NETS; i++) {
            snprintf(ifn, sizeof(ifn), "ra%d", i);
            snprintf(cmd, sizeof(cmd), "DisConnectSta=%s", ms);
            wlan_drv_set(ifn, cmd);
        }
        diag_printf("Wi-Fi client %s disconnected from the page\n", ms);
        WEB_printf(req,"OK");
        return;
    }
    if (!strcmp(op,"name") && !name) { WEB_printf(req,"ERROR: NAME is needed (empty clears the name)"); return; }
    if (!strcmp(op,"fixip") && !ip) { WEB_printf(req,"ERROR: IP is needed (empty clears the fixed address)"); return; }
    e = malloc(DEV_MAX * sizeof(*e));
    if (!e) { WEB_printf(req,"ERROR: insufficient memory"); return; }
    n = dev_load(e);
    dev_nets_load(&nets);
    n = dev_op(e, n, DEV_MAX, &nets, op, m, name, !strcmp(op,"access") ? acc : ip, net ? atoi(net) : 0, err, sizeof(err));
    if (n < 0) { free(e); WEB_printf(req,"ERROR: %s", err); return; }
    if (devices_ui_save(req, e, n)) { free(e); return; }
    free(e);
    diag_printf("Device %s: %s from the page\n", ms, op);
    WEB_printf(req,"OK");
}

/* ACTION=wifiaccess&ALLOW_NETS="2,3": the networks open only to the allowed devices; empty: every
 * network open to everyone except the blocked devices */
static void devices_ui_nets(http_req *req)
{
    extern void wlan_apply_runtime(void);
    char *nets = WEB_query(req,"ALLOW_NETS"), err[160], txt[16];
    struct dev_ent *e;
    unsigned char me[6];
    unsigned int bits;
    int n, me_net;

    if (!nets || acl_nets_check(nets)) { WEB_printf(req,"ERROR: ALLOW_NETS must be empty or networks 1-%d separated by commas, each once", ACL_NETS); return; }
    bits = acl_nets_parse(nets);
    e = malloc(DEV_MAX * sizeof(*e));
    if (!e) { WEB_printf(req,"ERROR: insufficient memory"); return; }
    n = dev_load(e);
    me_net = wifi_ui_requester(req, me);
    if (acl_lockout(bits, e, n, me_net, me, err, sizeof(err))) { free(e); WEB_printf(req,"ERROR: %s", err); return; }
    free(e);
    acl_nets_format(bits, txt);
    if (CFG_set_str(CFG_SYS_WIFI_ALLOWNET, txt) < 0) { WEB_printf(req,"ERROR: settings could not be applied"); return; }
    if (cfg_commit_save()) { WEB_printf(req,"ERROR: saving to flash failed"); return; }
    wlan_apply_runtime();
    diag_printf("Wi-Fi networks only for the allowed devices: %s (from the page)\n", txt[0] ? txt : "none");
    WEB_printf(req,"OK");
}

void CGI_system_apply(http_req *req)
{
    char *action = WEB_query(req,"ACTION");
    if (req->method != METHOD_POST) { WEB_printf(req,"ERROR: POST required"); return; }
    if (cfg_page_stale(req)) return;
    if (wifi_ui_busy) { WEB_printf(req,"ERROR: configuration is busy"); return; }
    if (action && !strcmp(action,"reboot")) {
        WEB_printf(req,"OK");
        restart_reason_set(RR_REQUESTED, 0);
        mon_snd_cmd(MON_CMD_REBOOT);
    } else if (action && !strcmp(action,"factory")) {
        WEB_printf(req,"OK");
        CGI_reset_default();
    } else if (action && !strcmp(action,"name")) {
        /* device name: DHCP host name (SYS_NAME) and mDNS name (<name>.local) together; letters, digits and '-', 1-63 */
        char *name = WEB_query(req,"NAME");
        struct cfg_undo *undo = NULL;
        if (!device_name_valid(name)) { WEB_printf(req,"ERROR: NAME must be 1-63 letters, digits or '-' (not at the ends)"); return; }
        if (cfg_undo_set(&undo, CFG_SYS_NAME, name) < 0 || cfg_undo_set(&undo, CFG_SYS_MDNS_NAME, name) < 0) { cfg_undo_run(&undo); WEB_printf(req,"ERROR: settings could not be applied"); return; }
        cfg_undo_free(&undo);
        if (cfg_commit_save()) { WEB_printf(req,"ERROR: saving to flash failed"); return; }
        /* the DHCP host name is sent when the uplink address is requested: restart to apply it */
        WEB_printf(req,"OK");
        restart_reason_set(RR_REQUESTED, 0);
        mon_snd_cmd(MON_CMD_REBOOT);
    } else if (action && !strcmp(action,"time")) {
        /* local time offset from UTC in minutes, for the network schedule */
        /* also accepts "EU:<minutes>" (0, 60, 120): automatic EU summer time */
        char *tz = WEB_query(req,"TZ"), *end, *ntp;
        struct cfg_undo *undo = NULL;
        int eu = tz && !strncmp(tz, "EU:", 3);
        long v = tz ? strtol(eu ? tz + 3 : tz, &end, 10) : 0;
        if (!tz || !*tz || (eu && !tz[3]) || *end || v < -720 || v > 840 || (eu && v != 0 && v != 60 && v != 120)) { WEB_printf(req,"ERROR: TZ must be minutes from UTC, -720 to 840 (for example -180), or EU:0, EU:60, EU:120"); return; }
        /* time server asked before the built-in ones; absent keeps the saved one */
        ntp = WEB_query(req,"NTP");
        if (ntp && !time_server_ok(ntp)) { WEB_printf(req,"ERROR: NTP must be a host name or an IPv4 address, up to %d characters, or empty", TIME_SERVER_MAX); return; }
        if (cfg_undo_set(&undo, CFG_SYS_TZ_OFFSET, tz) < 0 || (ntp && cfg_undo_set(&undo, CFG_SYS_NTPSRV, ntp) < 0)) { cfg_undo_run(&undo); WEB_printf(req,"ERROR: settings could not be applied"); return; }
        cfg_undo_free(&undo);
        if (cfg_commit_save()) { WEB_printf(req,"ERROR: saving to flash failed"); return; }
        WEB_printf(req,"OK");
    } else if (action && !strcmp(action,"log")) {
        /* remote syslog server for the console log; empty turns it off */
        extern int logbuf_parse_server(const char *s, unsigned long *ip, unsigned short *port);
        char *srv = WEB_query(req,"SERVER");
        unsigned long ip;
        unsigned short port;
        if (!srv || (*srv && (strlen(srv) > 21 || logbuf_parse_server(srv, &ip, &port)))) { WEB_printf(req,"ERROR: SERVER must be an IPv4 address with an optional :port (default 514), or empty"); return; }
        if (CFG_set_str(CFG_SYS_LOG_SERVER, srv) < 0) { WEB_printf(req,"ERROR: settings could not be applied"); return; }
        if (cfg_commit_save()) { WEB_printf(req,"ERROR: saving to flash failed"); return; }
        WEB_printf(req,"OK");
    } else if (action && !strcmp(action,"telnet")) {
        /* Telnet switch: "on" follows the usual rules (admin password and WPA2), "off" turns it off */
        char *v = WEB_query(req,"TELNET");
        if (!v || (strcmp(v,"on") && strcmp(v,"off"))) { WEB_printf(req,"ERROR: TELNET must be on or off"); return; }
        if (CFG_set_str(CFG_SYS_TELNET_OFF, strcmp(v,"off") ? "" : "1") < 0) { WEB_printf(req,"ERROR: settings could not be applied"); return; }
        if (cfg_commit_save()) { WEB_printf(req,"ERROR: saving to flash failed"); return; }
        WEB_printf(req,"OK");
    } else if (action && !strcmp(action,"logging")) {
        /* SERIAL=<minutes 0-120>: serial console active for that long after the start and
         * after the last character received, then silent (init/logbuf.c); 0 = always active;
         * DRIVER=0..4: Wi-Fi driver message level, applied now and kept (also after a restart) */
        extern void logbuf_serial_quiet(int minutes);
        extern unsigned long RTDebugLevel;
        char *serial = WEB_query(req,"SERIAL"), *drv = WEB_query(req,"DRIVER");
        char *end = NULL, mbuf[8];
        struct cfg_undo *undo = NULL;
        long minutes = serial ? strtol(serial, &end, 10) : -1;
        if (!serial || !serial[0] || *end || minutes < 0 || minutes > 120) { WEB_printf(req,"ERROR: SERIAL must be 0 to 120 minutes"); return; }
        if (!drv || drv[0] < '0' || drv[0] > '4' || drv[1]) { WEB_printf(req,"ERROR: DRIVER must be 0 to 4"); return; }
        snprintf(mbuf, sizeof(mbuf), "%ld", minutes);
        if (cfg_undo_set(&undo, CFG_SYS_SERIAL_QUIET, mbuf) < 0 ||
            cfg_undo_set(&undo, CFG_SYS_DRV_LOG, drv) < 0) { cfg_undo_run(&undo); WEB_printf(req,"ERROR: settings could not be applied"); return; }
        cfg_undo_free(&undo);
        if (cfg_commit_save()) { WEB_printf(req,"ERROR: saving to flash failed"); return; }
        logbuf_serial_quiet((int)minutes);
        RTDebugLevel = (unsigned long)(drv[0] - '0');
        diag_printf("logging: serial console quiet after %ld min (0 = always active), Wi-Fi driver level %c\n", minutes, drv[0]);
        WEB_printf(req,"OK");
    } else if (action && !strcmp(action,"region")) {
        /* 2.4 GHz Wi-Fi region (allowed channels) and country code; the driver reads it at start */
        static const struct { const char *code; const char *region; } regions[] = {
            { "IT", "1" }, { "DE", "1" }, { "FR", "1" }, { "ES", "1" }, { "GB", "1" },
            { "BR", "1" }, { "CN", "1" }, { "US", "0" }, { "CA", "0" }, { "JP", "5" },
        };
        char *code = WEB_query(req,"COUNTRY");
        int i, n = sizeof(regions) / sizeof(regions[0]);
        struct cfg_undo *undo = NULL;
        for (i = 0; i < n; i++)
            if (code && !strcmp(code, regions[i].code)) break;
        if (i == n) { WEB_printf(req,"ERROR: COUNTRY must be one of IT DE FR ES GB BR CN US CA JP"); return; }
        if (cfg_undo_set(&undo, CFG_WLN_CountryRegion, (char *)regions[i].region) < 0 ||
            cfg_undo_set(&undo, CFG_WLN_CountryCode, (char *)regions[i].code) < 0) { cfg_undo_run(&undo); WEB_printf(req,"ERROR: settings could not be applied"); return; }
        {
            /* saved channel outside the new region (for example 13 when moving to US): first allowed channel */
            char cv[CFG_STR_MAX_SZ + 1];
            int first, last, c;
            wifi_region_channels(&first, &last);
            cv[0] = '\0'; CFG_get_str(CFG_WLN_Channel, cv);
            c = atoi(cv);
            if (c && (c < first || c > last)) {
                sprintf(cv, "%d", first);
                if (cfg_undo_set(&undo, CFG_WLN_Channel, cv) < 0) { cfg_undo_run(&undo); WEB_printf(req,"ERROR: settings could not be applied"); return; }
            }
        }
        cfg_undo_free(&undo);
        if (cfg_commit_save()) { WEB_printf(req,"ERROR: saving to flash failed"); return; }
        WEB_printf(req,"OK");
        mon_snd_cmd(MON_CMD_REBOOT);
    } else if (action && !strcmp(action,"address")) {
        /* device address on the repeated network: MODE=auto (DHCP) or static (IP, MASK, GW, DNS) */
        char *mode = WEB_query(req,"MODE");
        struct cfg_undo *undo = NULL;
        if (mode && !strcmp(mode,"auto")) {
            if (cfg_undo_set(&undo, CFG_SYS_LAN_STATIC, "") < 0 || cfg_undo_set(&undo, CFG_DNS_FIX, "0") < 0) { cfg_undo_run(&undo); WEB_printf(req,"ERROR: settings could not be applied"); return; }
        } else if (mode && !strcmp(mode,"static")) {
            char *ip = WEB_query(req,"IP"), *mask = WEB_query(req,"MASK"), *gw = WEB_query(req,"GW"), *dns = WEB_query(req,"DNS");
            struct in_addr a_ip, a_mask, a_gw, a_dns;
            unsigned long m, inv;
            if (!ip || !ipv4_aton_strict(ip, &a_ip) || !a_ip.s_addr) { WEB_printf(req,"ERROR: IP must be an IPv4 address"); return; }
            if (!mask || !ipv4_aton_strict(mask, &a_mask)) { WEB_printf(req,"ERROR: MASK must be a netmask such as 255.255.255.0"); return; }
            m = ntohl(a_mask.s_addr); inv = ~m;
            if (!m || (inv & (inv + 1))) { WEB_printf(req,"ERROR: MASK must be a netmask such as 255.255.255.0"); return; }
            if ((ntohl(a_ip.s_addr) & inv) == 0 || (ntohl(a_ip.s_addr) & inv) == inv) { WEB_printf(req,"ERROR: IP is the network or broadcast address of that netmask"); return; }
            if (!gw || !ipv4_aton_strict(gw, &a_gw) || !a_gw.s_addr || (a_gw.s_addr & a_mask.s_addr) != (a_ip.s_addr & a_mask.s_addr) || a_gw.s_addr == a_ip.s_addr) { WEB_printf(req,"ERROR: GW must be the main router address, in the same network as IP"); return; }
            if (!dns || !*dns) dns = gw;
            if (!ipv4_aton_strict(dns, &a_dns) || !a_dns.s_addr) { WEB_printf(req,"ERROR: DNS must be an IPv4 address, or empty to use the gateway"); return; }
            if (cfg_undo_set(&undo, CFG_LAN_IP, ip) < 0 || cfg_undo_set(&undo, CFG_LAN_MSK, mask) < 0 || cfg_undo_set(&undo, CFG_LAN_GW, gw) < 0 ||
                cfg_undo_set(&undo, CFG_DNS_SVR + 1, dns) < 0 || cfg_undo_set(&undo, CFG_DNS_FIX, "1") < 0 || cfg_undo_set(&undo, CFG_SYS_LAN_STATIC, "1") < 0) { cfg_undo_run(&undo); WEB_printf(req,"ERROR: settings could not be applied"); return; }
        } else { WEB_printf(req,"ERROR: MODE must be auto or static"); return; }
        cfg_undo_free(&undo);
        if (cfg_commit_save()) { WEB_printf(req,"ERROR: saving to flash failed"); return; }
        WEB_printf(req,"OK");
        mon_snd_cmd(MON_CMD_REBOOT);
    } else if (action && !strcmp(action,"uplink_wd")) {
        /* minutes without the main router before a restart (0 = never) */
        char *m = WEB_query(req,"MINUTES"), *end = NULL;
        long v = m && *m ? strtol(m, &end, 10) : -1;
        if (!m || !*m || *end || (v != 0 && (v < 2 || v > 120))) { WEB_printf(req,"ERROR: MINUTES must be 0 (off) or 2-120"); return; }
        if (CFG_set_str(CFG_SYS_UPLINK_WD, m) < 0) { WEB_printf(req,"ERROR: settings could not be applied"); return; }
        if (cfg_commit_save()) { WEB_printf(req,"ERROR: saving to flash failed"); return; }
        WEB_printf(req,"OK");
    } else if (action && !strcmp(action,"diag")) {
        /* diagnostics: name resolution (if not an address) and 3 pings; empty HOST = gateway */
        extern int net_ping_test(unsigned int dst, int seq, int ping_time);
        char *host = WEB_query(req,"HOST"), gw[16];
        struct in_addr a;
        unsigned int dst;
        int i, ok = 0, n = host ? (int)strlen(host) : 0;
        if (n > 63) { WEB_printf(req,"ERROR: HOST must be an address or a name up to 63 characters"); return; }
        for (i = 0; i < n; i++)
            if (!isalnum((unsigned char)host[i]) && host[i] != '.' && host[i] != '-') { WEB_printf(req,"ERROR: HOST must be an address or a name (letters, digits, '.' and '-')"); return; }
        if (!n) {
            if (!SYS_lan_gw) { WEB_printf(req,"ERROR: no gateway yet"); return; }
            a.s_addr = SYS_lan_gw;
            strcpy(gw, inet_ntoa(a));
            host = gw;
        }
        dst = (unsigned int)nstr2ip(host);	/* implicitly declared earlier in this file */
        if (!dst) { WEB_printf(req,"OK\n%s: name not resolved (DNS)\n", host); return; }
        a.s_addr = dst;
        WEB_printf(req, "OK\n%s%s%s\n", host, strcmp(host, inet_ntoa(a)) ? " = " : "", strcmp(host, inet_ntoa(a)) ? inet_ntoa(a) : "");
        for (i = 0; i < 3; i++) {
            int rtt = net_ping_test(dst, i, 1000);
            if (rtt < 0)
                WEB_printf(req, "ping %d: no reply\n", i + 1);
            else {
                /* rtt counts 10 ms system ticks: 0 means a reply within the same tick */
                if (rtt == 0)
                    WEB_printf(req, "ping %d: <10 ms\n", i + 1);
                else
                    WEB_printf(req, "ping %d: %d ms\n", i + 1, rtt * 10);
                ok++;
            }
        }
        WEB_printf(req, "%d of 3 replies\n", ok);
    } else if (action && !strcmp(action,"netoff")) {
        /* Wi-Fi networks switched off: OFF = their numbers, e.g. "1,3" (empty = all on).
         * Network 1 becomes hidden and closed (the uplink needs it), 2-7 go down. At once. */
        extern void wlan_apply_runtime(void);
        extern void sched_net_apply(void);
        extern void group_restart_if_pending(void);
        char *off = WEB_query(req,"OFF"), out[16], was[16];
        int k, n = 0, seen = 0;
        if (!off || strlen(off) > 13) { WEB_printf(req,"ERROR: OFF must be network numbers 1-7 separated by ',' (empty: all on)"); return; }
        out[0] = 0;
        for (k = 0; off[k]; k++) {
            if (off[k] == ',') continue;
            if (off[k] < '1' || off[k] > '7' || (off[k + 1] && off[k + 1] != ',')) { WEB_printf(req,"ERROR: OFF must be network numbers 1-7 separated by ',' (empty: all on)"); return; }
            if (seen & (1 << (off[k] - '0'))) continue;
            seen |= 1 << (off[k] - '0');
        }
        for (k = 1; k <= 7; k++)
            if (seen & (1 << k)) {
                char d[2];
                d[0] = (char)('0' + k); d[1] = 0;
                if (n++) strcat(out, ",");
                strcat(out, d);
            }
        was[0] = 0;
        CFG_get_strn(CFG_SYS_NET_OFF, was, sizeof was);
        if (CFG_set_str(CFG_SYS_NET_OFF, out) < 0) { WEB_printf(req,"ERROR: settings could not be applied"); return; }
        if (cfg_commit_save()) { WEB_printf(req,"ERROR: saving to flash failed"); return; }
        wlan_apply_runtime();	/* network 1 */
        sched_net_apply();		/* networks 2-7 */
        if (strcmp(was, out)) group_restart_if_pending();
        diag_printf("Wi-Fi networks switched off: %s\n", out[0] ? out : "none");
        WEB_printf(req,"OK");
    } else if (action && !strcmp(action,"counters")) {
        /* zero the interface traffic totals (the page also clears its own history) */
        extern void netif_totals_reset(void);
        netif_totals_reset();
        diag_printf("traffic counters reset from the page\n");
        WEB_printf(req,"OK");
    } else if (action && !strcmp(action,"trace")) {
        /* one traceroute hop per request (the page asks TTL 1, 2, ... and shows each row):
         * "OK\n<address of HOST>\n<ttl> <router or *> <ms or -> <1 when HOST answered>" */
        extern int icmp_trace_hop(unsigned int dst, int ttl, int seq, int timeout, unsigned int *from, int *rtt);
        char *host = WEB_query(req,"HOST"), *t = WEB_query(req,"TTL"), *end = NULL, gw[16], dsts[16];
        struct in_addr a;
        unsigned int dst, from = 0;
        int i, r = -1, rtt = 0, n = host ? (int)strlen(host) : 0;
        long ttl = t && *t ? strtol(t, &end, 10) : -1;
        if (!t || !*t || *end || ttl < 1 || ttl > 30) { WEB_printf(req,"ERROR: TTL must be 1-30"); return; }
        if (n > 63) { WEB_printf(req,"ERROR: HOST must be an address or a name up to 63 characters"); return; }
        for (i = 0; i < n; i++)
            if (!isalnum((unsigned char)host[i]) && host[i] != '.' && host[i] != '-') { WEB_printf(req,"ERROR: HOST must be an address or a name (letters, digits, '.' and '-')"); return; }
        if (!n) {
            if (!SYS_lan_gw) { WEB_printf(req,"ERROR: no gateway yet"); return; }
            a.s_addr = SYS_lan_gw;
            strcpy(gw, inet_ntoa(a));
            host = gw;
        }
        {
            /* the page asks one hop per request with the same HOST: the name is resolved
             * once and kept for a minute, not looked up again for every hop */
            static char trace_host[64];
            static unsigned int trace_dst;
            static cyg_tick_count_t trace_at;
            cyg_tick_count_t now_t = cyg_current_time();
            if (trace_dst && !strcmp(host, trace_host) && now_t - trace_at < 6000)
                dst = trace_dst;
            else {
                dst = (unsigned int)nstr2ip(host);
                if (dst) {
                    snprintf(trace_host, sizeof trace_host, "%s", host);
                    trace_dst = dst;
                    trace_at = now_t;
                }
            }
        }
        if (!dst) { WEB_printf(req,"ERROR: %s: name not resolved (DNS)", host); return; }
        a.s_addr = dst;
        strcpy(dsts, inet_ntoa(a));
        /* two probes, 1 s each: the second only when the first got no answer */
        for (i = 0; i < 2 && r < 0; i++)
            r = icmp_trace_hop(dst, (int)ttl, (int)ttl * 2 + i, 1000, &from, &rtt);
        a.s_addr = from;
        if (r < 0)
            WEB_printf(req, "OK\n%s\n%ld * - 0\n", dsts, ttl);
        else
            WEB_printf(req, "OK\n%s\n%ld %s %d %d\n", dsts, ttl, inet_ntoa(a), rtt, r == 1 || from == dst);
    } else if (action && !strcmp(action,"rescue")) {
        /* rescue address next to the LAN address: "a.b.c.d/prefix" (8-30), empty = 192.168.11.1/24 */
        extern int net_extra_parse(const char *s, unsigned long *ip, unsigned long *mask);
        extern int net_extra_rescue_net(unsigned long ip, unsigned long mask);
        char *addr = WEB_query(req,"ADDRESS"), *wait = WEB_query(req,"WAIT");
        unsigned long ip, mask, h, lan = 0;
        char val[CFG_STR_MAX_SZ + 1];
        int n;
        struct cfg_undo *undo = NULL;
        if (!addr) { WEB_printf(req,"ERROR: ADDRESS must be a.b.c.d/prefix (8-30), or empty for 192.168.11.1/24"); return; }
        /* optional: when the rescue address becomes the device's address without a DHCP lease */
        if (wait && strcmp(wait,"now") && strcmp(wait,"30") && strcmp(wait,"120") && strcmp(wait,"off")) { WEB_printf(req,"ERROR: WAIT must be now, 30, 120 or off"); return; }
        if (*addr) {
            if (strlen(addr) > 18 || net_extra_parse(addr, &ip, &mask)) { WEB_printf(req,"ERROR: ADDRESS must be a.b.c.d/prefix (8-30), not the network or broadcast address"); return; }
            h = ntohl(ip);
            if ((h >> 24) == 0 || (h >> 24) == 127 || (h >> 24) >= 224 || (h >> 16) == 0xa9fe) { WEB_printf(req,"ERROR: ADDRESS must be a private or unicast address (not 0.x, 127.x, 169.254.x or multicast)"); return; }
        } else net_extra_parse("192.168.11.1/24", &ip, &mask);
        /* the NAT network would keep the range and the device would have no rescue address
         * (init/lan_start.c). With the LAN of the router modes in that range it is not added anyway */
        if (wifi_ui_is_router() || wifi_ui_is_gateway()) { val[0] = '\0'; CFG_get_str(CFG_LAN_IP, val); lan = inet_addr(val); }
        if ((!lan || (lan & mask) != (ip & mask)) && (n = net_extra_rescue_net(ip, mask)) != 0) { WEB_printf(req,"ERROR: ADDRESS: the rescue address %s is in the range of network %d: choose another rescue address, or change the range of network %d first", *addr ? addr : "192.168.11.1/24", n, n); return; }
        if (cfg_undo_set(&undo, CFG_SYS_RESCUE_IP, addr) < 0 ||
            (wait && cfg_undo_set(&undo, CFG_SYS_RESCUE_WAIT, strcmp(wait,"now") ? wait : "") < 0)) { cfg_undo_run(&undo); WEB_printf(req,"ERROR: settings could not be applied"); return; }
        cfg_undo_free(&undo);
        if (cfg_commit_save()) { WEB_printf(req,"ERROR: saving to flash failed"); return; }
        WEB_printf(req,"OK");
        mon_snd_cmd(MON_CMD_REBOOT);
    } else if (action && !strcmp(action,"radio")) {
        /* transmit power (100/75/50/25 %) and channel width (0 = 20 MHz, 1 = 20/40 MHz) */
        /* optional channel, among those of the saved Wi-Fi region: the page does not send it
         * when the Wi-Fi uplink decides it */
        /* optional: radio mode (9 b/g/n, 7 g/n, 6 n only) with the basic rates that go
         * with it (1-11 Mbps with 802.11b, 6/12/24 Mbps without: beacons and management
         * frames take far less air time), protection (0 auto, 1 on, 2 off) and short
         * guard interval (1 on, 0 off) */
        char *p = WEB_query(req,"TXPOWER"), *bw = WEB_query(req,"BW"), *ch = WEB_query(req,"CHANNEL"), *end = NULL;
        char *mode = WEB_query(req,"MODE"), *prot = WEB_query(req,"PROT"), *gi = WEB_query(req,"GI");
        struct cfg_undo *undo = NULL;
        if (!p || (strcmp(p,"100") && strcmp(p,"75") && strcmp(p,"50") && strcmp(p,"25"))) { WEB_printf(req,"ERROR: TXPOWER must be 100, 75, 50 or 25"); return; }
        if (!bw || (strcmp(bw,"0") && strcmp(bw,"1"))) { WEB_printf(req,"ERROR: BW must be 0 (20 MHz) or 1 (20/40 MHz)"); return; }
        if (ch && *ch) {
            long c = strtol(ch, &end, 10);
            int first, last;
            wifi_region_channels(&first, &last);
            if (*end || c < first || c > last) { WEB_printf(req,"ERROR: CHANNEL must be %d-%d (Wi-Fi region)", first, last); return; }
        }
        if (mode && *mode && strcmp(mode,"9") && strcmp(mode,"7") && strcmp(mode,"6")) { WEB_printf(req,"ERROR: MODE must be 9 (b/g/n), 7 (g/n) or 6 (n only)"); return; }
        if (prot && *prot && strcmp(prot,"0") && strcmp(prot,"1") && strcmp(prot,"2")) { WEB_printf(req,"ERROR: PROT must be 0 (auto), 1 (on) or 2 (off)"); return; }
        if (gi && *gi && strcmp(gi,"0") && strcmp(gi,"1")) { WEB_printf(req,"ERROR: GI must be 1 (short) or 0 (long)"); return; }
        /* nothing is written before every field has been checked */
        if ((ch && *ch && cfg_undo_set(&undo, CFG_WLN_Channel, ch) < 0) ||
            (mode && *mode && (cfg_undo_set(&undo, CFG_WLN_WirelessMode, mode) < 0 ||
                cfg_undo_set(&undo, CFG_WLN_BasicRate, !strcmp(mode,"9") ? "15" : "336") < 0)) ||
            (prot && *prot && cfg_undo_set(&undo, CFG_WLN_BGProtection, prot) < 0) ||
            (gi && *gi && cfg_undo_set(&undo, CFG_WLN_HT_GI, gi) < 0) ||
            cfg_undo_set(&undo, CFG_WLN_TxPower, p) < 0 || cfg_undo_set(&undo, CFG_WLN_HT_BW, bw) < 0) { cfg_undo_run(&undo); WEB_printf(req,"ERROR: settings could not be applied"); return; }
        cfg_undo_free(&undo);
        if (cfg_commit_save()) { WEB_printf(req,"ERROR: saving to flash failed"); return; }
        WEB_printf(req,"OK");
        mon_snd_cmd(MON_CMD_REBOOT);
    } else if (action && !strcmp(action,"clientlimits")) {
        /* clients of the device's networks, applied at once (init/lan_start.c):
         * RSSI=<7 values a;b;...;g, one per network, each 0 off or -90..-60 dBm> minimum signal; DOWN/UP=<0 off, or 1..200 Mbps> per client */
        extern void wlan_apply_runtime(void);
        char *rs = WEB_query(req,"RSSI"), *dn = WEB_query(req,"DOWN"), *upl = WEB_query(req,"UP"), *end = NULL;
        long d, u;
        char rb[ACL_NETS * 4 + 1], db[8], ub[8];
        struct cfg_undo *undo = NULL;
        if (!rs || rssi_net_parse(rs, rb, sizeof(rb)) < 0) { WEB_printf(req,"ERROR: RSSI must be 7 values separated by ';', each 0 (off) or -90 to -60"); return; }
        d = dn && *dn ? strtol(dn, &end, 10) : -1;
        if (!dn || !*dn || *end || d < 0 || d > 200) { WEB_printf(req,"ERROR: DOWN must be 0 (no limit) to 200 Mbps"); return; }
        u = upl && *upl ? strtol(upl, &end, 10) : -1;
        if (!upl || !*upl || *end || u < 0 || u > 200) { WEB_printf(req,"ERROR: UP must be 0 (no limit) to 200 Mbps"); return; }
        snprintf(db, sizeof(db), "%ld", d);
        snprintf(ub, sizeof(ub), "%ld", u);
        if (cfg_undo_set(&undo, CFG_SYS_RSSI_NET, rb) < 0 || cfg_undo_set(&undo, CFG_SYS_RSSI_MIN, "") < 0 || cfg_undo_set(&undo, CFG_SYS_RATE_DOWN, d ? db : "") < 0 ||
            cfg_undo_set(&undo, CFG_SYS_RATE_UP, u ? ub : "") < 0) { cfg_undo_run(&undo); WEB_printf(req,"ERROR: settings could not be applied"); return; }
        cfg_undo_free(&undo);
        if (cfg_commit_save()) { WEB_printf(req,"ERROR: saving to flash failed"); return; }
        wlan_apply_runtime();
        WEB_printf(req,"OK");
    } else if (action && !strcmp(action,"client")) {
        /* one device: disconnect, or a change merged into its entry of the devices list */
        devices_ui_client(req);
    } else if (action && !strcmp(action,"devices")) {
        /* the whole devices list (names, fixed addresses, access) */
        devices_ui_list(req);
    } else if (action && !strcmp(action,"wifiaccess")) {
        /* the networks open only to the allowed devices */
        devices_ui_nets(req);
    } else if (action && !strcmp(action,"reboot_at")) {
        /* scheduled restart every day at HH:MM (local time); empty = off */
        extern int sched_hhmm(const char *s);
        char *at = WEB_query(req,"AT");
        if (!at || (*at && sched_hhmm(at) < 0)) { WEB_printf(req,"ERROR: AT must be HH:MM (00:00-23:59), or empty to turn it off"); return; }
        if (CFG_set_str(CFG_SYS_REBOOT_AT, at) < 0) { WEB_printf(req,"ERROR: settings could not be applied"); return; }
        if (cfg_commit_save()) { WEB_printf(req,"ERROR: saving to flash failed"); return; }
        WEB_printf(req,"OK");
    } else if (action && !strcmp(action,"led")) {
        /* LEDs: on, off, or off inside a daily window HH:MM-HH:MM (local time); LED functions
         * LED1..LED5 = "<pin>;<high|low>;<function>" or empty (init/led_func.c). An absent
         * field keeps its saved value; at least one is needed. Applied at once. */
        extern int sched_led_parse(const char *s, int *mode, int *from, int *to);
        extern void sched_led_apply(void);
        static const int led_ids[LED_ENTRIES] = { CFG_SYS_LED1, CFG_SYS_LED2, CFG_SYS_LED3, CFG_SYS_LED4, CFG_SYS_LED5 };
        struct cfg_undo *undo = NULL;
        struct led_entry le[LED_ENTRIES];
        char *led = WEB_query(req,"LED"), *q[LED_ENTRIES], cur[CFG_STR_MAX_SZ + 1], key[8], err[96], val[24];
        int mode = 0, from, to, i, any = 0;
        for (i = 0; i < LED_ENTRIES; i++) {
            sprintf(key, "LED%d", i + 1);
            q[i] = WEB_query(req, key);
            any |= q[i] != NULL;
        }
        if (led ? sched_led_parse(led, &mode, &from, &to) != 0 : !any) { WEB_printf(req,"ERROR: LED must be on, off or HH:MM-HH:MM (off inside that window, two different times)"); return; }
        for (i = 0; i < LED_ENTRIES; i++) {
            cur[0] = '\0';
            if (!q[i]) CFG_get_str(led_ids[i], cur);	/* a saved entry that no longer reads is dropped */
            if (led_entry_parse(q[i] ? q[i] : cur, &le[i]) && q[i]) { WEB_printf(req,"ERROR: LED%d must be empty or <pin 0-%d>;<high|low>;<hardware|off|on|uplink|signal|clients|activity>", i + 1, LED_PIN_MAX); return; }
        }
        if (led_entries_check(le, LED_ENTRIES, led_gpio1_mode(), err, sizeof(err))) { WEB_printf(req,"ERROR: %s", err); return; }
        {
            /* a pin of a button (init/btn_func.c) cannot drive an LED */
            static const int btn_ids[BTN_ENTRIES] = { CFG_SYS_BTN1, CFG_SYS_BTN2 };
            struct btn_entry be;
            int j;
            for (j = 0; j < BTN_ENTRIES; j++) {
                cur[0] = '\0'; CFG_get_str(btn_ids[j], cur);
                btn_entry_parse(cur, &be);
                for (i = 0; be.pin >= 0 && i < LED_ENTRIES; i++)
                    if (le[i].pin == be.pin) { WEB_printf(req,"ERROR: LED %d: GPIO %d is used by button %d", i + 1, be.pin, j + 1); return; }
            }
        }
        if (led && cfg_undo_set(&undo, CFG_SYS_LED, mode == 0 ? "" : led) < 0) { cfg_undo_run(&undo); WEB_printf(req,"ERROR: settings could not be applied"); return; }
        for (i = 0; i < LED_ENTRIES; i++) {
            led_entry_format(&le[i], val, sizeof(val));
            if (cfg_undo_set(&undo, led_ids[i], val) < 0) { cfg_undo_run(&undo); WEB_printf(req,"ERROR: settings could not be applied"); return; }
        }
        cfg_undo_free(&undo);
        if (cfg_commit_save()) { WEB_printf(req,"ERROR: saving to flash failed"); return; }
        sched_led_apply();
        WEB_printf(req,"OK");
    } else if (action && !strcmp(action,"button")) {
        /* buttons (init/btn_func.c): BTN_RST = short-press action of the reset button
         * (none|reboot|leds|uplink; held 5 s it always restores the factory defaults);
         * BTN1..BTN2 = "<pin>;<low|high>;<short action>;<long action>" or empty. An absent field
         * keeps its saved value; at least one is needed. Applied at once. */
        extern void btn_reload(void);
        static const int btn_ids[BTN_ENTRIES] = { CFG_SYS_BTN1, CFG_SYS_BTN2 };
        static const int led_ids[LED_ENTRIES] = { CFG_SYS_LED1, CFG_SYS_LED2, CFG_SYS_LED3, CFG_SYS_LED4, CFG_SYS_LED5 };
        struct cfg_undo *undo = NULL;
        struct btn_entry be[BTN_ENTRIES];
        struct led_entry le;
        char *rst = WEB_query(req,"BTN_RST"), *q[BTN_ENTRIES], cur[CFG_STR_MAX_SZ + 1], key[8], err[96], val[40];
        int led_pins[LED_ENTRIES], i, any = rst != NULL;
        for (i = 0; i < BTN_ENTRIES; i++) {
            sprintf(key, "BTN%d", i + 1);
            q[i] = WEB_query(req, key);
            any |= q[i] != NULL;
        }
        if (!any) { WEB_printf(req,"ERROR: BTN_RST, BTN1 or BTN2 is needed"); return; }
        if (rst && btn_action_parse(rst) < 0) { WEB_printf(req,"ERROR: BTN_RST must be none, reboot, leds or uplink"); return; }
        for (i = 0; i < BTN_ENTRIES; i++) {
            cur[0] = '\0';
            if (!q[i]) CFG_get_str(btn_ids[i], cur);	/* a saved entry that no longer reads is dropped */
            if (btn_entry_parse(q[i] ? q[i] : cur, &be[i]) && q[i]) { WEB_printf(req,"ERROR: BTN%d must be empty or <pin 0-%d>;<low|high>;<none|reboot|leds|uplink>;<none|reboot|leds|uplink>", i + 1, BTN_PIN_MAX); return; }
        }
        for (i = 0; i < LED_ENTRIES; i++) {
            cur[0] = '\0'; CFG_get_str(led_ids[i], cur);
            led_entry_parse(cur, &le);
            led_pins[i] = le.pin;
        }
        if (btn_entries_check(be, BTN_ENTRIES, btn_gpio1_mode(), led_pins, LED_ENTRIES, err, sizeof(err))) { WEB_printf(req,"ERROR: %s", err); return; }
        if (rst && cfg_undo_set(&undo, CFG_SYS_BTN_RST, strcmp(rst, "reboot") ? rst : "") < 0) { cfg_undo_run(&undo); WEB_printf(req,"ERROR: settings could not be applied"); return; }
        for (i = 0; i < BTN_ENTRIES; i++) {
            btn_entry_format(&be[i], val, sizeof(val));
            if (cfg_undo_set(&undo, btn_ids[i], val) < 0) { cfg_undo_run(&undo); WEB_printf(req,"ERROR: settings could not be applied"); return; }
        }
        cfg_undo_free(&undo);
        if (cfg_commit_save()) { WEB_printf(req,"ERROR: saving to flash failed"); return; }
        btn_reload();
        WEB_printf(req,"OK");
    } else
        WEB_printf(req,"ERROR: ACTION must be reboot, factory, name, time, log, logging, telnet, region, address, rescue, uplink_wd, diag, trace, devices, netoff, counters, radio, clientlimits, client, wifiaccess, reboot_at, led or button");
}

/* "interfaces" items of device_state: the ports, and every configured Wi-Fi network (ra0..ra6,
 * net 1..7) with its SSID, type and state. A network switched off (by hand or by its schedule)
 * stays listed with its counters standing still; a network beyond BssidNum is left out. */
static void device_state_interfaces(http_req *req)
{
    extern int netif_counters(const char *name, unsigned long *rx_bytes, unsigned long *tx_bytes,
        unsigned long *rx_pkts, unsigned long *tx_pkts, unsigned long *errors, int *up);
    /* 64-bit totals since the start or the last reset, as [high, low] 32-bit halves */
    extern int netif_totals(const char *name, unsigned long *rx_hi, unsigned long *rx_lo,
        unsigned long *tx_hi, unsigned long *tx_lo);
    extern int wlan_net_off(int n);
    extern int sched_is_off(int n);
    extern int fw_rules_net_nat(int n);
    static const struct { const char *name, *label; int net; } ifs[] = {
        { "eth0", "Ethernet / LAN", 0 },
        { "ra0", "Wi-Fi access point", 1 }, { "ra1", "Wi-Fi access point", 2 },
        { "ra2", "Wi-Fi access point", 3 }, { "ra3", "Wi-Fi access point", 4 },
        { "ra4", "Wi-Fi access point", 5 }, { "ra5", "Wi-Fi access point", 6 },
        { "ra6", "Wi-Fi access point", 7 },
        { "apcli0", "Wi-Fi uplink", 0 }, { "eth1", "WAN", 0 },
    };
    char val[CFG_STR_MAX_SZ + 1];
    int i, count, first = 1;

    val[0] = 0; CFG_get_str(CFG_WLN_BssidNum, val);
    count = atoi(val);
    if (count < 1) count = 1;
    for (i = 0; i < (int)(sizeof(ifs) / sizeof(ifs[0])); i++) {
        unsigned long rb = 0, tb = 0, rp = 0, tp = 0, er = 0, rh = 0, rl = 0, th = 0, tl = 0;
        int net = ifs[i].net, up = 0;

        if (net > count) continue;
        /* a configured network keeps its row even without an interface */
        if (netif_counters(ifs[i].name, &rb, &tb, &rp, &tp, &er, &up) && !net) continue;
        if (netif_totals(ifs[i].name, &rh, &rl, &th, &tl)) { rh = th = 0; rl = rb; tl = tb; }
        WEB_printf(req, "%s{\"name\":\"%s\",\"label\":\"%s\",\"up\":%d,\"rx\":%lu,\"tx\":%lu,\"rx_total\":[%lu,%lu],\"tx_total\":[%lu,%lu],\"rx_pkts\":%lu,\"tx_pkts\":%lu,\"errors\":%lu",
            first ? "" : ",", ifs[i].name, ifs[i].label, up, rb, tb, rh, rl, th, tl, rp, tp, er);
        first = 0;
        if (net) {
            /* network 1 switched off stays up for the uplink: ask the setting too;
               off by schedule: the interface can stay up, ask the schedule */
            WEB_printf(req, ",\"net\":%d,\"nat\":%d,\"off\":%d,\"ssid\":", net, fw_rules_net_nat(net),
                !up || wlan_net_off(net) || sched_is_off(net));
            val[0] = 0; CFG_get_str(net_ssid_ids[net - 1], val);
            wifi_ui_json(req, val);
        }
        WEB_printf(req, "}");
    }
}

/* GET /device_state.html: CPU load, memory and interface counters (JSON) */
void CGI_device_state(http_req *req)
{
    extern int cpuload_web(unsigned int *load_1s, unsigned int *load_10s);
    struct mallinfo mi = mallinfo();
    unsigned int l1, l10;
    int warm = cpuload_web(&l1, &l10);
    WEB_printf(req, "{\"cpu_ready\":%d,\"cpu_1s\":%u,\"cpu_10s\":%u", warm == 0, l1, l10);
    {
        /* averages over 1, 5 and 15 minutes, tenths of a percent (cli/cmd_cpuload.c) */
        extern void cpuload_averages(unsigned int *m1, unsigned int *m5, unsigned int *m15);
        unsigned int m1, m5, m15;
        cpuload_averages(&m1, &m5, &m15);
        WEB_printf(req, ",\"cpu_1m\":%u,\"cpu_5m\":%u,\"cpu_15m\":%u", m1, m5, m15);
    }
    WEB_printf(req, ",\"mem_total\":%d,\"mem_free\":%d,\"mem_largest\":%d", mi.arena, mi.fordblks, mi.maxfree);
    {
        /* network buffers, open connections and firmware partition space */
        extern void net_buf_stats(unsigned int *mb_total, unsigned int *mb_used, unsigned int *mb_peak,
            unsigned int *cl_total, unsigned int *cl_used, unsigned int *cl_peak, unsigned long *drops,
            unsigned long *cl_drops);
        extern int fw_flash_usage(unsigned int *used, unsigned int *total);
        unsigned int mbt, mbu, mbp, clt, clu, clp, fu, ft;
        unsigned long drops, cl_drops;
        extern unsigned long lvwr_mc_held;    /* bridge.c */
        net_buf_stats(&mbt, &mbu, &mbp, &clt, &clu, &clp, &drops, &cl_drops);
        /* *_free: free now; *_peak: most in use since start */
        WEB_printf(req, ",\"net_mbuf_total\":%u,\"net_mbuf_free\":%u,\"net_mbuf_peak\":%u,\"net_cluster_total\":%u,\"net_cluster_free\":%u,\"net_cluster_peak\":%u,\"net_drops\":%lu,\"net_cluster_drops\":%lu,\"net_mc_held\":%lu",
            mbt, mbt - mbu, mbp, clt, clt - clu, clp, drops, cl_drops, lvwr_mc_held);
        WEB_printf(req, ",\"fds\":%d,\"fds_max\":%d", wifi_ui_open_fds(), CYGNUM_FILEIO_NFD);
        {
            /* times the light-state table was full (entries replaced), since start */
            extern unsigned long fr_lstate_full;
            WEB_printf(req, ",\"lstate_full\":%lu", fr_lstate_full);
        }
        if (fw_flash_usage(&fu, &ft)) fu = 0;
        WEB_printf(req, ",\"fw_used\":%u,\"fw_total\":%u", fu, ft);
    }
    {
        /* current LAN address: DHCP from the main router, fixed or rescue */
        extern int lan_rescue_active(void);
        extern unsigned long lan_rescue_ip(void);
        struct in_addr a;
        char ip[16], mask[16], gw[16], rescue[16];
        a.s_addr = SYS_lan_ip; strcpy(ip, inet_ntoa(a));
        a.s_addr = SYS_lan_mask; strcpy(mask, inet_ntoa(a));
        a.s_addr = SYS_lan_gw; strcpy(gw, inet_ntoa(a));
        a.s_addr = lan_rescue_ip(); strcpy(rescue, a.s_addr ? inet_ntoa(a) : "");
        WEB_printf(req, ",\"ip\":\"%s\",\"netmask\":\"%s\",\"gateway\":\"%s\",\"ip_source\":\"%s\",\"rescue_ip\":\"%s\"",
            SYS_lan_ip ? ip : "", SYS_lan_ip ? mask : "", SYS_lan_gw ? gw : "",
            lan_rescue_active() ? "rescue" : primary_lan_ip_set.mode == DHCPMODE ? "dhcp" : "static", rescue);
    }
    {
        /* link to the main router, stack use,
         * MACs and DNS */
        extern int netif_mac(const char *name, unsigned char *mac);
        static const char *mac_ifs[] = { "eth0", "ra0", "apcli0" };
        struct wifi_ui_uplink ul;
        cyg_netdevtab_entry_t *nt;
        cyg_handle_t th = 0;
        cyg_uint16 tid = 0;
        int k, have = 0, worst_pct = -1;
        char worst[24];
        unsigned int worst_used = 0, worst_size = 0;
        unsigned char m[6];
        struct in_addr a;

        for (nt = &__NETDEVTAB__[0]; nt != &__NETDEVTAB_END__; nt++) {
            struct eth_drv_sc *sc = (struct eth_drv_sc *)nt->device_instance;
            if (!strcmp(sc->dev_name, "ra0")) { have = wifi_ui_get_uplink(sc, &ul); break; }
        }
        if (have)
            WEB_printf(req, ",\"uplink\":{\"bssid\":\"%02x:%02x:%02x:%02x:%02x:%02x\",\"rssi\":%d,\"channel\":%d,\"rate\":%u,\"tx\":%u,\"rx\":%u}",
                ul.bssid[0], ul.bssid[1], ul.bssid[2], ul.bssid[3], ul.bssid[4], ul.bssid[5],
                ul.rssi, ul.channel, ul.rate_mbps, ul.tx_bytes, ul.rx_bytes);
        else
            WEB_printf(req, ",\"uplink\":null");
        {
            /* recoveries of the radio, only when there were some (init/health.c) */
            extern void health_radio_json(char *out, int len);
            char radio[200];
            health_radio_json(radio, sizeof(radio));
            WEB_printf(req, "%s", radio);
        }
        /* thread closest to running out of stack (excluding exited ones). Measuring
         * scans every thread's stack under the scheduler lock: the result is kept for
         * 60 s (stack use is a high-water mark, it only grows) instead of every poll */
        worst[0] = '\0';
        {
            static char c_worst[24];
            static int c_pct = -1;
            static unsigned int c_used, c_size;
            static unsigned long c_tick;
            unsigned long tick = (unsigned long)cyg_current_time();
            if (c_pct >= 0 && tick - c_tick < 6000) {
                worst_pct = c_pct; worst_used = c_used; worst_size = c_size;
                memcpy(worst, c_worst, sizeof worst);
            } else {
            /* like the "os thread" command: the last thread comes with more == false */
            cyg_bool_t more;
            do {
                cyg_thread_info ti;
                int pct;
                more = cyg_thread_get_next(&th, &tid);
                if (!th) break;
                if (!cyg_thread_get_info(th, tid, &ti) || !ti.stack_size || (ti.state & 16)) continue;
                pct = (int)(ti.stack_used * 100 / ti.stack_size);
                if (pct > worst_pct) {
                    worst_pct = pct; worst_used = ti.stack_used; worst_size = ti.stack_size;
                    strncpy(worst, ti.name ? ti.name : "?", sizeof(worst) - 1); worst[sizeof(worst) - 1] = '\0';
                }
            } while (more);
            c_pct = worst_pct; c_used = worst_used; c_size = worst_size; c_tick = tick;
            memcpy(c_worst, worst, sizeof c_worst);
            }
        }
        WEB_printf(req, ",\"stack_pct\":%d,\"stack_used\":%u,\"stack_size\":%u,\"stack_thread\":", worst_pct, worst_used, worst_size);
        wifi_ui_json(req, worst);
        WEB_printf(req, ",\"macs\":{");
        for (k = 0; k < 3; k++) {
            if (netif_mac(mac_ifs[k], m)) memset(m, 0, 6);
            WEB_printf(req, "%s\"%s\":\"%02x:%02x:%02x:%02x:%02x:%02x\"", k ? "," : "", mac_ifs[k], m[0], m[1], m[2], m[3], m[4], m[5]);
        }
        WEB_printf(req, "},\"dns\":[");
        for (k = 0; k < 2; k++) {
            a.s_addr = DNS_group_get(k);
            if (!a.s_addr) break;
            WEB_printf(req, "%s\"%s\"", k ? "," : "", inet_ntoa(a));
        }
        WEB_printf(req, "]");
    }
    {
        /* recent events and uplink history (init/health.c) */
        extern int health_event_get(int i, unsigned long *up, unsigned long *when, char *text, int len);
        extern void sched_stamp(unsigned long when, unsigned long now, int tz_minutes, char *out, int len);
        extern unsigned long wg_ecos_unix_time(int sync);
        extern int health_uplink_hist(int i, int *rssi, int *rate);
        extern int sched_tz(void);
        unsigned long now = (unsigned long)(cyg_current_time() / 100), eup, ewhen, unow = wg_ecos_unix_time(0);
        char etext[HEALTH_EVENT_TEXT_MAX];
        int k, rssi, rate, tz = sched_tz();

        WEB_printf(req, ",\"events\":[");
        for (k = 0; health_event_get(k, &eup, &ewhen, etext, sizeof(etext)) == 0; k++) {
            char t[16];
            sched_stamp(ewhen, unow, tz, t, sizeof(t));
            WEB_printf(req, "%s{\"time\":\"%s\",\"ago\":%lu,\"text\":", k ? "," : "", t, now - eup);
            wifi_ui_json(req, etext);
            WEB_printf(req, "}");
        }
        WEB_printf(req, "]");
        {
            /* history only on request (?hist=1: box open on the page) */
            char *hq = WEB_query(req, "hist");
            if (hq && !strcmp(hq, "1")) {
                WEB_printf(req, ",\"uplink_hist_step\":30,\"uplink_hist\":[");
                for (k = 0; health_uplink_hist(k, &rssi, &rate) == 0; k++)
                    WEB_printf(req, "%s[%d,%d]", k ? "," : "", rssi, rate);
                WEB_printf(req, "]");
            }
        }
    }
    {
        extern int group_wait_left(void);
        int left = group_wait_left();
        /* the page tells a restart held back for the group from one that did not happen */
        if (left) WEB_printf(req, ",\"group_wait\":%d", left);
    }
    WEB_printf(req, ",\"uptime\":%u,\"last_restart\":\"%s\"", (unsigned int)(cyg_current_time() / 100),
        restart_reason_text(restart_reason_last(0)));
    { extern unsigned int CFG_revision(void); WEB_printf(req, ",\"settings_rev\":\"%08x\"", CFG_revision()); }
    wifi_ui_crash_json(req);
    WEB_printf(req, ",\"interfaces\":[");
    device_state_interfaces(req);
    WEB_printf(req, "]}");
}

/* traffic totals of a client past 4 GB, as two 32-bit halves like the interface totals */
static void wifi_ui_client_totals(http_req *req, const struct wifi_ui_client *c)
{
    WEB_printf(req, ",\"tx_total\":[%u,%u],\"rx_total\":[%u,%u]",
        c->tx_bytes_hi, c->tx_bytes, c->rx_bytes_hi, c->rx_bytes);
}

/* GET /clients.html: associated Wi-Fi clients with network, signal, traffic and,
 * when known, IP and name (from packets seen passing through or from the ARP table) */
void CGI_wifi_clients(http_req *req)
{
    extern void netarp_get_one_by_mac(unsigned int *adr, char *buf);
    cyg_netdevtab_entry_t *t;
    struct wifi_ui_client *c;
    int i, n = 0;

    c = malloc(sizeof(*c) * WIFI_UI_MAX_CLIENTS);
    if (!c) { WEB_printf(req, "{\"error\":\"insufficient memory\",\"clients\":[]}"); return; }
    for (t = &__NETDEVTAB__[0]; t != &__NETDEVTAB_END__; t++) {
        struct eth_drv_sc *sc = (struct eth_drv_sc *)t->device_instance;
        if (!strcmp(sc->dev_name, "ra0")) { n = WIFI_UI_CLIENT_LIST ? wifi_ui_get_clients(sc, c, WIFI_UI_MAX_CLIENTS) : 0; break; }
    }
    WEB_printf(req, "{\"error\":\"\",\"clients\":[");
    for (i = 0; i < n; i++) {
        char ssid[CFG_STR_MAX_SZ + 1], name[33], ipbuf[16];	/* CFG_get_str copies without a limit */
        unsigned int ip = 0;
        struct in_addr a;
        int net = c[i].apidx + 1;

        ssid[0] = name[0] = ipbuf[0] = '\0';
        if (net >= 1 && net <= NET_MAX) CFG_get_str(net_ssid_ids[net - 1], ssid);
        if ((dhcp_snoop_lookup(c[i].mac, &ip, name, sizeof(name)) || !ip) && WIFI_UI_ARP_LOOKUP) {
            /* fallback: the device's ARP table knows who talked to it */
            unsigned int arp_ip = 0;
            char mac[6];
            memcpy(mac, c[i].mac, 6);
            netarp_get_one_by_mac(&arp_ip, mac);
            if (arp_ip) ip = arp_ip;
        }
        if (ip) { a.s_addr = ip; strcpy(ipbuf, inet_ntoa(a)); }
        WEB_printf(req, "%s{\"mac\":\"%02x:%02x:%02x:%02x:%02x:%02x\",\"network\":%d,\"ssid\":", i ? "," : "",
            c[i].mac[0], c[i].mac[1], c[i].mac[2], c[i].mac[3], c[i].mac[4], c[i].mac[5], net);
        wifi_ui_json(req, ssid);
        WEB_printf(req, ",\"ip\":\"%s\",\"name\":", ipbuf);
        wifi_ui_json(req, name);
        WEB_printf(req, ",\"rssi\":%d,\"rate\":%u,\"connected\":%u,\"idle\":%u,\"tx\":%u,\"rx\":%u,\"power_save\":%d",
            c[i].rssi, c[i].rate_mbps, c[i].connected, c[i].idle, c[i].tx_bytes, c[i].rx_bytes, c[i].power_save);
        wifi_ui_client_totals(req, &c[i]);
        {
            /* frames dropped by the speed limit (tcpip/sys/net/bridge.c) */
            extern int bdg_ratelimit_drops(const unsigned char *mac, unsigned long *down, unsigned long *up);
            unsigned long dd = 0, du = 0;
            bdg_ratelimit_drops(c[i].mac, &dd, &du);
            WEB_printf(req, ",\"limit_drops_down\":%lu,\"limit_drops_up\":%lu", dd, du);
        }
        /* rate of the last frame from the client and PHY settings both ways (decoded by the page) */
        WEB_printf(req, ",\"rx_rate\":%u,\"tx_phy\":%u,\"rx_phy\":%u}", c[i].rx_rate_mbps, c[i].tx_phy, c[i].rx_phy);
    }
    WEB_printf(req, "]}");
    free(c);
}

/* GET /log.html: the last console messages (32 KB ring, oldest first).
 * GET /log.html?FROM=<position>: for the page's automatic refresh, only what follows
 * <position>. The first line is "<start> <end>": positions (characters ever written) of the
 * text after it; end is the next FROM. Normally start = FROM - LOG_VIEW_OVERLAP: the page
 * checks that those characters equal the end of its copy (they differ if the device restarted
 * and wrote past FROM again). Otherwise the whole ring (start = oldest position kept): FROM
 * older than the ring (overwritten), after the end (the device restarted) or not a number.
 * Fewer characters than end - start: the oldest were overwritten while sending. */
#define LOG_VIEW_OVERLAP 64
void CGI_log_view(http_req *req)
{
    /* read in 1000-byte pieces straight from the 32 KB ring: no copy as large as the ring;
     * if new messages overwrite the oldest part while sending, the reading skips ahead */
    extern unsigned long logbuf_head(void);
    extern void logbuf_copy(unsigned long pos, char *out, int n);
    extern int logbuf_size(void);
    extern int httpd_write(http_req *req, char *buf, int len);
    char buf[1000], *from = WEB_query(req, "FROM"), *stop = NULL;
    unsigned long end = logbuf_head(), size = (unsigned long)logbuf_size();
    unsigned long pos = end > size ? end - size : 0;
    int n, i;
    if (from) {
        unsigned long f = *from ? strtoul(from, &stop, 10) : 0;
        if (stop && !*stop && f >= pos + LOG_VIEW_OVERLAP && f <= end)
            pos = f - LOG_VIEW_OVERLAP;
        WEB_printf(req, "%lu %lu\n", pos, end);
    }
    while (pos < end) {
        unsigned long oldest = logbuf_head() > size ? logbuf_head() - size : 0;
        if (pos < oldest)	/* already overwritten: skip ahead, with a margin */
            pos = oldest + 256 < end ? oldest + 256 : end;
        n = end - pos < 1000 ? (int)(end - pos) : 1000;
        if (n <= 0) break;
        logbuf_copy(pos, buf, n);
        /* memory corruption diagnostics (init/logbuf.c): the ring holds only printable
         * characters, newlines and tabs; foreign bytes here tell whether they are in the
         * ring (re-read now) or only in this copy on the stack */
        for (i = 0; i < n; i++) {
            unsigned char c = (unsigned char)buf[i];
            if (c != '\n' && c != '\t' && (c < 0x20 || c >= 0x7f)) {
                char again;
                logbuf_copy(pos + i, &again, 1);
                diag_printf("memcheck: log page: foreign byte 0x%02x in the send copy at 0x%08lx, ring now 0x%02x at position %lu\n",
                    c, (unsigned long)&buf[i], (unsigned char)again, pos + i);
                for (; i < n; i++) {	/* rest of the run: one line per run */
                    c = (unsigned char)buf[i];
                    if (c == '\n' || c == '\t' || (c >= 0x20 && c < 0x7f)) break;
                    buf[i] = '#';
                }
            }
        }
        pos += n;
        for (i = 0; i < n; i++) if (buf[i] == '\r' || (unsigned char)buf[i] < 9) buf[i] = ' ';
        httpd_write(req, buf, n);
    }
}

/* GET /config_backup.html: all settings as text (NAME=value lines), except
 * the WireGuard device key and the entropy seed, which never leave the
 * device. Contains the Wi-Fi, uplink and admin passwords: refused without an
 * admin password, when anyone could ask. */
void CGI_config_backup(http_req *req)
{
    extern int CFG_backup_text(char *buf, int size);
    char *buf, cur[256];
    extern int httpd_write(http_req *req, char *buf, int len);
    int n;
    cur[0] = 0; CFG_get_strn(CFG_SYS_ADMPASS, cur, sizeof cur);
    if (!cur[0]) { WEB_printf(req,"ERROR: set an admin password before downloading the settings"); return; }
    buf = malloc(32768);
    if (!buf) { WEB_printf(req,"ERROR: insufficient memory"); return; }
    n = CFG_backup_text(buf, 32768);
    if (n < 0) { free(buf); WEB_printf(req,"ERROR: settings could not be read or are too large for a backup"); return; }
    httpd_write(req, buf, n);	/* one write: no formatting pass per 256 bytes */
    free(buf);
}

/* POST /config_restore.html (multipart field "config", a file from
 * config_backup): applies every setting in it except the device key and
 * seed, saves and restarts. Needs an admin password. */
void CGI_config_restore(http_req *req)
{
    extern int CFG_restore_text(char *buf, int n);
    extern const char *CFG_restore_error(void);
    extern void group_cfg_lock(void);
    extern void group_cfg_unlock(void);
    char cur[80], *file, *copy;
    int len = 0, rc;
    if (req->method != METHOD_POST) { WEB_printf(req,"ERROR: POST required"); return; }
    cur[0] = '\0';
    CFG_get_strn(CFG_SYS_ADMPASS, cur, sizeof cur);
    if (!cur[0]) { WEB_printf(req,"ERROR: set an admin password before restoring settings"); return; }
    {
        /* what a file changes is known only once it is applied */
        extern int group_wait_left(void);
        if (group_wait_left()) { WEB_printf(req, GROUP_BUSY_ERR); return; }
    }
    file = WEB_upload_file(req, "config", &len);
    if (!file || len <= 0 || len > 32000) { WEB_printf(req,"ERROR: no settings file (multipart field \"config\", up to 32000 bytes)"); return; }
    copy = malloc(len + 1);
    if (!copy) { WEB_printf(req,"ERROR: insufficient memory"); return; }
    memcpy(copy, file, len);
    copy[len] = 0;
    /* RAM holds the defaults until the file is applied: no commit or save of the group thread
     * in between. Recursive: the POST already holds it (httpd.c), cfg_commit_save takes it again. */
    group_cfg_lock();
    rc = CFG_restore_text(copy, len);
    group_cfg_unlock();
    free(copy);
    if (rc == -1) { WEB_printf(req,"ERROR: %s; nothing was changed", CFG_restore_error()); return; }
    if (rc) {	/* also with the saved settings loaded again: a restart leaves no thread with half of them */
        WEB_printf(req,"ERROR: the settings could not be applied; the device restarts with the saved settings"); mon_snd_cmd(MON_CMD_REBOOT); return; }
    if (cfg_commit_save()) { WEB_printf(req,"ERROR: saving to flash failed"); return; }
    WEB_printf(req,"OK");
    { extern void group_reboot(void); group_reboot(); }
}

/* -1 = no radio, 0 = not connected, 1 = connected, 2 = associated, keys not yet exchanged */
static int wifi_ui_uplink_connected(void)
{
    extern int rt28xx_apcli_connected(struct eth_drv_sc *net_dev);
    extern int rt28xx_apcli_auth_pending(struct eth_drv_sc *net_dev);
    cyg_netdevtab_entry_t *t;

    for (t = &__NETDEVTAB__[0]; t != &__NETDEVTAB_END__; t++) {
        struct eth_drv_sc *sc = (struct eth_drv_sc *)t->device_instance;
        if (!strcmp(sc->dev_name, "ra0"))
            return rt28xx_apcli_auth_pending(sc) > 0 ? 2 : rt28xx_apcli_connected(sc);
    }
    return -1;
}

/* Firmware update from the web interface: POST multipart field "firmware"
 * (a zxrouter uImage) to /firmware_apply.html?ACTION=check|test|install.
 * check validates only; test runs it in RAM (a restart returns to the
 * installed firmware); install writes the firmware partition with the same
 * checks as "ramboot install" and restarts. Needs an admin password. */
extern int ramboot_web(unsigned char *image, unsigned int size, int mode,
                       void *owner, void (*release)(void *), const char **err);

static void fw_release(void *owner)
{
    http_upload_content *c = (http_upload_content *)owner;
    if (!c) return;
    if (c->buf) free(c->buf);
    free(c);
}

void CGI_firmware_apply(http_req *req)
{
    char cur[256], *action = WEB_query(req, "ACTION"), *file;
    const char *err = "none";
    int len = 0, mode;
    http_upload_content *owner;
    if (req->method != METHOD_POST) { WEB_printf(req,"ERROR: POST required"); return; }
    if (!action) { WEB_printf(req,"ERROR: ACTION must be check, test or install"); return; }
    if (!strcmp(action,"check")) mode = 0;
    else if (!strcmp(action,"test")) mode = 1;
    else if (!strcmp(action,"install")) mode = 2;
    else { WEB_printf(req,"ERROR: ACTION must be check, test or install"); return; }
    cur[0] = '\0';
    CFG_get_str(CFG_SYS_ADMPASS, cur);
    if (!cur[0]) { WEB_printf(req,"ERROR: set an admin password before updating firmware"); return; }
    file = WEB_upload_file(req, "firmware", &len);
    if (!file || len <= 0) { WEB_printf(req,"ERROR: no firmware file (multipart field \"firmware\")"); return; }
    /* the image stays in the upload buffer; the RAM-boot worker frees it */
    owner = req->content;
    req->content = 0;
    if (ramboot_web((unsigned char *)file, (unsigned int)len, mode, owner, fw_release, &err)) {
        WEB_printf(req,"ERROR: %s", err);
        return;
    }
    WEB_printf(req,"OK");
}

/* ---------------- traffic rules (init/fw_rules.c, format in include/fw_rules.h) ---------------- */
#include <fw_rules.h>
#define FW_RULE_CFG(i)	CFG_ID_(CFG_ID_SYS, (145 + (i)), CFG_TYPE_STR, 0)	/* SYS_FWRULE1 ... 24 */

/* GET /fw_rules.html: the rules, which networks can be a source, what is known now */
void CGI_fw_rules(http_req *req)
{
    extern unsigned long wg_ecos_unix_time(int sync);
    extern int sched_tz(void);
    static const char *keys[12] = { "on", "name", "proto", "src", "src_ip", "src_port", "dest", "dest_ip", "dest_port", "action", "time", "days" };
    char line[CFG_STR_MAX_SZ + 1], st[24], *f[12], *p;
    unsigned long t = wg_ecos_unix_time(0);
    int i, k, n, count, minute = 0, weekday = 1, wan = 0, wg = 0, first = 1;

    if (t)
        fw_local_time(t, sched_tz(), &minute, &weekday);
    fw_rules_known(&wan, &wg);
    WEB_printf(req, "{\"max\":%d,\"time_known\":%d,\"time\":\"", FW_RULES_MAX, t != 0);
    if (t)
        WEB_printf(req, "%02d:%02d", minute / 60, minute % 60);
    WEB_printf(req, "\",\"weekday\":%d,\"wan\":%d,\"wg\":%d,\"networks\":[", weekday, wan, wg);
    line[0] = 0;
    CFG_get_strn(CFG_WLN_BssidNum, line, sizeof line);
    count = atoi(line);
    if (count < 1) count = 1;
    if (count > NET_MAX) count = NET_MAX;
    for (n = 1; n <= count; n++) {
        line[0] = 0;
        CFG_get_strn(net_ssid_ids[n - 1], line, sizeof line);
        { int kind = fw_rules_net_kind(n);
        /* nat: NAT network (source and destination); bridged: filtered as a source only */
        WEB_printf(req, "%s{\"id\":%d,\"nat\":%d,\"bridged\":%d,\"ssid\":", n > 1 ? "," : "", n, kind == 1, kind == 2); }
        wifi_ui_json(req, line);
        WEB_printf(req, "}");
    }
    WEB_printf(req, "],\"rules\":[");
    for (i = 0; i < FW_RULES_MAX; i++) {
        if (fw_rules_get(i, line, sizeof line))
            continue;
        for (k = 0, p = line, f[k++] = p; *p && k < 12; p++)
            if (*p == ';') { *p = 0; f[k++] = p + 1; }
        if (k != 12)
            continue;
        WEB_printf(req, "%s{", first ? "" : ",");
        first = 0;
        for (k = 0; k < 12; k++) {
            if (k == 0) { WEB_printf(req, "\"on\":%d", f[0][0] == '1'); continue; }
            WEB_printf(req, ",\"%s\":", keys[k]);
            wifi_ui_json(req, f[k]);
        }
        WEB_printf(req, ",\"active\":%d,\"status\":", fw_rules_status(i, st, sizeof st));
        wifi_ui_json(req, st);
        WEB_printf(req, "}");
    }
    WEB_printf(req, "]}");
}

/* POST /fw_apply.html RULES=<the whole list, one rule per line>: checks every
 * rule, saves them in order and loads them at once (no restart). */
void CGI_fw_apply(http_req *req)
{
    char (*out)[200] = NULL;	/* canonical lines, allocated only while saving */
    char line[256], err[96], *rules, *p, *e;
    struct fw_rule r;
    struct cfg_undo *undo = NULL;
    int n = 0, i;
    size_t l;

    if (req->method != METHOD_POST) { WEB_printf(req,"ERROR: POST required"); return; }
    if (cfg_page_stale(req)) return;
    rules = WEB_query(req, "RULES");
    if (!rules) { WEB_printf(req,"ERROR: RULES missing (the whole list, one rule per line; empty for none)"); return; }
    out = malloc(FW_RULES_MAX * sizeof *out);
    if (!out) { WEB_printf(req,"ERROR: insufficient memory"); return; }
    for (p = rules; *p; p = e + 1) {
        e = strchr(p, '\n');
        l = e ? (size_t)(e - p) : strlen(p);
        if (l && p[l - 1] == '\r') l--;
        if (l) {
            if (n >= FW_RULES_MAX) { WEB_printf(req,"ERROR: at most %d rules", FW_RULES_MAX); goto done; }
            if (l >= sizeof line) { WEB_printf(req,"ERROR: rule %d: too long", n + 1); goto done; }
            memcpy(line, p, l);
            line[l] = 0;
            if (fw_rule_parse(line, &r, err, sizeof err)) { WEB_printf(req,"ERROR: rule %d: %s", n + 1, err); goto done; }
            /* a source or destination network that is bridged or not active is kept
             * (status "source not NAT" / "destination unknown"): it applies again when
             * the network is a NAT network, and the other rules stay editable */
            fw_rule_format(&r, out[n], sizeof out[n]);
            n++;
        }
        if (!e) break;
    }
    /* only the keys that change are written: an equal value is not a change (no flash
     * write at the save), and a key that does not exist is not created just to hold "" */
    for (i = 0; i < FW_RULES_MAX; i++) {
        const char *want = i < n ? out[i] : "";
        line[0] = '\0';
        CFG_get_strn(FW_RULE_CFG(i), line, sizeof line);
        if (!strcmp(line, want)) continue;
        if (cfg_undo_set(&undo, FW_RULE_CFG(i), want) < 0) { cfg_undo_run(&undo); WEB_printf(req,"ERROR: settings could not be applied"); goto done; }
    }
    cfg_undo_free(&undo);
    if (cfg_commit_save()) { WEB_printf(req,"ERROR: saving to flash failed"); goto done; }
    fw_rules_reload();
    diag_printf("fw: %d traffic rule(s) saved\n", n);
    WEB_printf(req,"OK");
done:
    free(out);
}

/* POST bodies with one item per line: calls each(line, n) for the non-empty lines
 * (\n or \r\n), n counting from 0; stops at the first error (each() < 0). Returns
 * the number of lines, or -1 after an error already reported. */
static int cgi_lines(http_req *req, const char *text, int max, const char *what,
    int (*each)(http_req *req, const char *line, int n, void *arg), void *arg)
{
    char line[256];
    const char *p, *e;
    size_t l;
    int n = 0;

    for (p = text; *p; p = e + 1) {
        e = strchr(p, '\n');
        l = e ? (size_t)(e - p) : strlen(p);
        if (l && p[l - 1] == '\r') l--;
        if (l) {
            if (n >= max) { WEB_printf(req,"ERROR: at most %d %s", max, what); return -1; }
            if (l >= sizeof line) { WEB_printf(req,"ERROR: %s %d: too long", what, n + 1); return -1; }
            memcpy(line, p, l);
            line[l] = 0;
            if (each(req, line, n, arg) < 0) return -1;
            n++;
        }
        if (!e) break;
    }
    return n;
}

/* ---------------- port forwarding (init/port_fwd.c, format in include/port_fwd.h) ---------------- */
#include <port_fwd.h>
#define PF_CFG(i)	CFG_ID_(CFG_ID_SYS, (176 + (i)), CFG_TYPE_STR, 0)	/* SYS_PFWD1 ... 16 */

/* GET /port_fwd.html: the rules with their status, where the connections arrive */
void CGI_port_fwd(http_req *req)
{
    static const char *keys[7] = { "on", "name", "proto", "ext", "ip", "int", "from" };
    static char none[1];
    char line[CFG_STR_MAX_SZ + 1], st[40], *f[7], *p;
    unsigned long in_ip;
    struct in_addr a;
    int i, k, nets, first = 1, ok = pf_info(&in_ip, &nets);

    a.s_addr = in_ip;
    WEB_printf(req, "{\"max\":%d,\"available\":%d,\"address\":\"%s\",", PFWD_MAX, ok, in_ip ? inet_ntoa(a) : "");
    a.s_addr = pf_wg_address();
    WEB_printf(req, "\"wg_address\":\"%s\",\"networks\":[", a.s_addr ? inet_ntoa(a) : "");
    for (i = 1, k = 0; i <= 7; i++)
        if (nets & (1 << i))
            WEB_printf(req, "%s%d", k++ ? "," : "", i);
    WEB_printf(req, "],\"rules\":[");
    for (i = 0; i < PFWD_MAX; i++) {
        if (pf_rules_get(i, line, sizeof line))
            continue;
        for (k = 0, p = line, f[k++] = p; *p && k < 7; p++)
            if (*p == ';') { *p = 0; f[k++] = p + 1; }
        if (k < 6)
            continue;
        if (k == 6)
            f[6] = none;
        WEB_printf(req, "%s{\"on\":%d", first ? "" : ",", f[0][0] == '1');
        first = 0;
        for (k = 1; k < 7; k++) {
            WEB_printf(req, ",\"%s\":", keys[k]);
            wifi_ui_json(req, f[k]);
        }
        WEB_printf(req, ",\"active\":%d,\"status\":", pf_rules_status(i, st, sizeof st));
        wifi_ui_json(req, st);
        WEB_printf(req, "}");
    }
    WEB_printf(req, "]}");
}

static int pf_apply_line(http_req *req, const char *line, int n, void *arg)
{
    struct pf_rule *r = (struct pf_rule *)arg;
    char err[96];
    int k;

    if (pf_rule_parse(line, &r[n], err, sizeof err)) { WEB_printf(req,"ERROR: rule %d: %s", n + 1, err); return -1; }
    for (k = 0; k < n; k++)
        if (r[k].on && r[n].on && pf_rules_overlap(&r[k], &r[n])) {
            WEB_printf(req,"ERROR: rule %d: its external port is already forwarded by rule %d", n + 1, k + 1);
            return -1;
        }
    return 0;
}

/* POST /port_fwd_apply.html RULES=<the whole list, one rule per line>: checks every
 * rule, saves them in order and applies them at once (no restart). A rule whose
 * target is not in a NAT network now is kept and shown with its status. */
void CGI_port_fwd_apply(http_req *req)
{
    struct pf_rule *r;
    struct cfg_undo *undo = NULL;
    char line[160], *rules;
    int n, i;

    if (req->method != METHOD_POST) { WEB_printf(req,"ERROR: POST required"); return; }
    if (cfg_page_stale(req)) return;
    rules = WEB_query(req, "RULES");
    if (!rules) { WEB_printf(req,"ERROR: RULES missing (the whole list, one rule per line; empty for none)"); return; }
    r = malloc(PFWD_MAX * sizeof *r);
    if (!r) { WEB_printf(req,"ERROR: insufficient memory"); return; }
    n = cgi_lines(req, rules, PFWD_MAX, "rules", pf_apply_line, r);
    if (n < 0) goto done;
    for (i = 0; i < PFWD_MAX; i++) {
        line[0] = 0;
        if (i < n) pf_rule_format(&r[i], line, sizeof line);
        if (cfg_undo_set(&undo, PF_CFG(i), line) < 0) { cfg_undo_run(&undo); WEB_printf(req,"ERROR: settings could not be applied"); goto done; }
    }
    cfg_undo_free(&undo);
    if (cfg_commit_save()) { WEB_printf(req,"ERROR: saving to flash failed"); goto done; }
    pf_reload();
    diag_printf("pfwd: %d forwarding rule(s) saved\n", n);
    WEB_printf(req,"OK");
done:
    free(r);
}

/* ---------------- static routes (init/static_rt.c, formats in include/static_rt.h) ---------------- */
#include <static_rt.h>

/* GET /routes.html: the routes with their status */
void CGI_routes(http_req *req)
{
    struct rt_route r;
    char line[64], *p;
    int i, first = 1;

    WEB_printf(req, "{\"max\":%d,\"routes\":[", RT_ROUTES_MAX);
    for (i = 0; i < RT_ROUTES_MAX; i++) {
        if (rt_routes_get(i, &r))
            continue;
        rt_route_format(&r, line, sizeof line);	/* on;dest/prefix;gateway */
        p = strchr(line + 2, ';');
        *p = 0;
        WEB_printf(req, "%s{\"on\":%d,\"dest\":\"%s\",\"gateway\":\"%s\",\"status\":\"%s\"}", first ? "" : ",",
            r.on, line + 2, p + 1, rt_routes_status(&r));
        first = 0;
    }
    WEB_printf(req, "]}");
}

static int rt_apply_line(http_req *req, const char *line, int n, void *arg)
{
    struct rt_route *r = (struct rt_route *)arg;
    char err[96];
    int k;

    if (rt_route_parse(line, &r[n], err, sizeof err)) { WEB_printf(req,"ERROR: route %d: %s", n + 1, err); return -1; }
    for (k = 0; k < n; k++)
        if (r[k].dst == r[n].dst && r[k].mask == r[n].mask) {
            WEB_printf(req,"ERROR: route %d: the same destination as route %d", n + 1, k + 1);
            return -1;
        }
    return 0;
}

/* POST /routes_apply.html ROUTES=<the whole list, one route per line: on;a.b.c.d/n;gateway>:
 * saved in RT_ENTRY1..16 and applied at once (no restart) */
void CGI_routes_apply(http_req *req)
{
    struct rt_route r[RT_ROUTES_MAX];
    struct rt_old { int had; char old[CFG_STR_MAX_SZ + 1]; } *olds;
    char line[64], *routes;
    int n, i, rc = 0;

    if (req->method != METHOD_POST) { WEB_printf(req,"ERROR: POST required"); return; }
    if (cfg_page_stale(req)) return;
    routes = WEB_query(req, "ROUTES");
    if (!routes) { WEB_printf(req,"ERROR: ROUTES missing (the whole list, one route per line; empty for none)"); return; }
    n = cgi_lines(req, routes, RT_ROUTES_MAX, "routes", rt_apply_line, r);
    if (n < 0) return;
    /* the saved lines: if a write fails halfway they all come back, as in CGI_wifi_apply */
    olds = calloc(RT_ROUTES_MAX, sizeof(*olds));
    if (!olds) { WEB_printf(req,"ERROR: insufficient memory"); return; }
    for (i = 0; i < RT_ROUTES_MAX; i++)
        olds[i].had = CFG_get_strn(CFG_RT_ENTRY + i + 1, olds[i].old, sizeof olds[i].old) == 0 && olds[i].old[0];
    rt_routes_remove();	/* the routes saved before leave the table; the new ones are added below */
    for (i = 0; i < n && !rc; i++) {
        rt_route_entry(&r[i], line, sizeof line);
        rc = CFG_set_str(CFG_RT_ENTRY + i + 1, line) < 0;
    }
    for (i = RT_ROUTES_MAX; i > n && !rc; i--)
        if (olds[i - 1].had)
            CFG_del(CFG_RT_ENTRY + i);	/* from the end: nothing after it moves */
    if (rc) {
        /* from the last: CFG_del moves the later entries down by one, so going up would skip one */
        for (i = RT_ROUTES_MAX - 1; i >= 0; i--) {
            char cur[2];
            cur[0] = 0;
            if (olds[i].had) CFG_set_str(CFG_RT_ENTRY + i + 1, olds[i].old);
            else if (CFG_get_strn(CFG_RT_ENTRY + i + 1, cur, sizeof cur) == 0 && cur[0]) CFG_del(CFG_RT_ENTRY + i + 1);
        }
    }
    free(olds);
    if (rc) WEB_printf(req,"ERROR: settings could not be applied");
    else if (cfg_commit_save()) WEB_printf(req,"ERROR: saving to flash failed");
    else {
        diag_printf("route: %d static route(s) saved\n", n);
        WEB_printf(req,"OK");
    }
    rt_routes_apply();
}

/* ---------------- group of nodes with shared settings (init/group.c) ---------------- */
#include <group.h>

/* GET /group_state.html: role, state, what is shared (controller) or managed (member),
 * the other nodes heard */
void CGI_group_state(http_req *req)
{
    extern int httpd_write(http_req *req, char *buf, int len);
    char *buf = malloc(GROUP_JSON_MAX);	/* 8 peers with their uplink, load and accepted settings, worst case */
    int n;
    if (!buf) { WEB_printf(req,"{\"error\":\"insufficient memory\"}"); return; }
    n = group_state_json(buf, GROUP_JSON_MAX);
    httpd_write(req, buf, n);
    free(buf);
}

/* GET /group_clients.html: the Wi-Fi clients of every device of the group, or of this one alone
 * while the group is off (init/group.c). Also open to a read-only token. */
void CGI_group_clients(http_req *req)
{
    struct group_snapshot *s;
    int i;

    if (req->method != METHOD_GET) { WEB_printf(req, "{\"error\":\"GET required\"}"); return; }
    s = group_snapshot_get();
    if (!s) { WEB_printf(req, "{\"error\":\"insufficient memory\"}"); return; }
    WEB_printf(req, "{\"error\":\"\",\"group\":%s,\"complete\":%s,\"nodes\":[",
        s->active ? "true" : "false", s->complete ? "true" : "false");
    for (i = 0; i < s->n_nodes; i++) {
        const struct group_node *d = &s->node[i];

        WEB_printf(req, "%s{\"name\":", i ? "," : "");
        wifi_ui_json(req, d->name);
        /* age: -1 while no list was ever received from the node */
        WEB_printf(req, ",\"mac\":\"%02x:%02x:%02x:%02x:%02x:%02x\",\"self\":%s,\"state\":\"%s\",\"age\":%ld}",
            d->mac[0], d->mac[1], d->mac[2], d->mac[3], d->mac[4], d->mac[5], d->self ? "true" : "false",
            d->state == GROUP_NODE_OK ? "ok" : d->state == GROUP_NODE_STALE ? "stale" : "no_data", d->age);
    }
    WEB_printf(req, "],\"clients\":[");
    for (i = 0; i < s->n_clients; i++) {
        const struct group_view_client *c = &s->client[i];
        const unsigned char *node = s->node[c->node].mac;
        char ipbuf[16];
        struct in_addr a;

        ipbuf[0] = '\0';
        memcpy(&a.s_addr, c->ip, 4);
        if (a.s_addr) strcpy(ipbuf, inet_ntoa(a));
        WEB_printf(req, "%s{\"mac\":\"%02x:%02x:%02x:%02x:%02x:%02x\",\"node\":\"%02x:%02x:%02x:%02x:%02x:%02x\",\"self\":%s,\"network\":%d,\"ssid\":",
            i ? "," : "", c->mac[0], c->mac[1], c->mac[2], c->mac[3], c->mac[4], c->mac[5],
            node[0], node[1], node[2], node[3], node[4], node[5], c->self ? "true" : "false", c->net);
        wifi_ui_json(req, c->ssid);
        WEB_printf(req, ",\"ip\":\"%s\",\"name\":", ipbuf);
        wifi_ui_json(req, c->name);
        WEB_printf(req, ",\"rssi\":%d,\"connected\":%u,\"idle\":%u}", c->rssi, c->connected, c->idle);
    }
    WEB_printf(req, "]}");
    group_snapshot_free(s);
}

/* Group settings written by one request: the old values are kept so that a failure further on
 * puts them all back (as CGI_wifi_apply does). Values are at most 96 characters (SET, ACCEPT). */
#define GROUP_UNDO_MAX 10
struct group_undo { int id; char old[100]; };

static int group_undo_set(struct group_undo *u, int *n, int id, char *val)
{
    if (*n >= GROUP_UNDO_MAX) return -1;
    u[*n].id = id;
    u[*n].old[0] = '\0';
    CFG_get_strn(id, u[*n].old, sizeof u[*n].old);
    (*n)++;
    return CFG_set_str(id, val);
}

static void group_undo_run(struct group_undo *u, int n)
{
    while (n-- > 0) CFG_set_str(u[n].id, u[n].old);
}

/* The decoded passphrase sits in the POST body (the request's content buffer, which the
 * query table points into: query_init unescapes in place, so the span of this field may also
 * hold the tail of the encoded text). Nothing but this field's own span is cleared, up to
 * where the next field's name starts; a value that is not inside the body (a GET, a
 * multipart request) is left alone. The admin password is not touched. */
static void group_query_wipe(http_req *req, char *val)
{
    char *base, *end, *next;
    volatile char *p;
    int i;

    if (req->method != METHOD_POST || !req->content || !req->query_tbl || !val) return;
    base = req->content->buf;
    if (!base || req->query != base) return;
    end = base + req->content->len;
    if (val < base || val >= end) return;
    next = end;
    for (i = 0; i < NUM_QUERYVAR && req->query_tbl[i].name; i++)
        if (req->query_tbl[i].name > val && req->query_tbl[i].name < next) next = req->query_tbl[i].name;
    for (p = (volatile char *)val; p < (volatile char *)next; p++) *p = 0;
}

/* POST /group_apply.html ROLE=off|controller|member, KEY=<group passphrase, 12-63 printable
 * ASCII> (empty: keep the stored key and salt; the group thread makes the key from it, the
 * answer does not wait for that), SET=<what a controller shares, as SYS_GROUP_SET>, ACCEPT=<what a member takes,
 * as SYS_GROUP_ACCEPT>, RESTART=<0, 1 or 2: when a member restarts for Wi-Fi changes, SYS_GROUP_RESTART>; FORGET=1 with ROLE=off (forgets the stored passphrase and the shared set); or SYNC=1 (a member fetches the package now); or, on a controller,
 * COMMAND=identify|sync|restart and MAC=<a member> (the member fetches it with the package);
 * not CMD: cgiFunc ignores the legacy CMD=... requests (CGI_do_cmd is not called).
 * A role needs an admin password: the group carries the Wi-Fi passwords. */
void CGI_group_apply(http_req *req)
{
    char cur[80], old[32], v[96];
    struct group_undo undo[GROUP_UNDO_MAX];
    int nundo = 0;
    char *role = WEB_query(req,"ROLE"), *key = WEB_query(req,"KEY"), *set = WEB_query(req,"SET"), *sync = WEB_query(req,"SYNC");
    char *accept = WEB_query(req,"ACCEPT"), *cmd = WEB_query(req,"COMMAND"), *forget = WEB_query(req,"FORGET");
    char *restart = WEB_query(req,"RESTART");
    struct group_set g, acc;
    int i, on;

    if (req->method != METHOD_POST) { WEB_printf(req,"ERROR: POST required"); return; }
    if (cfg_page_stale(req)) return;
    if (sync && !strcmp(sync, "1")) { group_sync_now(); WEB_printf(req,"OK"); return; }
    if (cmd) {
        char *mac = WEB_query(req,"MAC");
        unsigned int b[6];
        unsigned char m[6];
        int c = group_cmd_parse(cmd);
        if (!c) { WEB_printf(req,"ERROR: COMMAND must be identify, sync or restart"); return; }
        if (!mac || strlen(mac) != 17 || sscanf(mac, "%2x:%2x:%2x:%2x:%2x:%2x", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5]) != 6) { WEB_printf(req,"ERROR: MAC must be aa:bb:cc:dd:ee:ff"); return; }
        for (i = 0; i < 6; i++) m[i] = (unsigned char)b[i];
        if (group_command(m, c)) { WEB_printf(req,"ERROR: only a running controller sends commands"); return; }
        diag_printf("group: %s for %s waiting\n", cmd, mac);
        WEB_printf(req,"OK");
        return;
    }
    if (!role || (strcmp(role,"off") && strcmp(role,"controller") && strcmp(role,"member"))) { WEB_printf(req,"ERROR: ROLE must be off, controller or member"); return; }
    on = strcmp(role, "off") != 0;
    if (forget && !strcmp(forget, "1") && on) { WEB_printf(req,"ERROR: FORGET=1 needs ROLE=off"); return; }
    if (on) {
        cur[0] = '\0'; CFG_get_strn(CFG_SYS_ADMPASS, cur, sizeof cur);
        if (!cur[0]) { WEB_printf(req,"ERROR: set an admin password before joining a group"); return; }
        if (key && *key) {
            if (!group_pass_ok(key)) { WEB_printf(req,"ERROR: KEY must be the group passphrase, 12-63 printable ASCII characters"); return; }
        } else {
            /* a stored key is valid with its salt (a key of an older firmware has none) */
            v[0] = '\0'; CFG_get_strn(CFG_SYS_GROUP_KEY, v, sizeof v);
            cur[0] = '\0'; CFG_get_strn(CFG_SYS_GROUP_SALT, cur, sizeof cur);
            if (strlen(v) != 64 || strlen(cur) != 32) { WEB_printf(req,"ERROR: KEY must be the group passphrase, 12-63 printable ASCII characters"); return; }
        }
    }
    if (set && !strcmp(role, "controller") && group_set_parse(set, &g)) { WEB_printf(req,"ERROR: SET must be categories separated by ';': wifi:<networks 1-7 separated by ','>, clients, fw, time, admin, maint, or none"); return; }
    if (accept && !strcmp(role, "member") && group_accept_parse(accept, &acc)) { WEB_printf(req,"ERROR: ACCEPT must be empty (the default: everything but admin and maint), none, or categories separated by ';': wifi:<networks 1-7 separated by ','>, clients, fw, time, admin, maint"); return; }
    if (restart && !strcmp(role, "member") && strcmp(restart, "0") && strcmp(restart, "1") && strcmp(restart, "2")) { WEB_printf(req,"ERROR: RESTART must be 0 (at once), 1 (at the next scheduled restart) or 2 (by hand)"); return; }
    old[0] = '\0'; CFG_get_strn(CFG_SYS_GROUP_ROLE, old, sizeof old);
    if (strcmp(old[0] ? old : "off", role)) {
        if (group_undo_set(undo, &nundo, CFG_SYS_GROUP_ROLE, role) < 0) goto fail;
        /* a member that leaves keeps what it was sent, as its own settings; a new member
         * starts from no package, so it fetches the controller's at once */
        if (group_undo_set(undo, &nundo, CFG_SYS_GROUP_MANAGED, "") < 0) goto fail;
        if (!strcmp(role, "member") && group_undo_set(undo, &nundo, CFG_SYS_GROUP_GEN, "") < 0) goto fail;
    }
    if (forget && !strcmp(forget, "1")) {
        /* role off: drop the passphrase's key and salt and what the controller shared (empty
         * ones are the same as never set up; only a value that exists is written) */
        static const int ids[3] = { CFG_SYS_GROUP_KEY, CFG_SYS_GROUP_SALT, CFG_SYS_GROUP_SET };
        for (i = 0; i < 3; i++) {
            v[0] = '\0'; CFG_get_strn(ids[i], v, sizeof v);
            if (v[0] && group_undo_set(undo, &nundo, ids[i], "") < 0) goto fail;
        }
    }
    if (set && !strcmp(role, "controller")) {
        group_set_format(&g, v, sizeof v);
        if (group_undo_set(undo, &nundo, CFG_SYS_GROUP_SET, v) < 0) goto fail;
    }
    if (accept && !strcmp(role, "member")) {
        char was[96];
        if (*accept) group_set_format(&acc, v, sizeof v); else v[0] = '\0';
        was[0] = '\0'; CFG_get_strn(CFG_SYS_GROUP_ACCEPT, was, sizeof was);
        if (strcmp(was, v)) {
            if (group_undo_set(undo, &nundo, CFG_SYS_GROUP_ACCEPT, v) < 0) goto fail;
            /* fetched again at once: the accepted part is applied, MANAGED follows it */
            if (group_undo_set(undo, &nundo, CFG_SYS_GROUP_GEN, "") < 0) goto fail;
            group_sync_now();
        }
    }
    if (restart && !strcmp(role, "member")) {
        /* at once is stored as empty, the default */
        char *when = strcmp(restart, "0") ? restart : "";
        v[0] = '\0'; CFG_get_strn(CFG_SYS_GROUP_RESTART, v, sizeof v);
        if (strcmp(v, when) && group_undo_set(undo, &nundo, CFG_SYS_GROUP_RESTART, when) < 0) goto fail;
    }
    if (cfg_commit_save()) {
        /* the old values back, then no change left pending for the next save (as grp_pull) */
        group_undo_run(undo, nundo);
        CFG_commit(CFG_NO_EVENT);
        WEB_printf(req,"ERROR: saving to flash failed");
        return;
    }
    diag_printf("group: role %s saved\n", role);
    /* the key is made in the group thread, not here: it takes about a second on this CPU */
    if (on && key && *key) {
        group_set_pass(key);
        group_query_wipe(req, key);
    }
    else group_wake();
    WEB_printf(req,"OK");
    return;
fail:
    group_undo_run(undo, nundo);
    CFG_commit(CFG_NO_EVENT);
    WEB_printf(req,"ERROR: settings could not be applied");
}

/* POST /token_apply.html ACTION=status|generate|revoke, NAME=<token name> (generate, revoke):
 * the read-only tokens of auth_check. A token is shown only by the answer that creates it. */
void CGI_token_apply(http_req *req)
{
    extern long x_getrandom(void *b, size_t n);
    static const char hex[] = "0123456789abcdef";
    struct api_token tok[API_TOKEN_MAX];
    struct cfg_undo *undo = NULL;
    char value[CFG_STR_MAX_SZ + 1], token[API_TOKEN_LEN + 1], pass[8];
    unsigned char rnd[API_TOKEN_LEN / 2];
    char *action = WEB_query(req,"ACTION"), *name = WEB_query(req,"NAME");
    int n, i, found, len = 0, generate;

    if (req->method != METHOD_POST) { WEB_printf(req,"{\"error\":\"POST required\"}"); return; }
    if (cfg_page_stale(req)) return;
    value[0] = '\0';
    CFG_get_strn(CFG_SYS_API_TOKEN, value, sizeof value);
    n = api_token_parse(value, tok);
    if (n < 0) n = 0;
    if (action && !strcmp(action, "status")) {
        WEB_printf(req,"{\"max\":%d,\"tokens\":[", API_TOKEN_MAX);
        for (i = 0; i < n; i++) WEB_printf(req,"%s\"%s\"", i ? "," : "", tok[i].name);
        WEB_printf(req,"]}");
        return;
    }
    generate = action && !strcmp(action, "generate");
    if (!generate && (!action || strcmp(action, "revoke"))) { WEB_printf(req,"{\"error\":\"ACTION must be status, generate or revoke\"}"); return; }
    for (found = 0; found < n && !(name && !strcasecmp(tok[found].name, name)); found++)
        ;
    if (generate) {
        pass[0] = '\0'; CFG_get_strn(CFG_SYS_ADMPASS, pass, sizeof pass);
        if (!pass[0]) { WEB_printf(req,"{\"error\":\"set an admin password before creating a token\"}"); return; }
        if (!name || !api_token_name_ok(name)) { WEB_printf(req,"{\"error\":\"the name must be 1-20 letters, digits, spaces, '-', '_' or '.', without spaces at the ends\"}"); return; }
        if (found < n) { WEB_printf(req,"{\"error\":\"a token with this name already exists\"}"); return; }
        if (n == API_TOKEN_MAX) { WEB_printf(req,"{\"error\":\"there are already 3 tokens: revoke one first\"}"); return; }
        if (x_getrandom(rnd, sizeof rnd) < 0) { WEB_printf(req,"{\"error\":\"random numbers not ready yet, try again\"}"); return; }
        for (i = 0; i < (int)sizeof rnd; i++) {
            token[2 * i] = hex[rnd[i] >> 4];
            token[2 * i + 1] = hex[rnd[i] & 15];
        }
        token[API_TOKEN_LEN] = '\0';
        strcpy(tok[n].name, name);
        api_token_hash(token, tok[n].hash);
        n++;
    } else {
        if (found == n) { WEB_printf(req,"{\"error\":\"no token with this name\"}"); return; }
        n--;
        for (i = found; i < n; i++) tok[i] = tok[i + 1];
    }
    value[0] = '\0';
    for (i = 0; i < n; i++)
        len += sprintf(value + len, "%s%s:%s", i ? ";" : "", tok[i].name, tok[i].hash);
    if (cfg_undo_set(&undo, CFG_SYS_API_TOKEN, value) < 0 || cfg_commit_save()) {
        cfg_undo_run(&undo);
        WEB_printf(req,"{\"error\":\"saving to flash failed\"}");
        return;
    }
    cfg_undo_free(&undo);
    diag_printf("token: %s\n", generate ? "created" : "revoked");
    if (generate) WEB_printf(req,"{\"ok\":true,\"token\":\"%s\"}", token);
    else WEB_printf(req,"{\"ok\":true}");
}
