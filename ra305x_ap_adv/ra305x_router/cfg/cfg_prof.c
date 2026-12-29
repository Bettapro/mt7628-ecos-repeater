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
    cfg_prof.c

    Abstract:

    Revision History:
    Who         When            What
    --------    ----------      ------------------------------------------
*/

//==============================================================================
//                                INCLUDE FILES
//==============================================================================

#ifndef CFG_PROF_C
#define CFG_PROF_C

#include <cyg/kernel/kapi.h> 
#include <cfg_def.h>
#include <ctype.h>
#include <stdlib.h>
#include <stdio.h> 
#include <string.h>
#include <network.h>
#include <netinet/if_ether.h>
#include <arpa/inet.h>

#include <cfg_boot.h>
#include <cfg_hdr.h>
#include <version.h>
#include <static_rt.h>

#ifdef	CONFIG_LED
#include <led.h>
#endif

#include <flash.h>

#ifdef	CONFIG_DL_COOKIE
#include <dl_cookie.h>
#endif

//==============================================================================
//                                    MACROS
//==============================================================================

#define	FLSH_BASE	FLASH_BASE

#define CFG_ID_END  0xffffffff
#define CFG_SAVE_TIMEOUT   300  // 3 sec

#define NEW_BOOT_CODE

#define EXTERNAL_SIZE		64

#ifdef CFG_DEBUG_LOG
#define cfg_log(fmt, ...)     diag_printf(fmt, ##  __VA_ARGS__)
#else
#define cfg_log(fmt, ...)     do {} while (0)
#endif


#define CFG_INIT_LOCK() 
#define CFG_UNLOCK()  cyg_scheduler_unlock()
#define CFG_LOCK()    cyg_scheduler_lock()



//==============================================================================
//                               TYPE DEFINITIONS
//==============================================================================
typedef struct cfgobj_t
{
    cfgid   cid;
    int     len;
} cfgobj;

typedef struct cfgobj_list_t
{
    cfgobj * head;  // the first obj
    int num;        // obj number
    int len;        // total size
} cfgobj_list ;

struct cfg_flash_t
{
    int offset;     // where the data is 
    int len;        // how long is it?
};

extern char _binary_profile_txt_start[];
extern char _binary_profile_txt_end[];
extern int _binary_profile_txt_size;
extern char *_cfgfmw_idstr;

//==============================================================================
//                               LOCAL VARIABLES
//==============================================================================
struct cfgobj_list_t cfg_list;

struct cfgobj_list_t cfg_list_boot;

static int eventcmd;
static unsigned char cfg_factory_blk[CFG_FLSH_BOOT_SZ];

// how many variable has been touch !
static int cfg_update_cnt = 0;
/* changes of the internal state keys (see cfg_is_state_key): kept apart from the user's
 * changes because only these are written when the device restarts */
static int cfg_state_cnt = 0;
static int in_application = 0;
static struct cfg_flash_t cfg_flash;
static unsigned int flsh_cfg_off;
unsigned int flsh_cfg_boot_off;
unsigned int flsh_cfg_fwm_off;
static unsigned int flsh_cfg_sz;
/* 1: configuration loaded from the backup copy; -1: bad checksum accepted */
static int cfg_from_backup;
/* saves refused in a row because the backup copy could not be written before an erase */
static int cfg_erase_nobak;
/* cfg/cfg_backup.c: appends the record at flash offset off (len bytes) as a backup slot */
extern int cfg_backup_write(unsigned int off, unsigned int len);
int CFG_save_user(void);
unsigned int flsh_cfg_fwm_sz;
static int cfg_chk_old_lanip;
static int cfg_verify_flag;
static char cfg_inited = 0;

// extern from WIFI driver, parse the default configuration and store into wlanbuf, by Rorscha
unsigned char *wlanbuf;
//==============================================================================
//                          LOCAL FUNCTION PROTOTYPES
//==============================================================================
void CFG_start(int cmd);
int CFG_set2(int cid, void *val);
int cfg_chk_header(int id, char * file);

static void cfg_verify_mark(void);
static int cfg_verify_chk(void);
static int cid_ok(int id);
inline int CFG_rm(int id);
static int cfg_parse(char *from, int len, struct cfgobj_list_t *cfg_lp);
int CFG_parse_wlan(struct cfgobj_list_t *cfg_lp);

/* 
    just simple do the chksum
*/
static unsigned int chk_sum(int * p, int len)
{
    int wl=len>>2;
    unsigned int sum=0;

   	while (wl-- > 0 )
       	sum += *p++;
    return sum;
}


static unsigned int unalign_chk_sum(char * p, int len)
{
    unsigned int sum=0;
	unsigned int d,i;

	for (i=0; i< len; i+=4)
	{
		memcpy(&d, p+i, 4);
		sum += d;
	}
    return sum;
}


int chk_fmw_hdr(char *file, int len)
{
	fmw_hdr hdr;
	int rc=0;
	
	extern int config_dl_cookie;
	extern char dl_cookie[];
	
	if (config_dl_cookie)
	{
		if (memcmp(file+72+EXTERNAL_SIZE, dl_cookie, 20) != 0)
			return -3;
	}
	
	memcpy(&hdr, file, sizeof(fmw_hdr));
	
	switch (hdr.flags.chksum)
	{
	case CHKSUM_NONE:
		break;
		
	case CHKSUM_SUM:
		rc=unalign_chk_sum(file,len);
		if (rc)
			diag_printf("Error chksum=%x\n",rc);
			
		if (rc!=0) 
			rc=-3;
		break;
		
	default:
		rc=-3;
		break;
	}
	
	return rc;
}


//==============================================================================
//                              EXTERNAL FUNCTIONS
//==============================================================================
extern int str2arglist(char *, char **, char, int);
extern char *time2string(int);

/* Internal state: values the firmware itself writes into the configuration and that must
 * survive a restart (DHCPv6 DUIDs, dynamic DHCP leases, DDNS update times, cloned client MAC).
 * Everything else is a user setting: it reaches the flash only by an explicit save. The
 * indexes are fixed: the key is matched without its array index byte. */
static int cfg_is_state_key(unsigned int cid)
{
    unsigned int k = cid & 0xffffff00U;

    return k == (unsigned int)(CFG_DHCPV6_SDUID & 0xffffff00U) ||
           k == (unsigned int)(CFG_WAN_DHCPV6_CDUID & 0xffffff00U) ||
           k == (unsigned int)(CFG_LAN_DHCPD_DLEASE & 0xffffff00U) ||
           k == (unsigned int)(CFG_DDNS_SET & 0xffffff00U) ||
           k == (unsigned int)(CFG_WLN_CLN_MAC & 0xffffff00U);
}

static unsigned int cfg_last_cid;      /* last user key changed: for the CFG_commit message */

static void cfg_count_update(unsigned int cid)
{
    CFG_LOCK();     /* CFG_save reads and subtracts the counters under this lock */
    if (cfg_is_state_key(cid))
        cfg_state_cnt++;
    else {
        cfg_update_cnt++;
        cfg_last_cid = cid;
    }
    CFG_UNLOCK();
}

/* user changes in RAM that no save has written yet */
int CFG_unsaved_changes(void)
{
    return cfg_update_cnt;
}

// FUNCTION
//
//  cfg_find
//
//------------------------------------------------------------------------------
// DESCRIPTION
//      find the cid locaiton in cfgobj list
//
//------------------------------------------------------------------------------
// PARAMETERS
//      id : the obj id
//
//------------------------------------------------------------------------------
// RETURN
//     =0 : ok ,  < 0 : not found
//------------------------------------------------------------------------------
cfgobj * cfg_find( char * from, int len, int cid)
{
    cfgobj * p, *endp;
    int next_len;

    endp = (cfgobj *) ((unsigned int)from +  len ) ;
    for (p=(cfgobj *)from; ( p < endp ) && (p->cid != CFG_ID_END ); 
            p=(cfgobj*)((unsigned int)(p+1)+next_len ) )
    {
        next_len = p->len & ~3 ;  // to avoid the wrong length field
		if ((unsigned int)next_len > CFG_MAX_OBJ_SZ) break;

        if ( p->cid == cid )
            return p;
    }
    return 0;
}

/* Revision of the user settings: a hash (FNV-1a) of the list, without what the firmware
 * changes by itself (state keys, random seed, group generation and managed list, DNS taken
 * from DHCP, the keys derived or generated after the request). The page sends back the value it was filled from: a save over newer settings is
 * refused. No counter, so it also holds across a restart. Never 0. */
unsigned int CFG_revision(void)
{
    cfgobj *p, *end;
    unsigned int h = 2166136261U;
    const unsigned char *b, *e;

    CFG_LOCK();
    end = (cfgobj *)((char *)cfg_list.head + cfg_list.len);
    for (p = cfg_list.head; p < end; p = (cfgobj *)((char *)(p + 1) + p->len)) {
        if (p->cid <= CFG_ID_HEADER || p->cid >= CFG_ID_CHKSUM || cfg_is_state_key(p->cid) ||
            p->cid == CFG_SYS_RND_SEED || p->cid == CFG_SYS_GROUP_GEN ||
            p->cid == CFG_SYS_GROUP_MANAGED || p->cid == CFG_DNS_DEF ||
            p->cid == CFG_SYS_GROUP_KEY || p->cid == CFG_SYS_GROUP_SALT || p->cid == CFG_SYS_WG_KEY)
            continue;
        for (b = (const unsigned char *)p, e = (const unsigned char *)(p + 1) + p->len; b < e; b++)
            h = (h ^ *b) * 16777619U;
    }
    CFG_UNLOCK();
    return h ? h : 1;
}


//------------------------------------------------------------------------------
// FUNCTION
//
//  CFG_get_from
//
//------------------------------------------------------------------------------
// DESCRIPTION
//      get the config value from the cfgobj list
//
//------------------------------------------------------------------------------
// PARAMETERS
//      id : the obj id, val: the return value
//
//------------------------------------------------------------------------------
// RETURN
//     =0 : ok ,  < 0 : not found
//------------------------------------------------------------------------------
int cfg_get_from(struct cfgobj_list_t *cfg_lp, int cid, void *val)
{
    cfgobj * p;
    int rc=-1;
    int len;

    CFG_LOCK();     /* cfg_set may be moving the list (find and copy as one step) */
    p=cfg_find( (char*)cfg_lp->head ,  cfg_lp->len, cid);

    if (p)  // found
    {
        cfg_log("cfg_get_from: cid=%08x,@ %08x=%x\n", (int)cid, p+1,*((int*)(p+1)) );
        switch ( CFG_ID_TYPE(cid) )
        {
            case CFG_TYPE_STR:
                len = strlen( (char*)(p+1) );
                if ( len > p->len )
                    len = p->len;
                if (len >= CFG_MAX_OBJ_SZ )
                    len = CFG_MAX_OBJ_SZ-1 ;    // for safe
                *(((char*)val)+len)= '\0' ;
                strncpy(val, (char *)(p+1), len);
                break;

            case CFG_TYPE_MAC:
                len=6;
                break;

            case CFG_TYPE_INT:
            case CFG_TYPE_IP:
                len=4;
                break;

            default:
                len=p->len;
                if (len > CFG_MAX_OBJ_SZ)
                    len = CFG_MAX_OBJ_SZ ;
                break;
        }
        if ( CFG_ID_TYPE(cid) != CFG_TYPE_STR )
            memcpy(val, (p+1), len);

        rc=0;
    }
    else
    {
        cfg_log("CFG_get: No cid:%08x\n", (int)cid);
    }
    CFG_UNLOCK();

    return rc;
}


//------------------------------------------------------------------------------
// FUNCTION
//
//  CFG_get
//
//------------------------------------------------------------------------------
// DESCRIPTION
//      get the config value from the config parameter area
//
//------------------------------------------------------------------------------
// PARAMETERS
//      id : the obj id, val: the return value
//
//------------------------------------------------------------------------------
// RETURN
//     =0 : ok ,  < 0 : not found
//------------------------------------------------------------------------------
int CFG_get(int cid, void *val)
{
	int rc;

	if (cfg_inited == 0)
		CFG_start(0);

	if ( CFG_ID_MOD(cid) >= CFG_ID_HW )
	{
		rc=cfg_get_from(&cfg_list_boot, cid, val);
	}
	else
		rc=cfg_get_from(&cfg_list, cid, val);
	
	return rc;
}


//------------------------------------------------------------------------------
// FUNCTION
//
//  CFG_get2
//
//------------------------------------------------------------------------------
// DESCRIPTION
//      get the config value from the read-only area
//
//------------------------------------------------------------------------------
// PARAMETERS
//      id : the obj id, val: the return value
//
//------------------------------------------------------------------------------
// RETURN
//     =0 : ok ,  < 0 : not found
//------------------------------------------------------------------------------
int CFG_get2(int cid, void *val)
{
	int rc;

	rc=cfg_get_from(&cfg_list_boot, cid, val);

	return rc;
}

