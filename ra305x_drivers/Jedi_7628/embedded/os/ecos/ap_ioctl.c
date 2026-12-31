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
	ap_ioctl.c

    Abstract:
    IOCTL related subroutines

    Revision History:
    Who          When          What
    --------    ----------      ------------------------------------------
*/

#include "rt_config.h"

INT rt28xx_ap_ioctl(
	IN	PNET_DEV	net_dev, 
	IN	INT			cmd, 
	IN	caddr_t		pData)
{
	RTMP_ADAPTER	*pAd = NULL;
	INT				retVal = 0;
	INT 				index = 0;
	POS_COOKIE		pObj;
	UCHAR			apidx=0;
	UINT32          subcmd;
	struct iwreq	*wrqin = (struct iwreq *)pData;
	RTMP_IOCTL_INPUT_STRUCT rt_wrq, *wrq = &rt_wrq;
	INT			Status = NDIS_STATUS_SUCCESS;
	UINT32			org_len;
	RT_CMD_AP_IOCTL_CONFIG IoctlConfig, *pIoctlConfig = &IoctlConfig;

	if (net_dev == NULL)
		return (EINVAL);
		
	pAd = RTMP_OS_NETDEV_GET_PRIV(net_dev);
	if (pAd == NULL)
	{
		/* if 1st open fail, pAd will be free; So the net_dev->priv will be NULL in 2rd open */
		return (EINVAL);
	}

	NdisZeroMemory(&rt_wrq, sizeof(struct __RTMP_IOCTL_INPUT_STRUCT));
	wrq->u.data.pointer = wrqin->u.data.pointer;
	wrq->u.data.length = wrqin->u.data.length;
	wrq->u.data.flags = wrqin->u.data.flags;
	org_len = wrq->u.data.length;

	pIoctlConfig->Status = 0;
	pIoctlConfig->net_dev = net_dev;
	pIoctlConfig->wdev = RTMP_OS_NETDEV_GET_WDEV(net_dev);
	pIoctlConfig->priv_flags = RT_DEV_PRIV_FLAGS_GET(net_dev);
	pIoctlConfig->pCmdData = wrqin->u.data.pointer;
	pIoctlConfig->CmdId_RTPRIV_IOCTL_SET = RTPRIV_IOCTL_SET;
	pIoctlConfig->name = net_dev->dev_name;
	pIoctlConfig->apidx = 0;

	RTMP_AP_IoctlHandle(pAd, NULL, CMD_RTPRIV_IOCTL_PREPARE, 0, pIoctlConfig, 0);

	pObj = (POS_COOKIE) pAd->OS_Cookie;

    /* determine this ioctl command is comming from which interface. */
	if ((strcmp(net_dev->dev_name,"ra0") == 0) || (strcmp(net_dev->dev_name,"rai0") == 0))
    {
		pObj->ioctl_if_type = INT_MAIN;
       	pObj->ioctl_if = MAIN_MBSSID;
    }
    else if ((strcmp(net_dev->dev_name,"ra1") == 0) ||
		   (strcmp(net_dev->dev_name,"ra2") == 0) ||
		   (strcmp(net_dev->dev_name,"ra3") == 0) ||
		   (strcmp(net_dev->dev_name,"ra4") == 0) ||
		   (strcmp(net_dev->dev_name,"ra5") == 0) ||
		   (strcmp(net_dev->dev_name,"ra6") == 0) ||
		   (strcmp(net_dev->dev_name,"ra7") == 0) ||
		   (strcmp(net_dev->dev_name,"rai1") == 0) ||
		   (strcmp(net_dev->dev_name,"rai2") == 0) ||
		   (strcmp(net_dev->dev_name,"rai3") == 0) ||
		   (strcmp(net_dev->dev_name,"rai4") == 0) ||
		   (strcmp(net_dev->dev_name,"rai5") == 0) ||
		   (strcmp(net_dev->dev_name,"rai6") == 0) ||
		   (strcmp(net_dev->dev_name,"rai7") == 0))
    {
		pObj->ioctl_if_type = INT_MBSSID;
		if (strcmp(net_dev->dev_name, pAd->net_dev->dev_name) != 0)
    	{
	        for (index = 1; index < pAd->ApCfg.BssidNum; index++)
	    	{
				if (pAd->ApCfg.MBSSID[index].wdev.if_dev == net_dev)
	    	    {
	    	        pObj->ioctl_if = index;
	    	        break;
	    	    }
	    	}

	        /* Interface not found! */
	        if(index == pAd->ApCfg.BssidNum)
	            return -ENETDOWN;
	    }
	    else    /* ioctl command from I/F(ra0) */
	    {
			GET_PAD_FROM_NET_DEV(pAd, net_dev);	
    	    pObj->ioctl_if = MAIN_MBSSID;
	    }
        MBSS_MR_APIDX_SANITY_CHECK(pAd, pObj->ioctl_if);
        apidx = pObj->ioctl_if;
    }
#ifdef WDS_SUPPORT
	else if ((strcmp(net_dev->dev_name,"wds0") == 0) || (strcmp(net_dev->dev_name,"wdsi0") == 0))
	{
		pObj->ioctl_if_type = INT_WDS;
		for(index = 0; index < MAX_WDS_ENTRY; index++)
		{
			if (pAd->WdsTab.WdsEntry[index].wdev.if_dev == net_dev)
			{
				pObj->ioctl_if = index;

				break;
			}
			
			if(index == MAX_WDS_ENTRY)
			{
				MTWF_LOG(DBG_CAT_ALL, DBG_SUBCAT_ALL, DBG_LVL_ERROR, ("%s(): can not find wds I/F\n", __FUNCTION__));
				return -ENETDOWN;
			}
		}
	}
#endif /* WDS_SUPPORT */
#ifdef APCLI_SUPPORT
	else if ((strcmp(net_dev->dev_name,"apcli0") == 0) || (strcmp(net_dev->dev_name,"apclii0") == 0))
	{
		pObj->ioctl_if_type = INT_APCLI;
		for (index = 0; index < MAX_APCLI_NUM; index++)
		{
			if (pAd->ApCfg.ApCliTab[index].wdev.if_dev == net_dev)
			{
				pObj->ioctl_if = index;

				break;
			}

			if(index == MAX_APCLI_NUM)
			{
				MTWF_LOG(DBG_CAT_ALL, DBG_SUBCAT_ALL, DBG_LVL_ERROR, ("%s(): can not find Apcli I/F\n", __FUNCTION__));
				return -ENETDOWN;
			}
		}
		APCLI_MR_APIDX_SANITY_CHECK(pObj->ioctl_if);
	}
#endif /* APCLI_SUPPORT */
    else
    {
    	return -EOPNOTSUPP;
    }

	switch(cmd)
	{
#ifdef CONFIG_ATE
#ifdef CONFIG_QA
		case RTPRIV_IOCTL_ATE:
			{	
				RtmpDoAte(pAd, wrq, wrqin->ifr_ifrn.ifrn_name);
			}
			break;
#endif /* CONFIG_QA */ 
#endif /* CONFIG_ATE */

		case RT_PRIV_IOCTL:
		case RT_PRIV_IOCTL_EXT:	
			subcmd = wrqin->u.data.flags;
			Status = RTMP_AP_IoctlHandle(pAd, wrq, CMD_RT_PRIV_IOCTL, subcmd, NULL, 0);
			break;
		
		case RTPRIV_IOCTL_SET:
			{	
#ifdef LVWR_BCN_SIM
				/* test builds only: blocked transmitter simulator (cmm_chip_mt.c) */
				char *arg = (char *)wrq->u.data.pointer;

				if (arg && wrq->u.data.length > 8 && !strncmp(arg, "bcn_sim=", 8)) {
					extern VOID lvwr_bcn_sim_set(RTMP_ADAPTER *pAd, UINT32 Mode);

					lvwr_bcn_sim_set(pAd, (UINT32)(arg[8] - '0'));
					break;
				}
#endif /* LVWR_BCN_SIM */
#ifdef LVWR_GRP_SIM
				/* test builds only: wrong group key of the main router (cmm_asic_mt.c) */
				char *grp_arg = (char *)wrq->u.data.pointer;

				if (grp_arg && wrq->u.data.length > 8 && !strncmp(grp_arg, "grp_sim=", 8)) {
					extern VOID lvwr_grp_sim(RTMP_ADAPTER *pAd, UINT32 Mode);

					lvwr_grp_sim(pAd, (UINT32)(grp_arg[8] - '0'));
					break;
				}
#endif /* LVWR_GRP_SIM */
				retVal = RTMPAPPrivIoctlSet(pAd, wrq);
			}
			break;
		    
		case RTPRIV_IOCTL_SHOW:
			{
				retVal = RTMPAPPrivIoctlShow(pAd, wrq);
			}
			break;		    

		case RTPRIV_IOCTL_GET_MAC_TABLE:
			RTMP_AP_IoctlHandle(pAd, wrq, CMD_RTPRIV_IOCTL_GET_MAC_TABLE, 0, NULL, 0);
		    break;

		case RTPRIV_IOCTL_GSITESURVEY:
			Status = RTMP_AP_IoctlHandle(pAd, wrq, CMD_RTPRIV_IOCTL_GSITESURVEY, 0, NULL, 0);
			break;

		case RTPRIV_IOCTL_STATISTICS:
			RTMP_AP_IoctlHandle(pAd, wrq, CMD_RTPRIV_IOCTL_STATISTICS, 0, NULL, 0);
			break;
#ifdef WSC_AP_SUPPORT
		case RTPRIV_IOCTL_WSC_PROFILE:
			RTMP_AP_IoctlHandle(pAd, wrq, CMD_RTPRIV_IOCTL_WSC_PROFILE, 0, NULL, 0);
			break;
#endif /* WSC_AP_SUPPORT */
#ifdef DOT11_N_SUPPORT
		case RTPRIV_IOCTL_QUERY_BATABLE:
		    RTMP_AP_IoctlHandle(pAd, wrq, CMD_RTPRIV_IOCTL_QUERY_BATABLE, 0, NULL, 0);
		    break;
#endif /* DOT11_N_SUPPORT */
			break;

#ifdef DBG
		case RTPRIV_IOCTL_BBP:
			{                
				RTMP_AP_IoctlHandle(pAd, wrq, CMD_RTPRIV_IOCTL_BBP, 0, NULL, 0);
			}
			break;
			
		case RTPRIV_IOCTL_MAC:
			{
				RTMP_AP_IoctlHandle(pAd, wrq, CMD_RTPRIV_IOCTL_MAC, 0, NULL, 0);
			}
			break;

		case RTPRIV_IOCTL_E2P:
			{
				RTMP_AP_IoctlHandle(pAd, wrq, CMD_RTPRIV_IOCTL_E2P, 0, NULL, 0);
			}
			break;
#ifdef RTMP_RF_RW_SUPPORT
		case RTPRIV_IOCTL_RF:
			{
				RTMP_AP_IoctlHandle(pAd, wrq, CMD_RTPRIV_IOCTL_RF, 0, NULL, 0);
			}
			break;
#endif /* RTMP_RF_RW_SUPPORT */
#endif /* DBG */

#ifdef WSC_INCLUDED
		case RTPRIV_IOCTL_WSC_CALLBACK:
			{
				POS_COOKIE pObj;

				pObj = (POS_COOKIE)pAd->OS_Cookie;
				pObj->WscMsgCallBack = wrq->u.data.pointer;
                                if (pObj->WscMsgCallBack)
                                        MTWF_LOG(DBG_CAT_ALL, DBG_SUBCAT_ALL, DBG_LVL_ERROR, ("Set pObj->WscMsgCallBack 0x%x\n", pObj->WscMsgCallBack));
                                else {
                                        retVal = EINVAL;
                                        MTWF_LOG(DBG_CAT_ALL, DBG_SUBCAT_ALL, DBG_LVL_ERROR, ("Set pObj->WscMsgCallBack is NULL\n"));
                                }
			}
			break;
						
#endif /* WSC_INCLUDED */
		default:
			Status = RTMP_AP_IoctlHandle(pAd, wrq, cmd, subcmd, pData, 0);
			retVal = Status;
			break;
	}

        /*
                If wrq length is modified, we reset the lenght of origin wrq;
    	
                Or we can not modify it because the address of wrq->u.data.length
                maybe same as other union field, ex: iw_range, etc.

                if the length is not changed but we change it, the value for other
                union will also be changed, this is not correct.
        */
        if (wrq->u.data.length != org_len)
                wrqin->u.data.length = wrq->u.data.length;

	return retVal;
}

