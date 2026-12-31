#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#define STR_(x) #x
#define XSTR(x) STR_(x)
#include <arpa/inet.h>
int net_extra_parse(const char *s, unsigned long *ip, unsigned long *mask)
{
    char a[20]; const char *sl = strchr(s, '/'); struct in_addr in; int bits;
    if (!sl || sl - s >= (int)sizeof a) return -1;
    memcpy(a, s, sl - s); a[sl - s] = 0; bits = atoi(sl + 1);
    if (bits < 8 || bits > 30 || !inet_aton(a, &in)) return -1;
    *ip = in.s_addr; *mask = htonl(~(0xffffffffUL >> bits));
    if ((*ip & ~*mask) == 0 || (*ip | *mask) == 0xffffffffUL) return -1;
    return 0;
}
typedef int cyg_handle_t; typedef int cyg_thread; typedef int cyg_sem_t; typedef unsigned long cyg_addrword_t;
/* the request as the web server has it, with its request_init (httpd/, cut by tools/test_wifi_ui.py) */
#include <netinet/in.h>
#include <time.h>
/* HTTP_REQ */
static unsigned int test_rev = 0x12ab; unsigned int CFG_revision(void) { return test_rev; }
static const char *names[32], *values[32];
static char cfg[256][256], output[8192];	/* 256: the constants are numbered 1..N (more than 100 since v29) */
static int sets, fail_at=-1;
/* a writable copy, as the server's decoded request buffer (CGI_startup_apply cuts its lines in place) */
static char *qcopy[32];
static char *WEB_query(http_req *req,const char *key) { int i; for(i=0;i<32;i++)if(names[i]&&!strcmp(names[i],key)){if(!values[i])return NULL;free(qcopy[i]);qcopy[i]=malloc(strlen(values[i])+1);strcpy(qcopy[i],values[i]);return qcopy[i];}return NULL; }
static int printf_max; /* longest single call: the server holds 1024 bytes */
static void WEB_printf(http_req *req,const char *fmt,...) { va_list ap;va_start(ap,fmt);int len=vsnprintf(output+strlen(output),sizeof(output)-strlen(output),fmt,ap);va_end(ap);if(len>printf_max)printf_max=len; }
static int slot(int id) { int k = id >= 9001 ? 200 + id - 9001 : id; assert(k < 256); return k; } /* constants 1..N (over 100 since v29), startup lines at 200..215 */
static void CFG_get_str(int id,char *out) { strcpy(out,cfg[slot(id)]); }
static int CFG_get_strn(int id,char *out,int sz) { snprintf(out,sz,"%s",cfg[slot(id)]); return 0; }
static int CFG_set_str(int id,char *val) { sets++; if(sets==fail_at)return -1;strcpy(cfg[slot(id)],val);return 0; }
static int commit_rc=1; /* commit_rc 0: the request changed nothing */
static int CFG_commit(int flags) { assert(flags==CFG_NO_EVENT);return commit_rc; }
static void cyg_thread_delay(int n) {}
static void cyg_semaphore_init(cyg_sem_t *s,int n) {}
static void cyg_semaphore_wait(cyg_sem_t *s) {}
static void cyg_semaphore_post(cyg_sem_t *s) {}
static void cyg_thread_create(int priority,void (*f)(cyg_addrword_t),cyg_addrword_t arg,const char *name,void *stack,size_t size,cyg_handle_t *handle,cyg_thread *thread) {}
static void cyg_thread_resume(cyg_handle_t h) {}
static int save_fail;
volatile int cfg_user_unsaved;	/* as cfg/cfg_prof.c: set by a save that fails, cleared by one that works */
static int saves;
static int CFG_save_user(void) { saves++; cfg_user_unsaved = save_fail != 0; return save_fail ? -1 : 0; }
static int seeds; /* wg_seed_for_save (wg/wg_ecos.c), tested by tools/seed_save_test.c */
static void wg_seed_for_save(void) { seeds++; }
static int restart_pending;
int group_restart_pending(void) { return restart_pending; }
void group_health(int *offline, int *no_controller) { *offline = 2; *no_controller = 1; }
static unsigned long up_ip, up_mask; static int cable_loop; static unsigned up_overlap;
int net_extra_upstream(unsigned long *ip, unsigned long *mask) { *ip = up_ip; *mask = up_mask; return up_ip != 0; }
int net_extra_same_range(unsigned long ip, unsigned long mask, unsigned long ip2, unsigned long mask2) { return ((ip ^ ip2) & mask & mask2) == 0; }
unsigned net_extra_upstream_overlap(void) { return up_overlap; }
int bdg_cable_loop(void) { return cable_loop; }
#define NET_EXTRA_MAX 7
/* RESCUE_NET */
int net_extra_rescue_net(unsigned long ip, unsigned long mask) { return net_extra_rescue_net_in(!strcmp(cfg[CFG_SYS_OPMODE],"3"), ip, mask); }
void group_cfg_lock(void) {}
void group_cfg_unlock(void) {}
void group_cfg_precommit(void) {}
const char sys_cust_ver[]="test-1";
const unsigned int sys_build_time=1700000000;
static long long cyg_current_time(void) { return 12345; }
int CFG_telnet_allowed(void) { return 0; }
int wifi_ui_open_fds(void) { return 12; }
const char *wg_ecos_wss_error(void) { return ""; }
void mdns_status(const char **s, unsigned *q, unsigned *a, unsigned *n) { *s = "listening"; *q = *a = *n = 0; }
#define SCHED_HOST_TEST
#include "sched.c"
#define RESTART_REASON_HOST_TEST
#include "restart_reason.c"
#define LED_FUNC_HOST_TEST
#include "led_func.c"
static unsigned long test_gpio1 = 1UL << 18; /* GPIO1_MODE: only REFCLK (GPIO37) in GPIO mode */
unsigned long led_gpio1_mode(void) { return test_gpio1; }
#define BTN_FUNC_HOST_TEST
#include "btn_func.c"
unsigned long btn_gpio1_mode(void) { return test_gpio1; }
/* devices list: keys of init/wifi_acl.c not named by the code under test get numbers of their own */
#define WIFI_ACL_HOST_TEST
#ifndef CFG_SYS_DEV1
#define CFG_SYS_DEV1 241
#endif
#ifndef CFG_SYS_DEV2
#define CFG_SYS_DEV2 242
#endif
#ifndef CFG_SYS_DEV3
#define CFG_SYS_DEV3 243
#endif
#ifndef CFG_SYS_DEV4
#define CFG_SYS_DEV4 244
#endif
#ifndef CFG_SYS_DEV5
#define CFG_SYS_DEV5 245
#endif
#ifndef CFG_SYS_DEV6
#define CFG_SYS_DEV6 246
#endif
#ifndef CFG_SYS_DEV7
#define CFG_SYS_DEV7 247
#endif
#ifndef CFG_SYS_DEV8
#define CFG_SYS_DEV8 248
#endif
#ifndef CFG_SYS_DEV9
#define CFG_SYS_DEV9 249
#endif
#ifndef CFG_SYS_DEV10
#define CFG_SYS_DEV10 254
#endif
#ifndef CFG_SYS_DEV11
#define CFG_SYS_DEV11 255
#endif
#ifndef CFG_SYS_DEV12
#define CFG_SYS_DEV12 240
#endif
#ifndef CFG_SYS_DEV13
#define CFG_SYS_DEV13 236
#endif
#ifndef CFG_SYS_DEV14
#define CFG_SYS_DEV14 237
#endif
#ifndef CFG_SYS_DEV15
#define CFG_SYS_DEV15 238
#endif
#ifndef CFG_SYS_DEV16
#define CFG_SYS_DEV16 239
#endif
#ifndef CFG_SYS_WIFI_ALLOWNET
#define CFG_SYS_WIFI_ALLOWNET 250
#endif
/* the old lists' keys (3.6.16): the test checks that they are not read */
#define CFG_SYS_WIFI_BLOCK 251
#define CFG_SYS_WIFI_ALLOW2 252
#define CFG_SYS_DHCP_RES1 253
#define diag_printf(...) ((void)0)
/* network 2 is routed at 10.0.2.1/24; network 1 is the LAN of the settings */
int net_extra_bridge_base(void) { return 0; }
int net_extra_routed(int n, unsigned long *ip, unsigned long *mask)
{
 if (n != 2) return 0;
 *ip = inet_addr("10.0.2.1"); *mask = inet_addr("255.255.255.0"); return 1;
}
#define LAN() do{strcpy(cfg[CFG_LAN_IP],"192.168.1.1");strcpy(cfg[CFG_LAN_MSK],"255.255.255.0");}while(0)
#include "wifi_acl.c"
#include <board_profile.h>
static int ram_run;
int health_ram_trial(void) { return ram_run; }
#undef diag_printf
static unsigned test_sched_mask; /* bit n: network n off by schedule */
int sched_is_off(int n) { return (test_sched_mask >> n) & 1; }
int sched_led_off_now(void) { return 0; } /* LEDs on */
static unsigned test_off_mask; /* bit n: network n switched off */
int wlan_net_off(int n) { return (test_off_mask >> n) & 1; }
static unsigned test_nat_mask;
int fw_rules_net_nat(int n) { return (test_nat_mask >> n) & 1; }
/* interfaces of device_state: bit n of the masks = raN */
static unsigned test_if_down, test_if_missing;
int netif_counters(const char *name, unsigned long *rb, unsigned long *tb, unsigned long *rp,
        unsigned long *tp, unsigned long *er, int *up)
{
    int n = name[0] == 'r' ? name[2] - '0' : -1;
    if (n >= 0 && (test_if_missing >> n & 1)) return -1;
    *rb = *tb = 4294967295UL; *rp = *tp = *er = 4294967295UL;
    *up = !(n >= 0 && (test_if_down >> n & 1));
    return 0;
}
int netif_totals(const char *name, unsigned long *rh, unsigned long *rl, unsigned long *th, unsigned long *tl)
{
    int n = name[0] == 'r' ? name[2] - '0' : -1;
    if (n >= 0 && (test_if_missing >> n & 1)) return -1;
    if (!strcmp(name, "wg0")) { *rh = 1; *rl = 436; *th = 2; *tl = 380; return 0; }
    *rh = *rl = *th = *tl = 4294967295UL;
    return 0;
}
int sched_tz(void) { return -180; }
unsigned long wg_ecos_unix_time(int sync) { return 0; }
int net_extra_eth_net(void) { return 0; }
static unsigned long SYS_wan_ip;
int HTTPD_reconf;
#define MON_CMD_REBOOT 2
static int reboots;
static void mon_snd_cmd(int cmd) { assert(cmd==MON_CMD_REBOOT); reboots++; }
static int test_group_wait;
static unsigned test_shared_nets;
int group_wait_left(void) { return test_group_wait; }
unsigned group_shared_nets(void) { return test_shared_nets; }
void group_reboot(void) { mon_snd_cmd(MON_CMD_REBOOT); }
int wg_ecos_state(void) { return 4; }
const char *wg_ecos_status(void) { return "Connected to 164.163.10.88:51820"; }
int wg_ecos_public_key(char b64[45]) { strcpy(b64,"cfMOYfs5ZT4ic035jD9qCG4UM/KgpdfZNUNhynZ2KS4="); return 0; }
long wg_ecos_handshake_age(void) { return 12; }
void wg_ecos_counters(unsigned long *rx, unsigned long *tx) { *rx = 436; *tx = 380; }
int wg_b64_decode32(unsigned char out[32], const char *s) { size_t i; (void)out; if (strlen(s) != 44 || s[43] != '=') return -1; for (i = 0; i < 43; i++) if (!strchr("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/", s[i])) return -1; return 0; }
const int CLI_boot_ids[16] = { 9001, 9002, 9003, 9004, 9005, 9006, 9007, 9008, 9009, 9010, 9011, 9012, 9013, 9014, 9015, 9016 };
const char *CLI_boot_result(int n) { return n == 0 ? "ok" : "unknown command"; }
const char *ramboot_web_state(void) { return "idle"; }
const char *ramboot_web_error(void) { return "none"; }
int ramboot_web_busy(void) { return 0; }
int ramboot_fw_incomplete(void) { return 0; }
int ramboot_cal_incomplete(void) { return 0; }
/* logging options (init/logbuf.c, Wi-Fi driver level) */
int logbuf_serial_quiet_get(void) { return 0; }
int logbuf_serial_sleeping(void) { return 0; }
void logbuf_serial_quiet(int minutes) { (void)minutes; }
unsigned long RTDebugLevel = 1;
#ifdef CFG_RT_ENTRY
/* static routes (init/static_rt.c, its host part): the routes page code is compiled when test_wifi_ui.py extracts it */
/* the string size is a number of the harness' own numbering (a few characters): a saved route needs the real one */
#undef CFG_STR_MAX_SZ
#define CFG_STR_MAX_SZ 256
#define STATIC_RT_HOST_TEST
#include "static_rt.c"
static int routes_removed, routes_applied;
static int diag_calls;
static void diag_printf(const char *fmt, ...) { (void)fmt; diag_calls++; }
void rt_routes_remove(void) { routes_removed++; }
void rt_routes_apply(void) { routes_applied++; }
/* the stored routes, as init/static_rt.c reads them (the DNS check of a save, init/net_extra.c) */
int rt_routes_get(int i, struct rt_route *r)
{
 return i >= 0 && i < RT_ROUTES_MAX && cfg[slot(CFG_RT_ENTRY + i + 1)][0] ? rt_entry_parse(cfg[slot(CFG_RT_ENTRY + i + 1)], r) : -1;
}
/* CFG_del: the entry goes and the later ones of the group move down by one (cfg/cfg_prof.c, cfg_del with adjustment) */
static int CFG_del(int id) {
 int g = slot(CFG_RT_ENTRY + 1), last = slot(CFG_RT_ENTRY + RT_ROUTES_MAX), k = slot(id), j;
 assert(k >= g && k <= last);
 for (j = k; j < last; j++) strcpy(cfg[j], cfg[j + 1]);
 cfg[last][0] = 0;
 return 0;
}
#endif
/* what the devices handlers (ACTION=devices, client, wifiaccess) call: the device the page is used from, the Wi-Fi apply, the DHCP reload, the driver */
static int req_net;
static unsigned char req_mac[6];
static int wifi_ui_requester(http_req *req, unsigned char mac[6]) { memcpy(mac, req_mac, 6); return req_net; }
static int applies, reloads, drv_n;
static char drv_log[16][48];
void wlan_apply_runtime(void) { applies++; }
static int lives;
static unsigned live_mask;
void live_apply(unsigned groups) { lives++; live_mask = groups; }
void DHCPD_reservations_reload(void) { reloads++; }
int wlan_drv_set(const char *ifn, const char *cmd) { if (drv_n < 16) snprintf(drv_log[drv_n], sizeof drv_log[0], "%s %s", ifn, cmd); drv_n++; return 0; }
/* traffic and forwarding rules: the host parts of init/fw_rules.c and init/port_fwd.c. Their keys
 * share the slots of the other settings: the two handlers read and write nothing else */
#define FW_RULES_HOST_TEST
#include "fw_rules.c"
#define PORT_FWD_HOST_TEST
#include "port_fwd.c"
#define FW_RULE_CFG(i) (1+(i))
#define PF_CFG(i) (101+(i))
void fw_rules_reload(void) { applies++; }
void pf_reload(void) { applies++; }
void sched_led_apply(void) { applies++; }
void btn_reload(void) { applies++; }
/* POOL_PARSE */
static int backup_reads;
static int CFG_backup_text(char *buf, int size) { backup_reads++; return snprintf(buf, size, "#PROFILE\nsecret\n"); }
static int httpd_write(http_req *req, char *buf, int len) { (void)req; strncat(output, buf, len); return len; }
/* IMPLEMENTATION */
static int wifi_ui_restart(void) { return 0; }
static int uplink_up=1;
static int wifi_ui_uplink_connected(void) { return uplink_up; }
/* a request starts over whatever the stack held: 0xdeadbeef here, then request_init as in the
 * web server, so a handler reading a field nobody sets stops the test */
