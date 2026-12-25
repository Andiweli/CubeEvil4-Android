// Shaking an enemy off with the mouse (1.4.0; a keyboard and mouse player's report, GitHub issue 590, 25.12.2026:
// grabbed by the neck, "it appears that I have to move the joystick, but when I move the mouse nothing happens"),
// compiled with the game's flags into libre4_main.
//
// Held by an enemy the game shows its struggle prompt (DISP_GACHA, the picture of a shaken stick) and counts presses
// (src/game/pl_sub.cpp PlGachaMove): each new direction of the main stick or the D-pad, left and right twice, and each
// A or B. The mouse is the C stick there, which it does not count, so moving it did nothing. The neck hold of the
// Ganados (em10_R1_NeckHang) asks for 10 of them in its first 35 game frames, a good second.
//
// While that prompt shows, the mouse's movement (the swipe's angles, CoreBridge.aimTurn; runtime/gyro.cpp hands each
// game frame's sum over) shakes the main stick: every stroke of the mouse, in whatever direction, pushes it fully to
// the other side (re4_pad_stick_add), the game counts by its own code. A stroke begins with kStroke of movement and
// lasts until the mouse turns back by as much or rests kRest frames; the stick stays kHold frames on a side at least.
// So one long pull counts as one push, as with a stick held to the side, and only shaking gets him free. The move
// keys, the action key and the run key count as before, together with the mouse.
#include "types.h"
#include "global.h"
#include "main.h"
#include "act_btn.h"
#include "cockpit.h"
#include "em.h"
#include "player.h"
#include "pl_sub.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

extern GLOBAL_WK* pG;
extern cPlayer* pPL;

extern "C" void re4_log(const char* fmt, ...);
extern "C" void re4_add_frame_hook(void (*hook)(unsigned));  // runtime/pad.cpp
extern "C" void re4_pad_stick_add(int x, int y);             // runtime/pad.cpp
extern "C" void re4_core_aim_turn(float yaw, float pitch);   // runtime/gyro.cpp
extern "C" long re4_trace_free_at(void);                     // runtime/state_trace.cpp
extern "C" int re4_struggle_prompt(void);                    // below
extern "C" int re4_struggle_shake(float yaw, float pitch);   // below

namespace {

// radians: 12 counts of the mouse at the menu's sensitivity 1 (CoreActivity.MOUSE_AIM_RADIANS 0.0025 a count)
const float kStroke = 0.03f;
const int kStickMax = 72;     // the main stick's end after PADClamp
const unsigned kRest = 4;     // frames without movement that end a stroke (the stick is let go)
const unsigned kHold = 2;     // frames a side is held at least

bool gStroke;                 // a stroke is on: the stick is pushed to gSide
int gSide;                    // the last push: -1 left, 1 right, 0 none in this hold
float gDirX, gDirY;           // the stroke's direction
float gSumX, gSumY;           // the movement towards the next stroke
unsigned gHeld, gRested;      // frames
unsigned gStrokes, gHolds;    // the log
bool gUp;                     // the prompt was up in the frame before

void reset()
{
    gStroke = false;
    gSide = 0;
    gSumX = gSumY = 0.0f;
    gHeld = gRested = 0;
}

void begin(int side, float length)
{
    gStroke = true;
    gSide = side;
    gDirX = gSumX / length;
    gDirY = gSumY / length;
    gSumX = gSumY = 0.0f;
    gHeld = 0;
    gStrokes++;
}

// For tests on the PC: RE4_TEST_GRAB="N[:R1]": N frames after the player is free the nearest living Ganado (id 0x10
// .. 0x20) stands in front of him in its routine 1/R1 (hex, default 0x34: the neck hold), as its catch sets it;
// RE4_TEST_SHAKE="yaw,pitch,every": the mouse moved by +-yaw, pitch radians each game frame while the prompt shows,
// the other way round after `every` frames (0: never); RE4_TRACE_GRAB=1: one line a frame of the prompt
long gGrabAfter = -1;
int gGrabRno = 0x34;
float gShake[2];
unsigned gShakeEvery;
bool gShakeOn, gTrace;
unsigned gShakeFrame, gTraceLines;

void testHook(unsigned frame)
{
    const long freeAt = re4_trace_free_at();
    if (gGrabAfter >= 0 && freeAt >= 0 && (long) frame >= freeAt + gGrabAfter && pG && pPL && pG->Rno0 == 3) {
        gGrabAfter = -1;
        cEm* hit = 0;
        f32 best = 0.0f;
        for (u32 i = 0; i < EmMgr.getArrayNum(); i++) {
            cEm* e = EmMgr.fastAt(i);
            if (!e || !(e->be_flag & 1) || !e->isAlive() || e->id < 0x10 || e->id > 0x20 || e->hp <= 0) {
                continue;
            }
            const f32 dx = e->pos.x - pPL->pos.x, dz = e->pos.z - pPL->pos.z;
            if (!hit || dx * dx + dz * dz < best) {
                hit = e;
                best = dx * dx + dz * dz;
            }
        }
        if (hit) {
            hit->setPos(pPL->pos.x + 500.0f * sinf(pPL->ang.y), pPL->pos.y, pPL->pos.z + 500.0f * cosf(pPL->ang.y));
            hit->ang.y = pPL->ang.y + (pPL->ang.y > 0.0f ? -3.1415927f : 3.1415927f);
            hit->setRno(1, gGrabRno, 0, 0);
        }
        re4_log("struggle: %s at frame %u (RE4_TEST_GRAB, routine 1/0x%x, Leon's life %d)",
                hit ? "a Ganado holds the player" : "no Ganado in the room", frame, gGrabRno, (int) (s16) pG->pl_life);
    }
    const int up = re4_struggle_prompt();
    if (gShakeOn) {
        if (up) {
            const float s = gShakeEvery && (gShakeFrame / gShakeEvery) % 2 ? -1.0f : 1.0f;
            gShakeFrame++;
            re4_core_aim_turn(s * gShake[0], s * gShake[1]);
        } else {
            gShakeFrame = 0;
        }
    }
    if (gTrace && pPL && pG && (up || pPL->r_no_0 == 1) && gTraceLines < 600) {
        gTraceLines++;
        re4_log("grab: frame %u prompt %d count %d pl %u/%u/%u life %d", frame, up, (int) pPL->m_GachaCtr,
                (unsigned) pPL->r_no_0, (unsigned) pPL->r_no_1, (unsigned) pPL->r_no_2, (int) (s16) pG->pl_life);
    }
}

struct Install {
    Install()
    {
        const char* v = getenv("RE4_TEST_GRAB");
        if (v && sscanf(v, "%ld:%x", &gGrabAfter, (unsigned*) &gGrabRno) < 1) {
            gGrabAfter = -1;
        }
        v = getenv("RE4_TEST_SHAKE");
        gShakeOn = v && sscanf(v, "%f,%f,%u", &gShake[0], &gShake[1], &gShakeEvery) == 3;
        v = getenv("RE4_TRACE_GRAB");
        gTrace = v && *v && *v != '0';
        if (gGrabAfter >= 0 || gShakeOn || gTrace) {
            re4_add_frame_hook(testHook);
        }
    }
} gInstall;

}  // namespace

