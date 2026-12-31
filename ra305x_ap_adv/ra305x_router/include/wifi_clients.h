#ifndef WIFI_CLIENTS_H
#define WIFI_CLIENTS_H
/*
 * Client list for the web status page.
 * Structure shared by the Wi-Fi driver (os/ecos/ap_ioctl.c) and the CGI:
 * fixed-size types only, built with the same compiler.
 */
#define WIFI_UI_MAX_CLIENTS	32

/* Feature switches (1 = on, 0 = left out of the build). Used to isolate
 * the v7-v11 crash, which turned out to be the sched thread stack. */
#ifndef WIFI_UI_DHCP_SNOOP
#define WIFI_UI_DHCP_SNOOP	1	/* passive reading of DHCP packets in ether_input() */
#endif
#ifndef WIFI_UI_CLIENT_LIST
#define WIFI_UI_CLIENT_LIST	1	/* reading the client table from the Wi-Fi driver */
#endif
#ifndef WIFI_UI_ARP_LOOKUP
#define WIFI_UI_ARP_LOOKUP	1	/* IP lookup in the ARP table */
#endif

struct wifi_ui_client {
	unsigned char mac[6];
	unsigned char apidx;		/* Wi-Fi network: 0 = network 1 (ra0), 1 = network 2 (ra1), ... */
	signed char rssi;			/* signal in dBm (best antenna), 0 if unknown */
	unsigned int connected;		/* seconds since association */
	unsigned int idle;			/* seconds without data traffic */
	unsigned int tx_bytes;		/* bytes sent to the client (32 bit, wraps) */
	unsigned int rx_bytes;		/* bytes received from the client */
	unsigned int rate_mbps;		/* transmit rate towards the client */
	unsigned char power_save;	/* 1: client in power save */
	unsigned char pad[3];
	unsigned int rx_rate_mbps;	/* rate of the last frame received from the client */
	/* PHY settings, driver HTTRANSMIT_SETTING word: MODE bits 13-15 (0 CCK, 1 OFDM, 2 HT mixed,
	 * 3 HT greenfield), ShortGI bit 9, BW bits 7-8 (0 = 20 MHz, 1 = 40 MHz), MCS bits 0-5;
	 * rx_phy 0 = nothing received yet */
	unsigned short tx_phy;
	unsigned short rx_phy;
	unsigned int tx_bytes_hi;	/* times tx_bytes and rx_bytes went past 4 GB */
	unsigned int rx_bytes_hi;
};

/* The driver's byte counters of a station entry are 32 bit and only grow while the entry
 * lives, but it is updated without a lock and can step back a little: only a value more than
 * half the range below the last one seen is a wrap. hi and seen live in the entry,
 * cleared together with the counter. Fold and read under the MAC table lock. */
static __inline__ void wifi_ui_bytes_fold(unsigned int now, unsigned int *hi, unsigned int *seen)
{
	if (now < *seen && *seen - now > 0x80000000u)
		(*hi)++;
	*seen = now;
}

/* high half of the total, counting a wrap not folded yet */
static __inline__ unsigned int wifi_ui_bytes_hi(unsigned int now, unsigned int hi, unsigned int seen)
{
	return hi + (now < seen && seen - now > 0x80000000u);
}

/* Link to the main router (apcli0 interface) */
struct wifi_ui_uplink {
	unsigned char bssid[6];
	signed char rssi;			/* dBm, best antenna; 0 if unknown */
	unsigned char channel;
	unsigned int rate_mbps;		/* transmit rate towards the router */
	unsigned int connected;		/* seconds since association */
	unsigned int tx_bytes;
	unsigned int rx_bytes;
};

/* Recoveries of the radio since the interface was set up */
#define WIFI_UI_RADIO_BSS	8
struct wifi_ui_radio {
	unsigned int bcn_recovery[WIFI_UI_RADIO_BSS];	/* beacon queue flushes per network */
	unsigned int pse_resets;	/* resets of the packet engine (PSE), failed ones included */
	unsigned int pse_fails;
	unsigned int dma_resets;	/* resets asked by the DMA watchdog */
	unsigned int dma_fails;
	int bcn_stall;			/* 1 while the beacons are blocked (flushes above the rate) */
	unsigned int stall_resets;	/* resets of this stall that did not end it */
};

/* Reordering of the received frames (802.11n aggregation) */
struct wifi_ui_reorder {
	unsigned int held;			/* frames waiting for a missing one, now */
	unsigned int free;			/* blocks left to hold others */
	unsigned int timeout;		/* frames released because the missing one did not come, since start */
	int uplink_ba;				/* normal traffic to the main router aggregated: 1 yes, 0 no, -1 no link */
	unsigned long rx_drops;		/* received frames of network 1 discarded by the driver, since start */
	unsigned int entries;		/* stations in the radio table now (clients, uplink, repeater entries) */
	unsigned long rx_fifo_full;	/* times the receive FIFO of the radio (all interfaces) was full, since start */
	/* parts of rx_drops; the rest are frames with errors reported by the hardware */
	unsigned long rx_dup;		/* duplicates */
	unsigned long rx_unknown;	/* sender not in the radio table */
	unsigned long rx_refused;	/* refused by the driver checks */
	unsigned long rx_short;		/* shorter than their headers */
	int chan_busy;				/* percent of time the channel was busy, -1 not measured */
	/* frames to send discarded since start, per class BE, BK, VI, VO */
	unsigned long tx_full[4];	/* software queue full */
	unsigned long tx_quota[4];	/* station over its share of the queue */
	unsigned int tx_peak[4];	/* most queue places in use */
	unsigned long tx_prio;		/* EAPOL, DHCP and ARP among tx_full */
	unsigned long tx_ring_full;	/* times the transmit ring of the radio had no room */
};

/* Driver: what holds network clusters now, for a nearly full pool (lvwr_bufsnap.h). */
struct wifi_ui_bufhold {
	unsigned int rx_ring;		/* clusters posted in the receive rings */
	unsigned int reorder;		/* frames waiting for a missing one */
	unsigned int group[3];		/* queued for the group address of ra0, ra1, ra2 */
	unsigned int asleep, asleep_max;	/* queued for sleeping clients: all, the fullest */
	unsigned int uplink;		/* queued towards the main router */
	unsigned int awake;			/* queued for anyone else */
	unsigned int radio;			/* in the transmit rings */
	unsigned int fifo[4];		/* software FIFO places in use: BE, BK, VI, VO */
};

/* Driver: 1 and data in *h, 0 if the radio is not running. Reads integer counters only, without
 * lock: it is called from inside a cluster allocation. */
int wifi_ui_get_bufhold(void *net_dev, struct wifi_ui_bufhold *h);

/* Driver: 1 and data in *r, 0 if not available. */
int wifi_ui_get_reorder(void *net_dev, struct wifi_ui_reorder *r);

/* Driver: 1 and the counters in *r, 0 if not available. */
int wifi_ui_get_radio(void *net_dev, struct wifi_ui_radio *r);

/* Driver: 1 and data in *u if the uplink is associated, 0 otherwise. */
int wifi_ui_get_uplink(void *net_dev, struct wifi_ui_uplink *u);

/* Driver: copies up to max associated clients of interface net_dev (ra0); returns how many. */
int wifi_ui_get_clients(void *net_dev, struct wifi_ui_client *out, int max);

/* Passive DHCP reading (if_ethersubr.c): known IP and name for a MAC. Returns 0 if found. */
int dhcp_snoop_lookup(const unsigned char *mac, unsigned int *ip, char *name, int name_len);

#endif /* WIFI_CLIENTS_H */
