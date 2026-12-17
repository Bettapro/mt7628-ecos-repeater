/* Group of nodes with shared settings (init/group.c; page: System > Group). */
#ifndef GROUP_H
#define GROUP_H

#define GROUP_PORT		4388	/* UDP announcements and TCP settings transfer */
#define GROUP_NET_MAX		7	/* Wi-Fi networks 1..7 */
#define GROUP_BLOB_MAX		14336	/* settings package (manifest and lines) */

/* categories of shared settings */
#define GROUP_C_WIFI		0x01	/* the chosen Wi-Fi networks */
#define GROUP_C_CLIENTS		0x02	/* client access lists, minimum signal, speed limits */
#define GROUP_C_FW		0x04	/* traffic rules */
#define GROUP_C_TIME		0x08	/* time zone, LED mode */
#define GROUP_C_ADMIN		0x10	/* admin user name and password */
#define GROUP_C_ALL		0x1f
#define GROUP_C_NETOFF		0x100	/* group_apply only: a network switched on or off (no restart) */

/* what a controller sends: categories and, for GROUP_C_WIFI, networks (bit n-1 = network n) */
struct group_set {
	unsigned cats;
	unsigned nets;
};

/* "wifi:1,3;clients;fw;time;admin", "none", or empty for the default (wifi:1;clients;fw;time).
 * 0, or -1 for a malformed text. */
int group_set_parse(const char *s, struct group_set *g);
void group_set_format(const struct group_set *g, char *out, int size);

/* settings read and written by name (CFG_str2id names); 0 / >= 0 on success */
typedef int (*group_get_fn)(const char *name, char *val, int size);
typedef int (*group_set_fn)(const char *name, const char *val);

/* the package: "#GROUP_SET=<set>" then NAME=value for every shared setting; length or -1 */
int group_build(const struct group_set *g, group_get_fn get, char *out, int size);

struct group_apply_result {
	struct group_set got;	/* the manifest of the package */
	unsigned changed;	/* GROUP_C_* of the settings that changed */
	unsigned gap;		/* shared networks left off: an earlier network is off here */
	int ignored;		/* lines outside the manifest (never applied) */
};
/* writes only the settings named by the package's manifest that differ; 0 or -1 (malformed) */
int group_apply(const char *blob, int len, group_get_fn get, group_set_fn set, struct group_apply_result *r);

/* key from the passphrase, group id from the key */
void group_key_derive(const char *pass, unsigned char key[32]);
void group_gid(const unsigned char key[32], unsigned char gid[8]);
void group_hash(const char *blob, int len, unsigned char hash[16]);

/* SYS_GROUP_GEN: "<generation>:<hash, 32 hex digits>" */
int group_gen_parse(const char *s, unsigned long *gen, unsigned char hash[16]);
void group_gen_format(unsigned long gen, const unsigned char hash[16], char *out, int size);

/* announcement (UDP broadcast, every GROUP_ANNOUNCE_S seconds) */
#define GROUP_ROLE_OFF		0
#define GROUP_ROLE_CONTROLLER	1
#define GROUP_ROLE_MEMBER	2
struct group_announce {
	unsigned char role;
	unsigned char uplink;		/* 1 cable, 2 Wi-Fi */
	unsigned long gen;
	unsigned char hash[16];		/* of the package its settings make */
	unsigned char mac[6];
	unsigned long uptime;
	char name[33];
	char fw[13];
};
#define GROUP_ANN_PLAIN		77	/* type, role, uplink, gen, hash, mac, uptime, name, fw */
#define GROUP_ANN_LEN		(24 + GROUP_ANN_PLAIN + 16)
int group_announce_seal(const unsigned char key[32], const unsigned char gid[8], const unsigned char nonce[12],
			const struct group_announce *a, unsigned char *out);
int group_announce_open(const unsigned char key[32], const unsigned char gid[8], const unsigned char *in, int n,
			struct group_announce *a);

/* transfer: the member sends a request with a fresh nonce, the controller the sealed package */
#define GROUP_REQ_LEN		29
#define GROUP_REPLY_HDR		28
void group_request(const unsigned char gid[8], const unsigned char nonce_m[16], unsigned char out[GROUP_REQ_LEN]);
int group_request_check(const unsigned char gid[8], const unsigned char *in, int n, unsigned char nonce_m[16]);
/* out: GROUP_REPLY_HDR + 4 + len + 16 bytes; returns that length */
int group_reply_seal(const unsigned char key[32], const unsigned char gid[8], const unsigned char nonce[12],
		     const unsigned char nonce_m[16], unsigned long gen, const char *blob, int len, unsigned char *out);
/* payload length announced by a reply header, -1 if it is not one for this group */
int group_reply_len(const unsigned char gid[8], const unsigned char *hdr);
/* opens in place; *blob points into in. 0 or -1 */
int group_reply_open(const unsigned char key[32], const unsigned char gid[8], const unsigned char nonce_m[16],
		     unsigned char *in, int n, unsigned long *gen, char **blob, int *len);

/* member: fetch the package? (gen and hash announced by the controller, last applied, local) */
#define GROUP_RESYNC_S		60	/* settings changed here: replaced again at most this often */
int group_should_pull(unsigned long ctl_gen, const unsigned char ctl_hash[16], unsigned long applied_gen,
		      const unsigned char local_hash[16], long now, long last_pull);

#ifndef GROUP_HOST_TEST
void group_start(void);		/* boot and page: starts the thread once, if a role is set */
void group_wake(void);		/* settings saved: read them again now */
void group_sync_now(void);	/* member: fetch the package at once */
int group_state_json(char *buf, int size);
#endif

#endif
