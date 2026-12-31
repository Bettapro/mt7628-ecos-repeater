/* Host test of the board check on the uImage name (rb_name, through rb_header and rb_validate
 * of cli/ramboot.c). Built once for each board of include/board_profile.h. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <board_profile.h>

#define RB_MAX_PAYLOAD (1024U * 1024U)
#define RB_LOAD 0x80500000U
static const char * volatile rb_error = "none";

/* IMPLEMENTATION */

static unsigned char image[256];

static void be32(unsigned char *p, unsigned int v)
{
    p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v;
}

/* a valid image whose 32-byte name field holds len bytes of name, then zeros */
static void build(const char *name, size_t len)
{
    memset(image, 0, sizeof(image));
    be32(image, 0x27051956U);
    be32(image + 12, sizeof(image) - 64);
    be32(image + 16, RB_LOAD);
    be32(image + 20, RB_LOAD);
    image[29] = 5; image[30] = 1;
    memcpy(image + 32, name, len);
    image[73] = 4; image[75] = 0x80;
    be32(image + 24, rb_crc32(image + 64, sizeof(image) - 64));
    be32(image + 4, rb_crc32(image, 64));
}

/* NULL: accepted by both paths (TFTP header check and web validation) */
static void check(const char *name, size_t len, const char *error)
{
    unsigned int total = 0;
    build(name, len);
    rb_error = "none";
    assert(rb_header(image, &total) == (error ? -1 : 0));
    assert(error ? !strcmp(rb_error, error) : total == sizeof(image));
    rb_error = "none";
    assert(rb_validate(image, sizeof(image)) == (error ? -1 : 0));
    assert(!strcmp(rb_error, error ? error : "none"));
}

#define NAME(s) (s), strlen(s)

int main(void)
{
    static const char other_board[] = "image built for another board";
    static const char unknown[] = "unknown image name";
    char full[32];

    check(NAME("zxrouter"), NULL);
    check(NAME("zxrouter-" BOARD_NAME), NULL);
#if BOARD_LV_WR01M
    check(NAME("zxrouter-HX7628_L2"), other_board);
#else
    check(NAME("zxrouter-LV-WR01M"), other_board);
#endif
    check(NAME("zxrouter-" BOARD_NAME "x"), other_board);
    check(NAME("zxrouter-"), other_board);
    check(NAME(""), unknown);
    check(NAME("zxrouterx"), unknown);
    check(NAME("linux"), unknown);

    /* no terminator anywhere in the field */
    memset(full, 'A', sizeof(full));
    check(full, sizeof(full), unknown);
    memcpy(full, "zxrouter", 8);
    check(full, sizeof(full), unknown);
    memset(full, 'A', sizeof(full));
    memcpy(full, "zxrouter-" BOARD_NAME, strlen("zxrouter-" BOARD_NAME));
    check(full, sizeof(full), other_board);

    printf("PASS ramboot image name (%s)\n", BOARD_NAME);
    return 0;
}
