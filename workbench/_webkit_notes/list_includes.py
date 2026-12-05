import subprocess, shlex
from pathlib import Path
build = Path((str(Path(__file__).resolve().parents[2]) + '/build/runtime/newlib-purecap/webkit-cmake/build'))
target = 'Source/JavaScriptCore/CMakeFiles/LLIntOffsetsExtractor.dir/llint/LLIntOffsetsExtractor.cpp.obj'
r = subprocess.run(['ninja', '-t', 'commands', target], cwd=build, capture_output=True, text=True)
lines = [l for l in r.stdout.split('\n') if 'clang++' in l]
parts = shlex.split(lines[-1])
inc = []
i = 0
while i < len(parts):
    if parts[i] == '-I':
        inc.append(parts[i+1]); i += 2
    elif parts[i].startswith('-I') and len(parts[i]) > 2:
        inc.append(parts[i][2:]); i += 1
    else:
        i += 1
dirs = [d for d in inc if not d.endswith('.hmap')]
# keep only directories that exist
existing = [d for d in dirs if Path(d).is_dir()]
print('hmap dirs dropped:', len(dirs)-len(existing))
for d in existing:
    print(d)
