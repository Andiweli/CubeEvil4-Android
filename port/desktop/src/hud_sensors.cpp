// The Information HUD's temperature and battery on a PC (hud_sensors.h).
#include "hud_sensors.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <pdh.h>
#include <pdhmsg.h>
#endif

extern "C" void re4_desktop_log(const char *tag, const char *text);

namespace re4desk {

namespace {

#ifdef _WIN32
// NVIDIA's NVML, the few calls the HUD needs (their C signatures as NVIDIA documents them; the library comes with the
// driver, in System32, older drivers in "NVIDIA Corporation\NVSMI")
using NvmlDevice = void *;
using NvmlInit = int (*)();
using NvmlShutdown = int (*)();
using NvmlCount = int (*)(unsigned *);
using NvmlHandle = int (*)(unsigned, NvmlDevice *);
using NvmlTemperature = int (*)(NvmlDevice, int, unsigned *);
using NvmlThreshold = int (*)(NvmlDevice, int, unsigned *);
using NvmlName = int (*)(NvmlDevice, char *, unsigned);
constexpr int kNvmlTemperatureGpu = 0, kNvmlThresholdSlowdown = 1;

struct Nvml {
  HMODULE dll = nullptr;
  NvmlShutdown shutdown = nullptr;
  NvmlTemperature temperature = nullptr;
  NvmlThreshold threshold = nullptr;
  std::vector<NvmlDevice> devices;
  std::string why;  // why not (the log)

  bool Open() {
    dll = LoadLibraryExW(L"nvml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dll) {
      wchar_t path[MAX_PATH];
      const DWORD n = GetEnvironmentVariableW(L"ProgramW6432", path, MAX_PATH);
      if (n > 0 && n < MAX_PATH - 64) {
        std::wstring p(path);
        p += L"\\NVIDIA Corporation\\NVSMI\\nvml.dll";
        dll = LoadLibraryExW(p.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
      }
    }
    if (!dll) {
      why = "no NVIDIA driver library (nvml.dll)";
      return false;
    }
    auto init = reinterpret_cast<NvmlInit>(reinterpret_cast<void *>(GetProcAddress(dll, "nvmlInit_v2")));
    shutdown = reinterpret_cast<NvmlShutdown>(reinterpret_cast<void *>(GetProcAddress(dll, "nvmlShutdown")));
    auto count = reinterpret_cast<NvmlCount>(reinterpret_cast<void *>(GetProcAddress(dll, "nvmlDeviceGetCount_v2")));
    auto handle =
        reinterpret_cast<NvmlHandle>(reinterpret_cast<void *>(GetProcAddress(dll, "nvmlDeviceGetHandleByIndex_v2")));
    temperature =
        reinterpret_cast<NvmlTemperature>(reinterpret_cast<void *>(GetProcAddress(dll, "nvmlDeviceGetTemperature")));
    threshold = reinterpret_cast<NvmlThreshold>(
        reinterpret_cast<void *>(GetProcAddress(dll, "nvmlDeviceGetTemperatureThreshold")));
    auto name = reinterpret_cast<NvmlName>(reinterpret_cast<void *>(GetProcAddress(dll, "nvmlDeviceGetName")));
    if (!init || !shutdown || !count || !handle || !temperature) {
      why = "nvml.dll without the calls it needs";
      Close();
      return false;
    }
    const int r = init();
    if (r != 0) {
      why = "nvmlInit failed (" + std::to_string(r) + ")";
      FreeLibrary(dll);
      dll = nullptr;
      return false;
    }
    unsigned n = 0;
    if (count(&n) != 0)
      n = 0;
    std::string names;
    for (unsigned i = 0; i < n && i < 8; i++) {
      NvmlDevice d = nullptr;
      if (handle(i, &d) != 0 || !d)
        continue;
      unsigned t = 0;
      if (temperature(d, kNvmlTemperatureGpu, &t) != 0)
        continue;
      devices.push_back(d);
      char text[96] = "";
      if (name && name(d, text, sizeof(text)) == 0) {
        text[sizeof(text) - 1] = 0;
        names += (names.empty() ? "" : ", ") + std::string(text);
      }
    }
    if (devices.empty()) {
      why = "NVML gives no graphics card's temperature";
      Close();
      return false;
    }
    why = names;
    return true;
  }

  // the hottest card's degrees and its heat (yellow 10 degrees before its slowdown point, red there; 80 / 88 when the
  // driver does not say it)
  bool Read(float *celsius, int *heat) {
    bool any = false;
    for (NvmlDevice d : devices) {
      unsigned t = 0;
      if (temperature(d, kNvmlTemperatureGpu, &t) != 0 || t == 0 || t > 150)
        continue;
      unsigned slow = 0;
      if (!threshold || threshold(d, kNvmlThresholdSlowdown, &slow) != 0 || slow < 60 || slow > 130)
        slow = 88;
      const int h = static_cast<int>(t) >= static_cast<int>(slow) ? 2 : static_cast<int>(t) >= static_cast<int>(slow) - 10 ? 1 : 0;
      if (!any || static_cast<float>(t) > *celsius) {
        *celsius = static_cast<float>(t);
        *heat = h;
      }
      any = true;
    }
    return any;
  }

  void Close() {
    if (dll) {
      if (shutdown && !devices.empty())
        shutdown();
      FreeLibrary(dll);
    }
    dll = nullptr;
    devices.clear();
  }
};

// The ACPI thermal zones Windows reports ("Thermal Zone Information": Temperature in kelvin, "% Passive Limit" under
// 100 while it slows the processor down), pdh.dll at run time
using PdhOpen = PDH_STATUS(WINAPI *)(LPCWSTR, DWORD_PTR, PDH_HQUERY *);
using PdhAdd = PDH_STATUS(WINAPI *)(PDH_HQUERY, LPCWSTR, DWORD_PTR, PDH_HCOUNTER *);
using PdhCollect = PDH_STATUS(WINAPI *)(PDH_HQUERY);
using PdhArray = PDH_STATUS(WINAPI *)(PDH_HCOUNTER, DWORD, LPDWORD, LPDWORD, PPDH_FMT_COUNTERVALUE_ITEM_W);
using PdhClose = PDH_STATUS(WINAPI *)(PDH_HQUERY);

struct ThermalZones {
  HMODULE dll = nullptr;
  PdhCollect collect = nullptr;
  PdhArray array = nullptr;
  PdhClose close = nullptr;
  PDH_HQUERY query = nullptr;
  PDH_HCOUNTER temperature = nullptr, passive = nullptr;
  std::string why;

