/*
	This file will copy to $TOPDIR/web/cgi at runtime.
	Include file should base on $TOPDIR/web/cgi
*/

#include <unistd.h>
#include <stdlib.h>
#include <fcntl.h>
#include <ctype.h>
#include <network.h>
#include <http_proc.h>
#include <http_conf.h>
#include <auth_check.h>
#include <cfg_def.h>
#include <eventlog.h>
#include <cgi_api.h>
#include "sha2.h"

void HTTP_logout(http_req *req);

static void logout(struct userinfo_t *user);
//static void send_authenticate( http_req *req, char* realm );


//static unsigned int auth_ip = 0;
//struct userinfo_t userinfo[USER_NUM_MAX];
extern struct userinfo_t userinfo[];

//void send_error( http_req *req, int s, char* title, char* extra_header, char* text );
int base64_decode(char*, char*, size_t);

/* 1 if Host names the device in a way no other site can take over: no Host, an IPv4
 * address, localhost or an mDNS name ending in .local (with an optional :port). Another
 * name may be a site re-resolved to this address (DNS rebinding). */
int auth_host_is_local(const char *host)
{
	size_t n;
	const char *c;
	int digits = 1;

	if (!host || !host[0])
		return 1;
	c = strchr(host, ':');
	n = c ? (size_t)(c - host) : strlen(host);
	if (c && strspn(c + 1, "0123456789") != strlen(c + 1))
		return 0;
	if (n && host[n - 1] == '.')
		n--;
	if (!n)
		return 0;
	for (c = host; c < host + n; c++)
		if (!(*c >= '0' && *c <= '9') && *c != '.')
			digits = 0;
	if (digits)
		return 1;
	if (n == 9 && !strncasecmp(host, "localhost", 9))
		return 1;
	return n > 6 && !strncasecmp(host + n - 6, ".local", 6);
}

void user_config(int lan_updated, int wan_updated)
{
	int i;
	/* sized like userinfo_t: CFG_get copies up to 255 characters, and a 50-63 character
	 * password used to overflow 50-byte buffers on the httpd stack */
	char username[sizeof(userinfo[0].username)], passwd[sizeof(userinfo[0].passwd)];
	for (i=0; i<http_user_num_max; i++)
	{
		username[0] = '\0';
		passwd[0] = '\0';
		CFG_get_strn(CFG_SYS_USERS+i, username, sizeof(username));
		CFG_get_strn(CFG_SYS_ADMPASS+i, passwd, sizeof(passwd));
		
		if (strcmp(username, userinfo[i].username) || strcmp(passwd, userinfo[i].passwd) ||
			(lan_updated && userinfo[i].listenif ==0)||(wan_updated && userinfo[i].listenif == 1))
		{
			/* built aside and copied in one step: the request thread checks passwords at
			 * the same priority, and an emptied entry meant "no password" for a moment */
			struct userinfo_t u;
			bzero(&u, sizeof u);
			strncpy(u.username, username, sizeof(u.username)-1);
			strncpy(u.passwd, passwd, sizeof(u.passwd)-1);
			cyg_scheduler_lock();
			userinfo[i] = u;
			cyg_scheduler_unlock();
		}
	}
}

/* Failed attempts per address: after 5 wrong passwords the requests from that address
 * are refused without checking the password for 30 s, then twice as long with each new
 * mistake up to 15 minutes; a successful login resets the count. */
#define AUTH_FAIL_SLOTS	32
/* last: time of the last mistake; tried: last second a refused address had its password
 * checked (at most once a second). Times are seconds of uptime, only ever subtracted */
static struct { unsigned int ip; int fails; unsigned int last; unsigned int tried; } auth_fail[AUTH_FAIL_SLOTS];

/* Limit over all addresses, for guessing from more of them than the table holds. After
 * AUTH_BURST close mistakes (one is forgotten every AUTH_LEAK s), an address with 5 or
 * more wrong passwords this hour is checked only if AUTH_GATE s have passed since the last
 * such check: about 17000 checks a day, plus 5 an hour for each count in auth_seen.
 * The address of the last login is not held by it, so that others cannot shut the owner
 * out. After 5 wrong passwords of its own it is checked once every AUTH_GATE s: taking
 * that address gives about 17000 checks a day more, not the 86400 of a refused one */
