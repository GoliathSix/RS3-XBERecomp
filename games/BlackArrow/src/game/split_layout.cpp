// Split screen side by side (Settings::split_layout), and the HUD of every view that is not one of the Xbox's two
// bands. The game lays its split screen HUD out on the whole 640x480 picture, each player's part in a band 240 high.
// Here each player gets the single player layout (the hooks at the end change the bands' constants), drawn into their
// own part: the 640 units across fill it, and the pieces keep their shape, moved to its top, middle or bottom.
#include "app/app.h"
#include "split_screen.h"

namespace split {
bool g_side = false;
}
using split::g_quad;
using split::g_side;

namespace {
constexpr uint32_t kViewport = 0x84;                            // canvas: its viewport
constexpr uint32_t kPlayer = 0x320, kRender = 0x28C;            // viewport: player 0/1, render interface
constexpr uint32_t kVerts = 0x9C, kCount = 0x98, kStride = 24;  // batch: vertices x y z colour u v
int g_mode = 0;  // 0 not the HUD, 1 the HUD (pieces moved here), 2 the radar (moved by its viewport),
                 // 3 drawn by the game's scripts (the crosshair), in the player's band of the stacked picture
uint32_t g_player = 0;
uint32_t g_client = 0;     // guest: the object with the views, +0x30 their list, +0x34 how many
float g_k = 1;             // 4:3 over the frame's shape
float g_sx = 1, g_sy = 1;  // the HUD's size in the half, of the half's width and height
uint32_t g_begins = 0;

struct Saved {
    uint32_t eax, ecx, edx, esp;
    X86Xmm x0, x1, x2, x3;
    explicit Saved(X86Context& c)
        : eax(c.eax), ecx(c.ecx), edx(c.edx), esp(c.esp), x0(c.xmm[0]), x1(c.xmm[1]), x2(c.xmm[2]), x3(c.xmm[3]) {}
    void Restore(X86Context& c) const {
        c.eax = eax, c.ecx = ecx, c.edx = edx, c.esp = esp;
        c.xmm[0] = x0, c.xmm[1] = x1, c.xmm[2] = x2, c.xmm[3] = x3;
    }
};

}  // namespace

X86_EXTERN_FUNC(__imp__sub_002D9640);
X86_EXTERN_FUNC(__imp__sub_002D9620);
X86_EXTERN_FUNC(__imp__sub_00207B30);
X86_EXTERN_FUNC(__imp__sub_002687A0);
X86_EXTERN_FUNC(__imp__sub_00269B10);
X86_EXTERN_FUNC(__imp__sub_00332BF0);
X86_EXTERN_FUNC(sub_0045A230);  // SetViewport
X86_EXTERN_FUNC(sub_000521A0);  // the port's widened projection

namespace {
// the frame's shape: a square projection through the port comes back narrowed by 4:3 over the frame's
void Measure(X86Context& ctx, uint8_t* base) {
    Saved s(ctx);
    ctx.esp -= 0x400;
    uint32_t m = ctx.esp + 0x100;
    ctx.eax = m;
    ctx.xmm[0].f[0] = 1, ctx.xmm[1].f[0] = 100;
    X86_MEMF32(ctx.esp + 8) = 1;
    X86_MEMF32(ctx.esp + 4) = 1;
    X86_MEMF32(ctx.esp) = 0.7853982f;
    X86_PUSH32(0x1E51FDu);
    sub_000521A0(ctx, base);
    float a = X86_MEMF32(m), b = X86_MEMF32(m + 0x14), k = b != 0 ? a / b : 1;
    s.Restore(ctx);
    if (!(k > 0.2f && k < 1.01f)) k = 1;
    g_k = k;
    if (g_quad)
        g_sx = k, g_sy = 1;  // a quarter has the whole picture's shape
    else
        g_sy = k > 0.5f ? 0.5f / k : 1, g_sx = k < 0.5f ? k / 0.5f : 1;
}

void SetView(X86Context& ctx, uint8_t* base, float x, float y, float w, float h) {
    Saved s(ctx);
    ctx.esp -= 0x400;
    uint32_t v = ctx.esp + 0x100;
    X86_MEM32(v) = uint32_t(x + 0.5f);
    X86_MEM32(v + 4) = uint32_t(y + 0.5f);
    X86_MEM32(v + 8) = uint32_t(w + 0.5f);
    X86_MEM32(v + 12) = uint32_t(h + 0.5f);
    X86_MEMF32(v + 16) = 0;
    X86_MEMF32(v + 20) = 1;
    X86_PUSH32(v);
    X86_PUSH32(0x332966u);
    sub_0045A230(ctx, base);
    s.Restore(ctx);
}

struct Box {
    float x, y, w, h;
};
Box Of(uint32_t player) {
    return g_quad ? Box{320.0f * (player & 1), 240.0f * (player >> 1), 320, 240} : Box{320.0f * player, 0, 320, 480};
}

void Render(X86Context& ctx, uint8_t* base, uint32_t ri, uint32_t slot) {  // a render interface call with no arguments
    Saved s(ctx);
    ctx.ecx = ri;
    uint32_t t = X86_MEM32(X86_MEM32(ri) + slot);
    X86_PUSH32(0x2D9657u);
    x86_icall(ctx, base, t);
    s.Restore(ctx);
}
}  // namespace