//------------------------------------------------------------------------------
// FUNCTION
//
//  CFG_get_str
//
//------------------------------------------------------------------------------
// DESCRIPTION
//      get the config value from the cfgobj list, and format in string
//
//------------------------------------------------------------------------------
// PARAMETERS
//      id : the obj id, val: the return value
//
//------------------------------------------------------------------------------
// RETURN
//     =0 : ok ,  < 0 : not found
//------------------------------------------------------------------------------
int CFG_get_str(int id, char *val)
{
    int rc;

    switch ( CFG_ID_TYPE(id) )
    {
        case CFG_TYPE_STR:
            rc=CFG_get(id, val);
            break;

        case CFG_TYPE_MAC:
            {
                struct ether_addr maca;
                rc=CFG_get(id, &maca);
                sprintf(val , "%s", ether_ntoa(&maca));
            }
            break;

        case CFG_TYPE_INT:
            {
                int t;
                rc=CFG_get(id, &t);
                sprintf(val, "%d", t);
            }
            break;

        case CFG_TYPE_IP:
            {
                struct in_addr addr;
                rc=CFG_get(id, &addr);
                sprintf(val , "%s", inet_ntoa(addr));
            }
            break;

        default:
            val[0]='\0';    // null
            rc=CFG_ETYPE;
            break;
    }
    if (!rc)
        cfg_log("CFG_get_str: id=%x, str=%s\n", id, val);
    else
        val[0]='\0';    // default is null

    return rc;
}

/* Like CFG_get_str, but writes at most sz bytes (NUL included) into val:
 * longer values are cut. CFG_get_str needs a CFG_STR_MAX_SZ+1 buffer, and a
 * restored settings file or the CLI can store a value that long; this
 * keeps small buffers safe without growing them on thread stacks. */
int CFG_get_strn(int id, char *val, int sz)
{
    char tmp[20];   /* MAC, INT and IP values as text: at most 17 characters */
    struct cfgobj_list_t *lp;
    cfgobj *p;
    int len, rc;

    if (sz <= 0)
        return CFG_ETYPE;
    val[0] = '\0';
    if ( CFG_ID_TYPE(id) != CFG_TYPE_STR )
    {
        rc = CFG_get_str(id, tmp);
        if (!rc)
        {
            strncpy(val, tmp, sz - 1);
            val[sz - 1] = '\0';
        }
        return rc;
    }
    if (cfg_inited == 0)
        CFG_start(0);
    lp = CFG_ID_MOD(id) >= CFG_ID_HW ? &cfg_list_boot : &cfg_list;
    CFG_LOCK();     /* cfg_set may be moving the list (find and copy as one step) */
    p = cfg_find( (char*)lp->head, lp->len, id);
    if (!p) {
        CFG_UNLOCK();
        return -1;
    }
    len = strlen( (char*)(p+1) );
    if (len > p->len)
        len = p->len;
    if (len >= CFG_MAX_OBJ_SZ)
        len = CFG_MAX_OBJ_SZ - 1;
    if (len > sz - 1)
        len = sz - 1;
    memcpy(val, (char *)(p+1), len);
    val[len] = '\0';
    CFG_UNLOCK();
    return 0;
}


//------------------------------------------------------------------------------
// FUNCTION
//
//  set_event
//
//------------------------------------------------------------------------------
// DESCRIPTION
//     set event type
//
//------------------------------------------------------------------------------
// PARAMETERS
//      cfgid cid
//
//------------------------------------------------------------------------------
// RETURN
//    
//------------------------------------------------------------------------------
void set_event(cfgid cid)
{
	switch (CFG_ID_MOD(cid))
	{
	case CFG_ID_LAN:
		eventcmd |= MON_CMD_LAN_UPDATE | MON_CMD_CFGCHANGE;
		break;
		
	case CFG_ID_WAN:
		eventcmd |= MON_CMD_WAN_UPDATE | MON_CMD_CFGCHANGE;
		break;
		
	case CFG_ID_WLN:
		eventcmd |= MON_CMD_WL_UPDATE | MON_CMD_CFGCHANGE;
		break;
		
	case CFG_ID_SYS:
		eventcmd |= MON_CMD_SYS_UPDATE | MON_CMD_CFGCHANGE;
		break;
		
	case CFG_ID_NAT:
		eventcmd |= MON_CMD_NAT_UPDTAE|MON_CMD_FW_UPDTAE | MON_CMD_CFGCHANGE;
		break;
		
	case CFG_ID_FW:
		eventcmd |= MON_CMD_FW_UPDTAE|MON_CMD_NAT_UPDTAE | MON_CMD_CFGCHANGE;
		break;
		
	case CFG_ID_RT:
		eventcmd |= MON_CMD_RIP_UPDATE | MON_CMD_CFGCHANGE;
		break;
		
	case CFG_ID_DNS:
		eventcmd |= MON_CMD_DNS_UPDATE | MON_CMD_CFGCHANGE;
		break;
		
	case CFG_ID_POE:
	case CFG_ID_PTP:
	case CFG_ID_L2T:
		eventcmd |= MON_CMD_WAN_UPDATE | MON_CMD_CFGCHANGE;
		break;
		
	case CFG_ID_UPP:
		eventcmd |= MON_CMD_UPNP_UPDATE | MON_CMD_CFGCHANGE;
		break;
		
	case CFG_ID_DDNS:
		eventcmd |= MON_CMD_DDNS_UPDATE | MON_CMD_CFGCHANGE;
		break;
		
	case CFG_ID_LOG:
		eventcmd |= MON_CMD_LOG_UPDATE | MON_CMD_CFGCHANGE;
		break;
		
	default:
		break;
	}	
}


//------------------------------------------------------------------------------
// FUNCTION
//
//  CFG_set
//
//------------------------------------------------------------------------------
// DESCRIPTION
//      set the config value to the cfgobj list
//
//------------------------------------------------------------------------------
// PARAMETERS
//      id : the obj id, val: the return value
//
//------------------------------------------------------------------------------
// RETURN
//     =0 : ok ,  1 : new val, < 0 : not found
//------------------------------------------------------------------------------
static int cfg_set(int id, void *val, int event)
{
    cfgid cid=(cfgid)id;
    cfgobj * p, *lastp;
    int rc=-1;
    int i;
    int newsz;
    int copy;       /* bytes of val: the rest of the object is padded with zeros */
    const char * result_str[]={ "same", "insert", "replace" };

    switch ( CFG_ID_TYPE(cid))
    {
        case CFG_TYPE_STR:
            //newsz=CFG_STR_MAX_SZ;
            newsz=strlen(val);
            copy=0;
            if (newsz)
            {
                copy=newsz+1;
                newsz=(newsz+1+3)&~3;   // round to word boundary
                if (newsz > CFG_MAX_OBJ_SZ)
				{
                    //newsz = CFG_MAX_OBJ_SZ ;
					rc=CFG_ERANGE;
					goto out;
				}
            }
            break;

        case CFG_TYPE_MAC:
            copy=newsz=8;
            break;

        default:
			if (id==CFG_LAN_IP)
				cfg_verify_mark();
			copy=newsz=4;
            break;
    }


    /* the list is shifted in place: under the lock, so that a thread reading it
     * (CFG_get*, also from the syslog, mDNS, sched and health threads) never sees
     * it half moved. At most a 26 KB memmove (about 0.2 ms) */
    CFG_LOCK();
    lastp = (cfgobj *)( (unsigned int) cfg_list.head +  cfg_list.len ) ;
    for (p=cfg_list.head,i=0; p <= lastp ;
                p=(cfgobj*)((unsigned int)(p+1)+p->len),i++ )
    {
        if ( p == lastp || (unsigned int)cid < (unsigned int)p->cid  )   // insert to the current point
        {
            /* room for the object and for the end marker */
            if (cfg_list.len + 2 * sizeof(*p) + newsz > CFG_OBJ_SIZE)
            {
                rc = CFG_ERANGE;
                break;
            }
            // move the current point data with 8+newsz bytes later
            // push the current item (p) to 8+newsz bytes later
            if ( p < lastp )
                memmove( (char*)((unsigned int)(p+1)+newsz), p, (unsigned int) lastp - (unsigned int)p  );
            cfg_list.len += ( sizeof(*p) + newsz ); 
            cfg_list.num ++ ;
            p->cid=cid;
            p->len=newsz;
            rc = CFG_INSERT;
            break;
        }
        else
        if ( (int)p->cid==(int)cid ) // over write
        {
            int move_len;

            // move something after the current cfg obj
            move_len = (unsigned int) lastp - ((unsigned int)(p+1)+p->len)  ;
            if (newsz == p->len )
            {
                if (newsz == 0 ) // null string
                {
                    rc=CFG_OK;
                    break;
                }
                else
                if ( CFG_ID_TYPE(cid) == CFG_TYPE_STR )
                {   // do string compare, if same , don't save
                    if (!strcmp((char*)(p+1), (char*)val))
                    {
                        rc=CFG_OK;
                        break;
                    }   
                }
                else
                if ( !memcmp((p+1), val, newsz) )
                {
                    rc=CFG_OK;
                    break;
                }   
            }
            else
            if (newsz < p->len )
            {
                // pull the next item (p+8+p->len) to (p->len - newsz) bytes forward
                memmove( (void *)((unsigned int)(p+1)+newsz), (void *)((unsigned int)(p+1)+p->len), move_len ) ;   /* overlapping */
            }
            else
            {
                if (cfg_list.len + (newsz - p->len) + sizeof(*p) > CFG_OBJ_SIZE)
                {
                    rc = CFG_ERANGE;
                    break;
                }
                // push the next item (p+8+p->len) to (newsz - p->len) bytes later
                memmove((void *)((unsigned int)(p+1)+newsz), (void *)((unsigned int)(p+1)+p->len), move_len );
            }
            cfg_list.len += ( newsz - p->len ); 
            p->len=newsz;
            rc = CFG_CHANGE;
            break;
        }
    }

    if (rc == CFG_ERANGE)
    {
        CFG_UNLOCK();
        diag_printf("CFG_set: list full, cid:%08x refused\n", (int)cid);
        goto out;
    }

    if (rc < 0)
        cfg_log("CFG_set:not found cid:%x\n", (int)cid);
    else
    {
        cfg_log("CFG_set: %s [%d] cid=%x,@ %x\n", result_str[rc], i, (int)cid, (p+1)); 
        /* val may end right after its terminator: newsz is rounded to a word */
        if (rc != CFG_OK)
        {
            memcpy((p+1), val, copy);
            memset((char *)(p+1) + copy, 0, newsz - copy);
        }
        lastp = (cfgobj *)( (unsigned int) cfg_list.head +  cfg_list.len ) ;
        lastp->cid = CFG_ID_END ;
    }
    CFG_UNLOCK();


    if ( CFG_ID_MOD(id) >= CFG_ID_HW )
    {
        CFG_set2(id, val);
    }

out:
    if (rc == CFG_OK)
    {
        cfg_log("CFG_set: same cid:%08x\n", id );
    }
    else
    {
        cfg_log("CFG_set: rc=%d cid:%08x\n", rc, id );
    }

    if (rc > CFG_OK)
	{
		if (event)
    		set_event(cid);
        cfg_count_update(cid);
	}
    else
        return rc;

    return rc;
}


int CFG_set(int id, void *val)
{
	return cfg_set(id,val,1);
}


int CFG_set_no_event(int id, void *val)
{
	return cfg_set(id,val,0);
}


//------------------------------------------------------------------------------
// FUNCTION
//
//  CFG_set2
//
//------------------------------------------------------------------------------
// DESCRIPTION
//      set the config value to the boot parameter
//
//------------------------------------------------------------------------------
// PARAMETERS
//      id : the obj id, val: the return value
//
//------------------------------------------------------------------------------
// RETURN
//     =0 : ok ,  1 : new val, < 0 : not found
//------------------------------------------------------------------------------
int CFG_set2(int cid, void *val)
{
    cfgobj *p, *lastp;
    int rc=-1;
    int newsz;
 
    if (!cid_ok(cid))
    {
        cfg_log("CFG_set: invalid id: %08x\n", cid);
        return rc;
    }

    switch ( CFG_ID_TYPE(cid))
    {
        case CFG_TYPE_STR:
            newsz=strlen((char*)val);
            newsz= (newsz+3)&~3;
            break;

        case CFG_TYPE_MAC:
            newsz=8;
            break;

        default:
            newsz=4;
            break;
    }
	
    lastp = (cfgobj *)( (unsigned int) cfg_list_boot.head +  cfg_list_boot.len ) ;
    for (p = cfg_list_boot.head; p <=lastp; 
	    p = (cfgobj*)((unsigned int)(p+1) + (p->len & 0xfc))) {
        if ( p == lastp || (unsigned int)cid < (unsigned int)p->cid) {
	        // insert to the current point
            if (cfg_list_boot.len + sizeof(*p) + newsz > sizeof(cfg_factory_blk)) {
                rc = CFG_ERANGE;
                break;
            }
            // move the current point data with 8+newsz bytes later
            // push the current item (p) to 8+newsz bytes later
            if ( p < lastp )
                memmove( (char*)((unsigned int)(p+1)+newsz), p, (unsigned int) lastp - (unsigned int)p  );
            cfg_list_boot.len += ( sizeof(*p) + newsz ); 
            cfg_list_boot.num ++ ;
            p->cid=cid;
            p->len=newsz;
            memcpy( (p+1), val, newsz );
            rc = CFG_INSERT;
            break;
        } else if ( (int)p->cid==(int)cid ) {
	        // over write
	        int move_len;

            // move something after the current cfg obj
            move_len = (unsigned int) lastp - ((unsigned int)(p+1)+p->len)  ;
            if (newsz == p->len ) {
		        if (newsz == 0 ) {
        	        // null string
                    rc=CFG_OK;
                    break;
                } else if ( CFG_ID_TYPE(cid) == CFG_TYPE_STR ) {
		            // do string compare, if same , don't save
                    if (!strcmp((char*)(p+1), (char*)val)) {
                        rc=CFG_OK;
                        break;
                    }   
                } else if ( !memcmp((p+1), val, newsz) ) {
                    rc=CFG_OK;
                    break;
                }   
                memcpy((p+1), val, newsz);
            } else if (newsz < p->len ) {
                memcpy((p+1), val, newsz);                
                // pull the next item (p+8+p->len) to (p->len - newsz) bytes forward
                memmove( (void *)((unsigned int)(p+1)+newsz), (void *)((unsigned int)(p+1)+p->len), move_len ) ;   /* overlapping */
            } else {
                if (cfg_list_boot.len + (newsz - p->len) > sizeof(cfg_factory_blk)) {
                    rc = CFG_ERANGE;
                    break;
                }
                // push the next item (p+8+p->len) to (newsz - p->len) bytes later
                memmove((void *)((unsigned int)(p+1)+newsz), (void *)((unsigned int)(p+1)+p->len), move_len );
                memcpy((p+1), val, newsz);
            }
            cfg_list_boot.len += ( newsz - p->len ); 
            p->len=newsz;
            rc = CFG_CHANGE;
            break;
        } 
    }

    if (rc == CFG_ERANGE) {
        diag_printf("CFG_set2: factory block full, cid:%08x refused\n", cid);
        return rc;
    }

    if (rc == CFG_CHANGE || rc == CFG_INSERT) {
	    /*  Write to flash  */
            CFG_LOCK();
	    flsh_erase(flsh_cfg_boot_off, cfg_list_boot.len);
	    flsh_write(flsh_cfg_boot_off, (unsigned int)cfg_list_boot.head, cfg_list_boot.len);
	    CFG_UNLOCK();
    }

    return rc;
}


