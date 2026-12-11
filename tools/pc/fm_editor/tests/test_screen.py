"""The first window size: the monitor under the mouse, not Tk's whole screen."""
import sys
import unittest
from unittest import mock

from fm_editor import screen

try:
    import tkinter as tk
except ImportError:         # pragma: no cover
    tk = None

# A 1920x1440 monitor at 125% (2304x1728 to X) left of a 4K one, lower down.
LEFT = (0, 360, 2304, 1728, False)
RIGHT = (2304, 0, 3840, 2160, True)


class PickTest(unittest.TestCase):
    def test_monitor_under_the_pointer(self):
        self.assertEqual(screen.pick([LEFT, RIGHT], (1000, 1000)), LEFT[:4])
        self.assertEqual(screen.pick([LEFT, RIGHT], (4000, 100)), RIGHT[:4])
        self.assertEqual(screen.pick([LEFT, RIGHT], (2304, 0)), RIGHT[:4])

    def test_pointer_nowhere_takes_primary_then_first(self):
        self.assertEqual(screen.pick([LEFT, RIGHT], (100, 100)), RIGHT[:4])    # above LEFT
        self.assertEqual(screen.pick([LEFT], (-5, -5)), LEFT[:4])
        self.assertIsNone(screen.pick([], (0, 0)))


class WindowTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if tk is None:
            raise unittest.SkipTest("this Python has no Tk")
        try:
            cls.root = tk.Tk()
        except tk.TclError as problem:
            raise unittest.SkipTest(f"no display for Tk: {problem}")
        cls.root.withdraw()

    @classmethod
    def tearDownClass(cls):
        cls.root.destroy()

    def test_geometry_fits_the_monitor_it_opens_on(self):
        from fm_editor.app import initial_geometry
        with mock.patch("fm_editor.app.px", lambda w, n: n * 3 // 2):    # 144 dpi
            self.assertEqual(initial_geometry(self.root, LEFT[:4]), "2073x1440+115+504")
            self.assertEqual(initial_geometry(self.root, RIGHT[:4]), "2400x1440+3024+360")
            self.assertEqual(initial_geometry(self.root, (0, 0, 1920, 1040)), "1728x936+96+52")
            # A monitor left of the primary one (Windows: negative x).
            self.assertEqual(initial_geometry(self.root, (-1920, 0, 1920, 1040)), "1728x936+-1824+52")

    def test_failure_falls_back_to_the_screen(self):
        whole = (0, 0, self.root.winfo_screenwidth(), self.root.winfo_screenheight())
        target = "_windows_work_area" if sys.platform == "win32" else "_x11_monitors"
        with mock.patch.object(screen, target, side_effect=OSError("no library")):
            self.assertEqual(screen.work_area(self.root), whole)

    def test_real_lookup_works_here(self):
        """The platform's own call runs (Windows CI: GetMonitorInfoW; Linux:
        XRandR under Xvfb) instead of quietly falling back."""
        if sys.platform == "win32":
            found = screen._windows_work_area()
        elif self.root.tk.call("tk", "windowingsystem") == "x11":
            try:
                found = screen.pick(screen._x11_monitors(), self.root.winfo_pointerxy())
            except OSError as problem:
                self.skipTest(f"no XRandR here: {problem}")
        else:
            self.skipTest("Tk's screen is used here")
        self.assertIsNotNone(found)
        x, y, w, h = found
        self.assertGreater(w, 0)
        self.assertGreater(h, 0)
        self.assertEqual(screen.work_area(self.root), found)


class _Dialog:
    """What fit asks of a Tk window, without a display."""

    def __init__(self, req, minimum):
        self.req, self.minimum, self.placed = req, minimum, None

    def update_idletasks(self):
        pass

    def winfo_reqwidth(self):
        return self.req[0]

    def winfo_reqheight(self):
        return self.req[1]

    def minsize(self, *size):
        if size:
            self.minimum = size
        return self.minimum

    def geometry(self, text):
        self.placed = text


class FitTest(unittest.TestCase):
    def fit(self, req, minimum, area):
        dialog = _Dialog(req, minimum)
        with mock.patch.object(screen, "work_area", return_value=area):
            screen.fit(dialog)
        return dialog

    def test_a_tall_dialog_is_held_to_nine_tenths_and_centred(self):
        dialog = self.fit((1000, 1213), (900, 560), (0, 0, 1920, 1040))
        self.assertEqual(dialog.placed, "1000x936+460+52")
        self.assertEqual(dialog.minimum, (900, 560))

    def test_a_minimum_past_the_cap_is_held_to_it(self):
        # 1366x768 at 125%: a 700 px minimum on a 728 px work area.
        dialog = self.fit((1125, 1000), (1125, 700), (0, 0, 1366, 728))
        self.assertEqual(dialog.minimum, (1125, 655))
        self.assertEqual(dialog.placed, "1125x655+120+36")

    def test_a_small_dialog_keeps_its_size_on_the_monitor_it_opens_on(self):
        dialog = self.fit((600, 400), (500, 300), (-1920, 200, 1920, 1080))
        self.assertEqual(dialog.placed, "600x400+-1260+540")


if __name__ == "__main__":
    unittest.main()