// the game lays its two views out: the choice taken here, so views and HUD always agree
X86_EXTERN_FUNC(__imp__sub_0029F690);
X86_FUNC(sub_0029F690) {
    g_side = app::Get().split_layout == app::kSplitSide;
    g_client = ctx.ecx;
    __imp__sub_0029F690(ctx, base);
}

// as each HUD is drawn: a choice changed since is laid out as 0x29F690 would have. The pause menu keeps player 1's view
// and puts it back as it closes, so a view in the other layout is looked for every time, not only at the change
static void Relayout(uint8_t* base) {
    if (g_quad && X86_MEM32(split::kOn)) {
        g_side = true;
        split::PlaceQuarters(base);
        return;
    }
    if (!X86_MEM32(split::kOn) || !g_client || X86_MEM32(g_client + 0x34) != 2) return;
    g_side = app::Get().split_layout == app::kSplitSide;
    for (uint32_t i = 0; i < 2; i++) {
        uint32_t v = X86_MEM32(X86_MEM32(g_client + 0x30) + i * 4);
        auto is = [&](uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
            return X86_MEM32(v + 0xA8) == x && X86_MEM32(v + 0xAC) == y && X86_MEM32(v + 0x90) == w &&
                   X86_MEM32(v + 0x94) == h;
        };
        if (g_side ? !is(0, i * 240, 640, 240) : !is(i * 320, 0, 320, 480)) continue;
        X86_MEM32(v + 0xA8) = g_side ? i * 320 : 0;
        X86_MEM32(v + 0xAC) = g_side ? 0 : i * 240;
        X86_MEM32(v + 0x90) = g_side ? 320 : 640;
        X86_MEM32(v + 0x94) = g_side ? 480 : 240;
    }
}

// the canvas made the whole 640x480 picture: from the HUD, that picture is the player's half
X86_FUNC(sub_002D9640) {
    uint32_t from = X86_MEM32(ctx.esp), view = X86_MEM32(ctx.ecx + kViewport);
    uint32_t player = X86_MEM32(view + kPlayer);
    split::PlayersTick(ctx, base);
    if (!g_mode) Relayout(base);
    __imp__sub_002D9640(ctx, base);
    bool script = from == 0x2D990Au;  // the scripts' call for the same
    if (!g_side || !X86_MEM32(split::kOn) || !(script || (from >= 0x2065A0u && from < 0x2118B0u)) || player > 3) return;
    if (g_begins % 64 == 0) Measure(ctx, base);
    g_begins++;
    g_mode = script ? 3 : 1;
    g_player = player;
    Box b = Of(player);
    SetView(ctx, base, b.x, b.y, b.w, b.h);
}

X86_FUNC(sub_002D9620) {
    __imp__sub_002D9620(ctx, base);
    g_mode = 0;
}

// the radar: drawn in the view itself, for a view 640 wide. Given that picture, in the half's bottom right
X86_FUNC(sub_00207B30) {
    uint32_t view = X86_MEM32(ctx.esp + 8), player = view ? X86_MEM32(view + kPlayer) : 4;
    if (!g_side || !X86_MEM32(split::kOn) || player > 3 || g_mode) return __imp__sub_00207B30(ctx, base);
    if (g_begins == 0) Measure(ctx, base);
    // its height, which only ever slides down to rest: player 1's rests lower with the views one above the other (378)
    float& y = *(float*)(base + ctx.ecx + 0x508);
    if (y > 360) y = 360;
    uint32_t ri = X86_MEM32(view + kRender);
    Render(ctx, base, ri, 0x80);
    g_mode = 2;
    g_player = player;
    Box b = Of(player);
    SetView(ctx, base, b.x + b.w * (1 - g_sx), b.y + b.h * (1 - g_sy), b.w * g_sx, b.h * g_sy);
    __imp__sub_00207B30(ctx, base);
    g_mode = 0;
    Render(ctx, base, ri, 0x84);
}

