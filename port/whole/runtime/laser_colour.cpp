// The laser sight's colour (wish of the project owner, 04.11.2026: CONTROLS, LASER SIGHT: Default (Red), Blue,
// Green, Yellow). Compiled with the game's flags into libre4_main; patch 0198 calls re4_laser_tint for the two
// effects the game makes for the sight each frame: the beam (EspDrawLaserLine, est 3, cEsp19: a GX line in the
// effect's colour) and the dot (drawPoint, est 0x50, its colour on the dot's texture).
//
// The game's red is a colour with a strong red part and a weaker white part: per colour (start, current and its
// change per frame) the white part w = (g + b) / 2 stays and the red part r - w goes into the chosen colour's
// direction, so brightness, fading and the white core are the game's own. "Default" (0) changes nothing: the
// picture is the game's, unchanged. Any thread sets it (re4_core_set_laser_colour); RE4_LASER_COLOUR=N at the
// start for the PC checks.
//
// (1.1.8, the project owner: with "Move and aim" the laser stayed put while Leon went up and down) The beams the
// player's sight made this frame are noted here too: move_aim_legs.cpp raises the body with the walk's bob only after
// the weapon's routine set the sight up (cPlayer::setLaserSight, from the gun's matrices before the bob), so the gun is
// drawn higher than the beam's start. re4_laser_lift puts the beam's start where the gun's muzzle is drawn; its end
// (the dot and the shots, cObjWep::m_ShotPos) stays as the game aimed it, so aiming is the same as before.
//
// (1.2.3, wish of the project owner, 01.12.2026) The aim sight: CONTROLS, "Aim sight": Laser beam (the game's, the
// default) / Laser dot (no beam) / Crosshair (a small crosshair where the aim ends, in the laser's colour; no beam, no
// dot; since 1.2.7 subtler, drawCross) / Off. Patch 0272 asks re4_laser_beam and re4_laser_dot in cObjWep's laser
// sight; the crosshair is drawn once a frame by re4_aim_sight_frame (from patch 0238's call after the HUD's move) as
// flat 2D quads in the HUD's table 0x13, as the enemy health bars (health_bars.cpp re4_hud_quads_*). The app sends
// colour | aim sight << 4 through re4_core_set_laser_colour (one setting, no new channel); RE4_LASER_MODE=N at the
// start for the PC checks.
//
// (1.3.6, a user's wish for low vision, the project owner's choice of 19.12.2026: "Normal / Stark", Strong with the
// values of the pictures' "Sehr stark") The laser's visibility: CONTROLS, "Laser visibility": Normal (the game's, the
// default) / Strong. Strong draws the beams of the player's sight three pixels of the game's picture wide and bright to
// their end (patch 0284 asks re4_laser_strong_beam in esp19.cpp's line; the game's line fades to black over its maximum
// length) and the dot three times as large at full brightness. With "Crosshair" and "Off" there is neither. The app sends it in bits 8..11 of the same setting
// (0 normal, as an app before 1.3.6 sends it; 1 strong); RE4_LASER_STRONG=1 at the start for the PC checks.
#include "types.h"
#include "global.h"
#include "esp.h"
#include "gx.h"
#include "trans.h"
#include "trans_ot.h"
#include "math_sub_decl.h"

#include <math.h>
#include <stdlib.h>

extern "C" void re4_log(const char* fmt, ...);
extern "C" int re4_hud_off_now(void);  // runtime/health_bars.cpp
extern "C" void re4_hud_quads_begin(f32 vw, f32 vh, int quads);
extern "C" void re4_hud_quad(f32 x0, f32 y0, f32 x1, f32 y1, u8 r, u8 g, u8 b, u8 a);
extern "C" void re4_hud_quads_end(void);

