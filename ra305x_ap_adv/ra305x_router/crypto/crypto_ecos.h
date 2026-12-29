/* Shared crypto and system layer for the firmware's network clients
 * (WireGuard, wstunnel transport). Sources from github.com/eloirotava/ntun. */
#ifndef CRYPTO_ECOS_H
#define CRYPTO_ECOS_H

#include <stddef.h>


/* Entropy pool (sys_ecos.c). boot() blocks ~0.65 s: call before the Wi-Fi
 * starts; x_getrandom() returns -EAGAIN until it has run. collect() blocks
 * ~5 s: call from a worker thread; ready() is true after it. */
void crypto_entropy_add(const void *d, size_t n);
void crypto_entropy_boot(void);
void crypto_entropy_collect(void);
int crypto_entropy_ready(void);

#endif