static http_req post, get;
static void fresh(http_req *req, int method) {
 size_t i;
 for(i=0;i<sizeof *req;i++)((unsigned char *)req)[i]="\xef\xbe\xad\xde"[i&3];
 request_init(req);req->method=method;
}
static void setup(const char *mode) {
 fresh(&post,METHOD_POST);fresh(&get,METHOD_GET);
 int i; const char *n[]={"MODE","SSID","PASSWORD","CHANNEL","UPLINK_SSID","UPLINK_PASSWORD","UPLINK_SECURITY",NULL};
 const char *v[]={mode,"Test AP","test-pass-123","6","Test uplink","uplink-pass-123","wpa2",NULL};
 for(i=0;i<12;i++){names[i]=i<8?n[i]:NULL;values[i]=i<8?v[i]:NULL;}
 for(i=0;i<256;i++)strcpy(cfg[i],"original");
 sets=0;fail_at=-1;output[0]=0;wifi_ui_busy=0;save_fail=0;test_group_wait=0;test_shared_nets=0;cfg_user_unsaved=0;commit_rc=1;saves=0;HTTPD_reconf=0;reboots=0;applies=reloads=drv_n=0;req_net=0;memset(req_mac,0,6);
}
/* a request refused at any of its writes: the settings all as before, nothing saved, no restart; k = the write that fails */
static char cfg_before[256][256];
#define UNDONE(SETUP, CALL) do{int k_,j_;for(k_=1;k_<200;k_++){SETUP;memcpy(cfg_before,cfg,sizeof cfg);fail_at=k_;CALL;if(!strcmp(output,"OK"))break;\
 if(strcmp(output,"ERROR: settings could not be applied")){fprintf(stderr,"%s: %s\n",#CALL,output);abort();}for(j_=0;j_<256;j_++)assert(!strcmp(cfg[j_],cfg_before[j_]));assert(!saves&&!reboots&&!applies);}\
 assert(k_>1&&k_<200&&sets==k_-1);}while(0)
/* the request's items: name, value, name, value ... (a NULL value is an item without a value; query(NULL) = no items) */
static void query_(const char *k, ...) {
 va_list ap; int i = 0; const char *v;
 for(i=0;i<32;i++){names[i]=NULL;values[i]=NULL;}
 va_start(ap,k);
 for(i=0;k&&i<8;i++){v=va_arg(ap,const char *);names[i]=k;values[i]=v;k=va_arg(ap,const char *);}
 va_end(ap);
}
#define query(...) query_(__VA_ARGS__, (const char *)0)
static int starts(const char *prefix) { return !strncmp(output,prefix,strlen(prefix)); }
/* LIVE=1 on setup_apply: the form of the page, network 1 the LAN and network 2 NAT */
static void item(const char *k, const char *v) {
 int i; for(i=0;i<32&&names[i]&&strcmp(names[i],k);i++); assert(i<32); names[i]=k; values[i]=v;
}
static void live_form(int wifi) {
 static const char *f[]={"CHANNEL","6","COUNT","2",
  "SSID1","home","SECURITY1","wpa2","PASSWORD1","home-pass-1","TYPE1","nat","ADDRESS1","192.168.50.1/24","HIDDEN1","0","RSSI1","0",
  "SSID2","guest","SECURITY2","wpa2","PASSWORD2","guest-pass-1","TYPE2","nat","ADDRESS2","10.0.2.1/24","INTERNET2","1","REACH2","lan",
  "ISOLATE2","0","HIDDEN2","0","SCHED2","","DNS2","","RSSI2","0","VIA2","wan","POOL2",""};
 size_t j; int i;
 for(i=0;i<32;i++){names[i]=NULL;values[i]=NULL;}
 item("UPLINK",wifi?"wifi":"cable");
 for(j=0;j<sizeof f/sizeof *f;j+=2)item(f[j],f[j+1]);
 if(wifi){item("UPLINK_SSID","AP31");item("UPLINK_SECURITY","wpa2");item("UPLINK_PASSWORD","uplink-pass-1");item("ETHERNET","net1");item("UPLINK_MAT","0");}
}
static void live_reset(void) { output[0]=0;sets=saves=reboots=applies=lives=drv_n=0;live_mask=0;commit_rc=1;save_fail=0;cfg_user_unsaved=0;fail_at=-1; }
/* the settings as a normal save of the form leaves them, then the same form with LIVE=1 */
static void live_saved(int wifi) {
 live_reset();setup("ap");live_form(wifi);CGI_setup_apply(&post);
 assert(!strcmp(output,"OK")&&reboots==1&&saves==1&&!lives);
 live_reset();live_form(wifi);item("LIVE","1");
}
static int live_changed(void) { int j,n=0; for(j=0;j<256;j++)n+=strcmp(cfg[j],cfg_before[j])!=0; return n; }
static void live_ok(int wifi, const char *k, const char *v, int id, const char *want, unsigned mask) {
 live_saved(wifi);item(k,v);memcpy(cfg_before,cfg,sizeof cfg);CGI_setup_apply(&post);
 if(strcmp(output,"OK")||strcmp(cfg[id],want)||live_mask!=mask){fprintf(stderr,"live %s=%s: %s '%s' %u\n",k,v,output,cfg[id],live_mask);abort();}
 assert(lives==1&&saves==1&&!reboots&&live_changed()==1);
}
static void live_refused(int wifi, const char *k, const char *v, const char *k2, const char *v2) {
 live_saved(wifi);item(k,v);if(k2)item(k2,v2);memcpy(cfg_before,cfg,sizeof cfg);CGI_setup_apply(&post);
 if(strcmp(output,"ERROR: restart needed")){fprintf(stderr,"live %s=%s: %s\n",k,v,output);abort();}
 assert(!sets&&!saves&&!reboots&&!lives&&!applies&&!memcmp(cfg,cfg_before,sizeof cfg));
}
/* nothing to do: not a single write, so nothing for the flash */
static void live_same(void) {
 commit_rc=0;memcpy(cfg_before,cfg,sizeof cfg);CGI_setup_apply(&post);
 if(strcmp(output,"OK")||sets){fprintf(stderr,"live same: %s, %d writes\n",output,sets);abort();}
 assert(!saves&&!reboots&&!live_mask&&!memcmp(cfg,cfg_before,sizeof cfg));
}
static void live_tests(void) {
 int w;
 for(w=0;w<2;w++){
  live_ok(w,"RSSI2","-70",CFG_SYS_RSSI_NET,"0;-70;0;0;0;0;0",LIVE_WIFI);
  live_ok(w,"SCHED2","22:00-07:00",CFG_SYS_NET2_SCHED,"22:00-07:00",LIVE_SCHED);
  live_ok(w,"HIDDEN1","1",CFG_WLN_HideSSID,"1;0;0;0;0;0;0",LIVE_WIFI);
  live_ok(w,"HIDDEN2","1",CFG_WLN_HideSSID,"0;1;0;0;0;0;0",LIVE_WIFI);
  live_ok(w,"ISOLATE2","1",CFG_WLN_NoForwarding,"0;1;0;0;0;0;0",LIVE_WIFI|LIVE_NET);
  live_ok(w,"INTERNET2","0",CFG_SYS_NET2_INTERNET,"0",LIVE_NET);
  live_ok(w,"REACH2","lan,device",CFG_SYS_NET2_REACH,"lan,device",LIVE_NET);
  /* the clients keep the old DNS server until they renew: not without a restart */
  live_refused(w,"DNS2","9.9.9.9",NULL,NULL);
  live_refused(w,"SSID1","house",NULL,NULL);
  live_refused(w,"SSID2","lodger",NULL,NULL);
  live_refused(w,"PASSWORD2","guest-pass-2",NULL,NULL);
  live_refused(w,"SECURITY2","open",NULL,NULL);
  live_refused(w,"ADDRESS1","192.168.20.1/24",NULL,NULL);
  live_refused(w,"ADDRESS2","10.0.3.1/24",NULL,NULL);
  live_refused(w,"TYPE2","bridge",w?"ETHERNET":NULL,"internet");
  live_refused(w,"COUNT","1",NULL,NULL);
  live_refused(w,"VIA2","wg",NULL,NULL);
  live_refused(w,"POOL2","10.0.2.20-10.0.2.60",NULL,NULL);
  live_refused(w,"DHCP1","0",NULL,NULL);
  /* the other uplink: the whole form changes */
  live_saved(w);live_form(!w);item("LIVE","1");memcpy(cfg_before,cfg,sizeof cfg);CGI_setup_apply(&post);assert(!strcmp(output,"ERROR: restart needed")&&!sets&&!saves&&!lives&&!memcmp(cfg,cfg_before,sizeof cfg));
  /* live and not: nothing at all is written */
  live_refused(w,"HIDDEN2","1","SSID2","lodger");
  live_refused(w,"SCHED2","22:00-07:00","POOL2","10.0.2.20-10.0.2.60");
  live_saved(w);live_same();
  /* saved lists shorter than the networks, empty items meaning the default, password left empty */
  live_saved(w);strcpy(cfg[CFG_WLN_AuthMode],"WPA2PSK;WPA2PSK");strcpy(cfg[CFG_WLN_EncrypType],"AES;AES");strcpy(cfg[CFG_WLN_NoForwarding],"0");strcpy(cfg[CFG_WLN_HideSSID],"");
  strcpy(cfg[CFG_SYS_NET1_INTERNET],"");strcpy(cfg[CFG_SYS_NET2_INTERNET],"");strcpy(cfg[CFG_SYS_NET1_VIA],"");strcpy(cfg[CFG_SYS_NET2_VIA],"");strcpy(cfg[CFG_SYS_NET1_REACH],"");
  live_same();
  live_saved(w);item("PASSWORD1","");item("PASSWORD2","");live_same();
  /* an open network keeps a key of no use */
  live_saved(w);item("SECURITY2","open");item("PASSWORD2","");strcpy(cfg[CFG_WLN_AuthMode],"WPA2PSK;OPEN");strcpy(cfg[CFG_WLN_EncrypType],"AES;NONE");live_same();
 }
 /* with a Wi-Fi uplink the channel is the uplink's: not a change, not written */
 live_saved(1);item("CHANNEL","11");live_same();
 live_refused(0,"CHANNEL","11",NULL,NULL);
 live_refused(1,"UPLINK_PASSWORD","uplink-pass-2",NULL,NULL);
 live_refused(1,"UPLINK_MAT","1",NULL,NULL);
 live_refused(1,"ETHERNET","net2",NULL,NULL);
 /* a failed write puts every value back; a failed save still applies what is now current */
 UNDONE((live_saved(0),item("HIDDEN2","1"),item("SCHED2","22:00-07:00")), CGI_setup_apply(&post));
 live_saved(0);item("HIDDEN2","1");save_fail=1;CGI_setup_apply(&post);assert(!strcmp(output,"ERROR: saving to flash failed")&&lives==1&&live_mask==LIVE_WIFI&&!reboots);
 /* a restart waits for the group: a schedule could bring up a network with the old password */
 restart_pending=1;
 live_refused(0,"SCHED2","22:00-07:00",NULL,NULL);
 live_refused(0,"SCHED2","22:00-07:00","HIDDEN2","1");
 live_ok(0,"HIDDEN2","1",CFG_WLN_HideSSID,"0;1;0;0;0;0;0",LIVE_WIFI);
 restart_pending=0;
 /* without LIVE=1 as before: saved and restarted */
 live_saved(0);item("LIVE","0");item("HIDDEN2","1");CGI_setup_apply(&post);assert(!strcmp(output,"OK")&&reboots==1&&saves==1&&!lives);
 puts("PASS: setup saved without a restart (LIVE=1): live fields applied, any other refused with nothing written, same form no write");
}
/* the unit's "connect again for lost broadcasts": never saved = on, "0" = off */
static void rejoin_tests(void) {
 const char *bad[]={"","2","on","00","1 "};
 size_t i;
 setup("repeater");strcpy(cfg[CFG_WLN_ApCliEnable],"1");CGI_wifi_state(&post);assert(strstr(output,"\"uplink_rejoin\":1"));
 setup("repeater");strcpy(cfg[CFG_WLN_ApCliEnable],"1");strcpy(cfg[CFG_WAN_UPLINK_REJOIN],"0");CGI_wifi_state(&post);assert(strstr(output,"\"uplink_rejoin\":0"));
 /* not sent: never written */
 live_saved(1);assert(!strcmp(cfg[CFG_WAN_UPLINK_REJOIN],"original"));
 /* saved with a restart, off and on again; not sent: kept */
 live_reset();live_form(1);item("UPLINK_REJOIN","0");CGI_setup_apply(&post);assert(!strcmp(output,"OK")&&!strcmp(cfg[CFG_WAN_UPLINK_REJOIN],"0")&&reboots==1&&saves==1);
 live_reset();live_form(1);CGI_setup_apply(&post);assert(!strcmp(output,"OK")&&!strcmp(cfg[CFG_WAN_UPLINK_REJOIN],"0"));
 live_reset();live_form(1);item("UPLINK_REJOIN","1");CGI_setup_apply(&post);assert(!strcmp(output,"OK")&&!cfg[CFG_WAN_UPLINK_REJOIN][0]&&reboots==1);
 for(i=0;i<sizeof bad/sizeof *bad;i++){
  live_reset();live_form(1);item("UPLINK_REJOIN",bad[i]);memcpy(cfg_before,cfg,sizeof cfg);CGI_setup_apply(&post);
  assert(!strcmp(output,"ERROR: UPLINK_REJOIN must be 0 or 1")&&!sets&&!saves&&!reboots&&!memcmp(cfg,cfg_before,sizeof cfg));
 }
 /* the driver reads it at start only */
 live_refused(1,"UPLINK_REJOIN","0",NULL,NULL);
 live_saved(1);strcpy(cfg[CFG_WAN_UPLINK_REJOIN],"");item("UPLINK_REJOIN","1");live_same();
 puts("PASS: uplink reconnection setting: on when never saved, off and on saved with a restart, other values refused");
}
static void rejected(void) { CGI_wifi_apply(&post);assert(!strncmp(output,"ERROR:",6));assert(sets==0); }
int main(void) {
 int i;
 setup("invalid");rejected();
 setup("ap");values[2]="short";rejected();
 setup("ap");values[1]="bad\nSSID";rejected();
 setup("ap");values[1]="123456789012345678901234567890123";rejected();
 setup("ap");values[3]="6bad";rejected();
 setup("ap");values[3]="0";rejected();
 setup("repeater");values[6]="wpa3";rejected();
 setup("repeater");values[5]="short";rejected();
 setup("ap");CGI_wifi_apply(&get);assert(sets==0);assert(strstr(output,"POST required"));
 setup("ap");wifi_ui_busy=1;rejected();
 setup("ap");names[7]="SAVE";values[7]="invalid";rejected();assert(!cfg_user_unsaved);
 /* a change is unsaved until a save works: SAVE=0, a queued save, a refused request */
 setup("ap");names[7]="SAVE";values[7]="0";CGI_wifi_apply(&post);assert(cfg_user_unsaved==1);
 setup("ap");CGI_wifi_apply(&post);assert(cfg_user_unsaved==1);assert(!CFG_save_user());assert(!cfg_user_unsaved);
 setup("ap");fail_at=7;CGI_wifi_apply(&post);assert(!cfg_user_unsaved);
 /* router mode saves before restarting: cleared when it works, kept when it fails */
 setup("ap");strcpy(cfg[CFG_SYS_OPMODE],"1");CGI_wifi_apply(&post);assert(!strcmp(output,"OK"));assert(!cfg_user_unsaved);
 setup("ap");strcpy(cfg[CFG_SYS_OPMODE],"1");save_fail=1;CGI_wifi_apply(&post);assert(strstr(output,"ERROR: saving"));assert(cfg_user_unsaved==1);
 setup("ap");names[7]="SAVE";values[7]="1";CGI_wifi_apply(&post);assert(!strcmp(output,"OK"));assert(wifi_ui_save_pending==1);
 setup("ap");names[7]="SAVE";values[7]="0";CGI_wifi_apply(&post);assert(!strcmp(output,"OK"));assert(wifi_ui_save_pending==0);
 setup("ap");CGI_wifi_apply(&post);assert(!strcmp(output,"OK"));assert(wifi_ui_save_pending==1);assert(!strcmp(cfg[CFG_SYS_OPMODE],"3"));assert(!strcmp(cfg[CFG_LAN_IP_MODE],"0"));assert(!strcmp(cfg[CFG_LAN_DHCPD_EN],"0"));assert(!strcmp(cfg[CFG_WLN_AutoSSID],"1"));assert(!strcmp(cfg[CFG_WLN_ApCliEnable],"0"));assert(!strcmp(cfg[CFG_WLN_MACRepeaterEn],"0"));assert(!strcmp(cfg[CFG_WLN_AuthMode],"WPA2PSK;OPEN;OPEN;OPEN"));
 setup("repeater");CGI_wifi_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_WLN_ApCliEnable],"1"));assert(!strcmp(cfg[CFG_WLN_MACRepeaterEn],"1"));assert(!strcmp(cfg[CFG_WLN_ApCliAuthMode],"WPA2PSK"));assert(!strcmp(cfg[CFG_WLN_ApCliWPAPSK],"uplink-pass-123"));
 setup("repeater");values[6]="open";values[5]=NULL;CGI_wifi_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_WLN_ApCliEncrypType],"NONE"));assert(!strcmp(cfg[CFG_WLN_ApCliWPAPSK],""));
 setup("repeater");values[6]="mixed";CGI_wifi_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_WLN_ApCliAuthMode],"WPAPSKWPA2PSK"));
 setup("ap");fail_at=7;CGI_wifi_apply(&post);assert(strstr(output,"ERROR:"));for(i=0;i<256;i++)assert(!strcmp(cfg[i],"original"));
 setup("ap");strcpy(cfg[CFG_WLN_SSID1],"</script>\"&");CGI_wifi_state(&post);assert(strstr(output,"\\u003c/script\\u003e"));assert(!strstr(output,"</script>"));assert(!strstr(output,"test-pass"));
 /* last restart: the reason read at boot (none yet: power on), then each reason by its name */
 setup("ap");CGI_wifi_state(&post);assert(strstr(output,"\"last_restart\":\"power_on\""));assert(strstr(output,"\"group_restart_pending\":0"));assert(strstr(output,"\"group_offline\":2,\"group_no_controller\":1"));
 restart_reason_set(RR_WATCHDOG,1);assert(restart_reason_take(0)==RR_WATCHDOG);setup("ap");CGI_wifi_state(&post);assert(strstr(output,"\"last_restart\":\"watchdog\""));
 assert(restart_reason_take(0)==RR_UNANNOUNCED);setup("ap");CGI_wifi_state(&post);assert(strstr(output,"\"last_restart\":\"unannounced\""));
 /* Device network security */
 setup("ap");names[8]="DEVICE_SECURITY";values[8]="open";values[2]="";CGI_wifi_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_WLN_AuthMode],"OPEN;OPEN;OPEN;OPEN"));assert(!strcmp(cfg[CFG_WLN_EncrypType],"NONE;NONE;NONE;NONE"));assert(!strcmp(cfg[CFG_WLN_WPAPSK1],""));
 setup("ap");values[2]=NULL;CGI_wifi_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_WLN_AuthMode],"OPEN;OPEN;OPEN;OPEN"));
 setup("ap");names[8]="DEVICE_SECURITY";values[8]="wpa2";values[2]="";strcpy(cfg[CFG_WLN_AuthMode],"WPA2PSK;OPEN;OPEN;OPEN");strcpy(cfg[CFG_WLN_WPAPSK1],"stored-pass-1");CGI_wifi_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_WLN_WPAPSK1],"stored-pass-1"));
 setup("ap");names[8]="DEVICE_SECURITY";values[8]="wpa2";values[2]="";strcpy(cfg[CFG_WLN_AuthMode],"OPEN;OPEN;OPEN;OPEN");rejected();
 setup("ap");names[8]="DEVICE_SECURITY";values[8]="wep";rejected();
 /* Stored uplink password is kept only for the same uplink SSID */
 setup("repeater");values[5]="";strcpy(cfg[CFG_WLN_ApCliSsid],"Test uplink");strcpy(cfg[CFG_WLN_ApCliWPAPSK],"uplink-stored-1");CGI_wifi_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_WLN_ApCliWPAPSK],"uplink-stored-1"));
 setup("repeater");values[5]="";strcpy(cfg[CFG_WLN_ApCliSsid],"Other");strcpy(cfg[CFG_WLN_ApCliWPAPSK],"uplink-stored-1");rejected();
 /* State reports uplink status in repeater mode and never passwords */
 setup("repeater");strcpy(cfg[CFG_WLN_ApCliEnable],"1");strcpy(cfg[CFG_SYS_ADMPASS],"secret-admin");CGI_wifi_state(&post);assert(strstr(output,"\"uplink_status\":\"connected\""));assert(strstr(output,"\"admin_password_set\":1"));assert(!strstr(output,"secret-admin"));assert(strstr(output,"\"chip\":\"MT7628KN\",\"board\":\"" BOARD_NAME "\",\"version\":"));assert(strstr(output,"\"ram_run\":0,"));
 ram_run=1;output[0]=0;setup("repeater");CGI_wifi_state(&post);assert(strstr(output,"\"ram_run\":1,"));ram_run=0;
 /* Administration */