#define AUTH_BURST	20
#define AUTH_LEAK	30
#define AUTH_GATE	5
#define AUTH_SEEN_TIME	3600
/* wrong passwords this hour, by the last 10 bits of the address */
static unsigned char auth_seen[1024];
static unsigned int auth_seen_since, auth_level, auth_level_time, auth_gate_time;
/* address of the last login (0: none since boot), its mistakes since, its last check */
static unsigned int auth_trusted, auth_trusted_fails, auth_trusted_time;
/* set by auth_check: this address is in an active refusal */
static int auth_refused;

/* seconds since boot: the clock can be set, this one cannot */
static unsigned int auth_now(void)
{
	return cyg_current_time() / 100;
}

/* how long the address of a slot is still refused */
static unsigned int auth_wait_left(int i, unsigned int now)
{
	unsigned int wait, past = now - auth_fail[i].last;

	if (auth_fail[i].fails < 5)
		return 0;
	wait = 30 << (auth_fail[i].fails - 5 < 5 ? auth_fail[i].fails - 5 : 5);
	if (wait > 900)
		wait = 900;
	return past < wait ? wait - past : 0;
}

/* forget what is old enough */
static void auth_age(unsigned int now)
{
	unsigned int n = (now - auth_level_time) / AUTH_LEAK;

	if (n >= auth_level) {
		auth_level = 0;
		auth_level_time = now;
	} else {
		auth_level -= n;
		auth_level_time += n * AUTH_LEAK;
	}
	if (now - auth_seen_since >= AUTH_SEEN_TIME) {
		memset(auth_seen, 0, sizeof auth_seen);
		auth_seen_since = now;
	}
}

/* may the password of this request be looked at? */
static int auth_gate(unsigned int ip, unsigned int now)
{
	unsigned int *last = &auth_gate_time;

	auth_age(now);
	if (ip == auth_trusted) {
		if (auth_trusted_fails < 5)
			return 1;
		last = &auth_trusted_time;
	} else if (auth_level < AUTH_BURST || auth_seen[ip % sizeof auth_seen] < 5)
		return 1;
	if (now - *last < AUTH_GATE)
		return 0;
	*last = now;
	return 1;
}

/* slot of ip; with create a new one: an empty one, else the one with the oldest mistake,
 * never that of an address still refused (else rotating through more addresses than slots
 * would undo every refusal): -1 when every slot holds an active refusal */
static int auth_fail_slot(unsigned int ip, int create)
{
	int i, old = -1;
	unsigned int now;
	for (i = 0; i < AUTH_FAIL_SLOTS; i++)
		if (auth_fail[i].ip == ip)
			return i;
	if (!create)
		return -1;
	now = auth_now();
	for (i = 0; i < AUTH_FAIL_SLOTS; i++) {
		if (!auth_fail[i].ip) {
			old = i;
			break;
		}
		if (!auth_wait_left(i, now) && (old < 0 || now - auth_fail[i].last > now - auth_fail[old].last))
			old = i;
	}
	if (old < 0)
		return -1;
	memset(&auth_fail[old], 0, sizeof auth_fail[old]);
	auth_fail[old].ip = ip;
	return old;
}

static void auth_failed(unsigned int ip)
{
	unsigned int now = auth_now();
	int i, wait;

	auth_age(now);
	if (auth_level < AUTH_BURST)
		auth_level++;
	if (auth_seen[ip % sizeof auth_seen] < 255)
		auth_seen[ip % sizeof auth_seen]++;
	if (ip == auth_trusted && auth_trusted_fails < 5)
		auth_trusted_fails++;	/* kept here: the table may have no room for it */
	i = auth_fail_slot(ip, 1);
	if (i < 0)
		return;		/* table full of refusals: only the limit over all addresses */
	auth_fail[i].last = now;
	if (++auth_fail[i].fails < 5)
		return;
	wait = auth_wait_left(i, now);
	ip = htonl(ip);		/* req->ip is in host order */
	diag_printf("[HTTPD]: %d wrong passwords from %s, refused for %d s\n", auth_fail[i].fails,
		inet_ntoa(*(struct in_addr *)&ip), wait);
}

