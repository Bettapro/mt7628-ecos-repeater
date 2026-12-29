/* sys.h on eCos (MT7628KN extender firmware): BSD sockets, poll() over
 * select(), the DNS servers of the uplink, and an entropy
 * pool for x_getrandom. Returns >= 0 on success, -errno on error. */
#include <cyg/kernel/kapi.h>
#include <network.h>
#include <sys/select.h>
#include <unistd.h>
#include <string.h>
#include <stdio.h>
#include <arpa/inet.h>
#include <cfg_dns.h>
#include "sys.h"
#include "blake2s.h"
#include "crypto_ecos.h"

/* The call is evaluated exactly once: as a macro that used its argument
 * twice, every socket(), connect() and write() ran twice (two sockets per
 * socket() call leaked descriptors, each TLS record went out twice). */
static long ret(long r)
{
	return r < 0 ? -(long)(errno ? errno : EIO) : r;
}
#define RET(r) ret((long)(r))

long x_socket(int domain, int type, int proto)
{
	return RET(socket(domain, type, proto));
}

long x_connect(int fd, const struct sockaddr_in *a)
{
	struct sockaddr_in s = *a;
	s.sin_len = sizeof s;
	return RET(connect(fd, (struct sockaddr *)&s, sizeof s));
}

long x_setsockopt(int fd, int level, int opt, const void *v, unsigned len)
{
	/* SO_SNDTIMEO/SO_RCVTIMEO: struct timeval on this stack too */
	return RET(setsockopt(fd, level, opt, v, len));
}

long x_poll(struct pollfd *fds, unsigned n, int ms)
{
	fd_set rd, wr;
	struct timeval tv, *tp = 0;
	unsigned i;
	int max = -1, r, ready = 0;

	FD_ZERO(&rd);
	FD_ZERO(&wr);
	for (i = 0; i < n; i++) {
		fds[i].revents = 0;
		if (fds[i].fd < 0) continue;
		if (fds[i].events & POLLIN) FD_SET(fds[i].fd, &rd);
		if (fds[i].events & POLLOUT) FD_SET(fds[i].fd, &wr);
		if (fds[i].fd > max) max = fds[i].fd;
	}
	if (ms >= 0) {
		tv.tv_sec = ms / 1000;
		tv.tv_usec = (ms % 1000) * 1000;
		tp = &tv;
	}
	r = select(max + 1, &rd, &wr, 0, tp);
	if (r < 0) return -(long)(errno ? errno : EIO);
	for (i = 0; i < n; i++) {
		if (fds[i].fd < 0) continue;
		/* EOF and errors show up as readable; read() then returns 0 or -1 */
		if (FD_ISSET(fds[i].fd, &rd)) fds[i].revents |= POLLIN;
		if (FD_ISSET(fds[i].fd, &wr)) fds[i].revents |= POLLOUT;
		if (fds[i].revents) ready++;
	}
	return ready;
}

long x_read(int fd, void *b, size_t n)
{
	return RET(read(fd, b, n));
}

long x_write(int fd, const void *b, size_t n)
{
	return RET(write(fd, b, n));
}

long x_sendto(int fd, const void *b, size_t n, const struct sockaddr_in *a)
{
	struct sockaddr_in s = *a;
	s.sin_len = sizeof s;
	return RET(sendto(fd, b, n, 0, (struct sockaddr *)&s, sizeof s));
}

long x_recv(int fd, void *b, size_t n, int flags)
{
	return RET(recv(fd, b, n, flags));
}

long x_recvfrom(int fd, void *b, size_t n, int flags, struct sockaddr_in *from)
{
	socklen_t len = sizeof *from;
	return RET(recvfrom(fd, b, n, flags, (struct sockaddr *)from, &len));
}

long x_bind(int fd, const struct sockaddr_in *a)
{
	struct sockaddr_in s = *a;
	s.sin_len = sizeof s;
	return RET(bind(fd, (struct sockaddr *)&s, sizeof s));
}

long x_close(int fd)
{
	return RET(close(fd));
}

/* No files: random_bytes (util.c) has only /dev/urandom to fall back on, and there is none. */
long x_open(const char *path)
{
	(void)path;
	return -ENOENT;
}

/* The DNS servers from the upstream DHCP or the settings, read on every lookup. */
int x_dns_server(int i, uint8_t ip[4])
{
	struct in_addr a;
	a.s_addr = DNS_group_get(i);
	if (!a.s_addr) return -1;
	memcpy(ip, &a.s_addr, 4);
	return 0;
}

long x_now(void)
{
	return (long)(cyg_current_time() / 100);
}

void x_sleep(unsigned s)
{
	cyg_thread_delay((cyg_tick_count_t)s * 100);
}

void x_log(const char *m)
{
	diag_printf("%s\n", m);
}

