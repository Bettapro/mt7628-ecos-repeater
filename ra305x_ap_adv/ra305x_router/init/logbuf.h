/* Console log in RAM and to a remote syslog server (init/logbuf.c) */
#ifndef LOGBUF_H
#define LOGBUF_H

void logbuf_putc(char c);
int logbuf_read(char *out, int size);
int logbuf_parse_server(const char *s, unsigned long *ip, unsigned short *port);
void logbuf_capture(void);
void logbuf_start(void);
unsigned long logbuf_head(void);
void logbuf_copy(unsigned long pos, char *out, int n);
int logbuf_size(void);
void logbuf_serial_quiet(int on);
int logbuf_serial_quiet_get(void);
void logbuf_serial_wake(void);
int logbuf_serial_sleeping(void);

#endif