#ifdef APCLI_SUPPORT
/* Data flows only with the port of the main router's entry open: at once on an open network,
 * after the handshake with WPA (the periodic key renewals leave it open). Association alone
 * also happens with a wrong password. */
static int apcli_secured(RTMP_ADAPTER *pAd)
{
	UCHAR wcid = pAd->ApCfg.ApCliTab[0].MacTabWCID;

	return wcid != 0 && wcid < MAX_LEN_OF_MAC_TABLE &&
		pAd->MacTab.tr_entry[wcid].PortSecured == WPA_802_1X_PORT_SECURED;
}
#endif /* APCLI_SUPPORT */

/* Web UI: 1 when the repeater uplink (apcli0) is connected, 0 if not, -1 if unknown. */
int rt28xx_apcli_connected(PNET_DEV net_dev)
{
#ifdef APCLI_SUPPORT
	RTMP_ADAPTER *pAd;

	if (net_dev == NULL)
		return -1;
	pAd = RTMP_OS_NETDEV_GET_PRIV(net_dev);
	if (pAd == NULL)
		return -1;
	/* Valid: associated with the remote AP. With the MAC repeater on (bridged
	 * clients behind a Wi-Fi uplink) the control state can sit elsewhere while
	 * the link works, so either one means connected. */
	return ((pAd->ApCfg.ApCliTab[0].CtrlCurrState == APCLI_CTRL_CONNECTED) || pAd->ApCfg.ApCliTab[0].Valid)
		&& (pAd->ApCfg.ApCliTab[0].SsidLen != 0) && apcli_secured(pAd);
#else
	return -1;
#endif
}

