/* Host test for auth_host_is_local (websrc/auth/auth_v2/auth_check.c), the Host check
 * that keeps a rebound site (DNS rebinding) away from a device without an admin password.
 * The function is cut from the source by tools/test_wifi_ui.py and pasted at IMPLEMENTATION. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

/* IMPLEMENTATION */

int main(void)
{
	/* the device by address or by its own names */
	assert(auth_host_is_local(NULL));
	assert(auth_host_is_local(""));
	assert(auth_host_is_local("192.168.1.250"));
	assert(auth_host_is_local("192.168.1.250:80"));
	assert(auth_host_is_local("10.0.0.1:8080"));
	assert(auth_host_is_local("localhost"));
	assert(auth_host_is_local("LocalHost:80"));
	assert(auth_host_is_local("repeater.local"));
	assert(auth_host_is_local("Repeater.LOCAL:80"));
	assert(auth_host_is_local("repeater.local."));
	/* any other name may be a site re-resolved to this address */
	assert(!auth_host_is_local("evil.example"));
	assert(!auth_host_is_local("evil.example:80"));
	assert(!auth_host_is_local("192.168.1.250.evil.example"));
	assert(!auth_host_is_local("local"));
	assert(!auth_host_is_local(".local"));
	assert(!auth_host_is_local("x.local.evil.example"));
	assert(!auth_host_is_local("evil.localhost.example"));
	assert(!auth_host_is_local("1x.0.0.1"));
	assert(!auth_host_is_local("192.168.1.250:80x"));
	assert(!auth_host_is_local(":80"));
	puts("auth_host_is_local: ok");
	return 0;
}
