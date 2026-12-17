/* Group of nodes with shared settings (init/group.c; page: Group tab, group.js). */
#ifndef GROUP_H
#define GROUP_H

#define GROUP_PORT		4388	/* UDP announcements and TCP settings transfer */
#define GROUP_NET_MAX		7	/* Wi-Fi networks 1..7 */
#define GROUP_BLOB_MAX		14336	/* settings package (manifest and lines) */

/* categories of shared settings */
#define GROUP_C_WIFI		0x01	/* the chosen Wi-Fi networks, with their VLAN */
#define GROUP_C_CLIENTS		0x02	/* client access lists, minimum signal, speed limits */
#define GROUP_C_FW		0x04	/* traffic rules */
#define GROUP_C_TIME		0x08	/* time zone, LEDs and buttons */
#define GROUP_C_ADMIN		0x10	/* admin user name and password */
#define GROUP_C_DHCP		0x20	/* DHCP reservations */
#define GROUP_C_MAINT		0x40	/* remote syslog, uplink watchdog, Telnet switch, daily restart */
#define GROUP_C_ALL		0x7f
/* what a member accepts with no choice saved: everything but the admin credentials and
 * the maintenance settings (Telnet, remote syslog, restarts), which a member opts in to */
#define GROUP_C_DEFAULT_ACCEPT	(GROUP_C_ALL & ~(GROUP_C_ADMIN | GROUP_C_MAINT))
#define GROUP_C_NETOFF		0x100	/* group_apply only: a network switched on or off (no restart) */
#define GROUP_C_UPLINK		0x200	/* group_apply only: the uplink followed a shared network */

/* what a controller sends, or what a member accepts: categories and, for GROUP_C_WIFI,
 * networks (bit n-1 = network n) */
struct group_set {
	unsigned cats;
	unsigned nets;
};

/* "wifi:1,3;clients;fw;time;admin;dhcp;maint", "none", or empty for the default
 * (wifi:1;clients;fw;time). 0, or -1 for a malformed text. */
int group_set_parse(const char *s, struct group_set *g);
void group_set_format(const struct group_set *g, char *out, int size);
/* SYS_GROUP_ACCEPT: like group_set_parse, but empty accepts GROUP_C_DEFAULT_ACCEPT (every
 * network) */
int group_accept_parse(const char *s, struct group_set *g);
/* what both sets name (a Wi-Fi category without networks is dropped) */
void group_set_and(const struct group_set *a, const struct group_set *b, struct group_set *out);

/* settings read and written by name (CFG_str2id names); 0 / >= 0 on success */
typedef int (*group_get_fn)(const char *name, char *val, int size);
typedef int (*group_set_fn)(const char *name, const char *val);

/* the package: "#GROUP_SET=<set>" then NAME=value for every shared setting; length or -1 */
int group_build(const struct group_set *g, group_get_fn get, char *out, int size);

struct group_apply_result {
	struct group_set got;	/* the manifest of the package */
	struct group_set used;	/* the part applied: manifest and accepted */
	unsigned changed;	/* GROUP_C_* of the settings that changed */
	unsigned gap;		/* shared networks left off: an earlier network is off here */
	int ignored;		/* lines outside the manifest (never applied) */
	int skipped;		/* lines of the manifest this member does not accept */
};
/* writes only the settings named by the package's manifest, and accepted (NULL: everything),
 * that differ; 0 or -1 (malformed). When the member's Wi-Fi uplink repeats a shared network
 * whose name or password changes, the uplink follows it (GROUP_C_UPLINK). */
int group_apply(const char *blob, int len, const struct group_set *accept, group_get_fn get, group_set_fn set,
		struct group_apply_result *r);

/* key from the passphrase, group id from the key */
void group_key_derive(const char *pass, unsigned char key[32]);
void group_gid(const unsigned char key[32], unsigned char gid[8]);
void group_hash(const char *blob, int len, unsigned char hash[16]);

/* SYS_GROUP_GEN: "<generation>:<hash, 32 hex digits>[:<local hash, 32 hex digits>]"; the
 * member keeps the hash of the controller's package and of its own accepted part as applied */
int group_gen_parse(const char *s, unsigned long *gen, unsigned char hash[16], unsigned char ref[16]);
void group_gen_format(unsigned long gen, const unsigned char hash[16], const unsigned char *ref, char *out, int size);

/* announcement (UDP broadcast to the LAN, every GROUP_ANNOUNCE_S seconds) */
#define GROUP_ROLE_OFF		0
#define GROUP_ROLE_CONTROLLER	1
#define GROUP_ROLE_MEMBER	2
#define GROUP_F_LOCAL		0x01	/* member: a received setting was changed here */
#define GROUP_F_GAP		0x02	/* member: some shared networks could not follow */
#define GROUP_F_ERROR		0x04	/* member: the last transfer or apply failed */
#define GROUP_F_PAUSED		0x08	/* member: accepts nothing */
struct group_announce {
	unsigned char role;
	unsigned char uplink;		/* 1 cable, 2 Wi-Fi */
	unsigned long gen;
	unsigned char hash[16];		/* controller: of its package; member: of the package applied */
	unsigned char mac[6];
	unsigned long uptime;
	char name[33];
	char fw[13];
	unsigned char accept_cats;	/* member: categories it accepts */
	unsigned char accept_nets;	/* member: Wi-Fi networks it accepts */
	unsigned char flags;		/* GROUP_F_* */
	signed char rssi;		/* uplink dBm, 0 if none */
	unsigned short rate;		/* uplink Mbps */
	unsigned char clients;		/* Wi-Fi clients */
	unsigned char channel;
	unsigned char cpu;		/* load, percent (1 minute) */
	unsigned short mem_kb;		/* free memory */
	unsigned char cmd_mac[6];	/* controller: a member with a command waiting, zero if none */
};
#define GROUP_ANN_PLAIN		94	/* type, role, uplink, gen, hash, mac, uptime, name, fw, accept,
					 * flags, rssi, rate, clients, channel, cpu, memory, command MAC */
