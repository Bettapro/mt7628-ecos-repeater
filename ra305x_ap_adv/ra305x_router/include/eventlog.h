/*******************************************************************************
* FILE PURPOSE: log macro of the SDK and of the Wi-Fi driver
*
********************************************************************************
* FILE NAME: eventLog.h
*******************************************************************************/

#ifndef __EVENTLOG_H__
#define __EVENTLOG_H__
#ifndef LOGBUF_HOST_TEST
#include <cyg/kernel/kapi.h>
#endif
#include <str_def.h>

/* event level */
#define	SYS_LOG_EMERG	0	/* system is unusable */
#define	SYS_LOG_ALERT	1	/* action must be taken immediately */
#define	SYS_LOG_CRIT	2	/* critical conditions */
#define	SYS_LOG_ERR	3	/* error conditions */
#define	SYS_LOG_WARNING	4	/* warning conditions */
#define	SYS_LOG_NOTICE	5	/* normal but significant condition */
#define	SYS_LOG_INFO	6	/* informational */
#define	SYS_LOG_DEBUG	7	/* debug-level messages */

#define	INTERNAL_NOPRI	0x10	/* the "no priority" priority */
/* facility codes */
#define	LOG_KERN		(0<<3)		/* kernel messages */
#define	LOG_USER		(1<<3)		/* random user-level messages */
#define	LOG_AUTH		(2<<3)		/* security/authorization messages */
#define	LOG_SYSLOG		(3<<3)		/* messages generated internally by syslogd */
#define	LOG_DROPPK		(4<<3)		/* messages for drop packet */
#define	LOG_ANNOUNCE	(5<<3)		/* messages for announce */
//#define	LOG_DEBUG		(6<<3)		/* messages for debug */
#define LOGM_NULL		(0<<6)
#define LOGM_SYSTEM     (1<<6)
#define	LOGM_SATICIP	(2<<6)
#define	LOGM_DHCPC		(3<<6)
#define	LOGM_PPPOE		(4<<6)
#define	LOGM_PPTP		(5<<6)
#define	LOGM_L2TP		(6<<6)
#define	LOGM_PPPD		(7<<6)
#define	LOGM_DHCPD		(8<<6)
#define	LOGM_RIP		(9<<6)
#define	LOGM_HTTPD		(10<<6)
#define	LOGM_TCPIP		(11<<6)
#define	LOGM_FIREWALL 	(12<<6)
#define	LOGM_NAT		(13<<6)
#define LOGM_NTP		(14<<6)
#define LOGM_DNSMASQ	(15<<6)
#define LOGM_DDNS       (16<<6)
#define LOGM_UPNP       (17<<6)
#define LOGM_LOGD		(19<<6)

#define LOGM_CFG     	(21<<6)
#define LOGM_OS			(22<<6)
#define LOGM_MON		(23<<6)

#define LOGM_IGMP	(25<<6)
#define LOGM_WLAN	(26<<6)


#define	LOG_MAKEPRI(fac, pri)	(((fac) << 3) | (pri))
#define	LOG_NFACILITIES	24	/* current number of facilities */
#define	LOG_FACMASK	0x03f8	/* mask to extract facility part */

#ifndef WINDOWS_TYPE
#ifndef __RTMP_ECOS_TYPE_H_
typedef unsigned char UINT8;
typedef unsigned short UINT16;
typedef unsigned int UINT32;
#endif
#endif

//-------------------------------------------------------------------------------------
// SysLog(flags, format, ...): one line through diag_printf (serial, Telnet, log page
// and syslog server, init/logbuf.c). flags = facility | level | module, for example
// LOG_USER|SYS_LOG_INFO|LOGM_PPPOE. LOG_DROPPK messages are not printed; NOTICE ones
// are rate limited per module.
//----------------------------------------------------------------------------------------
void syslog_line(int flags, const char *fmt, ...);
#define SysLog(a,c...) syslog_line((a), ##c)

#endif /* __EVENTLOG_H__ */
