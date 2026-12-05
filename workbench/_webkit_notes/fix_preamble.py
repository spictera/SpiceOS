import re

p = 'tools/fold_replay.py'
s = open(p).read()

new_preamble = '''PREAMBLE = (
    '#include "config.h"\\n'
    '#include "LLIntOffsetsExtractor.h"\\n'
    '#include "PurecapFrameLayout.h"\\n'
    '#define OFFLINE_ASM_OFFSETOF(clazz, field) (static_cast<int64_t>(OBJECT_OFFSETOF(clazz, field)))\\n'
    '#define OFFLINE_ASM_SIZEOF(clazz) (static_cast<int64_t>(sizeof(clazz)))\\n'
    '#define OFFLINE_ASM_CONST(expr) (static_cast<int64_t>(expr))\\n'
)
'''

start = s.index('PREAMBLE = ')
end = s.index("using namespace WTF;\n'''\n", start) + len("using namespace WTF;\n'''\n")
s = s[:start] + new_preamble + s[end:]

open(p, 'w').write(s)
import ast
ast.parse(s)
print('ok')
