"""Host regressions for the two WebKit application runs in CHERI QEMU."""
import unittest

from test_exec_memory_qemu import missing_load_markers


class LoadMarkerTests(unittest.TestCase):
    first = 'Program: loaded /NewlibTest\r\n'
    second = 'Program: loaded /NewlibReturn\r\n'

    def test_both_invocations_pass(self):
        text = self.first + 'alpha\nbeta\n' + self.second + 'beta\nalpha\n'
        self.assertEqual(missing_load_markers(text, ['alpha', 'beta']), [])

    def test_duplicate_does_not_cover_missing_result(self):
        text = self.first + 'passed\npassed\n' + self.second
        self.assertEqual(missing_load_markers(text, ['passed']), ['NewlibReturn missing passed'])

    def test_ignore_boot_output(self):
        text = 'passed\n' + self.first + self.second + 'passed\n'
        self.assertEqual(missing_load_markers(text, ['passed']), ['NewlibTest missing passed'])

    def test_missing_or_reversed_loads(self):
        for text in (self.first, self.second, self.second + self.first):
            with self.subTest(text=text):
                self.assertTrue(missing_load_markers(text, []))


if __name__ == '__main__':
    unittest.main()
