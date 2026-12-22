"""Two changes to Black Arrow's own scripts, for split screen:

  - a dead player watches the living one from behind, instead of staying where they fell
    (PlayerController.PlayerCalcView; the camera of the dead with three and four players needs this one)
  - each player sees their own weapon in first person (R6PlayerController.ShowWeapon hides it in split screen)

    python patch_split_scripts.py "Black Arrow.iso" <the folder of BlackArrow.exe>
    python patch_split_scripts.py <Common.lin> <the folder of BlackArrow.exe>

Your own copy of the game is read, and the changed System\\Common.lin written to overrides\\System beside the
executable, which the port reads in place of the disc's. The game also keeps a copy on its hard disk (hdd\\Z\\system):
where there is one it is replaced too, as the two must match. Close the game first. To undo it, delete
overrides\\System\\Common.lin and hdd\\Z\\system\\Common.lin.
"""
import os
import struct
import sys

from game_files import Disc, Lin, Reader, index

NOTHING, TRUE, NONE = b'\x0b', b'\x27', b'\x2a'


# A script's code as a list of parts: bytes (the same in the file and in memory), ('r', i) an object and ('n', i) a
# name, each a compact index in the file and four bytes in memory, ('l', x) a place and ('j', x) a jump to it. Jumps
# and sizes count bytes in memory.

def size(code):
    return sum(len(a) if isinstance(a, bytes) else {'r': 4, 'n': 4, 'j': 2, 'l': 0}[a[0]] for a in code)


def assemble(code):
    places, at, out = {}, 0, b''
    for a in code:
        if a[0] == 'l':
            places[a[1]] = at
        at += size([a])
    for a in code:
        if isinstance(a, bytes):
            out += a
        elif a[0] in 'rn':
            out += index(a[1])
        elif a[0] == 'j':
            out += struct.pack('<H', places[a[1]])
    return out, at


class Disassembler:
    """For the tokens PlayerCalcView uses."""

    def __init__(self, b, o):
        self.r, self.at, self.jumps = Reader(b, o), 0, set()

    def raw(self, n):
        self.r.o += n
        self.at += n
        return self.r.b[self.r.o - n:self.r.o]

    def ref(self, kind='r'):
        self.at += 4
        return kind, self.r.index()

    def jump(self):
        to = struct.unpack('<H', self.raw(2))[0]
        self.jumps.add(to)
        return 'j', to

    def expression(self):
        t = self.raw(1)
        k = t[0]
        if k in (0x00, 0x01, 0x02):
            return [t, self.ref()]
        if k in (0x04, 0x2D):
            return [t] + self.expression()
        if k in (0x0F, 0x10, 0x14):
            return [t] + self.expression() + self.expression()
        if k in (0x2E, 0x36):
            return [t, self.ref()] + self.expression()
        if k in (0x0B, 0x17, 0x25, 0x26, 0x27, 0x28, 0x2A):
            return [t]
        if k == 0x06:
            return [t, self.jump()]
        if k == 0x07:
            return [t, self.jump()] + self.expression()
        if k == 0x18:
            return [t, self.raw(2)] + self.expression()
        if k == 0x19:
            of, head = self.expression(), self.raw(3)
            start, e = self.at, self.expression()
            assert self.at - start == struct.unpack('<H', head[:2])[0]
            return [t] + of + [head] + e
        if k == 0x1F:
            return [t, self.raw(self.r.b.index(b'\0', self.r.o) - self.r.o + 1)]
        if k in (0x1D, 0x1E):
            return [t, self.raw(4)]
        if k == 0x23:
            return [t, self.raw(12)]
        if k == 0x24:
            return [t, self.raw(1)]
        if k == 0x39:
            return [t, self.raw(1)] + self.expression()
        if k in (0x1B, 0x1C):
            c = [t, self.ref('n' if k == 0x1B else 'r')]
        elif k >= 0x70:
            c = [t]
        elif k >= 0x60:
            c = [t, self.raw(1)]
        else:
            raise SystemExit('not the known script: token %02x' % k)
        while self.r.b[self.r.o] != 0x16:
            c += self.expression()
        return c + [self.raw(1)]


