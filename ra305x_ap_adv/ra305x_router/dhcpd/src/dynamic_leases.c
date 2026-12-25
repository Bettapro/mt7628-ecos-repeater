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
 ***************************************************************************/


//==============================================================================
//                                INCLUDE FILES
//==============================================================================
#include <unistd.h>
#include <network.h>
#include <arpa/inet.h>

#include <string.h>
#include <stdlib.h>

#include <lib_util.h>
#include <lib_packet.h>
#include <cfg_def.h>
#include <cfg_net.h>

#include <leases.h>
#include <lease_name.h>


//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//
// PARAMETERS
//
//
// RETURN
//
//
//------------------------------------------------------------------------------
struct saved_leases { int num, bytes, full; };

static void dleases2cfg(char *buf, int id, void *arg)
{
    struct saved_leases *s = arg;
    /* header and string, rounded to a word, as cfg_set stores it */
    int size = 8 + ((strlen(buf) + 1 + 3) & ~3);

    /* no lease after the first one left out: the entries are numbered without holes */
    if (s->full || s->bytes + size > DHCPD_SAVED_BYTES) {
        s->full = 1;
        return;
    }
    if (CFG_set(CFG_LAN_DHCPD_DLEASE+id, buf) < 0) {
        s->full = 1;
        return;
    }
    s->bytes += size;
    s->num = id;
}

//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//
// PARAMETERS
//
//
// RETURN
//
//
//------------------------------------------------------------------------------
void DHCPD_WriteDynLeases(void)
{
    char lease_str[100];
    int oldnum=0, newnum;
    struct saved_leases saved = {0, 0, 0};

    while (CFG_get_strn(CFG_LAN_DHCPD_DLEASE+oldnum+1, lease_str, sizeof(lease_str)) != -1)
        oldnum++;

    DHCPD_dumplease(dleases2cfg, SHOW_DYNAMIC | SHOW_NEWEST, &saved);
    newnum = saved.num;

    while (newnum < oldnum)
    {
        CFG_del(CFG_LAN_DHCPD_DLEASE+oldnum);
        oldnum--;
    }

    CFG_commit(CFG_NO_EVENT);   //Would it better? do'nt save immediately?
}

//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//
// PARAMETERS
//
//
// RETURN
//
//
//------------------------------------------------------------------------------
void DHCPD_LoadDynLeases(void)
{
    int i=0;
    char lease_str[100];
    char *arglists[5];
    char *fields;
    struct in_addr sa;
    char mac[6];

    while(++i && (CFG_get_strn(CFG_LAN_DHCPD_DLEASE+i, lease_str, sizeof(lease_str)) != -1))
    {
        fields = dhcpd_lease_fields(lease_str);
        if (fields == NULL || str2arglist(fields, arglists, ';', 5) != 5)
            continue;

        inet_aton(arglists[1], &sa);
        ether_aton_r(arglists[2], mac);

        if (DHCPD_AddLease(mac, sa, atoi(arglists[4]), arglists[0], 1) == NULL)
        {
            diag_printf("no space to add lease\n");
            return;
        }
    }

    return;
}