#define ADMIN(u,p,c,cur) do{setup("ap");names[0]="USER";values[0]=(u);names[1]="PASSWORD";values[1]=(p);names[2]="CONFIRM";values[2]=(c);names[3]="CURRENT";values[3]=(cur);for(i=4;i<12;i++)names[i]=NULL;}while(0)
 ADMIN("admin","new-pass-1","new-pass-1","");strcpy(cfg[CFG_SYS_ADMPASS],"");CGI_admin_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_ADMPASS],"new-pass-1"));assert(HTTPD_reconf==1);
 ADMIN("admin","new-pass-1","new-pass-2","");strcpy(cfg[CFG_SYS_ADMPASS],"");CGI_admin_apply(&post);assert(strstr(output,"do not match"));assert(sets==0);
 ADMIN("ad min","new-pass-1","new-pass-1","");CGI_admin_apply(&post);assert(strstr(output,"ERROR"));assert(sets==0);
 ADMIN("ad:min","new-pass-1","new-pass-1","");CGI_admin_apply(&post);assert(strstr(output,"ERROR"));assert(sets==0);
 ADMIN("admin","short","short","");strcpy(cfg[CFG_SYS_ADMPASS],"");CGI_admin_apply(&post);assert(strstr(output,"ERROR"));assert(sets==0);
 ADMIN("admin","new-pass-1","new-pass-1","wrong");strcpy(cfg[CFG_SYS_ADMPASS],"old-pass-1");CGI_admin_apply(&post);assert(strstr(output,"current password"));assert(sets==0);
 ADMIN("admin","new-pass-1","new-pass-1","old-pass-1");strcpy(cfg[CFG_SYS_ADMPASS],"old-pass-1");CGI_admin_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_ADMPASS],"new-pass-1"));
 ADMIN("admin","","","old-pass-1");strcpy(cfg[CFG_SYS_ADMPASS],"old-pass-1");CGI_admin_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_ADMPASS],""));
 ADMIN("admin","new-pass-1","new-pass-1","");strcpy(cfg[CFG_SYS_ADMPASS],"");save_fail=1;CGI_admin_apply(&post);assert(strstr(output,"saving"));
 /* nothing changed: no flash write, unless the settings in RAM are still not saved */
 ADMIN("admin","new-pass-1","new-pass-1","");strcpy(cfg[CFG_SYS_ADMPASS],"");CGI_admin_apply(&post);assert(!strcmp(output,"OK"));assert(!cfg_user_unsaved);
 ADMIN("admin","new-pass-1","new-pass-1","");strcpy(cfg[CFG_SYS_ADMPASS],"");commit_rc=0;CGI_admin_apply(&post);assert(!strcmp(output,"OK"));assert(saves==0);
 ADMIN("admin","new-pass-1","new-pass-1","");strcpy(cfg[CFG_SYS_ADMPASS],"");commit_rc=0;cfg_user_unsaved=1;CGI_admin_apply(&post);assert(!strcmp(output,"OK"));assert(saves==1);assert(!cfg_user_unsaved);
 /* nothing changed: no save, so no new seed either; a written save takes one */
 ADMIN("admin","new-pass-1","new-pass-1","");strcpy(cfg[CFG_SYS_ADMPASS],"");commit_rc=0;seeds=0;CGI_admin_apply(&post);assert(!saves&&!seeds);
 ADMIN("admin","new-pass-1","new-pass-1","");strcpy(cfg[CFG_SYS_ADMPASS],"");seeds=0;CGI_admin_apply(&post);assert(saves==1&&seeds==1);
 ADMIN("admin","new-pass-1","new-pass-1","");CGI_admin_apply(&get);assert(strstr(output,"POST required"));assert(sets==0);
 setup("repeater");strcpy(cfg[CFG_WLN_ApCliEnable],"1");uplink_up=0;CGI_wifi_state(&post);assert(strstr(output,"\"uplink_status\":\"disconnected\""));
 setup("repeater");strcpy(cfg[CFG_WLN_ApCliEnable],"1");uplink_up=2;CGI_wifi_state(&post);assert(strstr(output,"\"uplink_status\":\"authenticating\""));uplink_up=1;
 /* WireGuard */
#define WGK "YrZ7dX/8XFcP54QatyBWLDXipzhGnLWtvf1iPwG9bCA="
#define WG(e,a,k,h,p,ka,psk) do{setup("ap");names[0]="ENABLED";values[0]=(e);names[1]="ADDRESS";values[1]=(a);names[2]="PEER_PUBLIC_KEY";values[2]=(k);names[3]="ENDPOINT";values[3]=(h);names[4]="PORT";values[4]=(p);names[5]="KEEPALIVE";values[5]=(ka);names[6]="PRESHARED_KEY";values[6]=(psk);for(i=7;i<12;i++)names[i]=NULL;}while(0)
 WG("1","10.8.0.30/24",WGK,"br.example","51820","25","");strcpy(cfg[CFG_SYS_ADMPASS],"admin-pass-1");CGI_wg_apply(&post);assert(!strcmp(output,"OK"));assert(reboots==1);assert(!strcmp(cfg[CFG_SYS_WG_ADDR],"10.8.0.30/24"));assert(!strcmp(cfg[CFG_SYS_WG_PEER],WGK));assert(!strcmp(cfg[CFG_SYS_WG_KEEPALIVE],"25"));assert(!strcmp(cfg[CFG_SYS_WG_PSK],""));
 WG("1","10.8.0.30/24",WGK,"br.example","51820","25","keep");strcpy(cfg[CFG_SYS_ADMPASS],"x");strcpy(cfg[CFG_SYS_WG_PSK],"stored");CGI_wg_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_WG_PSK],"stored"));
 WG("1","10.8.0.30/24",WGK,"br.example","51820","25",WGK);strcpy(cfg[CFG_SYS_ADMPASS],"x");CGI_wg_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_WG_PSK],WGK));
 WG("1","10.8.0.30/24",WGK,"br.example","51820","25","");strcpy(cfg[CFG_SYS_ADMPASS],"");CGI_wg_apply(&post);assert(strstr(output,"admin password"));assert(sets==0&&reboots==0);
 WG("1","",WGK,"br.example","51820","25","");strcpy(cfg[CFG_SYS_ADMPASS],"x");CGI_wg_apply(&post);assert(strstr(output,"required"));assert(sets==0);
 WG("0","","","","51820","25","");CGI_wg_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_WG_EN],"0"));
 WG("1","10.8.0.30",WGK,"br.example","51820","25","");CGI_wg_apply(&post);assert(strstr(output,"address"));assert(sets==0);
 WG("1","10.8.0.300/24",WGK,"br.example","51820","25","");CGI_wg_apply(&post);assert(strstr(output,"address"));assert(sets==0);
 WG("1","10.8.0.30/40",WGK,"br.example","51820","25","");CGI_wg_apply(&post);assert(strstr(output,"address"));assert(sets==0);
 WG("1","10.8.0.30/24","short","br.example","51820","25","");CGI_wg_apply(&post);assert(strstr(output,"peer public key"));assert(sets==0);
 WG("1","10.8.0.30/24",WGK,"bad host","51820","25","");CGI_wg_apply(&post);assert(strstr(output,"endpoint"));assert(sets==0);
 WG("1","10.8.0.30/24",WGK,"br.example","0","25","");CGI_wg_apply(&post);assert(strstr(output,"port"));assert(sets==0);
 WG("1","10.8.0.30/24",WGK,"br.example","51820","9999","");CGI_wg_apply(&post);assert(strstr(output,"keepalive"));assert(sets==0);
 WG("1","10.8.0.30/24",WGK,"br.example","51820","25","bad");CGI_wg_apply(&post);assert(strstr(output,"preshared"));assert(sets==0);
 WG("1","10.8.0.30/24",WGK,"br.example","51820","25","");CGI_wg_apply(&get);assert(strstr(output,"POST required"));assert(sets==0);
 /* /32 and /31 (as in most configuration files), /30 and /24, last octet 0, 1, 3 and 255 */
#define WGA(addr) do{WG("1",addr,WGK,"br.example","51820","25","");strcpy(cfg[CFG_SYS_ADMPASS],"x");CGI_wg_apply(&post);}while(0)
 {
  int k;	/* WG() uses i */
  static const char *const good[]={"10.8.0.0/32","10.8.0.1/32","10.8.0.3/32","10.8.0.255/32","10.8.0.0/31","10.8.0.1/31","10.8.0.3/31","10.8.0.255/31","10.8.0.1/30","10.8.0.1/24","10.8.0.3/24"};
  static const char *const bad[]={"10.8.0.0/30","10.8.0.3/30","10.8.0.255/30","10.8.0.0/24","10.8.0.255/24"};
  for(k=0;k<(int)(sizeof good/sizeof *good);k++){WGA(good[k]);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_WG_ADDR],good[k]));}
  for(k=0;k<(int)(sizeof bad/sizeof *bad);k++){WGA(bad[k]);assert(!strncmp(output,"ERROR: address must be a host address",37));assert(sets==0&&reboots==0);}
 }
 /* the tunnel network must not take the addresses of the device's networks; disabled, anything goes */
#define WGN(addr,en) do{WG(en,addr,WGK,"br.example","51820","25","");strcpy(cfg[CFG_SYS_ADMPASS],"x");strcpy(cfg[CFG_SYS_OPMODE],"2");strcpy(cfg[CFG_WLN_ApCliEnable],"1");strcpy(cfg[CFG_LAN_IP],"10.0.1.1");strcpy(cfg[CFG_LAN_MSK],"255.255.255.0");strcpy(cfg[CFG_WLN_BssidNum],"2");strcpy(cfg[CFG_SYS_NET2_IP],"10.0.2.1/24");CGI_wg_apply(&post);}while(0)
 WGN("10.0.1.200/32","1");assert(!strcmp(output,"ERROR: address: the tunnel network 10.0.1.0/24 overlaps the LAN"));assert(sets==0);
 WGN("10.0.2.9/32","1");assert(!strcmp(output,"ERROR: address: the tunnel network 10.0.2.0/24 overlaps network 2"));assert(sets==0);
 WGN("10.0.9.9/16","1");assert(strstr(output,"10.0.0.0/16 overlaps the LAN"));assert(sets==0);
 up_ip=inet_addr("192.168.50.7");up_mask=inet_addr("255.255.255.0");
 WGN("192.168.50.200/31","1");assert(!strcmp(output,"ERROR: address: the tunnel network 192.168.50.0/24 overlaps the main router's network"));assert(sets==0);
 WGN("10.0.3.9/32","1");assert(!strcmp(output,"OK"));
 up_ip=0;
 WGN("10.0.2.9/32","0");assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_WG_ADDR],"10.0.2.9/32"));
 /* the Wi-Fi setup: the LAN must not take the tunnel network while WireGuard is on */
 setup("gateway");names[8]="DEVICE_SECURITY";values[8]="open";values[2]="";strcpy(cfg[CFG_SYS_WG_ADDR],"192.168.11.7/32");strcpy(cfg[CFG_SYS_WG_EN],"1");CGI_wifi_apply(&post);assert(!strcmp(output,"ERROR: LAN_ADDRESS overlaps the WireGuard network"));assert(sets==0);
 setup("gateway");names[8]="DEVICE_SECURITY";values[8]="open";values[2]="";strcpy(cfg[CFG_SYS_WG_ADDR],"192.168.11.7/32");strcpy(cfg[CFG_SYS_WG_EN],"0");CGI_wifi_apply(&post);assert(!strcmp(output,"OK"));
 setup("ap");strcpy(cfg[CFG_SYS_WG_EN],"1");strcpy(cfg[CFG_SYS_WG_PSK],"secret-psk");CGI_wifi_state(&post);assert(strstr(output,"\"wireguard\":{\"enabled\":1"));assert(strstr(output,"\"state\":\"connected\""));assert(strstr(output,"\"preshared_key_set\":1"));assert(strstr(output,"\"handshake_age\":12"));assert(strstr(output,"\"rx_bytes\":436,\"tx_bytes\":380,\"rx_total\":[1,436],\"tx_total\":[2,380]}"));assert(!strstr(output,"secret-psk"));
 /* Startup script */
#define SU(a,b) do{setup("ap");for(i=0;i<32;i++)names[i]=NULL;names[0]="COMMAND1";values[0]=(a);names[1]="COMMAND3";values[1]=(b);}while(0)
 SU("net route add 10.9.0.0 255.255.0.0 192.168.1.2","");strcpy(cfg[201],"keep me");CGI_startup_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[200],"net route add 10.9.0.0 255.255.0.0 192.168.1.2"));assert(!strcmp(cfg[202],""));assert(!strcmp(cfg[201],"keep me"));assert(reboots==0);
 SU("bad\nline","");CGI_startup_apply(&post);assert(strstr(output,"printable"));assert(sets==0);
 {static char longline[260];memset(longline,'a',201);longline[201]=0;SU(longline,"");CGI_startup_apply(&post);assert(strstr(output,"longer"));assert(sets==0);}
 SU("x","");CGI_startup_apply(&get);assert(strstr(output,"POST required"));assert(sets==0);
 SU("x","");save_fail=1;CGI_startup_apply(&post);assert(strstr(output,"saving"));
 /* SCRIPT: the whole script, one command per line; missing lines are cleared */
 setup("ap");for(i=0;i<32;i++)names[i]=NULL;strcpy(cfg[210],"old line 11");names[0]="SCRIPT";values[0]="net route add a b c\r\n\ncfg set SYS_NAME x\n";CGI_startup_apply(&post);assert(!strcmp(output,"OK"));
 assert(!strcmp(cfg[200],"net route add a b c"));assert(!strcmp(cfg[201],""));assert(!strcmp(cfg[202],"cfg set SYS_NAME x"));assert(!strcmp(cfg[210],""));
 {static char many[400];many[0]=0;for(i=0;i<17;i++)strcat(many,"x\n");setup("ap");for(i=0;i<32;i++)names[i]=NULL;names[0]="SCRIPT";values[0]=many;CGI_startup_apply(&post);assert(strstr(output,"more than 16"));assert(sets==0);}
 setup("ap");for(i=0;i<32;i++)names[i]=NULL;names[0]="SCRIPT";values[0]="ok\nbad\tline";CGI_startup_apply(&post);assert(strstr(output,"line 2"));assert(sets==0);
 setup("ap");strcpy(cfg[200],"net route add a b c");strcpy(cfg[201],"");CGI_wifi_state(&post);assert(strstr(output,"\"startup\":[{\"command\":\"net route add a b c\",\"result\":\"ok\"},{\"command\":\"\",\"result\":\"\"}"));
 puts("PASS: startup script validation, keep/clear semantics, no restart and state");
 /* Ethernet router (gateway) mode: factory default, Ethernet WAN by DHCP, own LAN */
 setup("gateway");names[8]="DEVICE_SECURITY";values[8]="open";values[2]="";CGI_wifi_apply(&post);assert(!strcmp(output,"OK"));assert(reboots==1);
 assert(!strcmp(cfg[CFG_SYS_OPMODE],"1"));assert(!strcmp(cfg[CFG_LAN_IP_MODE],"1"));assert(!strcmp(cfg[CFG_LAN_IP],"192.168.11.1"));assert(!strcmp(cfg[CFG_WAN_IP_MODE],"2"));
 assert(!strcmp(cfg[CFG_LAN_DHCPD_EN],"1"));assert(!strcmp(cfg[CFG_LAN_DHCPD_START],"192.168.11.100"));assert(!strcmp(cfg[CFG_WLN_ApCliEnable],"0"));
 setup("ap");strcpy(cfg[CFG_SYS_OPMODE],"1");strcpy(cfg[CFG_LAN_IP],"192.168.11.1");strcpy(cfg[CFG_LAN_MSK],"255.255.255.0");SYS_wan_ip=inet_addr("192.168.1.219");CGI_wifi_state(&post);
 assert(strstr(output,"\"mode\":\"gateway\""));assert(strstr(output,"\"lan\":{\"address\":\"192.168.11.1/24\""));assert(strstr(output,"\"wan_address\":\"192.168.1.219\""));assert(strstr(output,"\"layout\":\"nat\""));SYS_wan_ip=0;
 setup("ap");strcpy(cfg[CFG_SYS_OPMODE],"1");CGI_wifi_apply(&post);assert(!strcmp(output,"OK"));assert(reboots==1);assert(!strcmp(cfg[CFG_SYS_OPMODE],"3"));
 puts("PASS: gateway mode (Ethernet WAN, own network, restart on change, state)");
 /* Router (WISP) mode */
 setup("router");names[8]="DEVICE_SECURITY";values[8]="open";values[2]="";CGI_wifi_apply(&post);assert(!strcmp(output,"OK"));assert(reboots==1);
 assert(!strcmp(cfg[CFG_SYS_OPMODE],"2"));assert(!strcmp(cfg[CFG_LAN_IP_MODE],"1"));assert(!strcmp(cfg[CFG_LAN_IP],"10.0.1.1"));assert(!strcmp(cfg[CFG_LAN_MSK],"255.255.255.0"));
 assert(!strcmp(cfg[CFG_LAN_DHCPD_EN],"1"));assert(!strcmp(cfg[CFG_LAN_DHCPD_START],"10.0.1.100"));assert(!strcmp(cfg[CFG_LAN_DHCPD_END],"10.0.1.199"));
 assert(!strcmp(cfg[CFG_WLN_ApCliEnable],"1"));assert(!strcmp(cfg[CFG_WLN_MACRepeaterEn],"0"));assert(!strcmp(cfg[CFG_WLN_ApCliSsid],"Test uplink"));
 setup("router");names[8]="LAN_ADDRESS";values[8]="192.168.50.1/24";names[9]="LAN_DHCP";values[9]="0";names[10]="UPLINK_BSSID";values[10]="28:ee:52:37:d2:71";CGI_wifi_apply(&post);assert(!strcmp(output,"OK"));
 assert(!strcmp(cfg[CFG_LAN_IP],"192.168.50.1"));assert(!strcmp(cfg[CFG_LAN_DHCPD_EN],"0"));assert(!strcmp(cfg[CFG_WLN_ApCliBssid],"28:ee:52:37:d2:71"));
 setup("router");names[8]="LAN_ADDRESS";values[8]="10.0.1.0/24";CGI_wifi_apply(&post);assert(strstr(output,"LAN_ADDRESS"));assert(sets==0);
 setup("router");names[8]="UPLINK_BSSID";values[8]="zz:ee:52:37:d2:71";CGI_wifi_apply(&post);assert(strstr(output,"UPLINK_BSSID"));assert(sets==0);
 /* UPLINK_BSSID absent keeps the pin of the same uplink SSID only; empty clears it; the state reports it */
 setup("router");strcpy(cfg[CFG_WLN_ApCliSsid],"Test uplink");strcpy(cfg[CFG_WLN_ApCliBssid],"28:ee:52:37:d2:71");CGI_wifi_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_WLN_ApCliBssid],"28:ee:52:37:d2:71"));
 setup("router");strcpy(cfg[CFG_WLN_ApCliSsid],"Other");strcpy(cfg[CFG_WLN_ApCliBssid],"28:ee:52:37:d2:71");CGI_wifi_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_WLN_ApCliBssid],""));
 setup("router");strcpy(cfg[CFG_WLN_ApCliSsid],"Test uplink");strcpy(cfg[CFG_WLN_ApCliBssid],"28:ee:52:37:d2:71");names[8]="UPLINK_BSSID";values[8]="";CGI_wifi_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_WLN_ApCliBssid],""));
 setup("router");strcpy(cfg[CFG_WLN_ApCliBssid],"28:ee:52:37:d2:71");CGI_wifi_state(&post);assert(strstr(output,"\"uplink_bssid\":\"28:ee:52:37:d2:71\""));
 /* network 1 stays hidden: this form has no field for it */
 setup("ap");strcpy(cfg[CFG_WLN_HideSSID],"1;0;1;0;0;0;0");CGI_wifi_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_WLN_HideSSID],"1;0;1;0;0;0;0"));
 setup("ap");strcpy(cfg[CFG_WLN_HideSSID],"0;1");CGI_wifi_apply(&post);assert(!strcmp(cfg[CFG_WLN_HideSSID],"0;1;0;0"));
 setup("ap");strcpy(cfg[CFG_WLN_HideSSID],"");CGI_wifi_apply(&post);assert(!strcmp(cfg[CFG_WLN_HideSSID],"0;0;0;0"));
 /* leaving router mode also restarts; the extra networks' entries are kept */
 setup("ap");strcpy(cfg[CFG_SYS_OPMODE],"2");strcpy(cfg[CFG_WLN_ApCliEnable],"1");strcpy(cfg[CFG_WLN_AuthMode],"OPEN;WPA2PSK;OPEN;OPEN");strcpy(cfg[CFG_WLN_BssidNum],"3");
 CGI_wifi_apply(&post);assert(!strcmp(output,"OK"));assert(reboots==1);assert(!strcmp(cfg[CFG_SYS_OPMODE],"3"));assert(!strcmp(cfg[CFG_WLN_AuthMode],"WPA2PSK;WPA2PSK;OPEN;OPEN"));assert(!strcmp(cfg[CFG_WLN_BssidNum],"3"));
 /* Networks */
