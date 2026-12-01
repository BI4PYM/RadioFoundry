#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
"""rfoundry_packs.py's port (tools/rfoundry_packs.py): the one given, else the only radio running RadioFoundry on USB
(1FC9:0094), which is the find the flasher's stub route makes (rfoundry.stubroute.run). More than one is not guessed
between, and none says what to do."""
import os
import sys
import unittest
from unittest import mock

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools"))
sys.path.insert(0, os.path.join(ROOT, "tools", "rfoundry"))
import rfoundry_packs
from rfoundry import debuglink


class PacksPortTest(unittest.TestCase):
    def test_a_given_port_is_used_as_it_is(self):
        with mock.patch.object(debuglink, "find_ports", side_effect=AssertionError("asked USB for a port")):
            self.assertEqual(rfoundry_packs.pick_port("COM7"), ("COM7", ""))

    def test_the_only_radio_on_usb_is_used(self):
        with mock.patch.object(debuglink, "find_ports", return_value=["/dev/ttyACM0"]), \
                mock.patch.object(debuglink, "find_network_radios", return_value=[]):
            self.assertEqual(rfoundry_packs.pick_port(None), ("/dev/ttyACM0", ""))

    def test_a_radio_in_network_mode_answers_when_no_cable_does(self):
        with mock.patch.object(debuglink, "find_ports", return_value=[]), \
                mock.patch.object(debuglink, "find_network_radios", return_value=["udp:192.0.2.9:9988"]):
            self.assertEqual(rfoundry_packs.pick_port(None), ("udp:192.0.2.9:9988", ""))

    def test_no_radio_says_to_plug_one_in(self):
        with mock.patch.object(debuglink, "find_ports", return_value=[]), \
                mock.patch.object(debuglink, "find_network_radios", return_value=[]):
            port, why = rfoundry_packs.pick_port(None)
        self.assertEqual(port, "")
        self.assertIn("1FC9:0094", why)
        self.assertIn("--port", why)

    def test_two_radios_are_named_and_not_guessed_between(self):
        with mock.patch.object(debuglink, "find_ports", return_value=["COM7", "COM8"]), \
                mock.patch.object(debuglink, "find_network_radios", return_value=[]):
            port, why = rfoundry_packs.pick_port(None)
        self.assertEqual(port, "")
        self.assertIn("COM7", why)
        self.assertIn("COM8", why)
        self.assertIn("--port", why)

    def test_no_radio_fails_the_run_before_the_link_is_opened(self):
        argv = ["rfoundry_packs.py", "--a", "a.bin", "--b", "b.bin"]
        with mock.patch.object(sys, "argv", argv), \
                mock.patch.object(debuglink, "find_ports", return_value=[]), \
                mock.patch.object(debuglink, "find_network_radios", return_value=[]), \
                mock.patch.object(rfoundry_packs, "packs") as p:
            self.assertEqual(rfoundry_packs.main(), 1)
        p.Pack.assert_not_called()


if __name__ == "__main__":
    unittest.main()
