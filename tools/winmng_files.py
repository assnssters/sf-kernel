"""Exercise WinMNG's file manager on the two boots of a disposable SFOS volume."""
import hashlib
import io
import json
import tarfile
import time
from urllib.parse import urlencode
from urllib.request import Request
import zipfile


ROOT = r'C:\SfFiles'
SOURCE = ROOT + r'\Bản gốc'
COPY = ROOT + r'\copy'
SAVED = 'Đã lưu 🌏.txt'
TEXT = 'Việt Nam 🌏\n'
PAYLOAD = hashlib.shake_256(b'SF WinMNG file transfer').digest(256 * 1024 + 4)


def files(browser, base, reboot):
    with browser.open(base+'/file_manager', timeout=20) as response:
        html = response.read()
        if response.url != base+'/file_manager' or b'File Manager' not in html or b'</html>' not in html:
            raise RuntimeError('Incomplete WinMNG file manager page')
        print(f'File Manager HTTP {response.status}, {len(html)} bytes', flush=True)

    def api(op, **fields):
        body = None
        headers = {'Origin': base}
        if op == 'upload':
            headers['Content-Type'] = 'multipart/form-data; boundary=SFWinMNG'
            body = (b'--SFWinMNG\r\nContent-Disposition: form-data; name="path"\r\n\r\n' + SOURCE.encode() +
                    b'\r\n--SFWinMNG\r\nContent-Disposition: form-data; name="files"; filename="sample.bin"\r\n'
                    b'Content-Type: application/octet-stream\r\n\r\n' + PAYLOAD + b'\r\n--SFWinMNG--\r\n')
        elif fields:
            headers['Content-Type'] = 'application/json'
            body = json.dumps(fields).encode()
        request = Request(base+'/api/files/'+op, body, headers)
        with browser.open(request, timeout=25) as response:
            result = json.load(response)
        if 'error' in result or result.get('status', 'ok') != ('started' if op == 'archive/start' else 'ok'):
            raise RuntimeError(f'{op} failed: {result}')
        return result

    def listing(path):
        items = api('list', path=path)['items']
        entries = {item['name']: item for item in items}
        if len(entries) != len(items):
            raise RuntimeError(f'Duplicate directory entry in {path}')
        return entries

    def check_text(path):
        result = api('read', path=path)
        if result['content'] != TEXT or result['size'] != len(TEXT.encode()):
            raise RuntimeError(f'Wrong UTF-8 contents at {path}')

    def download(path, headers=None):
        url = base+'/api/files/download?'+urlencode({'path': path})
        with browser.open(Request(url, headers=headers or {}), timeout=25) as response:
            if headers:
                if (response.status != 206 or response.headers.get('Content-Range') !=
                        f'bytes 65529-131079/{len(PAYLOAD)}'):
                    raise RuntimeError('Missing partial download or wrong byte range')
            elif response.status != 200:
                raise RuntimeError(f'Download failed for {path}')
            return response.read()

    def archive(mode, fmt, source, dest):
        task = api('archive/start', mode=mode, format=fmt, sources=[source], dest_dir=dest, archive_name='test')
        if not task['free_bytes'] or not task['needed_bytes']:
            raise RuntimeError(f'Missing space estimate for {mode} {fmt}')
        deadline = time.monotonic()+30
        while True:
            transfer = api('transfers')[task['task_id']]
            if transfer['done']:
                break
            if time.monotonic() >= deadline:
                raise RuntimeError(f'Timeout during {mode} {fmt}: {transfer}')
            time.sleep(.1)
        if transfer['error'] or transfer['pct'] != 100 or transfer['type'] != mode:
            raise RuntimeError(f'Failed {mode} {fmt}: {transfer}')
        api('transfers/clear', task_ids=[task['task_id']])
        if task['task_id'] in api('transfers'):
            raise RuntimeError('Completed transfer was not cleared')

    drives = api('drives')
    disk = next(d for d in drives['drives'] if d['path'] == 'C:\\')
    if drives['default_path'] != 'C:\\' or drives['path_separator'] != '\\' or not 0 < disk['free'] < disk['total']:
        raise RuntimeError(f'Unexpected drives: {drives}')
    if (not {'Windows', 'Users', 'Apps', 'Program Files'} <= listing('C:\\').keys() or
            not listing(r'C:\Apps')['winmng.exe']['is_file'] or
            not listing(r'C:\Windows\System32')['kernel32.dll']['is_file'] or
            not listing(r'C:\Users\root')['.winmng']['is_dir']):
        raise RuntimeError('Missing SFOS drive, system files, application or profile')
    if not reboot:
        api('create', path='C:\\', name='SfFiles', kind='directory')
        api('create', path=ROOT, name='Bản gốc', kind='directory')
        api('create', path=ROOT, name='copy', kind='directory')
        name = 'Thử 🌏.txt'
        path = SOURCE + '\\' + name
        api('create', path=SOURCE, name=name, kind='file')
        api('write', path=path, content=TEXT)
        check_text(path)
        picked = api('pick', path=path, mode='file')
        matches = api('search', path=SOURCE, keyword='thử')['items']
        if picked['path'] != path or picked['isDirectory'] or [m['name'] for m in matches] != [name]:
            raise RuntimeError('Unicode file picker or search failed')
        if api('rename', old_path=path, new_name=SAVED)['new_path'] != SOURCE+'\\'+SAVED:
            raise RuntimeError('Unexpected path after rename')
        if api('upload')['uploaded'] != ['sample.bin']:
            raise RuntimeError('Missing upload')
        api('paste', sources=[SOURCE], dest=COPY, action='copy')
        api('paste', sources=[SOURCE+'\\'+SAVED], dest=ROOT, action='cut')
        if listing(SOURCE).keys() != {'sample.bin'}:
            raise RuntimeError('Move left unexpected files in source')
        api('delete', paths=[SOURCE])

    if listing(ROOT).keys() != {SAVED, 'copy'}:
        raise RuntimeError('Unexpected file manager test directory')
    check_text(ROOT+'\\'+SAVED)
    copied = COPY + r'\Bản gốc'
    check_text(copied+'\\'+SAVED)
    props = api('properties', path=COPY)['properties']
    if not props['is_dir'] or props['size'] != len(PAYLOAD)+len(TEXT.encode()):
        raise RuntimeError(f'Wrong recursive directory size: {props}')
    if props['disk']['total'] != disk['total'] or not 0 < props['disk']['free'] < disk['total']:
        raise RuntimeError(f'Wrong volume in Properties: {props}')
    print(f"Properties: {props['size']} bytes, {props['disk']['free']} free of {disk['total']}", flush=True)
    binary = copied+r'\sample.bin'
    if download(binary) != PAYLOAD or download(binary, {'Range': 'bytes=65529-131079'}) != PAYLOAD[65529:131080]:
        raise RuntimeError('Binary download mismatch')
    print(f'WinMNG {"after reboot" if reboot else "console"} verified Unicode text, nested copy, move, '
          f'{len(PAYLOAD)} binary bytes and HTTP 206 byte range', flush=True)
    caps = api('archive/capabilities')
    for fmt, extension in [('zip', 'zip'), ('tar', 'tar'), ('gztar', 'tar.gz')]:
        if fmt not in caps['compress_formats'] or extension not in caps['extract_formats']:
            raise RuntimeError(f'Missing archive support for {extension}')
        archive('compress', fmt, copied, ROOT)
        path = ROOT+r'\test.'+extension
        buf = io.BytesIO(download(path))
        if fmt == 'zip':
            with zipfile.ZipFile(buf) as z:
                contents = {f.filename: z.read(f) for f in z.infolist() if not f.is_dir()}
        else:
            with tarfile.open(fileobj=buf, mode='r:gz' if fmt == 'gztar' else 'r:') as t:
                contents = {f.name: t.extractfile(f).read() for f in t if f.isfile()}
        if contents != {'Bản gốc/'+SAVED: TEXT.encode(), 'Bản gốc/sample.bin': PAYLOAD}:
            raise RuntimeError(f'Archive content mismatch for {extension}: {contents.keys()}')
        archive('extract', fmt, path, ROOT)
        check_text(SOURCE+'\\'+SAVED)
        if download(SOURCE+r'\sample.bin') != PAYLOAD:
            raise RuntimeError(f'Extraction mismatch for {extension}')
        api('delete', paths=[SOURCE, path])
        print(f'WinMNG {extension} verified by host and guest, transfer queue cleared', flush=True)
    if reboot:
        api('delete', paths=[ROOT])
        if 'SfFiles' in listing('C:\\'):
            raise RuntimeError('WinMNG left the directory after recursive delete')
        print('WinMNG recursive directory deletion verified', flush=True)