  bool Open() {
    dll = LoadLibraryExW(L"pdh.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dll) {
      why = "no pdh.dll";
      return false;
    }
    auto open = reinterpret_cast<PdhOpen>(reinterpret_cast<void *>(GetProcAddress(dll, "PdhOpenQueryW")));
    auto add = reinterpret_cast<PdhAdd>(reinterpret_cast<void *>(GetProcAddress(dll, "PdhAddEnglishCounterW")));
    collect = reinterpret_cast<PdhCollect>(reinterpret_cast<void *>(GetProcAddress(dll, "PdhCollectQueryData")));
    array = reinterpret_cast<PdhArray>(reinterpret_cast<void *>(GetProcAddress(dll, "PdhGetFormattedCounterArrayW")));
    close = reinterpret_cast<PdhClose>(reinterpret_cast<void *>(GetProcAddress(dll, "PdhCloseQuery")));
    if (!open || !add || !collect || !array || !close || open(nullptr, 0, &query) != ERROR_SUCCESS) {
      why = "the performance counters cannot be read";
      Close();
      return false;
    }
    if (add(query, L"\\Thermal Zone Information(*)\\Temperature", 0, &temperature) != ERROR_SUCCESS) {
      why = "Windows reports no thermal zone";
      Close();
      return false;
    }
    if (add(query, L"\\Thermal Zone Information(*)\\% Passive Limit", 0, &passive) != ERROR_SUCCESS)
      passive = nullptr;
    float c = 0;
    int h = 0;
    if (!Read(&c, &h)) {
      why = "the thermal zones give no temperature";
      Close();
      return false;
    }
    char text[64];
    std::snprintf(text, sizeof(text), "the thermal zones (%.0f\xC2\xB0" "C now)", c);
    why = text;
    return true;
  }

  // the counter's values (each zone)
  std::vector<double> Values(PDH_HCOUNTER counter) {
    std::vector<double> out;
    DWORD bytes = 0, items = 0;
    if (array(counter, PDH_FMT_DOUBLE, &bytes, &items, nullptr) != static_cast<PDH_STATUS>(PDH_MORE_DATA) || !bytes)
      return out;
    std::vector<unsigned char> buffer(bytes);
    auto *list = reinterpret_cast<PPDH_FMT_COUNTERVALUE_ITEM_W>(buffer.data());
    if (array(counter, PDH_FMT_DOUBLE, &bytes, &items, list) != ERROR_SUCCESS)
      return out;
    for (DWORD i = 0; i < items; i++)
      if (list[i].FmtValue.CStatus == ERROR_SUCCESS)
        out.push_back(list[i].FmtValue.doubleValue);
    return out;
  }

  // the hottest zone (yellow from 85, red from 95 or while a zone slows the processor down)
  bool Read(float *celsius, int *heat) {
    if (collect(query) != ERROR_SUCCESS)
      return false;
    bool any = false;
    for (double k : Values(temperature)) {
      const double c = k - 273.15;
      if (c <= 0 || c > 150)
        continue;
      if (!any || c > *celsius)
        *celsius = static_cast<float>(c);
      any = true;
    }
    if (!any)
      return false;
    bool limited = false;
    if (passive)
      for (double p : Values(passive))
        limited |= p > 0 && p < 100;
    *heat = limited || *celsius >= 95 ? 2 : *celsius >= 85 ? 1 : 0;
    return true;
  }

