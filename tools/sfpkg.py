"""Pack, unpack and verify .sfbdl boot descriptors and .sfkg kernel packages.

Both files use one container format, documented in docs/sfkg.md:
a 64-byte header, a table of 48-byte members, a string table and
16-byte aligned member data. All integers are little-endian.
"""
from pathlib import Path
import argparse
import os
import stat
import struct
import sys
import tempfile
import zlib

MAGIC = {'bdl': b'SFBD', 'kg': b'SFKG'}
VERSION = 1
ALIGN = 16
FILE, DIRECTORY = 1, 2
HEADER = struct.Struct('<4sHHIIQIIIIII16s')
MEMBER = struct.Struct('<IHHIIQII16s')
PATH_LIMIT = 192          # kernel PATH_MAX
ARG_LIMIT, ARG_SIZE, CONFIG_LIMIT = 64, 512, 4096  # kernel init limits


class FormatError(Exception):
    pass


def align(offset):
    return (offset + ALIGN - 1) & ~(ALIGN - 1)


def build(kind, entries):
    """Return the container bytes for (name, type, mode, data) entries."""
    names, offsets = bytearray(), {}
    for name, _, _, _ in entries:
        if len(name.encode()) > 0xffff:
            raise FormatError(f'member name too long: {name!r}')
        if name in offsets:
            raise FormatError(f'duplicate member name {name!r}')
        offsets[name] = len(names)
        names += name.encode()
    table_size = MEMBER.size * len(entries)
    strings_offset = HEADER.size + table_size
    data_offset = align(strings_offset + len(names))
    body, table = bytearray(), bytearray()
    for name, kind_, mode, data in entries:
        offset = data_offset + len(body)
        table += MEMBER.pack(offsets[name], len(name.encode()), kind_, mode,
                             offset, len(data), zlib.crc32(data), 0, bytes(16))
        body += data + bytes(-(len(body) + len(data)) % ALIGN)
    total = data_offset + len(body)
    header = HEADER.pack(MAGIC[kind], VERSION, HEADER.size, 0, len(entries), total,
                         HEADER.size, table_size, strings_offset, len(names),
                         data_offset, 0, bytes(16))
    header = header[:-16 - 4] + struct.pack('<I', zlib.crc32(header[:-16])) + header[-16:]
    return header + table + names + bytes(data_offset - strings_offset - len(names)) + body


def parse(path):
    """Return (kind, header fields, members) or raise FormatError."""
    try:
        blob = Path(path).read_bytes()
    except OSError as error:
        raise FormatError(str(error))
    if len(blob) < HEADER.size:
        raise FormatError('shorter than the 64-byte header')
    (magic, version, header_size, flags, entries, total, table_offset, table_size,
     strings_offset, strings_size, data_offset, crc, _) = HEADER.unpack_from(blob)
    kind = next((k for k, m in MAGIC.items() if m == magic), None)
    if kind is None:
        raise FormatError(f'bad magic {magic!r}, expected SFBD or SFKG')
    if version != VERSION:
        raise FormatError(f'unsupported version {version}, expected {VERSION}')
    if header_size != HEADER.size:
        raise FormatError(f'header size {header_size}, expected {HEADER.size}')
    if flags:
        raise FormatError(f'unknown header flags 0x{flags:x}')
    if total != len(blob):
        raise FormatError(f'total size {total} does not match file size {len(blob)}')
    zero = blob[:HEADER.size - 16]
    zero = zero[:44] + bytes(4) + zero[48:]
    if zlib.crc32(zero) != crc:
        raise FormatError('header CRC mismatch')
    if table_offset != HEADER.size or table_size != entries * MEMBER.size:
        raise FormatError('member table is not directly after the header')
    if table_offset + table_size > len(blob):
        raise FormatError('member table runs past the end of the file')
    if strings_offset < table_offset + table_size or strings_offset + strings_size > len(blob):
        raise FormatError('string table out of bounds')
    if data_offset < strings_offset + strings_size or data_offset > len(blob):
        raise FormatError('data area out of bounds')
    if data_offset % ALIGN:
        raise FormatError('data area is not 16-byte aligned')
    strings = blob[strings_offset:strings_offset + strings_size]
    members, seen, end = [], set(), data_offset
    for index in range(entries):
        name_offset, name_length, kind_, mode, offset, size, member_crc, member_flags, _ = \
            MEMBER.unpack_from(blob, table_offset + index * MEMBER.size)
        if name_offset + name_length > len(strings):
            raise FormatError(f'member {index}: name out of bounds')
        name = strings[name_offset:name_offset + name_length].decode('utf-8', 'replace')
        if not name or name in seen:
            raise FormatError(f'member {index}: empty or duplicate name {name!r}')
        seen.add(name)
        if kind_ not in (FILE, DIRECTORY):
            raise FormatError(f'member {name!r}: unknown type {kind_}')
        if member_flags:
            raise FormatError(f'member {name!r}: unknown flags 0x{member_flags:x}')
        if offset < data_offset or offset + size > len(blob) or offset % ALIGN:
            raise FormatError(f'member {name!r}: data out of bounds or misaligned')
        if offset < end:
            raise FormatError(f'member {name!r}: data overlaps the previous member')
        end = align(offset + size)
        data = blob[offset:offset + size]
        if zlib.crc32(data) != member_crc:
            raise FormatError(f'member {name!r}: data CRC mismatch')
        if kind_ == DIRECTORY and size:
            raise FormatError(f'member {name!r}: directory with data')
        members.append({'name': name, 'type': kind_, 'mode': mode,
                        'offset': offset, 'data': data})
    return kind, {'data_offset': data_offset}, members


