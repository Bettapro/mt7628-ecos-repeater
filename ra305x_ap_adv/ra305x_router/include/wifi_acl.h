/* Devices list (init/wifi_acl.c): one entry per device (MAC) with an optional name, fixed
 * IP address, Wi-Fi access (default, allowed, blocked) and the networks the access applies
 * to; and the networks open only to the allowed devices. Built for the host too
 * (tools/wifi_acl_test.c, -DWIFI_ACL_HOST_TEST). */
#ifndef WIFI_ACL_H
#define WIFI_ACL_H

/* THE limit of the devices list: everything below is derived from it (keys, checks, page, group, tests).
 * To change it, change only this number; the build then tells what is missing (see dev_keys_enough). */
#define DEV_MAX		48	/* devices in the list, guaranteed even when every entry is full */
#define ACL_KEY_LEN	255	/* characters one key holds */
#define ACL_NAME_MAX	16	/* bytes of a device name */
#define ACL_NETS	7	/* Wi-Fi networks 1-7 */

/* the longest entry in the settings: "mac12|name|ip|access|nets" = 12 + 1 + ACL_NAME_MAX + 1 + 15 (255.255.255.255)
 * + 1 + 1 (A or B) + 1 + ACL_NETS = 55 characters; the ';' between two entries makes it 56 */
#define DEV_ENTRY_LEN	(12 + 1 + ACL_NAME_MAX + 1 + 15 + 1 + 1 + 1 + ACL_NETS)
#define DEV_PER_KEY	((ACL_KEY_LEN + 1) / (DEV_ENTRY_LEN + 1))	/* full entries one key holds: 4 */
#define DEV_KEYS_NEED	((DEV_MAX + DEV_PER_KEY - 1) / DEV_PER_KEY)	/* keys DEV_MAX full entries need: 12 */
/* settings keys that hold the list (CFG_SYS_DEV1..12): written out because the CFG_SYS_ indexes are not generated.
 * Raising DEV_MAX needs more keys in cfg_id.h, cfg/cfg_data.c, profile.txt, dev_ids[] (wifi_acl.c) and grp_clients[] (group.c) */
#define DEV_KEYS	12
/* build fails here when DEV_MAX full entries do not fit in DEV_KEYS keys */
typedef char dev_keys_enough[(DEV_KEYS >= DEV_KEYS_NEED) ? 1 : -1];

/* access of a device on the networks of the entry */
enum { DEV_DEFAULT, DEV_ALLOW, DEV_BLOCK };

/* all members are bytes: no alignment needs */
struct dev_ent {
	unsigned char mac[6];
	unsigned char ip[4];	/* fixed address, all zero = none */
	unsigned char access;	/* DEV_DEFAULT, DEV_ALLOW, DEV_BLOCK */
	unsigned char nets;	/* bit n-1 = network n; 0 = every network */
	char name[ACL_NAME_MAX + 1];
};

/* a fixed address as the DHCP servers use it */
struct dev_fix {
	unsigned char mac[6];
	unsigned char ip[4];
};

int acl_mac_parse(const char *s, unsigned char mac[6]);	/* "aa:bb:cc:dd:ee:ff", any case: 0, else -1 */
void acl_mac_format(const unsigned char mac[6], char out[18]);	/* lower case */
int acl_name_check(const char *s);	/* 0 if fine as a name: up to 16 bytes, no control characters, ';' '|' or '=' */
unsigned int acl_nets_parse(const char *s);	/* "2,3" -> bit n-1 for each network 1-7; junk is ignored */
int acl_nets_check(const char *s);	/* 0 if s is empty or networks 1-7 separated by commas, each once */
void acl_nets_format(unsigned int nets, char *out);	/* bits -> "2,3" (at most 14 bytes) */

int dev_ip_parse(const char *s, unsigned char ip[4]);	/* "a.b.c.d" (strict): 0, else -1 */
int dev_ip_valid(const unsigned char ip[4]);	/* a usable device address: first byte 1-223, not 127 */
void dev_ip_format(const unsigned char ip[4], char out[16]);
int dev_empty(const struct dev_ent *e);	/* 1 if the entry has no name, address or access: not kept */
int dev_find(const struct dev_ent *e, int n, const unsigned char mac[6]);	/* index, or -1 */
int dev_remove(struct dev_ent *e, int n, const unsigned char mac[6]);	/* new count */

