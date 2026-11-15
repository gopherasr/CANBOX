#!/usr/bin/env python3
"""Tests for the Python tools: py tools/test_tools.py"""
import io
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import can_capture
import can_diff
import car_monitor
import car_sim
import decode_probe
import hiworld_decode
import make_raw_flash
import swd_tool


def f103_probe(**overrides):
    """A synthetic register snapshot: USART1 at 38400, CAN at 95.238 kbit/s on 72 MHz."""
    registers = {
        "IDCODE": 0x10036414,
        "FLASH_SIZE": 0xFFFF0100,
        "FLASH_OBR": 0x03FFFFFE & ~2 | (1 << 2) | (1 << 3),
        "FLASH_WRPR": 0xFFFFFFFF,
        "RCC_CR": (1 << 17) | (1 << 25),
        "RCC_CFGR": (2 << 2) | (4 << 8) | (1 << 16) | (7 << 18),
        "RCC_APB2ENR": (1 << 14),
        "RCC_APB1ENR": (1 << 25),
        "AFIO_MAPR": 0,
        "GPIOA_CRL": 0x44444444,
        "GPIOA_CRH": 0x444B84B4,
        "GPIOA_ODR": 1 << 11,
        "GPIOB_CRL": 0x44244444,
        "GPIOB_CRH": 0x44444444,
        "GPIOB_ODR": 0,
        "CAN_BTR": (2 << 24) | (3 << 20) | (15 << 16) | 17 | (1 << 31),
        "USART1_BRR": 1875,
        "USART1_CR1": 1 << 13,
        "USART2_BRR": 0,
        "USART2_CR1": 0,
        "USART3_BRR": 0,
        "USART3_CR1": 0,
        "SCB_VTOR": 0x08007000,
    }
    registers.update(overrides)
    return registers


def report_text(registers, hse_hz=8_000_000):
    out = io.StringIO()
    decode_probe.report(registers, hse_hz, out)
    return out.getvalue()


class ProbeParsing(unittest.TestCase):
    def test_reads_openocd_mdw_format(self):
        log = "Info : connected\nPROBE CAN_BTR 0x4000641c: 001e0011 \nPROBE RCC_CR 0x40021000: 03034783 \n"
        self.assertEqual(decode_probe.parse(log), {"CAN_BTR": 0x001E0011, "RCC_CR": 0x03034783})

    def test_ignores_unrelated_lines(self):
        self.assertEqual(decode_probe.parse("Error: target not halted\n"), {})