/* ---------------------------------------------------------------- entropy
 * No hardware RNG is documented for the MT7628KN. The pool hashes:
 * CP0 Count (CPU cycle counter) sampled across timer interrupts, the
 * seed saved in flash (renewed when a WireGuard key is made and after an hour of
 * uptime with WireGuard or the group on, wg/wg_ecos.c), MAC, uptime and network
 * timing. Output: BLAKE2s(key || counter || Count), and the key is
 * ratcheted after every call so earlier output cannot be recomputed.
 *
 * Two steps: a short collection before the Wi-Fi networks go on, which keys the
 * pool (their group keys come from x_getrandom), then the full one from the
 * WireGuard boot thread, folded into that key. Count restarts at every clock
 * tick, so a sample only holds the jitter of the wakeup. */

/* ticks sampled by one round, and the full collection's rounds */
#define ENTROPY_SAMPLES	64
#define ENTROPY_ROUNDS	8

static blake2s_ctx pool;
static uint8_t pool_key[32];
static uint32_t pool_ctr;
static int pool_ready;		/* keyed: x_getrandom answers */
static int pool_full;		/* the full collection is in the key */

#ifndef ENTROPY_HOST_TEST
static inline uint32_t cp0_count(void)
{
	uint32_t c;
	__asm__ __volatile__("mfc0 %0, $9" : "=r"(c));
	return c;
}
#endif

void crypto_entropy_add(const void *d, size_t n)
{
	uint32_t c = cp0_count();
	/* the pool is one state for every caller: a few BLAKE2s blocks, no blocking call inside */
	cyg_scheduler_lock();
	if (!pool_ready && pool_ctr == 0) {
		blake2s_init(&pool);
		pool_ctr = 1;
	}
	if (pool_ready) {
		/* the pool is finished (the hash of the boot jitter is the key): later input, such as
		 * the time of the first packets, is folded into the key the way the ratchet does:
		 * BLAKE2s(key || Count || input) */
		blake2s_ctx x;
		blake2s_init(&x);
		blake2s_update(&x, pool_key, 32);
		blake2s_update(&x, (const uint8_t *)&c, sizeof c);
		blake2s_update(&x, (const uint8_t *)d, n);
		blake2s_final(&x, pool_key);
	} else {
		blake2s_update(&pool, (const uint8_t *)&c, sizeof c);
		blake2s_update(&pool, (const uint8_t *)d, n);
	}
	cyg_scheduler_unlock();
}

static void pool_sample(int rounds)
{
	uint32_t s[ENTROPY_SAMPLES];
	int i, j;

	for (j = 0; j < rounds; j++) {
		for (i = 0; i < ENTROPY_SAMPLES; i++) {
			s[i] = cp0_count();
			/* Wake on the next tick: the cycle count at wakeup varies
			 * with interrupt and scheduling latency. */
			cyg_thread_delay(1);
		}
		crypto_entropy_add(s, sizeof s);
	}
	{
		cyg_tick_count_t t = cyg_current_time();
		crypto_entropy_add(&t, sizeof t);
	}
}

/* the hash of what was added so far becomes the key, once: a later call must not replace it */
static void pool_key_init(void)
{
	cyg_scheduler_lock();
	if (!pool_ready) {
		blake2s_final(&pool, pool_key);
		pool_ready = 1;
	}
	cyg_scheduler_unlock();
}

/* One round, about 0.65 s of boot time. */
void crypto_entropy_boot(void)
{
	if (pool_ready) return;
	pool_sample(1);
	pool_key_init();
}

/* Blocks for about 5 s: call from a worker thread, never from httpd. */
void crypto_entropy_collect(void)
{
	if (pool_full) return;
	pool_sample(ENTROPY_ROUNDS);
	pool_key_init();
	pool_full = 1;
}

/* the full collection is done */
int crypto_entropy_ready(void)
{
	return pool_full;
}

long x_getrandom(void *b, size_t n)
{
	uint8_t *o = b, blk[32];
	size_t done = 0, k;
	blake2s_ctx x;
	uint32_t c;

	if (!pool_ready) return -EAGAIN;
	/* the group and WireGuard threads call this: the key, the counter and the ratchet
	 * are one step for each caller (a few BLAKE2s blocks, microseconds) */
	cyg_scheduler_lock();
	while (done < n) {
		c = cp0_count();
		blake2s_init(&x);
		blake2s_update(&x, pool_key, 32);
		blake2s_update(&x, (const uint8_t *)&pool_ctr, sizeof pool_ctr);
		blake2s_update(&x, (const uint8_t *)&c, sizeof c);
		blake2s_final(&x, blk);
		pool_ctr++;
		k = n - done < 32 ? n - done : 32;
		memcpy(o + done, blk, k);
		done += k;
	}
	/* ratchet */
	blake2s_init(&x);
	blake2s_update(&x, pool_key, 32);
	blake2s_update(&x, (const uint8_t *)"ratchet", 7);
	blake2s_final(&x, pool_key);
	cyg_scheduler_unlock();
	memset(blk, 0, sizeof blk);
	return (long)n;
}
