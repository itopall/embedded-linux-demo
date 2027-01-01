# SPDX-License-Identifier: MIT
BUILDROOT_TAG := 2025.02.21
BUILDROOT ?= $(CURDIR)/buildroot
OUTPUT ?= $(CURDIR)/output

image: $(OUTPUT)/.config
	$(MAKE) -C $(OUTPUT)

$(OUTPUT)/.config: $(BUILDROOT)/Makefile br-external/configs/sabrelite_thermguard_defconfig
	$(MAKE) -C $(BUILDROOT) O=$(OUTPUT) BR2_EXTERNAL=$(CURDIR)/br-external \
		sabrelite_thermguard_defconfig

source: $(BUILDROOT)/Makefile

$(BUILDROOT)/Makefile:
	git clone --depth 1 --branch $(BUILDROOT_TAG) \
		https://gitlab.com/buildroot.org/buildroot.git $(BUILDROOT)

# Tests of the finished image on an emulated board
test:
	IMAGES=$(OUTPUT)/images python3 -m pytest -v tests

# Tests of the daemon on the build machine
unit:
	cmake -S daemon -B build-host -DTHERMGUARDD_DAEMON=OFF -DTHERMGUARDD_TESTS=ON \
		-DCMAKE_CXX_FLAGS="-fsanitize=address,undefined"
	cmake --build build-host
	ctest --test-dir build-host --output-on-failure

.PHONY: image source test unit