/* settings text "aabbccddeeff|name|a.b.c.d|X|nets;..." (X: empty, A allow, B block; nets: digits
 * 1-7): appended to e (n entries already there, at most max). Entries that do not parse are
 * skipped, a repeated MAC is skipped, a repeated address is dropped from the later entry (which
 * stays if it keeps a name or access). Returns the new count. */
int dev_cfg_parse(const char *s, struct dev_ent *e, int n, int max);
/* the entries in order over nkeys strings of at most ACL_KEY_LEN characters (unused keys
 * empty); an entry is never split between two keys. 0, or -1 if they do not fit */
int dev_cfg_format(const struct dev_ent *e, int n, char out[][ACL_KEY_LEN + 1], int nkeys);

/* the page's text "aa:bb:cc:dd:ee:ff|name|a.b.c.d|default|allow|block|1,3;...": all validated
 * at once. Returns the count (entries with nothing set are dropped), or -1 and the reason in
 * err (it names the first bad entry by its address). */
int dev_api_parse(const char *s, struct dev_ent *e, int max, char *err, int len);
/* one change of a device, merged into its entry (created when missing): op is allow, block,
 * default, name (name "" clears it), fixip (ip "" clears it) or remove. Returns the new
 * count, or -1 and the reason in err. */
int dev_op(struct dev_ent *e, int n, int max, const char *op, const unsigned char mac[6], const char *name, const char *ip, char *err, int len);

/* the ACL of Wi-Fi network net (1-7) for the driver: the MACs of the entries that apply to it,
 * the allowed ones on a network in allow_nets (policy 1), else the blocked ones (policy 2, or 0
 * when there are none). Returns the number of MACs (macs has room for n). */
int dev_acl_build(const struct dev_ent *e, int n, int net, unsigned int allow_nets, unsigned char (*macs)[6], int *policy);
/* would nets (open only to the allowed devices) shut out everyone on one of them, or the device
 * the page is used from (on network req_net, 0 = not a Wi-Fi client of this device; address
 * req_mac), or would the list block that device on the network it is on? 0 fine, else -1 and
 * the reason in msg */
int acl_lockout(unsigned int nets, const struct dev_ent *e, int n, int req_net, const unsigned char req_mac[6], char *msg, int len);

/* fixed addresses for the DHCP servers: the entries of s that have one, appended to f (at most max) */
int dev_fix_parse(const char *s, struct dev_fix *f, int n, int max);
/* the address of mac inside the network net/mask (all 4 bytes, network order): not its network or
 * broadcast address. 1 and ip, or 0 */
int dev_fix_find(const struct dev_fix *f, int n, const unsigned char mac[6], const unsigned char net[4], const unsigned char mask[4], unsigned char ip[4]);
/* 1 if ip is fixed for a device other than mac */
int dev_fix_other(const struct dev_fix *f, int n, const unsigned char ip[4], const unsigned char mac[6]);

/* settings */
int dev_load(struct dev_ent *e);	/* room for DEV_MAX entries; returns the count */
void dev_keys_get(char out[][ACL_KEY_LEN + 1]);	/* the SYS_DEV keys as they are now (DEV_KEYS strings) */
void dev_keys_set(char in[][ACL_KEY_LEN + 1]);	/* puts them back */
int dev_save(const struct dev_ent *e, int n);	/* 0, -1 (does not fit in the keys) or -2 (not saved) */
int dev_fix_load(struct dev_fix *f, int max);	/* returns the count */
unsigned int acl_allow_nets(void);	/* networks open only to the allowed devices (bits) */

/* minimum signal per Wi-Fi network (SYS_RSSI_NET "v1;v2;...;v7", 0 or empty field = off).
 * The dBm for network net (1-7) from the list; an empty list means "use the older global value"
 * (global, SYS_RSSI_MIN) for every network. 0 (off) when the value is outside -95..-50. */
int rssi_net_get(const char *list, const char *global, int net);
/* checks the page's list (exactly ACL_NETS fields, each 0 or -90..-60) and writes it to out
 * (room for ACL_NETS * 4 + 1) in the stored form. 0 or -1 */
int rssi_net_parse(const char *in, char *out, int len);
/* the stored list with only network net (1-7) set to value (0 or -90..-60); the other networks keep
 * their value (rssi_net_get, so an empty list starts from global). out has room for ACL_NETS * 4 + 1. 0 or -1 */
int rssi_net_set(const char *list, const char *global, int net, int value, char *out, int len);

#endif
