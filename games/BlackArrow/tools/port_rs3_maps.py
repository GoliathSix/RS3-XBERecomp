"""Adds Rainbow Six 3's fourteen campaign maps to Black Arrow (Terrorist Hunt and Practice Mission, split screen too).

    python port_rs3_maps.py "Black Arrow.iso" "Rainbow Six 3.iso" <new folder>

Give your own disc images; they are only read. The folder gets Black Arrow's files with the maps added (about 3 GB):
use it as the game's assets folder, in place of the disc image. Nothing in this repository is game data.

How it works: the engine loads a map with no .lin from its plain packages, so a map needs its .rsm, the packages
Black Arrow does not have, and in xboxdynamic.umd its .ini, terrorist templates, sound packages and texts.
"""
import collections
import os
import re
import struct
import sys
import tempfile

from game_files import Disc, Reader, Umd, index, package, string

MAPS = ('Airport Alcatraz Alpines Garage Import_Export Island MeatPacking Mountain_Highway Office_Complex Oil_Refinery '
        'Oldcity Parade Penthouse Shipyard').split()
PACKAGES = 'Textures', 'StaticMeshes', 'Animations'
LANGUAGES = 'int', 'fra', 'deu', 'esp', 'ita'
# Packages both games have where only Rainbow Six 3's holds what a map uses: added under another name, and the maps
# pointed at it. (package: new name) for all of it, (package, group): new name for one group
COPIES = {'Airport_R3': 'airport_sm', 'Airport_M3': 'airport_t', 'Garage_M3': 'garage_t'}
WHOLE = {'Airport': {'Airport_SM': 'Airport_R3'}, 'Penthouse': {'Airport_SM': 'Airport_R3'}}
GROUPS = {'Airport': {('Airport_T', 'Mini_Map'): 'Airport_M3'}, 'Garage': {('Garage_T', 'Mini_Map'): 'Garage_M3'}}
SOUND_BANKS = range(305, 620)  # numbers to choose from for banks whose own number Black Arrow uses


def read(*path):
    with open(os.path.join(*path), 'rb') as f:
        return f.read()


def write(data, *path):
    path = os.path.join(*path)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'wb') as f:
        f.write(data)


def text(b):
    return (b.decode('utf-16'), True) if b[:2] == b'\xff\xfe' else (b.decode('latin1'), False)


def swap_gear(b):
    """Two things of Rainbow Six 3's that Black Arrow does not have."""
    b = re.sub(rb'(?i)R63rdWeapons\.SniperM82A1', b'R63rdWeapons.SniperPSG1', b)
    return re.sub(rb'(?i)R6Weapons\.R6GasMask\w*', b'R6Weapons.R6FlashBangGadget', b)


def map_settings(umd, r3):
    for m in MAPS:
        name = next(k for k in r3.names() if k.lower() == ('maps\\' + m + '.ini').lower())
        x = swap_gear(r3.get(name)).decode('latin1')
        x, n = re.subn(r'(?m)^(m_MapName=\w+)\r?\n', lambda q: q[1] + '\r\nm_UniqueAndSequentialID_SP=10\r\n', x, count=1)
        assert n == 1, m
        # the pictures must be ones Black Arrow's menu loads anyway, else MainMenu.lin goes out of step and it hangs
        x = re.sub(r'RS3Menus\.Briefing\.\w+', 'RS3Menus.Briefing.B_Agora', x)
        x = re.sub(r'RS3Menus\.Preview\.\w+', 'RS3Menus.Preview.P_Agora', x)
        umd.put('Maps\\' + m + '.ini', x.encode('latin1'))
    for name in r3.names():
        if name.lower().endswith('.tpt') and name not in umd:
            umd.put(name, swap_gear(r3.get(name)))


def bank_numbers(b):
    """Of a sound package: where its sounds keep their bank's number, and which."""
    at = [e[5] + 4 for e in package(b).exports if e[4] == 6]
    return at, {struct.unpack_from('<H', b, a)[0] for a in at}


def records(z):
    """Of a bank file: where its two kinds of records are, 0x64 and 0x8C bytes each."""
    h = struct.unpack_from('<7I', z, 0)
    a, b = range(0x1C, 0x1C + h[1] * 0x64, 0x64), 0x1C + h[1] * 0x64
    return a, range(b, b + h[2] * 0x8C, 0x8C)


