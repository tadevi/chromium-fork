#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Tests for the offline zone.tab generator. Run with python3 -I <this file>."""

import importlib.util
from pathlib import Path
import unittest

spec = importlib.util.spec_from_file_location(
    'place_generator', Path(__file__).with_name('generate_profile_dialog_places.py'))
generator = importlib.util.module_from_spec(spec)
spec.loader.exec_module(generator)


class PlaceGeneratorTest(unittest.TestCase):
    def test_degrees_minutes_and_seconds(self):
        self.assertAlmostEqual(generator.coordinate('+1045', 2), 10.75)
        self.assertAlmostEqual(generator.coordinate('+1064000', 3), 106 + 2 / 3)
        self.assertAlmostEqual(generator.coordinate('-345216', 2), -34.87111111)
        self.assertEqual(generator.coordinate('-1800000', 3), -180)
        self.assertEqual(generator.coordinate('+9000', 2), 90)

    def test_rejects_invalid_coordinates(self):
        for value in ['+9100', '+1260', '+123060', '+x000', '+12', '+1234567']:
            with self.subTest(value=value), self.assertRaises(ValueError):
                generator.coordinate(value, 2)

    def test_deterministic_table_with_source_hash(self):
        source = (b'# zone.tab fixture\n'
                  b'VN\t+1045+1064000\tAsia/Ho_Chi_Minh\n'
                  b'GB\t+513030-0000731\tEurope/London\tcomment\n')
        first = generator.generate(source)
        self.assertEqual(first, generator.generate(source))
        self.assertIn('Source SHA256:', first)
        self.assertIn('"Asia/Ho_Chi_Minh", "VN", 10.75000000, 106.66666667', first)
        self.assertIn('"Europe/London", "GB", 51.50833333, -0.12527778', first)

    def test_rejects_duplicate_zone(self):
        line = b'VN\t+1045+1064000\tAsia/Ho_Chi_Minh\n'
        with self.assertRaises(ValueError):
            generator.generate(line + line)


if __name__ == '__main__':
    unittest.main(verbosity=2)
