/* Devices list (init/wifi_acl.c): one entry per device (MAC) with an optional name and, for each
 * Wi-Fi network 1-7, its access (default, allowed, blocked) and a fixed address; and the networks
 * open only to the allowed devices. Built for the host too
 * (tools/wifi_acl_test.c, -DWIFI_ACL_HOST_TEST). */
#ifndef WIFI_ACL_H
#define WIFI_ACL_H

/* The limits of the devices list: keys, checks, page, group and tests are derived from them.
 * The build tells what is missing when they change (see dev_keys_enough). */
#define DEV_MAX		96	/* devices in the list, while the keys have room */
#define DEV_FULL	48	/* devices guaranteed even when every entry is full (networks up to /16) */
#define ACL_KEY_LEN	255	/* characters one key holds */
#define ACL_NAME_MAX	16	/* bytes of a device name */
#define ACL_NETS	7	/* Wi-Fi networks 1-7 */

/* The longest entry "mac12|name|tokens": 12 + 1 + ACL_NAME_MAX + 1 + one token per network. A token is
 * a letter (A, B, D), the network digit and the host number: up to 5 digits with prefixes /16-/30
 * (DEV_ENTRY_LEN), up to 8 with /8 (DEV_ENTRY_LONG, then fewer devices fit). The ';' between two
 * entries adds one character. */
#define DEV_ENTRY_LEN	(12 + 1 + ACL_NAME_MAX + 1 + ACL_NETS * 7)
#define DEV_ENTRY_LONG	(12 + 1 + ACL_NAME_MAX + 1 + ACL_NETS * 10)
#define DEV_PER_KEY	((ACL_KEY_LEN + 1) / (DEV_ENTRY_LEN + 1))	/* full entries one key holds: 3 */
#define DEV_KEYS_NEED	((DEV_FULL + DEV_PER_KEY - 1) / DEV_PER_KEY)	/* keys DEV_FULL full entries need: 16 */
/* settings keys that hold the list (CFG_SYS_DEV1..16): written out because the CFG_SYS_ indexes are not generated.
 * More keys are added in cfg_id.h, cfg/cfg_data.c, profile.txt, dev_ids[] (wifi_acl.c) and grp_clients[] (group.c) */
#define DEV_KEYS	16
/* build fails here when DEV_FULL full entries do not fit in DEV_KEYS keys */
typedef char dev_keys_enough[(DEV_KEYS >= DEV_KEYS_NEED) ? 1 : -1];

/* allowed, and as many blocked, devices the Wi-Fi driver takes for one network (it silently
 * refuses the 64th ACLAddEntry) */
#define DEV_ACL_MAX	63
#define DEV_HOST_MAX	0xfffffeu	/* the last host number of a /8 */

/* access of a device on one network */
enum { DEV_DEFAULT, DEV_ALLOW, DEV_BLOCK };

/* result of dev_host_addr */
enum { DEV_ADDR_OK, DEV_ADDR_NONAT, DEV_ADDR_OUT };

struct dev_ent {
	unsigned char mac[6];
	unsigned char allow;	/* bit n-1: allowed on network n */
	unsigned char block;	/* bit n-1: blocked on network n (never both) */
	unsigned char lost[4];	/* address of an old entry that is in no NAT network: not saved */
	char name[ACL_NAME_MAX + 1];
	unsigned int host[ACL_NETS];	/* fixed address of network n: its offset in the subnet, 0 = none */
};