/* Web UI: 1 when apcli0 is associated but the WPA handshake is not completed: it is in
 * progress, or the password is wrong. 0 otherwise, -1 if unknown. */
int rt28xx_apcli_auth_pending(PNET_DEV net_dev)
{
#ifdef APCLI_SUPPORT
	RTMP_ADAPTER *pAd;

	if (net_dev == NULL)
		return -1;
	pAd = RTMP_OS_NETDEV_GET_PRIV(net_dev);
	if (pAd == NULL)
		return -1;
	return pAd->ApCfg.ApCliTab[0].Valid && !apcli_secured(pAd);
#else
	return -1;
#endif
}

/* Web UI: associated Wi-Fi clients (MAC, network, signal, traffic, idle time, rate).
 * Reads the driver table like RTMPIoctlGetMacTable, without changing it. */
#include <wifi_clients.h>
int wifi_ui_get_clients(void *dev, struct wifi_ui_client *out, int max)
{
	RTMP_ADAPTER *pAd;
	PNET_DEV net_dev = (PNET_DEV)dev;
	int i, n = 0;

	if (net_dev == NULL || out == NULL || max <= 0)
		return 0;
	pAd = RTMP_OS_NETDEV_GET_PRIV(net_dev);
	if (pAd == NULL)
		return 0;
	/* same lock as the driver (scheduler lock): an entry cannot vanish during the copy */
	NdisAcquireSpinLock(&pAd->MacTabLock);
	for (i = 0; i < MAX_LEN_OF_MAC_TABLE && n < max; i++) {
		MAC_TABLE_ENTRY *pEntry = &pAd->MacTab.Content[i];
		struct wifi_ui_client *c;
		CHAR r0, r1;

		if (!IS_ENTRY_CLIENT(pEntry) || pEntry->Sst != SST_ASSOC)
			continue;
		c = &out[n++];
		NdisZeroMemory(c, sizeof(*c));
		NdisMoveMemory(c->mac, pEntry->Addr, 6);
		c->apidx = (unsigned char)pEntry->func_tb_idx;
		/* RSSI in dBm per antenna (0 = not measured): take the best */
		r0 = pEntry->RssiSample.AvgRssi[0];
		r1 = pEntry->RssiSample.AvgRssi[1];
		c->rssi = (r0 != 0 && (r1 == 0 || r0 > r1)) ? r0 : r1;
		c->connected = pEntry->StaConnectTime;
		c->idle = (unsigned int)pEntry->NoDataIdleCount;
		c->tx_bytes = (unsigned int)pEntry->TxBytes;
		c->rx_bytes = (unsigned int)pEntry->RxBytes;
		c->tx_bytes_hi = wifi_ui_bytes_hi(c->tx_bytes, pEntry->TxBytesHi, pEntry->TxBytesSeen);
		c->rx_bytes_hi = wifi_ui_bytes_hi(c->rx_bytes, pEntry->RxBytesHi, pEntry->RxBytesSeen);
		c->power_save = pEntry->PsMode ? 1 : 0;
		c->tx_phy = pEntry->HTPhyMode.word;
		/* last frame received from the client: same format as HTPhyMode */
		c->rx_phy = (USHORT)pEntry->LastRxRate;
	}
	NdisReleaseSpinLock(&pAd->MacTabLock);
	/* rates from the copied PHY words, outside the lock */
	for (i = 0; i < n; i++) {
		HTTRANSMIT_SETTING ph;
		ULONG rate = 0;
		ph.word = (USHORT)out[i].tx_phy;
		getRate(ph, &rate);
		out[i].rate_mbps = (unsigned int)rate;
		rate = 0;
		ph.word = (USHORT)out[i].rx_phy;
		if (ph.word)
			getRate(ph, &rate);
		out[i].rx_rate_mbps = (unsigned int)rate;
	}
	return n;
}

