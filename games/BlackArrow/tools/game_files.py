"""The games' file formats, read only: Xbox disc images, Unreal packages, xboxdynamic.umd and the .lin files."""
import os
import re
import struct
import zlib

PACKAGE = bytes.fromhex('c1832a9e')


# ---- disc images

class Disc:
    def __init__(self, path):
        self.f = open(path, 'rb')
        for base in (0, 0x18300000, 0xFD90000, 0x2080000):
            self.f.seek(base + 0x10000)
            if self.f.read(20) == b'MICROSOFT*XBOX*MEDIA':
                break
        else:
            raise SystemExit('%s is not an Xbox disc image' % path)
        self.base, self.files = base, {}  # path from the root, / between the parts: (offset, size)
        self._walk(*struct.unpack('<II', self.f.read(8)), '')

    def _walk(self, sector, size, path):
        self.f.seek(self.base + sector * 2048)
        d, todo, seen = self.f.read(size), [0], set()
        while todo:
            o = todo.pop()
            if o in seen or o * 4 + 14 > size:
                continue
            seen.add(o)
            left, right, start, length, attr, n = struct.unpack_from('<HHIIBB', d, o * 4)
            if left == 0xFFFF:
                continue
            name = d[o * 4 + 14:o * 4 + 14 + n].decode('latin1')
            todo += [x for x in (left, right) if x]
            if name in ('.', '..') or any(c in name for c in '/\\:'):
                continue
            if attr & 16:
                if length:
                    self._walk(start, length, path + name + '/')
            else:
                self.files[path + name] = (self.base + start * 2048, length)

    def find(self, path):
        return next(n for n in self.files if n.lower() == path.lower())

    def read(self, name):
        at, size = self.files[name]
        self.f.seek(at)
        return self.f.read(size)

    def extract(self, folder, ends=('',)):
        for name in sorted(self.files, key=lambda n: self.files[n][0]):
            if name.lower().endswith(tuple(ends)):
                to = os.path.join(folder, name)
                os.makedirs(os.path.dirname(to), exist_ok=True)
                at, left = self.files[name]
                self.f.seek(at)
                with open(to, 'wb') as out:
                    while left:
                        part = self.f.read(min(left, 1 << 22))
                        if not part:
                            raise SystemExit('the disc image ends early, in ' + name)
                        out.write(part)
                        left -= len(part)


# ---- Unreal's compact index, one byte to five: sign, "more", six bits, then "more" and seven bits each

class Reader:
    def __init__(self, b, o=0):
        self.b, self.o = b, o

    def u32(self):
        self.o += 4
        return struct.unpack_from('<I', self.b, self.o - 4)[0]

    def i32(self):
        self.o += 4
        return struct.unpack_from('<i', self.b, self.o - 4)[0]

    def u8(self):
        self.o += 1
        return self.b[self.o - 1]

    def index(self):
        first = self.u8()
        v, shift = first & 63, 6
        more = first & 64
        while more:
            c = self.u8()
            v |= (c & 127) << shift
            shift += 7
            more = c & 128 and shift < 40
        return -v if first & 128 else v

    def string(self):
        n = self.index()
        if not 0 < n < 2000 or self.b[self.o + n - 1]:
            raise ValueError('not a string')
        self.o += n
        return self.b[self.o - n:self.o - 1].decode('latin1')


def index(v):
    a = abs(v)
    out = bytearray([(a & 63) | (128 if v < 0 else 0) | (64 if a > 63 else 0)])
    a >>= 6
    while a:
        out.append((a & 127) | (128 if a > 127 else 0))
        a >>= 7
    return bytes(out)


def string(s):
    b = s.encode('latin1') + b'\0'
    return index(len(b)) + b


# ---- packages. imports: (class package, class, outer, name); exports: (class, super, outer, name, size, offset)

