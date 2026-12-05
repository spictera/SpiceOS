#!/usr/bin/env python3
'''Host regressions for C-loop indexing; these do not execute JavaScript.'''
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
from stage_webkit_cloop import stage_cloop
ROOT = Path(__file__).resolve().parent.parent
RUBY_TEST = r'''
require 'cloop'
Value = Struct.new(:value) do
    def clValue(*args); value.to_s; end
end
Register = Struct.new(:name) do
    def clValue(type = nil); type == :int8Ptr ? "#{name}.i8p()" : "#{name}.i()"; end
end
def operand(scale, offset)
    BaseIndex.new(nil, Register.new('base'), Register.new('index'), Value.new(scale), Value.new(offset))
end
[1, 2, 4, 8].each_with_index do |scale, shift|
    [0, 7, -9].each do |offset|
        expected = "base.i8p() + (index.i() << #{shift})"
        expected += " + #{offset}" unless offset == 0
        raise 'legacy output changed' unless operand(scale, offset).pointerExpr == expected
    end
end
[16, 32, 128].each do |scale|
    [0, 7, -9].each do |offset|
        expected = "base.i8p() + (index.i() * #{scale})"
        expected += " + #{offset}" unless offset == 0
        raise 'large stride output incorrect' unless operand(scale, offset).pointerExpr == expected
    end
    begin
        operand(scale, 0).scaleValue
        raise 'native scale validation relaxed'
    rescue RuntimeError => error
        raise if error.message == 'native scale validation relaxed'
    end
end
[0, -1, 3, 64, 256].each do |scale|
    begin
        operand(scale, 0).pointerExpr
        raise 'invalid C-loop scale accepted'
    rescue RuntimeError => error
        raise if error.message == 'invalid C-loop scale accepted'
    end
end
puts 'PASS: legacy strides, capability/value strides, offsets, and native rejection'
'''

class CLoopTests(unittest.TestCase):
    def test_staged_backend(self):
        source = ROOT / 'WebKit'
        ruby = ROOT / 'build/host-tools/bin/ruby'
        if not ruby.is_file():
            ruby = shutil.which('ruby')
        if not ruby:
            self.skipTest('Ruby unavailable')
        with tempfile.TemporaryDirectory() as directory:
            staged, _ = stage_cloop(source, Path(directory))
            env = os.environ.copy()
            # Match the production build's RUBYLIB selection, not a monkey patch.
            env['RUBYLIB'] = str(staged.parent)
            result = subprocess.check_output([
                str(ruby), '-e', '$LOAD_PATH << ARGV.shift; ' + RUBY_TEST,
                str(source/'Source/JavaScriptCore/offlineasm')], env=env, text=True)
            self.assertIn('PASS:', result)

    def test_full_generator_when_extractor_available(self):
        source = Path(os.environ.get('WEBKIT_TEST_SOURCE', ROOT / 'build/webkit-jsc-source'))
        build = Path(os.environ.get('WEBKIT_TEST_BUILD', ROOT / 'build/runtime/newlib-purecap/webkit-jsc-isolated/build'))
        derived = build / 'JavaScriptCore/DerivedSources'
        extractor = derived.parents[1] / 'bin/LLIntOffsetsExtractor'
        ruby = ROOT / 'build/host-tools/bin/ruby'
        if not ruby.is_file():
            ruby = shutil.which('ruby')
        if not ruby or not extractor.is_file():
            self.skipTest('requires Ruby and the existing target offset extractor')
        with tempfile.TemporaryDirectory() as directory:
            staged, _ = stage_cloop(source, Path(directory))
            env = os.environ.copy()
            env.update(RUBYLIB=str(staged.parent), CMAKE_CXX_COMPILER_ID='Clang',
                       GCC_OFFLINEASM_SOURCE_MAP='OFF')
            output = staged.parent / 'LLIntAssembly.h'
            subprocess.run([str(ruby), str(source/'Source/JavaScriptCore/offlineasm/asm.rb'),
                            '-I' + str(derived) + '/',
                            str(source/'Source/JavaScriptCore/llint/LowLevelInterpreter.asm'),
                            str(extractor), str(output), 'normal'],
                           env=env, cwd=derived, check=True, timeout=90)
            text = output.read_text()
            self.assertGreater(len(text.splitlines()), 1000)
            self.assertIn('* 16)', text)

if __name__ == '__main__':
    unittest.main()
