# SPDX-License-Identifier: MIT
"""What happens when the sensor is missing. An I2C switch plays the broken wire."""

from test_image import DRIVER, HWMON, attr, wait_for


def switch(board, closed):
    board.run(f"i2cset -y 2 0x70 {int(closed)}")


def test_no_sensor_at_boot(breakable_board):
    board = breakable_board
    board.login()
    assert "sensor does not answer" in board.run("dmesg")
    board.run(f"! test -e {DRIVER}/2-0048")
    assert board.cutout()


def test_sensor_appears(breakable_board):
    board = breakable_board
    board.set_temperature(25)
    switch(board, True)
    board.run(f"echo 2-0048 > {DRIVER}/bind")
    board.wait_cutout(False)
    board.run("/etc/init.d/S60thermguardd restart", check=False)


def test_wire_breaks(breakable_board):
    board = breakable_board
    switch(board, False)
    board.wait_cutout(True)
    assert attr(board, "temp1_fault") == 1
    board.run(f"! cat {HWMON}/temp1_input 2>/dev/null")
    wait_for(lambda: board.run("mosquitto_sub -t thermguard/state -C 1 -W 5"),
             '{"temp_c":null,"cutout":true,"fault":true}')


def test_wire_is_repaired(breakable_board):
    board = breakable_board
    # Warm but below the trip point: the fault ends, the load stays off.
    board.set_temperature(78)
    switch(board, True)
    wait_for(lambda: attr(board, "temp1_fault"), 0)
    assert board.cutout()
    board.set_temperature(70)
    board.wait_cutout(False)


def test_short_disturbance_is_ignored(breakable_board):
    board = breakable_board
    board.run("dmesg -c > /dev/null")
    # Shorter than the three failed readings the driver waits for.
    board.run("for i in 1 2 3; do i2cset -y 2 0x70 0; sleep 0.4; i2cset -y 2 0x70 1; "
              "sleep 2; done")
    assert "sensor lost" not in board.run("dmesg")
    assert not board.cutout()
