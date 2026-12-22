// Three and four players in split screen (Settings::split_players), a quarter of the picture each. The game makes two
// views and hard codes two players in many places; here more views are made as it makes the second, the loaded scripts
// are changed where they count to two (and put back afterwards), and what the game keeps for "player 2" is kept for
// each of players 2 to 4. games/BlackArrow/docs/split_screen.md lists the places.
#include <initializer_list>

#include "app/app.h"
#include "split_screen.h"

namespace split {
uint32_t g_quad = 0;
uint32_t WantedPlayers() { return app::Get().split_players; }
}  // namespace split
using split::g_quad;

static uint32_t g_playing = 2;  // how many play in split screen
static void ForgetSeen();
static void Layouts(X86Context& ctx, uint8_t* base, uint32_t client);
static uint32_t FreePad(uint8_t* base, uint32_t one, uint32_t two, uint32_t k);

namespace {
uint32_t View(uint8_t* base, uint32_t client, uint32_t i) { return X86_MEM32(X86_MEM32(client + 0x30) + i * 4); }
struct Regs {
    uint32_t a, b, c, d, si, di, bp, sp;
    explicit Regs(X86Context& x) : a(x.eax), b(x.ebx), c(x.ecx), d(x.edx), si(x.esi), di(x.edi), bp(x.ebp), sp(x.esp) {}
    void Back(X86Context& x) const {
        x.eax = a, x.ebx = b, x.ecx = c, x.edx = d, x.esi = si, x.edi = di, x.ebp = bp, x.esp = sp;
    }
};

// members 3 and 4 of the team, which the game makes and then removes in split screen, go to players 3 and 4
bool Is(uint8_t* base, uint32_t object, const char* name) {
    uint32_t e = X86_MEM32(X86_MEM32(0x5B8820) + X86_MEM32(object + 0x20) * 4) + 13;
    for (; *name; name++, e++)
        if (X86_MEM8(e) != uint8_t(*name)) return false;
    return X86_MEM8(e) == 0;
}
constexpr uint32_t kMost = 672;  // the longest change: PlayerCalcView
// changes to the loaded scripts, put back before the next map (unless the game has loaded others over them)
struct Change {
    uint32_t at, n;
    uint8_t was[kMost], now[kMost];
} g_change[24];
uint32_t g_changes = 0, g_watch = 0, g_gear_at = 0;
struct Script {
    uint32_t p, size;
};
Script Find(uint8_t* base, const char* owner, const char* name) {
    uint32_t table = X86_MEM32(0x5B87AC), n = X86_MEM32(0x5B87B0);
    for (uint32_t i = 0; i < n; i++) {
        uint32_t o = X86_MEM32(table + i * 4);
        if (o && Is(base, o, name) && X86_MEM32(o + 0x18) && Is(base, X86_MEM32(o + 0x18), owner) &&
            X86_MEM32(o + 0x44) > 16)
            return {X86_MEM32(o + 0x40), X86_MEM32(o + 0x44)};
    }
    return {0, 0};
}
struct Code8 {  // the bytes for one change: the rest is filled with "nothing"
    uint8_t b[kMost];
    uint32_t n = 0;
    Code8& Put(std::initializer_list<int> v) {
        for (int x : v) b[n++] = uint8_t(x);
        return *this;
    }
    Code8& Copy(uint8_t* base, uint32_t from, uint32_t count) {
        for (uint32_t i = 0; i < count; i++) b[n++] = X86_MEM8(from + i);
        return *this;
    }
};
void Write(uint8_t* base, uint32_t at, uint32_t room, Code8& c) {
    if (c.n > room || room > kMost || g_changes == 24) return;
    while (c.n < room) c.b[c.n++] = 0x0B;
    Change& g = g_change[g_changes++];
    g.at = at, g.n = room;
    for (uint32_t i = 0; i < room; i++) g.was[i] = X86_MEM8(at + i), g.now[i] = c.b[i], X86_MEM8(at + i) = c.b[i];
}
void PutBack(uint8_t* base) {
    while (g_changes) {
        Change& g = g_change[--g_changes];
        bool same = true;
        for (uint32_t i = 0; i < g.n; i++) same &= X86_MEM8(g.at + i) == g.now[i] || g.at + i == g_watch;  // PlayersTick sets that
        if (same)
            for (uint32_t i = 0; i < g.n; i++) X86_MEM8(g.at + i) = g.was[i];
    }
    g_watch = g_gear_at = 0;
}
bool At(uint8_t* base, Script f, uint32_t size, uint32_t at, std::initializer_list<int> v) {
    if (!f.p || (size && f.size != size)) return false;
    for (int x : v)
        if (x >= 0 && X86_MEM8(f.p + at) != uint8_t(x))
            return false;
        else
            at++;
    return true;
}
// "player number == 0" becomes "!= 1": players 3 and 4 are then placed as player 1, and moved to their view as drawn
void NotOne(X86Context& ctx, uint8_t* base, const char* owner, const char* name, uint32_t at) {
    Script f = Find(base, owner, name);
    if (!At(base, f, 0, at, {0x07, -1, -1, 0x9A, 0x19})) return;
    uint32_t end = 4;
    while (end < 40 && !(X86_MEM8(f.p + at + end) == 0x25 && X86_MEM8(f.p + at + end + 1) == 0x16)) end++;
    if (end == 40) return;
    Code8 c;
    c.Copy(base, f.p + at, end + 2);
    c.b[3] = 0x9B, c.b[end] = 0x26;
    Write(base, f.p + at, end + 2, c);
}
// a position taken from the view's own width: the scripts then draw on the whole 640 wide picture
void Wide(X86Context& ctx, uint8_t* base, const char* owner, const char* name, uint32_t at, bool whole) {
    Script f = Find(base, owner, name);
    if (!At(base, f, 0, at, {0x0F, 0x00, -1, -1, -1, -1, 0x39, 0x44, 0x19}) &&
        !At(base, f, 0, at, {0x0F, 0x00, -1, -1, -1, -1, 0x19, 0x00}))
        return;
    Code8 c;
    c.Copy(base, f.p + at, 6);
    c.Put({0x1D, whole ? 0x80 : 0x40, whole ? 2 : 1, 0, 0});
    Write(base, f.p + at, 22, c);
}
// a script's object by its name and its owner's
uint32_t Object(uint8_t* base, const char* owner, const char* name) {
    uint32_t table = X86_MEM32(0x5B87AC), n = X86_MEM32(0x5B87B0);
    for (uint32_t i = 0; i < n; i++) {
        uint32_t o = X86_MEM32(table + i * 4);
        if (o && Is(base, o, name) && X86_MEM32(o + 0x18) && Is(base, X86_MEM32(o + 0x18), owner)) return o;
    }
    return 0;
}
// PlayerController.PlayerCalcView: in split screen a dead player's camera follows a living one from behind. The game
// leaves it where they fell. Put in after "CameraLocation = ViewTarget.Location":
//     if (!Pawn.IsAlive()) {
//         PTarget = Level.m_playerList[0].Pawn;
//         if (PTarget == Pawn) PTarget = Level.m_playerList[1].Pawn;
//         if (PTarget != None && PTarget.IsAlive()) {
//             Pawn.m_fBlurValue = 0; ViewActor = PTarget; bBehindView = true;  // else the body watched is not drawn
//             CameraLocation = PTarget.Location; CameraRotation = PTarget.Rotation;
//             CameraRotation.Pitch = -6000; CameraRotation -= Pawn.m_rRotationOffset;
//             CalcBehindView(CameraLocation, CameraRotation, CameraDist * PTarget.CollisionRadius); return; } }
// The room comes from a log line, from the branch for "ViewTarget == Pawn" (the one after it does the same with
// PTarget) and from one that is never reached. Returns where the players are looked up, for g_watch
uint32_t Spectate(uint8_t* base) {
    constexpr uint32_t kSize = 672;
    Script f = Find(base, "PlayerController", "PlayerCalcView");
    if (!At(base, f, kSize, 0x2F, {0xE7, 0x1F, 'N', 'o', ' ', 'V', 'I', 'E', 'W'}) ||
        !At(base, f, kSize, 0xA7, {0x07, 0xF9, 0, 0x72, 0x01}) || !At(base, f, kSize, 0x148, {0x1B}) ||
        !At(base, f, kSize, 0x196, {0x07, 0x36, 0x02, 0x77, 0}) || !At(base, f, kSize, 0x29E, {0x04, 0x0B}))
        return 0xCB;  // where a Common.lin changed by hand has them
    uint32_t list = Object(base, "LevelInfo", "m_playerList"), blur = Object(base, "Pawn", "m_fBlurValue"),
             offset = Object(base, "Pawn", "m_rRotationOffset"), pitch = Object(base, "Rotator", "Pitch"),
             alive = Object(base, "Pawn", "IsAlive");
    if (!list || !blur || !offset || !pitch || !alive) {
        LOGR("split screen: the spectator camera's names were not found");
        return 0;
    }
    auto ref = [&](uint32_t at) { return X86_MEM32(f.p + at); };
    const uint32_t target = ref(2), location = ref(0x95), rotation = ref(0x10F), actor = ref(0x8A), pawn = ref(0x79),
                   level = ref(0x1A9), behind = ref(0xBB), place = ref(0xA3), turn = ref(0x192);

    Code8 c;
    uint32_t to[kSize] = {}, jumps[24][2], n = 0;  // where each old place went; jumps: their bytes, the place meant
    constexpr uint32_t kOne = 1, kGo = 2;          // two new places: no statement starts there
    auto word = [&](uint32_t v) { c.Put({int(v & 255), int(v >> 8 & 255), int(v >> 16 & 255), int(v >> 24)}); };
    auto jump = [&](uint32_t place) { jumps[n][0] = c.n, jumps[n++][1] = place, c.Put({0, 0}); };
    auto keep = [&](uint32_t from, uint32_t end) {  // whole statements of the old code
        static const uint16_t kJumps[] = {0x11, 0x53, 0x7F, 0xFA, 0x105, 0x135, 0x140, 0x197, 0x237};
        for (uint32_t i = from; i < end; i++) to[i] = c.n + i - from;
        for (uint32_t at : kJumps)
            if (at >= from && at < end) jumps[n][0] = to[at], jumps[n++][1] = X86_MEM16(f.p + at);
        c.Copy(base, f.p + from, end - from);
    };
    auto local = [&](uint32_t v) { c.Put({0x00}), word(v); };
    auto member = [&](uint32_t v) { c.Put({0x01}), word(v); };
    auto in = [&](int size, int result) { c.Put({size, 0, result}); };  // after 0x19 and an object: what follows
    auto isAlive = [&] { in(6, 4), c.Put({0x1B}), word(X86_MEM32(alive + 0x20)), c.Put({0x16}); };
    auto player = [&](int which) {  // PTarget = Level.m_playerList[which].Pawn
        c.Put({0x0F}), local(target), c.Put({0x19, 0x10, 0x25 + which, 0x19}), member(level), in(5, 0), member(list);
        in(5, 4), member(pawn);
    };
    auto follow = [&](uint32_t what, uint32_t from) {  // what = PTarget.from
        c.Put({0x0F}), local(what), c.Put({0x19}), local(target), in(5, 12), member(from);
    };

    c.Copy(base, f.p, 0x10);
    keep(0x10, 0x2F);
    keep(0x52, 0x88);
    to[0x88] = c.n;
    c.Copy(base, f.p, 0x10).Copy(base, f.p + 0x88, 0xA7 - 0x88);
    c.Put({0x07}), jump(kGo), c.Put({0x81, 0x19}), member(pawn), isAlive(), c.Put({0x16});
    uint32_t players = c.n;
    player(0);
    c.Put({0x07}), jump(kOne), c.Put({0x72}), local(target), member(pawn), c.Put({0x16});
    player(1);
    to[kOne] = c.n;
    c.Put({0x07}), jump(kGo), c.Put({0x82, 0x77}), local(target), c.Put({0x2A, 0x16, 0x18, 16, 0, 0x19}), local(target);
    isAlive(), c.Put({0x16});
    c.Put({0x0F, 0x19}), member(pawn), in(5, 4), member(blur), c.Put({0x1E, 0, 0, 0, 0});
    c.Put({0x0F}), local(actor), local(target);
    c.Put({0x14, 0x2D}), member(behind), c.Put({0x27});
    follow(location, place);
    follow(rotation, turn);
    c.Put({0x0F, 0x36}), word(pitch), local(rotation), c.Put({0x1D}), word(uint32_t(-6000));
    c.Put({0x61, 0x2B, 0x61, 0x3D}), local(rotation), c.Put({0x19}), member(pawn), in(5, 12), member(offset);
    c.Put({0x16, 0x16, 0x06}), jump(0x148);
    to[kGo] = to[0xA7] = c.n;
    keep(0xF9, 0x121);
    c.Put({0x04, 0x0B});  // a jump to a return
    keep(0x124, 0x131);
    keep(0x134, 0x16D);
    c.Put({0x04, 0x0B});
    keep(0x170, 0x196);
    to[0x196] = c.n;
    keep(0x236, kSize);
    for (uint32_t i = 0; i < n; i++) {
        uint32_t at = to[jumps[i][1]];
        c.b[jumps[i][0]] = uint8_t(at), c.b[jumps[i][0] + 1] = uint8_t(at >> 8);
    }
    if (c.n > kSize) return 0;
    Write(base, f.p, kSize, c);
    return players;
}
// R6PlayerController.ShowWeapon: "m_bShowFPWeapon = !(... split screen ...)" becomes "= true"
void ShowWeapons(uint8_t* base) {
    Script f = Find(base, "R6PlayerController", "ShowWeapon");
    if (!At(base, f, 58, 0, {0x14, 0x2D, 0x01, -1, -1, -1, -1, 0x84}) || !At(base, f, 58, 56, {0x04, 0x0B})) return;
    Code8 c;
    c.Copy(base, f.p, 7).Put({0x27, 0x04, 0x0B});
    Write(base, f.p, 58, c);
}
void Scripts(X86Context& ctx, uint8_t* base) {
    PutBack(base);
    if (!X86_MEM32(split::kOn)) return;
    uint32_t players = Spectate(base);
    ShowWeapons(base);
    Wide(ctx, base, "R6XboxReticule", "SetIdentificationReticule", 0x86, false);
    Wide(ctx, base, "R6InteractionCircumstantialAction", "PostRender", 0x83, true);
    if (!g_quad) return;
    NotOne(ctx, base, "R6XboxReticule", "SetIdentificationReticule", 0x11F);
    NotOne(ctx, base, "R6XboxReticule", "PostRender", 0x2B1);
    NotOne(ctx, base, "R6XboxGrenadeReticule", "PostRender", 0x24D);
    NotOne(ctx, base, "R6XboxGadgetReticule", "PostRender", 0x275);
    NotOne(ctx, base, "R6InteractionCircumstantialAction", "PostRender", 0x383);
    NotOne(ctx, base, "R6InteractionCircumstantialAction", "PostRender", 0x736);
    // the mission is lost once nobody is left, not at the second death
    Script f = Find(base, "R6MObjAcceptableRainbowLosses", "PawnKilled");
    if (At(base, f, 0, 0x224, {0x07, 0x8B, 0x02, 0x82}) && At(base, f, 0, 0x271, {0x19, 0x2E})) {
        uint32_t x = f.p + 0x224;
        while (x < f.p + 0x271 &&
               !(X86_MEM8(x) == 0x81 && X86_MEM8(x + 1) == 0x19 && X86_MEM8(x + 2) == 0x1A && X86_MEM8(x + 3) == 0x25))
            x++;
        uint32_t n = f.p + 0x271 - 2 - (x + 4);  // after the member's number, up to the ends of ! and &&
        Code8 c;
        for (int i = 0; i < 4; i++) {
            c.Put({0x07, 0xF2, 0x02, 0x81, 0x19, 0x1A});
            if (i > 1)
                c.Put({0x2C, i});
            else
                c.Put({0x25 + i});
            c.Copy(base, x + 4, n).Put({0x16});
        }
        c.Copy(base, f.p + 0x271, 0x17).Put({0x06, 0x3C, 0x03});
        Write(base, f.p + 0x224, 0xCE, c);
    }
    // where players' gear is read from the mission's two-player lists: X86_FUNC(sub_00349290) has players 3 and 4's
    f = Find(base, "R6RainbowTeam", "CreateTeamMember");
    if (At(base, f, 0, 0x870, {0x07, 0xE8, 0x09, 0x2D}) &&
        At(base, f, 0, 0x8AA,
           {0x0F, 0x1A, 0x25, 0x19, 0x00, -1, -1, -1, -1, 5, 0, 0, 1, -1, -1, -1, -1, 0x1A, 0x19, 0x00})) {
        g_gear_at = f.p + 0x8AA;
    }
    // the dead watch the first player still standing, not the first of two (Spectate's code)
    f = Find(base, "PlayerController", "PlayerCalcView");
    if (players && At(base, f, 0, players, {0x0F, 0x00, -1, -1, -1, -1, 0x19, 0x10, 0x25}) &&
        At(base, f, 0, players + 0x2E, {0x0F, 0x00, -1, -1, -1, -1, 0x19, 0x10, 0x26})) {
        Code8 c;
        c.Copy(base, f.p + players, 8).Put({0x2C, 0}).Copy(base, f.p + players + 9, 0x1F - 9);
        Write(base, f.p + players, 0x4D, c);
        g_watch = f.p + players + 9;
    }
}
void GiveBodies(X86Context& ctx, uint8_t* base) {
    uint32_t table = X86_MEM32(0x5B87AC), n = X86_MEM32(0x5B87B0), p = 0, size = 0;
    for (uint32_t i = 0; i < n && !p; i++) {
        uint32_t o = X86_MEM32(table + i * 4);
        if (!o || !Is(base, o, "CreatePlayerTeam") || !X86_MEM32(o + 0x18) ||
            !Is(base, X86_MEM32(o + 0x18), "R6RainbowTeam"))
            continue;
        p = X86_MEM32(o + 0x40), size = X86_MEM32(o + 0x44);
    }
    if (size != 0x440 && size != 0x43F && size != 0x441) return;
    uint8_t out[256];
    uint32_t k = 0;
    auto copy = [&](uint32_t from, uint32_t to) {
        for (uint32_t i = from; i < to; i++) out[k++] = X86_MEM8(p + i);
    };
    auto swap = [&](uint32_t start, uint8_t was, int a, int b) {
        for (uint32_t i = start; i < k; i++)
            if (out[i] == was) {
                if (b >= 0) {
                    for (uint32_t j = k; j > i + 1; j--) out[j] = out[j - 1];
                    k++;
                    out[i + 1] = uint8_t(b);
                }
                out[i] = uint8_t(a);
                return;
            }
    };
    if (X86_MEM8(p + 0x1D8) != 0x07) return;
    uint32_t have = X86_MEM32(g_quad + 0x34);
    copy(0x1BD, 0x1D8);
    copy(0x21B, 0x238);
    uint32_t s = k;
    copy(0x1BD, 0x1D8);
    swap(s, 0x26, 0x2C, 2);
    s = k;
    copy(0x2C4, 0x2DD);
    swap(s, 0x28, 0x27, -1);
    if (have > 3) {
        s = k;
        copy(0x1BD, 0x1D8);
        swap(s, 0x26, 0x2C, 3);
        s = k;
        copy(0x359, 0x372);
        swap(s, 0x28, 0x27, -1);
    }
    // three play: the fourth is made and taken out again, as the game does with the third and fourth for two
    out[k++] = 0x06, out[k++] = have > 3 ? 0xAD : 0x18, out[k++] = 0x03;
    // up to the next whole statement: the game also reads its scripts through from end to end, jumps or not
    Code8 c;
    for (uint32_t i = 0; i < k; i++) c.b[c.n++] = out[i];
    Write(base, p + 0x1BD, (k <= 0x7B ? 0x238 : 0x26F) - 0x1BD, c);
}
}  // namespace
void split::PlaceQuarters(uint8_t* base) {
    uint32_t c = g_quad, n = X86_MEM32(c + 0x34);
    for (uint32_t i = 0; i < n && i < 4; i++) {
        uint32_t v = View(base, c, i);
        X86_MEM32(v + 0xA8) = (i & 1) * 320, X86_MEM32(v + 0xAC) = (i >> 1) * 240, X86_MEM32(v + 0x90) = 320,
                      X86_MEM32(v + 0x94) = 240;
    }
}
X86_EXTERN_FUNC(__imp__sub_001A6CF0);
X86_FUNC(sub_001A6CF0) {
    uint32_t client = ctx.ecx;
    __imp__sub_001A6CF0(ctx, base);
    Regs keep(ctx);
    while (X86_MEM32(client + 0x34) >= 2 &&
           X86_MEM32(client + 0x34) < split::WantedPlayers()) {  // as 0x29F690 makes the second
        X86_PUSH32(0);
        ctx.ecx = client;
        X86_PUSH32(0x29F6B2u);
        x86_icall(ctx, base, X86_MEM32(X86_MEM32(client) + 0x84));
        uint32_t v = ctx.eax, first = View(base, client, 0);
        if (!v) break;
        ctx.ecx = X86_MEM32(v + 0x74);
        X86_PUSH32(v);
        X86_PUSH32(0x29F6C1u);
        x86_icall(ctx, base, X86_MEM32(X86_MEM32(ctx.ecx) + 0x68));
        X86_MEM32(v + 0x78) = X86_MEM32(first + 0x78);
        X86_MEM32(v + 0x38) = X86_MEM32(first + 0x38);
        uint32_t pad = FreePad(base, X86_MEM8(client + 0x9C), X86_MEM8(client + 0x9D), X86_MEM32(client + 0x34) - 3);
        X86_MEM32(v + 0xB0) = pad, X86_MEM8(v + 0x348) = uint8_t(pad);
        keep.Back(ctx);
    }
    keep.Back(ctx);
    g_quad = X86_MEM32(client + 0x34) > 2 ? client : 0;
    g_playing = g_quad ? X86_MEM32(client + 0x34) : 2;
    ForgetSeen();
    Scripts(ctx, base);
    if (g_quad) split::PlaceQuarters(base), GiveBodies(ctx, base), Layouts(ctx, base, client);
    keep.Back(ctx);
}
// as each HUD is drawn
void split::PlayersTick(X86Context& ctx, uint8_t* base) {
    if (g_quad && g_watch)
        for (uint32_t i = 0; i < X86_MEM32(g_quad + 0x34) && i < 4; i++) {
            uint32_t pc = X86_MEM32(View(base, g_quad, i) + 0x34), body = pc ? X86_MEM32(pc + 0x34C) : 0;
            if (body && X86_MEM8(body + 0x31D) < 2) {
                X86_MEM8(g_watch) = uint8_t(i);
                break;
            }
        }
}
// Night and thermal vision and motion blur: the level keeps player 1's and player 2's, and the game takes any player
// but the first for the second. Players 2 to 4 each get their own here, put in the second's place as it is used
X86_EXTERN_FUNC(__imp__sub_002AEC60);  // draws a view: the view is its first argument
X86_EXTERN_FUNC(__imp__sub_00384150);  // a pawn's night vision on or off
X86_EXTERN_FUNC(__imp__sub_00384300);  // its thermal vision
X86_EXTERN_FUNC(__imp__sub_002D9E20);  // a canvas's motion blur
namespace {
constexpr uint32_t kSeen = 0x0C000000, kModes = 0x58FEBC;  // level's flags for player 2; render modes kept, two places
uint32_t g_seen[4], g_blur[4], g_mode[4] = {5, 5, 5, 5}, g_level = 0;
struct Own {
    uint8_t* base;
    uint32_t level, k;
    Own(uint8_t* b, uint32_t l, uint32_t player) : base(b), level(l), k(player) {
        if (!level || k < 1 || k > 3) {
            k = 0;
            return;
        }
        if (level != g_level) {
            g_level = level;
            for (int i = 0; i < 4; i++) g_seen[i] = g_blur[i] = 0, g_mode[i] = 5;
        }
        X86_MEM32(level + 0x3D8) = (X86_MEM32(level + 0x3D8) & ~kSeen) | g_seen[k];
        X86_MEM32(level + 0x3CC) = g_blur[k];
    }
    void Keep() {
        if (k) g_seen[k] = X86_MEM32(level + 0x3D8) & kSeen, g_blur[k] = X86_MEM32(level + 0x3CC);
    }
};
uint32_t Player(uint8_t* base, uint32_t pawn) {  // as the game looks: nobody's body counts as the last player's
    uint32_t level = X86_MEM32(pawn + 0xEC), n = X86_MEM32(level + 0x4C4), list = X86_MEM32(level + 0x4C0), k = 0;
    for (uint32_t i = 0; i < n && i < 16; i++) {
        uint32_t pc = X86_MEM32(list + i * 4);
        if (!pc) continue;
        k = X86_MEM32(pc + 0x448);
        if (X86_MEM32(pc + 0x34C) == pawn) break;
    }
    return k < 4 ? k : 0;
}
}  // namespace
X86_FUNC(sub_002AEC60) {
    if (g_quad) {
        uint32_t view = X86_MEM32(ctx.esp + 4), pc = view ? X86_MEM32(view + 0x34) : 0;
        if (pc) Own(base, X86_MEM32(pc + 0xEC), X86_MEM32(view + 0x320));
    }
    __imp__sub_002AEC60(ctx, base);
}
X86_FUNC(sub_00384150) {
    if (!g_quad) return __imp__sub_00384150(ctx, base);
    uint32_t pawn = ctx.ecx, k = Player(base, pawn), at = kModes + k * 4, was = X86_MEM32(at);
    Own own(base, X86_MEM32(pawn + 0xEC), k);
    if (k > 1) X86_MEM32(at) = g_mode[k];
    __imp__sub_00384150(ctx, base);
    if (k > 1) g_mode[k] = X86_MEM32(at), X86_MEM32(at) = was;
    own.Keep();
}
X86_FUNC(sub_00384300) {
    if (!g_quad) return __imp__sub_00384300(ctx, base);
    uint32_t pawn = ctx.ecx;
    Own own(base, X86_MEM32(pawn + 0xEC), Player(base, pawn));
    __imp__sub_00384300(ctx, base);
    own.Keep();
}
X86_FUNC(sub_002D9E20) {
    uint32_t view = X86_MEM32(ctx.ecx + 0x84), pc = view ? X86_MEM32(view + 0x34) : 0;
    if (!g_quad || !pc) return __imp__sub_002D9E20(ctx, base);
    Own own(base, X86_MEM32(pc + 0xEC), X86_MEM32(view + 0x320));
    __imp__sub_002D9E20(ctx, base);
    own.Keep();
}
static void ForgetSeen() { g_level = 0; }
// split screen is over: single player and online missions get the game's own scripts
X86_EXTERN_FUNC(__imp__sub_0029F610);
X86_FUNC(sub_0029F610) {
    __imp__sub_0029F610(ctx, base);
    if (X86_MEM32(split::kOn)) return;
    PutBack(base);
    g_quad = 0, g_playing = 2;
}

