#
# Makefile
#

#.EXPORT_ALL_VARIABLES:

CURR_DIR=$(shell pwd)
ALL_OBJS =  $(CURR_DIR)/src/eventlog.o

MODULE = $(shell pwd | sed "s/.*\///" ).o

all: $(MODULE)

include $(TOPDIR)/rules.mak

$(MODULE): $(ALL_OBJS:.o=.d)
	$(XLD) -r $(ENDIAN) -o $(MODULE) $(ALL_OBJS) 

clean:
	rm $(MODULE) $(ALL_OBJS)
