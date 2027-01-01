# SPDX-License-Identifier: MIT
"""System test of the image. The tests share one board and run in this order."""

import re
import time

import pytest

HWMON = "/sys/bus/i2c/devices/2-0048/hwmon/hwmon*"
DRIVER = "/sys/bus/i2c/drivers/thermguard"
TRIP, RELEASE = 80, 75


def attr(board, name):
    return int(board.run(f"cat {HWMON}/{name}"))


def set_attr(board, name, value, check=True):
    return board.run(f"echo {value} > $(echo {HWMON}/{name})", check=check)


def wait_for(read, wanted, timeout=20):
    end = time.monotonic() + timeout
    while (value := read()) != wanted:
        assert time.monotonic() < end, f"still {value!r}, wanted {wanted!r}"
        time.sleep(0.1)


@pytest.fixture
def cool(board):
    """Starts a test at 25 degrees with the load switched on."""
    board.set_temperature(25)
    board.wait_cutout(False)


def test_boots_through_uboot(board):
    board.expect(r"^U-Boot 2025\.10", 30)
    board.expect(r"extlinux/extlinux\.conf", 60)
    board.expect(r"^Starting kernel", 30)
    board.login()
    assert board.run("uname -r") == "6.12.119"


def test_root_is_read_only(board):
    options = board.run("awk '$2 == \"/\" {print $4}' /proc/mounts").split("\n")[-1]
    assert "ro" in options.split(",")


def test_driver_probes_from_device_tree(board):
    node = "/proc/device-tree/soc/bus@2100000/i2c@21a8000/temperature-sensor@48"
    assert board.run(f"tr -d '\\0' < {node}/compatible") == "itopall,thermguard"
    board.run(f"test -e {DRIVER}/2-0048")
    assert attr(board, "temp1_max") == TRIP * 1000
    assert attr(board, "temp1_max_hyst") == RELEASE * 1000
    assert attr(board, "update_interval") == 500


@pytest.mark.parametrize("celsius, reading", [
    (25, 25000), (0, 0), (-10, -10000), (-0.25, -250), (60.5, 60500), (60.03, 60000),
])
def test_reading_follows_sensor(board, cool, celsius, reading):
    board.set_temperature(celsius)
    wait_for(lambda: attr(board, "temp1_input"), reading)


def test_cutout_with_hysteresis(board, cool):
    board.set_temperature(TRIP - 0.5)
    wait_for(lambda: attr(board, "temp1_input"), 79500)
    assert not board.cutout()

    board.set_temperature(TRIP)
    board.wait_cutout(True)
    assert attr(board, "temp1_max_alarm") == 1

    board.set_temperature(RELEASE + 0.5)
    wait_for(lambda: attr(board, "temp1_input"), 75500)
    assert board.cutout()

    board.set_temperature(RELEASE)
    board.wait_cutout(False)
    assert attr(board, "temp1_max_alarm") == 0


def test_limits_reach_the_chip(board, cool):
    def chip(reg):
        # SMBus words are little endian, the sensor sends the high byte first.
        word = int(board.run(f"i2cget -f -y 2 0x48 {reg} w"), 16)
        return (word & 0xFF) << 8 | word >> 8

    assert chip(3) == TRIP << 8
    assert chip(2) == RELEASE << 8

    set_attr(board, "temp1_max_hyst", 30000)
    set_attr(board, "temp1_max", 40000)
    assert chip(3) == 40 << 8
    assert chip(2) == 30 << 8
    board.set_temperature(41)
    board.wait_cutout(True)

    set_attr(board, "temp1_max", TRIP * 1000)
    set_attr(board, "temp1_max_hyst", RELEASE * 1000)
    board.wait_cutout(False)


@pytest.mark.parametrize("name, value", [
    ("temp1_max", 75000), ("temp1_max", 125001), ("temp1_max_hyst", 80000),
    ("temp1_max_hyst", -55001), ("temp1_max", "hot"),
])
def test_bad_limits_are_refused(board, name, value):
    board.run(f"! echo {value} > $(echo {HWMON}/{name})")
    assert attr(board, "temp1_max") == TRIP * 1000
    assert attr(board, "temp1_max_hyst") == RELEASE * 1000


