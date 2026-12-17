# Makefile

include $(TOPDIR)/.config
# serial_communication.o left out: vendor AT-command thread on UART1 that
# started/stopped Wi-Fi and printed the uplink password without authentication
ALL_OBJS = lan_start.o wan_start.o main.o mon_task.o start.o mod_init.o version.o config_options.o dns_config.o httpd_config.o cpuid.o net_extra.o mdns.o logbuf.o sched.o health.o fw_rules.o port_fwd.o static_rt.o led_func.o btn_func.o wifi_acl.o group.o restart_reason.o wpa_fail.o client_watch.o

#ifdef	CONFIG_BRIDGE
#ALL_OBJS += br_start.o 
#endif

MODULE = $(shell pwd | sed "s/.*\///" ).o

all: $(MODULE)

EXTRA_CFLAGS = -I../dhcpc/include -I../httpd/include
# group.c uses the crypto module (ChaCha20-Poly1305, BLAKE2s, entropy pool) like wg/
CFLAGS_group.o = -std=gnu99 -fgnu89-inline -DNTUN_ECOS -I$(TOPDIR)/crypto -I$(TOPDIR)/crypto/compat

include $(TOPDIR)/rules.mak

$(MODULE): $(ALL_OBJS:.o=.d)
	$(XLD) -r $(ENDIAN) -o $(MODULE) $(ALL_OBJS)

clean:
	rm $(MODULE) $(ALL_OBJS)
	
