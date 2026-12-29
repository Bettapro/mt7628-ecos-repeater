/* Host test of the 802.1X daemon (ra305x_drivers/wireless_rtdot1x), built also when the
 * firmware leaves 802.1X out: admission of frames, RADIUS replies, pending requests and
 * client table. */
#define LINUX
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
typedef int cyg_spinlock_t;
static void cyg_thread_delay(int ticks) { (void)ticks; }

#include "lvwr_dot1x.h"
#include "md5.c"
#include "radius.c"
#include "radius_client.c"
#include "sta_info.c"

u32 RTDebugLevel = 0;

/* ---- what the included sources take from the rest of the daemon ---- */
static int cancelled_session_timers;
int eloop_register_timeout(unsigned int s, unsigned int us, void (*h)(void *, void *), void *e, void *u)
{ return 0; }
int eloop_cancel_timeout(void (*h)(void *, void *), void *e, void *u)
{ if (h == Ap_handle_session_timer) cancelled_session_timers++; return 0; }
int eloop_register_read_sock(int s, void (*h)(int, void *, void *), void *e, void *u) { return 0; }
int eloop_terminated(void) { return 0; }
int RT_ioctl(int sid, int param, char *data, int len, char *prefix, unsigned char apidx, int flags) { return 0; }
void ieee802_1x_new_station(rtapd *apd, struct sta_info *sta) { sta->eapol_sm = calloc(1, sizeof(*sta->eapol_sm)); }
void ieee802_1x_free_station(struct sta_info *sta) { free(sta->eapol_sm); }

static u8 secret[] = "host-test-secret";
#define SECRET_LEN (sizeof(secret) - 1)

static void test_frames(void)
{
	unsigned char f[64] = {1, 1, 0, 0};
	unsigned char cmd[9] = {221, 7, 0x00, 0x0c, 0x43, 0, 0, 0, 0};
	unsigned int n;

	for (n = 0; n < 4; n++)
		assert(lvwr_1x_eapol_offset(f, n) == -1);
	assert(lvwr_1x_eapol_offset(f, 4) == 0);
	f[3] = 1;		/* one byte of body declared, none received */
	assert(lvwr_1x_eapol_offset(f, 4) == -1);
	assert(lvwr_1x_eapol_offset(f, 5) == 0);
	f[2] = 0xff; f[3] = 0xff;
	assert(lvwr_1x_eapol_offset(f, sizeof(f)) == -1);
	f[2] = f[3] = 0;
	f[0] = 3;
	assert(lvwr_1x_eapol_offset(f, 4) == -1);
	f[0] = 1; f[1] = 3;	/* EAPOL-Key belongs to the driver */
	assert(lvwr_1x_eapol_offset(f, 4) == -1);

	memcpy(f, "\xaa\xaa\x03\x00\x00\x00\x88\x8e\x01\x01\x00\x00", 12);
	assert(lvwr_1x_eapol_offset(f, 12) == 8);
	for (n = 8; n < 12; n++)
		assert(lvwr_1x_eapol_offset(f, n) == -1);

	assert(lvwr_1x_frame_wanted(1 << 2, "ra", 2));
	assert(!lvwr_1x_frame_wanted(1 << 2, "ra", 0));	/* network without server */
	assert(!lvwr_1x_frame_wanted(0, "ra", 2));	/* daemon not serving */
	assert(!lvwr_1x_frame_wanted(0xff, "eth", 0));	/* sent by a LAN host */
	assert(!lvwr_1x_frame_wanted(0xff, "apcli", 0));
	assert(!lvwr_1x_frame_wanted(0xff, "ra", 8));
	assert(!lvwr_1x_frame_wanted(0xff, "ra", -1));

	assert(lvwr_1x_is_command(cmd, 9));
	assert(!lvwr_1x_is_command(cmd, 8));
	assert(!lvwr_1x_queue_over(LVWR_1X_QUEUE_MAX));
	assert(lvwr_1x_queue_over(LVWR_1X_QUEUE_MAX + 1));
}

static void test_parse(void)
{
	unsigned char m[64];

	memset(m, 0, sizeof(m));
	m[0] = RADIUS_CODE_ACCESS_ACCEPT;
	assert(Radius_msg_parse(m, 19) == NULL);
	m[3] = 19;		/* shorter than the header */
	assert(Radius_msg_parse(m, sizeof(m)) == NULL);
	m[3] = 40;		/* longer than what was received */
	assert(Radius_msg_parse(m, 30) == NULL);
	m[3] = 21;		/* one byte of attribute */
	assert(Radius_msg_parse(m, 21) == NULL);
	m[3] = 24; m[20] = 1;
	m[21] = 0;
	assert(Radius_msg_parse(m, 24) == NULL);
	m[21] = 1;
	assert(Radius_msg_parse(m, 24) == NULL);
	m[21] = 5;		/* past the end */
	assert(Radius_msg_parse(m, 24) == NULL);
}