def test_mqtt_reports_the_trip(board, cool):
    board.run("mosquitto_sub -t 'thermguard/#' -v > /tmp/mqtt & sleep 2")
    board.run("! grep -q '\"cutout\":true' /tmp/mqtt")
    board.set_temperature(90)
    board.wait_cutout(True)
    wait_for(lambda: "90.000" in board.run("tail -n 1 /tmp/mqtt"), True)
    log = board.run("cat /tmp/mqtt; kill %1")
    assert "thermguard/status online" in log
    assert 'thermguard/state {"temp_c":90.000,"cutout":true,"fault":false}' in log


def test_mqtt_survives_a_broker_restart(board, cool):
    board.run("/etc/init.d/S50mosquitto restart", timeout=90)
    board.set_temperature(85)
    board.wait_cutout(True)
    wait_for(lambda: "85.000" in board.run(
        "mosquitto_sub -t thermguard/state -C 1 -W 5", check=False), True, 60)


def test_guard_works_without_user_space(board, cool):
    board.run("/etc/init.d/S60thermguardd stop")
    assert board.run("mosquitto_sub -t thermguard/status -C 1 -W 10") == "offline"
    board.set_temperature(95)
    board.wait_cutout(True)
    board.run("/etc/init.d/S60thermguardd start")


def test_sleep_keeps_the_load_off(board, cool):
    board.run("echo devices > /sys/power/pm_test")
    board.send("echo mem > /sys/power/state; echo \"@@$?@@\"\n")
    board.wait_cutout(True)
    board.expect(r"@@0@@\n", 90)
    board.expect("READY@@ ")
    board.wait_cutout(False)
    board.run("echo none > /sys/power/pm_test")
    board.set_temperature(81)
    board.wait_cutout(True)


def test_unbind_leaves_the_load_off(board, cool):
    board.run(f"echo 2-0048 > {DRIVER}/unbind")
    assert board.cutout()
    board.run(f"echo 2-0048 > {DRIVER}/bind")
    board.wait_cutout(False)


def test_removal_under_load(board, cool):
    """Settings written while the device goes away must not upset the kernel."""
    board.run("/etc/init.d/S60thermguardd stop")
    board.run("while [ ! -e /tmp/stop ]; do for f in /sys/class/hwmon/hwmon[0-9]*/update_interval; "
              "do echo 300 > $f; done; done 2>/dev/null & sleep 1")
    board.run(f"for i in $(seq 20); do echo 2-0048 > {DRIVER}/unbind && "
              f"echo 2-0048 > {DRIVER}/bind || break; done; touch /tmp/stop; [ $i = 20 ]",
              timeout=120)
    board.wait_cutout(False)


def test_module_can_be_reloaded(board, cool):
    # Slow for any module: the kernel flushes its TLB page by page, which takes
    # QEMU about ten seconds.
    board.run("rmmod thermguard", timeout=90)
    assert board.cutout()
    board.run("modprobe thermguard")
    board.wait_cutout(False)
    board.run("/etc/init.d/S60thermguardd start")


def test_kunit(board):
    board.run("modprobe thermguard-test", timeout=60)
    log = board.run("dmesg | sed -n '/KTAP version/,$p'")
    assert re.search(r"\] ok 1 thermguard$", log, re.M), log
    assert "# thermguard: pass:5 fail:0 skip:0 total:5" in log, log


def test_kernel_log_is_clean(board):
    log = board.run("dmesg")
    bad = re.findall(r"^.*(?:BUG|WARNING:|Oops|possible .*lock|suspicious|ODEBUG"
                     r"|thermguard.*(?:failed|does not)).*$", log, re.M)
    assert not bad, "\n".join(bad)


def test_reboots_from_sd_card(board):
    board.set_temperature(85)
    board.send("reboot\n")
    board.expect(r"^U-Boot 2025\.10", 120)
    board.login()
    # Hot from the start: the load never gets switched on.
    assert board.cutout()
    wait_for(lambda: attr(board, "temp1_input"), 85000)
    assert board.cutout()
    board.set_temperature(25)
    board.wait_cutout(False)
