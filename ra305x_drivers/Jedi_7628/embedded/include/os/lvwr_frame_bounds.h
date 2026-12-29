/* LV-WR01M: lengths of received frames. Management frames are parsed before any key is proved, so a
 * length byte or a fixed field is read only after checking that the frame holds it. The receive
 * buffer keeps what earlier frames left past the end of the current one.
 * No driver types: tools/frame_bounds_test.c builds this. */
#ifndef LVWR_FRAME_BOUNDS_H
#define LVWR_FRAME_BOUNDS_H

/* RC4 seed of WEP: the 3 bytes of the IV followed by the key, at most 104 bits */
#define LVWR_WEP_SEED_IV	3
#define LVWR_WEP_SEED_LEN	16
#define LVWR_WEP_KEY_MAX	(LVWR_WEP_SEED_LEN - LVWR_WEP_SEED_IV)

/* key bytes that fit in the seed */
static inline unsigned int lvwr_wep_seed_key_len(unsigned int key_len)
{
	return (key_len < LVWR_WEP_KEY_MAX) ? key_len : LVWR_WEP_KEY_MAX;
}

/* a WEP body that can be decrypted: IV header (4), at least one byte, ICV (4). A longer key is not
 * a WEP key (the group key of WPA sits in the same table). */
static inline int lvwr_wep_rx_ok(unsigned int body_len, unsigned int key_len)
{
	return (key_len <= LVWR_WEP_KEY_MAX) && (body_len > 4 + 4);
}

/* the information element at ie (ID, length, content) lies wholly before end */
static inline int lvwr_ie_fits(const void *ie, const void *end)
{
	const unsigned char *p = (const unsigned char *)ie;
	long room = (long)((const unsigned char *)end - p);

	return (room >= 2) && (room >= 2 + (long)p[1]);
}

#endif /* LVWR_FRAME_BOUNDS_H */