// The gear pages ("personalized parameters") have two halves. Once players 1 and 2 are ready the same pages are shown
// again for players 3 and 4, with their controllers, names, faces, gear and options in the first two's place
X86_EXTERN_FUNC(__imp__sub_001F9E20);  // the pages, each frame: eax = them
X86_EXTERN_FUNC(__imp__sub_001F98D0);  // back out of them: esi
X86_EXTERN_FUNC(__imp__sub_001FA890);  // open them: argument
X86_EXTERN_FUNC(__imp__sub_00284590);  // a player's controller: ecx, takes that player's options
X86_EXTERN_FUNC(__imp__sub_00349290);  // script: a place in a fixed list
X86_EXTERN_FUNC(__imp__sub_00096330);  // a button pressed on the pages, and let go
X86_EXTERN_FUNC(__imp__sub_000963A0);
X86_EXTERN_FUNC(sub_001FA6E0);
X86_EXTERN_FUNC(sub_001F9DB0);
X86_EXTERN_FUNC(sub_002CCB90);
X86_EXTERN_FUNC(sub_000113C0);
namespace {
constexpr uint32_t kGear = 0x5A7D9C, kOptions = 0x5A7D74, kMenu = 0x5A7FD0;
struct Text {
    uint32_t w[4];
} g_gear[2][4];  // [player 3, 4][primary, secondary, gadget, gadget]: the game's strings
uint8_t g_options[8];
uint32_t g_flags = 0;  // layouts 31-34, speeds 35-38, inversion and rumble (F0): player 3, player 4
bool g_chosen = false;
uint32_t g_second = 0, g_pads = 0;  // the pages while they are players 3 and 4's; players 1 and 2's controllers

uint32_t Element(uint8_t* base, uint32_t page, const char* name) {
    for (uint32_t p = X86_MEM32(page + 0x2C), end = X86_MEM32(page + 0x30); p < end; p += 4) {
        uint32_t e = X86_MEM32(p), i = 0;
        while (name[i] && X86_MEM8(e + 4 + i) == uint8_t(name[i])) i++;
        if (!name[i] && !X86_MEM8(e + 4 + i)) return e;
    }
    return 0;
}
uint32_t Picture(uint8_t* base, const char* name) {
    uint32_t set = X86_MEM32(X86_MEM32(0x5C9D60) + 0x28);
    for (uint32_t p = X86_MEM32(set + 0x38), end = X86_MEM32(set + 0x3C); p < end; p += 4) {
        uint32_t e = X86_MEM32(p), t = X86_MEM32(e + 0x1C) >= 16 ? X86_MEM32(e + 8) : e + 8, i = 0;
        while (name[i] && X86_MEM8(t + i) == uint8_t(name[i])) i++;
        if (!name[i] && !X86_MEM8(t + i)) return e;
    }
    return 0;
}
void Swap(uint8_t* base) {  // gear and options: the first two's for the other two's
    uint32_t gear = X86_MEM32(kGear), o = X86_MEM32(kOptions);
    for (uint32_t h = 0; h < 2; h++)
        for (uint32_t j = 0; j < 4; j++)
            for (uint32_t i = 0; i < 4; i++) {
                uint32_t at = gear + 0x458 + j * 0x20 + h * 0x10 + i * 4, was = X86_MEM32(at);
                X86_MEM32(at) = g_gear[h][j].w[i], g_gear[h][j].w[i] = was;
            }
    for (uint32_t i = 0; i < 8; i++) {
        uint8_t was = X86_MEM8(o + 0x31 + i);
        X86_MEM8(o + 0x31 + i) = g_options[i], g_options[i] = was;
    }
    uint32_t was = X86_MEM32(o + 0x70);
    X86_MEM32(o + 0x70) = (was & ~0xF0u) | g_flags, g_flags = was & 0xF0;
}
void Dress(uint8_t* base, uint32_t menu, bool second) {  // names and faces
    static const uint8_t kPages[] = {0x78, 0x80, 0x88, 0x90, 0xA0, 0xA8, 0xB0};
    for (uint32_t h = 0; h < 2; h++) {
        uint32_t face = Picture(base, second ? h ? "zoom_head_3" : "zoom_head_1" : h ? "zoom_head_2" : "zoom_head_0");
        for (uint32_t at : kPages) {
            uint32_t page = X86_MEM32(menu + at + h * 4);
            if (!page) continue;
            for (const char* name : {"L_Player", "L_Wait"}) {
                uint32_t e = Element(base, page, name), d = e ? X86_MEM32(e + 0x28) : 0,
                         n = d ? X86_MEM32(d + 0x20) : 0;
                if (!n || n > 200) continue;
                uint32_t t = X86_MEM32(d + 0x24) >= 8 ? X86_MEM32(d + 0x10) : d + 0x10;
                for (uint32_t i = 0; i < n; i++) {
                    uint16_t c = X86_MEM16(t + i * 2);
                    if (second ? c == '1' || c == '2' : c == '3' || c == '4')
                        X86_MEM16(t + i * 2) = uint16_t(second ? c + 2 : c - 2);
                }
                X86_MEM8(d + 0x36) &= 0xFC, X86_MEM16(d + 0x34) = uint16_t(n);
            }
            uint32_t e = Element(base, page, "I_Face");
            if (e && face) X86_MEM32(X86_MEM32(e + 0x28) + 8) = face;
        }
    }
}
// the waiting page of a half nobody has is left empty
void Half(uint8_t* base, uint32_t menu, uint32_t h, bool shown) {
    uint32_t page = X86_MEM32(menu + 0x88 + h * 4);
    for (uint32_t p = X86_MEM32(page + 0x2C), end = X86_MEM32(page + 0x30); p < end; p += 4)
        X86_MEM8(X86_MEM32(p) + 0x4C) = shown;
}
void End(uint8_t* base) {
    uint32_t menu = g_second, client = X86_MEM32(X86_MEM32(0x5A7D4C) + 0x44);
    if (!menu) return;
    g_second = 0;
    Swap(base);
    if (client) X86_MEM16(client + 0x9C) = uint16_t(g_pads);
    if (!X86_MEM32(kMenu) || X86_MEM32(kMenu) + 0x3C != menu) return;  // the pages are gone
    Dress(base, menu, false);
    Half(base, menu, 0, true), Half(base, menu, 1, true);
}
bool Plugged(uint8_t* base, uint32_t pad) { return pad < 4 && X86_MEM32(0x5CB810 + pad * 0x94); }
// Any controller but player 1's and player 2's would work player 1's half. With more than two about, each works their
// own, or that of somebody whose controller is gone: false when a button is not for these pages
bool Lend(uint8_t* base, uint32_t& at) {
    uint32_t client = X86_MEM32(X86_MEM32(0x5A7D4C) + 0x44), pad = X86_MEM8(0x5A7C19), menu = X86_MEM32(kMenu) + 0x3C;
    at = 0;
    if (split::WantedPlayers() < 3 || !client || pad == X86_MEM8(client + 0x9C) || pad == X86_MEM8(client + 0x9D))
        return true;
    for (uint32_t h = 0; h < 2; h++) {
        if (X86_MEM32(menu + 0x70 + h * 4) == X86_MEM32(menu + 0x88 + h * 4) ||
            Plugged(base, X86_MEM8(client + 0x9C + h)))
            continue;
        at = client + 0x9C + h;
        return true;
    }
    return false;
}
void Pressed(X86Context& ctx, uint8_t* base, void (*game)(X86Context&, uint8_t*)) {
    uint32_t at;
    if (!Lend(base, at)) {
        ctx.eax = 0, ctx.esp += 12;
        return;
    }
    if (!at) return game(ctx, base);
    uint8_t was = X86_MEM8(at), pad = X86_MEM8(0x5A7C19);
    X86_MEM8(at) = pad;
    game(ctx, base);
    if (X86_MEM8(at) == pad) X86_MEM8(at) = was;
}
void Begin(X86Context& ctx, uint8_t* base, uint32_t menu) {
    Regs keep(ctx);
    uint32_t client = X86_MEM32(X86_MEM32(0x5A7D4C) + 0x44);
    g_second = menu, g_chosen = true, g_pads = X86_MEM16(client + 0x9C);
    Swap(base);
    Dress(base, menu, true);
    uint32_t pads[2] = {FreePad(base, g_pads & 0xFF, g_pads >> 8, 0), FreePad(base, g_pads & 0xFF, g_pads >> 8, 1)};
    for (uint32_t h = 0; h < 2; h++) {
        ctx.edi = h;  // the same gear and options to start from as players 1 and 2 get
        X86_PUSH32(menu);
        X86_PUSH32(0x1FA8D4u);
        sub_001FA6E0(ctx, base);
        keep.Back(ctx);
        bool here = h + 2 < split::WantedPlayers() && Plugged(base, pads[h]);
        X86_MEM8(client + 0x9C + h) = here ? uint8_t(pads[h]) : 0xFF;
        Half(base, menu, h, here);
        ctx.eax = menu, ctx.ebx = h;
        X86_PUSH32(menu + (here ? 0x78 : 0x88));
        X86_PUSH32(0x1FA8BFu);
        sub_001F9DB0(ctx, base);
        keep.Back(ctx);
    }
}
bool Ready(uint8_t* base, uint32_t menu) {
    return X86_MEM32(menu + 0x70) && X86_MEM32(menu + 0x70) == X86_MEM32(menu + 0x88) &&
           X86_MEM32(menu + 0x74) == X86_MEM32(menu + 0x8C);
}
}  // namespace
// the controllers players 1 and 2 did not take, in order
static uint32_t FreePad(uint8_t* base, uint32_t one, uint32_t two, uint32_t k) {
    uint32_t pads[4], n = 0;
    for (uint32_t i = 0; i < 4; i++)
        if (i != one && i != two) pads[n++] = i;
    if (split::WantedPlayers() == 3 && !k && !Plugged(base, pads[0]) && Plugged(base, pads[1]))
        return pads[1];  // the third has either
    return k < n ? pads[k] : 3;
}
X86_FUNC(sub_001F9E20) {
    uint32_t menu = ctx.eax;
    if (Ready(base, menu)) {
        if (g_second)
            End(base);
        else if (split::WantedPlayers() > 2)
            Begin(ctx, base, menu);
    }
    __imp__sub_001F9E20(ctx, base);
}
X86_FUNC(sub_00096330) { Pressed(ctx, base, __imp__sub_00096330); }
X86_FUNC(sub_000963A0) { Pressed(ctx, base, __imp__sub_000963A0); }
X86_FUNC(sub_001F98D0) {
    End(base);
    __imp__sub_001F98D0(ctx, base);
}
X86_FUNC(sub_001FA890) {
    End(base);
    __imp__sub_001FA890(ctx, base);
}
// a round starts: players 3 and 4's stick and button layouts, as 0x1A6CF0 sets the first two's
static void Layouts(X86Context& ctx, uint8_t* base, uint32_t client) {
    if (!g_chosen) return;
    Regs keep(ctx);
    uint32_t user = X86_MEM32(0x5A7D94), was = X86_MEM16(user + 0x2E);
    for (uint32_t i = 2; i < X86_MEM32(client + 0x34) && i < 4; i++)
        for (uint32_t buttons = 0; buttons < 2; buttons++) {
            ctx.ecx = g_options[i - 2 + buttons * 2];
            X86_PUSH32(i);
            X86_PUSH32(0);
            X86_PUSH32(!buttons);
            X86_PUSH32(user);
            X86_PUSH32(0x1A6D13u);
            sub_002CCB90(ctx, base);
            keep.Back(ctx);
        }
    X86_MEM16(user + 0x2E) = uint16_t(was);
}
X86_FUNC(sub_00284590) {  // everyone but player 1 reads player 2's options
    uint32_t k = X86_MEM32(ctx.ecx + 0x448), o = X86_MEM32(kOptions);
    if (!g_quad || !g_chosen || k < 2 || k > 3) return __imp__sub_00284590(ctx, base);
    uint8_t a = X86_MEM8(o + 0x36), b = X86_MEM8(o + 0x38);
    uint32_t f = X86_MEM32(o + 0x70);
    X86_MEM8(o + 0x36) = g_options[2 + k], X86_MEM8(o + 0x38) = g_options[4 + k];
    X86_MEM32(o + 0x70) = (f & ~0xA0u) | (g_flags >> (k - 2) & 0x10) << 1 | (g_flags >> (k - 2) & 0x40) << 1;
    __imp__sub_00284590(ctx, base);
    X86_MEM8(o + 0x36) = a, X86_MEM8(o + 0x38) = b, X86_MEM32(o + 0x70) = f;
}
X86_FUNC(sub_00349290) {
    uint32_t frame = X86_MEM32(ctx.esp + 4), out = X86_MEM32(ctx.esp + 8), pc = X86_MEM32(frame + 0xC);
    if (!g_gear_at || !g_chosen || !out || pc - g_gear_at > 0xBC) return __imp__sub_00349290(ctx, base);
    // which player: worked out here first, as the game cuts it to its two places
    Regs keep(ctx);
    ctx.esp -= 16;
    uint32_t at = ctx.esp;
    X86_MEM32(at) = 0;
    X86_MEM32(frame + 0xC) = pc + 1;
    ctx.ecx = X86_MEM32(frame + 8);
    X86_PUSH32(at);
    X86_PUSH32(frame);
    X86_PUSH32(0x3492BBu);
    x86_icall(ctx, base, X86_MEM32(0x5A2BD0 + X86_MEM8(pc) * 4));
    uint32_t k = X86_MEM32(at), slot = (pc - g_gear_at) / 0x2E;
    X86_MEM32(frame + 0xC) = pc;
    keep.Back(ctx);
    __imp__sub_00349290(ctx, base);
    if (k < 2 || k > 3 || !g_gear[k - 2][slot].w[1]) return;
    Regs after(ctx);
    ctx.esp -= 16;
    for (uint32_t i = 0; i < 4; i++) X86_MEM32(ctx.esp + i * 4) = g_gear[k - 2][slot].w[i];
    ctx.eax = ctx.esp, ctx.ebx = out;
    X86_PUSH32(0x9621Bu);
    sub_000113C0(ctx, base);
    after.Back(ctx);
}