  void Close() {
    if (query && close)
      close(query);
    query = nullptr;
    if (dll)
      FreeLibrary(dll);
    dll = nullptr;
  }
};
#endif

} // namespace

HudSensors::~HudSensors() {
  {
    std::lock_guard<std::mutex> l(lock_);
    stop_ = true;
  }
  wake_.notify_all();
  if (thread_.joinable())
    thread_.join();
}

void HudSensors::Want(bool temperature, bool battery) {
  std::lock_guard<std::mutex> l(lock_);
  const bool changed = temperature != wantTemperature_ || battery != wantBattery_;
  wantTemperature_ = temperature;
  wantBattery_ = battery;
  if ((temperature || battery) && !thread_.joinable())
    thread_ = std::thread([this]() { run(); });
  else if (changed)
    wake_.notify_all();
}

HudReading HudSensors::Read() const {
  std::lock_guard<std::mutex> l(lock_);
  return reading_;
}

std::string HudSensors::Degrees(float celsius) {
  bool fahrenheit = false;
#ifdef _WIN32
  wchar_t measure[4] = L"";
  if (GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_IMEASURE, measure, 4) > 0)
    fahrenheit = measure[0] == L'1';  // 0 metric, 1 the US system
#endif
  const long shown = std::lround(fahrenheit ? celsius * 9.0f / 5.0f + 32.0f : celsius);
  return std::to_string(shown) + (fahrenheit ? "\xC2\xB0" "F" : "\xC2\xB0" "C");
}

void HudSensors::run() {
#ifdef _WIN32
  Nvml nvml;
  ThermalZones zones;
  bool tempOpened = false, gpu = false, cpu = false, batterySaid = false;
#endif
  std::unique_lock<std::mutex> l(lock_);
  while (!stop_) {
    if (!wantTemperature_ && !wantBattery_) {
      wake_.wait(l, [this]() { return stop_ || wantTemperature_ || wantBattery_; });
      continue;
    }
    const bool temperature = wantTemperature_, battery = wantBattery_;
    l.unlock();
    HudReading r;
#ifdef _WIN32
    if (temperature) {
      if (!tempOpened) {
        tempOpened = true;
        gpu = nvml.Open();
        std::string line;
        if (gpu) {
          line = "HUD temperature: the graphics card's through NVIDIA's NVML (" + nvml.why + ")";
        } else {
          cpu = zones.Open();
          line = cpu ? "HUD temperature: " + zones.why + " as \"CPU\" (" + nvml.why + ")"
                     : "HUD temperature: nothing readable on this PC, left out (" + nvml.why + "; " + zones.why + ")";
        }
        re4_desktop_log("hud", line.c_str());
      }
      float c = 0;
      int h = 0;
      if (gpu && nvml.Read(&c, &h)) {
        r.hasTemperature = true;
        r.source = "GPU";
      } else if (cpu && zones.Read(&c, &h)) {
        r.hasTemperature = true;
        r.source = "CPU";
      }
      r.celsius = c;
      r.heat = h;
    }
    if (battery) {
      SYSTEM_POWER_STATUS s{};
      // flag 128: no battery, 255: not known
      if (GetSystemPowerStatus(&s) && s.BatteryFlag != 128 && s.BatteryFlag != 255 && s.BatteryLifePercent <= 100) {
        r.hasBattery = true;
        r.percent = s.BatteryLifePercent;
        r.plugged = s.ACLineStatus == 1;
      }
      // the PC checks' pictures on a PC without a battery: RE4_TEST_BATTERY="PERCENT" or "PERCENT,plugged"
      static const char *testBattery = std::getenv("RE4_TEST_BATTERY");
      if (testBattery && *testBattery) {
        r.hasBattery = true;
        r.percent = std::max(0, std::min(100, std::atoi(testBattery)));
        r.plugged = std::strchr(testBattery, ',') != nullptr;
      }
      if (!batterySaid) {
        batterySaid = true;
        re4_desktop_log("hud", testBattery && *testBattery ? "HUD battery: the PC checks' RE4_TEST_BATTERY"
                               : r.hasBattery ? "HUD battery: Windows reports one"
                                              : "HUD battery: none on this PC, left out");
      }
    }
#endif
    l.lock();
    reading_ = r;
    wake_.wait_for(l, std::chrono::seconds(2), [this]() { return stop_; });
  }
#ifdef _WIN32
  l.unlock();
  nvml.Close();
  zones.Close();
#endif
}

} // namespace re4desk