def spectator_camera(b, p):
    name = 'PlayerController.PlayerCalcView'
    names = {n: i for i, n in enumerate(p.names)}
    header = index(names['PlayerCalcView']) + struct.pack('<iii', 1616, 41609, 672)  # its last number: size in memory
    if b.count(header) != 1:
        raise SystemExit('PlayerCalcView is not the known one: is this file changed already?')
    start = b.index(header) + len(header)
    d, statements = Disassembler(b, start), {}
    while d.at < 672:
        at = d.at
        statements[at] = d.expression()
    old = b[start:d.r.o]
    assert assemble([x for at, s in statements.items() for x in [('l', at)] + s]) == (old, 672)

    def local(n): return [b'\0', ('r', p.export(name + '.' + n))]
    def member(n): return [b'\1', ('r', p.export(n))]
    def of(obj, e, result): return [b'\x19'] + obj + [struct.pack('<HB', size(e), result)] + e
    def call(op, *args): return [op] + [x for a in args for x in a] + [b'\x16']
    def let(to, e): return [b'\x0f'] + to + e
    def both(a, e): return [b'\x82'] + a + [b'\x18', struct.pack('<H', size(e) + 1)] + e + [b'\x16']
    def alive(who): return of(who, call(b'\x1b', [('n', names['IsAlive'])]), 4)
    def kept(first, end, drop=()):
        return [x for at, s in statements.items() if first <= at < end for x in [('l', at)] + ([] if at in drop else s)]

    # What is given up for the room: a log line, and two parts. "if PTarget != None" near the end can never run (it
    # returned before), and "ViewTarget == Pawn" does with Pawn what the part after it does with PTarget
    never = next(at for at, s in statements.items() if s[0] == b'\x07' and s[1] == ('j', 0x236))
    assert not any(a[0] == 'j' and never < a[1] < 0x236 for at, s in statements.items() if not never <= at < 0x236 for a in s)
    same = [str(statements[0xBF]).replace("('r', 4)", 'X'), str(statements[0x148]).replace("('r', 174)", 'X').replace("b'\\x00', X", "b'\\x01', X")]
    assert same[0] == same[1] and statements[0xE7] == statements[0x170]
    assert p.name(-24).endswith('Rotator.Pitch')

    target, location, rotation = local('PTarget'), local('CameraLocation'), local('CameraRotation')
    pawn, level = member('Controller.Pawn'), member('Actor.Level')
    game = of(level, member('LevelInfo.Game'), 4)
    split = of(game, [b'\x2d'] + member('GameInfo.m_bSplitScreen'), 4)
    def player(i): return [b'\x10', i] + of(level, member('LevelInfo.m_playerList'), 0)

    # if (Level.Game != None && Level.Game.m_bSplitScreen && !Pawn.IsAlive()) {
    #     PTarget = Level.m_playerList[0].Pawn; if (PTarget == Pawn) PTarget = Level.m_playerList[1].Pawn;
    #     if (PTarget != None && PTarget.IsAlive()) { ...the camera behind PTarget, looking down a little... } }
    new = [b'\x07', ('j', 'go')] + both(both(call(b'\x77', game, [NONE]), split), [b'\x81'] + alive(pawn) + [b'\x16'])
    new += let(target, of(player(b'\x25'), pawn, 4))
    new += [b'\x07', ('j', 'one')] + call(b'\x72', target, pawn)
    new += let(target, of(player(b'\x26'), pawn, 4))
    new += [('l', 'one'), b'\x07', ('j', 'go')] + both(call(b'\x77', target, [NONE]), alive(target))
    new += let(of(pawn, member('Pawn.m_fBlurValue'), 4), [b'\x1e', struct.pack('<f', 0)])
    new += let(local('ViewActor'), target)
    new += [b'\x14', b'\x2d'] + member('PlayerController.bBehindView') + [TRUE]  # else the body watched is not drawn
    new += let(location, of(target, member('Actor.Location'), 12))
    new += let(rotation, of(target, member('Actor.Rotation'), 12))
    new += let([b'\x36', ('r', -24)] + rotation, [b'\x1d', struct.pack('<i', -6000)])
    new += call(b'\x61\x2b', call(b'\x61\x3d', rotation, of(pawn, member('Pawn.m_rRotationOffset'), 12)))
    new += [b'\x06', ('j', 0x148), ('l', 'go')]

    assert statements[0x121] == [b'\x06', ('j', 0x12F)] and statements[0x16D] == [b'\x06', ('j', 0x180)]
    statements[0x121][:] = statements[0x16D][:] = [b'\x04\x0b']  # jumps to a return: return there
    code = kept(0x10, 0x88, (0x2F,)) + [('l', 0x88)] + statements[0] + statements[0x88] + statements[0x93] + new
    code += [('l', 0xA7)] + kept(0xF9, 0x182, (0x131,)) + kept(0x182, 0x196) + [('l', 0x196)] + kept(0x236, 0x2A0)
    room = len(old) - len(assemble(code)[0])
    assert room >= 0
    out, memory = assemble(code + ([NOTHING * room] if room else []))
    b = bytearray(b)
    b[start:start + len(old)] = out
    struct.pack_into('<i', b, start - 4, memory)
    d, places = Disassembler(bytes(b), start), set()  # read back: every jump goes to a statement
    while d.at < memory - room:
        places.add(d.at)
        d.expression()
    assert d.at == memory - room and d.jumps <= places | {memory - room}
    return bytes(b)