// ---- [[hook]]s of config/game.toml

// a model keeps its detail level for two views, at [edi+eax*4+0x65C]: after the load to ecx, and in place of the store
void SplitDetailRead(X86Context& ctx, uint8_t* base) { ctx.ecx = X86_MEM32(ctx.edi + (ctx.eax & 1) * 4 + 0x65C); }
bool SplitDetailWrite(X86Context& ctx, uint8_t* base) {
    X86_MEM32(ctx.edi + (ctx.eax & 1) * 4 + 0x65C) = ctx.ecx;
    return true;
}
// visibility tests: 125 for each view, numbered in a byte, which the fourth view overflows. 63 with more than two
constexpr uint32_t kTests = 125, kTestsQuad = 63;
void SplitTestsFirst(X86Context& ctx, uint8_t* base) {  // after imul eax, eax, 125
    if (g_quad) ctx.eax = ctx.eax / kTests * kTestsQuad;
}
bool SplitTestsFull(X86Context& ctx, uint8_t* base) {  // before cmp [esi+0x1DC], 125: true when this view has no more
    return g_quad && int32_t(X86_MEM32(ctx.esi + 0x1DC)) >= int32_t(kTestsQuad);
}
void SplitDebriefing(X86Context& ctx, uint8_t* base) { ctx.ecx = g_playing; }  // after mov ecx, 2: the players listed
