"""Inspect i386 PE32 and AMD64 PE32+ exports in the SF runtime binaries."""
import argparse
from pathlib import Path
from struct import unpack_from


def image(path):
    data = path.read_bytes()

    def read(fmt, offset):
        return unpack_from('<' + fmt, data, offset)

    pe, = read('I', 60)
    signature, machine, count, size, magic = read('4sHH12xH2xH', pe)
    if signature != b'PE\0\0' or (machine, magic) not in ((0x8664, 0x20b), (0x14c, 0x10b)):
        raise ValueError(f'Expected i386 PE32 or AMD64 PE32+ in {path}')
    sections = [read('8xIIII12xI', pe + 24 + size + 40*i) for i in range(count)]

    def section(rva):
        return next(s for s in sections if s[1] <= rva < s[1]+max(s[0], s[2]))

    def offset(rva):
        _, start, length, raw, _ = section(rva)
        if rva-start >= length:
            raise ValueError(f'No file data for RVA {rva:x} in {path}')
        return raw+rva-start

    def string(rva):
        pos = offset(rva)
        return data[pos:data.index(b'\0', pos)].decode('ascii')

    return read, offset, section, string, pe + (120 if magic == 0x10b else 136), machine


def exports(path, ordinals=None):
    read, offset, section, string, directory, _ = image(path)
    address, length = read('II', directory)
    if not length:
        return
    base, count, names, table, strings, indices = read('IIIIII', offset(address)+16)
    if ordinals is not None:
        for index in range(count):
            if read('I',offset(table)+4*index)[0]:
                ordinals.add((path.name.lower(),f'#{base+index}'))
    for i in range(names):
        name, = read('I', offset(strings)+4*i)
        index, = read('H', offset(indices)+2*i)
        target, = read('I', offset(table)+4*index)
        symbol = string(name)
        if address <= target < address+length:
            kind = 'forward'
        else:
            kind = 'function' if section(target)[4] & 0x20000000 else 'data'
        yield symbol, kind


def wine_delay(read, offset, string, width):
    # winebuild emits private descriptors outside IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT.
    # GNU ld may place the individual thunks before the table label. Match the
    # COFF __imp_ slots and use the same signed displacement as the PE helper.
    pe, = read('I', 60)
    count, symbols, total, opt = read('H4xIIH', pe+6)
    if not total:
        return
    names = symbols+18*total
    size, = read('I', names)
    strings, = read(f'{size}s', names)
    slots, descriptors, loaders = [], {}, set()
    i = 0
    while i < total:
        short, value, section, aux = read('8sIh3xB', symbols+18*i)
        i += 1+aux
        if not 1 <= section <= count or short[:4] != bytes(4):
            continue
        start = int.from_bytes(short[4:], 'little')
        name = strings[start:strings.index(b'\0', start)].lstrip(b'_')
        kind, base = read('8s4xI', pe+24+opt+40*(section-1))
        if name.startswith(b'wine_delay_load_'):
            loaders.add(name[16:])
        elif name.startswith(b'wine_import_') and name.endswith(b'_desc'):
            descriptors[name[12:-5]] = base+value
        elif name.startswith(b'imp_') and kind.rstrip(b'\0') == b'.data':
            slots.append(base+value)
    tables = [read('I4xII', offset(descriptors[module])+4) for module in loaders]
    previous = 0
    for dll, iat, table in sorted(tables, key=lambda t: t[1]):
        for slot in slots:
            if not previous < slot < iat or (iat-slot) % width:
                continue
            thunk, = read('I' if width == 4 else 'Q', offset(table+slot-iat))
            if thunk:
                yield string(dll).lower(), f'#{thunk & 65535}' if thunk >> (8*width-1) else string(thunk+2)
        previous = iat