namespace {

volatile int gColour = -1;  // -1 not read yet; 0 default (red), 1 blue, 2 green, 3 yellow
volatile int gMode = -1;    // -1 not read yet; 0 laser beam (the game's), 1 laser dot, 2 crosshair, 3 off
volatile int gStrong = -1;  // (1.3.6) -1 not read yet; 0 normal (the game's), 1 strong

enum { kBeam = 0, kDot = 1, kCross = 2, kOff = 3 };

// (1.3.6) the laser's visibility: 1 strong
int strong()
{
    if (gStrong < 0) {
        const char* e = getenv("RE4_LASER_STRONG");
        gStrong = e && *e == '1' ? 1 : 0;
        if (gStrong)
            re4_log("laser visibility: strong (RE4_LASER_STRONG)");
    }
    return gStrong;
}

int mode()
{
    if (gMode < 0) {
        const char* e = getenv("RE4_LASER_MODE");
        gMode = e && *e >= '0' && *e <= '3' ? *e - '0' : kBeam;
        if (gMode)
            re4_log("aim sight: %d (RE4_LASER_MODE)", gMode);
    }
    return gMode;
}

// the crosshair's aim this frame (re4_laser_beam), drawn by re4_aim_sight_frame
Vec gCross;
bool gCrossOn;
unsigned gCrossShown;

struct Cross {
    f32 x, y;    // the aim's end in the viewport's units
    f32 vw, vh;  // the viewport
    u8 r, g, b;
};

// the crosshair in the laser's colour (Default red, Blue, Green, Yellow)
const u8 kCrossColour[4][3] = {{235, 38, 32}, {70, 150, 255}, {60, 235, 80}, {245, 220, 40}};

// (1.2.7, the project owner's choice "Vorschlag A", 04.12.2026: smaller and subtler, as his sample picture) Four short
// arms with an open middle and a one-unit dot, 11 units across: an arm 1 unit thick and 3 long, 2 units from the dot;
// slightly see-through (alpha 205) and a faint dark frame of one unit around each arm (alpha 70, no corners) so it
// stays visible on bright walls. Every edge is on whole units, the aim's pixel the middle (one unit is one pixel of
// the game's picture at 1x): nothing falls on half a pixel, so at 1x, 2x, 3x, 4x the shape stays the same while the
// aim moves. Until 1.2.6: a plus of arms 5 and 1.2 units thick at the aim's exact point, alpha 225, a dark edge 0.7.
const f32 kGap = 2.0f, kArm = 3.0f;
const u8 kArmA = 205, kDotA = 205, kFrameA = 70;

// a box's frame: one unit on each side, no corners
void frame(f32 x0, f32 y0, f32 x1, f32 y1)
{
    re4_hud_quad(x0, y0 - 1.0f, x1, y0, 0, 0, 0, kFrameA);
    re4_hud_quad(x0, y1, x1, y1 + 1.0f, 0, 0, 0, kFrameA);
    re4_hud_quad(x0 - 1.0f, y0, x0, y1, 0, 0, 0, kFrameA);
    re4_hud_quad(x1, y0, x1 + 1.0f, y1, 0, 0, 0, kFrameA);
}

void drawCross(void* data)
{
    const Cross* c = (const Cross*) data;
    if (!c) {
        return;
    }
    const f32 px = floorf(c->x), py = floorf(c->y);  // the aim's pixel
    // the arms: up, down, left, right
    const f32 box[4][4] = {
        {px, py - kGap - kArm, px + 1.0f, py - kGap},
        {px, py + 1.0f + kGap, px + 1.0f, py + 1.0f + kGap + kArm},
        {px - kGap - kArm, py, px - kGap, py + 1.0f},
        {px + 1.0f + kGap, py, px + 1.0f + kGap + kArm, py + 1.0f},
    };
    re4_hud_quads_begin(c->vw, c->vh, 4 * 4 + 4 + 1);
    for (const auto& b : box) {
        frame(b[0], b[1], b[2], b[3]);
    }
    for (const auto& b : box) {
        re4_hud_quad(b[0], b[1], b[2], b[3], c->r, c->g, c->b, kArmA);
    }
    re4_hud_quad(px, py, px + 1.0f, py + 1.0f, c->r, c->g, c->b, kDotA);
    re4_hud_quads_end();
}

// (1.1.8) this frame's beams of the sight and their start as the game made it (re4_laser_lift)
struct Beam {
    cEsp* esp;
    Vec start;
};
const int kBeams = 4;  // (rooms 22C and 228 draw the beam twice)
Beam gBeams[kBeams];
int gBeamCount;
// (1.3.6) the beams of the sight the frame's drawing shows (re4_laser_strong_beam): re4_laser_lift keeps the frame's
// gBeams here when it empties that list, before the effects are drawn
const cEsp* gSight[kBeams];
int gSightCount;
unsigned gStrongDrawn;  // beams drawn strong (the log: the first)
bool gNoLift;  // RE4_LASER_NO_LIFT=1 (PC comparisons): the beam as before 1.1.8
bool gNoLiftRead;
unsigned gLifted;  // frames lifted (the log: the first)

// the chosen colour's direction (its brightest part 1)
const float kTint[4][3] = {
    {1.0f, 0.0f, 0.0f},
    {0.25f, 0.55f, 1.0f},
    {0.2f, 1.0f, 0.25f},
    {1.0f, 0.9f, 0.1f},
};

int colour()
{
    if (gColour < 0) {
        const char* e = getenv("RE4_LASER_COLOUR");
        gColour = e && *e >= '0' && *e <= '3' ? *e - '0' : 0;
        if (gColour)
            re4_log("laser sight: colour %d (RE4_LASER_COLOUR)", gColour);
    }
    return gColour;
}

void tint(f32& r, f32& g, f32& b, const float* t)
{
    const f32 w = (g + b) * 0.5f, red = r - w;
    r = w + red * t[0];
    g = w + red * t[1];
    b = w + red * t[2];
}

u8 clamp8(f32 v)
{
    return v <= 0.0f ? 0 : v >= 255.0f ? 255 : (u8) (v + 0.5f);
}

unsigned gLogged;

}  // namespace

