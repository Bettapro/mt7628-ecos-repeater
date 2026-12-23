/* Group of nodes with shared settings (init/group.c; page: Group tab, group.js). */
#ifndef GROUP_H
#define GROUP_H

#define GROUP_PORT		4388	/* UDP announcements and TCP settings transfer */
#define GROUP_NET_MAX		7	/* Wi-Fi networks 1..7 */
#define GROUP_BLOB_MAX		14336	/* settings package (manifest and lines) */

/* categories of shared settings */
#define GROUP_C_WIFI		0x01	/* the chosen Wi-Fi networks, with their VLAN */
#define GROUP_C_CLIENTS		0x02	/* devices list (names, fixed addresses, access), minimum signal, speed limits */
#define GROUP_C_FW		0x04	/* traffic rules */
#define GROUP_C_TIME		0x08	/* time zone, LEDs and buttons */
#define GROUP_C_ADMIN		0x10	/* admin user name and password */
/* 0x20 was the DHCP reservations (3.6.16): now part of GROUP_C_CLIENTS, the bit is not reused */
#define GROUP_C_MAINT		0x40	/* remote syslog, uplink watchdog, Telnet switch, daily restart */
#define GROUP_C_ALL		0x5f
/* what a member accepts with no choice saved: everything but the admin credentials and
 * the maintenance settings (Telnet, remote syslog, restarts), which a member opts in to */
#define GROUP_C_DEFAULT_ACCEPT	(GROUP_C_ALL & ~(GROUP_C_ADMIN | GROUP_C_MAINT))
#define GROUP_C_NETOFF		0x100	/* group_apply only: a network switched on or off (no restart) */
#define GROUP_C_UPLINK		0x200	/* group_apply only: the uplink followed a shared network */
#define GROUP_C_NOWAIT		0x400	/* group_apply only: a Wi-Fi change the member's restart cannot wait for */

/* what a controller sends, or what a member accepts: categories and, for GROUP_C_WIFI,
 * networks (bit n-1 = network n) */
struct group_set {
	unsigned cats;
	unsigned nets;
};

/* "wifi:1,3;clients;fw;time;admin;maint", "none", or empty for the default
 * (wifi:1;clients;fw;time). 0, or -1 for a malformed text. */
int group_set_parse(const char *s, struct group_set *g);
void group_set_format(const struct group_set *g, char *out, int size);
/* SYS_GROUP_ACCEPT: like group_set_parse, but empty accepts GROUP_C_DEFAULT_ACCEPT (every
 * network) */
int group_accept_parse(const char *s, struct group_set *g);
/* SYS_GROUP_RESTART, a member's own setting: when it restarts for Wi-Fi changes from the
 * group. Empty, "0" and anything unknown mean at once */
#define GROUP_RESTART_NOW	0
#define GROUP_RESTART_SCHEDULED	1	/* with the daily restart, SYS_REBOOT_AT */
#define GROUP_RESTART_MANUAL	2
int group_restart_when(const char *s);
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

/* Group key (protocol "LVG3"): PBKDF2-HMAC-SHA256 of the passphrase, with the salt
 * "lvwr-group-v3" followed by the group's 16 random salt bytes, GROUP_KDF_ITER iterations,
 * 32 bytes. The group id is the first 8 bytes of HMAC-SHA256(key, "lvwr-group-v3 gid"), so a
 * guessed passphrase costs a whole derivation to check. The salt is public (in every
 * announcement): it keeps groups apart, it does not slow down an attack on one group. */
#define GROUP_SALT_LEN		16
#define GROUP_KDF_ITER		40000	/* part of the protocol version: every node uses the same; measured on the device, 20000 iterations take about 0.52 s, so 40000 take about 1 s */
#define GROUP_PASS_MIN		12	/* passphrase: printable ASCII, GROUP_PASS_MIN..GROUP_PASS_MAX characters */
#define GROUP_PASS_MAX		63
#define GROUP_JOIN_S		60	/* member: how long a new passphrase is kept to find the group's salt */
#define GROUP_JOIN_MAX		8	/* groups (salt and id pairs) tried in one search */
#define GROUP_JSON_MAX		6144	/* group_state_json: 8 devices with 32-byte names, worst case, and the state */
void group_key_derive_n(const char *pass, const unsigned char salt[GROUP_SALT_LEN], unsigned iterations,
			unsigned char key[32]);
void group_key_derive(const char *pass, const unsigned char salt[GROUP_SALT_LEN], unsigned char key[32]);
void group_gid(const unsigned char key[32], unsigned char gid[8]);
int group_pass_ok(const char *pass);	/* 1 if the passphrase has the right length and characters */
void group_hash(const char *blob, int len, unsigned char hash[16]);

/* member searching for its group: the (salt, id) pairs heard, each tried once */
struct group_join {
	unsigned char salt[GROUP_SALT_LEN];
	unsigned char gid[8];
	unsigned char done;		/* derived and compared */
	unsigned char heard;		/* announcements heard from this pair, at most 255 */
};
#define GROUP_JOIN_NEW		1
#define GROUP_JOIN_KNOWN	0
#define GROUP_JOIN_FULL		-1
/* adds the pair to t (*n used of GROUP_JOIN_MAX): NEW, KNOWN (already there, heard once more)
 * or FULL. With the table full of pairs not tried yet, a new one is FULL; if some pair was
 * already tried, the oldest of those makes room (NEW), so a flood of invented groups cannot
 * keep the real one out for ever: the real controller announces every 10 s. */
