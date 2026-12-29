#ifndef LVWR_NAT_AGE_H
#define LVWR_NAT_AGE_H

/* Session ages are in ip_natexpire() periods of 0.5 s. */

/* a UDP session nobody has answered: 30 s */
#define LVWR_NAT_UDP_UNREPLIED_AGE	60

static __inline__ unsigned long lvwr_nat_udp_age(unsigned long age, int unreplied)
{
	return unreplied && age > LVWR_NAT_UDP_UNREPLIED_AGE ? LVWR_NAT_UDP_UNREPLIED_AGE : age;
}

/* with a full table, a UDP session with less than this left has been silent for long enough to
 * be freed: half of the life its packets give it */
static __inline__ unsigned long lvwr_nat_udp_idle_age(unsigned long age, int unreplied)
{
	return lvwr_nat_udp_age(age, unreplied) / 2;
}

/* a UDP packet going against the way that opened the session (a port forward is opened from
 * outside, so its answer is the outgoing packet) */
static __inline__ int lvwr_nat_udp_reply(int proto, int opened_inbound, int packet_inbound)
{
	return proto == 17 && !opened_inbound != !packet_inbound;
}

/* the sessions marked by a scan of the full table are freed by the next ip_natexpire(): until
 * then another scan would only repeat the work, with the network locked */
static __inline__ int lvwr_nat_speedup_due(int *done)
{
	if (*done)
		return 0;
	*done = 1;
	return 1;
}

#endif
