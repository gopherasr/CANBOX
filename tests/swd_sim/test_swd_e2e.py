#!/usr/bin/env python3
"""End-to-end test of the Uno programmer: swd_tool.py talks to the sketch's real
SWD code, which runs against a wire-level simulated chip.

    make test-swd
"""
import os
import random
import subprocess
import sys
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TOOL = os.path.join(ROOT, "tools", "swd_tool.py")
DECODE = os.path.join(ROOT, "tools", "decode_probe.py")
SIM = os.environ["SWD_SIM"]


def firmware_like_image(size):
    random.seed(size)
    body = bytes(random.randrange(256) for _ in range(size - 8))
    return (0x2000C000).to_bytes(4, "little") + (0x08000131).to_bytes(4, "little") + body


class Programmer(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)

    def path(self, name):
        return os.path.join(self.directory.name, name)

    def tool(self, *args, sim_args=""):
        return subprocess.run(
            [sys.executable, TOOL, "--simulator", f"{SIM} {sim_args}", *args],
            capture_output=True, text=True, timeout=300)

    def write_image(self, name, data):
        path = self.path(name)
        with open(path, "wb") as handle:
            handle.write(data)
        return path

    def test_info_reads_the_chip(self):
        result = self.tool("info")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("0x1BA01477", result.stdout)
        self.assertIn("256 KB", result.stdout)
        self.assertIn("off", result.stdout)

    def test_info_reports_protection(self):
        self.assertIn("ON", self.tool("info", sim_args="--rdp").stdout)

    def test_dead_chip_gets_wiring_advice(self):
        result = self.tool("info", sim_args="--no-reply")
        self.assertEqual(result.returncode, 1)
        self.assertIn("Nothing answered", result.stderr)

    def test_stray_byte_after_opening_the_port_is_harmless(self):
        for command in ("info", "linetest"):
            with self.subTest(command=command):
                result = self.tool(command, sim_args="--stray-byte")
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertNotIn("BADCMD", result.stderr)

    def test_catch_survives_a_stray_byte(self):
        result = self.tool("catch", sim_args="--stray-byte --alive-after 40")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("Caught it", result.stdout)

    def test_rawtest_sees_the_correct_reply(self):
        result = self.tool("rawtest")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout.count("CORRECT: the chip replied with ID 0x1BA01477"), 2, result.stdout)

    def test_rawsweep_runs_every_experiment(self):
        result = self.tool("rawsweep")
        self.assertEqual(result.returncode, 0, result.stderr)
        lines = result.stdout.splitlines()
        self.assertIn("CORRECT", lines[1])
        self.assertIn("no request, only clocks", result.stdout)
        self.assertIn("Silence", [line for line in lines if "no request" in line][0])

    def test_experiment_command_refuses_write_requests(self):
        script = (
            "import sys; sys.path.insert(0, %r); import swd_tool\n"
            "link = swd_tool.Link(swd_tool.ProcessStream(%r))\n"
            "try:\n    link.command('Y 81 08 1')\n"
            "except swd_tool.TargetError as e:\n    print('refused', e.reason)\n"
        ) % (os.path.join(ROOT, "tools"), SIM)
        result = subprocess.run([sys.executable, "-c", script], capture_output=True, text=True, timeout=60)
        self.assertIn("refused BADCMD", result.stdout, result.stderr)

    def test_rawtest_reports_silence(self):
        result = self.tool("rawtest", sim_args="--no-reply")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout.count("Silence"), 2, result.stdout)

    def test_linetest_reports_a_working_chip(self):
        result = self.tool("linetest")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("ANSWERED", result.stdout)

    def test_linetest_reports_a_silent_chip(self):
        result = self.tool("linetest", sim_args="--no-reply")
        self.assertEqual(result.returncode, 1)
        self.assertIn("did not answer", result.stdout)

    def test_catch_connects_when_the_chip_comes_alive(self):
        result = self.tool("catch", sim_args="--alive-after 40")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("Caught it", result.stdout)
        self.assertIn("0x1BA01477", result.stdout)

    def test_catch_gives_up_on_a_dead_chip(self):
        result = self.tool("catch", sim_args="--no-reply")
        self.assertEqual(result.returncode, 1)
        self.assertIn("Still no answer", result.stderr)

    def test_survives_wait_responses(self):
        self.assertEqual(self.tool("info", sim_args="--wait 25").returncode, 0)

    def test_probe_output_feeds_the_decoder(self):
        log = self.path("probe.log")
        result = self.tool("probe", log)
        self.assertEqual(result.returncode, 0, result.stderr)
        decoded = subprocess.run([sys.executable, DECODE, log, "--hse-mhz", "16"],
                                 capture_output=True, text=True, timeout=60)
        self.assertEqual(decoded.returncode, 0, decoded.stderr)
        self.assertIn("MS-CAN", decoded.stdout)
        self.assertIn("USART1: TX=PA9 RX=PA10, about 38400 baud", decoded.stdout)

    def test_probe_works_with_protection_on(self):
        self.assertEqual(self.tool("probe", self.path("p.log"), sim_args="--rdp").returncode, 0)

    def test_backup_returns_the_exact_flash(self):
        image = firmware_like_image(2000) + b"\xFF" * (256 * 1024 - 2000)
        source = self.write_image("stock.bin", image)
        out = self.path("backup.bin")
        result = self.tool("backup", out, sim_args=f"--image {source}")
        self.assertEqual(result.returncode, 0, result.stderr)
        with open(out, "rb") as handle:
            self.assertEqual(handle.read(), image)

    def test_backup_refuses_when_protected(self):
        out = self.path("backup.bin")
        result = self.tool("backup", out, sim_args="--rdp")
        self.assertEqual(result.returncode, 1)
        self.assertIn("Read protection is ON", result.stderr)
        self.assertFalse(os.path.exists(out))

    def test_flash_writes_and_verifies(self):
        for size in (64, 66, 1000, 3001):
            with self.subTest(size=size):
                result = self.tool("flash", self.write_image("fw.bin", firmware_like_image(size)),
                                   "--yes-erase-everything")
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertIn("verified", result.stdout)

    def test_flash_over_existing_contents(self):
        stock = self.write_image("stock.bin", firmware_like_image(4096))
        result = self.tool("flash", self.write_image("fw.bin", firmware_like_image(1024)),
                           "--yes-erase-everything", sim_args=f"--image {stock}")
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_flash_refuses_without_confirmation(self):
        result = self.tool("flash", self.write_image("fw.bin", firmware_like_image(64)))
        self.assertEqual(result.returncode, 2)
        self.assertIn("permanently erases", result.stderr)

    def test_unlock_refuses_without_confirmation(self):
        self.assertEqual(self.tool("unlock", sim_args="--rdp").returncode, 2)

    def test_flash_refuses_when_protected(self):
        result = self.tool("flash", self.write_image("fw.bin", firmware_like_image(64)),
                           "--yes-erase-everything", sim_args="--rdp")
        self.assertEqual(result.returncode, 1)
        self.assertIn("unlock", result.stderr)

    def test_flash_refuses_a_file_that_is_not_firmware(self):
        result = self.tool("flash", self.write_image("x.elf", b"\x7fELF" + bytes(100)), "--yes-erase-everything")
        self.assertEqual(result.returncode, 1)
        self.assertIn("does not look like firmware", result.stderr)

    def test_unlock_runs_on_a_protected_chip(self):
        result = self.tool("unlock", "--yes-erase-everything", sim_args="--rdp")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("Done", result.stdout)

    def test_unlock_does_nothing_when_already_unprotected(self):
        result = self.tool("unlock", "--yes-erase-everything")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("already off", result.stdout)


if __name__ == "__main__":
    unittest.main(verbosity=1)
