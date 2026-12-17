#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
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
typedef struct { int method; } http_req;
#define METHOD_POST 1
static const char *names[32], *values[32];
static char cfg[256][256], output[8192];	/* 256: the constants are numbered 1..N (more than 100 since v29) */
static int sets, fail_at=-1;
/* a writable copy, as the server's decoded request buffer (CGI_startup_apply cuts its lines in place) */
static char *qcopy[32];
static char *WEB_query(http_req *req,const char *key) { int i; for(i=0;i<32;i++)if(names[i]&&!strcmp(names[i],key)){if(!values[i])return NULL;free(qcopy[i]);qcopy[i]=malloc(strlen(values[i])+1);strcpy(qcopy[i],values[i]);return qcopy[i];}return NULL; }
static void WEB_printf(http_req *req,const char *fmt,...) { va_list ap;va_start(ap,fmt);vsnprintf(output+strlen(output),sizeof(output)-strlen(output),fmt,ap);va_end(ap); }
static int slot(int id) { int k = id >= 9001 ? 200 + id - 9001 : id; assert(k < 256); return k; } /* constants 1..N (over 100 since v29), startup lines at 200..215 */
static void CFG_get_str(int id,char *out) { strcpy(out,cfg[slot(id)]); }
static int CFG_get_strn(int id,char *out,int sz) { snprintf(out,sz,"%s",cfg[slot(id)]); return 0; }
static int CFG_set_str(int id,char *val) { sets++; if(sets==fail_at)return -1;strcpy(cfg[slot(id)],val);return 0; }
static int CFG_commit(int flags) { assert(flags==CFG_NO_EVENT);return 1; }
static void cyg_thread_delay(int n) {}
static void cyg_semaphore_init(cyg_sem_t *s,int n) {}
static void cyg_semaphore_wait(cyg_sem_t *s) {}
static void cyg_semaphore_post(cyg_sem_t *s) {}
static void cyg_thread_create(int priority,void (*f)(cyg_addrword_t),cyg_addrword_t arg,const char *name,void *stack,size_t size,cyg_handle_t *handle,cyg_thread *thread) {}
static void cyg_thread_resume(cyg_handle_t h) {}
static int save_fail;
static int CFG_save_user(void) { return save_fail ? -1 : 0; }
void group_cfg_lock(void) {}
void group_cfg_unlock(void) {}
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
void btn_reload(void) {}
/* access lists: keys of init/wifi_acl.c not named by the code under test get numbers of their own */
#define WIFI_ACL_HOST_TEST
#ifndef CFG_SYS_WIFI_BLOCK
#define CFG_SYS_WIFI_BLOCK 240
#endif
#define CFG_SYS_WIFI_BLOCK2 241
#define CFG_SYS_WIFI_BLOCK3 242
#define CFG_SYS_WIFI_BLOCK4 243
#define CFG_SYS_WIFI_BLOCK5 244
#define CFG_SYS_WIFI_ALLOW1 245
#define CFG_SYS_WIFI_ALLOW2 246
#define CFG_SYS_WIFI_ALLOW3 247
#define CFG_SYS_WIFI_ALLOW4 248
#define CFG_SYS_WIFI_ALLOW5 249
#define CFG_SYS_WIFI_ALLOWNET 250
#include "wifi_acl.c"
int sched_is_off(int n) { return 0; }
int sched_led_off_now(void) { return 0; } /* LEDs on */
int dhcp_res_get(int i, unsigned char *mac, unsigned long *ip) { return -1; } /* no DHCP reservations */
int wlan_net_off(int n) { return 0; } /* no network switched off */
int sched_tz(void) { return -180; }
unsigned long wg_ecos_unix_time(int sync) { return 0; }
int net_extra_eth_net(void) { return 0; }
static unsigned long SYS_wan_ip;
int HTTPD_reconf;
#define MON_CMD_REBOOT 2
static int reboots;
static void mon_snd_cmd(int cmd) { assert(cmd==MON_CMD_REBOOT); reboots++; }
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
static void diag_printf(const char *fmt, ...) { (void)fmt; }
void rt_routes_remove(void) { routes_removed++; }
void rt_routes_apply(void) { routes_applied++; }
/* CFG_del: the entry goes and the later ones of the group move down by one (cfg/cfg_prof.c, cfg_del with adjustment) */
static int CFG_del(int id) {
 int g = slot(CFG_RT_ENTRY + 1), last = slot(CFG_RT_ENTRY + RT_ROUTES_MAX), k = slot(id), j;
 assert(k >= g && k <= last);
 for (j = k; j < last; j++) strcpy(cfg[j], cfg[j + 1]);
 cfg[last][0] = 0;
 return 0;
}
#endif
/* IMPLEMENTATION */
static int wifi_ui_restart(void) { return 0; }
static int uplink_up=1;
static int wifi_ui_uplink_connected(void) { return uplink_up; }
static http_req post={METHOD_POST};
static void setup(const char *mode) {
 int i; const char *n[]={"MODE","SSID","PASSWORD","CHANNEL","UPLINK_SSID","UPLINK_PASSWORD","UPLINK_SECURITY",NULL};
 const char *v[]={mode,"Test AP","test-pass-123","6","Test uplink","uplink-pass-123","wpa2",NULL};
 for(i=0;i<12;i++){names[i]=i<8?n[i]:NULL;values[i]=i<8?v[i]:NULL;}
 for(i=0;i<256;i++)strcpy(cfg[i],"original");
 sets=0;fail_at=-1;output[0]=0;wifi_ui_busy=0;save_fail=0;HTTPD_reconf=0;reboots=0;
}
static void rejected(void) { CGI_wifi_apply(&post);assert(!strncmp(output,"ERROR:",6));assert(sets==0); }
int main(void) {
 int i; http_req get={0};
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
 setup("ap");names[7]="SAVE";values[7]="invalid";rejected();
 setup("ap");names[7]="SAVE";values[7]="1";CGI_wifi_apply(&post);assert(!strcmp(output,"OK"));assert(wifi_ui_save_pending==1);
 setup("ap");names[7]="SAVE";values[7]="0";CGI_wifi_apply(&post);assert(!strcmp(output,"OK"));assert(wifi_ui_save_pending==0);
 setup("ap");CGI_wifi_apply(&post);assert(!strcmp(output,"OK"));assert(wifi_ui_save_pending==1);assert(!strcmp(cfg[CFG_SYS_OPMODE],"3"));assert(!strcmp(cfg[CFG_LAN_IP_MODE],"0"));assert(!strcmp(cfg[CFG_LAN_DHCPD_EN],"0"));assert(!strcmp(cfg[CFG_WLN_AutoSSID],"1"));assert(!strcmp(cfg[CFG_WLN_ApCliEnable],"0"));assert(!strcmp(cfg[CFG_WLN_MACRepeaterEn],"0"));assert(!strcmp(cfg[CFG_WLN_AuthMode],"WPA2PSK;OPEN;OPEN;OPEN"));
 setup("repeater");CGI_wifi_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_WLN_ApCliEnable],"1"));assert(!strcmp(cfg[CFG_WLN_MACRepeaterEn],"1"));assert(!strcmp(cfg[CFG_WLN_ApCliAuthMode],"WPA2PSK"));assert(!strcmp(cfg[CFG_WLN_ApCliWPAPSK],"uplink-pass-123"));
 setup("repeater");values[6]="open";values[5]=NULL;CGI_wifi_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_WLN_ApCliEncrypType],"NONE"));assert(!strcmp(cfg[CFG_WLN_ApCliWPAPSK],""));
 setup("repeater");values[6]="mixed";CGI_wifi_apply(&post);assert(!strcmp(output,"OK"));assert(!strcmp(cfg[CFG_WLN_ApCliAuthMode],"WPAPSKWPA2PSK"));
 setup("ap");fail_at=7;CGI_wifi_apply(&post);assert(strstr(output,"ERROR:"));for(i=0;i<256;i++)assert(!strcmp(cfg[i],"original"));
 setup("ap");strcpy(cfg[CFG_WLN_SSID1],"</script>\"&");CGI_wifi_state(&post);assert(strstr(output,"\\u003c/script\\u003e"));assert(!strstr(output,"</script>"));assert(!strstr(output,"test-pass"));
 /* last restart: the reason read at boot (none yet: power on), then each reason by its name */
 setup("ap");CGI_wifi_state(&post);assert(strstr(output,"\"last_restart\":\"power_on\""));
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
 setup("repeater");strcpy(cfg[CFG_WLN_ApCliEnable],"1");strcpy(cfg[CFG_SYS_ADMPASS],"secret-admin");CGI_wifi_state(&post);assert(strstr(output,"\"uplink_status\":\"connected\""));assert(strstr(output,"\"admin_password_set\":1"));assert(!strstr(output,"secret-admin"));assert(strstr(output,"\"chip\":\"MT7628KN\""));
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
 ADMIN("admin","new-pass-1","new-pass-1","");CGI_admin_apply(&get);assert(strstr(output,"POST required"));assert(sets==0);
 setup("repeater");strcpy(cfg[CFG_WLN_ApCliEnable],"1");uplink_up=0;CGI_wifi_state(&post);assert(strstr(output,"\"uplink_status\":\"disconnected\""));uplink_up=1;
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
 setup("ap");strcpy(cfg[CFG_SYS_WG_EN],"1");strcpy(cfg[CFG_SYS_WG_PSK],"secret-psk");CGI_wifi_state(&post);assert(strstr(output,"\"wireguard\":{\"enabled\":1"));assert(strstr(output,"\"state\":\"connected\""));assert(strstr(output,"\"preshared_key_set\":1"));assert(strstr(output,"\"handshake_age\":12"));assert(!strstr(output,"secret-psk"));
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
 assert(strstr(output,"{\"id\":2,\"enabled\":1,\"ssid\":\"guest\",\"security\":\"open\",\"isolate\":0,\"type\":\"nat\",\"address\":\"10.0.2.1/24\""));assert(strstr(output,"{\"id\":3,\"enabled\":0"));assert(strstr(output,"\"via\":\"wan\""));assert(!strstr(output,"secret-net-key"));
  setup("ap");CGI_wifi_state(&post);assert(strstr(output,"\"firmware\":{\"busy\":0,\"state\":\"idle\",\"error\":\"none\",\"incomplete\":0}"));
 puts("PASS: router mode, per-SSID list preservation, networks validation/overlaps/apply and state");
 /* unified setup: uplink cable|wifi, each network nat|bridge */
