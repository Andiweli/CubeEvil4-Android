// The monitor's vblanks for the game core (vblank.h)
#include "vblank.h"

#include "re4_core.h"

#include <windows.h>
#include <dxgi.h>

#include <cstdio>
#include <string>
#include <time.h>

extern "C" void re4_desktop_log(const char *tag, const char *text);

namespace re4desk {

namespace {

long long monotonicNs() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<long long>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
}

// the DXGI output showing `monitor` (AddRef'd), its name in `name`
IDXGIOutput *outputFor(HMONITOR monitor, std::string *name) {
  IDXGIFactory1 *factory = nullptr;
  if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void **>(&factory))) || !factory)
    return nullptr;
  IDXGIOutput *found = nullptr;
  IDXGIAdapter1 *adapter = nullptr;
  for (UINT a = 0; !found && factory->EnumAdapters1(a, &adapter) != DXGI_ERROR_NOT_FOUND; a++) {
    IDXGIOutput *output = nullptr;
    for (UINT o = 0; !found && adapter->EnumOutputs(o, &output) != DXGI_ERROR_NOT_FOUND; o++) {
      DXGI_OUTPUT_DESC desc{};
      if (SUCCEEDED(output->GetDesc(&desc)) && desc.Monitor == monitor) {
        found = output;
        char narrow[64] = {};
        WideCharToMultiByte(CP_UTF8, 0, desc.DeviceName, -1, narrow, sizeof(narrow) - 1, nullptr, nullptr);
        *name = narrow;
      } else {
        output->Release();
      }
    }
    adapter->Release();
  }
  factory->Release();
  return found;
}

} // namespace

void VBlankFeed::Start(void *hwnd) {
  if (thread_.joinable() || !hwnd)
    return;
  hwnd_ = hwnd;
  stop_ = false;
  thread_ = std::thread([this] { Run(); });
}

void VBlankFeed::Stop() {
  stop_ = true;
  if (thread_.joinable())
    thread_.join();
}

bool VBlankFeed::Alive() const {
  const long long last = lastNs_.load();
  return last > 0 && monotonicNs() - last < 250000000LL;
}

double VBlankFeed::Refresh() const {
  const long long p = periodNs_.load();
  return Alive() && p > 0 ? 1e9 / static_cast<double>(p) : 0.0;
}

bool VBlankFeed::Phase(double *phaseMs, double *periodMs) const {
  const long long last = lastNs_.load(), p = periodNs_.load();
  if (!Alive() || p <= 0)
    return false;
  *phaseMs = static_cast<double>((monotonicNs() - last) % p) / 1e6;
  *periodMs = static_cast<double>(p) / 1e6;
  return true;
}

void VBlankFeed::Run() {
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
  IDXGIOutput *output = nullptr;
  HMONITOR monitor = nullptr;
  std::string name;
  bool said = false, failedSaid = false;
  int sinceCheck = 0;
  long long last = 0, period = 0;
  while (!stop_) {
    // the window's monitor: at the start, then about once a second (the window may have moved)
    if (!output || ++sinceCheck >= 120) {
      sinceCheck = 0;
      HMONITOR now = MonitorFromWindow(static_cast<HWND>(hwnd_), MONITOR_DEFAULTTONEAREST);
      if (!output || now != monitor) {
        if (output)
          output->Release();
        monitor = now;
        output = outputFor(monitor, &name);
        last = period = 0;
        periodNs_ = 0;
        if (output) {
          char line[200];
          std::snprintf(line, sizeof(line), "vblanks of %s for the game's fields (DXGI)", name.c_str());
          re4_desktop_log("shell", line);
          said = true;
        } else if (!failedSaid) {
          re4_desktop_log("shell", "vblanks: no DXGI output for the window's monitor, the game on its own clock");
          failedSaid = true;
        }
      }
      if (!output) {
        Sleep(500);
        continue;
      }
    }
    if (FAILED(output->WaitForVBlank())) {
      output->Release();
      output = nullptr;
      Sleep(100);
      continue;
    }
    const long long ns = monotonicNs();
    re4_core_vsync(ns);
    lastNs_ = ns;
    // the period smoothed over the intervals (a missed vblank counts as several), as runtime/vi.cpp
    if (last > 0 && ns > last) {
      const long long d = ns - last;
      if (period == 0) {
        if (d >= 2000000 && d <= 34000000)
          period = d;
      } else {
        const long long n = (d + period / 2) / period;
        if (n >= 1 && n <= 4)
          period += (d / n - period) / 16;
        else if (d < period / 2)
          period = 0;
      }
      periodNs_ = period;
    }
    last = ns;
  }
  if (output)
    output->Release();
  (void)said;
}

} // namespace re4desk