class ProbeReport(unittest.TestCase):
    def test_identifies_ms_can(self):
        text = report_text(f103_probe())
        self.assertIn("95.24 kbit/s", text)
        self.assertIn("MS-CAN", text)
        self.assertIn("listen-only", text)

    def test_identifies_ls_can(self):
        btr = (2 << 24) | (3 << 20) | (14 << 16) | 53
        self.assertIn("LS-CAN", report_text(f103_probe(CAN_BTR=btr)))

    def test_finds_uart_and_baud(self):
        text = report_text(f103_probe())
        self.assertIn("USART1: TX=PA9 RX=PA10, about 38400 baud", text)
        self.assertIn("USART2: not in use", text)
        self.assertIn("#define BOARD_UART_INSTANCE 1", text)

    def test_uart_on_apb1_uses_the_slower_clock(self):
        text = report_text(f103_probe(
            RCC_APB2ENR=0, RCC_APB1ENR=(1 << 25) | (1 << 17),
            USART1_CR1=0, USART2_BRR=938, USART2_CR1=1 << 13))
        self.assertIn("USART2: TX=PA2 RX=PA3, about 38380 baud", text)
        self.assertIn("#define BOARD_UART_INSTANCE 2", text)

    def test_uart_remap_is_suggested(self):
        text = report_text(f103_probe(AFIO_MAPR=1 << 2))
        self.assertIn("USART1: TX=PB6 RX=PB7", text)
        self.assertIn("#define BOARD_UART_REMAP    1", text)

    def test_can_remap(self):
        text = report_text(f103_probe(AFIO_MAPR=2 << 13))
        self.assertIn("RX=PB8 TX=PB9", text)
        self.assertIn("BOARD_PIN('B', 8)", text)
        self.assertIn("#define BOARD_CAN_REMAP   2", text)

    def test_detects_bootloader(self):
        self.assertIn("offset 0x7000", report_text(f103_probe()))

    def test_read_protection_flag(self):
        self.assertIn("off: back up", report_text(f103_probe()))
        self.assertIn("CANNOT be backed up", report_text(f103_probe(FLASH_OBR=0x03FFFFFE | 2)))

    def test_option_bytes_that_block_sleep_are_flagged(self):
        text = report_text(f103_probe(FLASH_OBR=0))
        self.assertIn("HARDWARE, always on", text)
        self.assertIn("Stop-mode sleep will not work", text)

    def test_lists_a_plain_output(self):
        self.assertRegex(report_text(f103_probe()), r"PB5\s+output push-pull, 2 MHz")

    def test_real_box_snapshot(self):
        """Registers read from the actual OP01 box over SWD."""
        text = report_text({
            "IDCODE": 0x10010414, "FLASH_SIZE": 0x00000100, "FLASH_OBR": 0x03FFFC3E,
            "FLASH_WRPR": 0xFFFFFFFF, "RCC_CR": 0x03039483, "RCC_CFGR": 0x001F2D0A,
            "RCC_APB2ENR": 0x000001FD, "RCC_APB1ENR": 0x1A020801, "AFIO_MAPR": 0x00004000,
            "GPIOA_CRL": 0x00004B00, "GPIOA_CRH": 0x08800000, "GPIOA_ODR": 0x0000A000,
            "GPIOB_CRL": 0x03330000, "GPIOB_CRH": 0x000300B8, "GPIOB_ODR": 0x00000100,
            "GPIOC_CRL": 0x00000000, "GPIOC_CRH": 0x34000000, "GPIOC_ODR": 0x00000000,
            "CAN_BTR": 0x00330014, "USART2_BRR": 0x000001D5, "USART2_CR1": 0x0000202C,
            "SCB_VTOR": 0x08000000,
        }, hse_hz=16_000_000)
        self.assertIn("SYSCLK 72.00 MHz, APB1 18.00 MHz", text)
        self.assertIn("95.24 kbit/s", text)
        self.assertIn("RX=PB8 TX=PB9", text)
        self.assertIn("USART2: TX=PA2 RX=PA3, about 38380 baud", text)
        self.assertIn("CANNOT be backed up", text)
        for pin in ("PB4", "PB5", "PB6", "PB12", "PC15"):
            self.assertRegex(text, pin + r"\s+output push-pull")
        self.assertNotIn("analog", text)

    def test_hides_reset_state_pins(self):
        self.assertNotIn("PA0 ", report_text(f103_probe()))

    def test_unknown_device_id_points_at_fallback(self):
        self.assertIn("make_raw_flash.py", report_text(f103_probe(IDCODE=0x10036999)))

    def test_survives_a_partial_snapshot(self):
        self.assertIn("=== Chip ===", report_text({"IDCODE": 0x10036414}))

    def test_wrong_crystal_is_visible(self):
        self.assertIn("unrecognised", report_text(f103_probe(), hse_hz=10_000_000))


class FakePort:
    """A serial port that fails the test if its timeout is changed once open."""

    def __init__(self, replies):
        self.replies = list(replies)
        self.sent = []
        self._ready = True

    def __setattr__(self, name, value):
        if name == "timeout":
            raise AssertionError("changing the timeout corrupts the next command on a real board")
        super().__setattr__(name, value)

    def write(self, data):
        self.sent.append(data)

    def readline(self):
        return self.replies.pop(0)


