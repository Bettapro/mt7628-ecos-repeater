/****************************************************************************
 * Ralink Tech Inc.
 * Taiwan, R.O.C.
 *
 * (c) Copyright 2002, Ralink Technology, Inc.
 *
 * All rights reserved. Ralink's source code is an unpublished work and the
 * use of a copyright notice does not imply otherwise. This source code
 * contains confidential trade secret material of Ralink Tech. Any attemp
 * or participation in deciphering, decoding, reverse engineering or in any
 * way altering the source code is stricitly prohibited, unless the prior
 * written consent of Ralink Technology, Inc. is obtained.
 ***************************************************************************

    Module Name:
	http_mime.h

    Abstract:

    Revision History:
    Who         When            What
    --------    ----------      ------------------------------------------
*/

#ifndef HTTP_MIME_H
#define HTTP_MIME_H

/* Pure code (libc only, no eCos): tools/httpd_mime_test.c includes this file on the host.
 * The caller includes <string.h> (with strcasecmp: <strings.h> on the host)
 * and <stdio.h> first. */

static const struct {
		char* ext;
		char* type;
} mime_table[] = {
	{ ".html", "text/html; charset=%s" },
	{ ".htm", "text/html; charset=%s" },
	{ ".asp", "text/plain; charset=%s" },
	{ ".txt", "text/plain; charset=%s" },
	{ ".css", "text/css" },
	{ ".xml", "text/xml" },
	{ ".gif", "image/gif" },
	{ ".jpg", "image/jpeg" },
	{ ".jpeg", "image/jpeg" },
	{ ".js", "text/javascript" },
	{ ".json", "application/json" },
	{ ".png", "image/png" },
	{ ".ico", "image/x-icon" },
	{ ".svg", "image/svg+xml" },
//	{ ".bin", "application/octet-stream" },
	{ ".bin", "application/x-unknown" },
};

/* Table type of a file name, from its extension (case-insensitive); the table types with
 * "%s" take the charset. An unknown extension is text/plain. */
static char *get_mime_type( char *name )
{
	int fl = strlen( name );
	int i;

	for ( i = 0; i < sizeof(mime_table) / sizeof(*mime_table); ++i ) {
		int el = strlen( mime_table[i].ext );

		if ( fl >= el && strcasecmp( &(name[fl - el]), mime_table[i].ext ) == 0 )
			return mime_table[i].type;
	}

	return "text/plain; charset=%s";
}

/* Pages whose answer is JSON (the CGIs of the web interface): the table above knows only
 * the extension, and these are all ".html" */
static int is_json_page( const char *name )
{
	static const char *const json_pages[] = {
		"device_state.html", "wifi_state.html", "group_state.html", "clients.html",
		"group_clients.html",
		"fw_rules.html", "port_fwd.html", "routes.html", "wifi_scan.html", "wifi_key.html",
		"token_apply.html",
	};
	unsigned i;

	for ( i = 0; i < sizeof(json_pages) / sizeof(*json_pages); ++i )
		if ( strcmp( name, json_pages[i] ) == 0 )
			return 1;
	return 0;
}

/* Content-Type of a page: the table type with its "%s" replaced by the charset, or
 * without the "; charset=" part when the charset is empty (an empty one is invalid) */
static void mime_fix( char *out, int n, const char *type, const char *charset, const char *file )
{
	const char *pct;
	int l;

	if ( is_json_page( file ) ) {
		snprintf( out, n, "application/json" );
		return;
	}
	pct = strstr( type, "%s" );
	if ( pct == NULL ) {
		snprintf( out, n, "%s", type );
	} else if ( charset[0] != '\0' ) {
		snprintf( out, n, type, charset );
	} else {
		l = pct - type;
		if ( l >= 10 && strncmp( pct - 10, "; charset=", 10 ) == 0 )
			l -= 10;
		if ( l > n - 1 )
			l = n - 1;
		memcpy( out, type, l );
		out[l] = '\0';
	}
}

#endif /* HTTP_MIME_H */
