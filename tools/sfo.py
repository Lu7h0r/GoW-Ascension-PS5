#!/usr/bin/env python3
"""Print a PS3 PARAM.SFO's entries: sfo.py <PARAM.SFO>..."""
import struct
import sys


def read_sfo(path):
    d = open(path, 'rb').read()
    _magic, _ver, key_table, data_table, count = struct.unpack_from('<4sIIII', d, 0)
    out = {}
    for i in range(count):
        key_off, fmt, length, _max, data_off = struct.unpack_from('<HHIII', d, 20 + i * 16)
        key = d[key_table + key_off:d.index(b'\0', key_table + key_off)].decode()
        value = d[data_table + data_off:data_table + data_off + length]
        if fmt == 0x404:
            out[key] = struct.unpack('<I', value)[0]
        else:
            out[key] = value.rstrip(b'\0').decode('utf-8', 'replace')
    return out


if __name__ == '__main__':
    sys.stdout.reconfigure(encoding='utf-8')
    for p in sys.argv[1:]:
        print(p)
        for k, v in read_sfo(p).items():
            if isinstance(v, str) and len(v) > 80:
                v = v[:77] + '...'
            print('  %-16s %r' % (k, v))