class CarSim(unittest.TestCase):
    def test_wheel_request_word(self):
        self.assertEqual(car_sim.wheel_word(0x01, 0x91, 0x00), 0x80019100)

    def test_splits_a_raise_frame(self):
        frame = bytes([0x2E, 0x20, 0x02, 0x01, 0x01])
        frame += bytes([(sum(frame[1:]) ^ 0xFF) & 0xFF])
        self.assertEqual(car_sim.split_frames(frame), [("raise", frame)])

    def test_splits_a_hiworld_frame(self):
        frame = bytes.fromhex("5AA501FF2423")
        self.assertEqual(car_sim.split_frames(frame), [("hiworld", frame)])

    def test_bad_checksum_is_not_called_a_frame(self):
        result = car_sim.split_frames(bytes([0x2E, 0x20, 0x01, 0x01, 0x00]))
        self.assertTrue(all(protocol == "?" for protocol, _ in result))

    def test_finds_frames_among_noise(self):
        frame = bytes([0x2E, 0x41, 0x00])
        frame += bytes([(sum(frame[1:]) ^ 0xFF) & 0xFF])
        protocols = [protocol for protocol, _ in car_sim.split_frames(b"\x00\x11" + frame + b"\x22")]
        self.assertEqual(protocols, ["?", "?", "raise", "?"])


class CanCapture(unittest.TestCase):
    def covered(self, reads, capacity=1024):
        slots = []
        for slot, count in reads:
            self.assertLessEqual(slot + count, capacity)
            slots.extend(range(slot, slot + count))
        return slots

    def test_reads_only_new_frames(self):
        self.assertEqual(can_capture.plan_reads(10, 13), ([(10, 3)], 0))
        self.assertEqual(can_capture.plan_reads(13, 13), ([], 0))

    def test_splits_across_the_end_of_the_ring(self):
        reads, lost = can_capture.plan_reads(1020, 1030)
        self.assertEqual(lost, 0)
        self.assertEqual(self.covered(reads), [1020, 1021, 1022, 1023, 0, 1, 2, 3, 4, 5])

    def test_counts_frames_overwritten_before_reading(self):
        reads, lost = can_capture.plan_reads(0, 3000)
        self.assertEqual(lost, 3000 - 1024)
        self.assertEqual(len(self.covered(reads)), 1024)

    def test_large_reads_are_split(self):
        reads, _ = can_capture.plan_reads(0, 600)
        self.assertTrue(all(count <= 256 for _, count in reads))
        self.assertEqual(self.covered(reads), list(range(600)))

    def test_frames_become_candump_lines(self):
        lines = can_capture.frames_to_lines([0x206, 1500, 3, 0x00009101, 0, 0x2C1, 1600, 8, 0x00020030, 0])
        self.assertEqual(lines, ["(000001.500) can0 206#019100", "(000001.600) can0 2C1#3000020000000000"])


class CarMonitor(unittest.TestCase):
    def test_finds_a_symbol_on_one_line_or_wrapped(self):
        text = (" .bss.g_app_diag\n                0x20000404      0xa18 obj/app.o\n"
                " .bss.g_display_diag 0x20000e1c       0x18 obj/d.o\n")
        self.assertEqual(car_monitor.find_symbol(text, "g_app_diag"), 0x20000404)
        self.assertEqual(car_monitor.find_symbol(text, "g_display_diag"), 0x20000E1C)

    def test_only_the_five_outputs_can_be_driven(self):
        self.assertEqual(car_monitor.parse_output_pin("PB12"), ("B", 12))
        self.assertEqual(car_monitor.parse_output_pin("pc15"), ("C", 15))
        for name in ("PB8", "PB9", "PA13", "PA14", "PA2", "nonsense", "PB"):
            with self.assertRaises(car_monitor.MonitorError):
                car_monitor.parse_output_pin(name)

    def test_missing_symbol_asks_for_a_rebuild(self):
        with self.assertRaisesRegex(car_monitor.MonitorError, "Rebuild"):
            car_monitor.find_symbol("", "g_app_diag")

    def test_reports_changed_pins(self):
        self.assertEqual(car_monitor.changed_output_pins({"B": 0x0010, "C": 0}, {"B": 0x1000, "C": 0x8000}),
                         [("PB4", 0), ("PB12", 1), ("PC15", 1)])

    def test_describes_can_error_state(self):
        self.assertIn("OK", car_monitor.describe_can_errors(0))
        self.assertIn("BUS-OFF, TX errors 248", car_monitor.describe_can_errors(0x00F80007))
        self.assertIn("RX errors 128", car_monitor.describe_can_errors(0x80000002))

    def test_logged_frame_becomes_a_candump_line(self):
        line = car_monitor.parse_diag_frame([0x206, 123456, 3, 0x00009101, 0])
        self.assertEqual(line, "(000123.456) can0 206#019100")

    def test_refuses_a_box_without_diagnostics(self):
        with self.assertRaisesRegex(car_monitor.MonitorError, "diagnostics"):
            car_monitor.parse_diag([0, 0, 0, 0, 0, 0])

    def test_reads_the_diagnostics_header(self):
        diag = car_monitor.parse_diag([0x44494147, 5000, 42, 2, 1, 1])
        self.assertEqual((diag["uptime_ms"], diag["frames_total"], diag["ignition"]), (5000, 42, "on"))