class Package:
    def _tables(self, r, names, exports, imports):
        nn, ne, ni = self.counts
        names(r)
        self.names = []
        for _ in range(nn):
            self.names.append(r.string())
            r.u32()
        N = self.names
        self.imports, self.exports = [], []

        def read_imports():
            for _ in range(ni):
                a, c, outer, n = r.index(), r.index(), r.i32(), r.index()
                self.imports.append((N[a], N[c], outer, N[n]))

        def read_exports():
            for _ in range(ne):
                c, s, outer, n, _flags, size = r.index(), r.index(), r.i32(), r.index(), r.u32(), r.index()
                self.exports.append((c, s, outer, N[n], size, r.index() if size else 0))

        imports(r), read_imports(), exports(r), read_exports()

    def name(self, i):
        if i == 0:
            return ''
        x = self.imports[-i - 1] if i < 0 else self.exports[i - 1]
        outer = self.name(x[2])
        return (outer + '.' if outer else '') + x[3]

    def export(self, full):
        found = [i + 1 for i in range(len(self.exports)) if self.name(i + 1) == full]
        if len(found) != 1:
            raise SystemExit('%s: %d of them, not the known game files' % (full, len(found)))
        return found[0]


def package(b):
    """A package file: its tables are found by their offsets."""
    p, r = Package(), Reader(b, 12)
    nn, no, ne, eo, ni, io = [r.u32() for _ in range(6)]
    p.counts = nn, ne, ni
    p._tables(r, lambda r: setattr(r, 'o', no), lambda r: setattr(r, 'o', eo), lambda r: setattr(r, 'o', io))
    return p


def package_in_lin(b, at):
    """A package inside a .lin: the parts follow each other in the order the game reads them."""
    p, r = Package(), Reader(b, at + 12)
    nn, no, ne, _eo, ni, _io = [r.u32() for _ in range(6)]
    p.counts = nn, ne, ni
    r.o += 16
    for _ in range(r.u32()):
        r.u32(), r.u32()
    if no == 0x44:
        r.u32()
    p._tables(r, lambda r: None, lambda r: None, lambda r: None)
    return p


# ---- xboxdynamic.umd: files one after the other, their table, a footer

UMD = 0x9FE3C5A3


class Umd:
    def __init__(self, d):
        magic, table, size, self.version, self.crc = struct.unpack('<5I', d[-20:])
        if magic != UMD or size != len(d):
            raise SystemExit('not a umd')
        self.body, self.list, r = bytearray(d[:table]), [], Reader(d, table)  # list: [name, offset, size, flags]
        for _ in range(r.index()):
            self.list.append([r.string(), r.u32(), r.u32(), r.u32()])
        self.at = {e[0].lower(): e for e in self.list}

    def __contains__(self, name):
        return name.lower() in self.at

    def names(self):
        return [e[0] for e in self.list]

    def get(self, name):
        _, at, size, _ = self.at[name.lower()]
        return bytes(self.body[at:at + size])

    def put(self, name, data):
        self._pad()
        e = self.at.get(name.lower())
        if e is None:
            e = self.at[name.lower()] = [name, 0, 0, 0]
            self.list.append(e)
        e[1:3] = len(self.body), len(data)
        self.body += data

    def _pad(self):
        self.body += bytes(-len(self.body) % 16)

    def data(self):
        self._pad()
        out = bytes(self.body) + index(len(self.list))
        out += b''.join(string(n) + struct.pack('<III', *rest) for n, *rest in self.list)
        return out + struct.pack('<5I', UMD, len(self.body), len(out) + 20, self.version, self.crc)


# ---- .lin: zlib chunks, each with its two sizes

class Lin:
    def __init__(self, raw):
        self.chunks, o = [], 0
        while o < len(raw):
            size, packed = struct.unpack_from('<II', raw, o)
            self.chunks.append((raw[o:o + 8 + packed], zlib.decompress(raw[o + 8:o + 8 + packed])))
            o += 8 + packed
        self.data = b''.join(x for _, x in self.chunks)

    def packages(self):
        for m in re.finditer(re.escape(PACKAGE), self.data):
            try:
                yield m.start(), package_in_lin(self.data, m.start())
            except (ValueError, IndexError, struct.error):
                pass

    def packed(self, data):
        """data, the same length as before, in the same chunks: those that did not change stay as they are."""
        assert len(data) == len(self.data)
        out, o = b'', 0
        for raw, was in self.chunks:
            now = data[o:o + len(was)]
            o += len(was)
            if now != was:
                z = min((zlib.compress(now, level) for level in range(1, 10)), key=len)
                raw = struct.pack('<II', len(now), len(z)) + z
            out += raw
        return out
