# Thermal guard: a small embedded Linux system for the i.MX6

A board that switches a heater or a power stage off when it gets too hot, and keeps it off when it cannot tell. One I2C temperature sensor, one GPIO that drives the cut-out relay, and the whole software stack around them: boot loader, kernel, driver, service, tests.

**This is a demo project.** It runs on QEMU's emulated SABRE Lite board (i.MX6 Quad). Nothing here has run on real hardware. Built with an AI coding agent. [REPORT.md](REPORT.md) lists what was tested, with numbers, and what was not.

```
 U-Boot 2025.10 ──► Linux 6.12 ──► thermguard.ko ──► hwmon files ──► thermguardd ──► MQTT
 extlinux.conf      device tree     │        ▲         + events        C++17
                                    ▼        │
                              cut-out GPIO  TMP105 on I2C3
```

| Folder | Content |
|---|---|
| [br-external](br-external) | Buildroot external tree: board files, defconfig, two packages |
| [driver](driver) | Kernel driver, KUnit tests, [device tree binding](driver/bindings/itopall,thermguard.yaml) |
| [daemon](daemon) | C++17 service that reports over MQTT, with unit tests |
| [tests](tests) | System tests: boot the image, heat the sensor, watch the pin |
| [.github/workflows](.github/workflows/ci.yml) | Checks, image build and system tests |

## Build and test

Needs Buildroot's [usual host packages](https://buildroot.org/downloads/manual/manual.html#requirement), `qemu-system-arm`, `qemu-utils` and `pytest`.

```sh
make image   # fetches Buildroot 2025.02.21, builds toolchain and SD card image
make test    # boots the image in QEMU and runs the system tests
make unit    # daemon unit tests on the build machine
```

## Decisions

**The protection is in the kernel.** Trip and release work without user space. The daemon only reports, and a test stops it to prove that.

**When in doubt, off.** The output is asserted from the moment the driver claims the pin and is released only by a good reading. Three failed readings in a row, system sleep and unloading the driver all switch the load off.

**hwmon and no interface of its own.** Limits, alarm and fault are the standard `temp1_*` files, so `sensors` and existing tools work. State changes arrive through `poll()`, so the daemon reacts at once without reading in a loop.

**Why not `lm75`?** Mainline supports the TMP105 there, and for a plain sensor that is the right driver. This one exists because sensor and cut-out have to work as one unit. Another way would be `lm75` with a thermal zone and a GPIO cooling device. That needs less code, but a lost sensor would not switch the load off by itself.

**Polling and no interrupt.** The TMP105 has an alert pin, but QEMU cannot connect it to the i.MX6. The driver therefore polls, and writes the same limits into the chip so that a board can use the pin as a second, independent path.

**The tests do not trust the software under test.** They set the temperature in the emulated sensor and read the GPIO register from outside, through QEMU. A driver that only claims to have switched off would fail.

**Read-only root.** A power cut cannot damage the file system.

## Licences

Driver and device tree GPL-2.0, binding GPL-2.0 or BSD-2-Clause, daemon and tests MIT.