extern "C" {

// The colour in bits 0..3, the aim sight in bits 4..7 (1.2.3; 0 the laser beam, as an app before 1.2.3 sends it), the
// visibility in bits 8..11 (1.3.6; 0 normal, as an app before 1.3.6 sends it; 1 strong)
void re4_core_set_laser_colour(int c)
{
    const int colourWanted = c & 15, modeWanted = (c >> 4) & 15, strongWanted = (c >> 8) & 15;
    const int want = colourWanted <= 3 ? colourWanted : 0;
    const int wantMode = modeWanted <= 3 ? modeWanted : kBeam;
    const int wantStrong = strongWanted == 1 ? 1 : 0;
    if (gStrong != wantStrong)
        re4_log("laser visibility: %s", wantStrong ? "strong" : "normal");
    gStrong = wantStrong;
    if (gColour != want)
        re4_log("laser sight: colour %d", want);
    gColour = want;
    if (gMode != wantMode)
        re4_log("aim sight: %s", wantMode == kBeam ? "laser beam" : wantMode == kDot ? "laser dot" :
                                 wantMode == kCross ? "crosshair" : "off");
    gMode = wantMode;
}

// Patch 0272: the beam drawn (1) with "Laser beam"; with "Crosshair" the aim's end noted for re4_aim_sight_frame
int re4_laser_beam(const Vec* aim)
{
    const int m = mode();
    if (m == kCross && aim) {
        gCross = *aim;
        gCrossOn = true;
    }
    return m == kBeam;
}

// Patch 0272: the dot drawn (1) with "Laser beam" and "Laser dot"
int re4_laser_dot(void)
{
    const int m = mode();
    return m == kBeam || m == kDot;
}

// Patch 0272: with "Laser dot" the dot also on the scenery (the game draws it on enemies only; without the beam the
// aim would show nowhere else)
int re4_laser_dot_on_scenery(void)
{
    return mode() == kDot;
}

// Once a game frame after the HUD's move (health_bars.cpp re4_health_bars_call): the crosshair of the laser sight set
// up this frame, at the aim's end on the screen
void re4_aim_sight_frame(void)
{
    if (!gCrossOn) {
        return;
    }
    gCrossOn = false;
    if (mode() != kCross || !pG || re4_hud_off_now()) {
        return;
    }
    Vec scr;
    if (!GetScreenPos(&gCross, &scr)) {
        return;  // behind the camera
    }
    f32 vp[6];
    GXGetViewportv(vp);
    const f32 vw = vp[2] > 1.0f ? vp[2] : 512.0f, vh = vp[3] > 1.0f ? vp[3] : 448.0f;
    const f32 x = scr.x - vp[0], y = scr.y - vp[1];
    if (!(x > 0.0f && x < vw && y > 0.0f && y < vh)) {
        return;
    }
    Cross* c = (Cross*) GetPrimBuff(sizeof(Cross));
    if (!c) {
        return;
    }
    c->x = x;
    c->y = y;
    c->vw = vw;
    c->vh = vh;
    const u8* rgb = kCrossColour[colour()];
    c->r = rgb[0];
    c->g = rgb[1];
    c->b = rgb[2];
    AddOtDirect(0x13, c, (void (*)()) drawCross, 0xFFFF, 0x1000, 0, 0.0f);
    if (gCrossShown++ == 0)
        re4_log("aim sight: the crosshair at %.0f %.0f of %.0fx%.0f", (double) x, (double) y, (double) vw,
                (double) vh);
}

// Patch 0198: the beam (dot 0) or the dot (dot 1) the game just made.
void re4_laser_tint(cEsp* esp, int dot)
{
    // (1.3.6) "Strong": the dot three times as large and at full brightness (its brightest part 255, opaque), before
    // the chosen colour turns it
    if (esp && dot && strong()) {
        esp->m_Size_base_x *= 3.0f;
        esp->m_Size_base_y *= 3.0f;
        f32 top = esp->m_Col_r > esp->m_Col_g ? esp->m_Col_r : esp->m_Col_g;
        top = top > esp->m_Col_b ? top : esp->m_Col_b;
        if (top > 1.0f) {
            const f32 k = 255.0f / top;
            esp->m_Col_r *= k;
            esp->m_Col_g *= k;
            esp->m_Col_b *= k;
        }
        esp->m_Col_a = 255.0f;
    }
    if (esp && !dot && gBeamCount < kBeams) {
        gBeams[gBeamCount].esp = esp;
        gBeams[gBeamCount].start = esp->m_Pos;
        gBeamCount++;
    }
    const int c = colour();
    if (!esp || c == 0)
        return;
    const float* t = kTint[c];
    if (gLogged < 2) {
        gLogged++;
        re4_log("laser sight: %s (est 0x%x, type %u) colour %.0f %.0f %.0f %.0f, change %.1f %.1f %.1f, start %u %u %u",
                dot ? "dot" : "beam", (unsigned) esp->m_Id, (unsigned) esp->m_Type, (double) esp->m_Col_r,
                (double) esp->m_Col_g, (double) esp->m_Col_b, (double) esp->m_Col_a, (double) esp->m_Col_d_r,
                (double) esp->m_Col_d_g, (double) esp->m_Col_d_b, (unsigned) esp->m_Col_start_r,
                (unsigned) esp->m_Col_start_g, (unsigned) esp->m_Col_start_b);
    }
    tint(esp->m_Col_r, esp->m_Col_g, esp->m_Col_b, t);
    tint(esp->m_Col_d_r, esp->m_Col_d_g, esp->m_Col_d_b, t);
    f32 r = esp->m_Col_start_r, g = esp->m_Col_start_g, b = esp->m_Col_start_b;
    tint(r, g, b, t);
    esp->m_Col_start_r = clamp8(r);
    esp->m_Col_start_g = clamp8(g);
    esp->m_Col_start_b = clamp8(b);
}

// (1.1.8) re4_move_aim_legs, once a frame after the player's routine: the body was raised by `dy` (the walk's bob, 0
// when it did not move him): the start of the beams the sight made in the routine goes up with the gun. Only beams
// still as the game made them (a beam made elsewhere since is left alone); not the bows' (their line starts at the
// camera, getMarkerPos). Then the list is empty for the next frame.
void re4_laser_lift(float dy)
{
    if (!gNoLiftRead) {
        gNoLiftRead = true;
        const char* e = getenv("RE4_LASER_NO_LIFT");
        gNoLift = e && *e == '1';
    }
    const bool bow = pG && (pG->weapon_no == 9 || pG->weapon_no == 10);
    if (dy != 0.0f && !gNoLift && !bow) {
        for (int i = 0; i < gBeamCount; i++) {
            Beam& b = gBeams[i];
            if (b.esp->m_Pos.x == b.start.x && b.esp->m_Pos.y == b.start.y && b.esp->m_Pos.z == b.start.z) {
                b.esp->m_Pos.y += dy;
                if (gLifted++ == 0) {
                    re4_log("laser sight: the beam's start follows the body's bob while moving with the aim (%.1f)",
                            (double) dy);
                }
            }
        }
    }
    // (1.3.6) the beams the drawing shows (re4_laser_strong_beam), until the next frame's
    for (int i = 0; i < gBeamCount; i++) {
        gSight[i] = gBeams[i].esp;
    }
    gSightCount = gBeamCount;
    gBeamCount = 0;
}

// Patch 0284 (esp19.cpp, the drawing of an est-3 line): 1 when the line is a beam of the player's sight and the laser is
// "Strong" (1.3.6): it is then drawn three pixels of the game's picture wide and bright to its end. Other lines (the
// game's other lasers, EspDrawLaserLine2) stay the game's.
int re4_laser_strong_beam(const cEsp* esp)
{
    if (!esp || !strong()) {
        return 0;
    }
    for (int i = 0; i < gSightCount; i++) {
        if (gSight[i] == esp) {
            if (gStrongDrawn++ == 0) {
                re4_log("laser visibility: the sight's beam drawn strong");
            }
            return 1;
        }
    }
    return 0;
}

}  // extern "C"
