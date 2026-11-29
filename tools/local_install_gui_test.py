#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
"""Tests of tools/local-install-gui.py's side of the build: the switches it passes to make.

The window offers what the board's print-config reports as y|n and passes only the ones the operator moved. It must
offer nothing else: config/features.mk also declares numeric build values (the display insets, the air queue), and
make hands those to the compiler as they were written. When the window derived its list by scanning that file, it
offered the four insets (`?= $(CONFIG_DISPLAY_INSET)`) as checkboxes and an untouched window passed
CONFIG_DISPLAY_INSET_TOP=n, which reached gcc as -DCONFIG_DISPLAY_INSET_TOP=n, a bare 'n': every board's
boards/uv380_family/display_uvf.c then failed with "'n' undeclared here".

    python tools/local_install_gui_test.py

The window itself is a local Windows helper outside git, so this runs by hand next to it, not in tools/ci.sh."""
import importlib.util
import os
import sys
import types
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
GUI = os.path.join(HERE, "local-install-gui.py")


def gui_module():
	"""The window's module. The window itself is Windows-only; the switches it passes are not, so the module is
	imported with a stubbed tkinter where a python has no Tk (its App subclasses tk.Tk at import)."""
	try:
		import tkinter  # noqa: F401
	except ImportError:
		tk = types.ModuleType("tkinter")
		tk.Tk = type("Tk", (), {})
		for name in ("filedialog", "messagebox", "scrolledtext", "ttk"):
			setattr(tk, name, types.ModuleType("tkinter." + name))
		sys.modules["tkinter"] = tk
	spec = importlib.util.spec_from_file_location("local_install_gui", GUI)
	mod = importlib.util.module_from_spec(spec)
	spec.loader.exec_module(mod)
	return mod


class Switches(unittest.TestCase):
	@classmethod
	def setUpClass(cls):
		cls.gui = gui_module()

	def test_untouched_window_passes_nothing(self):
		baseline = {"DMR": "y", "LANG_ZH": "n"}
		self.assertEqual(self.gui.changed_switches({"DMR": True, "LANG_ZH": False}, baseline), [])

	def test_a_moved_switch_is_written_y_or_n(self):
		baseline = {"DMR": "y", "LANG_ZH": "n"}
		self.assertEqual(self.gui.changed_switches({"DMR": False, "LANG_ZH": True}, baseline),
			["CONFIG_DMR=n", "CONFIG_LANG_ZH=y"])

	def test_a_numeric_value_is_no_switch(self):
		# An inset resolves to a number: checking or unchecking nothing must not pass it, in either direction
		self.assertEqual(self.gui.changed_switches({"DISPLAY_INSET_TOP": False}, {"DISPLAY_INSET_TOP": "0"}), [])
		self.assertEqual(self.gui.changed_switches({"DISPLAY_INSET_TOP": True}, {"DISPLAY_INSET_TOP": "5"}), [])

	def test_a_name_the_board_does_not_report_is_no_switch(self):
		self.assertEqual(self.gui.changed_switches({"NO_SUCH_SWITCH": False}, {}), [])

	def test_feature_docs_describes_the_switches(self):
		docs = self.gui.feature_docs()
		self.assertIn("Tier II", docs["CONFIG_DMR"])
		self.assertTrue(docs["CONFIG_GPS"])


if __name__ == "__main__":
	unittest.main()
