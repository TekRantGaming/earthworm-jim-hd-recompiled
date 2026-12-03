"""Checks a shipped Windows exe the way ordinary release software looks (playbook chapter 10):
a valid PE checksum, Control Flow Guard, CET, a CodeView debug record, no 64 KB window above entropy 7.2,
and its imports. Exits 1 when a check fails.

    python tools/check_exe.py <file.exe> [...]
"""
import math
import sys

import pefile

pefile.MAX_SYMBOL_EXPORT_COUNT = 100000


def entropy(data):
    if not data:
        return 0.0
    counts = [0] * 256
    for b in data:
        counts[b] += 1
    n = len(data)
    return -sum(c / n * math.log2(c / n) for c in counts if c)


def check(path, max_window=7.2):
    ok = True
    raw = open(path, 'rb').read()
    pe = pefile.PE(data=raw)
    dll = pe.OPTIONAL_HEADER.DllCharacteristics
    checksum_ok = pe.OPTIONAL_HEADER.CheckSum != 0 and pe.OPTIONAL_HEADER.CheckSum == pe.generate_checksum()
    guard_cf = bool(dll & 0x4000)
    cet = False
    for d in getattr(pe, 'DIRECTORY_ENTRY_DEBUG', []):
        if d.struct.Type == 20:  # EX_DLLCHARACTERISTICS
            cet = True
    codeview = any(d.struct.Type == 2 for d in getattr(pe, 'DIRECTORY_ENTRY_DEBUG', []))
    windows = [entropy(raw[i:i + 65536]) for i in range(0, len(raw), 65536)]
    worst = max(windows) if windows else 0.0
    imports = sorted(e.dll.decode().lower() for e in getattr(pe, 'DIRECTORY_ENTRY_IMPORT', []))
    print(f'{path}')
    print(f'  size {len(raw):,} bytes, whole-file entropy {entropy(raw):.2f}, worst 64 KB window {worst:.2f}')
    for name, good in (('checksum valid', checksum_ok), ('GUARD_CF', guard_cf), ('CET compatible', cet),
                       ('CodeView record', codeview), (f'no window above {max_window}', worst <= max_window)):
        print(f'  {"ok  " if good else "FAIL"} {name}')
        ok &= good
    print('  imports: ' + ', '.join(imports))
    return ok


if __name__ == '__main__':
    results = [check(p) for p in sys.argv[1:]]
    sys.exit(0 if all(results) else 1)