//------------------------------------------------------------------------------
// FUNCTION
//
//  CFG_set_str
//
//------------------------------------------------------------------------------
// DESCRIPTION
//      set the config value to the cfgobj list, from the string
//
//------------------------------------------------------------------------------
// PARAMETERS
//      id : the obj id, val: the return value
//
//------------------------------------------------------------------------------
// RETURN
//     =0 : ok ,  1 : new val, < 0 : not found
//------------------------------------------------------------------------------
int CFG_set_str(int id, char *str)
{
    int rc;

    if (str==0)
        return CFG_ETYPE;

	if ((CFG_ID_TYPE(id)!=CFG_TYPE_STR) && strlen(str)==0)
	{	// since it's null, delete this entry
		return CFG_rm(id);
	}

    switch ( CFG_ID_TYPE(id) )
    {
        case CFG_TYPE_STR:
            if (!strcmp(str, "null"))   // this is a special case
                rc=CFG_set(id, "");
            else
                rc=CFG_set(id, str);
            break;

        case CFG_TYPE_MAC:
            {
                struct ether_addr *maca;
                maca=ether_aton(str);
                if (maca)   // if convert ok
                    rc=CFG_set(id, maca);
                else
                    rc=CFG_ETYPE;
            }
            break;

        case CFG_TYPE_INT:
            {
#if 1
                int t=atoi(str);
                rc=CFG_set(id, (void*)&t);
#else
                char *ep;
                unsigned long t = strtoul(str, ep , 10);
                if (ep != str ) // ok
                    rc=CFG_set(id, (void*)&t);
                else
                    rc=CFG_ETYPE;
#endif
            }
            break;

        case CFG_TYPE_IP:
            {
                struct in_addr addr;
                if (inet_aton(str, &addr)) // if convert ok
                    rc=CFG_set(id, &addr);
                else
                    rc=CFG_ETYPE;
            }
            break;

        default:
            rc=CFG_ETYPE; // unknown
            break;
    }
    return rc;
}


//------------------------------------------------------------------------------
// FUNCTION
//
//  CFG_del
//
//------------------------------------------------------------------------------
// DESCRIPTION
//      delete the config obj from the cfgobj list
//
//------------------------------------------------------------------------------
// PARAMETERS
//      id : the obj id, val: the return value
//
//------------------------------------------------------------------------------
// RETURN
//     =0 : ok ,  1 : new val, < 0 : not found
//------------------------------------------------------------------------------
int cfg_del(int id, int adj)
{
    cfgid cid=(cfgid)id;
    cfgobj * p, *endp ;
    int rc = CFG_NFOUND;
    int obsz;

    /* the list is shifted in place, as in cfg_set: find and move as one step, or a
     * CFG_set of another thread in between damages the list */
    CFG_LOCK();
    p=cfg_find((char *)cfg_list.head, cfg_list.len, id);
    if (!p)
        goto err1 ;

    endp = (cfgobj *)( (unsigned int) cfg_list.head +  cfg_list.len) ;
    obsz=sizeof(*p) + p->len ;
    cfg_log("CFG_del: remove cid=%x,@ %x\n", (int)cid, (p+1));
    memmove( p, (void*)((unsigned int)(p+1)+p->len), (unsigned int)endp - (unsigned int)p - obsz );
    cfg_list.len -= obsz; 
    cfg_list.num-- ;
    rc = CFG_OK;
	cfg_count_update(cid);

    if (adj)
    {
        for ( ;  p < endp ; p=(cfgobj*)((unsigned int)(p+1)+p->len ) )
        {
            if ((p->cid&0xffffff00) == (cid&0xffffff00)) // same group
            {
                if ( CFG_ID_IDX(p->cid) > CFG_ID_IDX(cid) )  // adjust the later's index
                    p->cid--;
            }
            else
                break;
        }
    }
err1:
    CFG_UNLOCK();
    if (rc)
        cfg_log("CFG_get:not found cid:%x\n", (int)cid);
	
	set_event(cid);
	
    return rc;
}


//------------------------------------------------------------------------------
// FUNCTION
//
//  CFG_del
//
//------------------------------------------------------------------------------
// DESCRIPTION
//      delete the config obj from the cfgobj list, and adjust the array index
//
//------------------------------------------------------------------------------
// PARAMETERS
//      id : the obj id, val: the return value
//
//------------------------------------------------------------------------------
// RETURN
//     =0 : ok ,  1 : new val, < 0 : not found
//------------------------------------------------------------------------------
int CFG_del(int id)
{
    return cfg_del(id, 1);  // adjust the orginal array index
}


//------------------------------------------------------------------------------
// FUNCTION
//
//  CFG_rm
//
//------------------------------------------------------------------------------
// DESCRIPTION
//      remove
//
//------------------------------------------------------------------------------
// PARAMETERS
//      id : the obj id, val: the return value
//
//------------------------------------------------------------------------------
// RETURN
//     =0 : ok ,  1 : new val, < 0 : not found
//------------------------------------------------------------------------------
inline int CFG_rm(int id)
{
    return cfg_del(id, 0);  // do'nt adjust the orginal array index
}


static int cid_ok(int id)
{
    int j;
    if (id==0)
        return 0;
    for (j=0; j<CFG_ID_STR_NUM; j++)
    {
        if ((id&0xffffff00) == cfgid_str_table[j].id)
            return 1;
    }
    return 0;
}


//------------------------------------------------------------------------------
// FUNCTION
//
//  CFG_parse
//
//------------------------------------------------------------------------------
// DESCRIPTION
//      loading the active config obj to cfgobj list
//
//------------------------------------------------------------------------------
// PARAMETERS
//      from: read len bytes from here
//      cfg_lp: write to there
//------------------------------------------------------------------------------
// RETURN
//     >0 : the last position,  < 0 : error
//------------------------------------------------------------------------------
static int cfg_parse(char *from, int len, struct cfgobj_list_t *cfg_lp)
{
    cfgobj * p, *wp, *endp;
    int wlen, num;
    int rc=0;   

    wlen=num=0;

    cfg_log("cfg_parse: read %d bytes\n", len );

    endp = (cfgobj *) ((unsigned int)from +  len ) ;

    for ( p=(cfgobj *)from, wp=(cfgobj *) ((char*)cfg_lp->head+cfg_lp->len);
          p < endp ;
            p=(cfgobj*)((unsigned int)(p+1)+p->len) )
    {
        int tlen=sizeof(cfgobj)+ p->len;
        if ((p->cid == CFG_ID_END ) || (p->len & 3 ) )
        	break;
        else
        if ((cid_ok(p->cid)) || (p->cid == CFG_SYS_FMW_IDSTR))
        {
            if ( tlen > (sizeof(cfgobj)+CFG_MAX_OBJ_SZ ) )
            {
                diag_printf("cfg_parse: cid %x - err len: %d\n", p->cid, tlen - sizeof(cfgobj) );
                break;
            }
            /* no partial load: num and len are left as they were */
            if (cfg_lp->len + wlen + tlen + sizeof(cfgobj) > CFG_OBJ_SIZE)
            {
                diag_printf("cfg_parse: list full at cid %x\n", p->cid);
                return CFG_ERANGE;
            }
            num++;
            wlen+=tlen;
            memcpy(wp, p, tlen);
            wp=(cfgobj*)((unsigned int)wp + tlen );
        }
    }

    cfg_lp->num += num;
    cfg_lp->len += wlen;

    if (wlen==0)
    {
        diag_printf("cfg_parse: null config!\n");
        rc=-1;
    }
    else
        diag_printf("cfg_parse: add cfg item=%d (%d bytes)\n", num, wlen);

    return rc;

}


//------------------------------------------------------------------------------
// FUNCTION
//
//  CFG_parse_wlan
//
//------------------------------------------------------------------------------
// DESCRIPTION
//
//      load the cfgobj list and parse WIFI configuration into the array which WIFI driver uses.
//
//------------------------------------------------------------------------------
// PARAMETERS
//     
//
//------------------------------------------------------------------------------
// RETURN
//     =0 : ok ,  < 0 : fail
//------------------------------------------------------------------------------
/* used when there is no memory for the profile at the start: the driver still gets a whole
 * one, with a hidden network that nobody can join */
static char wlan_prof_fallback[] =
	"#The word of \"Default\" must not be removed\nDefault\n"
	"BssidNum=1\nSSID1=profile-error\nHideSSID=1\nAuthMode=WPA2PSK\nEncrypType=AES\nAccessPolicy0=1\n";

/* the Wi-Fi profile of the settings into out, whole lines only; returns the length it needs,
 * without the final NUL. It is written only when size holds all of it */
static int wlan_profile(struct cfgobj_list_t *cfg_lp, char *out, int size)
{
	static const char head[] = "#The word of \"Default\" must not be removed\nDefault\n";
	cfgobj *wp, *endp;
	char num[16];
	const char *str, *val;
	int need = sizeof(head) - 1;

	if (need < size)
		memcpy(out, head, sizeof(head));

	endp = (cfgobj *) ((char *)cfg_lp->head + cfg_lp->len);

	for (wp = (cfgobj *)(cfg_lp->head); wp < endp;
		wp = (cfgobj *)((char *)(wp+1) + wp->len))
	{
		int n, v;

		if (!cid_ok(wp->cid))
			continue;
		str = CFG_id2str(wp->cid);
		if (strstr(str, "WLN") == NULL)
			continue;
		switch (CFG_ID_TYPE(wp->cid))
		{
		case CFG_TYPE_STR:
			val = wp->len ? (char *)(wp+1) : "";
			break;
		case CFG_TYPE_MAC:
			val = (char *)ether_ntoa((struct ether_addr *)(wp+1));
			break;
		case CFG_TYPE_INT:
			sprintf(num, "%d", *(int *)(wp+1));
			val = num;
			break;
		case CFG_TYPE_IP:
			val = inet_ntoa(*(struct in_addr *)(wp+1));
			break;
		default:
			val = (char *)(wp+1);
			break;
		}
		str += 4;
		n = strlen(str);
		v = strlen(val);
		if (need + n + v + 2 < size) {
			memcpy(out + need, str, n);
			out[need + n] = '=';
			memcpy(out + need + n + 1, val, v);
			out[need + n + 1 + v] = '\n';
			out[need + n + v + 2] = 0;
		}
		need += n + v + 2;
	}
	return need;
}

/* The profile the driver reads is wlanbuf. Its length depends on the settings (a restored file
 * may hold long values), so it is sized for them. 0 also when there is no memory: the previous
 * profile or the fallback stays, and a failure here would make CFG_load drop good settings */
int CFG_parse_wlan(struct cfgobj_list_t *cfg_lp)
{
	static int wlanbuf_size;
	int need;

	if(cfg_lp->head == NULL)
		return -1;

	need = wlan_profile(cfg_lp, NULL, 0) + 1;
	if (need > wlanbuf_size) {
		int size = need < 7200 ? 7200 : need;	/* room for later changes */
		char *buf = malloc(size);

		if (buf == NULL) {
			diag_printf("cfg_parse_wlan: no memory for a %d byte Wi-Fi profile, not applied\n", need);
			if (wlanbuf == NULL)
				wlanbuf = (unsigned char *)wlan_prof_fallback;
			return 0;
		}
		if (wlanbuf != (unsigned char *)wlan_prof_fallback)
			free(wlanbuf);
		wlanbuf = (unsigned char *)buf;
		wlanbuf_size = size;
	}
	wlan_profile(cfg_lp, (char *)wlanbuf, wlanbuf_size);

	diag_printf("cfg_parse_wlan: parse %d bytes!\n", need - 1);

	return 0;
}


