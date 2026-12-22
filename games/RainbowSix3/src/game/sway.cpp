// The weapon's inertia from the keyboard and mouse (2026-12-06). The first person weapon leans with the stick: each
// frame 0x16F1F0 (the weapon's, thiscall, 1 argument, ret 4) moves its m_fSmoothJoyStrafe / Move / Turn / LookUp
// (+0x4E0 / 4 / 8 / C) 0.33 of the way toward the raw sticks, globals 0x4DF1E8 strafe, 0x4DF1EC move, 0x4DF1F0 turn,
// 0x4DF1F4 look up (-1..1, written at 0x16D45D; also read by script natives at 0x20EBE8 / 0x20ECD8). A controller's
// thumb moves gradually, so the weapon swings softly. The mouse turns the view directly (mouse.cpp), so the turn
// globals stayed 0: no lean when looking. The keys jump to their level at once, so the lean snapped.
// Here, while the keyboard and mouse are in use, those globals are given eased values for the length of the weapon's
// call only (put back after it, so nothing else sees them): the mouse's turn rate as a stick (1 = the controller's
// fastest turn: xboxdynamic.umd m_afRotationControlPoints[10] 320 deg/s x m_fXSensitivityMultiplier 0.70 across,
// m_fRotationControlPoint 160 x 0.60 up and down) and the keys' direction, eased like a thumb.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <unordered_map>

#include "app/app.h"
#include "core/input.h"
#include "core/log.h"
#include "xdk/hle.h"

void KeyStick(float& strafe, float& move);  // movement.cpp: where the keys point the stick, 0 none

namespace {

constexpr uint32_t kRawStrafe = 0x4DF1E8;  // then move, turn, look up
constexpr float kFullTurn = 320.0f * 0.70f, kFullLookUp = 160.0f * 0.60f;  // degrees a second at a full stick
constexpr float kLookEase = 0.15f, kMoveEase = 0.15f;                      // seconds (m_fSmoothingTime 0.15)

float g_yaw = 0, g_pitch = 0;      // rotation units the mouse turned since the last update
float g_values[4] = {};            // eased: strafe, move, turn, look up
bool g_active = false;             // the keyboard and mouse in use

}  // namespace

// mouse.cpp: the units the mouse turned the view (yaw right +, pitch up +)
void SwayLook(int32_t yaw, int32_t pitch) {
    g_yaw += float(yaw);
    g_pitch += float(pitch);
}

// mouse.cpp: once each update of the player's viewport, in play
void SwayUpdate(bool play) {
    using Clock = std::chrono::steady_clock;
    static Clock::time_point last = Clock::now();
    Clock::time_point now = Clock::now();
    float dt = std::clamp(std::chrono::duration<float>(now - last).count(), 0.0005f, 0.1f);
    last = now;
    g_active = play && !input::UsingPad();
    float target[4] = {};
    if (g_active) {
        KeyStick(target[0], target[1]);
        target[2] = std::clamp(g_yaw * (360.0f / 65536.0f) / dt / kFullTurn, -1.0f, 1.0f);
        target[3] = std::clamp(g_pitch * (360.0f / 65536.0f) / dt / kFullLookUp, -1.0f, 1.0f);
    }
    g_yaw = g_pitch = 0;
    float move = 1.0f - std::exp(-dt / kMoveEase), look = 1.0f - std::exp(-dt / kLookEase);
    for (int i = 0; i < 4; i++) g_values[i] += (target[i] - g_values[i]) * (i < 2 ? move : look);
}

// The crosshair's size (2026-12-06): 0x16E860 (eax the weapon, edx the stick's owner) sets the weapon's +0x4A8 each
// frame from a byte at [edx+0x316], the stick's strength (0-255, 255 at the run threshold 0.90): under the dead zone
// the stationary size (+0x49C), up to ~0.82 a gentle slide to the walking size (+0x4A0), to 0.90 a steep one to the
// fast walking size (+0x4A4); stance and lean modifiers after (0x16E700). Measured: a controller's steps matched this
// within 0.001. The keys send the lowest step on every speed, so Space and walk drew the same circle (the user). For
// this call only the byte is scaled to the stick a thumb would hold for the key speed (movement.cpp KeyAim)
bool KeyAim(float& want, float& sent);  // movement.cpp
float KeyAimShare();                    // movement.cpp

