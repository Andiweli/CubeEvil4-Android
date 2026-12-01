// (1.2.3) 60 FPS on monitors faster than 60 Hz (src/display_pacing.h), checked in a model of the swapchain: FIFO
// with 3 images (one on the screen, two queued; a present waits for a free one), a refresh every 1/Hz, chunks from
// the core every two fields with their arrival a few milliseconds early or late at random. Each unique picture's
// time on the screen is counted in refreshes. 1.2.2's way (the in-between picture `copies` times, the game's once)
// against 1.2.3's (the chunk's refreshes filled). A model, not the monitor: what a real 180 Hz monitor shows was
// not seen here (the PC's monitor runs at 60 Hz).
#include "display_pacing.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

namespace {

int failures = 0;

void check(bool ok, const std::string &what) {
  if (!ok) {
    std::printf("FAILED: %s\n", what.c_str());
    failures++;
  }
}

// A deterministic random number in [-1, 1]
struct Rng {
  unsigned s = 12345;
  double Next() {
    s = s * 1103515245u + 12345u;
    return ((s >> 8) & 0xFFFF) / 32767.5 - 1.0;
  }
};

struct Result {
  std::map<int, int> between, game;  // refreshes on the screen -> pictures
  int Kinds(const std::map<int, int> &m) const { return static_cast<int>(m.size()); }
};

// `hz` the monitor, `locked` the core's fields on its vblanks (else the NTSC clock), `jitterMs` the arrival's spread,
// `newWay` 1.2.3's counts, else 1.2.2's
Result simulate(double hz, bool locked, double jitterMs, bool newWay, int chunks = 600) {
  const double refresh = 1.0 / hz;
  const double field = re4desk::DisplayPacing::kFieldSec;
  re4desk::DisplayPacing pacing;
  std::string line;
  pacing.Note(hz, locked, &line);
  const double chunkPeriod = pacing.lockedField ? 2 * pacing.lockedField * refresh
                             : pacing.lockedTwo ? pacing.lockedTwo * refresh
                                                : 2 * field;
  const int oldCopies = std::max(1, static_cast<int>(std::lround(hz / 60.0)));
  Rng rng;
  struct Present {
    int picture;     // 2N: the in-between picture before chunk N, 2N+1: chunk N
    double shownAt;  // the vblank it reaches the screen at
  };
  std::vector<Present> shown;
  double shellFree = 0;  // when the shell can take the next chunk
  const double work = 0.0015;  // a present's work on the shell's thread
  for (int n = 0; n < chunks; n++) {
    const double arrive = 0.010 + n * chunkPeriod + 0.008 + jitterMs / 1000.0 * rng.Next();
    double now = std::max(arrive, shellFree);
    int between, game;
    if (newWay) {
      const int r = pacing.Refreshes(2);
      between = pacing.even30 || n == 0 ? 0 : std::max(1, re4desk::DisplayPacing::BetweenShare(r));
      game = between ? std::max(1, r - between) : r;
    } else {
      between = pacing.even30 || n == 0 ? 0 : oldCopies;
      game = 1;
    }
    for (int i = 0; i < between + game; i++) {
      const int picture = i < between ? 2 * n : 2 * n + 1;
      now += work;
      // a free image: the present two before this one has reached the screen (3 images)
      const std::size_t k = shown.size();
      if (k >= 2)
        now = std::max(now, shown[k - 2].shownAt);
      // the first vblank after it, after the one before
      double at = std::ceil(now / refresh - 1e-9) * refresh;
      if (k >= 1)
        at = std::max(at, shown[k - 1].shownAt + refresh);
      shown.push_back({picture, at});
    }
    shellFree = now;
  }
  Result r;
  // each unique picture's refreshes: from its first present on the screen to the next picture's (the first 60
  // chunks left out: the start)
  for (std::size_t i = 0; i + 1 < shown.size(); i++) {
    if (i > 0 && shown[i - 1].picture == shown[i].picture)
      continue;
    std::size_t j = i + 1;
    while (j < shown.size() && shown[j].picture == shown[i].picture)
      j++;
    if (j >= shown.size() || shown[i].picture < 120)
      continue;
    const int refreshes = static_cast<int>(std::lround((shown[j].shownAt - shown[i].shownAt) / refresh));
    (shown[i].picture & 1 ? r.game : r.between)[refreshes]++;
  }
  return r;
}

std::string describe(const std::map<int, int> &m) {
  std::string s;
  for (const auto &kv : m)
    s += (s.empty() ? "" : ", ") + std::to_string(kv.first) + ": " + std::to_string(kv.second);
  return s.empty() ? "none" : s;
}

void report(const char *what, double hz, bool locked, double jitter, bool newWay) {
  const Result r = simulate(hz, locked, jitter, newWay);
  std::printf("  %-6s %3.0f Hz%s, arrival +-%.0f ms: in-between pictures {%s}, game pictures {%s}\n", what, hz,
              locked ? " vblanks" : "", jitter, describe(r.between).c_str(), describe(r.game).c_str());
}

} // namespace

