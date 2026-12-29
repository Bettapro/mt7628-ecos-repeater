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
    cmd_proc.c

    Abstract:

    Revision History:
    Who         When            What
    --------    ----------      ------------------------------------------
*/

#include <pkgconf/io.h>
#include <pkgconf/io_serial.h>
#include <cyg/io/io.h>
#include <cyg/infra/diag.h>
#include <cyg/io/devtab.h>
#include <cyg/io/io.h>
#include <cli_cmd.h>
#include <stdio.h>
#include <errno.h>
#include <cyg/io/ttyio.h>
#include <sys/select.h>
#include <sys/sockio.h>
#include <fcntl.h>
#include <network.h>
#include <arpa/inet.h>
#include <cfg_def.h>
#include "telnet_auth.h"
/* sys/ioctl.h hides the prototype from _KERNEL builds */
int ioctl(int, unsigned long, ...);
#ifdef CONFIG_USBHOST
#include "../../drivers/usbhost/include/mu_hfi_if.h"
#include "../../drivers/usbhost/include/musb_if.h"
#endif

static char cur_cmd_buf[CLI_MAX_CMD_LEN];

#define CMD_HISTORY // enable command recording function

#ifdef CMD_HISTORY
#define MAX_CMD_HISTORY		10
static char cmd_history[MAX_CMD_HISTORY][CLI_MAX_CMD_LEN];
static int cmd_index=0;
static struct timeval select_timeout;
#define DEFAULT_TIMEOUT_VALUE   3600

#define CMD_DEV			"/dev/ser0"
static int  ser0;
fd_set      fd_rd;

#ifdef MODULE_TELNET
#define TELNET_ECHO         1
#define TELNET_SUPGOAHEAD   3
        
static int  fd_telnet = -1;
static int  fd_client = -1;
struct sockaddr_in sa_telnet;
struct sockaddr_in sa_client;
socklen_t sa_client_len = sizeof(sa_client);

#define TELNET_WITHOUT_AUTH     0
#define TELNET_IN_AUTH			1
#define TELNET_PASS_AUTH		2
#define CFG_SYS_USERS			0x010B0200
#define CFG_SYS_ADMPASS         0x01010200

#define FALSE 0
#define TRUE 1

static int haveAuth = TELNET_WITHOUT_AUTH;
static int tn_cr;  /* ultimo byte do telnet foi CR */
static int telnet_listener_start(void);
static char admps[256];
static char *userName = "Login as:";
static char *userNameError = "Invalid User Name\r\n";
static char *password = "Password:";
static char *telnetDisabled = "\r\nTelnet is disabled. In the web interface, set a Wi-Fi password and an admin password.\r\n";
extern int CFG_telnet_allowed(void);
static char *telnetSwitchedOff = "\r\nTelnet has been disabled: closing the connection.\r\n";
static char *passwordError = "Access denied\r\n";
#endif // MODULE_TELNET //
#endif //CMD_HISTORY

#define CLI_MAX_ARGV	 25

static char* argv_array[CLI_MAX_ARGV];

char* get_sys_adm_name(void) 
{	
	memset(admps, 0, 256);
	
	CFG_get(CFG_SYS_USERS, admps);

	return admps;
}

char* get_sys_adm_pass(void) 
{	
	memset(admps, 0, 256);
	
	CFG_get(CFG_SYS_ADMPASS, admps);

	return admps;
}

#ifdef MODULE_TELNET
/* set when a write to the client cannot complete: get_cmd() closes it */
static volatile int telnet_lost;
/* connection number, so a late failure does not drop the next client */
static volatile unsigned telnet_conn;
/* thread of get_cmd(), the only one allowed to wait for the client */
static cyg_handle_t telnet_console;
static int telnet_console_writing;
/* threads inside send() on the client socket */
static volatile int telnet_senders;
/* waits left to the current command, so a very slow client cannot hold the console */
static int telnet_cmd_waits = TELNET_SEND_CMD_WAITS;

/* never sleeps: SS_NBIO covers a full buffer, MSG_DONTWAIT a busy one */
static int telnet_send_once(void *ctx, const char *msg, int len)
{
	int n = send(*(int *)ctx, msg, len, MSG_DONTWAIT);

	if (n >= 0)
		return n;
	return errno == EWOULDBLOCK ? 0 : -1;
}