X86_EXTERN_FUNC(__imp__sub_0016E860);
namespace {
void CrosshairSize(X86Context& ctx, uint8_t* base) {
    float want = 0, sent = 0;
    uint32_t owner = ctx.edx;
    if (!g_active || !owner || !KeyAim(want, sent)) {
        __imp__sub_0016E860(ctx, base);
        return;
    }
    uint8_t had = X86_MEM8(owner + 0x316);
    // a walking speed between: the game's circle for the slowest walk's stick (0.45) and for 250's (0.85), and this
    // speed's share between them (evenly by speed). Run twice: the call only sets the weapon's own sizes (+0x4A8..+0x4B0)
    float share = KeyAimShare();
    if (share > 0.0f && share < 1.0f) {
        uint32_t weapon = ctx.eax;
        auto size = [&](float stick, bool again) {
            X86_MEM8(owner + 0x316) = uint8_t(std::min(255.0f, std::round(float(had) * stick / sent)));
            X86Context keep = ctx;
            __imp__sub_0016E860(ctx, base);
            if (again) ctx = keep;  // the first run undone (its ret); the second is the call's own
            return float(X86_MEMF32(weapon + 0x4A8));
        };
        float slowest = size(0.45f, true);
        float walk = size(0.85f, false);
        X86_MEMF32(weapon + 0x4A8) = slowest + (walk - slowest) * share;
        X86_MEM8(owner + 0x316) = had;
        static float logged = -1;
        if (share != logged) {
            logged = share;
            LOGR("aim: walking share %.2f: circle %.4f (slowest %.4f, 250 %.4f)", share, slowest + (walk - slowest) * share, slowest, walk);
        }
        return;
    }
    X86_MEM8(owner + 0x316) = uint8_t(std::min(255.0f, std::round(float(had) * want / sent)));
    static uint8_t logged_had = 0, logged_now = 0;
    if (had != logged_had || X86_MEM8(owner + 0x316) != logged_now) {
        logged_had = had;
        logged_now = X86_MEM8(owner + 0x316);
        LOGR("aim: stick strength %u -> %u (keys %.2f, sent %.2f)", had, logged_now, want, sent);
    }
    __imp__sub_0016E860(ctx, base);
    X86_MEM8(owner + 0x316) = had;
}
}  // namespace

X86_FUNC(sub_0016E860) { CrosshairSize(ctx, base); }

X86_EXTERN_FUNC(__imp__sub_0016F1F0);
X86_FUNC(sub_0016F1F0) {
    if (!g_active) {
        __imp__sub_0016F1F0(ctx, base);
        return;
    }
    uint32_t had[4];
    for (int i = 0; i < 4; i++) {
        had[i] = X86_MEM32(kRawStrafe + 4 * i);
        X86_MEMF32(kRawStrafe + 4 * i) = g_values[i];
    }
    __imp__sub_0016F1F0(ctx, base);
    for (int i = 0; i < 4; i++) X86_MEM32(kRawStrafe + 4 * i) = had[i];
}

// The aim help at the Xbox's strength (user, 2026-12-22: the slowdown far stronger than on the Xbox, a running enemy
// could not be followed). It was made for a 4:3 picture and 30 frames a second:
// - the slowdown reads how near the seen enemies are to the crosshair, across the 640 wide picture: none from 180
//   pixels, down to a tenth of the turn at the middle. A wide view (widescreen.cpp) puts an enemy at the same angle
//   nearer the middle (16:9: 0.75), so it slowed more and from further off. Its 1/180 (0x494BB8, used by it alone)
//   is set to the view's share, and the two test areas by the crosshair (180 and 32 pixels each side) narrowed alike;
// - the strafe pull (0x20994F) moves the view 0.175 of the way to the enemy (and 0.005 to one side) each frame, with
//   no time in it: three times the pull at 90. Its turn is cut to the frame's share of a thirtieth of a second
float ViewShare();  // widescreen.cpp
X86_EXTERN_FUNC(sub_003B56E0);