//------------------------------------------------------------------------------
// FUNCTION
//
//  cfg_init_header
//
//------------------------------------------------------------------------------
// DESCRIPTION
//
//  Describe the purpose of this function.
//
//------------------------------------------------------------------------------
// PARAMETERS
//
//  parm1:  description of parameter 1
//
//------------------------------------------------------------------------------
// RETURN
//
//  NONE
//
//------------------------------------------------------------------------------
void cfg_init_header(void)
{
    cfg_list.len = cfg_list.num =  0 ;
    cfg_list.head = (cfgobj *) &cfg_data[0];
    {
        unsigned int val=CFG_HEADER_MAGIC;
        CFG_set(CFG_ID_HEADER , &val  ) ;
        val = 0 ;
        CFG_set(CFG_ID_CHKSUM , &val  ) ;
    }
}


//------------------------------------------------------------------------------
// FUNCTION
//
//  cfg_load_static
//
//------------------------------------------------------------------------------
// DESCRIPTION
//      loading static (read-only) information
//      load read-only status, h/w info
//
//------------------------------------------------------------------------------
// PARAMETERS
//
//------------------------------------------------------------------------------
// RETURN
//     =0 : ok ,  < 0 : not found
//------------------------------------------------------------------------------
int cfg_load_static(void)
{
    char buf[80];
    int o_num=cfg_list.num;
    int o_len=cfg_list.len;
    
    /*  load some static info from flash */
    cfg_parse((char*)cfg_list_boot.head, cfg_list_boot.len, &cfg_list);

    // s/w version
    CFG_set(CFG_STS_FMW_VER, &sys_sw_version);

    // build info
    sprintf(buf, " %s", time2string(sys_build_time));
    CFG_set(CFG_STS_FMW_INFO, buf);

	if (_cfgfmw_idstr != NULL)
		CFG_set(CFG_SYS_FMW_IDSTR, _cfgfmw_idstr);

    diag_printf("cfg_load_static: read-only %d items(%d bytes) into ram\n", cfg_list.num - o_num, cfg_list.len- o_len );
    return 0;
}


//------------------------------------------------------------------------------
// FUNCTION
//
//  CFG_load
//
//------------------------------------------------------------------------------
// DESCRIPTION
//      loading the active config obj to cfgobj list
//
//------------------------------------------------------------------------------
// PARAMETERS
//      id : the profile id
//
//------------------------------------------------------------------------------
// RETURN
//     =0 : ok ,  < 0 : not found
//------------------------------------------------------------------------------
int CFG_load(int id)
{
	int rc=0;
	int len;
	cfgobj * p;
	cfgobj * ep;
	unsigned int chksum, org_sum;
	unsigned int endp;
	int found;
	unsigned char valbuf[128];
	char *cfgbuf;
	 /*Auto SSID*/
	unsigned char val[255],wlan_mac[7];
	val[0] = '\0';
	char ssid[255];
	
	cfg_list.num = cfg_list.len = 0;
	cfg_list.head = (cfgobj*)&cfg_data[0];   

	if ((cfgbuf = malloc(flsh_cfg_sz)) == NULL)
		return -1;
    
	/*  Load system  configuration to buffer */
	if ((rc = flsh_read(flsh_cfg_off, cfgbuf, flsh_cfg_sz)) != 0) {
		diag_printf("[CFG]: Load sysconf failed. err=%d\n", rc);
		goto errout;
	}                                                  

retry:
	cfg_list.num = cfg_list.len = 0;
	p = (cfgobj *)cfgbuf;
	endp = (unsigned int) (cfgbuf + flsh_cfg_sz);
	cfg_flash.offset = flsh_cfg_off ;
	cfg_flash.len = len=flsh_cfg_sz;
	found=0;
	while ( len > 1024 && !found )  // minimum cfg size
	{
		p = cfg_find( (char*)p , len,  CFG_ID_HEADER );
		if ( p==0 )
			break;

		// new search length
		len = endp - (unsigned int) p ;

		if ( p->len == 4  && *(unsigned int*)(p+1) == CFG_HEADER_MAGIC )
		{
			found=1;
			// remember where is the data start
			cfg_flash.offset = (unsigned int) p - (unsigned int)cfgbuf;

			len = endp - (unsigned int) p ;
			ep = cfg_find( (char*)p, len, CFG_ID_CHKSUM );
			if ( !ep ) {
				/* save interrupted before the checksum object: not a whole record
				 * (cfg_flash.len stays at the window size: the next write erases) */
				diag_printf("CFG_load: Error, No chksum found\n");
				rc = CFG_ETYPE;
				goto errout;
			}
			cfg_flash.len = (unsigned int ) ep - (unsigned int) p + (sizeof(*p) + 4) ;
			
			diag_printf("CFG_load: flash offset=%04x, len=%04x\n", cfg_flash.offset, cfg_flash.len );	 
			break;
		}
	}
	
	if (!found) {
		rc = CFG_ETYPE ;
		goto errout;
	}

	rc=cfg_parse( (char*) p , cfg_flash.len, &cfg_list );
	diag_printf("CFG_load: flash read %d items(%d bytes) into ram\n", cfg_list.num, cfg_list.len );
	if (rc != 0) {
		goto errout;
	}

	len=(unsigned int)ep - (unsigned int)p ;
	chksum = chk_sum( (int*)p, len );
	CFG_get(CFG_ID_CHKSUM, &org_sum);
	if (org_sum != chksum )
	{
		diag_printf("CFG_load: Chksum err,org=%08x, calculated=%08x\n", org_sum, chksum);
		/* damaged copy: prefer the backup copy, if any (otherwise as before) */
		if (!cfg_from_backup) {
			rc = CFG_ETYPE;
			goto errout;
		}
	}

	if (_cfgfmw_idstr != NULL) {
		valbuf[0] = 0;
		if ((CFG_get(CFG_SYS_FMW_IDSTR, valbuf) < 0) || strcmp(_cfgfmw_idstr, valbuf) != 0) {
			diag_printf("CFG: incorrect CFG ID. Force factory default\n");
			rc = CFG_EIDSTR;
			goto errout;
		}
	}

	cfg_load_static();    

	diag_printf("CFG_load: total %d items(%d bytes)\n", cfg_list.num, cfg_list.len );

#ifdef CONFIG_WIRELESS
	CFG_get_str(CFG_WLN_AutoSSID, val);
// 	if (strcmp(val, "") == 0)
// 	{
// 		diag_printf("AutoSSID Faill!\n");
// 		return 0;
// 	}
// 	
	if(atoi(val)==0)
	{
		diag_printf("AutoSSID Start!\n");
		memset(wlan_mac, 0 ,sizeof(wlan_mac));
		CFG_get_mac(2, &wlan_mac);

		diag_printf("wlan_mac:%02x:%02x:%02x:%02x:%02x:%02x\n"
		,wlan_mac[0]
			,wlan_mac[1]
			,wlan_mac[2]
			,wlan_mac[3]
			,wlan_mac[4]
			,wlan_mac[5]);


		memset(val, 0 ,sizeof(val));
		memset(ssid, 0 ,sizeof(ssid));
		memset(valbuf, 0 ,sizeof(valbuf));
		/* get ssid */
		CFG_get_str(CFG_WLN_SSID1, val);
		
		/* format ssid */
		sprintf(valbuf, "%s",val);
		strcat(ssid,valbuf);
		strcat(ssid,"-");
		int i;
		/* Full Wi-Fi MAC without colons: Extender-A03E9C1D0E54 */
		for(i=0;i<=5;i++)
		{
			if(wlan_mac[i]!=0)
			{
			sprintf(valbuf, "%02X",wlan_mac[i]);
			strcat(ssid,valbuf);
			}
			else
			{
			strcat(ssid,"00");
			}

		}
		diag_printf("New SSID=%s!\n",ssid);
		CFG_set(CFG_WLN_SSID1, ssid);
		CFG_set(CFG_WLN_AutoSSID,"1");
		CFG_commit(CFG_DELAY_EVENT);
	}
	
	rc = CFG_parse_wlan(&cfg_list);
	if (rc != 0) 
	{
		diag_printf("Parsing WIFI configuration fails!!\n"); 
      		goto errout;
    	}
	else
		diag_printf("Parsing WIFI configuration succeeds\n");
#endif

errout:
	if (rc && !cfg_from_backup && cfgbuf != NULL) {
		/* main copy missing or invalid: try the backup copy (cfg/cfg_backup.c) */
		extern int cfg_backup_read(char *buf, unsigned int sz);
		int had_items = cfg_list.num;
		if (cfg_backup_read(cfgbuf, flsh_cfg_sz) == 0) {
			diag_printf("CFG_load: main copy not valid (%d), using the backup copy\n", rc);
			cfg_from_backup = 1;
			rc = 0;
			goto retry;
		}
		if (rc == CFG_ETYPE && had_items) {
			/* only a bad checksum and no backup copy: as before, use it;
			 * reading the backup may already have overwritten cfgbuf before finding the
			 * bad CRC, so the main copy is read again */
			if (flsh_read(flsh_cfg_off, (unsigned int)cfgbuf, flsh_cfg_sz) == 0) {
				diag_printf("CFG_load: no backup copy, keeping the loaded configuration\n");
				cfg_from_backup = -1;
				rc = 0;
				goto retry;
			}
		}
	}
	if (!rc && cfg_from_backup == 1) {
		/* offset and length found above are those of the backup copy: the main one is
		 * not valid, so the next save must erase its window and not append to it */
		cfg_flash.offset = 0;
		cfg_flash.len = flsh_cfg_sz;
	}
	if (cfgbuf != NULL)
		free(cfgbuf);
	cfg_update_cnt = cfg_state_cnt = 0;   // reset to zero 

	return rc;
}

//------------------------------------------------------------------------------
// FUNCTION
//
//  CFG_write_prof
//
//------------------------------------------------------------------------------
// DESCRIPTION
//      set the config value to the cfgobj list
//
//------------------------------------------------------------------------------
// PARAMETERS
//      id : the obj id, val: the return value
//
//------------------------------------------------------------------------------
// RETURN
//     =0 : ok ,  < 0 : not found
//------------------------------------------------------------------------------
int CFG_write_prof(char * file, int max)
{
    cfgobj_list snap, * list=&snap;
    char *copy = NULL;
    int tries, size;
    cfgobj * p, *endp;
    cfgid cid;
    int i;
	int optr=0;

    memset(&snap, 0, sizeof(snap));
    if (cfg_list.head==0)
    {
        cfg_log("CFG_write_prof:null cfg_data\n");
        return -1;
    }

	if (max < 500)
	{
		cfg_log("CFG_write_prof:buf too small\n");
		return -1;
	}

    /* The list is formatted from a copy taken in one step under the lock: a CFG_set of
     * another thread moves it, and the text would miss settings without any error */
    for (tries = 0; tries < 3 && !copy; tries++) {
        size = cfg_list.len;
        copy = malloc(size + 1);
        if (!copy)
            break;
        CFG_LOCK();
        if (cfg_list.len <= size) {
            memcpy(copy, cfg_list.head, cfg_list.len);
            snap.head = (cfgobj *)copy;
            snap.len = cfg_list.len;
            snap.num = cfg_list.num;
            CFG_UNLOCK();
        }
        else {
            CFG_UNLOCK();
            free(copy);
            copy = NULL;
        }
    }
    if (!copy)
    {
        diag_printf("CFG_write_prof: no copy of the settings\n");
        return -1;
    }
    p=list->head;

    optr+=sprintf(file+optr,"%s\n", CFG_PROFILE_HEADER);
    optr+=sprintf(file+optr,"%s\n", CFG_PROFILE_VER);

    endp = (cfgobj *) ((unsigned int)list->head +  list->len ) ;
    for (i=0; (i < list->num) && ( p < endp ) && (optr<max);
            i++,
            p=(cfgobj*)((unsigned int)(p+1)+ p->len ) )
    {
        cid=p->cid;
        
        if ( cid >= CFG_ID_CHKSUM  || cid <= CFG_ID_HEADER )
            continue;

        if (!cid_ok(cid))
            break;

        cfg_log("CFG_write_prof: wr cid=%08x,@ %08x=%08x\n", cid, p+1,*((int*)(p+1)) );

        if (cid == (CFG_DNS_SVR+1))
            optr+=sprintf(file+optr,"DNS_SRV1=");
        else if (cid == (CFG_DNS_SVR+2))
            optr+=sprintf(file+optr,"DNS_SRV2=");
        else
            optr+=sprintf(file+optr,"%s=", CFG_id2str(cid));

        switch ( CFG_ID_TYPE(cid) )
        {
            case CFG_TYPE_MAC:
                optr+=sprintf(file+optr, "%s\n", ether_ntoa( (struct ether_addr *)(p+1)) );
                break;

            case CFG_TYPE_IP:
                optr+=sprintf(file+optr, "%s\n", inet_ntoa( *(struct in_addr *)(p+1)) );
                break;

            case CFG_TYPE_INT:
                optr+=sprintf(file+optr, "%d\n", *(int *)(p+1) );
                break;

            case CFG_TYPE_STR:
                if ( p->len )
                    optr+=sprintf(file+optr, "%s\n", (char *)(p+1) );
                else
                    optr+=sprintf(file+optr, "\n" );
                break;

            default:
                optr+=sprintf(file+optr, "%s\n", (char *)(p+1));
                break;
        }
    }
    /* stopped at max with settings left: the copy would end in the middle of the list
     * (a restore would silently drop the rest); the read-only items after the checksum
     * are never written, so only a writable one left counts */
    if (optr >= max) {
        for (; (i < list->num) && ( p < endp ); i++, p=(cfgobj*)((unsigned int)(p+1)+ p->len ) ) {
            cid=p->cid;
            if ( cid >= CFG_ID_CHKSUM  || cid <= CFG_ID_HEADER )
                continue;
            if (!cid_ok(cid))
                break;
            diag_printf("CFG_write_prof: settings longer than %d bytes\n", max);
            free(copy);
            return -1;
        }
    }
    optr+=sprintf(file+optr,"\n");

    cfg_log("CFG_write_prof: %d items!, size=%d\n", i, optr);
    free(copy);

    return optr;
}