/* Web UI: quality of the link to the main router (apcli0, first entry). */
int wifi_ui_get_uplink(void *dev, struct wifi_ui_uplink *u)
{
#ifdef APCLI_SUPPORT
	RTMP_ADAPTER *pAd;
	PNET_DEV net_dev = (PNET_DEV)dev;
	APCLI_STRUCT *ap;
	MAC_TABLE_ENTRY *pEntry;
	ULONG rate = 0;
	CHAR r0, r1;
	UCHAR wcid;

	if (net_dev == NULL || u == NULL)
		return 0;
	NdisZeroMemory(u, sizeof(*u));
	pAd = RTMP_OS_NETDEV_GET_PRIV(net_dev);
	if (pAd == NULL)
		return 0;
	ap = &pAd->ApCfg.ApCliTab[0];
	NdisAcquireSpinLock(&pAd->MacTabLock);
	wcid = ap->MacTabWCID;
	if (!ap->Valid || !apcli_secured(pAd)) {
		NdisReleaseSpinLock(&pAd->MacTabLock);
		return 0;
	}
	pEntry = &pAd->MacTab.Content[wcid];
	NdisMoveMemory(u->bssid, pEntry->Addr, 6);
	r0 = pEntry->RssiSample.AvgRssi[0];
	r1 = pEntry->RssiSample.AvgRssi[1];
	u->rssi = (r0 != 0 && (r1 == 0 || r0 > r1)) ? r0 : r1;
	u->channel = pAd->CommonCfg.Channel;
	getRate(pEntry->HTPhyMode, &rate);
	u->rate_mbps = (unsigned int)rate;
	u->connected = pEntry->StaConnectTime;
	u->tx_bytes = (unsigned int)pEntry->TxBytes;
	u->rx_bytes = (unsigned int)pEntry->RxBytes;
	NdisReleaseSpinLock(&pAd->MacTabLock);
	return 1;
#else
	return 0;
#endif
}

