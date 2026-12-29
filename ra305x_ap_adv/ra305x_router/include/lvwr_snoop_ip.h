/*
 * Address kept per client by the passive DHCP reading (tcpip/sys/net/if_ethersubr.c): an
 * address asked for in a DHCP request with no ciaddr is not known to be in use until the
 * server, or the client itself (ARP, mDNS, NetBIOS), shows it.
 */
#ifndef LVWR_SNOOP_IP_H
#define LVWR_SNOOP_IP_H

/* only_requested: the address comes from the requested-address option of a request */
static __inline__ void lvwr_snoop_ip_set(unsigned int *ip, unsigned char *requested,
	unsigned int new_ip, int only_requested)
{
	/* asking again for the same address tells nothing new */
	if (only_requested && new_ip == *ip)
		return;
	*ip = new_ip;
	*requested = only_requested && new_ip;
}

static __inline__ unsigned int lvwr_snoop_ip_confirmed(unsigned int ip, unsigned char requested)
{
	return requested ? 0 : ip;
}

#endif