def first_person_weapon(b, p):
    flags = [i + 1 for i in range(len(p.exports)) if p.name(i + 1).endswith('PlayerController.m_bShowFPWeapon')]
    let = b'\x14\x2d\x01' + index(flags[0])  # m_bShowFPWeapon = ...
    if b.count(let) != 1:
        raise SystemExit('ShowWeapon is not the known one')
    at = b.index(let)
    end = b.index(b'\x04\x0b', at)  # return
    if struct.unpack_from('<i', b, at - 4)[0] != 0x3A or b[at + len(let)] != 0x84:
        raise SystemExit('ShowWeapon is not the known one: is this file changed already?')
    new = let + TRUE
    room = end - at - len(new)
    b = bytearray(b)
    b[at:end + 2] = new + b'\x04\x0b' + NOTHING * room  # after the return: never run
    struct.pack_into('<i', b, at - 4, 3 + 4 + 1 + 2 + room)
    return bytes(b)


def main():
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    source, folder = sys.argv[1:]
    if not os.path.isdir(folder):
        raise SystemExit('%s is not a folder' % folder)
    if source.lower().endswith('.iso'):
        disc = Disc(source)
        raw = disc.read(disc.find('System/Common.lin'))
    else:
        with open(source, 'rb') as f:
            raw = f.read()
    lin = Lin(raw)
    packages = [p for _, p in lin.packages()]
    engine = next(p for p in packages if any(e[3] == 'PlayerCalcView' for e in p.exports))
    weapon = next(p for p in packages if any(p.name(i + 1).endswith('R6PlayerController.ShowWeapon') for i in range(len(p.exports))))
    out = lin.packed(first_person_weapon(spectator_camera(lin.data, engine), weapon))
    to = [os.path.join(folder, 'overrides', 'System', 'Common.lin')]
    kept = os.path.join(folder, 'hdd', 'Z', 'system', 'Common.lin')
    if os.path.exists(kept):
        to.append(kept)
    os.makedirs(os.path.dirname(to[0]), exist_ok=True)
    for path in to:
        with open(path, 'wb') as f:
            f.write(out)
        print('written:', path)


if __name__ == '__main__':
    main()
