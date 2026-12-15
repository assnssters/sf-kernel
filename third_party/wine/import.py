"""Refresh LGPL sources from a Wine checkout or the pinned codeload archive."""
from pathlib import Path
import hashlib
import re
import subprocess
import sys
import tarfile

dest = Path(__file__).resolve().parent
sys.path.insert(0, str(dest.parents[1] / 'tools'))
from wine_apps import commit, digest, modules

source = Path(sys.argv[1])
if source.is_file():
    with source.open('rb') as f:
        if hashlib.file_digest(f, 'sha256').hexdigest() != digest:
            raise SystemExit('Unexpected Wine archive checksum')
    archive = tarfile.open(source)
else:
    proc = subprocess.Popen(['git', '-C', source, 'archive', commit, *modules,
                             'dlls/shcore', 'dlls/user32', 'dlls/ntdll', 'dlls/kernelbase',
                             'dlls/crypt32', 'dlls/comctl32', 'dlls/shell32', 'include/shlobj.h',
                             'include/wine/list.h', 'libs/tomcrypt/src'], stdout=subprocess.PIPE)
    archive = tarfile.open(fileobj=proc.stdout, mode='r|')
# Inclusive line ranges in the pinned revision. Keep copyright notices and
# implementation bodies. Replace Wine internal headers with the SF MinGW port.
sources = {
    'shcore/main': [(265, 520)],
    'user32/msgbox': [(386, 446)],
    'user32/uitools': [(1242, 1430)],
    'user32/wsprintf': [(35, 617)],
    'user32/lstr': [(55, 155)],
    'user32/resource': [(146, 193)],
    'comctl32/commctrl': [(654, 708)],
    'shell32/control': [(47, 864)],
    'ntdll/rtlbitmap': [(41, 917)],
    'kernelbase/path': [(138, 142), (148, 951)],
    'crypt32/base64': [(31, 1342)],
}
files = {}
extras = {'dlls/shell32/cpanel.h': 'cpanel.h', 'include/wine/list.h': 'wine/list.h',
          'dlls/shell32/resources/control.ico': 'control.ico'}
extracts = {'dlls/shell32/shell32.rc', 'dlls/shell32/shresdef.h', 'include/shlobj.h',
            'libs/tomcrypt/src/hashes/sha2/sha256.c', 'libs/tomcrypt/src/headers/tomcrypt_hash.h'}
for entry in archive:
    if not entry.isfile():
        continue
    path = Path(entry.name).relative_to(f'wine-{commit}') if source.is_file() else Path(entry.name)
    if Path(*path.parts[:2]) in modules and 'tests' not in path.parts:
        (dest / path).parent.mkdir(parents=True, exist_ok=True)
        (dest / path).write_bytes(archive.extractfile(entry).read())
    elif str(path) in extras:
        output = dest / extras[str(path)]
        output.parent.mkdir(parents=True, exist_ok=True)
        output.write_bytes(archive.extractfile(entry).read())
    elif str(path) in extracts:
        files[str(path)] = archive.extractfile(entry).read().decode()
    elif str(path) == 'dlls/ntdll/printf.h':
        (dest / 'printf.h').write_bytes(archive.extractfile(entry).read())
    elif str(path) == 'dlls/ntdll/printf.c':
        src = archive.extractfile(entry).read().decode()
        (dest / 'printf.inc').write_text(src[:src.index('*/')+2] + '\n' +
                                        '\n'.join(src.splitlines()[38:51]) + '\n')
    elif path.parts[0] == 'dlls' and path.suffix == '.c' and str(path.with_suffix(''))[5:] in sources:
        files[str(path)] = archive.extractfile(entry).read().decode()
archive.close()
if not source.is_file() and proc.wait():
    raise SystemExit('git archive failed')


def part(path, *ranges):
    lines = files[path].splitlines()
    return ''.join(lines[i-1].rstrip() + '\n' for start, end in ranges for i in range(start, end+1))


rc = 'dlls/shell32/shell32.rc'
(dest / 'control.rc').write_text(part(rc, (1, 19)) + '#include <windows.h>\n#include "control.h"\n' +
                                 part(rc, (25, 25), (108, 131), (241, 243)) +
                                 '}\nIDI_SHELL_CONTROL_PANEL ICON "control.ico"\n')
(dest / 'control.h').write_text(part('dlls/shell32/shresdef.h', (1, 17), (121, 123), (147, 150), (211, 211)) +
                                part('include/shlobj.h', (337, 340)))
sha = 'libs/tomcrypt/src/hashes/sha2/sha256.c'
(dest / 'sha256.inc').write_text(part(sha, (1, 8)) +
                                 part('libs/tomcrypt/src/headers/tomcrypt_hash.h', (32, 36), (489, 527)) +
                                 'typedef struct { struct sha256_state sha256; } hash_state;\n' +
                                 part(sha, (36, 283)))
for module, ranges in sources.items():
    path = f'dlls/{module}.c'
    src = files[path]
    lines = src.splitlines()
    body = '\n'.join(lines[i-1].rstrip() for start, end in ranges for i in range(start, end+1))
    header = src[:src.index('*/')+2]
    if module == 'shcore/main':
        registry = '\n'.join(lines[i-1].rstrip() for start,end in [(1881,1889),(2287,2312),(1963,2051)]
                             for i in range(start,end+1))
        registry = registry.replace('DWORD WINAPI SH', '__declspec(dllexport) DWORD WINAPI SH')
        (dest / 'shcore.c').write_text(f'''{header}
/* SF port of Wine 11.0 {path}. See import.py and port.h. */
#include "port.h"

{registry}
''')
        (dest / 'argv.c').write_text(f'''{header}
#define _SHELL32_
#include <windows.h>

/* Extracted from Wine 11.0 dlls/shcore/main.c, built into SF shell32. */
{body.strip()}
''')
        continue
    if module == 'shell32/control':
        # SF uses one comctl32 instead of switching assemblies by manifest.
        body = body.replace('    ACTCTXW ctx;\n', '')
        body = body.replace('    WCHAR path[MAX_PATH];\n', '')
        body = body.replace('(APPLET_PROC)GetProcAddress', '(APPLET_PROC)(void *)GetProcAddress')
        body = re.sub(r'    /\* Activate context.*?(?=    if \(!\(applet->hModule)', '', body, flags=re.S)
        body = re.sub(r'    if \(applet->context_activated\).*?ReleaseActCtx\(applet->context\);\n', '', body, flags=re.S)
    body = re.sub(r'^(\w+ WINAPIV?\b)', r'__declspec(dllexport) \1', body, flags=re.M)
    port = module.split('/')[0].upper()
    (dest / Path(path).name).write_text(f'''{header}
/* SF port of Wine 11.0 {path}. See import.py and port.h. */
#define SF_WINE_{port}
#include "port.h"

{body.strip()}
''')
