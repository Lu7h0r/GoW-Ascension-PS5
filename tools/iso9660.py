#!/usr/bin/env python3
"""Minimal ISO 9660 reader for decrypted PS3 disc images.

  iso9660.py list <iso> [prefix]           every file: lba, size, extents, path
  iso9660.py extract <iso> <out_dir> <path>...   copy files out (path = /PS3_GAME/USRDIR/EBOOT.BIN)
  iso9660.py extract-all <iso> <out_dir> [prefix]

Prefers the Joliet tree (full-length names) and falls back to the primary one.
Multi-extent files (PS3 archives over 4 GiB) are joined in directory order.
"""
import os
import struct
import sys

SECTOR = 2048


class Iso:
    def __init__(self, path):
        self.path = path
        self.f = open(path, 'rb')
        self.size = os.path.getsize(path)
        self.joliet = False
        root = None
        for n in range(16, 32):
            d = self.read(n, 1)
            t = d[0]
            if d[1:6] != b'CD001':
                break
            if t == 1 and root is None:
                root = d[156:190]
            elif t == 2 and d[88:91] in (b'%/@', b'%/C', b'%/E'):
                root = d[156:190]
                self.joliet = True
            elif t == 255:
                break
        if root is None:
            raise SystemExit('no ISO 9660 volume descriptor')
        self.root = root

    def read(self, lba, count):
        self.f.seek(lba * SECTOR)
        return self.f.read(count * SECTOR)

    def name(self, raw):
        if raw in (b'\x00', b'\x01'):
            return None
        if self.joliet:
            s = raw.decode('utf-16-be', 'replace')
        else:
            s = raw.decode('latin-1')
        if ';' in s:
            s = s.split(';')[0]
        if s.endswith('.') and not self.joliet:
            s = s[:-1]
        return s

    def walk(self, rec=None, base=''):
        """Yields (path, is_dir, [(lba, size), ...])."""
        if rec is None:
            rec = self.root
        lba, size = struct.unpack_from('<I', rec, 2)[0], struct.unpack_from('<I', rec, 10)[0]
        data = self.read(lba, (size + SECTOR - 1) // SECTOR)
        pos = 0
        pending = None  # multi-extent file being joined
        while pos < size:
            ln = data[pos]
            if ln == 0:
                pos = (pos // SECTOR + 1) * SECTOR
                continue
            r = data[pos:pos + ln]
            pos += ln
            flags = r[25]
            nm = self.name(r[33:33 + r[32]])
            if nm is None:
                continue
            ext = (struct.unpack_from('<I', r, 2)[0], struct.unpack_from('<I', r, 10)[0])
            path = base + '/' + nm
            if flags & 2:
                yield path, True, [ext]
                yield from self.walk(r, path)
                continue
            if pending and pending[0] == path:
                pending[1].append(ext)
            else:
                if pending:
                    yield pending[0], False, pending[1]
                pending = (path, [ext])
            if not (flags & 0x80):
                yield pending[0], False, pending[1]
                pending = None
        if pending:
            yield pending[0], False, pending[1]

    def copy(self, extents, out):
        with open(out, 'wb') as o:
            for lba, size in extents:
                self.f.seek(lba * SECTOR)
                left = size
                while left:
                    chunk = self.f.read(min(left, 16 << 20))
                    if not chunk:
                        raise IOError('short read at lba %d (image incomplete?)' % lba)
                    o.write(chunk)
                    left -= len(chunk)


def main():
    if len(sys.argv) < 3:
        print(__doc__)
        return 2
    cmd, iso = sys.argv[1], Iso(sys.argv[2])
    if cmd == 'list':
        prefix = sys.argv[3] if len(sys.argv) > 3 else ''
        total = 0
        for path, is_dir, ext in iso.walk():
            if is_dir or not path.startswith(prefix):
                continue
            sz = sum(e[1] for e in ext)
            total += sz
            end = (ext[-1][0] * SECTOR + ext[-1][1])
            mark = '' if end <= iso.size else '  (past the image end)'
            print('%9d %12d %d %s%s' % (ext[0][0], sz, len(ext), path, mark))
        print('total %d bytes, joliet=%s' % (total, iso.joliet), file=sys.stderr)
    elif cmd in ('extract', 'extract-all'):
        out_dir = sys.argv[3]
        want = set(sys.argv[4:]) if cmd == 'extract' else None
        prefix = sys.argv[4] if cmd == 'extract-all' and len(sys.argv) > 4 else ''
        for path, is_dir, ext in iso.walk():
            if is_dir:
                continue
            if want is not None and path not in want:
                continue
            if want is None and not path.startswith(prefix):
                continue
            out = os.path.join(out_dir, path.lstrip('/'))
            os.makedirs(os.path.dirname(out), exist_ok=True)
            iso.copy(ext, out)
            print('%12d %s' % (sum(e[1] for e in ext), path))
    else:
        print(__doc__)
        return 2
    return 0


if __name__ == '__main__':
    sys.exit(main())
