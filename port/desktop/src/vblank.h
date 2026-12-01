// (1.2.3) The monitor's vblanks for the game core, as the Android app hands it the Choreographer's (re4_core_vsync):
// the core's fields then follow the monitor (runtime/vi.cpp), 30 game pictures a second exactly 6 refreshes apart at
// 180 Hz instead of drifting one refresh against them every few seconds. A thread of its own waits for each vblank of
// the monitor the window is on (DXGI's IDXGIOutput::WaitForVBlank, part of Windows) and notes its time on the clock
// the core uses (CLOCK_MONOTONIC). Without DXGI or an output (a remote desktop) nothing reaches the core: it keeps its
// own clock, as before.
#pragma once

#include <atomic>
#include <thread>

namespace re4desk {

class VBlankFeed {
public:
  ~VBlankFeed() { Stop(); }
  // `hwnd`: the game's window (its monitor is followed when the window moves)
  void Start(void *hwnd);
  void Stop();
  // vblanks came in the last 250 ms
  bool Alive() const;
  // the monitor's refresh measured from the vblanks (Hz), 0 not known
  double Refresh() const;
  // now's place after the latest vblank and the period (ms); false without vblanks
  bool Phase(double *phaseMs, double *periodMs) const;

private:
  void Run();
  void *hwnd_ = nullptr;
  std::thread thread_;
  std::atomic<bool> stop_{false};
  std::atomic<long long> lastNs_{0};
  std::atomic<long long> periodNs_{0};
};

} // namespace re4desk