#define NETSETUP() do{setup("ap");for(i=0;i<32;i++)names[i]=NULL;strcpy(cfg[CFG_SYS_OPMODE],"2");strcpy(cfg[CFG_WLN_ApCliEnable],"1");strcpy(cfg[CFG_LAN_IP],"10.0.1.1");strcpy(cfg[CFG_LAN_MSK],"255.255.255.0");strcpy(cfg[CFG_SYS_WG_ADDR],"10.8.0.30/24");strcpy(cfg[CFG_WLN_AuthMode],"OPEN;OPEN;OPEN;OPEN");strcpy(cfg[CFG_WLN_EncrypType],"NONE;NONE;NONE;NONE");strcpy(cfg[CFG_WLN_NoForwarding],"0;0;0;0");}while(0)
#define Q(k,v) do{for(i=0;i<32&&names[i];i++);names[i]=(k);values[i]=(v);}while(0)
 NETSETUP();Q("COUNT","3");Q("SSID2","guest");Q("SECURITY2","open");Q("ADDRESS2","10.0.2.1/24");Q("ISOLATE2","1");Q("SSID3","iot");Q("SECURITY3","wpa2");Q("PASSWORD3","iot-pass-123");Q("ADDRESS3","10.0.3.1/24");Q("INTERNET3","1");Q("REACH3","lan,net2");
 CGI_networks_apply(&post);assert(!strcmp(output,"OK"));assert(reboots==1);assert(!strcmp(cfg[CFG_WLN_BssidNum],"3"));assert(!strcmp(cfg[CFG_WLN_SSID2],"guest"));assert(!strcmp(cfg[CFG_SYS_NET2_IP],"10.0.2.1/24"));
 assert(!strcmp(cfg[CFG_WLN_AuthMode],"OPEN;OPEN;WPA2PSK;OPEN;OPEN;OPEN;OPEN"));assert(!strcmp(cfg[CFG_WLN_EncrypType],"NONE;NONE;AES;NONE;NONE;NONE;NONE"));assert(!strcmp(cfg[CFG_WLN_NoForwarding],"0;1;0;0;0;0;0"));
 assert(!strcmp(cfg[CFG_WLN_WPAPSK3],"iot-pass-123"));assert(!strcmp(cfg[CFG_SYS_NET3_REACH],"lan,net2"));assert(!strcmp(cfg[CFG_SYS_NET2_INTERNET],"1"));
 NETSETUP();Q("COUNT","2");Q("SSID2","guest");Q("SECURITY2","open");Q("ADDRESS2","10.0.1.129/25");CGI_networks_apply(&post);assert(strstr(output,"overlaps the LAN"));assert(sets==0);
 NETSETUP();Q("COUNT","2");Q("SSID2","guest");Q("SECURITY2","open");Q("ADDRESS2","10.8.0.1/16");CGI_networks_apply(&post);assert(strstr(output,"WireGuard"));assert(sets==0);
 /* a /32 or /31 tunnel address reserves its /24 only while WireGuard is on; a written prefix always */
#define NETWG(addr,en) do{NETSETUP();strcpy(cfg[CFG_SYS_WG_ADDR],addr);strcpy(cfg[CFG_SYS_WG_EN],en);Q("COUNT","2");Q("SSID2","guest");Q("SECURITY2","open");Q("ADDRESS2","10.8.0.1/24");CGI_networks_apply(&post);}while(0)
 NETWG("10.8.0.30/32","1");assert(strstr(output,"WireGuard"));assert(sets==0);
 NETWG("10.8.0.255/31","1");assert(strstr(output,"WireGuard"));assert(sets==0);
 NETWG("10.8.0.30/32","0");assert(!strcmp(output,"OK"));
 NETWG("10.8.0.30/24","0");assert(strstr(output,"WireGuard"));
 NETWG("10.8.0.0/24","1");assert(!strcmp(output,"OK"));	/* not usable: it reserves nothing */
 NETSETUP();Q("COUNT","3");Q("SSID2","a");Q("SECURITY2","open");Q("ADDRESS2","10.0.2.1/24");Q("SSID3","b");Q("SECURITY3","open");Q("ADDRESS3","10.0.2.200/24");CGI_networks_apply(&post);assert(strstr(output,"overlaps ADDRESS2"));assert(sets==0);
 NETSETUP();strcpy(cfg[CFG_SYS_OPMODE],"3");Q("COUNT","2");Q("SSID2","guest");Q("SECURITY2","open");Q("ADDRESS2","10.0.2.1/24");CGI_networks_apply(&post);assert(strstr(output,"router mode"));assert(sets==0);
 NETSETUP();strcpy(cfg[CFG_SYS_OPMODE],"3");Q("COUNT","2");Q("SSID2","guest");Q("SECURITY2","open");CGI_networks_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_NET2_IP],""));
 NETSETUP();Q("COUNT","2");Q("SSID2","guest");Q("SECURITY2","open");Q("REACH2","lan,everything");CGI_networks_apply(&post);assert(strstr(output,"REACH2"));assert(sets==0);
 NETSETUP();Q("COUNT","2");Q("SSID2","guest");Q("SECURITY2","wpa2");CGI_networks_apply(&post);assert(strstr(output,"PASSWORD2 is required"));assert(sets==0);
 NETSETUP();strcpy(cfg[CFG_WLN_AuthMode],"OPEN;WPA2PSK;OPEN;OPEN");strcpy(cfg[CFG_WLN_WPAPSK2],"stored-key-22");Q("COUNT","2");Q("SSID2","guest");Q("SECURITY2","wpa2");CGI_networks_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_WLN_WPAPSK2],"stored-key-22"));
 NETSETUP();Q("COUNT","2");Q("SSID2","guest");Q("SECURITY2","open");Q("ADDRESS2","10.0.2.1/24");Q("VIA2","tunnel");CGI_networks_apply(&post);assert(strstr(output,"VIA2"));assert(sets==0);
 NETSETUP();Q("COUNT","2");Q("SSID2","guest");Q("SECURITY2","open");Q("ADDRESS2","10.0.2.1/24");Q("VIA2","wg");CGI_networks_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_NET2_VIA],"wg"));
 NETSETUP();Q("COUNT","2");Q("SSID2","guest");Q("SECURITY2","open");CGI_networks_apply(&post);assert(!strcmp(cfg[CFG_SYS_NET2_VIA],"wan"));
 NETSETUP();Q("COUNT","8");CGI_networks_apply(&post);assert(strstr(output,"COUNT"));assert(sets==0);
 NETSETUP();Q("COUNT","2");Q("SSID2","x");Q("SECURITY2","open");CGI_networks_apply(&get);assert(strstr(output,"POST required"));
 /* state */
 NETSETUP();strcpy(cfg[CFG_WLN_BssidNum],"2");strcpy(cfg[CFG_WLN_SSID2],"guest");strcpy(cfg[CFG_SYS_NET2_IP],"10.0.2.1/24");strcpy(cfg[CFG_SYS_NET2_INTERNET],"1");strcpy(cfg[CFG_LAN_DHCPD_EN],"1");strcpy(cfg[CFG_WLN_WPAPSK2],"secret-net-key");
 CGI_wifi_state(&post);assert(strstr(output,"\"mode\":\"router\""));assert(strstr(output,"\"lan\":{\"address\":\"10.0.1.1/24\",\"dhcp\":1}"));
 assert(strstr(output,"{\"id\":2,\"enabled\":1,\"ssid\":\"guest\",\"security\":\"open\",\"isolate\":0,\"hidden\":0,\"type\":\"nat\",\"address\":\"10.0.2.1/24\""));assert(strstr(output,"{\"id\":3,\"enabled\":0"));assert(strstr(output,"\"via\":\"wan\""));assert(!strstr(output,"secret-net-key"));
  setup("ap");CGI_wifi_state(&post);assert(strstr(output,"\"firmware\":{\"busy\":0,\"state\":\"idle\",\"error\":\"none\",\"incomplete\":0,\"cal_incomplete\":0}"));
 /* DHCP address range POOLn of a NAT network: absent keeps it, empty clears it, checked against the address sent with it */
#define POOL_ERR "ERROR: POOL2 must be first-last inside the network"
#define NET2(addr) do{NETSETUP();strcpy(cfg[CFG_SYS_NET2_POOL],"10.0.2.20-10.0.2.60");Q("COUNT","2");Q("SSID2","guest");Q("SECURITY2","open");Q("ADDRESS2",addr);}while(0)
 NET2("10.0.2.1/24");CGI_networks_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_NET2_POOL],"10.0.2.20-10.0.2.60"));
 NET2("10.0.2.1/24");Q("POOL2","");CGI_networks_apply(&post);assert(!strcmp(output,"OK"));assert(!cfg[CFG_SYS_NET2_POOL][0]);
 NET2("10.0.6.1/24");Q("POOL2","10.0.6.1-10.0.6.9");CGI_networks_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_NET2_POOL],"10.0.6.1-10.0.6.9"));
 NET2("10.0.6.1/24");Q("POOL2","10.0.2.30-10.0.2.40");CGI_networks_apply(&post);assert(!strcmp(output,POOL_ERR));assert(sets==0);
 NET2("10.0.6.1/24");CGI_networks_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_NET2_POOL],"10.0.2.20-10.0.2.60"));
 NET2("");Q("POOL2","junk");CGI_networks_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_NET2_POOL],"10.0.2.20-10.0.2.60"));
 NET2("10.0.2.1/24");strcpy(cfg[CFG_WLN_BssidNum],"2");CGI_wifi_state(&post);assert(strstr(output,"\"pool\":\"10.0.2.20-10.0.2.60\""));
#undef NET2
 /* DNS servers DNSn of a NAT network: absent keeps them, empty clears them; refused when the clients
  * of the network could not use them, checked against the settings of the same save */
#define DNS2(v) do{NETSETUP();strcpy(cfg[CFG_SYS_NET2_DNS],"9.9.9.9");Q("COUNT","2");Q("SSID2","guest");Q("SECURITY2","open");Q("ADDRESS2","10.0.2.1/24");if(v)Q("DNS2",v);}while(0)
#define DNS_OK(want) do{CGI_networks_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_NET2_DNS],want));}while(0)
#define DNS_NO(why) do{CGI_networks_apply(&post);assert(!strcmp(output,why));assert(sets==0&&reboots==0);}while(0)
 DNS2(NULL);DNS_OK("9.9.9.9");
 DNS2("");DNS_OK("");
 DNS2("1.1.1.1,10.0.1.53");DNS_OK("1.1.1.1,10.0.1.53");
 DNS2("1.1.1");DNS_NO("ERROR: DNS2 must be one IPv4 address, or two separated by a comma");
 DNS2("1.1.1.1,224.0.0.1");DNS_NO("ERROR: DNS2 must be one IPv4 address, or two separated by a comma");
 DNS2("10.0.2.1");DNS_NO("ERROR: DNS2: 10.0.2.1 is an address of this device, which is not a DNS server");
 DNS2("9.9.9.9,10.0.1.1");DNS_NO("ERROR: DNS2: 10.0.1.1 is an address of this device, which is not a DNS server");
 DNS2("10.0.2.255");DNS_NO("ERROR: DNS2: 10.0.2.255 is not a host address of this network");
 DNS2("10.0.2.53");DNS_OK("10.0.2.53");
 DNS2("10.0.2.53");Q("ISOLATE2","1");DNS_NO("ERROR: DNS2: 10.0.2.53 is in this network, whose clients cannot see each other");
 DNS2("10.0.2.53");strcpy(cfg[CFG_WLN_NoForwarding],"0;1");DNS_NO("ERROR: DNS2: 10.0.2.53 is in this network, whose clients cannot see each other");
 DNS2("10.0.2.53");strcpy(cfg[CFG_WLN_NoForwarding],"0;1");Q("ISOLATE2","0");DNS_OK("10.0.2.53");
 DNS2("10.8.0.1");DNS_NO("ERROR: DNS2: 10.8.0.1 is in the WireGuard network, which this network may not reach");
 DNS2("10.8.0.1");Q("REACH2","wg");DNS_OK("10.8.0.1");
 DNS2("10.0.1.53");Q("VIA2","wg");DNS_NO("ERROR: DNS2: 10.0.1.53 is outside the WireGuard tunnel, which the DNS queries of this network must take");
 DNS2("9.9.9.9,10.8.0.1");Q("VIA2","wg");DNS_OK("9.9.9.9,10.8.0.1");
 DNS2("172.20.0.53");Q("VIA2","wg");strcpy(cfg[CFG_RT_ENTRY+1],"172.20.0.0;255.255.0.0;10.0.1.2;;;1");DNS_NO("ERROR: DNS2: 172.20.0.53 is outside the WireGuard tunnel, which the DNS queries of this network must take");
 DNS2("172.20.0.53");Q("VIA2","wg");DNS_OK("172.20.0.53");
 DNS2("9.9.9.9");Q("INTERNET2","0");DNS_NO("ERROR: DNS2: 9.9.9.9 cannot be reached: this network has no Internet and may not reach it");
 DNS2("10.0.1.53");Q("INTERNET2","0");DNS_NO("ERROR: DNS2: 10.0.1.53 cannot be reached: this network has no Internet and may not reach it");
 DNS2("10.0.1.53");Q("INTERNET2","0");Q("REACH2","lan");DNS_OK("10.0.1.53");
 /* bridged: no DNS of its own, the stored one stays */
 NETSETUP();strcpy(cfg[CFG_SYS_NET2_DNS],"9.9.9.9");Q("COUNT","2");Q("SSID2","guest");Q("SECURITY2","open");Q("ADDRESS2","");Q("DNS2","junk");DNS_OK("9.9.9.9");
 DNS2(NULL);strcpy(cfg[CFG_WLN_BssidNum],"2");CGI_wifi_state(&post);assert(strstr(output,"\"dns\":\"9.9.9.9\""));
#undef DNS2
#undef DNS_OK
#undef DNS_NO
 puts("PASS: router mode, per-SSID list preservation, networks validation/overlaps/apply and state");
 /* unified setup: uplink cable|wifi, each network nat|bridge */
#define S1(up) do{NETSETUP();Q("UPLINK",up);Q("CHANNEL","6");Q("COUNT","1");Q("SSID1","home");Q("SECURITY1","wpa2");Q("PASSWORD1","12345678");}while(0)
 /* network 1 as the main LAN cannot go through WireGuard: refused, nothing changed */
#define LAN1(up,via) do{S1(up);if(!strcmp(up,"wifi")){Q("UPLINK_SSID","AP31");Q("UPLINK_SECURITY","open");Q("ETHERNET","net1");}Q("TYPE1","nat");Q("ADDRESS1","192.168.11.1/24");Q("VIA1",via);CGI_setup_apply(&post);}while(0)
 LAN1("cable","wg");assert(strstr(output,"ERROR: VIA1=wg: with every network NAT, network 1 is the LAN"));assert(sets==0&&reboots==0);
 LAN1("wifi","wg");assert(strstr(output,"ERROR: VIA1=wg"));assert(sets==0&&reboots==0);
 /* nor be cut off; its "May reach" is not kept */
 S1("cable");Q("TYPE1","nat");Q("ADDRESS1","192.168.11.1/24");Q("INTERNET1","0");CGI_setup_apply(&post);assert(strstr(output,"ERROR: INTERNET1=0: with every network NAT, network 1 is the LAN"));assert(sets==0&&reboots==0);
 S1("cable");Q("TYPE1","nat");Q("ADDRESS1","192.168.11.1/24");Q("INTERNET1","1");Q("REACH1","lan");CGI_setup_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_NET1_REACH],"device")&&!strcmp(cfg[CFG_SYS_NET1_INTERNET],"1"));
 LAN1("cable","wan");assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_NET1_VIA],"wan"));
#undef LAN1
 /* bridged: network 1 is a NAT network of its own and may */
 S1("wifi");Q("UPLINK_SSID","AP31");Q("UPLINK_SECURITY","open");Q("ETHERNET","internet");Q("TYPE1","nat");Q("ADDRESS1","10.0.5.1/24");Q("VIA1","wg");CGI_setup_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_NET1_VIA],"wg"));
 S1("wifi");Q("UPLINK_SSID","AP31");Q("UPLINK_SECURITY","open");Q("ETHERNET","internet");Q("TYPE1","nat");Q("ADDRESS1","10.0.5.1/24");Q("INTERNET1","0");Q("REACH1","lan");CGI_setup_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_NET1_INTERNET],"0")&&!strcmp(cfg[CFG_SYS_NET1_REACH],"lan"));
 /* networks_apply has no VIA1: refused where it could never work, else ignored as before */
 NETSETUP();Q("COUNT","2");Q("SSID2","guest");Q("SECURITY2","open");Q("VIA1","wg");CGI_networks_apply(&post);assert(strstr(output,"ERROR: VIA1=wg"));assert(sets==0&&reboots==0);
 NETSETUP();strcpy(cfg[CFG_SYS_OPMODE],"1");Q("COUNT","2");Q("SSID2","guest");Q("SECURITY2","open");Q("VIA1","wg");CGI_networks_apply(&post);assert(strstr(output,"ERROR: VIA1=wg"));assert(sets==0);
 NETSETUP();strcpy(cfg[CFG_SYS_OPMODE],"3");Q("COUNT","2");Q("SSID2","guest");Q("SECURITY2","open");Q("VIA1","wg");CGI_networks_apply(&post);assert(!strcmp(output,"OK"));
 NETSETUP();Q("COUNT","2");Q("SSID2","guest");Q("SECURITY2","open");Q("INTERNET1","0");CGI_networks_apply(&post);assert(strstr(output,"ERROR: INTERNET1=0"));assert(sets==0&&reboots==0);
 NETSETUP();strcpy(cfg[CFG_SYS_OPMODE],"3");Q("COUNT","2");Q("SSID2","guest");Q("SECURITY2","open");Q("INTERNET1","0");CGI_networks_apply(&post);assert(!strcmp(output,"OK"));
 /* HIDDENn: WLN_HideSSID always has seven items; absent keeps the saved one */
 S1("cable");strcpy(cfg[CFG_WLN_HideSSID],"0;1");Q("TYPE1","nat");Q("ADDRESS1","192.168.11.1/24");CGI_setup_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_WLN_HideSSID],"0;1;0;0;0;0;0"));
 S1("cable");strcpy(cfg[CFG_WLN_HideSSID],"0;1;0;0");Q("TYPE1","nat");Q("ADDRESS1","192.168.11.1/24");Q("HIDDEN1","1");CGI_setup_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_WLN_HideSSID],"1;1;0;0;0;0;0"));
 strcpy(cfg[CFG_WLN_BssidNum],"2");CGI_wifi_state(&post);assert(strstr(output,"\"isolate\":0,\"hidden\":1,"));
 S1("cable");strcpy(cfg[CFG_WLN_HideSSID],"1;1;0;0;0;0;0");Q("TYPE1","nat");Q("ADDRESS1","192.168.11.1/24");Q("HIDDEN1","0");CGI_setup_apply(&post);assert(!strcmp(cfg[CFG_WLN_HideSSID],"0;1;0;0;0;0;0"));
 S1("cable");Q("TYPE1","nat");Q("ADDRESS1","192.168.11.1/24");Q("HIDDEN1","yes");CGI_setup_apply(&post);assert(strstr(output,"HIDDEN1 must be 0 or 1"));assert(sets==0);
 /* a NAT network in the range of the main router's network: refused on its address, while the uplink stays the same */
