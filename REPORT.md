# Report: what was tested and what was not

State of 1 January 2027. Everything ran in QEMU 8.2.2 (`-M sabrelite`, 4 cores, 1 GiB) on an x86 cloud machine. **No part of this has run on real hardware.**

## Results

| Check | Result |
|---|---|
| System tests, `tests/` | 31 of 31 passed, [log](docs/test-results.txt) |
| of these: sensor missing, wire breaks, wire repaired, short disturbance | 5 of 5 passed |
| KUnit tests in the running kernel | 5 of 5 passed |
| Daemon unit tests with address and undefined behaviour sanitizers | passed |
| `checkpatch.pl --strict` on the driver | no findings |
| `sparse` and `W=1` on the driver | no findings |
| `dt_binding_check` and `dt-validate` of the board file | no findings for the thermal guard |
| Kernel log after the driver tests, with lock, sleep and object debugging on | no warnings |
| Build from an empty output folder, 4 cores | 20 minutes, no errors |

## What the system tests cover

- Boot from the SD card image through U-Boot and `extlinux.conf` to the login prompt, read-only root
- The driver loads by itself from the device tree and takes its limits from there
- Readings from -10 to 90 °C follow the emulated sensor, rounding included
- Trip at 80 °C, release at 75 °C, nothing in between. The pin level is read in the GPIO register from outside the guest
- New limits reach the chip's own registers, wrong ones are refused
- MQTT message on a trip, and again after the broker was restarted
- The cut-out works with the daemon stopped
- Load off during system sleep (driver callbacks through `pm_test`), after unbinding and after unloading
- 20 unbind and bind cycles while another process keeps writing to the driver's files
- Reboot while hot: the load stays off all the way

## Changes that only the emulator needs

QEMU's SD controller differs from the real uSDHC in three ways that stop U-Boot 2025.10 from reading the card. Found by tracing register accesses:

1. A controller reset clears the three lowest bits of `SYSCTL` and no command goes out. [Patch 1](br-external/board/sabrelite/qemu-patches/uboot) sets them again, as the Linux driver does.
2. The DMA interrupt does not come at the end of a transfer, so U-Boot waits for ever. Patch 2 waits for the transfer interrupt only.
3. A DMA stops at a 512 KiB boundary and cannot go on. A [config fragment](br-external/board/sabrelite/uboot-qemu.fragment) limits transfers to that size.

For a real board, remove `BR2_GLOBAL_PATCH_DIR` and `BR2_TARGET_UBOOT_CONFIG_FRAGMENT_FILES` from the defconfig. That build has not been tried.

QEMU also has no boot ROM for this chip. The tests place U-Boot in RAM, so the first step on a real board, ROM to `u-boot-dtb.imx`, is not covered.

## Not tested, not included

- Real hardware: electrical behaviour, the choice of the GPIO pad against the board's schematic, I2C signal quality, timing
- Boot time and power consumption. Numbers from an emulator would say nothing
- Real suspend to RAM. Only the driver's suspend and resume steps ran
- Secure Boot, updates in the field, encrypted storage
- MQTT over a network. The broker listens on the board itself, without TLS or passwords
- The CI job that builds and tests the image has to be started by hand and has not run yet. Its steps were run by hand, apart from the downloads
- The image has no root password and debug options on. It is for tests only

## How this build differs from `make image`

The build machine could not reach gnu.org, kernel.org and buildroot.org. Versions are the ones Buildroot 2025.02.21 asks for, with these differences:

- Kernel, GCC, musl, mosquitto and a few host tools came from the release tags on GitHub and not from the release archives. Their checksums therefore differ from Buildroot's, and the local checksum files were adapted
- GMP came from Ubuntu's source archive, which leaves out the manual
- MPFR 4.2.1 and fakeroot 1.37.1.2 replaced 4.1.1 and 1.36
- bison 3.8.2 (the same version) and gettext came from the build machine

`make image` with the original archives has not been run.