// 2D drawn in a player's view itself (the weapon wheel): that view is 320 units wide, the whole picture 640
static bool InView(uint8_t* base, uint32_t m) {
    return !g_mode && g_side && X86_MEM32(split::kOn) && X86_MEMF32(m) > 0.0062f && X86_MEMF32(m) < 0.0063f;
}

// The runtime moves flat 2D about for a wide frame, taking the frame for one view (gpu/screen2d.cpp). The HUD here is
// placed already: its projection times two, every term, draws the same and is not taken for one
X86_FUNC(sub_00332BF0) {
    uint32_t m = X86_MEM32(ctx.esp + 8);
    if (X86_MEM32(ctx.esp + 4) == 2 && (g_mode || InView(base, m)) && X86_MEMF32(m + 12) == 0 &&
        X86_MEMF32(m + 28) == 0 && X86_MEMF32(m + 44) == 0 && X86_MEMF32(m + 60) == 1) {
        uint32_t copy = ctx.esp - 0x400;
        for (uint32_t i = 0; i < 64; i += 4) X86_MEMF32(copy + i) = X86_MEMF32(m + i) * 2;
        X86_MEM32(ctx.esp + 8) = copy;
    }
    __imp__sub_00332BF0(ctx, base);
}

// the line between the views: along the half's inner side
X86_FUNC(sub_00269B10) {
    if (X86_MEM32(ctx.esp) == 0x2116B9u && g_side && X86_MEM32(split::kOn)) {
        X86_MEMF32(ctx.esp + 4) = g_player ? 0.0f : 638.0f;
        X86_MEMF32(ctx.esp + 8) = 0;
        X86_MEMF32(ctx.esp + 12) = g_player ? 2.0f : 640.0f;
        X86_MEMF32(ctx.esp + 16) = 480;
    }
    if (X86_MEM32(ctx.esp) == 0x2116B9u && g_quad && X86_MEM32(split::kOn)) {  // and across, along the inner side
        uint32_t sp = ctx.esp;
        float args[4] = {0, g_player > 1 ? 0.0f : 476.0f, 640, g_player > 1 ? 4.0f : 480.0f};
        Saved s(ctx);
        uint32_t b = ctx.ebx, si = ctx.esi, di = ctx.edi, bp = ctx.ebp;
        ctx.esp -= 0x80;
        for (uint32_t i = 0; i < 0x40; i += 4) X86_MEM32(ctx.esp + i) = X86_MEM32(sp + i);
        for (uint32_t i = 0; i < 4; i++) X86_MEMF32(ctx.esp + 4 + i * 4) = args[i];
        __imp__sub_00269B10(ctx, base);
        s.Restore(ctx), ctx.ebx = b, ctx.esi = si, ctx.edi = di, ctx.ebp = bp;
        if (g_player == 2 && X86_MEM32(g_quad + 0x34) == 3) {  // three play: the last quarter is nobody's, so black
            Box q = Of(3), own = Of(2);
            SetView(ctx, base, q.x, q.y, q.w, q.h);
            uint32_t ri = X86_MEM32(X86_MEM32(X86_MEM32(g_quad + 0x30) + 8) + 0x28C);
            const uint32_t clear[6] = {1,          0, 0,
                                       0x3F800000, 0, 0xFFFFFFFF};  // the colour only, at once (2D waits its turn)
            for (int i = 5; i >= 0; i--) X86_PUSH32(clear[i]);
            ctx.ecx = ri;
            X86_PUSH32(0x2AFB50u);
            x86_icall(ctx, base, X86_MEM32(X86_MEM32(ri) + 0x10));
            s.Restore(ctx), ctx.ebx = b, ctx.esi = si, ctx.edi = di, ctx.ebp = bp;
            SetView(ctx, base, own.x, own.y, own.w, own.h);
        }
        X86_MEMF32(ctx.esp + 4) = g_player & 1 ? 0.0f : 637.0f, X86_MEMF32(ctx.esp + 12) = g_player & 1 ? 3.0f : 640.0f;
    }
    __imp__sub_00269B10(ctx, base);
}