def safe_name(name):
    parts = name.split('/')
    if name.startswith('/') or '\\' in name or any(p in ('', '.', '..') for p in parts):
        raise FormatError(f'unsafe member name {name!r}')
    return name


def read_entry(spec, base):
    name, sep, source = spec.partition('=')
    if not sep or not name or not source:
        raise FormatError(f'expected NAME=PATH, got {spec!r}')
    path = Path(source) if Path(source).is_absolute() else base / source
    if path.is_dir():
        return safe_name(name), DIRECTORY, 0o755, b''
    data = path.read_bytes()
    return safe_name(name), FILE, stat.S_IMODE(path.stat().st_mode) | 0o444, data


def check_descriptor(entries):
    names = {name for name, _, _, _ in entries}
    if 'initramfs.cpio' not in names and 'package' not in names:
        raise FormatError('a boot descriptor needs initramfs.cpio or package')
    if 'initramfs.cpio' in names and 'package' in names:
        raise FormatError('choose initramfs.cpio or package, not both')
    for name, _, _, data in entries:
        if name == 'package':
            text = data.decode('utf-8', 'replace')
            if (not text or text.startswith('/') or '..' in text.split('/') or
                    any(ord(c) < 32 or ord(c) > 126 for c in text)):
                raise FormatError('package is a relative path of printable ASCII')
            if len(data) >= PATH_LIMIT:
                raise FormatError(f'package path must be shorter than {PATH_LIMIT} bytes')
        if name == 'cmdline':
            words = data.split()
            if len(words) > ARG_LIMIT or any(len(w) >= ARG_SIZE for w in words) or len(data) >= CONFIG_LIMIT:
                raise FormatError('cmdline exceeds the kernel argument limits')


def command_pack(args):
    entries = [read_entry(spec, args.base) for spec in args.entries]
    if args.cmdline is not None:
        entries.append(('cmdline', FILE, 0o444, args.cmdline.encode()))
    if args.package is not None:
        entries.append(('package', FILE, 0o444, args.package.encode()))
    if args.kind == 'bdl':
        check_descriptor(entries)
    elif not any(name == 'initramfs.cpio' for name, _, _, _ in entries):
        raise FormatError('a kernel package needs an initramfs.cpio member')
    data = build(args.kind, entries)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(data)
    print(f'{args.output}  {len(data)} bytes, {len(entries)} members')


def command_list(args):
    kind, header, members = parse(args.archive)
    print(f'{args.archive}: {kind}, data at {header["data_offset"]}, {len(members)} members')
    for member in members:
        label = 'dir ' if member['type'] == DIRECTORY else 'file'
        print(f'  {label} {member["mode"]:04o} {len(member["data"]):9d}  {member["name"]}')