def imports(path, delayed=False):
    read, offset, _, string, directory, machine = image(path)
    width = 4 if machine == 0x14c else 8
    address, length = read('II', directory+8*(13 if delayed else 1))
    if delayed and not length:
        yield from wine_delay(read, offset, string, width)
        return
    stride = 32 if delayed else 20
    for i in range(length//stride):
        pos = offset(address)+stride*i
        if delayed:
            flags, dll, iat, table = read('II4xII', pos)
            if dll and not flags & 1:
                raise ValueError(f'Unsupported VA-based delay descriptor in {path}')
        else:
            table, dll, iat = read('I8xII', pos)
        if not dll:
            break
        name = string(dll).lower()
        if name == 'ntoskrnl.exe':
            name = 'ntoskrnl.dll'
        elif name.startswith('api-ms-win-crt-'):
            name = 'ucrtbase.dll'
        elif name.startswith('api-ms-win-core-path-') or name == 'pathcch.dll':
            name = 'kernelbase.dll'
        elif name.startswith(('api-ms-win-core-', 'ext-ms-win-kernel32-')):
            name = 'kernel32.dll'
        elif name.startswith('api-ms-win-security-'):
            name = 'advapi32.dll'
        pos = offset(table or iat)
        while True:
            thunk, = read('I' if width == 4 else 'Q', pos)
            if not thunk:
                break
            yield name, f'#{thunk & 65535}' if thunk >> (8*width-1) else string(thunk+2)
            pos += width


def forward(path, target):
    names = [name for name, kind in exports(path) if kind != 'data']
    # UCRT wcstok takes an explicit context, unlike legacy MSVCRT wcstok.
    aliases = {'wcstok': 'wcstok_s'} if target.stem == 'ucrtbase' else {}
    target.write_text('EXPORTS\n' + ''.join(f'    {n}={path.stem}.{aliases.get(n, n)}\n' for n in names))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', nargs='?', type=Path, default=Path('build/root/Windows/System32'))
    parser.add_argument('--list', action='store_true')
    parser.add_argument('--delay', action='store_true', help='also check delay-load imports separately')
    parser.add_argument('--check', type=Path, nargs='+', help='compare named and ordinal imports against System32')
    parser.add_argument('--forward', type=Path, nargs=2, metavar=('DLL', 'DEF'))
    args = parser.parse_args()
    if args.forward:
        forward(*args.forward)
        raise SystemExit
    files = sorted(args.directory.glob('*.dll'))
    if not files:
        parser.error('No DLLs found. Run make winapi first.')
    total, available = [], set()
    machine = image(files[0])[-1]
    for path in files:
        if image(path)[-1] != machine:
            parser.error(f'Mixed runtime architectures in {args.directory}')
        rows = list(exports(path,available))
        total.extend(rows)
        available.update((path.name.lower(), name) for name, _ in rows)
        kinds = [kind for _, kind in rows]
        print(f'{path.name:20} {kinds.count("function"):3} functions, {kinds.count("data")} data, {kinds.count("forward")} forwards')
        if args.list:
            for name, kind in rows:
                print(f'  {kind:8} {name}')
    functions = [name for name, kind in total if kind == 'function']
    print(f'{len(files)} modules, {len(functions)} function exports, {len(set(functions))} unique function names, '
          f'{sum(k=="data" for _,k in total)} data, {sum(k=="forward" for _,k in total)} forwards')
    failed = False
    for exe in args.check or []:
        if image(exe)[-1] != machine:
            parser.error(f'{exe} does not match {args.directory} architecture')
        for delayed in ([False, True] if args.delay else [False]):
            needed = set(imports(exe, delayed))
            if delayed and not needed:
                continue
            missing = sorted(needed-available)
            label = 'delay-load' if delayed else 'distinct'
            print(f'{exe.name}: {len(needed)-len(missing)}/{len(needed)} {label} imports in {args.directory.name}')
            for dll, symbol in missing:
                print(f'  {dll}!{symbol}')
            failed |= bool(missing)
    raise SystemExit(int(failed))