/* Supervision: who holds the network clusters. Called from inside a cluster allocation, in any
 * context, with the scheduler locked: no lock, no list walk, only counters in arrays that are
 * part of the adapter block. */
int wifi_ui_get_bufhold(void *dev, struct wifi_ui_bufhold *h)
{
	RTMP_ADAPTER *pAd;
	PNET_DEV net_dev = (PNET_DEV)dev;
	unsigned int n, group = 0;
	int i, q;

	if (net_dev == NULL || h == NULL)
		return 0;
	pAd = RTMP_OS_NETDEV_GET_PRIV(net_dev);
	/* before the start and after the stop the reordering pool is not there */
	if (pAd == NULL || !RTMP_TEST_FLAG(pAd, fRTMP_ADAPTER_START_UP))
		return 0;
	NdisZeroMemory(h, sizeof(*h));
	h->rx_ring = RX_RING_SIZE + RX1_RING_SIZE;
#ifdef DOT11_N_SUPPORT
	h->reorder = BaReorderHeld(pAd);
#endif
	for (i = 0; i < 3 && i < pAd->ApCfg.BssidNum; i++) {
		unsigned int wcid = pAd->ApCfg.MBSSID[i].wdev.tr_tb_idx;
		STA_TR_ENTRY *tr;

		if (wcid < MAX_LEN_OF_MAC_TABLE || wcid >= MAX_LEN_OF_TR_TABLE)
			continue;
		tr = &pAd->MacTab.tr_entry[wcid];
		n = tr->ps_queue.Number;
		for (q = 0; q < WMM_QUE_NUM; q++)
			n += tr->tx_queue[q].Number;
		h->group[i] = n;
		group += n;
	}
	/* every station entry: clients, uplink and repeater entries, group entries */
	for (i = 0; i < MAX_LEN_OF_TR_TABLE; i++) {
		STA_TR_ENTRY *tr = &pAd->MacTab.tr_entry[i];

		n = tr->ps_queue.Number;
		for (q = 0; q < WMM_QUE_NUM; q++)
			n += tr->tx_queue[q].Number;
#ifdef UAPSD_SUPPORT
		/* frames for a sleeping U-APSD client wait in its MAC entry, not in tr_entry, and the
		 * last one of a service period is held apart */
		if (i < MAX_LEN_OF_MAC_TABLE) {
			for (q = 0; q < WMM_NUM_OF_AC; q++)
				n += pAd->MacTab.Content[i].UAPSDQueue[q].Number;
			if (pAd->MacTab.Content[i].pUAPSDEOSPFrame != NULL)
				n++;
		}
#endif /* UAPSD_SUPPORT */
		if (n == 0)
			continue;
		h->awake += n;
		if (i >= MAX_LEN_OF_MAC_TABLE)
			continue;
		if (IS_ENTRY_APCLI(&pAd->MacTab.Content[i])) {
			h->uplink += n;
		} else if (IS_ENTRY_CLIENT(&pAd->MacTab.Content[i]) && tr->PsMode == PWR_SAVE) {
			h->asleep += n;
			if (n > h->asleep_max)
				h->asleep_max = n;
		}
	}
	/* "awake" is what is left of the total */
	n = group + h->uplink + h->asleep;
	h->awake = h->awake > n ? h->awake - n : 0;
	/* per-AC queues outside the station entries (unicast copies of IGMP snooping) */
	for (q = 0; q < NUM_OF_TX_RING; q++)
		h->awake += pAd->TxSwQueue[q].Number;
	for (q = 0; q < NUM_OF_TX_RING && q < 4; q++)
		h->radio += (pAd->TxRing[q].TxCpuIdx + TX_RING_SIZE - pAd->TxRing[q].TxSwFreeIdx) % TX_RING_SIZE;
#ifdef MT_MAC
	h->radio += (pAd->TxBmcRing.TxCpuIdx + TX_RING_SIZE - pAd->TxBmcRing.TxSwFreeIdx) % TX_RING_SIZE;
#endif
	for (q = 0; q < LVWR_SWQ_QUEUES; q++)
		h->fifo[q] = pAd->lvwr_swq.used[q];
	return 1;
}