static void telnet_send_wait(void *ctx)
{
	telnet_cmd_waits--;
	cyg_thread_delay(TELNET_SEND_WAIT_TICKS);
}

/* An ISR or a DSR runs on the interrupt stack, and there cyg_thread_self() is the thread
 * it interrupted, which can be the console: the stack in use tells them apart. */
static int telnet_in_thread(cyg_handle_t thread)
{
	char here;

	return (cyg_addrword_t)&here - cyg_thread_get_stack_base(thread) < cyg_thread_get_stack_size(thread);
}

/* The only path that writes to the telnet client. It never closes the socket,
 * since any thread may be here: it marks the connection lost instead. */
static void telnet_write(const void *message, int messagelen)
{
	unsigned conn;
	cyg_handle_t self = cyg_thread_self();
	int console = self == telnet_console && telnet_in_thread(self);
	/* some commands print with the scheduler locked: sleeping there never returns */
	int may_wait = console && cyg_scheduler_read_lock() == 0;
	int waits, result, fd;

	/* send() takes the network mutex: never from an ISR or a DSR, both run with the scheduler
	 * locked, nor from a thread that locked it. The serial port and the log have the line. */
	if (!console && cyg_scheduler_read_lock() != 0)
		return;

	/* a diag_printf from inside send() on the console thread is dropped */
	/* checked and counted in one step: only the console writes before the login,
	 * and telnet_close_client() keeps the socket while a sender is counted,
	 * so fd stays ours even if fd_client changes */
	cyg_scheduler_lock();
	if (fd_client < 0 || telnet_lost || (console && telnet_console_writing)
	    || (!console && haveAuth != TELNET_PASS_AUTH))
	{
		cyg_scheduler_unlock();
		return;
	}
	conn = telnet_conn;
	fd = fd_client;
	telnet_senders++;
	cyg_scheduler_unlock();
	waits = may_wait && haveAuth == TELNET_PASS_AUTH ? TELNET_SEND_WAITS : 0;
	if (waits > telnet_cmd_waits)
		waits = telnet_cmd_waits;
	if (console)
		telnet_console_writing = 1;
	result = telnet_send_all(&fd, telnet_send_once, telnet_send_wait, message, messagelen, waits);
	if (console)
		telnet_console_writing = 0;
	/* text that cannot wait for a full buffer is dropped, the client stays */
	cyg_scheduler_lock();
	if ((result == TELNET_SEND_ERROR || (result == TELNET_SEND_FULL && may_wait))
	    && conn == telnet_conn)
		telnet_lost = 1;
	telnet_senders--;
	cyg_scheduler_unlock();
}

void telnet_printf(char *message, int messagelen)
{
    if ((haveAuth == TELNET_PASS_AUTH) 
        && (message != NULL)
        && (messagelen > 0))
    {
		telnet_write(message, messagelen);
    }    
}
#else
void telnet_printf(char *message, int messagelen) {}
#endif // MODULE_TELNET //

int get_argc(const char* string)
{
	int		argc;
	char*	p;

	argc=0;
	p=(char*)string;

	while(*p)
	{
		if( *p != ' '  &&  *p )
		{
			argc++ ;
			while( *p != ' '  &&  *p ) p++;
			continue ;
		}
		p++ ;
	}
	if (argc >= CLI_MAX_ARGV) argc = CLI_MAX_ARGV-1;
	return argc;
}

char** get_argv(const char* string)
{
	char*	p;
	int		n;

	n=0;
	memset(argv_array, 0, CLI_MAX_ARGV*sizeof(char *));
	p = (char* )string;
	while(*p)
	{
		argv_array[n] = p ;
		while( *p != ' '  &&  *p ) p++ ;
		*p++ = '\0';
		while( *p == ' '  &&  *p ) p++ ;
		n++ ;
		if (n == CLI_MAX_ARGV) break;
	}
	return (char** )&argv_array ;
}

void my_memset(void * dst, int v, int len)
{
	char *p=(char *)dst;
	int i;
	for (i=0;i<len;i++)
		*p++ = v&0xff;
}