int group_join_offer(struct group_join *t, int *n, const unsigned char salt[GROUP_SALT_LEN], const unsigned char gid[8]);
/* the pair to try next: not tried yet, heard most often (the first of those), or -1 */
int group_join_next(const struct group_join *t, int n);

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
/* "LVG3" | group id (8) | salt (16) | nonce (12) | sealed(GROUP_ANN_PLAIN) + tag (16); the
 * associated data is the first 28 bytes (magic, id, salt) */
#define GROUP_ANN_HDR		40
#define GROUP_ANN_LEN		(GROUP_ANN_HDR + GROUP_ANN_PLAIN + 16)
#define GROUP_ANN_V2_LEN	134	/* an "LVG2" announcement (firmware before the LVG3 protocol) */
int group_announce_seal(const unsigned char key[32], const unsigned char gid[8], const unsigned char salt[GROUP_SALT_LEN],
			const unsigned char nonce[12], const struct group_announce *a, unsigned char *out);
/* the id and salt of an LVG3 announcement, 0, or -1 if it is not one (magic, length) */
int group_announce_head(const unsigned char *in, int n, unsigned char gid[8], unsigned char salt[GROUP_SALT_LEN]);
/* opens an announcement of the group with this key, id and salt; 0 or -1 */
int group_announce_open(const unsigned char key[32], const unsigned char gid[8], const unsigned char salt[GROUP_SALT_LEN],
			const unsigned char *in, int n, struct group_announce *a);
/* an LVG2 announcement: the old protocol, which is not spoken any more (nothing else is said of it) */
int group_is_v2_announce(const unsigned char *in, int n);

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

/* member: a pulled configuration whose save failed */
#define GROUP_SAVE_TRIES	5	/* retries, after 30, 60, 120, 240 and 480 s */
#define GROUP_SAVE_NONE		0
#define GROUP_SAVE_TRY		1
#define GROUP_SAVE_DONE		2
struct group_save_retry {
	int pending, tries;
	long at;		/* uptime (s) of the next retry */
};
int group_save_wait(int tries);
void group_save_failed(struct group_save_retry *r, long now);
int group_save_step(struct group_save_retry *r, long now, int unsaved, int busy);
int group_still_member(const char *role, const char *key_hex, const unsigned char key[32]);
int group_should_pull(unsigned long ctl_gen, const unsigned char ctl_hash[16], unsigned long applied_gen,
		      const unsigned char applied_hash[16], int local_changed, long now, long last_pull);

/* member: minutes added to the shared daily restart (SYS_REBOOT_AT), 1-10 from the MAC, so
 * the members do not all restart in the same minute as the controller */
int group_reboot_offset(const unsigned char mac[6]);

/* the group talks only to the LAN of network 1: ip in the subnet of lan_ip/mask (all three in
 * the same byte order); nothing is while the LAN has no address (lan_ip 0) */
int group_on_lan(unsigned long ip, unsigned long lan_ip, unsigned long mask);
/* the name of a device for logs and messages (made safe), its MAC when it has none */
void group_label(const char *name, const unsigned char mac[6], char *out, int size);
/* for a log line that has to tell devices apart: "name (MAC)", else the MAC */
#define GROUP_LOG_LABEL	54
void group_log_label(const char *name, const unsigned char mac[6], char *out, int size);
/* a controller may announce and serve: nothing being applied, nothing left unsaved */
int group_publish_ok(int busy, int unsaved);
/* 1 if the controller serves a transfer request: the address announced (peer_seen, 0 if
 * not) within age seconds, and the last request from it (last, 0 if none) at least gap
 * seconds ago */
int group_serve_ok(long now, long peer_seen, long age, long last, long gap);
/* 1 if the result of a passphrase search (NOMATCH, NOGROUP) is old enough to be cleared */
int group_join_res_stale(long now, long at, long limit);

/* controller: the restart after a change of a shared name, password or security waits for the
 * active members with a Wi-Fi uplink, at most this long */
#define GROUP_REBOOT_WAIT_S	30

#ifndef GROUP_HOST_TEST
void group_start(void);		/* boot and page: starts the thread once, if a role is set */
void group_wake(void);		/* settings saved: read them again now */
/* a passphrase to use now (CGI_group_apply, after the role is saved): the group thread
 * derives the key from it (controller) or looks for the group it opens (member), then
 * wipes its copy; nothing is kept for more than GROUP_JOIN_S seconds */
void group_set_pass(const char *pass);
void group_sync_now(void);	/* member: fetch the package at once */
int group_command(const unsigned char mac[6], int cmd);	/* controller: 0, or -1 (not a controller, table full) */
void group_reboot(void);	/* restart for a saved change, after that wait */
int group_wait_left(void);	/* seconds it still waits, 0: none */
unsigned group_shared_nets(void);
int group_reboot_minutes(void);	/* this device's offset for SYS_REBOOT_AT, 0 if none */
int group_state_json(char *buf, int size);
int group_restart_pending(void);	/* member: 1 while Wi-Fi changes wait for a restart */
void group_restart_if_pending(void);	/* networks were switched on or off: restart if changes wait */
/* settings commit and save, one at a time (group thread and web server) */
void group_cfg_lock(void);
void group_cfg_unlock(void);
#endif

#endif
