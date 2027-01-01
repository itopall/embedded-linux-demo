# SPDX-License-Identifier: GPL-2.0-only
# Stand-alone build: make KDIR=/path/to/kernel ARCH=arm CROSS_COMPILE=...
KDIR ?= /lib/modules/$(shell uname -r)/build

modules modules_install clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) $@

.PHONY: modules modules_install clean