#define UPNET(ssid,address) do{S1("wifi");strcpy(cfg[CFG_WLN_ApCliSsid],"AP31");Q("UPLINK_SSID",ssid);Q("UPLINK_SECURITY","wpa2");Q("UPLINK_PASSWORD","uplink-pass-1");Q("TYPE1","nat");Q("ADDRESS1",address);CGI_setup_apply(&post);}while(0)
 up_ip=inet_addr("192.168.11.37");up_mask=inet_addr("255.255.255.0");
 UPNET("AP31","192.168.11.1/24");assert(!strncmp(output,"ERROR: ADDRESS1 is in the range of the main router's network",60));assert(strstr(output,"10.0.1.1/24"));assert(sets==0);
 UPNET("AP31","192.168.0.1/16");assert(strstr(output,"ERROR: ADDRESS1 is"));assert(sets==0);
 UPNET("AP31","192.168.12.1/24");assert(!strcmp(output,"OK"));
 UPNET("other","192.168.11.1/24");assert(!strcmp(output,"OK"));
 S1("cable");Q("TYPE1","nat");Q("ADDRESS1","192.168.11.1/24");CGI_setup_apply(&post);assert(!strcmp(output,"OK"));
 S1("cable");strcpy(cfg[CFG_WLN_ApCliEnable],"0");Q("TYPE1","nat");Q("ADDRESS1","192.168.11.1/24");CGI_setup_apply(&post);assert(strstr(output,"ERROR: ADDRESS1 is"));assert(sets==0);
 up_ip=inet_addr("10.0.1.37");UPNET("AP31","10.0.1.1/24");assert(strstr(output,"ERROR: ADDRESS1 is")&&strstr(output,"192.168.101.1/24"));
 up_ip=0;UPNET("AP31","192.168.11.1/24");assert(!strcmp(output,"OK"));
 S1("cable");strcpy(cfg[CFG_SYS_WG_ADDR],"192.168.11.9/32");strcpy(cfg[CFG_SYS_WG_EN],"1");Q("TYPE1","nat");Q("ADDRESS1","192.168.11.1/24");CGI_setup_apply(&post);assert(strstr(output,"ADDRESS1 overlaps the WireGuard network"));assert(sets==0);
 S1("cable");strcpy(cfg[CFG_SYS_WG_ADDR],"192.168.11.9/32");strcpy(cfg[CFG_SYS_WG_EN],"0");Q("TYPE1","nat");Q("ADDRESS1","192.168.11.1/24");CGI_setup_apply(&post);assert(!strcmp(output,"OK"));
 cable_loop=1;up_overlap=6;CGI_wifi_state(&post);assert(strstr(output,"\"cable_loop\":1,\"net_overlap\":6"));cable_loop=0;up_overlap=0;
 puts("PASS: NAT network in the main router's range refused at save, network conflicts in the state");
 /* the rescue address and a NAT network, every mode: refused in all the saves, whichever comes second */
#define RESNET(rescue,type,address) do{S1("cable");strcpy(cfg[CFG_SYS_RESCUE_IP],rescue);Q("TYPE1",type);if(!strcmp(type,"nat"))Q("ADDRESS1","10.0.1.1/24");values[2]="2";Q("SSID2","iot");Q("SECURITY2","open");Q("TYPE2","nat");Q("ADDRESS2",address);CGI_setup_apply(&post);}while(0)
 RESNET("","bridge","192.168.11.1/24");assert(!strcmp(output,"ERROR: ADDRESS2 is in the range of the rescue address 192.168.11.1/24: choose another range for network 2, or change the rescue address first"));assert(sets==0);
 RESNET("","bridge","192.168.0.1/16");assert(strstr(output,"ERROR: ADDRESS2 is in the range of the rescue"));assert(sets==0);
 RESNET("10.9.0.1/16","bridge","10.9.8.1/24");assert(strstr(output,"rescue address 10.9.0.1/16:"));assert(sets==0);
 RESNET("10.9.0.1/16","bridge","192.168.11.1/24");assert(!strcmp(output,"OK"));
 RESNET("","bridge","192.168.12.1/24");assert(!strcmp(output,"OK"));
 /* no bridged network: gateway mode (cable), then router mode (Wi-Fi uplink); the LAN may have that range */
#define ROUTED(up,rescue,lan,address) do{S1(up);if(!strcmp(up,"wifi")){Q("UPLINK_SSID","AP31");Q("UPLINK_SECURITY","open");Q("ETHERNET","net1");}strcpy(cfg[CFG_SYS_RESCUE_IP],rescue);Q("TYPE1","nat");Q("ADDRESS1",lan);values[2]="2";Q("SSID2","iot");Q("SECURITY2","open");Q("TYPE2","nat");Q("ADDRESS2",address);CGI_setup_apply(&post);}while(0)
 for(int w=0;w<2;w++){const char *up=w?"wifi":"cable";
  ROUTED(up,"","10.0.1.1/24","192.168.11.1/24");assert(!strcmp(output,"ERROR: ADDRESS2 is in the range of the rescue address 192.168.11.1/24: choose another range for network 2, or change the rescue address first"));assert(sets==0);
  ROUTED(up,"10.9.0.1/16","10.0.1.1/24","10.9.8.1/24");assert(strstr(output,"rescue address 10.9.0.1/16:"));assert(sets==0);
  ROUTED(up,"","10.0.1.1/24","10.0.2.1/24");assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_OPMODE],w?"2":"1"));
  ROUTED(up,"","192.168.11.1/24","10.0.2.1/24");assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_LAN_IP],"192.168.11.1"));
  ROUTED(up,"","192.168.0.1/16","10.0.2.1/24");assert(!strcmp(output,"OK"));	/* wider than the rescue range */
  ROUTED(up,"192.168.11.1/16","192.168.11.5/24","192.168.12.1/24");assert(!strcmp(output,"OK"));	/* the LAN has its range: never added */
 }
 /* bridged: network 1 as NAT counts too */
 S1("wifi");Q("UPLINK_SSID","AP31");Q("UPLINK_SECURITY","open");Q("ETHERNET","internet");strcpy(cfg[CFG_SYS_RESCUE_IP],"");Q("TYPE1","nat");Q("ADDRESS1","192.168.11.1/24");CGI_setup_apply(&post);assert(strstr(output,"ERROR: ADDRESS1 is in the range of the rescue"));assert(sets==0);
 /* networks_apply: router mode only */
#define NETRES(rescue,lan,address) do{NETSETUP();strcpy(cfg[CFG_SYS_RESCUE_IP],rescue);strcpy(cfg[CFG_LAN_IP],lan);Q("COUNT","2");Q("SSID2","iot");Q("SECURITY2","open");Q("ADDRESS2",address);CGI_networks_apply(&post);}while(0)
 NETRES("","10.0.1.1","192.168.11.1/24");assert(!strcmp(output,"ERROR: ADDRESS2 is in the range of the rescue address 192.168.11.1/24: choose another range for network 2, or change the rescue address first"));assert(sets==0);
 NETRES("10.9.0.1/16","10.0.1.1","192.168.11.1/24");assert(!strcmp(output,"OK"));
 NETRES("","192.168.11.1","10.0.2.1/24");assert(!strcmp(output,"OK"));
 NETRES("192.168.11.1/16","192.168.11.5","192.168.12.1/24");assert(!strcmp(output,"OK"));
 /* wifi_apply: a change of mode keeps the NAT networks saved */
#define MODERES(mode,from,net1,net2,lan) do{setup(mode);strcpy(cfg[CFG_SYS_OPMODE],from);strcpy(cfg[CFG_SYS_RESCUE_IP],"");strcpy(cfg[CFG_WLN_BssidNum],"2");strcpy(cfg[CFG_SYS_NET1_IP],net1);strcpy(cfg[CFG_SYS_NET2_IP],net2);if(lan){names[8]="LAN_ADDRESS";values[8]=lan;}CGI_wifi_apply(&post);}while(0)
 {static const char *const modes[][3]={{"ap","1","2"},{"repeater","1","2"},{"router","1","3"},{"gateway","2","3"}};
 for(int k=0;k<4;k++)for(int w=1;w<3;w++){
  MODERES(modes[k][0],modes[k][w],"","192.168.11.1/24",k==3?"10.0.1.1/24":(char *)0);
  assert(!strcmp(output,"ERROR: network 2 is in the range of the rescue address 192.168.11.1/24: change the range of network 2, or the rescue address, before the mode"));assert(sets==0&&!saves&&!reboots);
  MODERES(modes[k][0],modes[k][w],"","10.0.2.1/24",(char *)0);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_NET2_IP],"10.0.2.1/24"));
 }}
 MODERES("gateway","3","192.168.11.1/24","10.0.2.1/24","192.168.11.1/24");assert(!strcmp(output,"OK"));	/* network 1 becomes the LAN */
 MODERES("router","3","192.168.11.1/24","10.0.2.1/24",(char *)0);assert(!strcmp(output,"OK"));	/* the LAN is 10.0.1.1/24: its old range as a NAT network does not count */
 MODERES("router","3","","10.0.2.1/24","192.168.11.1/24");assert(!strcmp(output,"OK"));
 MODERES("repeater","2","192.168.11.1/24","",(char *)0);assert(starts("ERROR: network 1 is in the range of the rescue"));assert(sets==0);	/* NAT again */
 MODERES("ap","3","","192.168.11.1/24",(char *)0);assert(!strcmp(output,"OK"));	/* same mode: an old conflict does not stop this form */
 /* BU139: a page that shows older settings writes nothing; the current revision and no header pass */
 {void (*const applies_[])(http_req *)={CGI_wifi_apply,CGI_setup_apply,CGI_networks_apply,CGI_admin_apply,CGI_wg_apply,CGI_startup_apply,CGI_fw_apply,CGI_port_fwd_apply,CGI_routes_apply};
  for(unsigned k=0;k<sizeof applies_/sizeof *applies_;k++){setup("ap");post.settings_rev="00000001";applies_[k](&post);assert(!strcmp(output,"ERROR: the settings changed since this page was loaded: reload the page, then make the change again"));assert(sets==0&&!saves&&!reboots);}
  setup("ap");post.settings_rev="000012ab";CGI_wifi_apply(&post);assert(!strcmp(output,"OK"));
  setup("ap");post.settings_rev="";CGI_wifi_apply(&post);assert(!strcmp(output,"OK"));
  post.settings_rev=NULL;setup("ap");CGI_wifi_state(&post);assert(strstr(output,"\"settings_rev\":\"000012ab\""));}
 /* BS140 c: the LAN of the router modes must not take the range of a saved NAT network 2-7 */
 MODERES("router","3","","10.0.1.9/24",(char *)0);assert(!strcmp(output,"ERROR: LAN_ADDRESS overlaps network 2: choose another, or change the range of network 2 first"));assert(sets==0&&!saves&&!reboots);	/* default LAN */
 MODERES("router","2","","10.0.9.1/24","10.0.1.1/16");assert(starts("ERROR: LAN_ADDRESS overlaps network 2"));assert(sets==0);	/* same mode too */
 MODERES("gateway","3","","10.0.9.1/24","10.0.8.200/28");assert(!strcmp(output,"OK"));	/* ranges apart */
 MODERES("gateway","3","","10.0.9.1/24","10.0.9.2/24");assert(starts("ERROR: LAN_ADDRESS overlaps network 2"));assert(sets==0);
#define RESCUEM(mode,lan,address) do{setup("ap");strcpy(cfg[CFG_SYS_OPMODE],mode);strcpy(cfg[CFG_WLN_ApCliEnable],"1");strcpy(cfg[CFG_LAN_IP],lan);strcpy(cfg[CFG_WLN_BssidNum],"2");strcpy(cfg[CFG_SYS_NET1_IP],"");strcpy(cfg[CFG_SYS_NET2_IP],"192.168.11.9/24");query("ACTION","rescue","ADDRESS",address);sys_actions(&post);}while(0)
 for(int k=1;k<=3;k++){const char *mode=k==1?"1":k==2?"2":"3";
#define RESCUE(address) RESCUEM(mode,"10.0.1.1",address)
 RESCUE("192.168.11.7/24");assert(!strcmp(output,"ERROR: ADDRESS: the rescue address 192.168.11.7/24 is in the range of network 2: choose another rescue address, or change the range of network 2 first"));assert(sets==0);
 RESCUE("");assert(strstr(output,"rescue address 192.168.11.1/24 is in the range of network 2"));assert(sets==0);
 RESCUE("192.168.12.1/24");assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_RESCUE_IP],"192.168.12.1/24"));
 /* the range of the LAN, router modes: accepted */
 RESCUEM(mode,"10.9.0.1","10.9.0.1/24");assert(!strcmp(output,"OK"));
 RESCUEM(mode,"192.168.5.1","192.168.0.1/16");assert(k==3?starts("ERROR: ADDRESS: the rescue"):!strcmp(output,"OK"));
 }
 puts("PASS: rescue address and NAT network in the same range refused at every save and change of mode, the LAN may have it");
 reboots=0;
 S1("cable");Q("TYPE1","nat");Q("ADDRESS1","192.168.11.1/24");CGI_setup_apply(&post);assert(!strcmp(output,"OK"));assert(reboots==1);
 assert(!strcmp(cfg[CFG_SYS_OPMODE],"1"));assert(!strcmp(cfg[CFG_LAN_IP],"192.168.11.1"));assert(!strcmp(cfg[CFG_LAN_DHCPD_EN],"1"));assert(!strcmp(cfg[CFG_WLN_ApCliEnable],"0"));assert(!strcmp(cfg[CFG_SYS_NET1_IP],""));
 assert(!strcmp(cfg[CFG_WLN_WPAPSK1],"12345678"));assert(!strncmp(cfg[CFG_WLN_AuthMode],"WPA2PSK;",8));
 S1("wifi");Q("UPLINK_SSID","AP31");Q("UPLINK_SECURITY","wpa2");Q("UPLINK_PASSWORD","uplink-pass-1");Q("TYPE1","nat");Q("ADDRESS1","10.0.1.1/24");Q("DHCP1","1");
 values[2]="2";Q("SSID2","guest");Q("SECURITY2","open");Q("TYPE2","nat");Q("ADDRESS2","10.0.2.1/24");CGI_setup_apply(&post);assert(!strcmp(output,"OK"));
 assert(!strcmp(cfg[CFG_SYS_OPMODE],"2"));assert(!strcmp(cfg[CFG_WLN_ApCliEnable],"1"));assert(!strcmp(cfg[CFG_WLN_MACRepeaterEn],"0"));assert(!strcmp(cfg[CFG_SYS_NET2_IP],"10.0.2.1/24"));assert(!strcmp(cfg[CFG_WLN_BssidNum],"2"));
 S1("wifi");Q("UPLINK_SSID","AP31");Q("UPLINK_SECURITY","wpa2");Q("UPLINK_PASSWORD","uplink-pass-1");Q("TYPE1","bridge");CGI_setup_apply(&post);assert(!strcmp(output,"OK"));
 /* UPLINK_BSSID: absent keeps the pin of the same uplink SSID only, empty clears it */
#define PIN(saved) do{S1("wifi");Q("UPLINK_SSID","AP31");Q("UPLINK_SECURITY","wpa2");Q("UPLINK_PASSWORD","uplink-pass-1");Q("TYPE1","bridge");strcpy(cfg[CFG_WLN_ApCliSsid],saved);strcpy(cfg[CFG_WLN_ApCliBssid],"28:ee:52:37:d2:71");}while(0)
 PIN("AP31");CGI_setup_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_WLN_ApCliBssid],"28:ee:52:37:d2:71"));
 PIN("Other");CGI_setup_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_WLN_ApCliBssid],""));
 PIN("AP31");Q("UPLINK_BSSID","");CGI_setup_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_WLN_ApCliBssid],""));
 assert(!strcmp(cfg[CFG_SYS_OPMODE],"3"));assert(!strcmp(cfg[CFG_WLN_MACRepeaterEn],"1"));assert(!strcmp(cfg[CFG_LAN_IP_MODE],"0"));assert(!strcmp(cfg[CFG_LAN_DHCPD_EN],"0"));
 S1("cable");Q("TYPE1","nat");Q("ADDRESS1","10.0.9.1/24");values[2]="2";Q("SSID2","house");Q("SECURITY2","open");Q("TYPE2","bridge");CGI_setup_apply(&post);assert(!strcmp(output,"OK"));
 assert(!strcmp(cfg[CFG_SYS_OPMODE],"3"));assert(!strcmp(cfg[CFG_SYS_NET1_IP],"10.0.9.1/24"));assert(!strcmp(cfg[CFG_SYS_NET2_IP],""));
 S1("wifi");Q("UPLINK_SSID","AP31");Q("UPLINK_SECURITY","wpa2");Q("UPLINK_PASSWORD","uplink-pass-1");Q("TYPE1","bridge");Q("ETHERNET","net1");CGI_setup_apply(&post);assert(strstr(output,"ETHERNET"));assert(sets==0);
 S1("cable");Q("TYPE1","nat");CGI_setup_apply(&post);assert(strstr(output,"ADDRESS1"));assert(sets==0);
 S1("cable");CGI_setup_apply(&post);assert(strstr(output,"TYPE1"));assert(sets==0);
 S1("satellite");CGI_setup_apply(&post);assert(strstr(output,"UPLINK"));assert(sets==0);
 S1("wifi");Q("UPLINK_SSID","AP31");Q("UPLINK_SECURITY","wpa2");Q("UPLINK_PASSWORD","uplink-pass-1");Q("TYPE1","nat");Q("ADDRESS1","10.0.1.1/24");values[2]="2";Q("SSID2","cable");Q("SECURITY2","open");Q("TYPE2","nat");Q("ADDRESS2","10.0.2.1/24");Q("ETHERNET","net2");CGI_setup_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_ETH_NET],"2"));
 S1("wifi");Q("UPLINK_SSID","AP31");Q("UPLINK_SECURITY","wpa2");Q("UPLINK_PASSWORD","uplink-pass-1");Q("TYPE1","nat");Q("ADDRESS1","10.0.1.1/24");values[2]="2";Q("SSID2","cable");Q("SECURITY2","open");Q("TYPE2","bridge");Q("ETHERNET","net2");CGI_setup_apply(&post);assert(strstr(output,"ETHERNET=net2"));assert(sets==0);
 S1("cable");Q("TYPE1","nat");Q("ADDRESS1","192.168.11.1/24");strcpy(cfg[CFG_SYS_ETH_NET],"2");CGI_setup_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_ETH_NET],""));
 S1("cable");Q("TYPE1","nat");Q("ADDRESS1","192.168.11.1/24");values[2]="2";Q("SSID2","guest");Q("SECURITY2","open");Q("TYPE2","nat");Q("ADDRESS2","10.0.2.1/24");Q("SCHED2","08:00-22:30");CGI_setup_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_NET2_SCHED],"08:00-22:30"));
 S1("cable");Q("TYPE1","nat");Q("ADDRESS1","192.168.11.1/24");values[2]="2";Q("SSID2","guest");Q("SECURITY2","open");Q("TYPE2","nat");Q("ADDRESS2","10.0.2.1/24");Q("SCHED2","8-22");CGI_setup_apply(&post);assert(strstr(output,"SCHED2"));assert(sets==0);
 S1("cable");Q("TYPE1","nat");Q("ADDRESS1","192.168.11.1/24");Q("SCHED1","08:00-22:00");CGI_setup_apply(&post);assert(strstr(output,"network 1"));assert(sets==0);
 S1("cable");Q("TYPE1","nat");Q("ADDRESS1","10.8.0.1/24");strcpy(cfg[CFG_SYS_WG_ADDR],"10.8.0.30/24");CGI_setup_apply(&post);assert(strstr(output,"WireGuard"));assert(sets==0);
 /* VLAN per bridged network (cable uplink only) */