#ifdef CMD_HISTORY
/* wrong telnet passwords since the last successful login: growing pause before the next try */
static int telnet_fails;
/* wrong passwords on the current connection: the third one closes it */
static int telnet_conn_fails;
/* text typed before login: kept apart from the command buffer shared with serial */
static char telnet_login[CLI_MAX_CMD_LEN];
static int telnet_login_len;
/* Telnet option negotiation of the current connection */
static struct telnet_iac telnet_iac;
/* last byte received from the client, for the idle timeout before login */
static cyg_tick_count_t telnet_last_rx;
/* when the client was accepted, for the login deadline */
static cyg_tick_count_t telnet_accepted;
/* last check that the open session is still allowed */
static unsigned long long telnet_last_check;

/* descriptor of a closed client still used by a sender, -1 if none */
static int telnet_held_fd = -1;

/* No client is accepted while a descriptor is held, so no new sender is counted
 * and there is never a second one to hold */
static void telnet_close_held(void)
{
	if (telnet_held_fd < 0 || telnet_senders)
		return;
	close(telnet_held_fd);
	telnet_held_fd = -1;
	FD_SET(fd_telnet, &fd_rd);
}

/* Close the telnet client and go back to accepting connections */
static void telnet_close_client(void)
{
	int waits;

	/* no other thread starts a send from here on; those already in send() must
	 * leave it before the descriptor number can be reused */
	cyg_scheduler_lock();
	haveAuth = TELNET_WITHOUT_AUTH;
	telnet_conn++;
	cyg_scheduler_unlock();
	for (waits = 0; telnet_senders && waits < TELNET_CLOSE_WAITS; waits++)
		cyg_thread_delay(1);
	/* a late sender keeps the descriptor: telnet_close_held() closes it */
	if (telnet_senders)
		telnet_held_fd = fd_client;
	else
		close(fd_client);
	telnet_conn_fails = 0;
	tn_cr = 0;
	telnet_login_len = 0;
	telnet_iac_reset(&telnet_iac);
	select_timeout.tv_sec = DEFAULT_TIMEOUT_VALUE;
	FD_CLR(fd_client, &fd_rd);
	if (telnet_held_fd < 0)
		FD_SET(fd_telnet, &fd_rd);
	fd_client = -1;
	telnet_lost = 0;
}

/* fd_set based callbacks for telnet_drain_input() */
static int drain_avail(void *ctx)
{
	fd_set fds;
	struct timeval tv;
	int fd = *(int *)ctx;

	FD_ZERO(&fds);
	FD_SET(fd, &fds);
	tv.tv_sec = 0;
	tv.tv_usec = 0;
	return select(fd + 1, &fds, NULL, NULL, &tv);
}

static int drain_read(void *ctx, unsigned char *b, int len)
{
	return read(*(int *)ctx, b, len);
}