namespace {
constexpr uint32_t kNearScale = 0x494BB8;  // 1 / 180
constexpr float kPull = 0.175f;             // m_fAimStrafeStickiness
float g_pulled = 0;                         // degrees since the last log line
float g_turn = 1;                           // the slowdown asked for last: the share of the turn kept

// the controller's strength (the overlay): the share of the Xbox's slowdown and strafe pull
float HelpShare() { return float(app::Get().pad_aim_strength) / 100.0f; }

bool AimHelp() { return input::UsingPad() ? app::Get().pad_aim_assist : app::Get().aim_assist; }

// a test area narrowed for its test: the rect set again, then put back (the pass uses it for every pawn)
void NarrowTest(X86Context& ctx, uint8_t* base, uint32_t rect) {
    float share = ViewShare();
    if (share > 0.99f && share < 1.01f) return;
    uint32_t left = X86_MEM32(rect), right = X86_MEM32(rect + 8);
    float middle = float(left + right) / 2, half = std::clamp(float(right - left) / 2 * share, 4.0f, middle);
    X86_MEM32(rect) = uint32_t(std::lround(middle - half));
    X86_MEM32(rect + 8) = uint32_t(std::lround(middle + half));
    X86Context keep = ctx;
    X86_PUSH32(rect);
    X86_PUSH32(0);
    X86_PUSH32(1);
    X86_PUSH32(0);  // the return address, popped by its ret
    sub_003B56E0(ctx, base);
    ctx = keep;
    X86_MEM32(rect) = left;
    X86_MEM32(rect + 8) = right;
}

// the pull's new yaw, from the pawn's own, as a frame of this length should have it
uint32_t PullForFrame(uint32_t from, uint32_t pulled, float dt) {
    float turn = float(int16_t(uint16_t(pulled - from)));
    float frames = std::clamp(dt * 30.0f, 0.02f, 3.0f);
    float share = (1.0f - std::pow(1.0f - kPull, frames)) / kPull;
    share *= HelpShare();
    g_pulled += std::fabs(turn * share) * (360.0f / 65536.0f);
    return from + uint32_t(int32_t(std::lround(turn * share)));
}

// twice a second with an enemy seen: what the help did (for the log, to 200 lines)
void LogHelp(uint32_t seen, bool by_crosshair) {
    static auto last = std::chrono::steady_clock::now();
    static int logged = 0;
    auto now = std::chrono::steady_clock::now();
    if (now - last < std::chrono::milliseconds(500) || logged >= 200) return;
    last = now;
    logged++;
    LOGR("aim: pad help: %u seen, turn at %.2f, one by the crosshair %d, strafe pull %.2f degrees, view share %.2f, strength %u", seen,
         g_turn, int(by_crosshair), g_pulled, ViewShare(), app::Get().pad_aim_strength);
    g_pulled = 0;
}
}  // namespace

