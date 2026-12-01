// (1.2.3) How many times each picture goes to the screen, so that 60 FPS (and the game's own 60 in movies) stays even
// on monitors faster than 60 Hz (a user's report: choppy camera motion at 60 FPS on a 180 Hz monitor, 1.2.2).
//
// The swapchain shows its presents in order, each for one refresh at least (FIFO, also with G-Sync / FreeSync, where
// the monitor then runs at its top rate). In 1.2.2 each game picture of 60 FPS went out `copies` times as an
// in-between picture and once as itself: 4 presents for the 6 refreshes of a thirtieth at 180 Hz. The queue was empty
// before each new chunk, so the game's picture stayed until the next chunk came: 2, 3 or 4 refreshes by turns as the
// chunks' arrival varied by a few milliseconds (a refresh at 180 Hz is 5.6 ms), the camera moving unevenly.
//
// Now each chunk fills its whole time on the screen: `Refreshes()` presents (6 at 180 Hz), half of them the
// in-between picture, the rest the game's. The queue stays ahead, the monitor's refreshes set the rhythm, and a chunk
// a few milliseconds late changes nothing. With the monitor's vblanks reported to the core (vblank.h,
// re4_core_vsync) the core's fields follow the monitor where a field is a whole number of refreshes (60, 120, 180,
// 240 Hz) or two fields an odd one (90, 150 Hz: the game's 30 then even, 60 FPS paused as the app's "Even frame
// pacing"), so the counts are whole and the same each time. Elsewhere (144, 165 Hz: 2.4 and 2.75 refreshes a field)
// 60 a second cannot be even on a fixed refresh rate; the fractions are carried from chunk to chunk, so the pattern
// stays regular (2 and 3 refreshes) and the counts follow the game's own clock. Independent of SDL and Windows so
// tests/pacing_test.cpp can check it.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace re4desk {

struct DisplayPacing {
  static constexpr double kFieldSec = 1001.0 / 60000.0;  // the GameCube's NTSC field
  static constexpr int kMostPresents = 16;               // a chunk's presents at most (a 480 Hz monitor: 16)

  int hz = -1;             // the monitor's rate (rounded) the counts are for, -1 none yet
  bool vblanks = false;    // the monitor's vblanks reach the core
  double perField = 0;     // refreshes a field (0: the rate not known)
  int lockedField = 0;     // the core's field locked to the monitor: refreshes a field, or
  int lockedTwo = 0;       //   refreshes two fields (an odd number: 90, 150 Hz)
  bool even30 = false;     // 60 FPS paused here (two fields an odd number of refreshes)
  double carry = 0;        // the fraction of a refresh carried to the next chunk

  // The monitor's rate (`refresh` Hz, 0 not known) and whether its vblanks reach the core. True when the counts
  // changed (`line` then says so for the log).
  bool Note(double refresh, bool vblanksNow, std::string *line) {
    const int r = refresh > 0 ? static_cast<int>(std::lround(refresh)) : 0;
    if (r == hz && vblanksNow == vblanks)
      return false;
    hz = r;
    vblanks = vblanksNow;
    perField = r > 0 ? refresh * kFieldSec : 0;
    lockedField = lockedTwo = 0;
    carry = 0;
    if (perField > 0 && vblanks) {
      // the core's rule (runtime/vi.cpp re4_vi_locked_field): a field within 1 % of a whole number of refreshes
      // (1..4), else two fields within 1 % of an odd number (1..7)
      const long n = std::lround(perField);
      const long m = std::lround(2 * perField);
      if (n >= 1 && n <= 4 && std::fabs(perField - n) <= 0.01 * perField)
        lockedField = static_cast<int>(n);
      else if (m >= 1 && m <= 7 && (m & 1) && std::fabs(2 * perField - m) <= 0.02 * perField)
        lockedTwo = static_cast<int>(m);
    }
    even30 = lockedTwo >= 3;
    char text[260];
    if (r <= 0)
      std::snprintf(text, sizeof(text), "60 FPS pacing: the monitor's rate not known, each picture once");
    else if (lockedField)
      std::snprintf(text, sizeof(text),
                    "60 FPS pacing: the monitor at %d Hz, the game's fields locked to its vblanks (%d refresh%s a "
                    "field): a game picture %d refreshes, at 60 FPS %d + %d",
                    r, lockedField, lockedField == 1 ? "" : "es", 2 * lockedField, lockedField, lockedField);
    else if (even30)
      std::snprintf(text, sizeof(text),
                    "60 FPS pacing: the monitor at %d Hz, two of the game's fields locked to %d refreshes: an even 30 "
                    "(60 FPS paused here, 60 a second would alternate %d and %d refreshes)",
                    r, lockedTwo, lockedTwo / 2, lockedTwo / 2 + 1);
    else if (!vblanks)
      std::snprintf(text, sizeof(text),
                    "60 FPS pacing: the monitor at %d Hz, %.2f refreshes a field; no vblanks from Windows: the game on "
                    "its own clock, the fractions carried",
                    r, perField);
    else
      std::snprintf(text, sizeof(text),
                    "60 FPS pacing: the monitor at %d Hz, %.2f refreshes a field: the fractions carried (60 a second "
                    "cannot be even at a fixed %d Hz; 120 or 240 Hz can)",
                    r, perField, r);
    *line = text;
    return true;
  }