//------------------------------------------------------------------------------
// FUNCTION
//
//  CFG_read_prof
//
//------------------------------------------------------------------------------
// DESCRIPTION
//      read the config variables from the profile
//
//------------------------------------------------------------------------------
// PARAMETERS
//      data: the data buf , file: from this file
//
//------------------------------------------------------------------------------
// RETURN
//     =0 : ok ,  < 0 : not found
//------------------------------------------------------------------------------
int CFG_read_prof(char * file, int size)
{
	char line[300], *sp, *ep;
    char *var, *val;
    cfgid cid;
    int rc=0;
	int len;
	int num=0;
	int routes=0;
	struct rt_route route;
	struct ether_addr *mac;

	for (sp=ep=file;(ep < (file+size));)
	{
		for (sp=ep;(*ep!=0x0d)&&(*ep!=0x0a)&&(ep<(file+size));ep++);
		len=ep-sp;
		if (len>299) break;
		memcpy(line, sp, len);
		line[len]=0;

		while(*ep && (*ep==0x0d || *ep==0x0a)) ep++; //eat to end of line

		var = line;
		/* skip space */
		while(*var && isspace(*var)) var++;
		/* skip comment */
		if(*var == '#' ) continue;

        val=strchr( (const char*)var, '=' );    // found the '='
        if ( val == NULL )
			continue;
        *val=0;                 // cut the var name;
        val++;

        if (strncmp(var, "DNS_SRV1", 8) == 0)
            cid=CFG_DNS_SVR+1;
        else if (strncmp(var, "DNS_SRV2", 8) == 0)	
            cid=CFG_DNS_SVR+2;
        else
	        cid=CFG_str2id(var);

        /* a backup of 3.6.26 or older wrote the static routes as UNKNOWN=, in their order */
        if (cid==0 && !strcmp(var, "UNKNOWN") && routes < RT_ROUTES_MAX && !rt_entry_parse(val, &route))
            cid=CFG_RT_ENTRY + ++routes;

        if (cid==0) continue; // a invalid cfgid, skip

		switch ( CFG_ID_TYPE(cid) )
		{
                case CFG_TYPE_STR:
                    if (CFG_set(cid, (void*)val) < 0)
                        rc=-1;
                    break;

                case CFG_TYPE_MAC:
                    {
			    mac = ether_aton(val);
			    if (mac && CFG_set(cid, mac) < 0)
				    rc=-1;
                    }
                    break;

                case CFG_TYPE_INT:
                    {
                        int d=atoi(val);
                        if (CFG_set(cid, (void*)&d ) < 0)
                            rc=-1;
                    }
                    break;

                case CFG_TYPE_IP:
                    {
                        struct in_addr addr;
                        if (inet_aton(val, &addr) && CFG_set(cid,(void*)&addr ) < 0) // only correct then save
                            rc=-1;
                    }
                    break;

		} //switch
		num++;
	}
    if (rc)
        diag_printf("CFG_read_prof: setting refused\n");
	else
		diag_printf("CFG_read_prof %d items\n", num);

    return rc;
}


//------------------------------------------------------------------------------
// FUNCTION
//      CFG_str2id
//
//------------------------------------------------------------------------------
// DESCRIPTION
//      mapping the sting to the cfgid
//
//------------------------------------------------------------------------------
// PARAMETERS
//      the config variable
//
//------------------------------------------------------------------------------
// RETURN
//      the cfgid in (int) format.
//
//------------------------------------------------------------------------------
static int cfg_name_id(const char *var, int len)
{
    int i;

    for (i=0; i<CFG_ID_STR_NUM; i++)
    {
		if (!strncmp(var, cfgid_str_table[i].str, len) && !cfgid_str_table[i].str[len])
			return cfgid_str_table[i].id;
    }

    return 0;
}

/* NAME, or NAME.n for the entry n (1-255) of an indexed key. The dot keeps the names apart
 * from the NAME1 lines of profile.txt (SYS_ADMPASS1 and so on), which stay ignored */
int CFG_str2id(char * var)
{
    const char *dot;
    char *end;
    long n;
    int id=cfg_name_id(var, strlen(var));

    if (id || (dot=strchr(var, '.')) == NULL || !isdigit((unsigned char)dot[1]))
        return id;
    n=strtol(dot+1, &end, 10);
    id=cfg_name_id(var, dot-var);
    if (*end || n<1 || n>255 || !id || CFG_ID_IDX(id))
        return 0;

    return id + n;
}


//------------------------------------------------------------------------------
// FUNCTION
//  CFG_id2str
//
//------------------------------------------------------------------------------
// DESCRIPTION
//      mapping the cfgid to the config variable string
//
//------------------------------------------------------------------------------
// PARAMETERS
//      the cid in int format.
//
//------------------------------------------------------------------------------
// RETURN
//      the var string
//
//------------------------------------------------------------------------------
char * CFG_id2str(int id)
{
    static char str[48];
    int i;
    int index;
    int found=0;

	for (i = 0; i<CFG_ID_STR_NUM; i++)
	{
		if (id == cfgid_str_table[i].id)
		{
			sprintf(str, "%s", cfgid_str_table[i].str );
			found++;
			break;
		}
	}

    /* an entry of an indexed key (static routes, leases): the name of the key and the index */
    for (i = 0; !found && CFG_ID_IDX(id) && i<CFG_ID_STR_NUM; i++)
    {
		if ((id - CFG_ID_IDX(id)) == cfgid_str_table[i].id)
		{
			snprintf(str, sizeof str, "%s.%d", cfgid_str_table[i].str, CFG_ID_IDX(id));
			found++;
		}
	}

    if (!found)
        sprintf(str, "UNKNOWN" );

    return str;
}


static void cfg_flsh_init(void)
{	
	if (cfg_inited)	
		return ;
	flsh_init();
	flsh_cfg_sz = CFG_FLSH_CONF_SZ;

	switch (pFlsh->type)
	{
		case F_BOOT_SEC_BOT:
			flsh_cfg_off = CFG_FLSH_CONF_LOC_BOT ;
			flsh_cfg_boot_off = CFG_FLSH_BOOT_LOC_BOT ;
			flsh_cfg_fwm_off = CFG_FLSH_FMW_LOC_BOT ;
			flsh_cfg_fwm_sz = pFlsh->size - CFG_FLSH_FMW_LOC_BOT ;
			break;
		case F_BOOT_SEC_TOP:
			flsh_cfg_off = pFlsh->size - CFG_FLSH_CONF_SZ; //top most block
			flsh_cfg_boot_off = CFG_FLSH_BOOT_LOC_TOP;
			flsh_cfg_fwm_off = CFG_FLSH_FMW_LOC_TOP ;
			flsh_cfg_fwm_sz = flsh_cfg_off - CFG_FLSH_FMW_LOC_TOP ;
			break;
		default: /* eCos SPI flash configuration */
			flsh_cfg_boot_off = CFG_FLSH_BOOT_LOC_NO_BOOT_SEC ;
			flsh_cfg_off = CFG_FLSH_CONF_LOC_NO_BOOT_SEC; //give default
			flsh_cfg_fwm_off = CFG_FLSH_FMW_LOC_NO_BOOT_SEC;
			flsh_cfg_fwm_sz = pFlsh->size - CFG_FLSH_FMW_LOC_NO_BOOT_SEC ;
			flsh_cfg_sz = CFG_FLSH_CONF_SZ_NO_BOOT_SEC ;
			break;
	}

	cfg_list_boot.head = (cfgobj*)cfg_factory_blk;
	cfg_list_boot.num = 0;

	cfg_inited=1;
	
}


//------------------------------------------------------------------------------
// FUNCTION
//  CFG_start
//
//------------------------------------------------------------------------------
// DESCRIPTION
//
//------------------------------------------------------------------------------
// PARAMETERS
//
//------------------------------------------------------------------------------
// RETURN
//
//------------------------------------------------------------------------------
void CFG_start(int cmd)
{
	int err;

	if (cfg_inited)
		return;

	CFG_INIT_LOCK();

	in_application++;
	cfg_flsh_init();
	err=CFG_load(0);

	if (!err && cfg_from_backup == 1) {
		/* repair the main copy from the backup just loaded: as after a
		 * failed write, the next write erases and rewrites the whole window */
		diag_printf("CFG: restoring the main copy from the backup copy\n");
		cfg_flash.offset = 0;
		cfg_flash.len = flsh_cfg_sz;
		CFG_save_user();
	}
	if (err)    // copy the default
	{
		diag_printf("Load default configuration!\n"); 
		CFG_init_prof();
		eventcmd = 0;		// Don't send event
		//CFG_save(0);
	}

}       

        
//------------------------------------------------------------------------------
// FUNCTION
//  CFG_init_prof
//
//------------------------------------------------------------------------------
// DESCRIPTION
//      reset to default
//------------------------------------------------------------------------------
// PARAMETERS
//
//------------------------------------------------------------------------------
// RETURN
//
//------------------------------------------------------------------------------
extern unsigned char profile[];
extern int 	profile_len;

int CFG_init_prof(void)
{
	int err;
	int rc = 0;

	CFG_LOCK();

	cfg_init_header();
	err=CFG_read_prof(&_binary_profile_txt_start[0], (int)&_binary_profile_txt_end[0]-(int)&_binary_profile_txt_start[0]);
	cfg_load_static(); 

	CFG_UNLOCK();

#ifdef CONFIG_WIRELESS
#if defined(RT6352) || defined(MT7620)||defined(CONFIG_MT7628_ASIC)
	CFG_set_str(CFG_WLN_HT_TxStream, "2");
	CFG_set_str(CFG_WLN_HT_RxStream, "2");
#endif /* RT6352 || MT7620||defined(CONFIG_MT7628_ASIC) */
	rc = CFG_parse_wlan(&cfg_list);
	if (rc != 0) 
		diag_printf("Default : parsing WIFI configuration fails!!\n"); 
	else
		diag_printf("Default : parsing WIFI configuration succeeds\n");
#endif
	
    return err;
}


static const char profile_header[] = CFG_PROFILE_HEADER ;
static const char fw_header[] = CFG_FW_HEADER ;
static const char fw_header2[] = CFG_FW_HEADER2 ;
static const char fw_header3[] = CFG_FW_HEADER3 ;

extern int FirstImageSegment;
extern unsigned int write_flsh_cfg_fwm_off;
int cfg_chk_header(int id, char * file)
{
    switch (id)
    {
        case 0: //config profile
            if (memcmp(file, profile_header, CFG_PROFILE_HEADER_LEN)==0)
                return 0;
            else
                return -1;
            break;

        case 1: // firmware
            file += EXTERNAL_SIZE;
		cyg_uint32 hdr;
		memcpy(&hdr, file, sizeof(cyg_uint32));
		// we only need b26 to b31
		if ((hdr & 0xfa000000) == 0x08000000)
			return 0;
		else if ((hdr & 0xfa000000) == 0x10000000)
			return 0;
            break;
    }
    return -1;
}


//------------------------------------------------------------------------------
// FUNCTION
//
//
//------------------------------------------------------------------------------
// DESCRIPTION
//
//------------------------------------------------------------------------------
// PARAMETERS
//
//------------------------------------------------------------------------------
// RETURN
//
//------------------------------------------------------------------------------
extern int flsh_config_is_open(void);

/* One configuration save at a time, for every caller (httpd, its Wi-Fi worker, the group,
 * WireGuard, the CLI, the reset button): the flash write window and cfg_flash are global, so
 * two saves at once could close each other's window or write two records at the same offset.
 * CFG_save writes only for the thread that holds this lock (CFG_save_user): the delayed
 * timeout(CFG_save) of CFG_commit never writes. At a restart only the internal state is
 * written (CFG_save_before_reboot): a user change reaches the flash only by an explicit save. */
static cyg_mutex_t cfg_save_mx;
static volatile int cfg_save_mx_ok;
static volatile cyg_handle_t cfg_save_owner;

static void cfg_save_lock(void)
{
    cyg_scheduler_lock();
    if (!cfg_save_mx_ok) {
        cyg_mutex_init(&cfg_save_mx);
        cfg_save_mx_ok = 1;
    }
    cyg_scheduler_unlock();
    cyg_mutex_lock(&cfg_save_mx);
    cfg_save_owner = cyg_thread_self();
}

static void cfg_save_unlock(void)
{
    cfg_save_owner = 0;
    cyg_mutex_unlock(&cfg_save_mx);
}

/* The restart was refused after CFG_save_before_reboot: without this every later save waits
 * for ever, also the one of the install that would repair an incomplete one. */