// a batch of 2D about to be drawn, two triangles a piece
X86_FUNC(sub_002687A0) {
    uint32_t batch = ctx.esi, n = X86_MEM32(batch + kCount);
    if (g_side && X86_MEM32(split::kOn) && n <= 0x90 && int32_t(X86_MEM32(batch + 0xC)) > 0) {
        uint32_t step = n % 6 == 0 ? 6 : n;
        bool inview = InView(base, batch + 0x54);
        for (uint32_t i = 0; i < n; i += step) {
            uint32_t v = batch + kVerts + i * kStride;
            float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
            for (uint32_t j = 0; j < step; j++) {
                float x = X86_MEMF32(v + j * kStride), y = X86_MEMF32(v + j * kStride + 4);
                x0 = x < x0 ? x : x0, x1 = x > x1 ? x : x1;
                y0 = y < y0 ? y : y0, y1 = y > y1 ? y : y1;
            }
            if (g_mode == 3) {
                float top = g_player == 1 ? 240.0f : 0.0f, mid = (y0 + y1) / 2 - top;
                bool whole = x1 - x0 >= 540 && y1 - y0 >= 200;  // the scope's picture: over the whole view
                for (uint32_t j = 0; j < step; j++) {
                    float& x = *(float*)(base + v + j * kStride);
                    float& y = *(float*)(base + v + j * kStride + 4);
                    float in = y - top;
                    y = whole       ? in * 2
                        : mid < 30  ? in * g_sy
                        : mid > 210 ? 480 - (240 - in) * g_sy
                                    : 240 + (in - 120) * g_sy;
                    if (!whole) x = 320 + (x - 320) * g_sx;
                }
                continue;
            }
            if (inview && x1 - x0 < 300)  // one piece to the eye, so all of it about the view's middle
                for (uint32_t j = 0; j < step; j++)
                    X86_MEMF32(v + j * kStride) = 160 + (X86_MEMF32(v + j * kStride) - 160) * g_k;
            if (g_mode != 1) continue;
            float cx = (x0 + x1) / 2, cy = (y0 + y1) / 2;
            bool wide = x1 - x0 >= 540, tall = y1 - y0 >= 300;  // a layer over the view stays one
            // a message's letters are pieces of their own: in the narrower view they stay together, about its middle
            float ax = g_quad && cy < 330 && !tall ? 320.0f
                       : cx < 213                  ? 0.0f
                       : cx > 427                  ? 640.0f
                                                   : 320.0f,
                  ay = cy < 150   ? 0.0f
                       : cy > 330 ? 480.0f
                                  : 240.0f;
            for (uint32_t j = 0; j < step; j++) {
                uint32_t p = v + j * kStride;
                if (!wide) X86_MEMF32(p) = ax + (X86_MEMF32(p) - ax) * g_sx;
                if (!tall) X86_MEMF32(p + 4) = ay + (X86_MEMF32(p + 4) - ay) * g_sy;
            }
        }
    }
    __imp__sub_002687A0(ctx, base);
}

// ---- [[hook]]s of config/game.toml, each after the instruction it names: side by side takes the single player place

void SplitNameTop(X86Context& ctx, uint8_t* base) {  // mov [esp+0x4C], 0x8A
    if (g_side) X86_MEM32(ctx.esp + 0x4C) = 0x168;
}
void SplitNameBand(X86Context& ctx, uint8_t* base) {  // eax = player * 240 - 120
    if (g_side) ctx.eax = 0;
}
void SplitPanelTop(X86Context& ctx, uint8_t* base) {  // add [esi+0x4E4], 0xDE
    if (g_side) X86_MEM32(ctx.esi + 0x4E4) -= 0xDE;
}
void SplitMessageTop(X86Context& ctx, uint8_t* base) {  // subss xmm0, [0x5557F8]
    if (g_side) ctx.xmm[0].f[0] += X86_MEMF32(0x5557F8) - X86_MEMF32(0x555064);
}
void SplitRadarTop(X86Context& ctx, uint8_t* base) {  // subss xmm2, [0x5557F8]
    if (g_side) ctx.xmm[2].f[0] += X86_MEMF32(0x5557F8) - X86_MEMF32(0x555064);
}
void SplitHudBottom(X86Context& ctx, uint8_t* base) {  // mov edx, 0x17A
    if (g_side) ctx.edx = 0x168;
}
void SplitWheelMiddle(X86Context& ctx,
                      uint8_t* base) {  // movss xmm0, [0x5555DC] and [0x5554A8]: the two bands' middles
    if (g_side) ctx.xmm[0].f[0] = X86_MEMF32(0x5552A8);
}
// 0x29F690, the views' places: x of the second, its y and both heights, the y stored, both widths
void SplitViewX(X86Context& ctx, uint8_t* base) {
    if (g_side) X86_MEM32(ctx.eax + 0xA8) = 320;
}
void SplitViewHeight(X86Context& ctx, uint8_t* base) {
    if (g_side) ctx.eax = 480;
}
void SplitViewY(X86Context& ctx, uint8_t* base) {
    if (g_side) X86_MEM32(ctx.ecx + 0xAC) = 0;
}
void SplitViewWidth(X86Context& ctx, uint8_t* base) {
    if (g_side) ctx.ecx = 320;
}