class LinkBehaviour(unittest.TestCase):
    def test_slow_command_waits_without_touching_the_timeout(self):
        port = FakePort([b"", b"", b"OK 1BA01477\n"])
        self.assertEqual(swd_tool.Link(port).command("K", wait_s=30), "1BA01477")

    def test_catch_does_not_touch_the_timeout(self):
        port = FakePort([b"OK 1BA01477\n", b"OK 10036414\n", b"OK FFFF0100\n", b"OK 00000000\n"])
        swd_tool.do_catch(swd_tool.Target(swd_tool.Link(port)))
        self.assertEqual(port.sent[0], b"K\n")

    def test_catch_reports_how_often_the_chip_replied(self):
        self.assertIn("Still no answer", swd_tool.catch_failure_text(0))
        self.assertIn("12 attempts", swd_tool.catch_failure_text(12))

    def test_catch_failure_includes_the_reply_count(self):
        target = swd_tool.Target(swd_tool.Link(FakePort([b"ERR NOACK REPLIES=5\n"])))
        with self.assertRaisesRegex(swd_tool.ToolError, "5 attempts"):
            swd_tool.do_catch(target)

    def test_normal_command_does_not_wait_forever(self):
        with self.assertRaises(swd_tool.ToolError):
            swd_tool.Link(FakePort([b""])).command("V")

    def test_sync_recovers_from_a_corrupted_first_command(self):
        port = FakePort([b"ERR BADCMD\n", b"OK arduino-swd 1\n"])
        swd_tool.Link(port).sync()
        self.assertEqual(port.sent, [b"V\n", b"V\n"])


class RawReply(unittest.TestCase):
    @staticmethod
    def reply(value=0x1BA01477, late=0, total=44):
        data = format(value, "032b")[::-1]
        bits = "1" * late + "100" + data + str(bin(value).count("1") & 1)
        return (bits + "1" * total)[:total]

    def test_finds_a_correct_reply(self):
        self.assertEqual(swd_tool.find_id_reply(self.reply()), (0, 0x1BA01477))
        self.assertIn("CORRECT", swd_tool.describe_raw_reply(self.reply()))

    def test_reports_a_reply_that_arrives_late(self):
        self.assertEqual(swd_tool.find_id_reply(self.reply(late=2)), (2, 0x1BA01477))
        self.assertIn("2 bits late", swd_tool.describe_raw_reply(self.reply(late=2)))

    def test_rejects_a_bad_parity_bit(self):
        bits = list(self.reply())
        bits[35] = "1" if bits[35] == "0" else "0"
        self.assertIsNone(swd_tool.find_id_reply("".join(bits)))

    def test_describes_silence_and_a_stuck_line(self):
        self.assertIn("Silence", swd_tool.describe_raw_reply("1" * 44))
        self.assertIn("Stuck low", swd_tool.describe_raw_reply("0" * 44))

    def test_describes_unrelated_activity(self):
        self.assertIn("not a clean", swd_tool.describe_raw_reply("10" * 22))


