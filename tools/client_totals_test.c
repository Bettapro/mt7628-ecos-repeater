/* Host test of the traffic totals past 4 GB: the per-client wrap helpers (include/wifi_clients.h),
 * the JSON of a client (cgi_api.c) and the interface totals, wg0 included (lib/net_stat.c).
 * test_wifi_ui.py puts the two source extracts in place of IMPLEMENTATION. */
#include <assert.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <wifi_clients.h>

typedef struct { int unused; } http_req;
static char output[256];
static void WEB_printf(http_req *req, const char *fmt, ...)
{
    va_list ap;
    size_t n = strlen(output);

    (void)req;
    va_start(ap, fmt);
    vsnprintf(output + n, sizeof(output) - n, fmt, ap);
    va_end(ap);
}

/* the stack's counters are 32 bit on the device */
struct ifnet { const char *name; unsigned int if_ibytes, if_obytes; };
static struct ifnet ifs[] = { { "wg0", 0, 0 }, { "ra0", 0, 0 } };
static struct ifnet *ifunit(const char *name)
{
    int i;
    for (i = 0; i < 2; i++)
        if (!strcmp(ifs[i].name, name)) return &ifs[i];
    return NULL;
}
static void cyg_scheduler_lock(void) {}
static void cyg_scheduler_unlock(void) {}

/* IMPLEMENTATION */

int main(void)
{
    /* a station entry: counter, and the two fields cleared with it */
    unsigned int bytes = 0, hi = 0, seen = 0;
    struct wifi_ui_client c;
    uint32_t rh, rl, th, tl;
    int i;

    /* sampled once a second: each step is below half the range */
    for (i = 0; i < 10; i++) {
        bytes += 1500000000U;
        /* read before the fold: the wrap is counted all the same */
        assert((((unsigned long long)wifi_ui_bytes_hi(bytes, hi, seen) << 32) | bytes)
            == (unsigned long long)(i + 1) * 1500000000ULL);
        wifi_ui_bytes_fold(bytes, &hi, &seen);
        assert((((unsigned long long)wifi_ui_bytes_hi(bytes, hi, seen) << 32) | bytes)
            == (unsigned long long)(i + 1) * 1500000000ULL);
    }
    assert(hi == 3);
    /* the counter steps back a little: no wrap, before and after the fold */
    hi = 0;
    seen = 1000000U;
    assert(wifi_ui_bytes_hi(999000U, hi, seen) == 0);
    wifi_ui_bytes_fold(999000U, &hi, &seen);
    assert(hi == 0 && seen == 999000U);
    wifi_ui_bytes_fold(1001000U, &hi, &seen);
    assert(hi == 0);
    /* a real wrap, with what one second can carry */
    seen = 4294000000U;
    assert(wifi_ui_bytes_hi(20000000U, hi, seen) == 1);
    wifi_ui_bytes_fold(20000000U, &hi, &seen);
    assert(hi == 1 && seen == 20000000U);
    /* new association: the driver clears the whole entry, nothing is inherited */
    bytes = hi = seen = 0;
    bytes = 100;
    assert(wifi_ui_bytes_hi(bytes, hi, seen) == 0);
    wifi_ui_bytes_fold(bytes, &hi, &seen);
    assert(hi == 0 && seen == 100);

    memset(&c, 0, sizeof(c));
    c.tx_bytes = 705032704U; c.tx_bytes_hi = 1;
    c.rx_bytes = 4294967295U; c.rx_bytes_hi = 2;
    wifi_ui_client_totals(NULL, &c);
    assert(!strcmp(output, ",\"tx_total\":[1,705032704],\"rx_total\":[2,4294967295]"));

    /* wg0 is among the interfaces folded every 30 s: two wraps between page requests */
    for (i = 0; i < 4; i++) {
        ifs[0].if_ibytes += 3000000000U;
        ifs[0].if_obytes += 2000000000U;
        netif_totals_update();
    }
    assert(netif_totals("wg0", &rh, &rl, &th, &tl) == 0);
    assert((((unsigned long long)rh << 32) | rl) == 12000000000ULL);
    assert((((unsigned long long)th << 32) | tl) == 8000000000ULL);
    puts("PASS: traffic totals past 4 GB (client wrap, new association, client JSON, WireGuard)");
    return 0;
}