#define S1(up) do{NETSETUP();Q("UPLINK",up);Q("CHANNEL","6");Q("COUNT","1");Q("SSID1","home");Q("SECURITY1","wpa2");Q("PASSWORD1","12345678");}while(0)
 S1("cable");Q("TYPE1","nat");Q("ADDRESS1","192.168.11.1/24");CGI_setup_apply(&post);assert(!strcmp(output,"OK"));assert(reboots==1);
 assert(!strcmp(cfg[CFG_SYS_OPMODE],"1"));assert(!strcmp(cfg[CFG_LAN_IP],"192.168.11.1"));assert(!strcmp(cfg[CFG_LAN_DHCPD_EN],"1"));assert(!strcmp(cfg[CFG_WLN_ApCliEnable],"0"));assert(!strcmp(cfg[CFG_SYS_NET1_IP],""));
 assert(!strcmp(cfg[CFG_WLN_WPAPSK1],"12345678"));assert(!strncmp(cfg[CFG_WLN_AuthMode],"WPA2PSK;",8));
 S1("wifi");Q("UPLINK_SSID","AP31");Q("UPLINK_SECURITY","wpa2");Q("UPLINK_PASSWORD","uplink-pass-1");Q("TYPE1","nat");Q("ADDRESS1","10.0.1.1/24");Q("DHCP1","1");
 values[2]="2";Q("SSID2","guest");Q("SECURITY2","open");Q("TYPE2","nat");Q("ADDRESS2","10.0.2.1/24");CGI_setup_apply(&post);assert(!strcmp(output,"OK"));
 assert(!strcmp(cfg[CFG_SYS_OPMODE],"2"));assert(!strcmp(cfg[CFG_WLN_ApCliEnable],"1"));assert(!strcmp(cfg[CFG_WLN_MACRepeaterEn],"0"));assert(!strcmp(cfg[CFG_SYS_NET2_IP],"10.0.2.1/24"));assert(!strcmp(cfg[CFG_WLN_BssidNum],"2"));
 S1("wifi");Q("UPLINK_SSID","AP31");Q("UPLINK_SECURITY","wpa2");Q("UPLINK_PASSWORD","uplink-pass-1");Q("TYPE1","bridge");CGI_setup_apply(&post);assert(!strcmp(output,"OK"));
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
#define V3(t2,t3) do{S1("cable");Q("TYPE1","nat");Q("ADDRESS1","192.168.11.1/24");values[2]="3";Q("SSID2","house");Q("SECURITY2","open");Q("TYPE2",t2);if(!strcmp(t2,"nat"))Q("ADDRESS2","10.0.2.1/24");Q("SSID3","iot");Q("SECURITY3","open");Q("TYPE3",t3);if(!strcmp(t3,"nat"))Q("ADDRESS3","10.0.3.1/24");}while(0)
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
 /* access lists in the state: both lists as objects (junk skipped, names escaped), networks only for the allowed devices */
 setup("ap");CGI_wifi_state(&post);assert(strstr(output,"\"blocked\":[],\"allowed\":[],\"allow_nets\":[]"));
 setup("ap");strcpy(cfg[CFG_SYS_WIFI_BLOCK],"aa:bb:cc:dd:ee:01;junk;AA:BB:CC:DD:EE:02=TV \"<x>\"");strcpy(cfg[CFG_SYS_WIFI_ALLOW2],"aa:bb:cc:dd:ee:03=Phone");strcpy(cfg[CFG_SYS_WIFI_ALLOWNET],"2,3");
 CGI_wifi_state(&post);assert(strstr(output,"\"blocked\":[{\"mac\":\"aa:bb:cc:dd:ee:01\",\"name\":\"\"},{\"mac\":\"aa:bb:cc:dd:ee:02\",\"name\":\"TV \\\"\\u003cx\\u003e\\\"\"}],\"allowed\":[{\"mac\":\"aa:bb:cc:dd:ee:03\",\"name\":\"Phone\"}],\"allow_nets\":[2,3]"));
 puts("PASS: Wi-Fi access lists in the state (blocked, allowed, networks only for the allowed devices)");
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
 return 0;
}