#define V3(t2,t3) do{S1("cable");Q("TYPE1","nat");Q("ADDRESS1","10.0.1.1/24");values[2]="3";Q("SSID2","house");Q("SECURITY2","open");Q("TYPE2",t2);if(!strcmp(t2,"nat"))Q("ADDRESS2","10.0.2.1/24");Q("SSID3","iot");Q("SECURITY3","open");Q("TYPE3",t3);if(!strcmp(t3,"nat"))Q("ADDRESS3","10.0.3.1/24");}while(0)
 V3("bridge","bridge");Q("VLAN2","10");Q("VLAN3","4094");CGI_setup_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_OPMODE],"3"));
 assert(!strcmp(cfg[CFG_SYS_NET2_VLAN],"10"));assert(!strcmp(cfg[CFG_SYS_NET3_VLAN],"4094"));
 assert(!strcmp(cfg[CFG_SYS_NET4_VLAN],""));assert(!strcmp(cfg[CFG_SYS_NET5_VLAN],""));assert(!strcmp(cfg[CFG_SYS_NET6_VLAN],""));assert(!strcmp(cfg[CFG_SYS_NET7_VLAN],""));
 V3("bridge","bridge");Q("VLAN3","3");CGI_setup_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_NET2_VLAN],""));assert(!strcmp(cfg[CFG_SYS_NET3_VLAN],"3"));
 V3("bridge","nat");Q("VLAN2","100");Q("VLAN3","");CGI_setup_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_NET2_VLAN],"100"));assert(!strcmp(cfg[CFG_SYS_NET3_VLAN],""));
 {static const char *bad[]={"1","2","0","4095","99999","abc","010","12a","-5"," 10",NULL};int k;
  for(k=0;bad[k];k++){V3("bridge","bridge");Q("VLAN2",bad[k]);CGI_setup_apply(&post);assert(strstr(output,"ERROR: VLAN2 must be 3-4094"));assert(sets==0);}}
 V3("bridge","bridge");Q("VLAN2","10");Q("VLAN3","10");CGI_setup_apply(&post);assert(strstr(output,"VLAN3 repeats VLAN2"));assert(sets==0);
 V3("bridge","nat");Q("VLAN3","30");CGI_setup_apply(&post);assert(strstr(output,"VLAN3 needs TYPE3=bridge"));assert(sets==0);
 V3("bridge","bridge");Q("VLAN1","10");CGI_setup_apply(&post);assert(strstr(output,"network 1 has no VLAN"));assert(sets==0);
 S1("wifi");Q("UPLINK_SSID","AP31");Q("UPLINK_SECURITY","wpa2");Q("UPLINK_PASSWORD","uplink-pass-1");Q("TYPE1","nat");Q("ADDRESS1","10.0.1.1/24");Q("ETHERNET","internet");
 values[2]="2";Q("SSID2","house");Q("SECURITY2","open");Q("TYPE2","bridge");Q("VLAN2","10");CGI_setup_apply(&post);assert(strstr(output,"VLAN2 needs UPLINK=cable"));assert(sets==0);
 /* past COUNT: ignored and cleared */
 V3("bridge","bridge");values[2]="2";Q("VLAN2","10");Q("VLAN3","1");strcpy(cfg[CFG_SYS_NET3_VLAN],"30");CGI_setup_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_NET2_VLAN],"10"));assert(!strcmp(cfg[CFG_SYS_NET3_VLAN],""));
 /* address range in the unified setup; a group member saves it and nothing of the group changes */
#define SNET2() do{S1("cable");strcpy(cfg[CFG_SYS_NET2_POOL],"10.0.2.20-10.0.2.60");Q("TYPE1","nat");Q("ADDRESS1","192.168.11.1/24");values[2]="2";Q("SSID2","guest");Q("SECURITY2","open");Q("TYPE2","nat");Q("ADDRESS2","10.0.2.1/24");}while(0)
 SNET2();CGI_setup_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_NET2_POOL],"10.0.2.20-10.0.2.60"));
 SNET2();Q("POOL2","");CGI_setup_apply(&post);assert(!strcmp(output,"OK"));assert(!cfg[CFG_SYS_NET2_POOL][0]);
 SNET2();Q("POOL2","10.0.2.0-10.0.2.9");CGI_setup_apply(&post);assert(!strcmp(output,POOL_ERR));assert(sets==0);
 SNET2();Q("POOL1","192.168.11.50-192.168.11.40");CGI_setup_apply(&post);assert(!strcmp(output,"ERROR: POOL1 must be first-last inside the network"));assert(sets==0);
 SNET2();strcpy(cfg[CFG_SYS_GROUP_ROLE],"member");strcpy(cfg[CFG_SYS_GROUP_MANAGED],"wifi:2");
 Q("POOL2","10.0.2.90-10.0.2.99");CGI_setup_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_NET2_POOL],"10.0.2.90-10.0.2.99"));
 assert(!strcmp(cfg[CFG_SYS_GROUP_ROLE],"member")&&!strcmp(cfg[CFG_SYS_GROUP_MANAGED],"wifi:2"));
 assert(!strcmp(cfg[CFG_SYS_NET2_IP],"10.0.2.1/24")&&!strcmp(cfg[CFG_WLN_SSID2],"guest"));
 /* DNS servers in the unified setup */
 SNET2();Q("DNS2","9.9.9.9,1.1.1.1");CGI_setup_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_NET2_DNS],"9.9.9.9,1.1.1.1"));
 SNET2();strcpy(cfg[CFG_SYS_NET2_DNS],"9.9.9.9");CGI_setup_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_NET2_DNS],"9.9.9.9"));
 SNET2();strcpy(cfg[CFG_SYS_NET2_DNS],"9.9.9.9");Q("DNS2","");CGI_setup_apply(&post);assert(!strcmp(output,"OK"));assert(!cfg[CFG_SYS_NET2_DNS][0]);
 SNET2();Q("DNS2","10.0.2.1");CGI_setup_apply(&post);assert(!strcmp(output,"ERROR: DNS2: 10.0.2.1 is an address of this device, which is not a DNS server"));assert(sets==0);
 SNET2();Q("DNS2","192.168.11.53");Q("VIA2","wg");CGI_setup_apply(&post);assert(strstr(output,"ERROR: DNS2: 192.168.11.53 is outside the WireGuard tunnel"));assert(sets==0);
 SNET2();Q("DNS1","9.9.9.9");CGI_setup_apply(&post);assert(!strcmp(output,"ERROR: DNS1: with every network NAT, network 1 is the LAN: it has no DNS setting"));assert(sets==0);
 /* with a bridged network, network 1 is a NAT network like the others */
#define BR2() do{S1("cable");Q("TYPE1","nat");Q("ADDRESS1","10.0.1.1/24");values[2]="2";Q("SSID2","house");Q("SECURITY2","open");Q("TYPE2","bridge");}while(0)
 BR2();Q("DNS1","9.9.9.9");CGI_setup_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_NET1_DNS],"9.9.9.9"));
 BR2();Q("DNS1","10.0.1.1");CGI_setup_apply(&post);assert(!strcmp(output,"ERROR: DNS1: 10.0.1.1 is an address of this device, which is not a DNS server"));assert(sets==0);
#undef BR2
#undef SNET2
 /* seven networks with passwords and a VLAN: about 70 changed items, all in the rollback list
  * (32 query fields at most here: one VLAN) */
 {static char kv[8][4][12];int k;S1("cable");values[2]="7";Q("TYPE1","bridge");
  for(k=2;k<=7;k++){sprintf(kv[k][0],"SSID%d",k);sprintf(kv[k][1],"SECURITY%d",k);sprintf(kv[k][2],"PASSWORD%d",k);sprintf(kv[k][3],"TYPE%d",k);
   Q(kv[k][0],"n");Q(kv[k][1],"wpa2");Q(kv[k][2],"pass-word-1");Q(kv[k][3],"bridge");}
  Q("VLAN7","70");assert(i==31);
  CGI_setup_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_NET7_VLAN],"70"));assert(!strcmp(cfg[CFG_WLN_WPAPSK7],"pass-word-1"));}
 /* the channel must be among those of the saved Wi-Fi region (as the radio save checks it) */
#define CH(v) do{int k;for(k=0;k<32;k++)if(names[k]&&!strcmp(names[k],"CHANNEL"))values[k]=(v);}while(0)
 S1("cable");Q("TYPE1","nat");Q("ADDRESS1","192.168.11.1/24");strcpy(cfg[CFG_WLN_CountryRegion],"0");CH("12");CGI_setup_apply(&post);assert(strstr(output,"ERROR: CHANNEL must be 1-11 (Wi-Fi region)"));assert(sets==0);assert(reboots==0);
 S1("cable");Q("TYPE1","nat");Q("ADDRESS1","192.168.11.1/24");strcpy(cfg[CFG_WLN_CountryRegion],"0");CH("11");CGI_setup_apply(&post);assert(!strcmp(output,"OK"));
 S1("cable");Q("TYPE1","nat");Q("ADDRESS1","192.168.11.1/24");strcpy(cfg[CFG_WLN_CountryRegion],"1");CH("13");CGI_setup_apply(&post);assert(!strcmp(output,"OK"));
 S1("cable");Q("TYPE1","nat");Q("ADDRESS1","192.168.11.1/24");cfg[CFG_WLN_CountryRegion][0]=0;CH("13");CGI_setup_apply(&post);assert(!strcmp(output,"OK"));	/* no region saved: 1-13 */
 S1("wifi");Q("UPLINK_SSID","AP31");Q("UPLINK_SECURITY","wpa2");Q("UPLINK_PASSWORD","uplink-pass-1");Q("TYPE1","bridge");strcpy(cfg[CFG_WLN_CountryRegion],"0");CH("12");CGI_setup_apply(&post);assert(!strcmp(output,"OK"));	/* Wi-Fi uplink: the channel is the uplink's, outside the region is accepted */
 /* state and the older networks_apply (keeps the VLAN IDs) */
 NETSETUP();strcpy(cfg[CFG_SYS_OPMODE],"3");strcpy(cfg[CFG_WLN_ApCliEnable],"0");strcpy(cfg[CFG_WLN_BssidNum],"2");strcpy(cfg[CFG_SYS_NET2_IP],"");strcpy(cfg[CFG_SYS_NET2_VLAN],"10");strcpy(cfg[CFG_SYS_NET3_VLAN],"");
 CGI_wifi_state(&post);assert(strstr(output,"\"via\":\"wan\",\"schedule\":\"original\",\"off_by_schedule\":0,\"vlan\":\"10\""));assert(strstr(output,"{\"id\":1,"));assert(strstr(output,"\"vlan\":\"\""));
 NETSETUP();strcpy(cfg[CFG_SYS_OPMODE],"3");strcpy(cfg[CFG_SYS_NET2_VLAN],"10");Q("COUNT","2");Q("SSID2","guest");Q("SECURITY2","open");Q("VLAN2","20");CGI_networks_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_SYS_NET2_VLAN],"10"));assert(!strcmp(cfg[CFG_SYS_NET3_VLAN],"original"));
 puts("PASS: VLAN per bridged network (cable uplink, reserved 1/2, range, duplicates, NAT/Wi-Fi refused, past COUNT cleared, state, networks_apply keeps it)");
 fail_at=5;S1("cable");fail_at=5;Q("TYPE1","nat");Q("ADDRESS1","192.168.11.1/24");strcpy(cfg[CFG_SYS_OPMODE],"2");CGI_setup_apply(&post);assert(strstr(output,"could not"));assert(!strcmp(cfg[CFG_SYS_OPMODE],"2"));assert(reboots==0);
 /* a write that fails halfway: every value goes back */
 UNDONE(WG("1","10.8.0.30/24",WGK,"br.example","51820","25",WGK);Q("DNS","9.9.9.9");Q("WATCHDOG","30");Q("TRANSPORT","wss");Q("WSS_PATH","/x");Q("WSS_NAME","a.example");Q("WSS_KEY","00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff"),CGI_wg_apply(&post));
 UNDONE(SU("uname","version"),CGI_startup_apply(&post));
 UNDONE(NETSETUP();Q("COUNT","3");Q("SSID2","guest");Q("SECURITY2","wpa2");Q("PASSWORD2","guest-pass-1");Q("ADDRESS2","10.0.2.1/24");Q("POOL2","10.0.2.20-10.0.2.60");Q("DNS2","9.9.9.9");Q("SSID3","iot");Q("SECURITY3","open"),CGI_networks_apply(&post));
 UNDONE(setup("ap");query("ACTION","time","TZ","60","NTP","time.example"),sys_actions(&post));
 UNDONE(setup("ap");query("ACTION","logging","SERIAL","10","DRIVER","1"),sys_actions(&post));
 UNDONE(setup("ap");strcpy(cfg[CFG_WLN_Channel],"13");query("ACTION","region","COUNTRY","US"),sys_actions(&post));
 UNDONE(setup("ap");query("ACTION","address","MODE","auto"),sys_actions(&post));
 UNDONE(setup("ap");query("ACTION","address","MODE","static","IP","10.1.1.5","MASK","255.255.255.0","GW","10.1.1.1","DNS",""),sys_actions(&post));
 UNDONE(setup("ap");query("ACTION","name","NAME","extender"),sys_actions(&post));
 UNDONE(setup("ap");query("ACTION","rescue","ADDRESS","192.168.30.1/24","WAIT","30"),sys_actions(&post));
#define RADIO(MODE_) query("ACTION","radio","TXPOWER","50","BW","0","CHANNEL","6","MODE",MODE_,"PROT","2","GI","0")
 UNDONE(setup("ap");strcpy(cfg[CFG_WLN_CountryRegion],"1");RADIO("7"),sys_actions(&post));
 assert(sets==7&&saves==1&&reboots==1&&!strcmp(cfg[CFG_WLN_Channel],"6")&&!strcmp(cfg[CFG_WLN_BasicRate],"336")&&!strcmp(cfg[CFG_WLN_HT_BW],"0"));
 /* a field refused after a good channel: nothing written */
 setup("ap");strcpy(cfg[CFG_WLN_CountryRegion],"1");RADIO("5");sys_actions(&post);assert(starts("ERROR: MODE must be")&&!sets&&!reboots);
 UNDONE(setup("ap");query("ACTION","clientlimits","RSSI","-80;0;0;0;0;0;0","DOWN","10","UP","5"),sys_actions(&post));
 assert(applies==1&&!strcmp(cfg[CFG_SYS_RATE_DOWN],"10")&&!strcmp(cfg[CFG_SYS_RATE_UP],"5"));
 UNDONE(setup("ap");query("ACTION","led","LED","off"),sys_actions(&post));
 assert(applies==1&&sets==6&&!strcmp(cfg[CFG_SYS_LED],"off"));
 UNDONE(setup("ap");query("ACTION","button","BTN_RST","leds"),sys_actions(&post));
 assert(applies==1&&sets==3&&!strcmp(cfg[CFG_SYS_BTN_RST],"leds"));
 UNDONE(setup("ap");query("RULES","1;a;tcp;net2;;;any;;;reject;;\n1;b;udp;net2;;;any;;;drop;;"),CGI_fw_apply(&post));
 assert(applies==1&&saves==1&&starts("OK")&&!strncmp(cfg[FW_RULE_CFG(1)],"1;b;udp;",8)&&!cfg[FW_RULE_CFG(2)][0]);
 UNDONE(setup("ap");query("RULES","1;NAS;tcp;8080;10.0.2.50;80"),CGI_port_fwd_apply(&post));
 assert(applies==1&&saves==1&&!strncmp(cfg[PF_CFG(0)],"1;",2)&&!cfg[PF_CFG(1)][0]);
 puts("PASS: a refused save puts back what it had already changed (WireGuard, startup script, networks, time, logging, region, address)");
 /* a group controller waiting for its members refuses a second change of the shared networks or
  * of the uplink before writing; the same values and the other networks still save */
#define BUSY "ERROR: the group members are still receiving the previous Wi-Fi change; wait a few seconds and save again"
#define WAIT(mask) do{test_group_wait=20;test_shared_nets=(mask);}while(0)
#define SAVED() do{strcpy(cfg[CFG_WLN_SSID1],"home");strcpy(cfg[CFG_WLN_WPAPSK1],"12345678");strcpy(cfg[CFG_WLN_AuthMode],"WPA2PSK;OPEN");strcpy(cfg[CFG_WLN_EncrypType],"AES;NONE");strcpy(cfg[CFG_WLN_SSID2],"guest");}while(0)
#define CABLE() do{S1("cable");SAVED();strcpy(cfg[CFG_WLN_ApCliEnable],"0");Q("TYPE1","nat");Q("ADDRESS1","192.168.11.1/24");WAIT(1);}while(0)
#define WIFI() do{S1("wifi");SAVED();strcpy(cfg[CFG_WLN_ApCliSsid],"AP31");strcpy(cfg[CFG_WLN_ApCliBssid],"");strcpy(cfg[CFG_WLN_ApCliAuthMode],"WPA2PSK");strcpy(cfg[CFG_WLN_ApCliEncrypType],"AES");strcpy(cfg[CFG_WLN_ApCliWPAPSK],"uplink-pass-1");Q("UPLINK_SSID","AP31");Q("UPLINK_SECURITY","wpa2");Q("TYPE1","bridge");WAIT(1);}while(0)
#define REFUSED(f) do{f(&post);assert(!strcmp(output,BUSY));assert(sets==0&&saves==0&&reboots==0);}while(0)
#define SAVES(f) do{f(&post);assert(!strcmp(output,"OK"));}while(0)
 CABLE();SAVES(CGI_setup_apply);
 CABLE();strcpy(cfg[CFG_WLN_SSID1],"old");REFUSED(CGI_setup_apply);
 CABLE();strcpy(cfg[CFG_WLN_WPAPSK1],"previous-key");REFUSED(CGI_setup_apply);
 CABLE();strcpy(cfg[CFG_WLN_AuthMode],"OPEN;OPEN");REFUSED(CGI_setup_apply);
 CABLE();strcpy(cfg[CFG_WLN_ApCliEnable],"1");REFUSED(CGI_setup_apply);
 CABLE();strcpy(cfg[CFG_WLN_SSID1],"old");test_shared_nets=2;SAVES(CGI_setup_apply);
 CABLE();strcpy(cfg[CFG_WLN_SSID1],"old");test_group_wait=0;SAVES(CGI_setup_apply);
 WIFI();SAVES(CGI_setup_apply);
 WIFI();Q("UPLINK_PASSWORD","uplink-pass-2");REFUSED(CGI_setup_apply);
 WIFI();strcpy(cfg[CFG_WLN_ApCliSsid],"other");Q("UPLINK_PASSWORD","uplink-pass-1");REFUSED(CGI_setup_apply);
#define NETS() do{NETSETUP();SAVED();strcpy(cfg[CFG_WLN_AuthMode],"WPA2PSK;OPEN");Q("COUNT","2");Q("SSID2","guest");Q("SECURITY2","open");WAIT(2);}while(0)
 NETS();SAVES(CGI_networks_apply);
 NETS();strcpy(cfg[CFG_WLN_SSID2],"old");REFUSED(CGI_networks_apply);
 NETS();strcpy(cfg[CFG_WLN_SSID2],"old");test_shared_nets=1;SAVES(CGI_networks_apply);
 /* wifi_apply, also while its worker waits for the members */
