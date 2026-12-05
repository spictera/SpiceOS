from pathlib import Path
import re

p = (str(Path(__file__).resolve().parents[2]) + '/tools/build_webkit_runtime.py')
s = open(p).read()

# The layout compile needs the full JSC/WTF include set that ninja uses for
# LLIntOffsetsExtractor. Derive it at runtime from the CMake build instead of
# hand-maintaining -I flags.
anchor = "def build_runtime("
inject = '''def extractor_include_dirs(build):
    """Include dirs ninja uses for LLIntOffsetsExtractor, so the layout
    compiler sees the same header set (config.h, ArithProfile.h, ...)."""
    import shlex, subprocess
    target = 'Source/JavaScriptCore/CMakeFiles/LLIntOffsetsExtractor.dir/llint/LLIntOffsetsExtractor.cpp.obj'
    cmd = subprocess.run(['ninja', '-t', 'commands', target], cwd=build,
                         capture_output=True, text=True).stdout
    parts = shlex.split(cmd)
    inc = []
    i = 0
    while i < len(parts):
        if parts[i] == '-I':
            inc.append(parts[i + 1]); i += 2
        elif parts[i].startswith('-I'):
            inc.append(parts[i][2:]); i += 1
        elif parts[i] in ('-isystem', '-iquote') and i + 1 < len(parts):
            inc.append(parts[i + 1]); i += 2
        else:
            i += 1
    return ['-I', d for pair in [[d] for d in inc] for d in pair]


'''
assert anchor in s
s = s.replace(anchor, inject + anchor, 1)

# Use it in the layout compile: extend frame_command
old = "'-c', layout, '-o', out/'layout.o'], out/'layout.log')"
new = "'-c', layout, '-o', out/'layout.o', *extractor_include_dirs(build)], out/'layout.log')"
assert old in s
s = s.replace(old, new, 1)
open(p, 'w').write(s)
print('ok')