void CFG_save_reboot_cancel(void)
{
    if (cfg_save_owner == cyg_thread_self())
        cfg_save_unlock();
}

/* The last whole record in the window after a failed save: cfg_flash then no longer points
 * at it (offset 0, len = window: the next save erases). len 0: none. */
static int cfg_keep_off, cfg_keep_len;

/* 1 if the flash holds a whole record at window offset off: header object first, checksum
 * object last, checksum matching. */
static int cfg_record_ok(int off, int len)
{
    unsigned int w[64], head[3], tail[3], sum=0;
    int pos, n, body = len - (int)(sizeof(cfgobj) + 4);

    if (off < 0 || body < (int)sizeof(head) || (len & 3) || len > (int)flsh_cfg_sz ||
        off > (int)flsh_cfg_sz - len)
        return 0;
    if (flsh_read(flsh_cfg_off + off, (unsigned int)head, sizeof(head)) ||
        flsh_read(flsh_cfg_off + off + body, (unsigned int)tail, sizeof(tail)))
        return 0;
    if (head[0] != CFG_ID_HEADER || head[1] != 4 || head[2] != CFG_HEADER_MAGIC ||
        tail[0] != CFG_ID_CHKSUM || tail[1] != 4)
        return 0;
    for (pos=0; pos<body; pos+=n) {
        n = body-pos;
        if (n > (int)sizeof(w)) n = sizeof(w);
        if (flsh_read(flsh_cfg_off + off + pos, (unsigned int)w, n))
            return 0;
        sum += chk_sum((int *)w, n);
    }
    return sum == tail[2];
}

/* 1 if the window is erased from off for len bytes: a record can be appended there */
static int cfg_area_blank(int off, int len)
{
    unsigned char chunk[64];
    int pos, i, n;

    for (pos = 0; pos < len; pos += sizeof(chunk)) {
        n = len - pos;
        if (n > (int)sizeof(chunk))
            n = sizeof(chunk);
        if (flsh_read(flsh_cfg_off + off + pos, (unsigned int)chunk, n))
            return 0;
        for (i = 0; i < n; i++)
            if (chunk[i] != 0xff)
                return 0;
    }
    return 1;
}

/* Takes the saved DHCP leases out of the snapshot of CFG_save: len bytes of objects followed
 * by the checksum object, which moves down with them. Returns the new len; *dropped: leases. */
static int cfg_drop_leases(char *snap, int len, int *dropped)
{
    cfgobj *p;
    int from, to=0, size;

    *dropped = 0;
    for (from = 0; from < len; from += size) {
        p = (cfgobj *)(snap + from);
        size = sizeof(*p) + p->len;
        if ((p->cid & 0xffffff00U) == (CFG_LAN_DHCPD_DLEASE & 0xffffff00U)) {
            (*dropped)++;
            continue;
        }
        memmove(snap + to, p, size);
        to += size;
    }
    memmove(snap + to, snap + len, sizeof(*p) + 4);
    return to;
}

int CFG_save(int id)
{
    int rc =-1;
    int len;
    cfgobj * p = NULL;
    unsigned int chksum = 0;
    int savep = -1;
    unsigned int old_offset=cfg_flash.offset, old_len=cfg_flash.len;
    unsigned char verify[256];
    int vpos, writing_started=0, verified=0;
    char *snap = NULL;
    int erase;
    int dropped = 0;
    int tries;
    int saved_update = 0, saved_state = 0;

    if (!flsh_config_is_open() || cfg_save_owner != cyg_thread_self()) return -1;

    /* Snapshot of the saved part of the list, taken as one step: a CFG_set of another thread
     * can move the list at any time, so the checksum, the write and the verify all use this
     * copy, and the scheduler stays unlocked during the flash operations. */
    for (tries = 0; tries < 3; tries++) {
        CFG_LOCK();
        p=cfg_find((char*)cfg_list.head, cfg_list.len, CFG_ID_CHKSUM );  // this is the first read-only variable
        len = p ? (int)((unsigned int)p - (unsigned int)cfg_list.head) : 0;
        CFG_UNLOCK();
        if (!p)
            break;
        snap = malloc(len + sizeof(*p) + 4);
        if (!snap)
            break;
        CFG_LOCK();
        p=cfg_find((char*)cfg_list.head, cfg_list.len, CFG_ID_CHKSUM );
        if (p && (int)((unsigned int)p - (unsigned int)cfg_list.head) == len)
        {
            memcpy(snap, cfg_list.head, len + sizeof(*p) + 4);
            /* the changes this record holds: later ones stay pending */
            saved_update = cfg_update_cnt;
            saved_state = cfg_state_cnt;
            /* too large for the window: the settings of the user come before the saved
             * leases, which stay in RAM and are only left out of the record */
            if (len > (int)(flsh_cfg_sz-12))
                len = cfg_drop_leases(snap, len, &dropped);
            chksum=chk_sum((int *)snap, len);
            *(unsigned int*)(p+1) = chksum ;
            p=(cfgobj*)(snap + len);
            *(unsigned int*)(p+1) = chksum ;
            CFG_UNLOCK();
            break;
        }
        CFG_UNLOCK();
        /* the list changed while allocating */
        free(snap);
        snap = NULL;
    }

    if (!p)
    {
        diag_printf("CFG_save: Not found CHKSUM!!!\n");
		goto err ;
    }

    if (len > (flsh_cfg_sz-12) )
    {
        diag_printf("CFG_LEN > %d\n", flsh_cfg_sz);
        goto err;
    }
    if (tries == 3)
    {
        diag_printf("CFG_save: the settings kept changing, not saved\n");
        goto err;
    }
    if (!snap)
    {
        diag_printf("CFG_save: no memory for the snapshot (%d bytes)\n", len);
        goto err;
    }
    if (dropped)
        diag_printf("CFG_save: settings too large, %d saved lease(s) left out\n", dropped);
    diag_printf("CFG_save: write %d bytes to flash:", len);
    diag_printf("CFG_CHKSUM=%08x, len=%d\n", chksum , len);
    len += ( sizeof(*p) + 4) ;


    /* Programming only clears bits, so the new record needs erased flash: after a power
     * loss between an append and the retirement of the old record it is not */
    erase = ( cfg_flash.offset +  cfg_flash.len + len ) > flsh_cfg_sz;
    if (!erase && !cfg_area_blank(cfg_flash.offset + cfg_flash.len, len)) {
        diag_printf("CFG_save: next area not blank\n");
        erase = 1;
    }

    if (erase)
    {
        int cur_off = cfg_flash.offset, cur_len = cfg_flash.len;
        int kept = cur_len == (int)flsh_cfg_sz && cfg_record_ok(cfg_keep_off, cfg_keep_len);

        diag_printf("CFG_save: flsh run-out, erase.\n");
        if (kept) {
            cur_off = cfg_keep_off;
            cur_len = cfg_keep_len;
        }
        /* the erase below leaves no main copy until the new record is written:
         * make sure the backup holds the current record (normally it already
         * does and nothing is written); skipped when there is no known-good record. After
         * a failed save that record is the one remembered then, checked again above */
        if (kept || (cfg_from_backup == 0 && cur_off >= 0 && cur_len > 0 &&
            (unsigned int)cur_len < flsh_cfg_sz &&
            (unsigned int)(cur_off + cur_len) <= flsh_cfg_sz)) {
            if (cfg_backup_write(flsh_cfg_off + cur_off, cur_len)) {
                /* the current record exists nowhere else: a power loss between the erase
                 * and the new record would leave factory defaults. The save is refused
                 * (the next one tries again); after 3 refusals in a row the erase goes
                 * ahead, so a backup sector that keeps failing does not stop every save.
                 * With a main copy loaded from the backup (1) the backup already holds
                 * it; with no good copy at all (-1) there is nothing to keep. */
                if (++cfg_erase_nobak < 3) {
                    diag_printf("CFG: backup copy not written, save refused (%d)\n", cfg_erase_nobak);
                    rc = -1;
                    goto err;
                }
                diag_printf("CFG: backup copy not written before the erase\n");
            }
        }
        cfg_erase_nobak = 0;
        /* scheduler not locked: the erase can take seconds (limit about 4 s), and with the scheduler
         * locked no DSR ran (Wi-Fi and Ethernet receive rings overflowed); the flash layer
         * has its own lock and this save holds cfg_save_mx */
        writing_started=1;
        rc=flsh_erase(flsh_cfg_off, flsh_cfg_sz );
        if (rc)
        {
            goto err;
        }
		
        cfg_flash.offset = 0 ;
    }
    else
    {
        savep = cfg_flash.offset ; // remember where to clear the older header
        cfg_flash.offset = cfg_flash.offset + cfg_flash.len ; // new offset
        diag_printf("CFG_save: old offset=%04x, new=%04x\n", savep, cfg_flash.offset );
    }
    cfg_flash.len = len ;

    writing_started=1;
    rc=flsh_write(flsh_cfg_off + cfg_flash.offset, (unsigned int)snap , len);
    if (rc)
    {
        diag_printf("CFG_save: flw err (%d)\n", rc);
        goto err;
    }
    /* Verify the complete serialized profile before retiring the old one. */
    for (vpos=0; vpos<len; vpos+=sizeof(verify)) {
        int n=len-vpos;
        if(n>sizeof(verify))n=sizeof(verify);
        rc=flsh_read(flsh_cfg_off+cfg_flash.offset+vpos,(unsigned int)verify,n);
        if(rc || memcmp(verify,snap+vpos,n)) { rc=-1; goto err; }
    }
    verified = 1;
    if (savep >= 0 )
    {
        int zero = 0;
        // clear the orginal header's id , so it won't effect the searching
        rc=flsh_write(flsh_cfg_off + savep, (unsigned int)&zero , 4);
        if (!rc) {
            int retired;
            rc=flsh_read(flsh_cfg_off+savep,(unsigned int)&retired,4);
            if (!rc && retired!=0) rc=-1;
        }
    }
    if (!rc) {
        /* backup copy of the live record in sector 0x1F0000 (cfg/cfg_backup.c),
         * appended as a new slot only if it differs from the newest one */
        if (cfg_backup_write(flsh_cfg_off + cfg_flash.offset, cfg_flash.len))
            diag_printf("CFG: backup copy not written\n");
        else
            cfg_from_backup = 0;    /* main copy good again: the copy before an erase is useful again */
    }

err:
    if (snap)
        free(snap);
    if (rc && writing_started) {
        /* keep track of the record that is still whole: the new one if only retiring the
         * old header failed, else the previous one (if the flash still holds it) */
        if (verified) {
            cfg_keep_off = cfg_flash.offset;
            cfg_keep_len = cfg_flash.len;
        }
        else if (old_len < flsh_cfg_sz) {
            cfg_keep_off = old_offset;
            cfg_keep_len = old_len;
        }
    }
    if (!rc)
        cfg_keep_len = 0;
    if (rc) {
        cfg_flash.offset=writing_started ? 0 : old_offset;
        cfg_flash.len=writing_started ? flsh_cfg_sz : old_len;
    }
    /* count the changes as saved only when the record was written: after a refused or failed
     * save they are still pending for the next save (the one before a restart). Only those
     * in the record: others may have arrived during the write (a reload in between has
     * already zeroed the counters) */
    if (!rc) {
        CFG_LOCK();
        cfg_update_cnt = cfg_update_cnt > saved_update ? cfg_update_cnt - saved_update : 0;
        cfg_state_cnt = cfg_state_cnt > saved_state ? cfg_state_cnt - saved_state : 0;
        CFG_UNLOCK();
    }

    return rc;
}


//------------------------------------------------------------------------------
// FUNCTION
//
//
//------------------------------------------------------------------------------
// DESCRIPTION
//
//------------------------------------------------------------------------------
// PARAMETERS
//
//------------------------------------------------------------------------------
// RETURN
//
//------------------------------------------------------------------------------
/* the settings in RAM are not in the flash (a save failed, or a change was applied without one):
 * until the next save that works, a group controller does not hand them out (init/group.c) */
volatile int cfg_user_unsaved;

/* Only this explicit operation opens the bounded configuration write window. */
int CFG_save_user(void)
{
    extern void flsh_config_window(int open);
    int rc;
    cfg_save_lock();
    untimeout(CFG_save,0);
    flsh_config_window(1);
    rc=CFG_save(0);
    cfg_user_unsaved=rc!=0;
    flsh_config_window(0);
    cfg_save_unlock();
    return rc;
}

/* Before a restart only the internal state is kept (see cfg_is_state_key). A user change that
 * was not saved explicitly (CLI set without save, an undone group change...) is dropped: the
 * list is read again from the flash and the current state keys are put back on it. The caller
 * restarts right after, so nothing keeps using the list in between. Returns 1 if the flash
 * has to be written, 0 if nothing (more) has to be saved, -1 if the state could not be
 * kept (no memory): nothing is written then. */