def sounds(umd, r3, folder, r3_folder):
    ours = {n.lower() for n in umd.names()}
    used = set()
    for n in umd.names():
        if n.lower().endswith('.uax'):
            used |= bank_numbers(umd.get(n))[1]
    add = [n for n in r3.names() if n.lower().endswith('.uax') and n.lower() not in ours]
    own = {}  # package: its bank's number
    for n in add:
        for i in bank_numbers(r3.get(n))[1]:
            own[n] = i
    new, taken = {}, set(used)
    for n, i in own.items():
        if i not in taken:
            new[n] = i
            taken.add(i)
    free = iter(i for i in SOUND_BANKS if i not in taken and i not in own.values())
    for n in own:
        if n not in new:
            new[n] = next(free)
    assert len(set(new.values())) == len(new) and not set(new.values()) & used

    there = {}  # what Black Arrow has under Sounds, lower case path: path
    for r, _, names in os.walk(os.path.join(folder, 'Sounds')):
        for f in names:
            p = os.path.relpath(os.path.join(r, f), folder)
            there[p.lower()] = p
    files = collections.defaultdict(list)  # Rainbow Six 3's, by name: (folder, name)
    for r, _, names in os.walk(os.path.join(r3_folder, 'Sounds')):
        for f in names:
            files[f.lower()].append((os.path.relpath(r, r3_folder), f))

    for every in files.values():
        for rel, f in every:
            if f.lower().endswith(('.ss2', '.ls2')) and os.path.join(rel, f).lower() not in there:
                write(read(r3_folder, rel, f), folder, rel, f)
    renamed = set()
    for n in add:
        b = bytearray(r3.get(n))
        if n in new:
            for a in bank_numbers(bytes(b))[0]:
                struct.pack_into('<H', b, a, new[n])
        umd.put(n, bytes(b))
        for rel, f in files.get(n.split('\\')[-1][:-4].lower() + '.sb2', []):
            assert os.path.join(rel, f).lower() not in there, f
            z = bytearray(read(r3_folder, rel, f))
            first, second = records(z)
            if n in new and new[n] != own[n]:
                assert struct.unpack_from('<H', z, 0x1E)[0] == own[n] and second.stop <= len(z), f
                for o in range(0x1C, second.stop - 3, 4):
                    low, high = struct.unpack_from('<HH', z, o)
                    if high == own[n] and low < 0x800:
                        struct.pack_into('<H', z, o + 2, new[n])
                assert all(struct.unpack_from('<H', z, o + 2)[0] != own[n] for part in (first, second) for o in part), f
            # Streams both games have, with other contents: Rainbow Six 3's goes in as <name>3, for its own banks. The
            # game's own file must stay, its music and voices are in it
            for o in second:
                for m in re.finditer(rb'(?i)([\w ]+)\.([SL]S2)\0', bytes(z[o:o + 0x8C])):
                    if m.start() < 0x5C:
                        continue
                    stream = m[0][:-1].decode()
                    at = [(r, x) for r, x in files.get(stream.lower(), []) if r == rel or x.lower().endswith('.ss2')]
                    if not at or os.path.join(*at[0]).lower() not in there:
                        continue
                    r, x = at[0]
                    if read(r3_folder, r, x) == read(folder, there[os.path.join(r, x).lower()]):
                        continue
                    stem, kind = x.rsplit('.', 1)
                    other = stem[:-1] + '3.' + kind
                    z[o + m.start():o + m.start() + len(other)] = other.encode()
                    if other not in renamed:
                        renamed.add(other)
                    if not os.path.exists(os.path.join(folder, r, other)):
                        write(read(r3_folder, r, x), folder, r, other)
            write(z, folder, rel, f)


def retarget(b, whole, groups):
    """The package with some of its imports taken from other packages. Its name and import tables go to the end."""
    r = Reader(b, 12)
    nn, no, ne, eo, ni, io = [r.u32() for _ in range(6)]
    r.o = no
    names = [(r.string(), r.u32()) for _ in range(nn)]
    r.o = io
    imports = [[r.index(), r.index(), r.i32(), r.index()] for _ in range(ni)]

    def is_(i, name):
        return names[imports[i][3]][0].lower() == name.lower()

    flags = names[next(x[3] for x in imports if x[2] == 0)][1]
    for name, new in whole.items():
        for i in [i for i in range(ni) if imports[i][2] == 0 and is_(i, name)]:
            names.append((new, flags))
            imports[i][3] = len(names) - 1
    for (name, group), new in groups.items():
        for j in [i for i in range(ni) if imports[i][2] == 0 and is_(i, name)]:
            inside = [i for i in range(ni) if imports[i][2] == -j - 1 and is_(i, group)]
            if inside:
                names.append((new, flags))
                imports.append([imports[j][0], imports[j][1], 0, len(names) - 1])
                for i in inside:
                    imports[i][2] = -len(imports)
    out = bytearray(b)
    names_at = len(out)
    for name, f in names:
        out += string(name) + struct.pack('<I', f)
    imports_at = len(out)
    for a, c, outer, n in imports:
        out += index(a) + index(c) + struct.pack('<i', outer) + index(n)
    struct.pack_into('<6I', out, 12, len(names), names_at, ne, eo, len(imports), imports_at)
    return bytes(out)


