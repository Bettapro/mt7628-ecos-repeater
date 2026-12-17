/* Secret configuration values in the CLI (cmd_cfg.c).
 * The CLI prints with diag_printf, whose output is copied to the console log
 * (readable from the web page) and to remote syslog: Wi-Fi keys and passwords
 * must never reach it in clear. Header only, so that tools/cfg_secret_test.c
 * builds it on the host. */
#ifndef CMD_CFG_SECRET_H
#define CMD_CFG_SECRET_H

#include <stdio.h>
#include <string.h>

static int cfg_ci_has(const char *name, const char *word)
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

/* 1 if the setting called name holds a key, password or credentials */
static int cfg_name_is_secret(const char *name)
{
	static const char *const words[] = { "PSK", "PASS", "KEY", "SECRET", "TOKEN", "USERS", "WSCPIN" };
	unsigned i;

	if (!name) return 0;
	for (i = 0; i < sizeof words / sizeof words[0]; i++)
		if (cfg_ci_has(name, words[i])) return 1;
	return 0;
}

/* value as shown for a secret: "<empty>" or "<set, N chars>" */
static void cfg_mask_value(char *out, size_t size, const char *value)
{
	if (!value || !value[0])
		snprintf(out, size, "<empty>");
	else
		snprintf(out, size, "<set, %u chars>", (unsigned)strlen(value));
}

#endif /* CMD_CFG_SECRET_H */