/* Supervision (init/health.c): received frames waiting for a missing one, and aggregation of
 * the traffic towards the main router. */
int wifi_ui_get_reorder(void *dev, struct wifi_ui_reorder *r)
{
#ifdef DOT11_N_SUPPORT
	RTMP_ADAPTER *pAd;
	PNET_DEV net_dev = (PNET_DEV)dev;

	if (net_dev == NULL || r == NULL)
		return 0;
	pAd = RTMP_OS_NETDEV_GET_PRIV(net_dev);
	if (pAd == NULL)
		return 0;
	NdisZeroMemory(r, sizeof(*r));
	r->held = BaReorderHeld(pAd);
	r->free = MAX_REORDERING_MPDU_NUM - r->held;
	r->timeout = BaReorderTimeoutFrames();
	/* aligned counters, read without lock */
	r->rx_drops = pAd->ApCfg.MBSSID[0].RxDropCount;
	r->rx_dup = lvwr_rx_drop_why[LVWR_RXDROP_DUP];
	r->rx_unknown = lvwr_rx_drop_why[LVWR_RXDROP_UNKNOWN];
	r->rx_refused = lvwr_rx_drop_why[LVWR_RXDROP_REFUSED];
	r->rx_short = lvwr_rx_drop_why[LVWR_RXDROP_SHORT];
	/* share of time the primary channel was busy, 0-255 in the driver, averaged over 50 beacons */
	r->chan_busy = -1;
#ifdef AP_QLOAD_SUPPORT
	if (pAd->phy_ctrl.FlgQloadEnable)
		r->chan_busy = (pAd->phy_ctrl.QloadChanUtil * 100 + 127) / 255;
#endif /* AP_QLOAD_SUPPORT */
	r->rx_fifo_full = pAd->Counters8023.RxNoBuffer;
	{
		int q;

		for (q = 0; q < LVWR_SWQ_QUEUES; q++) {
			r->tx_full[q] = lvwr_tx_stat.full[q];
			r->tx_quota[q] = lvwr_tx_stat.quota[q];
			r->tx_peak[q] = lvwr_tx_stat.peak[q];
		}
		r->tx_prio = lvwr_tx_stat.prio;
		r->tx_ring_full = pAd->PrivateInfo.TxRingFullCnt;
	}
	r->entries = pAd->MacTab.Size;
	r->uplink_ba = -1;
#ifdef APCLI_SUPPORT
	NdisAcquireSpinLock(&pAd->MacTabLock);
	if (pAd->ApCfg.ApCliTab[0].Valid && apcli_secured(pAd))
		r->uplink_ba = pAd->MacTab.Content[pAd->ApCfg.ApCliTab[0].MacTabWCID].TXBAbitmap & 1;
	NdisReleaseSpinLock(&pAd->MacTabLock);
#endif
	return 1;
#else
	return 0;
#endif
}

