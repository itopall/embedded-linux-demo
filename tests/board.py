# SPDX-License-Identifier: MIT
"""Runs the SD card image on QEMU's emulated SABRE Lite and talks to it.

Two independent ways in: the serial console, which is what the software on the
board says, and QMP, which sets the emulated sensor and reads the GPIO register
without asking that software.
"""

import json
import re
import socket
import subprocess
import time
from pathlib import Path

GPIO1_DR = 0x0209C000  # data register of GPIO1
GPIO1_GDIR = 0x0209C004  # direction register, 1 is output
CUTOUT_BIT = 4
UBOOT_BASE = 0x17800000  # CONFIG_TEXT_BASE
PROMPT = "@@READY@@ "


class Timeout(AssertionError):
    pass


class Board:
    def __init__(self, images: Path, workdir: Path, breakable_sensor: bool = False):
        """breakable_sensor puts an I2C switch between bus and sensor. The kernel
        does not know about it, so opening it looks like a broken wire."""
        self.workdir = workdir
        self.log = ""
        self._pos = 0
        serial, qmp = workdir / "serial", workdir / "qmp"
        sensor = ["-device", "tmp105,id=sensor,bus=i2c-bus.2,address=0x48"]
        if breakable_sensor:
            sensor = ["-device", "pca9546,id=switch,bus=i2c-bus.2,address=0x70",
                      "-device", "tmp105,id=sensor,bus=i2c.0,address=0x48"]
        # Writes go to an overlay, the built image stays as it is.
        overlay = workdir / "sd.qcow2"
        subprocess.run(
            ["qemu-img", "create", "-q", "-f", "qcow2", "-F", "raw",
             "-b", str((images / "sdcard.img").resolve()), str(overlay)], check=True)
        self._stderr = open(workdir / "qemu.log", "wb")
        self.proc = subprocess.Popen(
            ["qemu-system-arm", "-M", "sabrelite", "-smp", "4", "-m", "1G",
             "-display", "none", "-nic", "none",
             # QEMU has no boot ROM for this chip, so it puts U-Boot into RAM.
             "-device", f"loader,file={images / 'u-boot.bin'},addr={UBOOT_BASE:#x},cpu-num=0",
             "-drive", f"file={overlay},format=qcow2,if=none,id=card",
             "-device", "sd-card,bus=sd-bus,drive=card",
             *sensor,
             "-serial", "null",
             "-serial", f"unix:{serial},server=on,wait=on",
             "-qmp", f"unix:{qmp},server=on,wait=off"],
            stdout=self._stderr, stderr=subprocess.STDOUT)
        self._serial = self._connect(serial)
        self._qmp = self._connect(qmp).makefile("rw")
        self._qmp.readline()
        self.qmp("qmp_capabilities")

    @staticmethod
    def _connect(path: Path) -> socket.socket:
        for _ in range(100):
            try:
                s = socket.socket(socket.AF_UNIX)
                s.connect(str(path))
                return s
            except OSError:
                s.close()
                time.sleep(0.05)
        raise Timeout(f"no socket {path}")

    def close(self):
        self.proc.kill()
        self.proc.wait()
        self._stderr.close()
        (self.workdir / "console.log").write_text(self.log)

    # Outside view ---------------------------------------------------------

    def qmp(self, command: str, **arguments):
        self._qmp.write(json.dumps({"execute": command, "arguments": arguments}) + "\n")
        self._qmp.flush()
        while True:
            reply = json.loads(self._qmp.readline())
            if "error" in reply:
                raise RuntimeError(reply["error"]["desc"])
            if "return" in reply:
                return reply["return"]

    def set_temperature(self, celsius: float):
        self.qmp("qom-set", path="/machine/peripheral/sensor", property="temperature",
                 value=round(celsius * 1000))

    def _register(self, address: int) -> int:
        out = self.qmp("human-monitor-command", **{"command-line": f"xp /1wx {address:#x}"})
        return int(out.split(":")[1], 16)

    def cutout(self) -> bool:
        """Level at the pin, as the GPIO controller drives it."""
        assert self._register(GPIO1_GDIR) >> CUTOUT_BIT & 1, "pin is not an output"
        return bool(self._register(GPIO1_DR) >> CUTOUT_BIT & 1)

    def wait_cutout(self, level: bool, timeout: float = 20):
        end = time.monotonic() + timeout
        while self.cutout() != level:
            if time.monotonic() > end:
                raise Timeout(f"cut-out did not become {level}")
            time.sleep(0.05)

    # Console --------------------------------------------------------------

    def send(self, text: str):
        self._serial.sendall(text.encode())

    def expect(self, pattern: str, timeout: float = 60) -> re.Match:
        """Waits for pattern in the output after the last match."""
        end = time.monotonic() + timeout
        while True:
            match = re.compile(pattern, re.M).search(self.log, self._pos)
            if match:
                self._pos = match.end()
                return match
            left = end - time.monotonic()
            if left <= 0:
                raise Timeout(f"{pattern!r} not seen, last output:\n{self.log[-1500:]}")
            self._serial.settimeout(left)
            try:
                data = self._serial.recv(4096)
            except socket.timeout:
                continue
            if not data:
                raise Timeout(f"QEMU is gone, last output:\n{self.log[-1500:]}")
            self.log += data.decode(errors="replace").replace("\r", "")

    def login(self, timeout: float = 240):
        self.expect(r"login: ", timeout)
        self.send("root\n")
        self.expect(r"# ")
        # Kernel messages stay in dmesg and do not mix with command output.
        self.send(f"dmesg -n 1; stty -echo; PS2=; PS1='{PROMPT}'\n")
        self.expect(r"^" + PROMPT)

    def run(self, command: str, timeout: float = 60, check: bool = True) -> str:
        self.send(f"{command}; echo \"@@$?@@\"\n")
        start = self._pos
        status = self.expect(r"@@(\d+)@@\n", timeout)
        output = self.log[start:status.start()]
        self.expect(re.escape(PROMPT))
        if check and status.group(1) != "0":
            raise AssertionError(f"{command!r} returned {status.group(1)}: {output}")
        return output.strip()
