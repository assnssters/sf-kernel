"""Refresh the LGPL sources from a local Wine 11.0 Git checkout."""
from pathlib import Path
import re
import subprocess
import sys

commit = 'db11d0fe6a169c457e23d007e20404643d067aa8'
dest = Path(__file__).parent
# Inclusive line ranges in the pinned revision. Keep copyright notices and
# implementation bodies. Replace Wine internal headers with the SF MinGW port.
sources = {
    'shcore/main': [(265, 520)],
    'user32/msgbox': [(386, 446)],
    'user32/uitools': [(1242, 1430)],
    'user32/wsprintf': [(35, 617)],
    'user32/lstr': [(55, 155)],
    'ntdll/rtlbitmap': [(41, 917)],
    'kernelbase/path': [(138, 142), (148, 951)],
    'crypt32/base64': [(31, 1342)],
}
for module, ranges in sources.items():
    path = f'dlls/{module}.c'
    src = subprocess.check_output(['git', '-C', sys.argv[1], 'show', f'{commit}:{path}'], text=True)
    lines = src.splitlines()
    body = '\n'.join(lines[i-1].rstrip() for start, end in ranges for i in range(start, end+1))
    header = src[:src.index('*/')+2]
    if module == 'shcore/main':
        (dest / 'argv.c').write_text(f'''{header}
#define _SHELL32_
#include <windows.h>

/* Extracted from Wine 11.0 dlls/shcore/main.c, built into SF shell32. */
{body.strip()}
''')
        continue
    body = re.sub(r'^(\w+ WINAPI[V]? )', r'__declspec(dllexport) \1', body, flags=re.M)
    port = module.split('/')[0].upper()
    (dest / Path(path).name).write_text(f'''{header}
/* SF port of Wine 11.0 {path}. See import.py and port.h. */
#define SF_WINE_{port}
#include "port.h"

{body.strip()}
''')
