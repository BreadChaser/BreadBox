#!/usr/bin/env python3
"""Host checks for legacy NES result-code parsing."""
from pathlib import Path
import tempfile
import unittest

from screen_results import classify_screen, upscale_ppm


class ScreenResultTests(unittest.TestCase):
    def test_blargg_numeric_result_codes(self):
        self.assertEqual(
            classify_screen("S0O1", "blargg_apu_2005.07.30/01.len_ctr.nes"),
            "pass",
        )
        self.assertEqual(
            classify_screen("S05", "blargg_apu_2005.07.30/04.clock_jitter.nes"),
            "fail",
        )

    def test_hardware_specific_palette_code(self):
        self.assertEqual(
            classify_screen("S02", "blargg_ppu_tests_2005.09.15b/power_up_palette.nes"),
            "hardware-specific",
        )

    def test_published_result_image_fingerprints(self):
        self.assertEqual(
            classify_screen("", "blargg_apu_2005.07.30/01.len_ctr.nes",
                            "5edcef488aa28bb0"),
            "pass",
        )
        self.assertEqual(
            classify_screen("", "blargg_apu_2005.07.30/04.clock_jitter.nes",
                            "ddfcf7fa66352c7a"),
            "fail",
        )

    def test_ocr_misspelling_does_not_hide_result(self):
        self.assertEqual(
            classify_screen("mapper 4 Pacced", "mmc3_test/5-MMC3.nes"), "pass"
        )
        self.assertEqual(
            classify_screen("BRANCH TIMING BASICS pA cceno",
                            "branch_timing_tests/1.Branch_Basics.nes"),
            "pass",
        )
        self.assertEqual(
            classify_screen("IRQ should occur Sooner, Resa, led #3",
                            "mmc3_test/4-scanline_timing.nes"),
            "fail",
        )

    def test_published_dmc_crc_variants(self):
        self.assertEqual(
            classify_screen("CRC 159A7A8F", "dmc_dma_during_read4/dma_2007_read.nes"),
            "pass",
        )
        self.assertEqual(
            classify_screen("CRC DE4F6515", "dmc_dma_during_read4/double_2007_read.nes"),
            "fail",
        )

    def test_crop_and_enlarge_visible_pixels(self):
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "source.ppm"
            destination = Path(directory) / "crop.ppm"
            pixels = bytearray([255] * (8 * 8 * 3))
            pixels[(3 * 8 + 2) * 3:(3 * 8 + 2) * 3 + 3] = b"\0\0\0"
            source.write_bytes(b"P6\n8 8\n255\n" + pixels)
            upscale_ppm(source, destination, scale=2)
            self.assertTrue(destination.read_bytes().startswith(b"P6\n2 2\n255\n"))


if __name__ == "__main__":
    unittest.main()