int api_token_name_ok(const char *name)
{
	size_t n = strlen(name), i;

	if (n < 1 || n > API_TOKEN_NAME_LEN || name[0] == ' ' || name[n - 1] == ' ')
		return 0;
	for (i = 0; i < n; i++)
		if (!(name[i] >= 'a' && name[i] <= 'z') && !(name[i] >= 'A' && name[i] <= 'Z') &&
			!(name[i] >= '0' && name[i] <= '9') && !strchr(" -_.", name[i]))
			return 0;
	return 1;
}

/* "name:hash;name:hash": the number of entries, -1 if anything is wrong (then no token is valid) */
int api_token_parse(const char *s, struct api_token t[API_TOKEN_MAX])
{
	const char *c;
	size_t len;
	int n = 0, i;

	memset(t, 0, API_TOKEN_MAX * sizeof(*t));
	while (*s) {
		c = strchr(s, ':');
		if (n == API_TOKEN_MAX || !c || c - s > API_TOKEN_NAME_LEN)
			return -1;
		len = c - s;
		memcpy(t[n].name, s, len);
		if (!api_token_name_ok(t[n].name))
			return -1;
		for (i = 0; i < n; i++)
			if (!strcasecmp(t[i].name, t[n].name))
				return -1;
		s = c + 1;
		if (strspn(s, "0123456789abcdef") != API_TOKEN_LEN)
			return -1;
		memcpy(t[n].hash, s, API_TOKEN_LEN);
		s += API_TOKEN_LEN;
		n++;
		if (*s && (*s++ != ';' || !*s))
			return -1;
	}
	return n;
}

/* what is stored for a token: the first 128 bits of its SHA-256, in hex (three full
 * ones and their names do not fit in one configuration value) */
void api_token_hash(const char *token, char out[API_TOKEN_LEN + 1])
{
	static const char hex[] = "0123456789abcdef";
	sha256_ctx ctx;
	unsigned char d[32];
	int i;

	sha256_init(&ctx);
	sha256_update(&ctx, token, strlen(token));
	sha256_final(&ctx, d);
	for (i = 0; i < API_TOKEN_LEN / 2; i++) {
		out[2 * i] = hex[d[i] >> 4];
		out[2 * i + 1] = hex[d[i] & 15];
	}
	out[API_TOKEN_LEN] = '\0';
}

/* every slot is compared in full, so the time does not tell how close a guess was */
static int api_token_valid(const char *token)
{
	struct api_token t[API_TOKEN_MAX];
	char value[256], hash[API_TOKEN_LEN + 1];
	int n, i, k, found = 0;

	if (strlen(token) != API_TOKEN_LEN)
		return 0;
	value[0] = '\0';
	CFG_get_strn(CFG_SYS_API_TOKEN, value, sizeof value);
	n = api_token_parse(value, t);
	api_token_hash(token, hash);
	for (i = 0; i < API_TOKEN_MAX; i++) {
		unsigned char diff = 0;
		for (k = 0; k < API_TOKEN_LEN; k++)
			diff |= hash[k] ^ t[i].hash[k];
		found |= (i < n) & (diff == 0);
	}
	return found;
}