  // The refreshes a chunk of `fields` fields (2: the game's 30 a second, 1: its own 60) fills: whole where the core
  // follows the monitor, else with the fraction carried. At least 1; 1 while the rate is not known.
  int Refreshes(int fields) {
    double exact;
    if (lockedField)
      exact = static_cast<double>(lockedField * fields);
    else if (lockedTwo)
      exact = lockedTwo * fields / 2.0;
    else if (perField > 0)
      exact = perField * fields;
    else
      return 1;
    carry += exact;
    int n = static_cast<int>(std::floor(carry + 1e-6));
    if (n < 1)
      n = 1;
    if (n > kMostPresents)
      n = kMostPresents;
    carry -= n;
    if (carry < -kMostPresents || carry > kMostPresents)
      carry = 0;
    return n;
  }

  // Of `refreshes` for a game picture with an in-between picture before it: the in-between picture's share (half,
  // rounded down; the rest the game picture's)
  static int BetweenShare(int refreshes) { return refreshes / 2; }
};

// (1.2.3) A line for the log every 10 s while 60 FPS is on: how far apart the game's chunks came and where they came
// after a vblank (a circular mean over the vblank period, and the spread). Locked to the monitor the place stays the
// same from line to line; on the game's own clock it moves on (by 1 ms a second at 60 Hz).
struct ChunkPhase {
  double start = -1, last = -1;
  int count = 0;
  double sumInterval = 0, sumCos = 0, sumSin = 0, period = 0;

  // a chunk at `t` (s), `phaseMs` after a vblank `periodMs` apart (periodMs 0: no vblanks). True with `line` set
  // once 10 s are full.
  bool Note(double t, double phaseMs, double periodMs, std::string *line) {
    if (last < 0 || t - last > 1.0 || t < last) {
      start = last = t;
      count = 0;
      sumInterval = sumCos = sumSin = 0;
      return false;
    }
    sumInterval += t - last;
    last = t;
    count++;
    if (periodMs > 0) {
      const double a = 6.283185307179586 * phaseMs / periodMs;
      sumCos += std::cos(a);
      sumSin += std::sin(a);
      period = periodMs;
    }
    if (t - start < 10.0 || count < 2)
      return false;
    char text[240];
    const double r = std::sqrt(sumCos * sumCos + sumSin * sumSin) / count;
    if (period > 0 && r > 0) {
      double mean = std::atan2(sumSin, sumCos) / 6.283185307179586 * period;
      if (mean < 0)
        mean += period;
      const double spread = std::sqrt(std::max(0.0, -2.0 * std::log(r))) / 6.283185307179586 * period;
      std::snprintf(text, sizeof(text),
                    "60 FPS pacing check: %d chunks %.3f ms apart, %.2f ms after a vblank (spread %.2f ms, the "
                    "vblanks %.3f ms apart)",
                    count, 1000.0 * sumInterval / count, mean, spread, period);
    } else {
      std::snprintf(text, sizeof(text), "60 FPS pacing check: %d chunks %.3f ms apart (no vblanks)", count,
                    1000.0 * sumInterval / count);
    }
    *line = text;
    start = t;
    count = 0;
    sumInterval = sumCos = sumSin = 0;
    return true;
  }
};

} // namespace re4desk