#define GROUP_ANN_LEN		(24 + GROUP_ANN_PLAIN + 16)
int group_announce_seal(const unsigned char key[32], const unsigned char gid[8], const unsigned char nonce[12],
			const struct group_announce *a, unsigned char *out);
int group_announce_open(const unsigned char key[32], const unsigned char gid[8], const unsigned char *in, int n,
			struct group_announce *a);

/* state of a member as the controller sees it: "in sync", "in sync (partial)", "paused",
 * "changed here", "error" or "waiting" */
const char *group_peer_state(const struct group_announce *p, const unsigned char ctl_hash[16], const struct group_set *ctl_set);

/* transfer: the member sends a request with a fresh nonce and its MAC, the controller the
 * sealed package and the command waiting for that member, if any */
#define GROUP_REQ_LEN		35
#define GROUP_REPLY_HDR		28
#define GROUP_CMD_NONE		0
#define GROUP_CMD_IDENTIFY	1	/* blink the LEDs for GROUP_IDENTIFY_S seconds */
#define GROUP_CMD_SYNC		2	/* the transfer itself applies the package */
#define GROUP_CMD_RESTART	3
#define GROUP_CMD_AGE_S		60	/* a command not fetched by then is dropped */
#define GROUP_IDENTIFY_S	30
void group_request(const unsigned char gid[8], const unsigned char nonce_m[16], const unsigned char mac[6],
		   unsigned char out[GROUP_REQ_LEN]);
int group_request_check(const unsigned char gid[8], const unsigned char *in, int n, unsigned char nonce_m[16],
			unsigned char mac[6]);
/* out: GROUP_REPLY_HDR + 5 + len + 16 bytes; returns that length */
int group_reply_seal(const unsigned char key[32], const unsigned char gid[8], const unsigned char nonce[12],
		     const unsigned char nonce_m[16], unsigned long gen, int cmd, const char *blob, int len,
		     unsigned char *out);
/* payload length announced by a reply header, -1 if it is not one for this group */
int group_reply_len(const unsigned char gid[8], const unsigned char *hdr);
/* opens in place; *blob points into in. 0 or -1 */
int group_reply_open(const unsigned char key[32], const unsigned char gid[8], const unsigned char nonce_m[16],
		     unsigned char *in, int n, unsigned long *gen, int *cmd, char **blob, int *len);

/* controller: commands waiting for members */
struct group_cmd {
	unsigned char mac[6];
	unsigned char cmd;		/* GROUP_CMD_*, 0 = free slot */
	long at;			/* when it was given */
};
/* the next command to hint in the announcement, after slot last (round robin), skipping
 * free and expired slots; -1 if none */
int group_cmd_pick(const struct group_cmd *t, int n, int last, long now);
/* "identify", "sync", "restart" to GROUP_CMD_*, 0 if unknown */
int group_cmd_parse(const char *s);

/* member: fetch the package? (gen and hash announced by the controller, gen and hash of
 * the package applied, a received setting changed here) */
#define GROUP_RESYNC_S		60	/* settings changed here: replaced again at most this often */
/* seconds to wait before fetching again on its own after fails failures in a row */
int group_retry_wait(int fails);
int group_should_pull(unsigned long ctl_gen, const unsigned char ctl_hash[16], unsigned long applied_gen,
		      const unsigned char applied_hash[16], int local_changed, long now, long last_pull);

/* member: minutes added to the shared daily restart (SYS_REBOOT_AT), 1-10 from the MAC, so
 * the members do not all restart in the same minute as the controller */
int group_reboot_offset(const unsigned char mac[6]);

/* the group talks only to the LAN of network 1: ip in the subnet of lan_ip/mask (all three in
 * the same byte order); nothing is while the LAN has no address (lan_ip 0) */
int group_on_lan(unsigned long ip, unsigned long lan_ip, unsigned long mask);

#ifndef GROUP_HOST_TEST
void group_start(void);		/* boot and page: starts the thread once, if a role is set */
void group_wake(void);		/* settings saved: read them again now */
void group_sync_now(void);	/* member: fetch the package at once */
int group_command(const unsigned char mac[6], int cmd);	/* controller: 0, or -1 (not a controller, table full) */
int group_reboot_minutes(void);	/* this device's offset for SYS_REBOOT_AT, 0 if none */
int group_state_json(char *buf, int size);
/* settings commit and save, one at a time (group thread and web server) */
void group_cfg_lock(void);
void group_cfg_unlock(void);
#endif

#endif