def command_unpack(args):
    _, _, members = parse(args.archive)
    selected = [m for m in members if args.member is None or m['name'] == args.member]
    if not selected:
        raise FormatError(f'no member named {args.member!r}')
    for member in selected:
        target = args.destination / safe_name(member['name'])
        if member['type'] == DIRECTORY:
            target.mkdir(parents=True, exist_ok=True)
        else:
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(member['data'])
            target.chmod(stat.S_IMODE(member['mode']))
        print(target)


def command_verify(args):
    kind, _, members = parse(args.archive)
    print(f'{args.archive}: {kind}, OK, {len(members)} members')


def command_selftest(args):
    with tempfile.TemporaryDirectory(dir=args.directory) as work:
        work = Path(work)
        payload = bytes(range(256)) * 97 + b'initramfs'
        entries = [('initramfs.cpio', FILE, 0o644, payload),
                   ('cmdline', FILE, 0o444, b'sf.quiet=1 /bin/sh')]
        image = work / 'sample.sfbdl'
        image.write_bytes(build('bdl', entries))
        kind, header, members = parse(image)
        assert kind == 'bdl' and members[0]['data'] == payload
        assert members[1]['data'] == b'sf.quiet=1 /bin/sh'
        # pack -> unpack round trip, byte for byte.
        out = work / 'out'
        command_unpack(argparse.Namespace(archive=image, destination=out, member=None))
        for name, _, _, data in entries:
            assert (out / name).read_bytes() == data, name
        # The same format carries a kernel package, including directories.
        package = work / 'sample.sfkg'
        package.write_bytes(build('kg', [('initramfs.cpio', FILE, 0o644, payload),
                                         ('modules', DIRECTORY, 0o755, b'')]))
        kind, _, members = parse(package)
        assert kind == 'kg' and members[1]['type'] == DIRECTORY
        # Corruption in a member or in the header is detected.
        for offset in (members[0]['offset'] + 3, 44):
            broken = bytearray(image.read_bytes())
            broken[offset] ^= 0xff
            image.write_bytes(broken)
            try:
                parse(image)
            except FormatError as error:
                assert 'CRC' in str(error), error
            else:
                raise AssertionError(f'corruption at {offset} was not detected')
            image.write_bytes(build('bdl', entries))
        # The descriptor validation rejects missing boot members.
        try:
            check_descriptor([('cmdline', FILE, 0o444, b'sf.quiet=1')])
        except FormatError:
            pass
        else:
            raise AssertionError('descriptor without a boot archive was accepted')
    print('selftest: OK')


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest='command', required=True)
    pack = sub.add_parser('pack', help='write a .sfbdl or .sfkg')
    pack.add_argument('kind', choices=sorted(MAGIC))
    pack.add_argument('output', type=Path)
    pack.add_argument('entries', nargs='*', metavar='NAME=PATH')
    pack.add_argument('--base', type=Path, default=Path('.'), help='base for relative entry paths')
    pack.add_argument('--cmdline', help='add a cmdline member with this text')
    pack.add_argument('--package', help='add a package member naming a .sfkg path on the boot volume')
    pack.set_defaults(run=command_pack)
    listing = sub.add_parser('list', help='show members')
    listing.add_argument('archive', type=Path)
    listing.set_defaults(run=command_list)
    unpack = sub.add_parser('unpack', help='extract members')
    unpack.add_argument('archive', type=Path)
    unpack.add_argument('destination', type=Path)
    unpack.add_argument('--member')
    unpack.set_defaults(run=command_unpack)
    verify = sub.add_parser('verify', help='check structure and CRCs')
    verify.add_argument('archive', type=Path)
    verify.set_defaults(run=command_verify)
    selftest = sub.add_parser('selftest', help='round-trip a synthetic package')
    selftest.add_argument('--directory', type=Path, default=Path(tempfile.gettempdir()))
    selftest.set_defaults(run=command_selftest)
    args = parser.parse_args()
    try:
        args.run(args)
    except (FormatError, OSError, UnicodeError) as error:
        sys.exit(f'sfpkg: {error}')


if __name__ == '__main__':
    main()