class LineTest(unittest.TestCase):
    GOOD = {"CR": 1, "IR": 1, "CL": 0, "IL": 0, "CI": 1, "IC": 1, "ACK": 7, "MV": 3300}

    def problems(self, **changes):
        fields = {**self.GOOD, **changes}
        reply = " ".join(f"{key}={value}" for key, value in fields.items())
        return " ".join(swd_tool.interpret_line_test(reply)[0])

    def test_good_wiring_has_no_problems(self):
        self.assertEqual(self.problems(), "")

    def test_returns_ack_and_voltage(self):
        reply = "CR=1 IR=1 CL=0 IL=0 CI=1 IC=1 ACK=1 MV=3290"
        self.assertEqual(swd_tool.interpret_line_test(reply), ([], 1, 3290))

    def test_missing_pull_ups(self):
        self.assertIn("CLK stays low", self.problems(CR=0))
        self.assertIn("SWD stays low", self.problems(IR=0))

    def test_wired_straight_to_3v3(self):
        self.assertIn("CLK stays high", self.problems(CL=1))
        self.assertIn("SWD stays high", self.problems(IL=1))

    def test_lines_shorted_together(self):
        self.assertIn("shorted", self.problems(CI=0))
        self.assertIn("shorted", self.problems(IC=0))


class RawFlash(unittest.TestCase):
    def test_programs_little_endian_halfwords(self):
        script = make_raw_flash.generate(bytes([0x34, 0x12, 0x78, 0x56]), "fw.bin")
        self.assertIn("mwh 0x08000000 0x1234", script)
        self.assertIn("mwh 0x08000002 0x5678", script)

    def test_pads_an_odd_length_image(self):
        self.assertIn("mwh 0x08000000 0xFF34", make_raw_flash.generate(b"\x34", "fw.bin"))

    def test_erases_each_touched_page_only(self):
        script = make_raw_flash.generate(b"\x00" * 2049, "fw.bin")
        self.assertIn("mww 0x40022014 0x08000000", script)
        self.assertIn("mww 0x40022014 0x08000800", script)
        self.assertNotIn("mww 0x40022014 0x08001000", script)

    def test_erase_comes_before_programming_and_verify_last(self):
        script = make_raw_flash.generate(b"\x00\x00", "fw.bin")
        self.assertLess(script.index("0x40022014"), script.index("mwh"))
        self.assertLess(script.index("mwh"), script.index("verify_image"))

    def test_unlocks_first_and_relocks(self):
        script = make_raw_flash.generate(b"\x00\x00", "fw.bin")
        self.assertLess(script.index("0x45670123"), script.index("0x40022014"))
        self.assertIn("mww 0x40022010 0x80", script)

    def test_refuses_impossible_images(self):
        with self.assertRaises(ValueError):
            make_raw_flash.generate(b"", "fw.bin")
        with self.assertRaises(ValueError):
            make_raw_flash.generate(b"\x00" * (256 * 1024 + 1), "fw.bin")

    def test_windows_path_is_safe_for_tcl(self):
        self.assertIn('verify_image "C:/x/fw.bin"', make_raw_flash.generate(b"\x00\x00", "C:\\x\\fw.bin"))