int auth_check( http_req *req)
{
    char authinfo[100];
    char* authpass;
    int l, i;
    int idletime = 0;
    int addr;
#ifdef CONFIG_LOG_CUSTOMIZED_LINKSYS
    int cfg_log_item;
#endif
	
    CFG_get(CFG_SYS_IDLET, &idletime);
	addr = ntohl(req->ip);

	/* No admin password set (factory default): open access until one is configured,
	 * but only by address or .local name (a rebound site cannot read or change it) */
	if (userinfo[0].passwd[0] == '\0')
		return auth_host_is_local(req->host) ? 0 : HTTP_FORBIDDEN;

	{
		/* too many failed attempts from this address: a request without credentials is
		 * refused at once; one with credentials is still checked (page tabs left open
		 * keep sending an old password and must not lock the owner out), at most once a
		 * second per address and without blocking the HTTP thread; a wrong one extends
		 * the refusal */
		int s = auth_fail_slot(req->ip, 0);
		unsigned int now = auth_now();
		auth_refused = s >= 0 && auth_wait_left(s, now);
		if (auth_refused && (req->authorization == (char*) 0 ||
				strncmp(req->authorization, "Basic ", 6) != 0))
			return HTTP_FORBIDDEN;
		if (auth_refused) {
			if (auth_fail[s].tried == now)
				return HTTP_FORBIDDEN;
			auth_fail[s].tried = now;
		}
		if (req->authorization && (strncmp(req->authorization, "Basic ", 6) == 0 ||
				strncmp(req->authorization, "Bearer ", 7) == 0) && !auth_gate(req->ip, now))
			return HTTP_FORBIDDEN;
	}
	
	
	/* A token reads the client lists and nothing else. It is not an admin login: the
	 * count of wrong passwords and the admin session stay as they are. */
	if (req->authorization && strncmp(req->authorization, "Bearer ", 7) == 0) {
		if (!api_token_valid(req->authorization + 7)) {
			SysLog(LOG_AUTH|SYS_LOG_NOTICE|LOGM_HTTPD, STR_authentication_failed " (%s)", NSTR(addr));
			auth_failed(req->ip);
			return HTTP_UNAUTHORIZED;
		}
		if (req->method != METHOD_GET ||
			(strcmp(req->file, "clients.html") && strcmp(req->file, "group_clients.html")))
			return HTTP_FORBIDDEN;
		return 0;
	}

    /* Does this request contain authorization info? */
    if ( (req->authorization == (char*) 0) || 
    	( strncmp( req->authorization, "Basic ", 6 ) != 0 ) ) 
    {
		/* Nope, return a 401 Unauthorized. */
		goto send_auth;
	}

    /* Decode it. */
    l = base64_decode( &(req->authorization[6]), authinfo, sizeof(authinfo) );
	/* -1 (not Base64), empty or too long: authinfo is not the text of this header. It holds
	 * what is left on the stack, an earlier login included: never compared */
	if (l <= 0 || l >= (int)sizeof (authinfo))
		goto send_auth;
	authinfo[l] = '\0';
    /* Split into user and password. */
    authpass = strchr( authinfo, ':' );
    if ( authpass == (char*) 0 )
	/* No colon?  Bogus auth info. */
		goto send_auth;
    *authpass++ = '\0';
    
    /* Is this the right user? */
	for(i=0; i< http_user_num_max; i++)
	{
		if((strcmp( authinfo, userinfo[i].username) == 0 ) && 
			( strcmp( authpass, userinfo[i].passwd) == 0 )) 
			break;	
	}
	/* no match username and password */
	if(i == http_user_num_max)
	{
#ifdef CONFIG_LOG_CUSTOMIZED_LINKSYS
        CFG_get(CFG_LOG_ITEM, &cfg_log_item);
        if (cfg_log_item & LOG_ITEM_UNAUTH)
        {
            SysLog(LOG_AUTH|SYS_LOG_NOTICE|LOGM_HTTPD|LOG_LINKSYS, STR_authentication_failed " (%s)", NSTR(addr));
        }
#else
		SysLog(LOG_AUTH|SYS_LOG_NOTICE|LOGM_HTTPD, STR_authentication_failed " (%s)", NSTR(addr));
#endif
		auth_failed(req->ip);
		if (auth_refused)
			return HTTP_FORBIDDEN;	/* still refused: one check a second keeps guessing slow */
		goto send_auth;
	}
	
#if 0	
#ifndef CONFIG_WITHOUT_CHECK_DUP_LOGIN
	if((auth_ip!= req->ip) && (userinfo[i].admin_addr != req->ip))
		goto send_auth;
#endif
	auth_ip = 0;
#endif

   	/* idletime equal 0 mean without log out automatically */
	if(idletime == 0) 
	{
#ifndef CONFIG_WITHOUT_CHECK_DUP_LOGIN
		if(userinfo[i].admin_addr && (userinfo[i].admin_addr != req->ip))
			logout(&(userinfo[i]));
#endif
	}
	else
	{
		if(userinfo[i].logout_time > time(0))
		{
#ifndef CONFIG_WITHOUT_CHECK_DUP_LOGIN
			if( userinfo[i].admin_addr && (userinfo[i].admin_addr != req->ip))
			{
				//send_error( req, HTTP_FORBIDDEN, "Forbidden", (char*) 0, "Forbidden." );
				SysLog(LOG_USER|SYS_LOG_NOTICE|LOGM_HTTPD, STR_duplicated " " STR_login " (%s)", NSTR(addr));
				return HTTP_FORBIDDEN;
			}
#endif
		}
		else if(userinfo[i].logout_time)
		{
			logout(&(userinfo[i]));
			goto send_auth;
		}
	}
	
	
	if(userinfo[i].logout_time == 0)	
	{
#ifdef CONFIG_LOG_CUSTOMIZED_LINKSYS
        CFG_get(CFG_LOG_ITEM, &cfg_log_item);
        if (cfg_log_item & LOG_ITEM_AUTH)
            SysLog(LOG_USER|SYS_LOG_NOTICE|LOGM_HTTPD|LOG_LINKSYS, STR_login " (%s)", NSTR(addr));
#else
		SysLog(LOG_USER|SYS_LOG_NOTICE|LOGM_HTTPD, STR_login " (%s)", NSTR(addr));
#endif
	}
	
	{
		int s = auth_fail_slot(req->ip, 0);
		if (s >= 0)
			memset(&auth_fail[s], 0, sizeof auth_fail[s]);	/* right password during a refusal: let in */
		auth_trusted = req->ip;
		auth_trusted_fails = 0;
	}
	userinfo[i].admin_addr = req->ip;
	userinfo[i].logout_time = time(0)+idletime;
	userinfo[i].listenif = req->listenif;
	req->auth_username = userinfo[i].username;
	return 0;
	
send_auth:
	for(i=0; i< http_user_num_max; i++)
	{
		if(userinfo[i].admin_addr == req->ip)
		{
			userinfo[i].admin_addr = 0;
			userinfo[i].logout_time = 0;
			userinfo[i].listenif = 0;
		}
	}
	
	//send_authenticate(req, req->file );
	//auth_ip = req->ip;
	return HTTP_UNAUTHORIZED;
}