/* a reply to req, signed with the right secret; ma_len: 0 none, 16 valid */
static struct radius_msg *reply(struct radius_msg *req, u8 code, int eap, int ma_len,
				u8 *vendor, int vendor_len)
{
	struct radius_msg *r = Radius_msg_new(code, req->hdr->identifier), *parsed;
	struct radius_attr_hdr *ma = NULL;
	u8 zero[16] = {0}, pkt[4] = {3, 1, 0, 4};
	MD5_CTX c;

	if (eap)
		assert(Radius_msg_add_eap(r, pkt, sizeof(pkt)));
	if (vendor)
		assert(Radius_msg_add_attr(r, RADIUS_ATTR_VENDOR_SPECIFIC, vendor, vendor_len));
	if (ma_len)
		assert((ma = Radius_msg_add_attr(r, RADIUS_ATTR_MESSAGE_AUTHENTICATOR, zero, ma_len)));
	r->hdr->length = htons(r->buf_used);
	memcpy(r->hdr->authenticator, req->hdr->authenticator, 16);
	if (ma_len == 16)
		Dot1xhmac_md5(secret, SECRET_LEN, r->buf, r->buf_used, (u8 *) (ma + 1));
	Dot1xMD5Init(&c);
	Dot1xMD5Update(&c, r->buf, r->buf_used);
	Dot1xMD5Update(&c, secret, SECRET_LEN);
	Dot1xMD5Final(r->hdr->authenticator, &c);
	parsed = Radius_msg_parse(r->buf, r->buf_used);
	Radius_msg_free(r);
	free(r);
	assert(parsed);
	return parsed;
}

static void drop(struct radius_msg *m)
{
	Radius_msg_free(m);
	free(m);
}

static int verify(struct radius_msg *r, struct radius_msg *req)
{
	int res = Radius_msg_verify(r, secret, SECRET_LEN, req);

	drop(r);
	return res;
}

static void test_verify(void)
{
	struct radius_msg *req = Radius_msg_new(RADIUS_CODE_ACCESS_REQUEST, 7), *r;
	u8 zero_len[] = {0, 0, 1, 0x37, 17, 0, 0, 0};	/* Microsoft, vendor length 0 */
	u8 one_len[] = {0, 0, 1, 0x37, 9, 1, 0, 0};
	struct radius_ms_mppe_keys *keys;
	int i;

	Radius_msg_make_authenticator(req, (u8 *) "x", 1);
	assert(verify(reply(req, RADIUS_CODE_ACCESS_CHALLENGE, 1, 16, NULL, 0), req) == 0);
	assert(verify(reply(req, RADIUS_CODE_ACCESS_REJECT, 0, 0, NULL, 0), req) == 0);
	assert(verify(reply(req, RADIUS_CODE_ACCESS_ACCEPT, 1, 0, NULL, 0), req) == 1);
	assert(verify(reply(req, RADIUS_CODE_ACCESS_ACCEPT, 1, 4, NULL, 0), req) == 1);
	assert(verify(reply(req, RADIUS_CODE_ACCESS_ACCEPT, 0, 4, NULL, 0), req) == 1);
	assert(verify(reply(req, RADIUS_CODE_ACCESS_REQUEST, 0, 16, NULL, 0), req) == 1);

	/* wrong Response Authenticator, with and without Message-Authenticator */
	for (i = 0; i < 2; i++) {
		r = reply(req, RADIUS_CODE_ACCESS_REJECT, 0, i ? 16 : 0, NULL, 0);
		r->hdr->authenticator[0] ^= 1;
		assert(verify(r, req) == 1);
	}
	/* wrong Message-Authenticator under a right Response Authenticator */
	r = reply(req, RADIUS_CODE_ACCESS_ACCEPT, 1, 16, NULL, 0);
	{
		MD5_CTX c;
		((u8 *) (r->attrs[r->attr_used - 1] + 1))[0] ^= 1;
		memcpy(r->hdr->authenticator, req->hdr->authenticator, 16);
		Dot1xMD5Init(&c);
		Dot1xMD5Update(&c, r->buf, r->buf_used);
		Dot1xMD5Update(&c, secret, SECRET_LEN);
		Dot1xMD5Final(r->hdr->authenticator, &c);
	}
	assert(verify(r, req) == 1);

	for (i = 0; i < 2; i++) {
		r = reply(req, RADIUS_CODE_ACCESS_ACCEPT, 0, 16, i ? one_len : zero_len, sizeof(one_len));
		alarm(5);	/* must return */
		keys = Radius_msg_get_ms_keys(r, req, secret, SECRET_LEN);
		alarm(0);
		assert(keys && !keys->send && !keys->recv);
		free(keys);
		drop(r);
	}
	drop(req);
}

