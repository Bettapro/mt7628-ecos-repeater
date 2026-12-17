#ifndef CLIENT_EVENTS_H
#define CLIENT_EVENTS_H
/*
 * Wi-Fi client events: the driver hook (RTMPSendWirelessEvent in rtmp_def.h) queues
 * the kind and the MAC address, the client_watch thread (init/client_watch.c) turns them into
 * joined / left / seen briefly / refused lines in the recent events. The client list is only used
 * to read the signal and to correct the state of that thread in silence every 5 minutes.
 */

/* event kinds queued by the hook */
#define CW_JOIN		1	/* association accepted */
#define CW_LEAVE_DISASSOC	2	/* disassociation (client request or AP kick out) */
#define CW_LEAVE_DEAUTH	3	/* deauthentication */
#define CW_LEAVE_AGEOUT	4	/* removed after inactivity */
#define CW_REFUSED	5	/* refused by the device access list */

/* driver side: called by RTMPSendWirelessEvent for every event of the driver; it must
 * not block, allocate or print (it runs in the MLME and DSR paths). bss is the network
 * index when the caller knows it, otherwise 0. */
void lvwr_client_event(unsigned int flag, const unsigned char *addr, int bss);

void client_watch_start(void);

#endif /* CLIENT_EVENTS_H */
