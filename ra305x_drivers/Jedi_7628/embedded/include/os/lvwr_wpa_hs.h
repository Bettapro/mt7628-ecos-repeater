/* LV-WR01M: replay counters of a 4-way handshake that the answers of a client may carry. Every
 * repetition of message 1 or 3 has the next counter, so the accepted ones are the last "sent" values
 * ending at the current one. A repeated message 1 keeps the ANonce, so that the answer to an earlier
 * one, late, still gives the right keys. The first good answer ends the counters of its message;
 * while message 3 is unanswered, the answers to newer messages 1 stay acceptable (the client may
 * have a new SNonce, so only the keys of its last answer match).
 * No driver types: tools/wpa_hs_test.c builds this. */
#ifndef LVWR_WPA_HS_H
#define LVWR_WPA_HS_H

#define LVWR_WPA_HS_COUNTER_LEN	8	/* replay counter, network byte order */

struct lvwr_wpa_hs {
	unsigned char msg;		/* message of the handshake being sent, 1 or 3; 0: none */
	unsigned char sent;		/* counters used for it, the last one is the current one */
	unsigned char late;		/* messages 1 newer than the answered one */
};

/* no answer is expected any more */
static inline void lvwr_wpa_hs_close(struct lvwr_wpa_hs *h)
{
	h->msg = 0;
	h->sent = 0;
	h->late = 0;
}

/* message "msg" goes out with the current counter */
static inline void lvwr_wpa_hs_sent(struct lvwr_wpa_hs *h, int msg)
{
	if (h->msg != msg) {
		h->msg = msg;
		h->sent = 0;
	}

	if (h->sent < 255)
		h->sent++;
}

/* message 1 goes out with the current counter. retry: it comes from the retry timer of a handshake
 * that waits for message 2. Returns 1 if it repeats that handshake (same ANonce), 0 if it starts one. */
static inline int lvwr_wpa_hs_msg1(struct lvwr_wpa_hs *h, int retry)
{
	int repeat = retry && (h->msg == 1);

	if (!repeat)
		lvwr_wpa_hs_close(h);

	lvwr_wpa_hs_sent(h, 1);

	return repeat;
}

/* cur - rx, -1 if rx is newer than cur or 256 or more behind it. Byte by byte: no alignment */
static inline int lvwr_wpa_hs_age(const unsigned char *rx, const unsigned char *cur)
{
	unsigned int diff, borrow = 0, low = 0, high = 0;
	int i;

	for (i = LVWR_WPA_HS_COUNTER_LEN - 1; i >= 0; i--) {
		diff = (unsigned int)cur[i] - rx[i] - borrow;
		borrow = (diff >> 8) & 1;

		if (i == LVWR_WPA_HS_COUNTER_LEN - 1)
			low = diff & 0xff;
		else
			high |= diff & 0xff;
	}

	return (high || borrow) ? -1 : (int)low;
}

/* rx: counter of the answer to message "msg"; cur: the current counter */
static inline int lvwr_wpa_hs_accepts(const struct lvwr_wpa_hs *h, int msg, const unsigned char *rx,
	const unsigned char *cur)
{
	int age = lvwr_wpa_hs_age(rx, cur);

	return (h->msg == msg) && (age >= 0) && (age < h->sent);
}

/* rx answers a message 1 newer than the answered one, and message 3 is unanswered. The caller
 * checks that the handshake is still open, the SNonce is a new one and the MIC is good */
static inline int lvwr_wpa_hs_late(const struct lvwr_wpa_hs *h, const unsigned char *rx,
	const unsigned char *cur)
{
	int age = lvwr_wpa_hs_age(rx, cur);

	return (h->msg == 3) && (age >= h->sent) && (age - h->sent < h->late);
}

/* the answer with counter rx to message 1 is taken: call it before the counter of message 3 */
static inline void lvwr_wpa_hs_answered(struct lvwr_wpa_hs *h, const unsigned char *rx,
	const unsigned char *cur)
{
	int age = lvwr_wpa_hs_age(rx, cur);

	h->late = (h->msg == 1) ? age : age - h->sent;
}

#endif
