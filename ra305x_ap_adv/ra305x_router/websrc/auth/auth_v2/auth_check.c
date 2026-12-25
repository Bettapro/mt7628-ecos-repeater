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
/* tried: last second a refused address had its password checked (at most once a second) */
static struct { unsigned int ip; int fails; time_t until; time_t tried; } auth_fail[AUTH_FAIL_SLOTS];
/* set by auth_check: every slot holds an active refusal and this address has none */
static int auth_table_full;
/* set by auth_check: this address is in an active refusal */
static int auth_refused;

/* slot of ip; with create a new one, never taking the slot of an address that is still
 * refused (else rotating through more addresses than slots would undo every refusal):
 * -1 when every slot holds an active refusal */
static int auth_fail_slot(unsigned int ip, int create)
{
	int i, old = -1;
	time_t now;
	for (i = 0; i < AUTH_FAIL_SLOTS; i++)
		if (auth_fail[i].ip == ip)
			return i;
	if (!create)
		return -1;
	now = time(0);
	for (i = 0; i < AUTH_FAIL_SLOTS; i++)
		if (auth_fail[i].until <= now && (old < 0 || auth_fail[i].until < auth_fail[old].until))
			old = i;
	if (old < 0)
		return -1;
	auth_fail[old].ip = ip;
	auth_fail[old].fails = 0;
	auth_fail[old].until = 0;
	return old;
}

static void auth_failed(unsigned int ip)
{
	int i = auth_fail_slot(ip, 1), wait;
	if (i < 0)
		return;		/* table full of refusals: auth_check already refuses new addresses */
	if (++auth_fail[i].fails < 5)
		return;
	wait = 30 << (auth_fail[i].fails - 5 < 5 ? auth_fail[i].fails - 5 : 5);
	if (wait > 900)
		wait = 900;
	auth_fail[i].until = time(0) + wait;
	ip = htonl(ip);		/* req->ip is in host order */
	diag_printf("[HTTPD]: %d wrong passwords from %s, refused for %d s\n", auth_fail[i].fails,
		inet_ntoa(*(struct in_addr *)&ip), wait);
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
		int s = auth_fail_slot(req->ip, 0), k;
		time_t now = time(0);
		auth_refused = s >= 0 && auth_fail[s].until > now;
		if (auth_refused && (req->authorization == (char*) 0 ||
				strncmp(req->authorization, "Basic ", 6) != 0))
			return HTTP_FORBIDDEN;
		if (auth_refused) {
			if (auth_fail[s].tried == now)
				return HTTP_FORBIDDEN;
			auth_fail[s].tried = now;
		}
		/* every slot holds an active refusal (guessing from many addresses): an address
		 * not in the table is still checked, so the right password always gets in, but a
		 * wrong one gets 403 instead of a new login prompt */
		auth_table_full = 0;
		if (s < 0) {
			for (k = 0; k < AUTH_FAIL_SLOTS && auth_fail[k].until > now; k++)
				;
			auth_table_full = k == AUTH_FAIL_SLOTS;
		}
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
		if (auth_table_full) {
			/* no per-address count is possible: slow every wrong guess down instead */
			cyg_thread_delay(200);
			return HTTP_FORBIDDEN;
		}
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
		if (s >= 0) {
			auth_fail[s].fails = 0;
			auth_fail[s].until = 0;	/* right password during a refusal: let in */
		}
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


