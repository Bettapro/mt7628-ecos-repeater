/* Secret configuration values in the CLI (cmd_cfg.c).
 * The CLI prints with diag_printf, whose output is copied to the console log
 * (readable from the web page) and to remote syslog: Wi-Fi keys and passwords
 * must never reach it in clear. Header only, so that tools/cfg_secret_test.c
 * builds it on the host. */
#ifndef CMD_CFG_SECRET_H
#define CMD_CFG_SECRET_H

#include <stdio.h>
#include <string.h>

static inline int cfg_ci_has(const char *name, const char *word)
{
	size_t n = strlen(word);
	const char *p;

	for (p = name; *p; p++) {
		size_t i;
		for (i = 0; i < n; i++) {
			char c = p[i];
			if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
			if (c != word[i]) break;
		}
		if (i == n) return 1;
	}
	return 0;
}

/* 1 if a and b are the same name, ignoring the case */
static inline int cfg_ci_eq(const char *a, const char *b)
{
	for (; *a && *b; a++, b++) {
		char x = *a, y = *b;
		if (x >= 'a' && x <= 'z') x = (char)(x - 'a' + 'A');
		if (y >= 'a' && y <= 'z') y = (char)(y - 'a' + 'A');
		if (x != y) return 0;
	}
	return *a == *b;
}

/* 1 if name is word, optionally followed by digits only (an indexed item: DDNS_SET2, DDNS_SET.2) */
static inline int cfg_ci_item(const char *name, const char *word)
{
	size_t n = strlen(word), i;
	char head[48];

	if (strlen(name) < n || n >= sizeof head) return 0;
	for (i = n + (name[n] == '.'); name[i]; i++)
		if (name[i] < '0' || name[i] > '9') return 0;
	memcpy(head, name, n);
	head[n] = 0;
	return cfg_ci_eq(head, word);
}

/* 1 if the setting called name holds a key, password or credentials.
 * The words PSK, PASS, KEY ... are in the names of the settings that hold a secret, but also in
 * some that hold only a number or a type (WLN_WEP_KEYMODE, LAN_DHCPD_PASS_WDN, rekey times ...):
 * those are listed in plain, so a masked value always means a secret and a number is readable. */
static inline int cfg_name_is_secret(const char *name)
{
	static const char *const words[] = { "PSK", "PASS", "KEY", "SECRET", "TOKEN", "USERS", "WSCPIN" };
	/* hold a mode, type, index, length or time, never a key */
	static const char *const plain[] = {
		"WLN_WEP_KEYMODE", "WLN_WEP_KEYSET", "LAN_DHCPD_PASS_WDN", "POE_PASSWDALG",
		"WLN_WPA_REKEYTIME", "WLN_WPA_REKEYTYPE", "WLN_RekeyInterval", "WLN_RekeyMethod",
		"WLN_KeyType", "WLN_Key1Type", "WLN_Key2Type", "WLN_Key3Type", "WLN_Key4Type",
		"WLN_ApCliKey1Type", "WLN_ApCliKey2Type", "WLN_ApCliKey3Type", "WLN_ApCliKey4Type",
		"WLN_WapiKeyType", "WLN_WapiPskType", "WLN_DefaultKeyID", "WLN_ApCliDefaultKeyID",
		"WLN_WdsDefaultKeyID", "WLN_WepKeyLen", "WLN_WscKeyMGMT"
	};
	/* secret without one of the words in the name: the DDNS accounts (user and password in the
	 * line) and the random seed the keys are derived from */
	static const char *const extra[] = { "DDNS_SET", "SYS_RND_SEED" };
	unsigned i;

	if (!name) return 0;
	for (i = 0; i < sizeof plain / sizeof plain[0]; i++)
		if (cfg_ci_eq(name, plain[i])) return 0;
	for (i = 0; i < sizeof extra / sizeof extra[0]; i++)
		if (cfg_ci_item(name, extra[i])) return 1;
	for (i = 0; i < sizeof words / sizeof words[0]; i++)
		if (cfg_ci_has(name, words[i])) return 1;
	return 0;
}

/* 1 if a command line (a startup script line, "set WLN_WPAPSK1 abc", "iwpriv ra0 set WPAPSK=abc")
 * may carry a secret: it names a secret setting or has one of the words. Such a line is not
 * written to the log. */
static inline int cfg_line_has_secret(const char *line)
{
	static const char *const words[] = { "PSK", "PASS", "KEY", "SECRET", "TOKEN", "USERS", "WSCPIN" };
	unsigned i;

	if (!line) return 0;
	for (i = 0; i < sizeof words / sizeof words[0]; i++)
		if (cfg_ci_has(line, words[i])) return 1;
	return 0;
}

/* value as shown for a secret: "<empty>" or "<set, N chars>" */
static inline void cfg_mask_value(char *out, size_t size, const char *value)
{
	if (!value || !value[0])
		snprintf(out, size, "<empty>");
	else
		snprintf(out, size, "<set, %u chars>", (unsigned)strlen(value));
}

/* Copy the multi-line text src (the answer of "iwpriv <if> show ...") to dst, replacing with ****
 * the value of every line that names a key or passphrase (cfg_line_has_secret): the text after the
 * first '=' or ':' (and its blanks), or the whole line if it has neither. The other lines are
 * copied as they are. dst is always terminated; the copy stops if it is full. */
static inline void cfg_mask_secret_lines(char *dst, size_t size, const char *src)
{
	size_t o = 0;

	if (!dst || size == 0) return;
	while (src && *src && o + 1 < size) {
		const char *e = strchr(src, '\n');
		size_t len = e ? (size_t)(e - src) : strlen(src);
		char line[256];
		size_t k, keep = len;
		int masked = 0;

		if (len < sizeof line) {
			memcpy(line, src, len);
			line[len] = 0;
			if (cfg_line_has_secret(line)) {
				masked = 1;
				keep = 0;
				for (k = 0; k < len; k++)
					if (line[k] == '=' || line[k] == ':') {
						keep = k + 1;
						while (keep < len && line[keep] == ' ') keep++;
						break;
					}
			}
		} else {
			masked = 1;	/* too long to inspect: do not print it */
			keep = 0;
		}
		for (k = 0; k < keep && o + 1 < size; k++) dst[o++] = src[k];
		if (masked)
			for (k = 0; k < 4 && o + 1 < size; k++) dst[o++] = '*';
		/* a CR before the line end stays after the mask */
		if (masked && len > 0 && src[len - 1] == '\r' && o + 1 < size) dst[o++] = '\r';
		if (e && o + 1 < size) dst[o++] = '\n';
		src = e ? e + 1 : NULL;
	}
	dst[o] = 0;
}

#endif /* CMD_CFG_SECRET_H */