/* the subnets the unit hands out addresses in; addresses are numbers (a.b.c.d = 0xaabbccdd) */
struct dev_net {
	unsigned int ip;	/* the unit's address in the network */
	unsigned int mask;	/* 0: the network has no NAT addresses here */
};
struct dev_nets {
	struct dev_net n[ACL_NETS];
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

/* the NAT networks of the settings */
void dev_nets_load(struct dev_nets *nets);
/* the address of host number host in network net (1-7): DEV_ADDR_OK and ip, DEV_ADDR_NONAT, or
 * DEV_ADDR_OUT (outside the subnet, or its network, broadcast or unit address) */
int dev_host_addr(const struct dev_nets *nets, int net, unsigned int host, unsigned char ip[4]);
/* the network (1-7) and host number of a usable address: 0, or -1 if it is in no NAT network */
int dev_addr_host(const struct dev_nets *nets, const unsigned char ip[4], int *net, unsigned int *host);

/* settings text "aabbccddeeff|name|tokens;...": a token is A (allow), B (block) or D (default), the
 * network digit and optionally the host number; digit 0 (no host number) stands for every network
 * no other token names. Appended to e (n entries already there, at most max). Entries that do not
 * parse are skipped, a repeated MAC is skipped, a host number repeated in a network is dropped from
 * the later entry. Entries "mac12|name|a.b.c.d|X|nets" are converted with nets. Returns the new count. */
int dev_cfg_parse(const char *s, struct dev_ent *e, int n, int max, const struct dev_nets *nets);
/* the entries in order over nkeys strings of at most ACL_KEY_LEN characters (unused keys
 * empty); an entry is never split between two keys. 0, or -1 if they do not fit */
int dev_cfg_format(const struct dev_ent *e, int n, char out[][ACL_KEY_LEN + 1], int nkeys);
/* percentage of the DEV_KEYS keys the list takes (above 100: it does not fit) */
int dev_space(const struct dev_ent *e, int n);

/* the page's text "aa:bb:cc:dd:ee:ff|name|access|addresses;...": access is default, allow, block
 * (every network) or one letter A, B or D for each network 1-7; addresses is "n=a.b.c.d" items
 * separated by commas, "n=*" keeps the stored host number of network n (cur, ncur entries).
 * All validated at once. Returns the count (entries with nothing set are dropped), or -1 and the
 * reason in err (it names the first bad entry by its address). */
int dev_api_parse(const char *s, struct dev_ent *e, int max, const struct dev_nets *nets, const struct dev_ent *cur, int ncur, char *err, int len);
/* one change of a device, merged into its entry (created when missing): op is allow, block,
 * default, access (arg = 7 letters), name (name "" clears it), fixip (arg = address; "" clears
 * that of network net only, or every address without net) or remove. allow, block and default with
 * net (the client's network, 0 unknown) change every network when the entry is alike on all of
 * them, else only net; without it the networks the entry has an access on (all when none), refused
 * when it has both allowed and blocked ones. Returns the new count, or -1 and the reason in err. */
int dev_op(struct dev_ent *e, int n, int max, const struct dev_nets *nets, const char *op, const unsigned char mac[6], const char *name, const char *arg, int net, char *err, int len);

/* the ACL of Wi-Fi network net (1-7) for the driver: the MACs of the entries that apply to it,
 * the allowed ones on a network in allow_nets (policy 1), else the blocked ones (policy 2, or 0
 * when there are none). Returns the number of MACs (macs has room for n, or is NULL to count). */
int dev_acl_build(const struct dev_ent *e, int n, int net, unsigned int allow_nets, unsigned char (*macs)[6], int *policy);
/* would a network get more than DEV_ACL_MAX allowed or blocked devices, would nets (open only to the
 * allowed devices) shut out everyone on one of them, or the device
 * the page is used from (on network req_net, 0 = not a Wi-Fi client of this device; address
 * req_mac), or would the list block that device on the network it is on? 0 fine, else -1 and
 * the reason in msg */
int acl_lockout(unsigned int nets, const struct dev_ent *e, int n, int req_net, const unsigned char req_mac[6], char *msg, int len);

/* fixed addresses of network net (1-7) for its DHCP server: the entries of s that have one inside
 * the subnet of nets, appended to f (at most max) */
int dev_fix_parse(const char *s, struct dev_fix *f, int n, int max, int net, const struct dev_nets *nets);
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
/* network net (1-7) served at address ip with mask (4 bytes each, network order); returns the count */
int dev_fix_load(struct dev_fix *f, int max, int net, const unsigned char ip[4], const unsigned char mask[4]);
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