// before each update of the stick (mouse.cpp): the slowdown the HUD worked out from the seen enemies, at the strength
// set. The update keeps min(1, [0x4BC048] + 0.1) of the turn, all of it at -1 (no enemy in view), and the HUD keeps its
// own running value apart ([0x4DFA18]), so each update starts from that one
void PadSlowdown(uint8_t* base) {
    g_turn = 1;
    if (!input::UsingPad() || X86_MEMF32(0x4BC048) == -1.0f) return;
    if (!app::Get().pad_aim_slow) {
        X86_MEMF32(0x4BC048) = -1.0f;
        return;
    }
    float turn = std::clamp(X86_MEMF32(0x4DFA18) + 0.1f, 0.0f, 1.0f);
    g_turn = 1.0f - HelpShare() * (1.0f - turn);
    X86_MEMF32(0x4BC048) = g_turn - 0.1f;
}
X86_EXTERN_FUNC(__imp__sub_003B54F0);
X86_FUNC(sub_003B54F0) {  // D3DDevice_BeginVisibilityTest
    if (X86_MEM32(ctx.esp) == 0x2C2EE0 && ctx.ebp < 2) NarrowTest(ctx, base, ctx.esp + 4 + 0x7C + ctx.ebp * 16);
    __imp__sub_003B54F0(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_002D8DD0);
X86_FUNC(sub_002D8DD0) {  // a direction's rotation, in the rotator at edi
    uint32_t from = X86_MEM32(ctx.esp), controller = ctx.ebp;
    __imp__sub_002D8DD0(ctx, base);
    if (from != 0x209B02) return;
    uint32_t pawn = X86_MEM32(controller + 0x344), level = X86_MEM32(0x4DF704);
    if (pawn && level)
        X86_MEM32(ctx.eax + 4) = PullForFrame(X86_MEM32(pawn + 0x1AC), X86_MEM32(ctx.eax + 4), X86_MEMF32(level + 0xB0));
}

// Auto-Aim off (the overlay: Settings::aim_assist for the keyboard and mouse, pad_aim_assist for a controller, on by
// default as on the Xbox; user 2026-12-11, 2026-12-22). The player's shot passes the weapon's m_fAutoAimRadius (+0x4A8, the circle) to GetFiringDirection,
// whose UpdateReticule calls 0x1A6B20 (edi the controller, the radius on the stack): it clears m_targetedActor
// (+0x620) and sets it to the nearest enemy in a cone of that radius whose line trace is clear (pawns from the
// visibility list below); the shot then goes at their head. Off: a cone of 0 and the target cleared after. Zeroing
// the weapon's radius between frames instead missed a burst's first shot, fired before the frame's weapon update
// (measured). The HUD's circle is left as it is
X86_EXTERN_FUNC(__imp__sub_001A6B20);
X86_FUNC(sub_001A6B20) {
    uint32_t controller = ctx.edi;
    bool off = !AimHelp() || (input::UsingPad() && !app::Get().pad_aim_head);
    if (off) X86_MEMF32(ctx.esp + 4) = 0.0f;
    __imp__sub_001A6B20(ctx, base);
    if (off) X86_MEM32(controller + 0x620) = 0;
}

// Which enemies the aim help may use (2026-12-11; true answers 2026-12-22, user: the controller tracks through walls).
// After drawing, 0x2C2850 draws a box around each pawn three times, each a visibility test (kind 0 within 180
// pixels of the crosshair across, 1 within 32, 2 the whole screen), and the level's 0x2BC600 reads them with 0x3B4320, the XDK's
// D3DDevice_GetVisibilityTestResult (index, &pixels, &time; stdcall, ret 0x0C; the original runs): kind 0 with more
// than 8 pixels goes in [level+0x7AB4] (count +0x7AB8, kept a third of a second), the pawns the lock 0x1A6B20 and
// the stick's slowdown use. The test's commands do reach the renderer, which counts the pixels and writes the report,
// a few frames later. From 2026-12-11 kind 0 was answered 64 pixels, taken for never answered: a pawn behind a wall
// counted as seen. Now the real count is used, and 0x2BC600 below waits for it. Logged as a pawn is seen or hidden
namespace {
constexpr uint32_t kTestsReady = 0x4DF3BC;  // the pass's flag
constexpr uint32_t kDevice = 0x3C5DD8, kReports = 0x7D0;  // the D3D device, its report blocks (256 of 16 bytes each)

// a test's report not yet written: its last word is -1 from the test's end until then
bool TestPending(uint8_t* base, uint32_t index) {
    uint32_t device = X86_MEM32(kDevice);
    uint32_t block = device ? X86_MEM32(device + kReports + (index >> 8) * 4) : 0;
    return block && X86_MEM32(block + (index & 0xFF) * 16 + 12) == 0xFFFFFFFF;
}

void LogSeen(uint32_t pawn, uint32_t pixels) {
    static std::unordered_map<uint32_t, bool> seen;
    static int logged = 0;
    bool now = pixels > 8;
    auto [it, fresh] = seen.try_emplace(pawn, now);
    if ((!fresh && it->second == now) || logged >= 80) return;
    it->second = now;
    logged++;
    LOGR("aim: pawn %08X %s (%u pixels)", pawn, now ? "seen" : "hidden", pixels);
}
}  // namespace

X86_EXTERN_FUNC(__imp__sub_003B4320);
X86_FUNC(sub_003B4320) {
    uint32_t from = X86_MEM32(ctx.esp), pixels = X86_MEM32(ctx.esp + 8);
    uint32_t entry = from == 0x2BC660 ? X86_MEM32(ctx.ebx + 0x7AA4) + ctx.esi * 8 : 0;  // the pass's {actor, kind}
    __imp__sub_003B4320(ctx, base);
    if (entry && pixels && ctx.eax == 0 && X86_MEM32(entry + 4) == 0) LogSeen(X86_MEM32(entry), X86_MEM32(pixels));
}
// ...and the flag that pass waits for (2026-12-11, measured: the test above was never asked for). 0x2C2850 queues
// three tests per actor ([level+0x7A94], count +0x7A98; kinds 0..2) and then calls 0x3BAF70, the XDK's
// D3DDevice_InsertCallback (type, callback, context; unnamed, the original runs): it puts the NV2A's callback command
// (method 0x1D8C) in the push buffer for the GPU to call 0x2BB2E0 when it gets there. No GPU runs that here, so the
// callback, which sets [0x4DF3BC] = 1 when the frame counters [0x4DF3C0] and [0x4DF214] agree, never ran, and 0x2BC600
// never read a test. Called at once here for that callback only: the draws before it are done on this side already
X86_EXTERN_FUNC(__imp__sub_003BAF70);
X86_EXTERN_FUNC(sub_002BB2E0);
X86_FUNC(sub_003BAF70) {
    uint32_t callback = X86_MEM32(ctx.esp + 8), context = X86_MEM32(ctx.esp + 12);
    __imp__sub_003BAF70(ctx, base);
    if (callback != 0x2BB2E0) return;
    uint32_t eax = ctx.eax;
    X86_PUSH32(context);
    X86_PUSH32(0);  // its return address, popped by its ret
    sub_002BB2E0(ctx, base);
    ctx.esp += 4;
    ctx.eax = eax;
    static bool told = false;
    if (!told) {
        told = true;
        LOGR("aim: visibility tests' callback run (flag %u)", X86_MEM32(0x4DF3BC));
    }
}

// The stick's strafe stickiness, not the mouse's (user 2026-12-11: the mouse stuck to enemies, Auto-Aim on or off;
// measured: the game turned the yaw up to 500 units a frame, only with an enemy seen, m_fAimStrafeStickiness 0 or
// not). The rotation update at 0x20990B, when [controller+0xE8]+0x3AA is set, the pawn strafes ([+0x460] not 0) and
// [level+0x7AC4] is set, rebuilds the view's direction from the pawn's facing and the strafe, blends it toward that
// enemy by m_fAimStrafeStickiness ([0x4DF730]+0x254, 0.175) and writes Rotation.Yaw (0x209B09): the mouse's turn
// overwritten. [level+0x7AC4] is the enemy by the crosshair, a kind-1 visibility test kept by this pass (0x2BC600,
// thiscall, the level its argument, ret 4), alive since the callback fix above, and read nowhere else. With the
// keyboard and mouse it is emptied after the pass, so that block never runs; a controller keeps it.
// Auto-Aim off with the keyboard and mouse is the game as it was before the visibility fixes (user 2026-12-11: "why
// can't off be truly off"): every list this pass keeps is emptied after it, the seen enemies [level+0x7AB4] (count
// +0x7AB8: the lock, the HUD's 0x235200, the stick friction) and the kind-2 list [level+0x7AD0] (count +0x7AD4: read
// at 0x1A0FDE, 0x22CB56) with the enemy by the crosshair. A controller's Auto-Aim off does the same
X86_EXTERN_FUNC(__imp__sub_002BC600);
X86_FUNC(sub_002BC600) {
    uint32_t level = X86_MEM32(ctx.esp + 4);
    // the pass drops a test not answered yet (on the Xbox its flag comes only once the GPU is past them all): the flag
    // is held back until every report is in, so this call only ages the lists. Not for ever, should one never come
    static uint32_t held = 0;
    bool hold = false;
    if (level && X86_MEM32(kTestsReady)) {
        uint32_t count = X86_MEM32(level + 0x7AA8);
        for (uint32_t i = 0; i < count && !hold; i++) hold = TestPending(base, i);
        if (hold && ++held > 60) {
            LOG_FIRST(4, "aim: visibility tests not answered in 60 frames, read as they are");
            hold = false;
        }
        if (!hold) held = 0;
    }
    if (hold) X86_MEM32(kTestsReady) = 0;
    __imp__sub_002BC600(ctx, base);
    if (hold) X86_MEM32(kTestsReady) = 1;
    if (!level) return;
    X86_MEMF32(kNearScale) = 1.0f / 180.0f / ViewShare();
    if (input::UsingPad() && AimHelp()) {
        if (uint32_t seen = X86_MEM32(level + 0x7AB8)) LogHelp(seen, X86_MEM32(level + 0x7AC4) != 0);
        if (!app::Get().pad_aim_follow) X86_MEM32(level + 0x7AC4) = 0;
        return;
    }
    X86_MEM32(level + 0x7AC4) = 0;
    if (!AimHelp()) {
        X86_MEM32(level + 0x7AB8) = 0;
        X86_MEM32(level + 0x7AD4) = 0;
    }
}