// The struggle prompt (an enemy holds the player) shows now, in play and without a sub screen: 1, else 0. Any thread.
extern "C" int re4_struggle_prompt(void)
{
    if (!pG || pG->Rno0 != 3 || StaFlagChk(pG, STA_SUB_SCRN) || !ActBtn.isActive()) {
        return 0;
    }
    return *reinterpret_cast<const u8*>(&Cckpt.m_ActBttn) == DISP_GACHA;
}

// The mouse's movement of a game frame (runtime/gyro.cpp, the swipe's sum, also 0, 0) while the struggle prompt shows:
// the main stick of this frame, 1 (the movement is taken); no prompt: 0. The game thread, in PADRead's frame hooks.
extern "C" int re4_struggle_shake(float yaw, float pitch)
{
    if (!re4_struggle_prompt()) {
        if (gUp && gStrokes) {
            re4_log("struggle: the prompt went after %u strokes of the mouse", gStrokes);
        }
        gUp = false;
        gStrokes = 0;
        reset();
        return 0;
    }
    if (!gUp) {
        gUp = true;
        gStrokes = 0;
        reset();
        if (gHolds++ < 20) {
            re4_log("struggle: an enemy holds the player, shaking the mouse counts as the stick");
        }
    }
    if (yaw == yaw && pitch == pitch && (yaw != 0.0f || pitch != 0.0f)) {
        gRested = 0;
        gSumX += yaw;
        gSumY += pitch;
        if (gStroke && gSumX * gDirX + gSumY * gDirY >= 0.0f) {
            gSumX = gSumY = 0.0f;  // still the same way
        }
    } else if (gStroke && ++gRested >= kRest) {
        gStroke = false;
        gSumX = gSumY = 0.0f;
    }
    if (gStroke) {
        gHeld++;
    }
    // the way back is measured along the stroke, the first way as it comes
    const float length = sqrtf(gSumX * gSumX + gSumY * gSumY);
    const float way = gStroke ? -(gSumX * gDirX + gSumY * gDirY) : length;
    if (way >= kStroke && (!gStroke || gHeld >= kHold)) {
        // (yaw positive is left)
        begin(gSide ? -gSide : gSumX > 0.0f ? -1 : 1, length);
    }
    if (gStroke) {
        re4_pad_stick_add(gSide * kStickMax, 0);
    }
    return 1;
}