static int cfg_keep_state_only(void)
{
    cfgobj *p, *endp, *snap_p;
    char *snap;
    int len = 0, snap_len = 0;

    if (!cfg_update_cnt)
        return cfg_state_cnt != 0;      /* nothing to drop: the image holds only state changes */

    snap = malloc(cfg_list.len + sizeof(cfgobj));
    if (!snap)
        return -1;
    CFG_LOCK();
    endp = (cfgobj *)((unsigned int)cfg_list.head + cfg_list.len);
    for (p = cfg_list.head; p < endp && p->cid != CFG_ID_END; p = (cfgobj *)((unsigned int)(p + 1) + p->len)) {
        if (cfg_is_state_key(p->cid)) {
            len = sizeof(*p) + p->len;
            memcpy(snap + snap_len, p, len);
            snap_len += len;
        }
    }
    CFG_UNLOCK();
    ((cfgobj *)(snap + snap_len))->cid = CFG_ID_END;

    diag_printf("CFG: %d unsaved change(s) dropped before restart\n", cfg_update_cnt);
    if (CFG_load(0)) {
        free(snap);
        return -1;
    }
    /* state keys that exist only in the flash copy are gone from the live list: remove them */
    for (;;) {
        unsigned int dead = 0;

        CFG_LOCK();
        endp = (cfgobj *)((unsigned int)cfg_list.head + cfg_list.len);
        for (p = cfg_list.head; p < endp && p->cid != CFG_ID_END; p = (cfgobj *)((unsigned int)(p + 1) + p->len)) {
            if (cfg_is_state_key(p->cid) && !cfg_find(snap, snap_len + sizeof(cfgobj), p->cid)) {
                dead = p->cid;
                break;
            }
        }
        CFG_UNLOCK();
        if (!dead || cfg_del(dead, 0))
            break;
    }
    /* put the current state values back: only those that differ from the flash count */
    snap_p = (cfgobj *)snap;
    while (snap_p->cid != CFG_ID_END) {
        CFG_set_no_event(snap_p->cid, (void *)(snap_p + 1));
        snap_p = (cfgobj *)((unsigned int)(snap_p + 1) + snap_p->len);
    }
    free(snap);
    return cfg_state_cnt != 0;
}

/* Before a restart (mon thread): waits for a save in progress, writes the internal state
 * changes (only those, see cfg_keep_state_only) and keeps the lock, so no save can start
 * while the SoC is reset. Not after a firmware install that did not complete. */
void CFG_save_before_reboot(void)
{
    extern void flsh_config_window(int open);
    extern int ramboot_fw_incomplete(void);
    cfg_save_lock();
    if (ramboot_fw_incomplete())
        return;
    if (cfg_keep_state_only() > 0) {
        flsh_config_window(1);
        if (CFG_save(0))
            diag_printf("CFG: save before restart failed\n");
        flsh_config_window(0);
    }
}

int CFG_commit(int id)
{
	int rc=0;
	int update_cnt = 0;
	
	if (cfg_update_cnt)
		/* key name and id only, never the value; the caller address is looked up in the
		 * symbols of the image (xrouter.elf) */
		diag_printf("CFG_commit: %d change(s), last key %s (%08x), flags %x, caller %08x\n",
			cfg_update_cnt, CFG_id2str(cfg_last_cid), cfg_last_cid, id,
			(unsigned int)__builtin_return_address(0));
	if (cfg_verify_flag)
		cfg_verify_chk();

	update_cnt = cfg_update_cnt;

	if (cfg_update_cnt)
	{
		untimeout(CFG_save, 0 );    // cancel the last save command, restart again
		if (id & CFG_COM_SAVE)
			rc=CFG_save(0);
		else
			timeout(CFG_save, 0, CFG_SAVE_TIMEOUT  );
	}
	
	if (!(id & CFG_NO_EVENT) && eventcmd )
	{
		if (id & CFG_DELAY_EVENT)
			timeout(mon_snd_cmd, eventcmd, 1000);
		else
			mon_snd_cmd(eventcmd);
	}
    eventcmd = 0;
    
    return update_cnt;
}

//------------------------------------------------------------------------------
// FUNCTION
//
//
//------------------------------------------------------------------------------
// DESCRIPTION
//
//------------------------------------------------------------------------------
// PARAMETERS
//
//------------------------------------------------------------------------------
// RETURN
//
//------------------------------------------------------------------------------
int CFG_write_image(char * file, int len, int totalLen)
{
    int rc, ok=0;
	unsigned long irqFlags=0;
	static int erase_offset=0;;
	
	if(file == NULL || len <= 0)
		return -3;
	if (erase_offset == 0)
		erase_offset = flsh_cfg_fwm_off;
	
	if(FirstImageSegment)
	{
	    if ( 0!=cfg_chk_header(1, file) )
	    {
	        int i;
	        diag_printf("[CFG] err header id=1, dump:");
	        for (i=0; i<8; i++)
	            diag_printf("%02x ", file[i]&0xff);
	        diag_printf("\n");
	        ok=-3;      // file error
	        return ok;
	    }

		diag_printf("[CFG] FMW sz=%x ,max=%x!\n", totalLen, flsh_cfg_fwm_sz);
	
		if (totalLen > flsh_cfg_fwm_sz )
		{
			return -3;
		}
		
		//??? checksum skip now, todo add checksum in future
		/*if (chk_fmw_hdr(file,len))
		{
			ok=-3;
			return ok;
		}*/
		
	    //diag_printf("[CFG] FMW upload\n");
	    diag_printf("[CFG] FMW upload, sz %d B to flash:\n", totalLen);

		//Here, totalLen use content lenght, it's bigger than actual image length, about 500bytes.
		//For upgrade firmware by segment,we can't get actual image length,until finish write total image.
		//So we use content length from HTTP header to use.
		//HAL_DISABLE_INTERRUPTS(irqFlags);
#if 0		
		    rc=flsh_erase(flsh_cfg_fwm_off, totalLen);
		   diag_printf("\nflsh_erase:ddr[%x],len[%d] Done !!\n",flsh_cfg_fwm_off,totalLen);
		//HAL_RESTORE_INTERRUPTS(irqFlags); 
	        if (rc)
	        {
	            diag_printf("er err %d\n", rc);
	            ok = -3;
				return ok;
	        }	
#endif
	}
	if(write_flsh_cfg_fwm_off < flsh_cfg_fwm_off)//??? todo:add flash range juageemnt to proptect
		panic("write_flsh_cfg_fwm_off error!\n");

	if (erase_offset < write_flsh_cfg_fwm_off + len)
		{
		 rc=flsh_erase(erase_offset, min(65536,totalLen-(erase_offset-flsh_cfg_fwm_off)));
		 if (rc)
	        {
	            diag_printf("er err %d\n", rc);
	            ok = -3;
				return ok;
	        }	
			erase_offset += min(65536,totalLen-(erase_offset-flsh_cfg_fwm_off));
		}
	//HAL_DISABLE_INTERRUPTS(irqFlags);
        rc=flsh_write(write_flsh_cfg_fwm_off, (unsigned int)file, len);
		//diag_printf("flsh_write:next-addr[%x],len[%d]",write_flsh_cfg_fwm_off+len,len);
	//HAL_RESTORE_INTERRUPTS(irqFlags); 

    if (rc)
    {
        diag_printf("wr err %d\n", rc);
        ok = -3;
    }
    else
       ;// diag_printf("OK!\n");
            
    return ok;
}

//------------------------------------------------------------------------------
// FUNCTION
//
//
//------------------------------------------------------------------------------
// DESCRIPTION
//
//------------------------------------------------------------------------------
// PARAMETERS
//
//------------------------------------------------------------------------------
// RETURN
//
//------------------------------------------------------------------------------
int CFG_put_file(int id, char * file, int len)
{
    int rc, ok=0;
	unsigned long irqFlags=0;
	
	if(file == NULL || len <= 0)
		return -3;
    if ( 0!=cfg_chk_header(id, file) )
    {
        int i;
        diag_printf("[CFG] err header id=%d, dump:", id );
        for (i=0; i<8; i++)
            diag_printf("%02x ", file[i]&0xff);
        diag_printf("\n");
        ok=-3;      // file error
        return ok;
    }

    switch (id)
    {
        case 1:
		diag_printf("[CFG] FMW sz=%x ,max=%x!\n", len, flsh_cfg_fwm_sz);
			if (len > flsh_cfg_fwm_sz )
			{

				return -3;
			}

			if (chk_fmw_hdr(file,len))
			{
				ok=-3;
				return ok;
			}
            diag_printf("[CFG] FMW upload\n");
            printf("[CFG] FMW, sz %d B to flash:", len);

			HAL_DISABLE_INTERRUPTS(irqFlags);
            rc=flsh_erase(flsh_cfg_fwm_off, len);
			HAL_RESTORE_INTERRUPTS(irqFlags); 
            if (rc)
            {
                diag_printf("er err %d\n", rc);
                ok = -3;
                break;
            }

			HAL_DISABLE_INTERRUPTS(irqFlags);
            rc=flsh_write(flsh_cfg_fwm_off, (unsigned int)file, len);
			HAL_RESTORE_INTERRUPTS(irqFlags); 

            if (rc)
            {
                diag_printf("wr err %d\n", rc);
                ok = -3;
                break;
            }
            else
                diag_printf("OK!\n");
            

            break;

        case 0:
            diag_printf("[CFG] update profile!len=%d\n",len);
            cfg_init_header();
            ok=CFG_read_prof(file, len);     // reload to CFG
            cfg_load_static(); 

            if (ok==0)
			{
				CFG_commit(CFG_DELAY_EVENT);
			}
            break;

        default:
            diag_printf("unknown");
            break;
    }
    return ok;
}


//------------------------------------------------------------------------------
// FUNCTION
//
//
//------------------------------------------------------------------------------
// DESCRIPTION
//
//------------------------------------------------------------------------------
// PARAMETERS
//
//------------------------------------------------------------------------------
// RETURN
//
//------------------------------------------------------------------------------
void cfg_get_mac(int id, char *dp)
{
    CFG_get_mac(id, dp);
}

#define MAC0_MAC_ADDRESS_OFF    0x28 //0x28, 0x2A, 0x2C
#define MAC1_MAC_ADDRESS_OFF    0x2E //0x2E, 0x30, 0x32
#define MAC2_MAC_ADDRESS_OFF	0x4 //0x4 0x6.0x8

void CFG_get_mac(int id, char *dp)
{
	unsigned char * buf=(unsigned char *)dp;
	int rc;
	int offset;

	if (cfg_inited == 0)
		CFG_start(0);

	if (id == 0)
		offset = MAC0_MAC_ADDRESS_OFF;
	else if (id == 1)
		offset = MAC1_MAC_ADDRESS_OFF;
	else if (id ==2)
		offset=MAC2_MAC_ADDRESS_OFF;
	else
		goto errout;

	if ((rc = flsh_read(flsh_cfg_boot_off + offset, buf, 6)) != 0) {
		diag_printf("[CFG]: Read MAC address failed. err=%d\n", rc);
		goto errout;
	}
	
	if ((buf[0] == 0xff) 
		&& (buf[1] == 0xff)
		&& (buf[2] == 0xff)
        	&& (buf[3] == 0xff)
        	&& (buf[4] == 0xff)        
        	&& (buf[5] == 0xff))
        goto errout;

	diag_printf("cfg_get_mac: id=%d : %02x:%02x:%02x:%02x:%02x:%02x\n"
		,id
		,buf[0]&0xff
        	,buf[1]&0xff
        	,buf[2]&0xff
        	,buf[3]&0xff
        	,buf[4]&0xff
        	,buf[5]&0xff);

	return;
    
errout:
	memset(buf, 0, 5);
	buf[5]=(id+1)&0xff;
	diag_printf("No MAC found: fake one! id=%d : %02x:%02x:%02x:%02x:%02x:%02x\n"
		,id
		,buf[0]&0xff
        	,buf[1]&0xff
        	,buf[2]&0xff
        	,buf[3]&0xff
        	,buf[4]&0xff
        	,buf[5]&0xff);
	
	return;
} 


//------------------------------------------------------------------------------
// FUNCTION
//      Get the wlan channel gain parameters
//
//------------------------------------------------------------------------------
// DESCRIPTION
//
//------------------------------------------------------------------------------
// PARAMETERS
//
//------------------------------------------------------------------------------
// RETURN
//
//------------------------------------------------------------------------------
int CFG_get_rf_agc(int ch, int *val)
{
    int rc;

    rc = CFG_get2( CFG_HW_WLN_GAIN+ch, val ) ;
    return rc; 
} 


//------------------------------------------------------------------------------
// FUNCTION
//      Set the wlan channel gain parameters
//
//------------------------------------------------------------------------------
// DESCRIPTION
//
//------------------------------------------------------------------------------
// PARAMETERS
//
//------------------------------------------------------------------------------
// RETURN
//
//------------------------------------------------------------------------------
int CFG_set_rf_agc(int ch, int val)
{
    int rc;

    rc = CFG_set2(CFG_HW_WLN_GAIN+ch, &val ) ;
    return rc;
} 


//------------------------------------------------------------------------------
// FUNCTION
//
//
//------------------------------------------------------------------------------
// DESCRIPTION
//
//------------------------------------------------------------------------------
// PARAMETERS
//
//------------------------------------------------------------------------------
// RETURN
//
//------------------------------------------------------------------------------
/* Telnet needs an admin password and a secured device network. */
int CFG_telnet_allowed(void)
{
	char val[256];

	/* explicitly turned off on the web page */
	val[0] = '\0';
	CFG_get_str(CFG_SYS_TELNET_OFF, val);
	if (!strcmp(val, "1"))
		return 0;
	val[0] = '\0';
	CFG_get_str(CFG_SYS_ADMPASS, val);
	if (val[0] == '\0')
		return 0;
	val[0] = '\0';
	CFG_get_str(CFG_WLN_AuthMode, val);
	if (val[0] == '\0' || !strncmp(val, "OPEN", 4))
		return 0;
	return 1;
}