/*
static void send_authenticate(http_req *req, char* realm)
{
    char header[255];
	extern char *basic_realm;
	
	snprintf(header, sizeof(header), "WWW-Authenticate: Basic realm=\"%s\"", basic_realm);
	
    send_error(req, HTTP_UNAUTHORIZED, "Unauthorized", header, "Authorization required." );
    auth_ip = req->ip;
}
*/

static void logout(struct userinfo_t *user)
{
	int addr;
	
	if(user->admin_addr != 0)
	{
		addr = ntohl(user->admin_addr);
		SysLog(LOG_USER|SYS_LOG_NOTICE|LOGM_HTTPD, STR_logout " (%s)", NSTR(addr));
	}
	user->admin_addr = 0;
	user->logout_time = 0;
	user->listenif = 0;
}

void HTTP_logout(http_req *req)
{
	int i,l;
	char *ch;
	char authinfo[50];

	if (req==0)
	{
		for(i=0; i<http_user_num_max; i++)
			logout(&(userinfo[i]));
		return ;
	}	
	l = base64_decode( &(req->authorization[6]), authinfo, sizeof(authinfo) );
	if (l >= sizeof(authinfo) ||l <0)return ;
	authinfo[l] = '\0';
    /* Split into user and password. */
    ch = strchr( authinfo, ':' );
	if (ch != NULL)
      *ch = '\0';
	for(i=0; i<http_user_num_max; i++)
		if(!strcmp(userinfo[i].username, authinfo))
			break;
	if(i == http_user_num_max)
		return;
	logout(&(userinfo[i]));
}


