/* Host test of the WebSocket frames read from the server (crypto/ws.c): a control frame that
 * is fragmented or longer than 125 bytes is invalid, so its reply always fits the small
 * buffer of wg/wg_ecos.c. */
#include <assert.h>
#include <stdio.h>
#include "ws.h"
#include "util.h"

/* used only by ws_request, not tested here */
int random_bytes(uint8_t *p, size_t n) { (void)p; (void)n; return -1; }
size_t b64(char *out, const uint8_t *in, size_t n, int url) { (void)out; (void)in; (void)n; (void)url; return 0; }

static uint8_t b[4096];
static int op;
static size_t off, pl;

/* a frame header with a payload of n bytes, and the parser's answer */
static long frame(int first, size_t n, size_t len)
{
	b[0] = first;
	if (n < 126) b[1] = n;
	else { b[1] = 126; b[2] = n >> 8; b[3] = n; }
	return ws_parse(b, len, sizeof b, &op, &off, &pl);
}

int main(void)
{
	int c;
	/* data: as before */
	assert(frame(0x82, 1500, 1504) == 1504 && op == 2 && off == 4 && pl == 1500);
	assert(frame(0x82, 1500, 1000) == 0 && frame(0x82, 5000, 4096) == -1);
	assert(frame(0x02, 10, 12) == 12);	/* a fragment of data */
	/* close, ping, pong */
	for (c = 8; c <= 10; c++) {
		assert(frame(0x80 | c, 0, 2) == 2 && op == c && pl == 0);
		assert(frame(0x80 | c, 125, 127) == 127 && op == c && off == 2 && pl == 125);
		assert(frame(0x80 | c, 125, 100) == 0);
		assert(frame(0x80 | c, 126, 130) == -1 && frame(0x80 | c, 4000, 4004) == -1);
		assert(frame(0x80 | c, 4000, 2) == -1);	/* known from the first two bytes */
		assert(frame(c, 5, 7) == -1);	/* fragmented */
	}
	puts("PASS: WebSocket control frames over 125 bytes or fragmented are refused");
	return 0;
}