/* Settings as text for a backup and its restore. The WireGuard device key
 * and the entropy seed never leave the device and are never replaced: a
 * restored device keeps its own key (the server keeps trusting it). */
static int cfg_private_line(const char *l)
{
	return !strncmp(l, "SYS_WG_KEY=", 11) || !strncmp(l, "SYS_RND_SEED=", 13);
}

/* drops the private lines in place; returns the new length */
static int cfg_drop_private(char *buf, int n)
{
	int r = 0, w = 0;
	while (r < n) {
		int e = r;
		while (e < n && buf[e] != '\n') e++;
		if (e < n) e++;
		if (!cfg_private_line(buf + r)) {
			memmove(buf + w, buf + r, e - r);
			w += e - r;
		}
		r = e;
	}
	buf[w] = 0;
	return w;
}

/* the settings as text in buf; -1 if buf is too small for all of them (never a cut copy) */
int CFG_backup_text(char *buf, int size)
{
	int n, r, items;
	if (size < 2048) return -1;
	n = CFG_write_prof(buf, size - 1024); /* the last item may overshoot max */
	if (n < 0) return -1;
	n = cfg_drop_private(buf, n);
	/* The closing line takes the place of the empty line: a cut copy of this format never
	 * ends with an empty line, the mark of a complete backup without closing line */
	while (n > 1 && buf[n - 1] == '\n' && buf[n - 2] == '\n')
		n--;
	for (items = 0, r = 0; r < n; r++)
		if ((r == 0 || buf[r - 1] == '\n') && buf[r] != '#' && buf[r] != '\n')
			items++;
	return n + sprintf(buf + n, "#END %d\n", items);
}

/* 1 if a line of buf starts with key */
static int cfg_has_line(const char *buf, int n, const char *key)
{
	int r = 0, k = (int)strlen(key);
	while (r < n) {
		int e = r;
		if (n - r >= k && !strncmp(buf + r, key, k)) return 1;
		while (e < n && buf[e] != '\n') e++;
		r = e + 1;
	}
	return 0;
}

static char cfg_restore_msg[80];

/* why the last CFG_restore_text returned -1 */
const char *CFG_restore_error(void)
{
	return cfg_restore_msg;
}

static int cfg_restore_refuse(const char *why, int line)
{
	if (line)
		sprintf(cfg_restore_msg, "line %d of the settings file %s", line, why);
	else
		sprintf(cfg_restore_msg, "the settings file %s", why);
	return -1;
}

/* NULL if CFG_read_prof would apply NAME=val as written, else what is wrong with it */
static const char *cfg_check_setting(char *var, char *val)
{
	struct in_addr addr;
	cfgid cid;
	char *end;

	if (strncmp(var, "DNS_SRV1", 8) == 0)
		cid = CFG_DNS_SVR + 1;
	else if (strncmp(var, "DNS_SRV2", 8) == 0)
		cid = CFG_DNS_SVR + 2;
	else
		cid = CFG_str2id(var);
	if (cid == 0)
		return NULL;	/* a setting of another firmware version: skipped */
	if (cid >= CFG_ID_CHKSUM || cid <= CFG_ID_HEADER)
		return "sets a read-only item";
	switch (CFG_ID_TYPE(cid)) {
	case CFG_TYPE_STR:
		/* CFG_set rounds the length with its NUL up to 4 bytes */
		if (((strlen(val) + 1 + 3) & ~3) > CFG_MAX_OBJ_SZ)
			return "has a value that is too long";
		break;
	case CFG_TYPE_MAC:
		if (!ether_aton(val))
			return "has an invalid MAC address";
		break;
	case CFG_TYPE_INT:
		strtol(val, &end, 10);
		if (end == val || *end)
			return "has an invalid number";
		break;
	case CFG_TYPE_IP:
		if (!inet_aton(val, &addr))
			return "has an invalid IP address";
		break;
	}
	return NULL;
}

/* The whole file is checked before anything is reset: 0 if every line can be applied and
 * the file is complete. Complete: the closing line "#END <settings>" with the right number,
 * or, for a backup made before that line existed, the empty line CFG_write_prof put last
 * (no cut copy of such a file ends with one). */
static int cfg_check_text(const char *buf, int n)
{
	char text[300], *var, *val, *num;
	const char *why;
	int r, e, len, line, items = 0, end = -1;

	for (r = 0, line = 1; r < n; r = e + 1, line++) {
		for (e = r; e < n && buf[e] != '\n' && buf[e] != '\r'; e++);
		len = e - r;
		if (len > 299)
			return cfg_restore_refuse("is too long", line);
		if (memchr(buf + r, 0, len))
			return cfg_restore_refuse("has a zero byte", line);
		memcpy(text, buf + r, len);
		text[len] = 0;
		if (e + 1 < n && buf[e] == '\r' && buf[e + 1] == '\n')
			e++;
		for (var = text; *var && isspace((unsigned char)*var); var++);
		if (!*var)
			continue;
		if (end >= 0)
			return cfg_restore_refuse("is after the closing line", line);
		if (!strncmp(var, "#END ", 5)) {
			end = (int)strtol(var + 5, &num, 10);
			if (num == var + 5 || *num || end < 0)
				return cfg_restore_refuse("is a damaged closing line", line);
			continue;
		}
		if (*var == '#')
			continue;
		val = strchr(var, '=');
		if (!val)
			return cfg_restore_refuse("is not NAME=value", line);
		*val++ = 0;
		why = cfg_check_setting(var, val);
		if (why)
			return cfg_restore_refuse(why, line);
		items++;
	}
	if (end < 0 && !(n >= 3 && buf[n - 1] == '\n' &&
	    (buf[n - 2] == '\n' || (buf[n - 2] == '\r' && buf[n - 3] == '\n'))))
		return cfg_restore_refuse("is incomplete: the closing line is missing", 0);
	if (end >= 0 && end != items)
		return cfg_restore_refuse("is incomplete: settings are missing", 0);
	if (!items)
		return cfg_restore_refuse("has no settings", 0);
	return 0;
}

/* 0: applied (not saved yet).
 * -1: nothing changed, the file is not a complete and valid backup (CFG_restore_error).
 * -2: a setting was refused while applying (list full): the settings saved in flash were
 *     loaded again. -3: that load failed too. Nothing to save, and the caller must restart,
 *     in both cases.
 * The restore is complete: the settings start from the built-in defaults (profile.txt) and the
 * backup is applied over them, so a setting missing from the file returns to its default
 * instead of keeping the current value. What a backup never holds stays as it is: the device
 * key and the seed are put back, and the read-only items (hardware, status) are loaded again
 * as at every start. The admin user name and password are kept too, unless the file has its
 * own SYS_ADMPASS line (even an empty one): without it the restore would remove the password
 * that was needed to start it. */
int CFG_restore_text(char *buf, int n)
{
	char wgkey[96], seed[96], admpass[96], admuser[96];
	int rc, keep_adm;

	if (n < CFG_PROFILE_HEADER_LEN || strncmp(buf, CFG_PROFILE_HEADER, CFG_PROFILE_HEADER_LEN))
		return cfg_restore_refuse("is not a backup of this device", 0);
	n = cfg_drop_private(buf, n);
	if (cfg_check_text(buf, n))
		return -1;
	wgkey[0] = seed[0] = '\0';
	CFG_get_strn(CFG_SYS_WG_KEY, wgkey, sizeof wgkey);
	CFG_get_strn(CFG_SYS_RND_SEED, seed, sizeof seed);
	admpass[0] = admuser[0] = '\0';
	CFG_get_strn(CFG_SYS_ADMPASS, admpass, sizeof admpass);
	CFG_get_strn(CFG_SYS_USERS, admuser, sizeof admuser);
	keep_adm = !cfg_has_line(buf, n, "SYS_ADMPASS=");	/* before CFG_read_prof edits buf */
	CFG_init_prof();
	if (wgkey[0]) CFG_set_str(CFG_SYS_WG_KEY, wgkey);
	if (seed[0]) CFG_set_str(CFG_SYS_RND_SEED, seed);
	rc = CFG_read_prof(buf, n) < 0 ? -1 : 0;
	if (keep_adm) {
		if (admpass[0]) CFG_set_str(CFG_SYS_ADMPASS, admpass);
		if (admuser[0]) CFG_set_str(CFG_SYS_USERS, admuser);
	}
	if (rc) {
		diag_printf("CFG: restore failed, loading the saved settings again\n");
		rc = CFG_load(0) ? -3 : -2;
		cfg_update_cnt = cfg_state_cnt = 0;	/* nothing of the file reaches the flash */
		return rc;
	}
	if (!cfg_update_cnt)
		cfg_update_cnt = 1;	/* the defaults may equal the values in RAM: the save still has to run */
	return rc;
}

void CFG_reset_default()
{
	char seed[80];
	int tries;

	diag_printf("Reset the default configuration to flash!\n");
	/* Device keys (WireGuard) are erased with everything else: a reset
	 * device must not keep an identity its servers still trust. Only the
	 * entropy seed is kept; it authenticates nothing. New keys are made at
	 * the next boot. */
	seed[0] = '\0';
	CFG_get_strn(CFG_SYS_RND_SEED, seed, sizeof seed);	/* a longer value (console) is cut */
	CFG_init_prof();
	CFG_set_str(CFG_SYS_RND_SEED, seed);

#if defined(RT6352) || defined(MT7620)||defined(CONFIG_MT7628_ASIC)
	CFG_set_str(CFG_WLN_HT_TxStream, "2");
	CFG_set_str(CFG_WLN_HT_RxStream, "2");
#endif /* RT6352 || MT7620 */
	CFG_commit(CFG_DELAY_EVENT);
	/* Persist now: the delayed save has no flash window and the caller reboots at once.
	 * The save before that restart writes only while changes are pending, so mark them
	 * pending (the defaults may equal the values in RAM), and try again after a refusal:
	 * the third attempt goes ahead even if the backup copy cannot be written. */
	if (!cfg_update_cnt)
		cfg_update_cnt = 1;
	for (tries = 0; tries < 3; tries++) {
		if (!CFG_save_user())
			break;
		diag_printf("Reset default: flash save failed!\n");
	}
}
#endif //CFG_PROF_C


//------------------------------------------------------------------------------
// FUNCTION
//
//
//------------------------------------------------------------------------------
// DESCRIPTION
//		since some variable is dependent to LAN ip, we check them 
//		and may need to change them before save
//------------------------------------------------------------------------------
// PARAMETERS
//
//------------------------------------------------------------------------------
// RETURN
//
//------------------------------------------------------------------------------
int cfg_id_chk_list[]=
{	(CFG_NAT_VTS+1),  (CFG_FW_FLT_CLN+1), (CFG_FW_FLT_PKT+1), (CFG_NAT_PTRG+1) ,
	CFG_LAN_DHCPD_START, CFG_LAN_DHCPD_END, (CFG_LAN_DHCPD_SLEASE+1), CFG_NAT_DMZ_HOST
};

static int chk_set(char *buf1, char *buf2,char *ip1,char *ip2)
{
	char *cp1,*cp2,*p;
	int len;
	int len1=strlen(buf1);
	int iplen1=strlen(ip1);
	int iplen2=strlen(ip2);
	int changed=0;
	cp1=buf1;
	cp2=buf2;
	do
	{
		p=strstr(cp1,ip1);
		if (!p) break;
		 // found oip, then replace with new
		len=p-cp1; // how many to copy
		memcpy(cp2,cp1,len);
		cp1+=(len+iplen1);
		cp2+=len;
		memcpy(cp2,ip2,iplen2);
		cp2+=iplen2;
		changed++;
	} while (cp1 < (buf1+len1));
	if (cp1<(buf1+len1)) // copy else data
	{
		len=(buf1+len1)-cp1;
		memcpy(cp2,cp1,len);
		cp2+=len;
	}
	*cp2=0;	// null ending
	return changed;
}


static void cfg_verify_mark(void)
{
	if (!cfg_verify_flag)
	{
		CFG_get(CFG_LAN_IP, &cfg_chk_old_lanip);
	}
	cfg_verify_flag++;
}


static int cfg_verify_chk(void)
{
	int i,j,id,rc;
	char buf1[256];
	char buf2[256];
	char ip1[20];
	char ip2[20];
	int count=0;
	int new_lanip;

	if (!cfg_chk_old_lanip) goto out;
	i=ntohl(cfg_chk_old_lanip);
	sprintf(ip1,"%d.%d.%d.",(i>>24)&0xff,(i>>16)&0xff,(i>>8)&0xff);

	CFG_get(CFG_LAN_IP,&new_lanip);
	i=ntohl(new_lanip);
	sprintf(ip2,"%d.%d.%d.",(i>>24)&0xff,(i>>16)&0xff,(i>>8)&0xff);

	if (!strcmp(ip1,ip2))
	{
		goto out;
	}

	for (i=0;i<sizeof(cfg_id_chk_list)/4;i++)
	{
		id=cfg_id_chk_list[i];
		for (j=0;j<256;j++)
		{
			if (CFG_get_str(id+j, buf1)) break; // not found, skip
			rc=chk_set(buf1,buf2,ip1,ip2);
			if (rc==0) continue; // not thing to change

			CFG_set_str(id+j,buf2);
			count++;
		}
	}

out:
	cfg_verify_flag=0;
	return count;
}