def packages(umd, folder, r3_folder):
    def on_disk(root):
        return {f.rsplit('.', 1)[0].lower(): (d, f) for d in PACKAGES for f in os.listdir(os.path.join(root, d))}

    r3 = on_disk(r3_folder)
    ours = set(on_disk(folder)) | {n.split('\\')[-1].rsplit('.', 1)[0].lower() for n in umd.names()
                                   if umd.get(n)[:4] == bytes.fromhex('c1832a9e')}
    need = set()

    def look(b):
        for _, kind, outer, name in package(b).imports:
            n = name.lower()
            if outer == 0 and kind == 'Package' and n in r3 and n not in ours and n not in need:
                need.add(n)
                look(read(r3_folder, *r3[n]))

    for m in MAPS:
        b = read(r3_folder, 'Maps', m + '.rsm')
        look(b)
        if m in WHOLE or m in GROUPS:
            b = retarget(b, WHOLE.get(m, {}), GROUPS.get(m, {}))
        write(b, folder, 'Maps', m + '.rsm')
        if os.path.exists(os.path.join(r3_folder, 'Maps', m + '.xbx')):
            write(read(r3_folder, 'Maps', m + '.xbx'), folder, 'Maps', m + '.xbx')
    for new, old in COPIES.items():
        d, f = r3[old]
        look(read(r3_folder, d, f))
        write(read(r3_folder, d, f), folder, d, new + '.' + f.rsplit('.', 1)[1])
    for n in need:
        write(read(r3_folder, *r3[n]), folder, *r3[n])
    return len(need)


def texts(umd, r3):
    for language in LANGUAGES:
        name = 'System\\R6Mission.' + language
        theirs, _ = text(r3.get(name))
        ours, wide = text(umd.get(name))
        ours = ours.rstrip('\0\r\n') + '\r\n\r\n'
        for m in MAPS:
            found = re.findall(r'(?msi)^\[%s(?: [^\]]*)?\][^\n]*\n.*?(?=^\[|\Z)' % re.escape(m), theirs)
            assert found or language != 'int', m
            ours += ''.join(x.rstrip('\0\r\n ') + '\r\n\r\n' for x in found)
        umd.put(name, b'\xff\xfe' + ours.encode('utf-16le') if wide else ours.encode('latin1'))


def main():
    if len(sys.argv) != 4:
        raise SystemExit(__doc__)
    ba, r3_disc, folder = Disc(sys.argv[1]), Disc(sys.argv[2]), sys.argv[3]
    if os.path.exists(folder) and os.listdir(folder):
        raise SystemExit('%s is not empty: give a new folder' % folder)
    if any(n.lower() == 'maps/garage.rsm' for n in ba.files) or not any(n.lower() == 'maps/garage.rsm' for n in r3_disc.files):
        raise SystemExit('Give the Black Arrow image first, then the Rainbow Six 3 one')
    os.makedirs(folder, exist_ok=True)
    print('Black Arrow\'s files ...')
    ba.extract(folder)
    with tempfile.TemporaryDirectory(dir=os.path.dirname(os.path.abspath(folder))) as tmp:
        print('Rainbow Six 3\'s maps and sounds ...')
        r3_disc.extract(tmp, ('.rsm', '.xbx', '.utx', '.usx', '.ukx', '.sb2', '.ss2', '.lb2', '.ls2'))
        dynamic = os.path.join(folder, ba.find('System/xboxdynamic.umd'))
        umd, r3 = Umd(read(dynamic)), Umd(r3_disc.read(r3_disc.find('System/xboxdynamic.umd')))
        print('adding ...')
        ours = Umd(umd.data())  # as it was, for what Black Arrow has itself
        map_settings(umd, r3)
        sounds(umd, r3, folder, tmp)
        n = packages(ours, folder, tmp)
        texts(umd, r3)
        write(umd.data(), dynamic)
    print('done: %d maps and %d packages added to %s' % (len(MAPS), n, folder))


if __name__ == '__main__':
    main()
