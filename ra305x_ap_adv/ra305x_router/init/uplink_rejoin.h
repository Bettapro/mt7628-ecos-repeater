/*
 * A Wi-Fi client of a bridged network that associates before the uplink is connected sends
 * DHCP requests that reach no server, and its retries become rare. At the first uplink
 * connection after boot such clients are disconnected once, so that they join again and
 * repeat DHCP. Decisions only (init/lan_start.c does the rest); host test
 * tools/uplink_rejoin_test.c.
 */
#ifndef UPLINK_REJOIN_H
#define UPLINK_REJOIN_H

#define URJ_WAIT_S	15	/* time given to DHCP to succeed by itself */

enum { URJ_NO_UPLINK, URJ_WAITING, URJ_DONE };

struct urj_state {
	unsigned char phase;
	unsigned long up_s;	/* uptime of the first uplink connection */
};

/* Call every second until the phase is URJ_DONE. 1 when the clients must be looked at:
 * the caller then sets URJ_DONE, or leaves the state to be asked again. An uplink that is
 * down again at that time ends the job: a later connection never disconnects anyone. */
static int urj_due(struct urj_state *s, int up, unsigned long now_s)
{
	if (s->phase == URJ_NO_UPLINK) {
		if (up) {
			s->phase = URJ_WAITING;
			s->up_s = now_s;
		}
		return 0;
	}
	if (s->phase != URJ_WAITING || now_s - s->up_s < URJ_WAIT_S)
		return 0;
	if (!up) {
		s->phase = URJ_DONE;
		return 0;
	}
	return 1;
}

/* address in host order: 169.254/16 is what a client takes when DHCP failed */
static int urj_has_address(unsigned long ip)
{
	return ip != 0 && (ip & 0xffff0000UL) != 0xa9fe0000UL;
}

/* 1 if the client has to join again: on a bridged network, associated before the uplink
 * (longer than the uplink has been known) and with no address seen */
static int urj_pick(int bridged, unsigned long connected_s, unsigned long since_up_s, unsigned long ip)
{
	return bridged && connected_s > since_up_s && !urj_has_address(ip);
}

#endif /* UPLINK_REJOIN_H */