static void get_cmd(char *buf, char *promt)
{
	unsigned char c;
	int clen, size=0;
	unsigned char esc_state = 0;
	int esc;
	int idx = cmd_index;
	char erase_line[]={0x1b, '[', '2', 'K', '\0'};
    int err;
    int readlen;
    int drain_fd;

#ifdef MODULE_TELNET
	telnet_console = cyg_thread_self();
	telnet_cmd_waits = TELNET_SEND_CMD_WAITS;
#endif
	while(1)
    {
        int maxfd;

        /* prevent input buffer overflows */
        if (size >= (CLI_MAX_CMD_LEN - 1))
        {
            diag_printf("\nWARNING : The maximum input size is %d bits long\n", CLI_MAX_CMD_LEN);
            buf[0] = '\0';
            return;
        }

#ifdef MODULE_TELNET
        /* drop a client that stopped reading, or one that has not logged in and is
         * silent or out of time (select wakes up every 2 s) */
        if (fd_client >= 0
            && (telnet_lost || telnet_login_expired(haveAuth == TELNET_PASS_AUTH,
                                                    cyg_current_time(), telnet_last_rx,
                                                    telnet_accepted)))
        {
            /* a command half typed by the client is not left to the serial port */
            if (haveAuth == TELNET_PASS_AUTH)
                size = 0;
            telnet_close_client();
        }

        /* telnet switched off with a session open: close it too */
        if (fd_client >= 0 && haveAuth == TELNET_PASS_AUTH
            && telnet_allowed_check_due(cyg_current_time(), &telnet_last_check)
            && !CFG_telnet_allowed())
        {
            telnet_write(telnetSwitchedOff, strlen(telnetSwitchedOff));
            size = 0;
            telnet_close_client();
        }

        telnet_close_held();
#endif
        struct timeval wait_timeout = select_timeout;
        fd_set rd_res = fd_rd;
        maxfd = ser0;
#ifdef MODULE_TELNET
        if (fd_telnet > maxfd)
            maxfd = fd_telnet;
        if (fd_telnet < 0 || telnet_held_fd >= 0) {
            wait_timeout.tv_sec = 1;
            wait_timeout.tv_usec = 0;
        }
        if (fd_client >= 0 && FD_ISSET(fd_client, &fd_rd) && fd_client > maxfd)
            maxfd = fd_client;
#endif
        c = 0;
        err = select(maxfd + 1, &rd_res, NULL, NULL, &wait_timeout);
        
        if (err == 0) // select timeout
        {
#ifdef MODULE_TELNET
            if (fd_telnet < 0)
                telnet_listener_start();
#endif
            continue;
        }
        
        if (err < 0)
        {
            diag_printf("select returned error: %s\n", strerror(err));
            break;
        }
        
        if( FD_ISSET( ser0, &rd_res ) )
        {
            readlen = read( ser0, &c, 1);
            if (readlen < 1)
                continue;
            /* serial line in use: show the console messages again (quiet console option) */
            { extern void logbuf_serial_wake(void); logbuf_serial_wake(); }
        }

#ifdef MODULE_TELNET
        /* a serial byte is in c: the sockets stay readable for the next round */
        if (FD_ISSET( ser0, &rd_res ))
        {
            FD_ZERO(&rd_res);
            FD_SET(ser0, &rd_res);
        }

        if(fd_telnet >= 0 && FD_ISSET(fd_telnet, &rd_res ))
        {       
            fd_client = accept( fd_telnet, (struct sockaddr *)&sa_client, &sa_client_len);
            if (fd_client < 0 )
            {
                diag_printf("socket() returned error: %s\n", strerror(fd_client));
                continue;
            }

            {
                int nonblock = 1;

                telnet_conn++;
                /* a blocking socket would let the client stop the console */
                telnet_lost = ioctl(fd_client, FIONBIO, &nonblock) < 0;
            }

            telnet_iac_reset(&telnet_iac);
            {
                unsigned char offer[TELNET_OFFER_LEN];

                /* the client leaves the echo to us, so the password is not shown */
                telnet_write(offer, telnet_option_offer(&telnet_iac, offer));
            }
            telnet_write(userName, strlen(userName));
            telnet_conn_fails = 0;
            tn_cr = 0;
            telnet_login_len = 0;
            telnet_last_rx = cyg_current_time();
            telnet_accepted = telnet_last_rx;
            select_timeout.tv_sec = 2;
            haveAuth = TELNET_WITHOUT_AUTH;
            FD_CLR(fd_telnet, &fd_rd);
            FD_SET(fd_client, &fd_rd);
            continue;
        }
        
        if(fd_client >= 0 && FD_ISSET(fd_client, &rd_res ))
        {
            int iac;

            readlen = read(fd_client, &c, 1);
            if (readlen < 1)
            {
                telnet_close_client();
                continue;
            }
            telnet_last_rx = cyg_current_time();

            if (c != 0xd && c != 0xa && c != 0)
                tn_cr = 0;

            /* one byte per select() round, so a partial IAC sequence never blocks */
            iac = telnet_iac_feed(&telnet_iac, c);
            if (iac == TELNET_IAC_NONE)
                continue;
            if (iac == TELNET_IAC_OPTION)
            {
                unsigned char ResponseOption[3];

                ResponseOption[0] = TELNET_IAC;
                ResponseOption[1] = telnet_option_reply(&telnet_iac, c);
                ResponseOption[2] = c;
                if (ResponseOption[1])
                    telnet_write(ResponseOption, 3);
                continue;
            }

            if (telnet_echo_on(&telnet_iac))
            {
                char echo[TELNET_ECHO_MAX];
                int n = telnet_echo_bytes(haveAuth == TELNET_PASS_AUTH ? TELNET_ECHO_SHELL
                                          : haveAuth == TELNET_IN_AUTH ? TELNET_ECHO_PASSWORD
                                          : TELNET_ECHO_NAME,
                                          c, tn_cr, telnet_login_len, sizeof(telnet_login), echo);

                if (n)
                    telnet_write(echo, n);
                /* typed text on the serial console too; the console draws Enter and erase */
                if (haveAuth == TELNET_PASS_AUTH && c >= 0x20 && c != 0x7f && c != TELNET_IAC)
                    write(ser0, &c, 1);
            }

            if (c == 0 || (c == 0xa && tn_cr))
            {
                /* NUL, ou LF logo apos CR: o CR ja fechou a linha */
                tn_cr = 0;
                continue;
            }
            else if (c == 0xa || c == 0xd)
            {
                /* Enter de cliente telnet: CR, CR+LF ou CR+NUL */
                tn_cr = (c == 0xd);
                telnet_login[telnet_login_len] = '\0';
                switch(haveAuth)
                {
                    case TELNET_WITHOUT_AUTH:
                        /* check the input username is correct or not*/
    					if (!CFG_telnet_allowed())
    					{
    						telnet_write(telnetDisabled, strlen(telnetDisabled));
    						telnet_write(userName, strlen(userName));
    					}
    					else if (!strcmp(telnet_login, get_sys_adm_name()))  
    					{
    						telnet_write(password, strlen(password));
    						haveAuth = TELNET_IN_AUTH;
    					}
    					else
    					{
    						telnet_write(userNameError, strlen(userNameError));
    						telnet_write(userName, strlen(userName));
    					}     
                        telnet_login_len = 0;
                        continue; 
                        break;
                    case TELNET_IN_AUTH:
                        /* check the input password is correct or not*/
    					if (CFG_telnet_allowed() && !strcmp(telnet_login, get_sys_adm_pass())) 
    					{
    						haveAuth = TELNET_PASS_AUTH;                            
    						telnet_fails = 0;
						telnet_conn_fails = 0;
    						telnet_login_len = 0;
    						buf[0] = '\0';
    						return;
    					}
    					else
    					{
    						/* attempt limit: growing pause before the next try */
						int delay_ticks;
						int action = telnet_auth_register_fail(&telnet_conn_fails, &telnet_fails, &delay_ticks);

    						diag_printf("telnet: wrong password (%d)\n", telnet_fails);
						cyg_thread_delay(delay_ticks);
						/* Drop input queued during the refusal delay; serial is never closed */
						drain_fd = ser0;
						telnet_drain_input(&drain_fd, drain_avail, drain_read);
						drain_fd = fd_client;
						if (telnet_drain_input(&drain_fd, drain_avail, drain_read) < 0)
						{
							/* the client went away during the delay */
							telnet_close_client();
							continue;
						}
						if (action == TELNET_AUTH_CLOSE)
						{
							diag_printf("telnet: too many wrong passwords, connection closed\n");
							telnet_close_client();
							continue;
						}
    						telnet_write(passwordError, strlen(passwordError));
    						telnet_write(password, strlen(password));
    						telnet_login_len = 0;
    						continue;
    					}                    
                        break;
                    case TELNET_PASS_AUTH:
                        /* close the telnet connection if typing the command "exit" or "logout" from telnet clients */
    					buf[size] = '\0';
    					if ((!strcmp(buf, "logout")) || (!strcmp(buf, "exit"))) 
    					{
    						telnet_close_client();
                            size = 0;
                            continue; 
    					}	
                        break;
                }
                c = 0xd;
            } 
            else if (c == 0x3) // Ctrl + c
            {
                if (haveAuth == TELNET_PASS_AUTH)
                    size = 0;
                telnet_close_client();
                continue;
            }

            /* input before login is only login text: it never reaches the command switch */
            if (haveAuth != TELNET_PASS_AUTH)
            {
                telnet_login_input(c, telnet_login, &telnet_login_len, sizeof(telnet_login));
                continue;
            }
        }
#endif // MODULE_TELNET //

        esc = console_esc_feed(&esc_state, c);
        if (esc == CONSOLE_ESC_PART)
            continue;

       	switch (c) {
        	case 0x8:    /* drop through */
            case 0x7f:
                size -= 1;  // erase one character + 'backspace' char
                if (size < 0) {
                    size = 0;
                } else {
                    clen = 3;
                    diag_printf("\b \b");
                }
                continue;
#ifdef CYGDBG_HAL_DEBUG_GDB_INCLUDE_STUBS
            case 0x7:   /* control-c , enter the debug mode */
                diag_printf("CTRL-G");
                breakpoint();
                continue;
                break;
#endif
			case 0x3b:   /* case of ; */
			case 0xd:
                if( FD_ISSET( ser0, &rd_res ))
                {
                    clen = 1;
                    diag_printf("\n");
                } else
                {
                    clen = 1;
                    write(ser0, "\r\n", 2);
                }
                buf[size] = '\0';
                return;
            case 0xa:
                if( FD_ISSET( ser0, &rd_res ))
                {
                    clen = 1;
                    diag_printf("\r");
                }
                continue;
			case 0x41: // up
				if(esc == CONSOLE_ESC_FINAL){
					clen = 4;
                    diag_printf("%s", erase_line);
					diag_printf("\r%s>", promt);
					if(--idx < 0)
						idx = MAX_CMD_HISTORY-1;
					memcpy(buf, cmd_history[idx], CLI_MAX_CMD_LEN);
					clen = strlen(buf);
					size = clen;
                    buf[clen] = '\0';
                    diag_printf("%s", buf);                    
					continue;
				}
				break;
			case 0x42: //down
				if(esc == CONSOLE_ESC_FINAL){
					clen = 4;
                    diag_printf("%s", erase_line);
					diag_printf("\r%s>", promt);
					if(++idx > MAX_CMD_HISTORY-1)
						idx = 0;
					memcpy(buf, cmd_history[idx], CLI_MAX_CMD_LEN);
					clen = strlen(buf);
					size = clen;
                    buf[clen] = '\0';
                    diag_printf("%s", buf);                    
					continue;
				}
				break;
			case 0x43: //right
			// fix me
			case 0x44: //left
			// fix me
            default:
                break;
		}

        if( FD_ISSET( ser0, &rd_res ))
        {
            clen = 1;
            diag_printf("%c", c);
        }
        buf[size++] = c;
	}
}