#define SAME() do{setup("ap");strcpy(cfg[CFG_WLN_ApCliEnable],"0");strcpy(cfg[CFG_WLN_SSID1],"Test AP");strcpy(cfg[CFG_WLN_WPAPSK1],"test-pass-123");strcpy(cfg[CFG_WLN_AuthMode],"WPA2PSK");strcpy(cfg[CFG_WLN_EncrypType],"AES");WAIT(1);}while(0)
 SAME();SAVES(CGI_wifi_apply);
 SAME();strcpy(cfg[CFG_WLN_WPAPSK1],"previous-key");REFUSED(CGI_wifi_apply);
 SAME();wifi_ui_busy=1;REFUSED(CGI_wifi_apply);
#undef NETS
#undef SAME
#undef CABLE
#undef WIFI
#undef SAVED
#undef SAVES
#undef REFUSED
#undef WAIT
#undef BUSY
 puts("PASS: a waiting group controller refuses a second change of the shared networks or uplink");
 puts("PASS: unified setup (cable/Wi-Fi uplink, NAT/bridge per network, Ethernet, validation, rollback)");
 puts("PASS: WireGuard validation, preshared key handling, admin requirement, save+restart and state");
 puts("PASS: admin credentials validation, current-password check and save");
 puts("PASS: server validation, AP/repeater mapping, open/mixed security, rollback and JSON escaping");
 /* LED functions in the state: entries (invalid = unused) and the pins usable now */
 setup("ap");strcpy(cfg[CFG_SYS_LED1],"44;low;activity");strcpy(cfg[CFG_SYS_LED2],"");strcpy(cfg[CFG_SYS_LED3],"37;high;uplink");strcpy(cfg[CFG_SYS_LED4],"bad");strcpy(cfg[CFG_SYS_LED5],"39;high;on");CGI_wifi_state(&post);
 assert(strstr(output,"\"leds\":[{\"pin\":44,\"level\":\"low\",\"function\":\"activity\"},{\"pin\":null,\"level\":\"high\",\"function\":\"hardware\"},{\"pin\":37,\"level\":\"high\",\"function\":\"uplink\"},{\"pin\":null,\"level\":\"high\",\"function\":\"hardware\"},{\"pin\":39,\"level\":\"high\",\"function\":\"on\"}],\"led_pins\":[37,39,40,41,42,43,44]"));
 setup("ap");test_gpio1=0;CGI_wifi_state(&post);assert(strstr(output,"\"leds\":[{\"pin\":null,"));assert(strstr(output,"\"led_pins\":[39,40,41,42,43,44]"));test_gpio1=1UL<<18;
 puts("PASS: LED functions in the state (five entries, usable pins)");
 /* buttons in the state: reset button action (empty = reboot), extra buttons (invalid = unused), usable pins */
 setup("ap");CGI_wifi_state(&post);assert(strstr(output,"\"btn_rst\":\"reboot\",\"buttons\":[{\"pin\":null,\"level\":\"low\",\"short\":\"none\",\"long\":\"none\"},{\"pin\":null,"));
 setup("ap");strcpy(cfg[CFG_SYS_BTN_RST],"leds");strcpy(cfg[CFG_SYS_BTN1],"37;low;uplink;reboot");strcpy(cfg[CFG_SYS_BTN2],"bad");CGI_wifi_state(&post);
 assert(strstr(output,"\"btn_rst\":\"leds\",\"buttons\":[{\"pin\":37,\"level\":\"low\",\"short\":\"uplink\",\"long\":\"reboot\"},{\"pin\":null,\"level\":\"low\",\"short\":\"none\",\"long\":\"none\"}],\"btn_pins\":[37]"));
 setup("ap");strcpy(cfg[CFG_SYS_BTN_RST],"junk");test_gpio1=0;CGI_wifi_state(&post);assert(strstr(output,"\"btn_rst\":\"reboot\""));assert(strstr(output,"\"btn_pins\":[]"));test_gpio1=1UL<<18;
 puts("PASS: buttons in the state (reset button action, two entries, usable pins)");
 /* devices list in the state: access per network, addresses in use and not usable, space used; no old lists */
 setup("ap");CGI_wifi_state(&post);assert(strstr(output,"\"devices\":[],\"devices_max\":" XSTR(DEV_MAX) ",\"devices_full\":" XSTR(DEV_FULL) ",\"devices_space\":0,\"addr_nets\":[{\"n\":2,\"subnet\":\"10.0.2.0/24\"}],\"allow_nets\":[]"));
 assert(!strstr(output,"\"blocked\"") && !strstr(output,"\"allowed\"") && !strstr(output,"dhcp_res"));
 setup("ap");LAN();strcpy(cfg[CFG_SYS_DEV1],"aabbccddee01||B0B29;junk;AABBCCDDEE02|TV \"<x>\"|A1A320A41000");strcpy(cfg[CFG_SYS_DEV4],"aabbccddee03|Phone|172.16.0.7||");strcpy(cfg[CFG_SYS_WIFI_ALLOWNET],"2,3");
 CGI_wifi_state(&post);assert(strstr(output,"\"devices\":[{\"mac\":\"aa:bb:cc:dd:ee:01\",\"name\":\"\",\"acc\":\"BBBBBBB\",\"ip\":{\"2\":\"10.0.2.9\"},\"off\":{}},"
  "{\"mac\":\"aa:bb:cc:dd:ee:02\",\"name\":\"TV \\\"\\u003cx\\u003e\\\"\",\"acc\":\"ADAADDD\",\"ip\":{},\"off\":{\"3\":\"nonat\",\"4\":\"nonat\"}},"
  "{\"mac\":\"aa:bb:cc:dd:ee:03\",\"name\":\"Phone\",\"acc\":\"DDDDDDD\",\"ip\":{},\"off\":{},\"lost\":\"172.16.0.7\"}],"));
 assert(strstr(output,"\"devices_space\":2,\"addr_nets\":[{\"n\":1,\"subnet\":\"192.168.1.0/24\"},{\"n\":2,\"subnet\":\"10.0.2.0/24\"}],\"allow_nets\":[2,3]"));
 setup("ap");LAN();strcpy(cfg[CFG_SYS_DEV1],"aabbccddee01||D2999");CGI_wifi_state(&post);assert(strstr(output,"\"ip\":{},\"off\":{\"2\":\"out\"}"));
 /* the old keys are not read */
 setup("ap");strcpy(cfg[CFG_SYS_DEV1],"");strcpy(cfg[CFG_SYS_DEV4],"");
 strcpy(cfg[CFG_SYS_WIFI_BLOCK],"aa:bb:cc:dd:ee:01=old");strcpy(cfg[CFG_SYS_WIFI_ALLOW2],"aa:bb:cc:dd:ee:03");strcpy(cfg[CFG_SYS_DHCP_RES1],"aabbccddee01=10.0.0.9");
 CGI_wifi_state(&post);assert(strstr(output,"\"devices\":[],"));
 puts("PASS: devices list in the state (access and addresses per network, unusable ones flagged, space, names escaped, old lists not read)");
 /* ACTION=devices: the whole list, validated at once, one save, then the Wi-Fi apply and the DHCP reload */
 setup("ap");LAN();strcpy(cfg[CFG_SYS_WIFI_ALLOWNET],"");
 query("LIST","aa:bb:cc:dd:ee:01|TV|ADADDDD|1=192.168.1.20,2=10.0.2.20;AA:BB:CC:DD:EE:02||default|2=10.0.2.9;aa:bb:cc:dd:ee:03|Phone|block|");
 devices_ui_list(&post);assert(!strcmp(output,"OK"));
 assert(!strcmp(cfg[CFG_SYS_DEV1],"aabbccddee01|TV|A120D220A3;aabbccddee02||D29;aabbccddee03|Phone|B0") && !cfg[CFG_SYS_DEV2][0] && !cfg[CFG_SYS_DEV16][0]);
 assert(applies==1 && reloads==1 && sets==DEV_KEYS);
 /* "n=*" keeps the stored address */
 query("LIST","aa:bb:cc:dd:ee:01|TV|default|2=*");output[0]=0;devices_ui_list(&post);assert(!strcmp(output,"OK")&&!strcmp(cfg[CFG_SYS_DEV1],"aabbccddee01|TV|D220"));
 /* an empty list removes them all */
 query("LIST","");output[0]=0;sets=0;devices_ui_list(&post);assert(!strcmp(output,"OK")&&!cfg[CFG_SYS_DEV1][0]&&applies==3&&reloads==3);
 /* refused as a whole: nothing saved, nothing applied */
 {
  static const struct { const char *list, *why; } bad[] = {
   { "aa:bb:cc:dd:ee:01|a;zz:bb:cc:dd:ee:02|b", "ERROR: zz:bb:cc:dd:ee:02: MAC must be" },
   { "aa:bb:cc:dd:ee:01|a=b", "ERROR: aa:bb:cc:dd:ee:01: name must be" },
   { "aa:bb:cc:dd:ee:01|a||2=10.0.2.300", "ERROR: aa:bb:cc:dd:ee:01: address must be a.b.c.d" },
   { "aa:bb:cc:dd:ee:01|a||2=10.0.3.5", "ERROR: aa:bb:cc:dd:ee:01: 10.0.3.5 is not a device address of network 2" },
   { "aa:bb:cc:dd:ee:01|a||3=10.0.3.5", "ERROR: aa:bb:cc:dd:ee:01: network 3 has no addresses of this device" },
   { "aa:bb:cc:dd:ee:01|a|sometimes", "ERROR: aa:bb:cc:dd:ee:01: access must be" },
   { "aa:bb:cc:dd:ee:01|a||2=10.0.2.5;aa:bb:cc:dd:ee:02|b||2=10.0.2.5", "ERROR: aa:bb:cc:dd:ee:02: 10.0.2.5 address is already the fixed address of aa:bb:cc:dd:ee:01 on network 2" },
   { "aa:bb:cc:dd:ee:01|a;aa:bb:cc:dd:ee:01|b", "ERROR: aa:bb:cc:dd:ee:01: listed twice" },
  };
  for (i = 0; i < (int)(sizeof bad / sizeof bad[0]); i++) {
   setup("ap");LAN();strcpy(cfg[CFG_SYS_DEV1],"aabbccddee09|keep|");query("LIST",bad[i].list);
   devices_ui_list(&post);if(!starts(bad[i].why))fprintf(stderr,"bad %d: %s\n",i,output);assert(starts(bad[i].why));assert(sets==0&&applies==0&&reloads==0&&!strcmp(cfg[CFG_SYS_DEV1],"aabbccddee09|keep|"));
  }
 }
 setup("ap");query(NULL);devices_ui_list(&post);assert(starts("ERROR: LIST must be")&&sets==0);
 /* DEV_MAX fit, one more does not; DEV_FULL entries with long names and every setting fit; past the keys it is refused; 63 per network */
 {
  char list[16384]; int k;
  list[0]=0;for(k=0;k<DEV_MAX;k++)sprintf(list+strlen(list),"a0:00:00:00:00:%02x|dev-%d;",k+1,k);
  setup("ap");strcpy(cfg[CFG_SYS_WIFI_ALLOWNET],"");query("LIST",list);devices_ui_list(&post);assert(!strcmp(output,"OK"));
  strcat(list,"a0:00:00:00:00:77|x");setup("ap");query("LIST",list);devices_ui_list(&post);assert(starts("ERROR: a0:00:00:00:00:77: the list is full (at most " XSTR(DEV_MAX))&&sets==0);
  list[0]=0;for(k=0;k<DEV_FULL;k++)sprintf(list+strlen(list),"a0:00:00:00:00:%02x|1234567890123456|ABABABA|1=192.168.1.%d,2=10.0.2.%d;",k+1,k+100,k+100);
  setup("ap");LAN();query("LIST",list);devices_ui_list(&post);assert(!strcmp(output,"OK"));
  list[0]=0;for(k=0;k<DEV_MAX;k++)sprintf(list+strlen(list),"a0:00:00:00:00:%02x|1234567890123456|DDDDDDD|1=192.168.1.%d,2=10.0.2.%d;",k+1,k+100,k+100);
  for(k=0;k<DEV_MAX;k++){char *p=list;int c;for(c=0;c<k;c++)p=strchr(p,';')+1;p=strstr(p,"DDDDDDD");memcpy(p,"ABABABA",k<63?7:0);}
  setup("ap");LAN();query("LIST",list);devices_ui_list(&post);assert(starts("ERROR: the list does not fit in the settings")&&sets==0);
  list[0]=0;for(k=0;k<64;k++)sprintf(list+strlen(list),"a0:00:00:00:00:%02x||DDBDDDD;",k+1);
  setup("ap");query("LIST",list);devices_ui_list(&post);assert(starts("ERROR: more than 63 devices blocked on network 3")&&sets==0);
 }
 /* a write that fails, a flash save that fails: no apply */
 setup("ap");fail_at=3;query("LIST","aa:bb:cc:dd:ee:01|a");devices_ui_list(&post);assert(!strcmp(output,"ERROR: settings could not be applied")&&applies==0&&reloads==0);
 setup("ap");save_fail=1;query("LIST","aa:bb:cc:dd:ee:01|a");devices_ui_list(&post);assert(!strcmp(output,"ERROR: saving to flash failed")&&applies==0&&reloads==0);
 /* lockout on the merged list, network by network */
 setup("ap");strcpy(cfg[CFG_SYS_WIFI_ALLOWNET],"2");query("LIST","aa:bb:cc:dd:ee:01|a|block;aa:bb:cc:dd:ee:02|b|DDADDDD");
 devices_ui_list(&post);assert(starts("ERROR: no device is allowed on network 2")&&sets==0);
 query("LIST","aa:bb:cc:dd:ee:02|b|DAADDDD");output[0]=0;devices_ui_list(&post);assert(!strcmp(output,"OK"));
 setup("ap");strcpy(cfg[CFG_SYS_WIFI_ALLOWNET],"2");req_net=2;memcpy(req_mac,"\xaa\xbb\xcc\xdd\xee\x09",6);query("LIST","aa:bb:cc:dd:ee:02|b|allow");
 devices_ui_list(&post);assert(starts("ERROR: this device (aa:bb:cc:dd:ee:09) is connected to network 2 and is not allowed")&&sets==0);
 query("LIST","aa:bb:cc:dd:ee:02|b|allow;aa:bb:cc:dd:ee:09|me|DADDDDD");output[0]=0;devices_ui_list(&post);assert(!strcmp(output,"OK"));
 setup("ap");req_net=1;memcpy(req_mac,"\xaa\xbb\xcc\xdd\xee\x09",6);query("LIST","aa:bb:cc:dd:ee:09|me|block");
 devices_ui_list(&post);assert(starts("ERROR: this device (aa:bb:cc:dd:ee:09)")&&strstr(output,"cannot be blocked")&&sets==0);
 query("LIST","aa:bb:cc:dd:ee:09|me|DDBDDDD");output[0]=0;devices_ui_list(&post);assert(!strcmp(output,"OK"));	/* blocked only on a network it is not on */
 puts("PASS: ACTION=devices (whole list, one validation naming the bad entry, limits, full entries, kept addresses, failed writes, lockout)");
 /* ACTION=client: disconnect, and one change merged into the entry of the device */
 setup("ap");query("OP","dance","MAC","aa:bb:cc:dd:ee:01");devices_ui_client(&post);assert(!strcmp(output,"ERROR: OP must be disconnect, allow, block, default, access, name, fixip or remove")&&sets==0);
 setup("ap");query("OP","block","MAC","aa:bb:cc:dd:ee");devices_ui_client(&post);assert(!strcmp(output,"ERROR: MAC must be aa:bb:cc:dd:ee:ff")&&sets==0);
 setup("ap");query("OP",NULL,"MAC","aa:bb:cc:dd:ee:01");devices_ui_client(&post);assert(starts("ERROR: OP must be"));
 setup("ap");query("OP","disconnect","MAC","AA:bb:cc:dd:ee:01");devices_ui_client(&post);assert(!strcmp(output,"OK")&&sets==0&&drv_n==7&&!strcmp(drv_log[0],"ra0 DisConnectSta=aa:bb:cc:dd:ee:01")&&!strcmp(drv_log[6],"ra6 DisConnectSta=aa:bb:cc:dd:ee:01")&&applies==0);