/* Web UI and supervision (init/health.c): recoveries of the radio since the interface was set
 * up. Only reads aligned counters: no lock, no driver state touched. */
int wifi_ui_get_radio(void *dev, struct wifi_ui_radio *r)
{
	RTMP_ADAPTER *pAd;
	PNET_DEV net_dev = (PNET_DEV)dev;
	int i;

	if (net_dev == NULL || r == NULL)
		return 0;
	pAd = RTMP_OS_NETDEV_GET_PRIV(net_dev);
	if (pAd == NULL)
		return 0;
	NdisZeroMemory(r, sizeof(*r));
#if defined(DBG) && defined(MT_MAC)
	for (i = 0; i < WIFI_UI_RADIO_BSS && i < MAX_MBSSID_NUM(pAd); i++)
		r->bcn_recovery[i] = pAd->ApCfg.MBSSID[i].bcn_recovery_num;
#endif
	r->pse_resets = pAd->PSEResetRunCount;
	r->pse_fails = pAd->PSEResetFailCount;
#ifdef RTMP_PCI_SUPPORT
	r->dma_resets = pAd->TxDMAResetCount + pAd->RxDMAResetCount;
	r->dma_fails = pAd->PDMAResetFailCount;
#endif
	r->bcn_stall = lvwr_bcn_stall_state(&r->stall_resets);
	return 1;
}