static int handled;
static RadiusRxResult handler(rtapd *apd, struct radius_msg *msg, struct radius_msg *req,
			      u8 *s, size_t len, void *data)
{
	handled++;
	return RADIUS_RX_PROCESSED;
}

static void test_client(void)
{
	static rtapd apd;
	static struct rtapd_config conf;
	static struct hostapd_radius_server serv;
	struct radius_msg *m, *r;
	int fd[2], i;

	serv.shared_secret = secret;
	serv.shared_secret_len = SECRET_LEN;
	conf.SsidNum = 2;
	conf.mbss_auth_server[1] = &serv;
	apd.conf = &conf;
	apd.radius = calloc(1, sizeof(*apd.radius));
	assert(socketpair(AF_UNIX, SOCK_DGRAM, 0, fd) == 0);
	for (i = 0; i < MAX_MBSSID_NUM; i++)
		apd.radius->mbss_auth_serv_sock[i] = -1;
	apd.radius->mbss_auth_serv_sock[1] = fd[0];
	assert(Radius_client_register(&apd, RADIUS_AUTH, handler, NULL) == 0);

	/* a network without server, and an index out of range */
	assert(Radius_client_send(&apd, Radius_msg_new(1, 1), RADIUS_AUTH, 0) < 0);
	assert(Radius_client_send(&apd, Radius_msg_new(1, 1), RADIUS_AUTH, 200) < 0);
	assert(apd.radius->num_msgs == 0 && apd.radius->msgs == NULL);

	/* full list of pending requests: the oldest go */
	for (i = 0; i < RADIUS_CLIENT_MAX_ENTRIES + 10; i++) {
		unsigned char sink[1500];
		assert(Radius_client_send(&apd, Radius_msg_new(1, i), RADIUS_AUTH, 1) > 0);
		assert(recv(fd[1], sink, sizeof(sink), 0) > 0);
	}
	assert(apd.radius->num_msgs == RADIUS_CLIENT_MAX_ENTRIES);

	m = apd.radius->msgs->msg;	/* the newest, identifier 39 */
	r = reply(m, RADIUS_CODE_ACCESS_REJECT, 0, 0, NULL, 0);
	r->hdr->authenticator[3] ^= 1;
	assert(send(fd[1], r->buf, r->buf_used, 0) > 0);
	drop(r);
	Radius_client_receive(fd[0], &apd, (void *) RADIUS_AUTH);
	assert(handled == 0 && apd.radius->num_msgs == RADIUS_CLIENT_MAX_ENTRIES);

	r = reply(m, RADIUS_CODE_ACCESS_REJECT, 0, 0, NULL, 0);
	assert(send(fd[1], r->buf, r->buf_used, 0) > 0);
	drop(r);
	Radius_client_receive(fd[0], &apd, (void *) RADIUS_AUTH);
	assert(handled == 1 && apd.radius->num_msgs == RADIUS_CLIENT_MAX_ENTRIES - 1);

	/* an identifier taken again leaves the list consistent */
	apd.radius->next_radius_identifier = 20;
	Radius_client_get_id(&apd);
	apd.radius->next_radius_identifier = 19;
	Radius_client_get_id(&apd);
	assert(apd.radius->num_msgs == RADIUS_CLIENT_MAX_ENTRIES - 3);
	Radius_client_deinit(&apd);
	close(fd[0]);
	close(fd[1]);
}

static void test_clients_table(void)
{
	static rtapd apd;
	static struct rtapd_config conf;
	struct sta_info *first, *s;
	u8 mac[6] = {2, 0, 0, 0, 0, 0}, apidx = 0;
	int i, n;

	conf.SsidNum = 1;
	apd.conf = &conf;
	first = Ap_get_sta(&apd, mac, &apidx, ETH_P_PAE, -1);
	first->eapol_sm->portStatus = Authorized;
	for (i = 1; i < 100; i++) {
		mac[5] = i;
		assert(Ap_get_sta(&apd, mac, &apidx, ETH_P_PAE, -1));
	}
	assert(apd.num_sta == MAX_STA_COUNT && MAX_STA_COUNT == 32);
	for (n = 0, s = apd.sta_list; s; s = s->next)
		n++;
	assert(n == 32);
	mac[5] = 0;		/* the authorized one survived */
	assert(Ap_get_sta(&apd, mac, &apidx, ETH_P_PAE, -1) == first);
	assert(cancelled_session_timers == 100 - 32);
	Apd_free_stas(&apd);
	assert(apd.num_sta == 0 && cancelled_session_timers == 100);
}

int main(void)
{
	test_frames();
	test_parse();
	test_verify();
	test_client();
	test_clients_table();
	puts("PASS dot1x_test");
	return 0;
}
