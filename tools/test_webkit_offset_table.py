'''Regression tests for offlineasm replay framing (host-only).'''
import shutil
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path
from webkit_offset_table import ENTRY_MAGIC, HEADER_MAGIC, replay_table
ROOT = Path(__file__).resolve().parent.parent

def source_table(payloads, configuration=2287):
    words = [*(str(n) for n in HEADER_MAGIC + ENTRY_MAGIC), str(configuration)]
    for payload in payloads:
        words.extend([*(f'unsigned({n})' for n in ENTRY_MAGIC), payload])
    return 'static int64_t offsetExtractorTable[] = {\n' + ',\n'.join(words) + ',\n};'

class ReplayTests(unittest.TestCase):
    def test_nested_expressions_are_preserved(self):
        expressions = ['OFFLINE_ASM_OFFSETOF(Vector<int>, m_size)',
                       'OFFLINE_ASM_CONST(foo(1, 2))', 'constValue7']
        text, config, count = replay_table(source_table(expressions, 17))
        self.assertEqual((config, count), (17, 3))
        for expression in expressions:
            self.assertIn(expression + ',', text)
        self.assertTrue(text.endswith('constValue7,\n'))

    def test_rejects_bad_framing(self):
        good = source_table(['1'])
        for broken in [good.replace(str(HEADER_MAGIC[0]), '9'),
                       good.replace('unsigned(1549236935)', 'unsigned(9)'),
                       good.replace('1,\n};', '};'),
                       good + good,
                       good.replace('1,\n};', 'foo(1,\n};')]:
            with self.subTest(broken=broken), self.assertRaises(ValueError):
                replay_table(broken)

    def test_round_trip_through_real_offlineasm_reader(self):
        ruby = ROOT / 'build/host-tools/bin/ruby'
        if not ruby.is_file():
            ruby = shutil.which('ruby')
        if not ruby:
            self.skipTest('Ruby is unavailable')
        offlineasm = ROOT / 'WebKit/Source/JavaScriptCore/offlineasm'
        if not (offlineasm / 'offsets.rb').is_file():
            self.skipTest('pinned offlineasm reader is unavailable')
        text, _, _ = replay_table(source_table(['0', '-17', '32'], 91))
        words = [int(token.strip()) for token in text.split(',') if token.strip()]
        with tempfile.TemporaryDirectory() as directory:
            binary = Path(directory) / 'extractor'
            binary.write_bytes(b'prefix' + struct.pack('<' + 'q' * len(words), *words) + b'suffix')
            result = subprocess.check_output([
                str(ruby), '-I', str(offlineasm), '-r', 'offsets', '-e',
                'p offsetsAndConfigurationIndex(ARGV[0])', str(binary)], text=True)
        self.assertEqual(result.strip(), '[[[0, -17, 32], 91]]')

if __name__ == '__main__':
    unittest.main()
