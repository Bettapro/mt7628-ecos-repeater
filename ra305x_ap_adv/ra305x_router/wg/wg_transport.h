/* Which transport a tunnel set to WSS uses (wg/wg_ecos.c), free of eCos headers so that the
 * host tests can include it. WSS first; without a session for WSS_GIVE_UP seconds UDP is
 * tried, and after UDP_GIVE_UP seconds without a session WSS again, in turns: a transport
 * blocked for a while must not leave the device unreachable until somebody restarts it. */
#ifndef WG_TRANSPORT_H
#define WG_TRANSPORT_H

#define WSS_GIVE_UP	180
#define UDP_GIVE_UP	180
#define WSS_STABLE	60	/* seconds: a WSS connection that lasted this long was a good one */

enum { WG_T_STAY, WG_T_TO_UDP, WG_T_TO_WSS };

typedef struct {
	long idle;	/* seconds without a session that count against the transport in use */
	long last;	/* uptime of the last step */
} wg_transport;

static inline void wg_transport_start(wg_transport *t, long now)
{
	t->idle = 0;
	t->last = now;
}

/* wss: WSS in use. session: a WireGuard session is up. reachable: since the last step the
 * server name resolved and the network led to it. Without that (uplink or DNS down) WSS is
 * not to blame and the time does not count; UDP cannot tell, so there it always counts. */
static inline int wg_transport_step(wg_transport *t, long now, int wss, int session, int reachable)
{
	long dt = now - t->last;
	t->last = now;
	if (session) {
		t->idle = 0;
		return WG_T_STAY;
	}
	if (wss && !reachable)
		return WG_T_STAY;
	t->idle += dt;
	if (t->idle < (wss ? WSS_GIVE_UP : UDP_GIVE_UP))
		return WG_T_STAY;
	t->idle = 0; /* also when the change fails: it is tried again only after as long */
	return wss ? WG_T_TO_UDP : WG_T_TO_WSS;
}

/* seconds before the next WSS attempt: 5, 10, 20, 40, then 60. fails: attempts failed, or
 * connections dropped soon and without a handshake, since the last good connection */
static inline int wg_wss_wait(int *fails)
{
	int s = *fails < 4 ? 5 << *fails : 60;
	(*fails)++;
	return s;
}

#endif