#define CLIENT(...) do{query(__VA_ARGS__);output[0]=0;devices_ui_client(&post);assert(!strcmp(output,"OK"));}while(0)
#define IS(s) assert(!strcmp(cfg[CFG_SYS_DEV1],s))
 setup("ap");LAN();strcpy(cfg[CFG_SYS_WIFI_ALLOWNET],"");
 CLIENT("OP","block","MAC","aa:bb:cc:dd:ee:01","NAME","Old TV");IS("aabbccddee01|Old TV|B0");assert(applies==1&&reloads==1);	/* created, with a name */
 CLIENT("OP","fixip","MAC","aa:bb:cc:dd:ee:01","IP","192.168.1.20","NET","1");IS("aabbccddee01|Old TV|B0B120");assert(reloads==2);
 CLIENT("OP","fixip","MAC","aa:bb:cc:dd:ee:01","IP","10.0.2.30","NET","2");IS("aabbccddee01|Old TV|B0B120B230");
 CLIENT("OP","allow","MAC","aa:bb:cc:dd:ee:01");IS("aabbccddee01|Old TV|A0A120A230");	/* Allow and Block keep the addresses */
 CLIENT("OP","default","MAC","aa:bb:cc:dd:ee:01");IS("aabbccddee01|Old TV|D120D230");
 CLIENT("OP","access","MAC","aa:bb:cc:dd:ee:01","ACC","DABDDDD");IS("aabbccddee01|Old TV|D120A230B3");	/* Undo */
 CLIENT("OP","block","MAC","aa:bb:cc:dd:ee:01","NET","2");IS("aabbccddee01|Old TV|D120B230B3");	/* mixed: the client's network only */
 query("OP","access","MAC","aa:bb:cc:dd:ee:01","ACC","DABDDDD");output[0]=0;devices_ui_client(&post);assert(!strcmp(output,"OK"));
 query("OP","block","MAC","aa:bb:cc:dd:ee:01");sets=0;output[0]=0;devices_ui_client(&post);assert(starts("ERROR: this device is allowed on some networks")&&sets==0);
 CLIENT("OP","fixip","MAC","aa:bb:cc:dd:ee:01","IP","","NET","2");IS("aabbccddee01|Old TV|D120A2B3");
 CLIENT("OP","fixip","MAC","aa:bb:cc:dd:ee:01","IP","");IS("aabbccddee01|Old TV|A2B3");
 CLIENT("OP","name","MAC","aa:bb:cc:dd:ee:01","NAME","");IS("aabbccddee01||A2B3");
 CLIENT("OP","remove","MAC","aa:bb:cc:dd:ee:01");assert(!cfg[CFG_SYS_DEV1][0]);
 CLIENT("OP","remove","MAC","aa:bb:cc:dd:ee:01");assert(!cfg[CFG_SYS_DEV1][0]);	/* not there: nothing to do */
 /* refused */
 setup("ap");LAN();strcpy(cfg[CFG_SYS_DEV1],"aabbccddee01|a|A0D27;aabbccddee02|b|");strcpy(cfg[CFG_SYS_WIFI_ALLOWNET],"");
 query("OP","name","MAC","aa:bb:cc:dd:ee:02");devices_ui_client(&post);assert(starts("ERROR: NAME is needed")&&sets==0);
 query("OP","fixip","MAC","aa:bb:cc:dd:ee:02");output[0]=0;devices_ui_client(&post);assert(starts("ERROR: IP is needed")&&sets==0);
 query("OP","name","MAC","aa:bb:cc:dd:ee:02","NAME","a;b");output[0]=0;devices_ui_client(&post);assert(starts("ERROR: NAME must be")&&sets==0);
 query("OP","fixip","MAC","aa:bb:cc:dd:ee:02","IP","10.0.0");output[0]=0;devices_ui_client(&post);assert(!strcmp(output,"ERROR: IP must be a.b.c.d")&&sets==0);
 query("OP","fixip","MAC","aa:bb:cc:dd:ee:02","IP","10.0.2.7");output[0]=0;devices_ui_client(&post);assert(!strcmp(output,"ERROR: 10.0.2.7 is already the fixed address of aa:bb:cc:dd:ee:01")&&sets==0);
 query("OP","fixip","MAC","aa:bb:cc:dd:ee:02","IP","172.16.0.3");output[0]=0;devices_ui_client(&post);assert(starts("ERROR: 172.16.0.3 is not a device address of a NAT network")&&sets==0);
 CLIENT("OP","fixip","MAC","aa:bb:cc:dd:ee:01","IP","10.0.2.7");	/* its own address again */
 setup("ap");{char list[8192];int k;list[0]=0;for(k=0;k<DEV_MAX;k++)sprintf(list+strlen(list),"%saa:bb:cc:dd:00:%02x|n",k?";":"",k+1);strcpy(cfg[CFG_SYS_DEV1],"");
  query("LIST",list);devices_ui_list(&post);assert(!strcmp(output,"OK"));output[0]=0;
  query("OP","block","MAC","aa:bb:cc:dd:ee:77");sets=0;devices_ui_client(&post);assert(!strcmp(output,"ERROR: the list of devices is full (" XSTR(DEV_MAX) ")")&&sets==0);}
 /* lockout: a device that would be shut out, the device in use blocked, nobody left allowed */
 setup("ap");strcpy(cfg[CFG_SYS_DEV1],"aabbccddee01||||;aabbccddee02|me||A|");strcpy(cfg[CFG_SYS_WIFI_ALLOWNET],"2");req_net=2;memcpy(req_mac,"\xaa\xbb\xcc\xdd\xee\x09",6);
 query("OP","name","MAC","aa:bb:cc:dd:ee:02","NAME","x");devices_ui_client(&post);assert(starts("ERROR: this device (aa:bb:cc:dd:ee:09) is connected to network 2 and is not allowed")&&sets==0);
 setup("ap");strcpy(cfg[CFG_SYS_DEV1],"aabbccddee09||||;aabbccddee02|me||A|");strcpy(cfg[CFG_SYS_WIFI_ALLOWNET],"");req_net=1;memcpy(req_mac,"\xaa\xbb\xcc\xdd\xee\x09",6);
 query("OP","block","MAC","aa:bb:cc:dd:ee:09");devices_ui_client(&post);assert(starts("ERROR: this device (aa:bb:cc:dd:ee:09)")&&sets==0&&applies==0);
 query("OP","block","MAC","aa:bb:cc:dd:ee:02");output[0]=0;devices_ui_client(&post);assert(!strcmp(output,"OK"));	/* another device */
 setup("ap");strcpy(cfg[CFG_SYS_DEV1],"aabbccddee02|me||A|");strcpy(cfg[CFG_SYS_WIFI_ALLOWNET],"2");
 query("OP","block","MAC","aa:bb:cc:dd:ee:02");devices_ui_client(&post);assert(!strcmp(output,"ERROR: no device is allowed on network 2 yet: allow at least one before opening it only to the allowed devices")&&sets==0);
 query("OP","remove","MAC","aa:bb:cc:dd:ee:02");output[0]=0;devices_ui_client(&post);assert(starts("ERROR: no device is allowed on network 2")&&sets==0);
 setup("ap");fail_at=2;query("OP","block","MAC","aa:bb:cc:dd:ee:02");devices_ui_client(&post);assert(!strcmp(output,"ERROR: settings could not be applied")&&applies==0);
 setup("ap");save_fail=1;query("OP","block","MAC","aa:bb:cc:dd:ee:02");devices_ui_client(&post);assert(!strcmp(output,"ERROR: saving to flash failed")&&applies==0&&reloads==0);
 puts("PASS: ACTION=client (disconnect, allow, block, default, name, fixip, remove merged into the entry, created and removed, refused changes, lockout)");
 /* ACTION=wifiaccess: the networks open only to the allowed devices */
 setup("ap");query("ALLOW_NETS","2");strcpy(cfg[CFG_SYS_DEV1],"aabbccddee01|||B|");devices_ui_nets(&post);assert(starts("ERROR: no device is allowed on network 2")&&sets==0);
 setup("ap");query("ALLOW_NETS","2");strcpy(cfg[CFG_SYS_DEV1],"aabbccddee01|||A|3");devices_ui_nets(&post);assert(starts("ERROR: no device is allowed on network 2")&&sets==0);	/* allowed on network 3 only */
 setup("ap");query("ALLOW_NETS","2,3");strcpy(cfg[CFG_SYS_DEV1],"aabbccddee01|||A|2");devices_ui_nets(&post);assert(starts("ERROR: no device is allowed on network 3")&&sets==0);
 setup("ap");query("ALLOW_NETS","2");strcpy(cfg[CFG_SYS_DEV1],"aabbccddee01|||A|");devices_ui_nets(&post);assert(!strcmp(output,"OK")&&!strcmp(cfg[CFG_SYS_WIFI_ALLOWNET],"2")&&applies==1&&sets==1);
 setup("ap");query("ALLOW_NETS","");strcpy(cfg[CFG_SYS_WIFI_ALLOWNET],"2");devices_ui_nets(&post);assert(!strcmp(output,"OK")&&!cfg[CFG_SYS_WIFI_ALLOWNET][0]);
 setup("ap");query("ALLOW_NETS","2,2");devices_ui_nets(&post);assert(starts("ERROR: ALLOW_NETS must be")&&sets==0);
 setup("ap");query(NULL);devices_ui_nets(&post);assert(starts("ERROR: ALLOW_NETS must be")&&sets==0);
 setup("ap");query("ALLOW_NETS","2");strcpy(cfg[CFG_SYS_DEV1],"aabbccddee01|||A|");req_net=2;memcpy(req_mac,"\xaa\xbb\xcc\xdd\xee\x09",6);devices_ui_nets(&post);assert(starts("ERROR: this device (aa:bb:cc:dd:ee:09) is connected to network 2")&&sets==0);
 puts("PASS: ACTION=wifiaccess on the merged list (nobody allowed on a network, the device in use, bad networks)");
#ifdef CFG_RT_ENTRY
 /* static routes: the saved lines come back if a write fails; the entries made new are deleted from the last,
  * because CFG_del moves the later ones down (ascending, every second new entry stayed behind) */
 {
  char *old[3] = { "1;10.9.0.0/16;192.168.1.2", "1;10.8.0.0/16;192.168.1.2", "1;10.7.0.0/16;192.168.1.2" };
  char all[400] = "", err[96], keep[3][256];
  int r;
  for (i = 0; i < 6; i++) { char l[64]; snprintf(l, sizeof l, "1;10.%d.0.0/16;192.168.1.2\n", i + 1); strcat(all, l); }
  all[strlen(all) - 1] = 0;
#define ROUTE_SLOT(n) cfg[slot(CFG_RT_ENTRY + (n))]
#define ROUTES_SETUP(had) do { setup("ap"); for (r = 0; r < RT_ROUTES_MAX; r++) ROUTE_SLOT(r + 1)[0] = 0; \
   for (r = 0; r < (had); r++) { struct rt_route x; assert(!rt_route_parse(old[r], &x, err, sizeof err)); rt_route_entry(&x, ROUTE_SLOT(r + 1), 255); } \
   for (r = 0; r < 32; r++) names[r] = values[r] = NULL; names[0] = "ROUTES"; routes_removed = routes_applied = 0; } while (0)
  /* nothing saved, 3 new, the 3rd write fails: the first two are deleted, none left behind */
  ROUTES_SETUP(0);values[0]="1;10.1.0.0/16;192.168.1.2\n1;10.2.0.0/16;192.168.1.2\n1;10.3.0.0/16;192.168.1.2";fail_at=3;
  CGI_routes_apply(&post);assert(!strcmp(output,"ERROR: settings could not be applied"));
  for (r = 1; r <= RT_ROUTES_MAX; r++) assert(!ROUTE_SLOT(r)[0]);
  assert(routes_removed == 1 && routes_applied == 1);
  /* 3 saved, 6 new, the 6th write fails: the saved ones are back, the 3 new ones deleted from the last */
  ROUTES_SETUP(3);values[0]=all;fail_at=6;
  for (r = 0; r < 3; r++) strcpy(keep[r], ROUTE_SLOT(r + 1));
  CGI_routes_apply(&post);assert(!strcmp(output,"ERROR: settings could not be applied"));
  for (r = 0; r < 3; r++) assert(!strcmp(ROUTE_SLOT(r + 1), keep[r]));
  for (r = 4; r <= RT_ROUTES_MAX; r++) assert(!ROUTE_SLOT(r)[0]);
  /* the same with a failure on the 5th write (two new entries made) */
  ROUTES_SETUP(3);values[0]=all;fail_at=5;
  CGI_routes_apply(&post);assert(!strcmp(output,"ERROR: settings could not be applied"));
  for (r = 4; r <= RT_ROUTES_MAX; r++) assert(!ROUTE_SLOT(r)[0]);
  /* no failure: 2 routes replace the 3 saved, the third entry goes */
  ROUTES_SETUP(3);values[0]="1;10.1.0.0/16;192.168.1.2\n0;10.2.0.0/16;192.168.1.2";
  CGI_routes_apply(&post);assert(!strcmp(output,"OK"));
  assert(!strcmp(ROUTE_SLOT(1),"10.1.0.0;255.255.0.0;192.168.1.2;;;1") && !strcmp(ROUTE_SLOT(2),"10.2.0.0;255.255.0.0;192.168.1.2;;;0") && !ROUTE_SLOT(3)[0]);
  /* an error in the list changes nothing */
  ROUTES_SETUP(3);values[0]="1;10.1.0.0/16;192.168.1.2\nbad";
  CGI_routes_apply(&post);assert(!strncmp(output,"ERROR: route 2:",15) && routes_removed == 0 && ROUTE_SLOT(3)[0]);
 }
 puts("PASS: static routes (the saved lines come back after a failed write, new entries deleted from the last, list replaced, bad list refused)");
#endif
 /* device_state interfaces: configured networks only, SSID escaped, a network switched off stays */
 {
  int n; char *p;
  memset(cfg,0,sizeof cfg);test_off_mask=test_if_down=test_if_missing=0;test_nat_mask=1<<2;
  strcpy(cfg[slot(CFG_WLN_BssidNum)],"3");
  strcpy(cfg[slot(CFG_WLN_SSID1)],"home");strcpy(cfg[slot(CFG_WLN_SSID2)],"a\"b\\c<d");strcpy(cfg[slot(CFG_WLN_SSID3)],"iot");
  output[0]=0;device_state_interfaces(&post);
  assert(starts("{\"name\":\"eth0\"") && strstr(output,"\"apcli0\"") && strstr(output,"\"eth1\""));
  assert(strstr(output,"\"net\":1,\"nat\":0,\"off\":0,\"ssid\":\"home\"}"));
  assert(strstr(output,"\"net\":2,\"nat\":1,\"off\":0,\"ssid\":\"a\\\"b\\\\c\\u003cd\"}"));
  assert(strstr(output,"\"ra2\"") && !strstr(output,"\"ra3\"") && !strstr(output,"\"ra6\""));
  /* network 1 switched off (interface up), 2 down, 3 without an interface: all listed */
  test_off_mask=1<<1;test_if_down=1<<1;test_if_missing=1<<2;output[0]=0;device_state_interfaces(&post);
  assert(strstr(output,"\"net\":1,\"nat\":0,\"off\":1"));
  assert(strstr(output,"\"name\":\"ra1\",\"label\":\"Wi-Fi access point\",\"up\":0,\"rx\":4294967295") && strstr(output,"\"net\":2,\"nat\":1,\"off\":1"));
  assert(strstr(output,"\"name\":\"ra2\",\"label\":\"Wi-Fi access point\",\"up\":0,\"rx\":0,") && strstr(output,"\"net\":3,\"nat\":0,\"off\":1"));
  /* network 2 off by schedule with its interface still up */
  test_off_mask=test_if_down=test_if_missing=0;test_sched_mask=1<<2;output[0]=0;device_state_interfaces(&post);
  assert(strstr(output,"\"net\":2,\"nat\":1,\"off\":1"));
  assert(strstr(output,"\"net\":1,\"nat\":0,\"off\":0") && strstr(output,"\"net\":3,\"nat\":0,\"off\":0"));
  test_sched_mask=0;
  /* no BssidNum: one network */
  test_off_mask=test_if_down=test_if_missing=0;cfg[slot(CFG_WLN_BssidNum)][0]=0;output[0]=0;device_state_interfaces(&post);
  assert(strstr(output,"\"ra0\"") && !strstr(output,"\"ra1\""));
  /* seven networks, 32-byte SSIDs that all need escaping, largest counters */
  strcpy(cfg[slot(CFG_WLN_BssidNum)],"7");
  for(n=0;n<7;n++){memset(cfg[slot(net_ssid_ids[n])],'<',32);cfg[slot(net_ssid_ids[n])][32]=0;}
  output[0]=0;printf_max=0;device_state_interfaces(&post);
  assert(printf_max<1024 && strlen(output)<sizeof(output)-1 && output[strlen(output)-1]=='}');
  for(n=0,p=output;(p=strstr(p,"\"ssid\":"));p++)n++;
  assert(n==7 && strstr(output,"\"net\":7,"));
  test_nat_mask=0;
  puts("PASS: device state lists the configured networks (NAT, bridge, switched off; disabled left out; SSID escaped; 7 networks)");
 }
 /* device name (one name for SYS_NAME and SYS_MDNS_NAME): letters, digits, '-', 1-63, not at the ends */
 {
  char longname[80];
  assert(device_name_valid("extender") && device_name_valid("A") && device_name_valid("a-b-9") && device_name_valid("9lives"));
  assert(!device_name_valid(NULL) && !device_name_valid("") && !device_name_valid("-a") && !device_name_valid("a-") && !device_name_valid("a b") && !device_name_valid("a_b") && !device_name_valid("a.b") && !device_name_valid("caf\xc3\xa9"));
  memset(longname, 'a', 63); longname[63] = 0; assert(device_name_valid(longname));
  memset(longname, 'a', 64); longname[64] = 0; assert(!device_name_valid(longname));
  puts("PASS: device name validation");
 }
 /* the saved password of one network (eye and QR code): one network per request, nothing else */
 {
  char want[512], want_key[32];
  int n, k;
#define SECRETS() do { setup("repeater"); for(k=0;k<256;k++)sprintf(cfg[k],"other-secret-%d",k); \
   strcpy(cfg[CFG_SYS_ADMPASS],"admin-secret"); strcpy(cfg[CFG_WLN_AuthMode],"WPA2PSK;WPA2PSK;OPEN;WPA2PSK;WPA2PSK;WPA2PSK;WPA2PSK"); \
   strcpy(cfg[CFG_WLN_HideSSID],"0;1;0;0;0;0;0"); strcpy(cfg[CFG_WLN_BssidNum],"2"); \
   for(k=0;k<7;k++){sprintf(cfg[slot(net_key_ids[k])],"net-key-%d",k+1);sprintf(cfg[slot(net_ssid_ids[k])],"ssid %d",k+1);} } while(0)
  for (n = 1; n <= 7; n++) {
   char num[4];
   sprintf(num, "%d", n); SECRETS(); diag_calls = 0; query("NET", num); CGI_wifi_key(&post);
   sprintf(want_key, "net-key-%d", n);
   if (n == 3) { assert(!strcmp(output, "ERROR: this network is open: it has no password")); continue; }
   sprintf(want, "{\"net\":%d,\"hidden\":%d,\"password\":\"%s\",\"ssid\":\"ssid %d\"}", n, n == 2, want_key, n);
   assert(!strcmp(output, want));
   assert(!strstr(output, "secret") && !sets && !saves && !diag_calls);
  }
  /* any other index, a key name instead of it, more parameters */
  {
   static const char *const bad[] = {"0", "8", "9", "10", "-1", "1a", "", " 1", "UPLINK", "WLN_ApCliWPAPSK", "SYS_ADMPASS", NULL};
   for (n = 0; bad[n]; n++) { SECRETS(); query("NET", bad[n]); CGI_wifi_key(&post); assert(!strcmp(output, "ERROR: NET must be 1-7")); }
   SECRETS(); query(NULL); CGI_wifi_key(&post); assert(!strcmp(output, "ERROR: NET must be 1-7"));
   SECRETS(); query("KEY", "WLN_ApCliWPAPSK", "NAME", "SYS_WG_PSK", "UPLINK", "1"); CGI_wifi_key(&post); assert(!strcmp(output, "ERROR: NET must be 1-7"));
   SECRETS(); query("NET", "1", "KEY", "WLN_ApCliWPAPSK", "UPLINK", "1"); CGI_wifi_key(&post); assert(strstr(output, "net-key-1") && !strstr(output, "secret"));
  }
  SECRETS(); query("NET", "1"); CGI_wifi_key(&get); assert(!strcmp(output, "ERROR: POST required"));
  SECRETS(); cfg[CFG_SYS_ADMPASS][0] = 0; query("NET", "1"); CGI_wifi_key(&post); assert(!strcmp(output, "ERROR: Set an admin password first"));
  SECRETS(); cfg[slot(net_key_ids[0])][0] = 0; query("NET", "1"); CGI_wifi_key(&post); assert(!strcmp(output, "ERROR: no password is saved for this network"));
  /* escaped as JSON */
  SECRETS(); strcpy(cfg[slot(net_key_ids[0])], "a\"b\\c<d \xc3\xa8"); strcpy(cfg[slot(net_ssid_ids[0])], "\"q\\ \xe2\x98\x95");
  query("NET", "1"); CGI_wifi_key(&post);
  assert(!strcmp(output, "{\"net\":1,\"hidden\":0,\"password\":\"a\\\"b\\\\c\\u003cd \xc3\xa8\",\"ssid\":\"\\\"q\\\\ \xe2\x98\x95\"}"));
  /* and no other answer of the page holds a network key */
  SECRETS(); CGI_wifi_state(&post); assert(!strstr(output, "net-key-"));
  /* the backup holds every password: not without an admin password */
  SECRETS(); backup_reads = 0; CGI_config_backup(&get); assert(backup_reads == 1 && !strcmp(output, "#PROFILE\nsecret\n"));
  SECRETS(); cfg[CFG_SYS_ADMPASS][0] = 0; backup_reads = 0; CGI_config_backup(&get);
  assert(!backup_reads && !strcmp(output, "ERROR: set an admin password before downloading the settings"));
  puts("PASS: settings backup refused without an admin password");
  puts("PASS: password of one network (POST only, admin password required, index 1-7, no other secret, JSON escapes, no log)");
#undef SECRETS
 }
 live_tests();
 rejoin_tests();
 return 0;
}
