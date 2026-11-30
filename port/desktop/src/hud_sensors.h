// The Information HUD's temperature and battery on a PC (1.2.2; the app's HudSensors / InfoHud / BatteryIcon, wish of
// the project owner, 30.11.2026). What a normal program (no administrator, no driver of its own) can read on Windows:
// - the temperature: the graphics card's through its driver's own library, NVIDIA's NVML (nvml.dll, installed with the
//   driver, loaded at run time; nothing shipped), else the ACPI thermal zone Windows reports as a performance counter
//   ("Thermal Zone Information", many laptops; shown as "CPU"). The processor's own sensors need a kernel driver on
//   Windows. Neither readable (an AMD or Intel graphics card on a desktop): the part is left out, said once in the log.
// - the battery: GetSystemPowerStatus; a PC without one (a desktop) leaves the part out.
// Read on a thread of its own every two seconds while the HUD shows one of them (the library's call may take a while).
#pragma once

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>

namespace re4desk {

struct HudReading {
  bool hasTemperature = false;
  float celsius = 0;
  const char *source = "";  // "GPU" or "CPU"
  int heat = 0;             // 0 as the rest, 1 yellow (near the point where the chip slows down), 2 red (there)
  bool hasBattery = false;
  int percent = 0;
  bool plugged = false;
};

class HudSensors {
public:
  ~HudSensors();
  // which parts the HUD shows now (both false: the thread waits); once a picture
  void Want(bool temperature, bool battery);
  HudReading Read() const;
  // "61°C" / "142°F" in the user's units (Windows' measurement system: US = °F)
  static std::string Degrees(float celsius);

private:
  void run();
  mutable std::mutex lock_;
  std::condition_variable wake_;
  std::thread thread_;
  bool wantTemperature_ = false, wantBattery_ = false, stop_ = false;
  HudReading reading_;
};

} // namespace re4desk