void show_history(void)
{
	int i = cmd_index;
	
	do{
		if(--i < 0)
			i = MAX_CMD_HISTORY;
		diag_printf("%d: %s\n", i, cmd_history[i]);
	}while(i == cmd_index);
}

inline void save_in_history(char *buf)
{
	if(MAX_CMD_HISTORY-1 < cmd_index)
		cmd_index = 0;
	memcpy(cmd_history[cmd_index++], buf, CLI_MAX_CMD_LEN);
}
#endif //CMD_HISTORY

#ifdef CONFIG_USBHOST
//static MBlockFunc_T MUSBBlkFuncTbltest;
static cyg_handle_t usb_test_thread_h;
static cyg_thread usb_test_thread;
static char usb_test_stack[2048];
static int usb_flag = 0;

void usb_start()
{
	MBlockFunc_T MUSBBlkFuncTbltest;
	MBlockFunc_T *pMUSBBlkFuncTbl = &MUSBBlkFuncTbltest;
    MUSB_GetBlkFuncTbl(pMUSBBlkFuncTbl);
    int len = 4;
    int i = 0;
	cyg_uint8 *buf = (cyg_uint8 *)malloc(len*4096);
    memset(buf,0xa5,len*4096);
    int block_num = 0;
    time_t tm1,tm2;
    time(&tm1);
    int ret = 0;
	while(1)
	{
		if(usb_flag == 0)
		{
			cyg_thread_exit();
		}
    	time(&tm1);
		i = 0;
		block_num = 100000;
	    while((i < 10000) && usb_flag)
	    {
	        ret = pMUSBBlkFuncTbl->pfnRead(block_num,(cyg_uint32)buf,len*4096);
        	if(0 > ret){diag_printf("read fail\n");break;} 
			
	        ret = pMUSBBlkFuncTbl->pfnWrite(block_num+400000,(cyg_uint32)buf,len*4096);
	        if(0 > ret){diag_printf("write fail\n");break;} 
	        i++;
	        block_num += 32;   
	    }
		time(&tm2);
		if(((tm2-tm1) > 0) && (i > 0))
            diag_printf("usb read/write performace: %6dKB/s\n",(2*(i+1)*len*4096)/(tm2-tm1)/1024);
	}
    //free(buf);
}
int usb_test_init( void )
{
	//usb_flag= 0;
	cyg_thread_create(6, (cyg_thread_entry_t *)usb_start, (cyg_addrword_t)0, "USB_Test",
                          (void *)&usb_test_stack[0], sizeof(usb_test_stack), &usb_test_thread_h, &usb_test_thread);
	cyg_thread_resume(usb_test_thread_h);
}
#endif
#ifdef MODULE_TELNET
/* DHCP may finish before LAN_start installs the IPv4 address.  BSD bind
 * returns EADDRNOTAVAIL until an IPv4 interface exists; retry from the
 * serial console's idle loop rather than losing both management paths. */
