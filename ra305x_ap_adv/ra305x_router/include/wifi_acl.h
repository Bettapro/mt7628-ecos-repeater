/* Wi-Fi access lists (init/wifi_acl.c): blocked devices, allowed devices, and the networks
 * open only to the allowed devices. Built for the host too (tools/wifi_acl_test.c,
 * -DWIFI_ACL_HOST_TEST). */
#ifndef WIFI_ACL_H
#define WIFI_ACL_H

#define ACL_MAX		32	/* devices per list (the driver takes 63 per network) */
#define ACL_NAME_MAX	16	/* bytes of a device name */
#define ACL_KEYS	5	/* settings keys per list: 7 entries of the longest form fit in each */
#define ACL_KEY_LEN	255	/* characters one key holds */
#define ACL_NETS	7	/* Wi-Fi networks 1-7 */

enum { ACL_BLOCKED, ACL_ALLOWED };

struct acl_ent {
	unsigned char mac[6];
	char name[ACL_NAME_MAX + 1];
};

int acl_mac_parse(const char *s, unsigned char mac[6]);	/* "aa:bb:cc:dd:ee:ff", any case: 0, else -1 */
void acl_mac_format(const unsigned char mac[6], char out[18]);	/* lower case */
int acl_name_check(const char *s);	/* 0 if fine as a name: up to 16 bytes, no control characters, ';' or '=' */
/* "mac[=name];..." appended to e (n entries already there, at most max); invalid entries
 * and addresses already present are skipped. Returns the new count. */
int acl_parse(const char *s, struct acl_ent *e, int n, int max);
/* the entries in order over nkeys strings of at most ACL_KEY_LEN characters (unused keys
 * empty): 0, or -1 if they do not fit */
int acl_format(const struct acl_ent *e, int n, char out[][ACL_KEY_LEN + 1], int nkeys);
int acl_find(const struct acl_ent *e, int n, const unsigned char mac[6]);	/* index, or -1 */
int acl_remove(struct acl_ent *e, int n, const unsigned char mac[6]);	/* new count */
unsigned int acl_nets_parse(const char *s);	/* "2,3" -> bit n-1 for each network 1-7; junk is ignored */
int acl_nets_check(const char *s);	/* 0 if s is empty or networks 1-7 separated by commas, each once */
void acl_nets_format(unsigned int nets, char *out);	/* bits -> "2,3" (at most 14 bytes) */
/* would the networks in nets (open only to the allowed devices) shut out everyone, or the
 * device the page is used from (on network req_net, 0 = not a Wi-Fi client of this device;
 * address req_mac)? 0 fine, else -1 and the reason in msg */
int acl_lockout(unsigned int nets, const struct acl_ent *allowed, int n, int req_net, const unsigned char req_mac[6], char *msg, int len);

/* settings */
int acl_load(int list, struct acl_ent *e);	/* ACL_MAX entries room; returns the count */
int acl_save(int list, const struct acl_ent *e, int n);	/* 0, or -1 (does not fit or not saved) */
unsigned int acl_allow_nets(void);	/* networks open only to the allowed devices (bits) */

#endif