int main() {
  // the counts
  struct Case {
    double hz;
    bool vblanks;
    int lockedField, lockedTwo;
    bool even30;
    std::vector<int> first;  // Refreshes(2) of the first chunks
  };
  const Case cases[] = {
      {60.0, true, 1, 0, false, {2, 2, 2}},          {120.0, true, 2, 0, false, {4, 4, 4}},
      {180.0, true, 3, 0, false, {6, 6, 6}},         {239.96, true, 4, 0, false, {8, 8, 8}},
      {90.0, true, 0, 3, true, {3, 3, 3}},           {150.0, true, 0, 5, true, {5, 5, 5}},
      {144.0, true, 0, 0, false, {4, 5, 5, 5, 5}},   {165.0, true, 0, 0, false, {5, 6, 5, 6}},
      {180.0, false, 0, 0, false, {6, 6, 6}},        {0.0, true, 0, 0, false, {1, 1}},
  };
  for (const Case &c : cases) {
    re4desk::DisplayPacing p;
    std::string line;
    p.Note(c.hz, c.vblanks, &line);
    const std::string at = std::to_string(c.hz) + (c.vblanks ? " Hz" : " Hz without vblanks");
    check(p.lockedField == c.lockedField, at + ": locked field " + std::to_string(p.lockedField));
    check(p.lockedTwo == c.lockedTwo, at + ": locked two fields " + std::to_string(p.lockedTwo));
    check(p.even30 == c.even30, at + ": even 30");
    std::string got;
    bool same = true;
    for (int want : c.first) {
      const int n = p.Refreshes(2);
      got += std::to_string(n) + " ";
      same = same && n == want;
    }
    check(same, at + ": refreshes a chunk " + got);
    std::printf("%s\n", line.c_str());
  }
  {
    // 144 Hz: the counts over a minute follow the game's clock (2.4 refreshes a field)
    re4desk::DisplayPacing p;
    std::string line;
    p.Note(144.0, true, &line);
    long total = 0;
    for (int i = 0; i < 1798; i++)  // a minute of the game's 30 (59.94 / 2 a second)
      total += p.Refreshes(2);
    check(std::labs(total - 144 * 60) <= 9, "144 Hz: a minute's refreshes " + std::to_string(total));
    // 90 Hz, the game's own 60 (movies): 1.5 refreshes a field, 1 and 2 by turns
    re4desk::DisplayPacing q;
    q.Note(90.0, true, &line);
    const int a = q.Refreshes(1), b = q.Refreshes(1), c = q.Refreshes(1), d = q.Refreshes(1);
    check(a + b == 3 && c + d == 3, "90 Hz: a field 1 and 2 refreshes by turns");
  }

  // the model: 1.2.2 against 1.2.3
  std::printf("the swapchain model (refreshes on the screen: pictures):\n");
  for (double hz : {60.0, 120.0, 144.0, 165.0, 180.0, 240.0}) {
    report("1.2.2", hz, false, 3.0, false);
    report("1.2.3", hz, true, 3.0, true);
  }
  // 180 Hz, the user's monitor: 1.2.2 uneven (several counts for the game's pictures), 1.2.3 each picture 3
  {
    const Result before = simulate(180.0, false, 3.0, false);
    check(before.Kinds(before.game) >= 2, "model 180 Hz, 1.2.2: the game's pictures uneven (as reported)");
    const Result after = simulate(180.0, true, 3.0, true);
    check(after.Kinds(after.between) == 1 && after.between.count(3) == 1, "model 180 Hz, 1.2.3: in-between 3");
    check(after.Kinds(after.game) == 1 && after.game.count(3) == 1, "model 180 Hz, 1.2.3: game 3");
    // late by up to 8 ms (more than a refresh): still even
    const Result late = simulate(180.0, true, 8.0, true);
    check(late.Kinds(late.game) == 1 && late.Kinds(late.between) == 1, "model 180 Hz, 1.2.3, +-8 ms: even");
    // 120 and 240 Hz: 2 + 2, 4 + 4
    const Result r120 = simulate(120.0, true, 3.0, true), r240 = simulate(240.0, true, 3.0, true);
    check(r120.game.size() == 1 && r120.game.count(2) == 1 && r120.between.count(2) == 1, "model 120 Hz: 2 + 2");
    check(r240.game.size() == 1 && r240.game.count(4) == 1 && r240.between.count(4) == 1, "model 240 Hz: 4 + 4");
    // 60 Hz: 1 + 1 before and after
    const Result r60 = simulate(60.0, true, 3.0, true);
    check(r60.game.size() == 1 && r60.game.count(1) == 1 && r60.between.count(1) == 1, "model 60 Hz: 1 + 1");
    // 180 Hz without vblanks (a remote desktop): the counts as locked, a refresh more now and then only
    const Result own = simulate(180.0, false, 3.0, true);
    int odd = 0;
    for (const auto &kv : own.game)
      odd += kv.first == 3 ? 0 : kv.second;
    check(odd <= 6, "model 180 Hz without vblanks (20 s, the 0.1 % drift): " + std::to_string(odd) + " game pictures not 3 refreshes");
  }
  if (failures) {
    std::printf("pacing_test: %d failed\n", failures);
    return 1;
  }
  std::printf("pacing_test: all passed\n");
  return 0;
}