static int telnet_listener_start(void)
{
    unsigned int opt = 1;
    int err;

    fd_telnet = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd_telnet < 0 )
    {
        diag_printf("telnet socket failed: fd=%d errno=%d (%s)\n", fd_telnet, errno, strerror(errno));
        goto telnet_unavailable;
    }
	/* complete the socket structure */
	memset(&sa_telnet, 0, sizeof(sa_telnet));
	sa_telnet.sin_len = sizeof(sa_telnet);
	sa_telnet.sin_family = AF_INET;
	sa_telnet.sin_addr.s_addr = INADDR_ANY;
	sa_telnet.sin_port = htons(23);

    err = setsockopt(fd_telnet, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    if ( err < 0 )
	{
        diag_printf("telnet setsockopt failed: fd=%d errno=%d (%s)\n", fd_telnet, errno, strerror(errno));
        goto telnet_unavailable;
	}

    err = bind(fd_telnet, (struct sockaddr *) &sa_telnet, sizeof(sa_telnet));
    if ( err < 0 )
	{
        /* until the LAN has an address the bind fails every second: print only 1 time in 30 */
        static int bind_fail_count = 0;
        if ((bind_fail_count++ % 30) == 0)
            diag_printf("telnet bind failed: fd=%d errno=%d (%s), tentativo %d\n", fd_telnet, errno, strerror(errno), bind_fail_count);
        goto telnet_unavailable;
	}

    err = listen(fd_telnet, 3);
    if ( err < 0 )
	{
        diag_printf("telnet listen failed: fd=%d errno=%d (%s)\n", fd_telnet, errno, strerror(errno));
        goto telnet_unavailable;
	}

    FD_SET(fd_telnet, &fd_rd);
    diag_printf("CLI ready: serial fd=%d, telnet fd=%d, port=23\n", ser0, fd_telnet);
    return 0;

telnet_unavailable:
    if (fd_telnet >= 0)
        close(fd_telnet);
    fd_telnet = -1;
    return -1;

}
#endif