class CanDiff(unittest.TestCase):
    def write_log(self, directory, name, lines):
        path = os.path.join(directory, name)
        with open(path, "w", encoding="ascii") as handle:
            handle.write("\n".join(lines) + "\n")
        return path

    def compare(self, baseline_lines, action_lines):
        with tempfile.TemporaryDirectory() as directory:
            baseline, bad_a = can_diff.read_log(self.write_log(directory, "a", baseline_lines))
            action, bad_b = can_diff.read_log(self.write_log(directory, "b", action_lines))
        self.assertEqual(bad_a + bad_b, 0)
        return can_diff.compare(baseline, action)

    def test_finds_the_bit_that_flipped(self):
        candidates, _, _ = self.compare(
            ["(000001.000) can0 123#0000"] * 3,
            ["(000002.000) can0 123#0010"] * 3)
        self.assertEqual(candidates, [(0x123, 1, 4, 0, [1])])

    def test_ignores_a_counter_in_the_same_frame(self):
        baseline = [f"(000001.000) can0 123#{i:02X}00" for i in range(16)]
        action = [f"(000002.000) can0 123#{i:02X}80" for i in range(16)]
        candidates, _, _ = self.compare(baseline, action)
        self.assertEqual(candidates, [(0x123, 1, 7, 0, [1])])

    def test_active_low_is_reported(self):
        candidates, _, _ = self.compare(
            ["(000001.000) can0 200#FF"], ["(000002.000) can0 200#7F"])
        self.assertEqual(candidates, [(0x200, 0, 7, 1, [0])])

    def test_reports_new_and_vanished_ids(self):
        _, new_ids, vanished_ids = self.compare(
            ["(000001.000) can0 111#00"], ["(000002.000) can0 222#00"])
        self.assertEqual(new_ids, [0x222])
        self.assertEqual(vanished_ids, [0x111])

    def test_skips_stat_lines_and_counts_garbage(self):
        with tempfile.TemporaryDirectory() as directory:
            path = self.write_log(directory, "log", [
                "# rx=1 dropped=0", "(000001.000) can0 123#00", "@@noise@@", "(1.0) can0 123#0"])
            frames, malformed = can_diff.read_log(path)
        self.assertEqual(len(frames[0x123]), 1)
        self.assertEqual(malformed, 2)

    def test_reads_empty_and_rtr_free_payloads(self):
        with tempfile.TemporaryDirectory() as directory:
            frames, _ = can_diff.read_log(self.write_log(directory, "log", ["(000001.000) can0 100#"]))
        self.assertEqual(frames[0x100], [b""])


class HiworldDecode(unittest.TestCase):
    ACK = bytes.fromhex("5AA501FF2423")
    MODEL = bytes.fromhex("5AA502242200" "47")

    def frames(self, data):
        return list(hiworld_decode.FrameParser().feed(data))

    def test_checksum_vectors(self):
        self.assertEqual(hiworld_decode.checksum(self.ACK[2:-1]), 0x23)
        self.assertEqual(hiworld_decode.checksum(self.MODEL[2:-1]), 0x47)

    def test_parses_consecutive_frames(self):
        frames = self.frames(self.ACK + self.MODEL)
        self.assertEqual([(f[0], f[2]) for f in frames], [(0xFF, True), (0x24, True)])

    def test_resynchronises_after_garbage(self):
        frames = self.frames(b"\x00\x11\x5a" + self.ACK)
        self.assertEqual(frames[-1][0], 0xFF)
        self.assertTrue(frames[-1][2])

    def test_handles_input_split_across_reads(self):
        parser = hiworld_decode.FrameParser()
        collected = []
        for index in range(len(self.MODEL)):
            collected.extend(parser.feed(self.MODEL[index:index + 1]))
        self.assertEqual(len(collected), 1)
        self.assertTrue(collected[0][2])

    def test_bad_checksum_is_flagged_and_recovers(self):
        bad = bytearray(self.MODEL)
        bad[-1] ^= 0xFF
        frames = self.frames(bytes(bad) + self.ACK)
        self.assertFalse(frames[0][2])
        self.assertTrue(frames[-1][2])

    def test_describes_key_and_door_frames(self):
        self.assertIn("key 0x08, state 1", hiworld_decode.describe(0x11, bytes([0, 0, 8, 1])))
        self.assertIn("FL", hiworld_decode.describe(0x12, bytes([0, 0, 0x80])))
        self.assertIn("none", hiworld_decode.describe(0x12, bytes(3)))


if __name__ == "__main__":
    unittest.main()
