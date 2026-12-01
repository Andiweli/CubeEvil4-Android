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
// default) / Laser dot (no beam) / Crosshair (a small plus where the aim ends, in the laser's colour; no beam, no dot)
// / Off. Patch 0272 asks re4_laser_beam and re4_laser_dot in cObjWep's laser sight; the crosshair is drawn once a frame
// by re4_aim_sight_frame (from patch 0238's call after the HUD's move) as a flat 2D plus in the HUD's table 0x13, as
// the enemy health bars (health_bars.cpp re4_hud_quads_*). The app sends colour | aim sight << 4 through
// re4_core_set_laser_colour (one setting, no new channel); RE4_LASER_MODE=N at the start for the PC checks.
#include "types.h"
#include "global.h"
#include "esp.h"
#include "gx.h"
#include "trans.h"
#include "trans_ot.h"
#include "math_sub_decl.h"

#include <stdlib.h>

extern "C" void re4_log(const char* fmt, ...);
extern "C" int re4_hud_off_now(void);  // runtime/health_bars.cpp
extern "C" void re4_hud_quads_begin(f32 vw, f32 vh, int quads);
extern "C" void re4_hud_quad(f32 x0, f32 y0, f32 x1, f32 y1, u8 r, u8 g, u8 b, u8 a);
extern "C" void re4_hud_quads_end(void);

namespace {

volatile int gColour = -1;  // -1 not read yet; 0 default (red), 1 blue, 2 green, 3 yellow
volatile int gMode = -1;    // -1 not read yet; 0 laser beam (the game's), 1 laser dot, 2 crosshair, 3 off

enum { kBeam = 0, kDot = 1, kCross = 2, kOff = 3 };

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

// the plus in the laser's colour (Default red, Blue, Green, Yellow), a thin dark edge so it shows on bright walls too
const u8 kCrossColour[4][3] = {{235, 38, 32}, {70, 150, 255}, {60, 235, 80}, {245, 220, 40}};

void drawCross(void* data)
{
    const Cross* c = (const Cross*) data;
    if (!c) {
        return;
    }
    const f32 arm = 5.0f, half = 0.6f, edge = 0.7f;  // in the 512 units of the game's screen
    re4_hud_quads_begin(c->vw, c->vh, 4);
    re4_hud_quad(c->x - arm - edge, c->y - half - edge, c->x + arm + edge, c->y + half + edge, 0, 0, 0, 90);
    re4_hud_quad(c->x - half - edge, c->y - arm - edge, c->x + half + edge, c->y + arm + edge, 0, 0, 0, 90);
    re4_hud_quad(c->x - arm, c->y - half, c->x + arm, c->y + half, c->r, c->g, c->b, 225);
    re4_hud_quad(c->x - half, c->y - arm, c->x + half, c->y + arm, c->r, c->g, c->b, 225);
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

// The colour in bits 0..3, the aim sight in bits 4..7 (1.2.3; 0 the laser beam, as an app before 1.2.3 sends it)
void re4_core_set_laser_colour(int c)
{
    const int colourWanted = c & 15, modeWanted = (c >> 4) & 15;
    const int want = colourWanted <= 3 ? colourWanted : 0;
    const int wantMode = modeWanted <= 3 ? modeWanted : kBeam;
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
    gBeamCount = 0;
}

}  // extern "C"