int CLI_cmd_init()
{

#ifdef 	CMD_HISTORY
    select_timeout.tv_sec = DEFAULT_TIMEOUT_VALUE;
    select_timeout.tv_usec= 0;

    FD_ZERO( &fd_rd );
    ser0 = open("/dev/ser0", O_RDWR);
    if ( ser0 < 0 )
    {
        diag_printf("open(/dev/ser0) failed: errno=%d (%s)\n", errno, strerror(errno));
        return -1;
    }
    FD_SET( ser0, &fd_rd );

#ifdef MODULE_TELNET
    if (telnet_listener_start() < 0)
        diag_printf("CLI: telnet pending; serial active, retry in 1s\n");
#endif // MODULE_TELNET //
#endif // CMD_HISTORY //
    return 0;
}

void CLI_cmd_proc(stCLI_cmd * cmds)
{
	int		argc;
	char**		argv;
	int             count, retval;
	stCLI_cmd       *cp;
	int 		found;
	static          int enter_level=0;
	int             help_mode;

	if (enter_level++ > 10)
	{
		diag_printf("enter level > 10\n\r");
		return ;
	}

	if (cmds->func && !(cmds->mode & CLI_CMD_FLAG_INITED))
	{
		cmds->func(0,0);
		cmds->mode |= CLI_CMD_FLAG_INITED ;
	}

	while(1)
	{

		diag_printf("%s>", cmds->name );	// show root prompt

		//memset(last_cmd_buf,0,CLI_MAX_CMD_LEN);

		my_memset(cur_cmd_buf, 0 , CLI_MAX_CMD_LEN);
#ifndef	CMD_HISTORY 
		gets(cur_cmd_buf);
#else
		get_cmd(cur_cmd_buf, cmds->name);
		if(cur_cmd_buf[0])		// record into history
			save_in_history(cur_cmd_buf);
#endif //CMD_HISTORY

		argc = get_argc((const char *)cur_cmd_buf);
		argv = (char**)get_argv((const char *)cur_cmd_buf);

		if(argc < 1) continue;

		if (!strcmp(argv[0], "reboot" ))
		{	
			mon_snd_cmd(MON_CMD_REBOOT);
			return;
		}

		help_mode=0;
		if ( (! strcmp( argv[0], "help" ) ||  (*(argv[0])=='?') ) )
		{
			help_mode=1;
			if (argc > 1)
				help_mode++; // 2 "help cmds"
		}
		else if ( (! strcmp( argv[0], "ls" )) )
		{
			help_mode=1;
		}
		else if (! strcmp( argv[0], "cd" ))
		{
			if ((argc > 1) && (! strcmp( argv[1], ".." )))
			{
				argv[0] = "up";

			}
			else if (argc > 1)
				strcpy(argv[0], argv[1]);
			else
				help_mode=1;                
		}
#ifdef CONFIG_WIRELESS
		if (!strcmp(argv[0], "iwpriv" ))
		{	
			CmdIwpriv(argc - 1, argv + 1);
			found = 1;
			goto exit;
		}
#endif // CONFIG_WIRELESS //
#ifdef CONFIG_CLI_OS_CMD
		if ((!strcmp(argv[0], "mbuf")) || (!strcmp(argv[0], "mem")))
		{	
			os_show_mem(argc - 1, argv + 1);
			found = 1;
			goto exit;
		}
		if (!strcmp(argv[0], "reg" ))
		{	
			os_register_cmd(argc - 1, argv + 1);
			found = 1;
			goto exit;
		}
#endif
#ifdef CONFIG_USBHOST
		if (!strcmp(argv[0], "usb_start" ))
		{	
			usb_flag = 1;
			//cyg_thread_resume(usb_test_thread_h);
			usb_test_init();
			found = 1;
			goto exit;
		}
		if (!strcmp(argv[0], "usb_stop" ))
		{	
			usb_flag = 0;
			//cyg_thread_suspend(usb_test_thread_h);
			found = 1;
			goto exit;
		}
#endif		
		found=0;
		for(cp=cmds->next,count=0; cp ; cp=cp->next )
		{
			switch (help_mode)
			{
				case 1: // single help
					if (! (cp->mode & CLI_CMD_FLAG_HIDE )) {
						diag_printf("%-12s", cp->name);
						if ( count++ > 5 )
						{
							printf("\n\r");
							count=0;
						}
					}
					break;

				case 2:
					if( ! strcmp( argv[1], cp->name ) )
					{
						diag_printf("%s\n\r", cp->doc);
						found++;
					}
					break;

				default:	// found
					if (! strcmp( argv[0], "up" ))
					{

						if (enter_level > 1)
						{
							if (cmds->prev)
								cmds = cmds->prev; // set to the parent cmd table
							enter_level--;
							return ;
						}
						found++;
					} 
					else if( ! strcmp( argv[0], cp->name ) )
					{
						if (cp->mode & CLI_CMD_FLAG_SUBCMD )
						{
							CLI_cmd_proc((stCLI_cmd * )(cp->func));
						}
						else
						{
							retval = cp->func(argc-1, argv+1);
						}
						found++;
					}
					break;
			} //switch 

			if (found)
				break;
		} // for (cp=cmds

exit:
		if ((!found)&&(help_mode!=1))
			diag_printf("Unknown Command !\r\n");
		else
			diag_printf("\n\r");

	}
}


/*
	to add a new command (news) entry following to the current 
	command (cur).
*/
int CLI_add_cmd(stCLI_cmd * cur,  stCLI_cmd * newc)
{
	if (cur->next)
	{
		cur->next->prev=newc;
		newc->next=cur->next;
	}
	else // last one
	{
		newc->next=0;
	}
	
	newc->prev = cur;
	cur->next = newc;

	return 0;
}

/*
	To find, and delete a command entry from the current command list
	according to the name.
*/
int CLI_del_cmd(stCLI_cmd * cur,  char * name)
{
	stCLI_cmd  * cp;

	for (cp=cur; cp->next; cp=cp->next)
	{	
		if (strcmp(cp->name, name))
			continue;
		// yes, delete it
		if (cp->next)
		{
			cp->next->prev=cp->prev;
			cp->prev->next=cp->next;
		}
		else // last one
		{
			cp->next=0;
		}
		return 0;
	}	
	return -1;
}

/*
	init the commands from an array to a link list
*/
int CLI_init_cmd(stCLI_cmd * cmds,  int size)
{
	int i;
	
	for (i=1; i < size  ; i++)
	{
		CLI_add_cmd(&cmds[i-1], &cmds[i]);
	}

	return 0;
}


