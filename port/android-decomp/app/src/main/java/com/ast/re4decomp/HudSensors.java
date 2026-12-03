package com.ast.re4decomp;

import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.os.BatteryManager;
import android.util.Log;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Locale;

/**
 * What the Information HUD's "Temperature" and "Battery" show (1.2.2, wish of the project owner, 30.11.2026: "CPU oder
 * GPU Temperatur (was ist sinnvoller?) und den Akkustand als Akkusymbol mit %-Stand darin").
 *
 * <p>Temperature: the CPU's, the hottest of the thermal zones whose type names a CPU core or cluster
 * (/sys/class/thermal/thermal_zone*: type, temp in thousandths of °C), where Android lets an app read them. Many
 * devices' SELinux rules do not; the battery's then. Android has no public call for degrees: PowerManager and AThermal
 * give only the status and the headroom (ThermalWatch), HardwarePropertiesManager.getDeviceTemperatures only to a
 * device owner (a SecurityException for apps). A GPU temperature has no call at all and a sensor only on some chips
 * (Adreno's, in the same thermal zones as the CPU's; none of its own on many MediaTek chips): the CPU's is the one
 * that can be had where any can, and it follows the GPU's load on the same chip.
 *
 * <p>Battery: its level in %, whether it is plugged in, and its temperature (the sticky ACTION_BATTERY_CHANGED, no
 * permission; always there, but it lags the chip by minutes and stays lower). Without a battery (a TV box) both parts
 * stay empty and are left out.
 *
 * <p>Read on a thread of its own (CoreActivity's "RE4-HudSensors"), never on the main thread: the CPU's every
 * CPU_EVERY_MS, the battery every BATTERY_EVERY_MS, only while the HUD shows them.
 */
final class HudSensors {
  static final String TAG = "RE4Hud";
  static final String THERMAL = "/sys/class/thermal";
  static final long CPU_EVERY_MS = 2_000, BATTERY_EVERY_MS = 10_000;

  /** One of the CPU's sensors: its zone's temp file and type. */
  static final class Sensor {
    final File temp;
    final String type;

    Sensor(File temp, String type) {
      this.temp = temp;
      this.type = type;
    }
  }

  /** The battery as Android says: present, level in % (-1 unknown), plugged in, temperature in °C (NaN unknown). */
  static final class Battery {
    final boolean present, plugged;
    final int percent;
    final float celsius;

    Battery(boolean present, int percent, boolean plugged, float celsius) {
      this.present = present;
      this.percent = percent;
      this.plugged = plugged;
      this.celsius = celsius;
    }

    static final Battery NONE = new Battery(false, -1, false, Float.NaN);
  }

  /**
   * Whether a thermal zone's type names the CPU: "cpu…" anywhere (Qualcomm's cpu-0-0-usr and cpuss-0, MediaTek's
   * mtktscpu and cpu-big-core0, Unisoc's cpu-thmzone), Exynos' and Tensor's BIG, MID and LITTLE, Qualcomm's apc0/apc1
   * (older), clusters, Rockchip's and Amlogic's soc-thermal / soc_thermal, older Qualcomm chips' tsens_tz_sensor*
   * (the chip's sensors, the hottest counts); not the GPU, the battery, the skin, the modem or a charger (and not
   * Qualcomm's "soc", the battery's state of charge in %).
   */
  static boolean cpuType(String type) {
    if (type == null) return false;
    final String t = type.trim().toLowerCase(Locale.ROOT);
    if (t.isEmpty()) return false;
    for (String not : new String[] {"gpu", "batt", "skin", "charg", "usb", "pmic", "modem", "mdm", "wlan", "camera",
        "ddr", "nsp", "cdsp", "video", "xo-", "xo_", "pa-", "pa_", "quiet", "case", "bms"}) {
      if (t.contains(not)) return false;
    }
    return t.contains("cpu") || t.equals("big") || t.equals("mid") || t.equals("little") || t.startsWith("big")
        || t.startsWith("mid") || t.startsWith("little") || t.matches("apc\\d.*") || t.contains("cluster")
        || t.equals("soc-thermal") || t.equals("soc_thermal") || t.startsWith("tsens_tz_sensor");
  }

  /** A zone's reading in °C: thousandths (most), tenths (some) or whole degrees; NaN outside 1..150 °C. */
  static float celsius(long raw) {
    final float c = raw >= 1000 || raw <= -1000 ? raw / 1000f : raw >= 200 ? raw / 10f : raw;
    return c >= 1 && c <= 150 ? c : Float.NaN;
  }

  /** The CPU's sensors under `root` (thermal_zone0, 1, …), by the zones' numbers; none when `root` cannot be listed. */
  static List<Sensor> cpuSensors(File root) {
    final List<Sensor> found = new ArrayList<>();
    final File[] zones = root.listFiles((dir, name) -> name.startsWith("thermal_zone"));
    if (zones == null) return found;
    Arrays.sort(zones, (a, b) -> Integer.compare(zoneNumber(a.getName()), zoneNumber(b.getName())));
    for (File zone : zones) {
      final String type = readLine(new File(zone, "type"));
      if (cpuType(type)) found.add(new Sensor(new File(zone, "temp"), type.trim()));
    }
    return found;
  }

  private static int zoneNumber(String name) {
    try {
      return Integer.parseInt(name.substring("thermal_zone".length()));
    } catch (RuntimeException e) {
      return Integer.MAX_VALUE;
    }
  }

  /** The file's first line, null when it cannot be read (SELinux, a sensor switched off). */
  static String readLine(File f) {
    try (FileInputStream in = new FileInputStream(f)) {
      final byte[] b = new byte[64];
      final int n = in.read(b);
      if (n <= 0) return null;
      final String s = new String(b, 0, n, StandardCharsets.US_ASCII);
      final int end = s.indexOf('\n');
      return (end >= 0 ? s.substring(0, end) : s).trim();
    } catch (IOException | RuntimeException e) {
      return null;
    }
  }

  /** A sensor's °C now, NaN when it cannot be read or says nothing sensible. */
  static float read(Sensor s) {
    final String line = readLine(s.temp);
    if (line == null || line.isEmpty()) return Float.NaN;
    try {
      return celsius(Long.parseLong(line));
    } catch (NumberFormatException e) {
      return Float.NaN;
    }
  }

  /** The battery from the sticky ACTION_BATTERY_CHANGED (null: none, a TV box without one). */
  static Battery battery(Intent i) {
    if (i == null) return Battery.NONE;
    final boolean present = i.getBooleanExtra(BatteryManager.EXTRA_PRESENT, true);
    final int level = i.getIntExtra(BatteryManager.EXTRA_LEVEL, -1), scale = i.getIntExtra(BatteryManager.EXTRA_SCALE, 100);
    final int percent = level >= 0 && scale > 0 ? Math.min(100, Math.round(level * 100f / scale)) : -1;
    final int tenths = i.getIntExtra(BatteryManager.EXTRA_TEMPERATURE, Integer.MIN_VALUE);
    // 0 and below: a battery that only pretends (some TV boxes and emulators); above 100 °C: nonsense
    final float celsius = tenths > 0 && tenths <= 1000 ? tenths / 10f : Float.NaN;
    return new Battery(present && percent >= 0, percent, i.getIntExtra(BatteryManager.EXTRA_PLUGGED, 0) != 0, celsius);
  }

  private final File root;
  private List<Sensor> cpu;        // the readable ones, null until the first reading
  private String cpuNames = "";    // for the line and the report
  private long cpuAt = Long.MIN_VALUE / 2, batteryAt = Long.MIN_VALUE / 2;
  private volatile float cpuCelsius = Float.NaN;
  private volatile Battery battery = null;
  private boolean saidBattery;

  HudSensors(File root) {
    this.root = root;
  }

  static HudSensors forDevice() { return new HudSensors(new File(THERMAL)); }

  /**
   * On the sensors' thread at `now` (ms): the CPU's sensors when `temperature` (every CPU_EVERY_MS; the first time
   * which can be read, a line), the battery when `batteryShown` or the temperature needs it as stand-in (every
   * BATTERY_EVERY_MS). `context` for the battery's intent.
   */
  synchronized void read(Context context, boolean temperature, boolean batteryShown, long now) {
    if (temperature && now - cpuAt >= CPU_EVERY_MS) {
      cpuAt = now;
      readCpu();
    }
    final boolean needBattery = batteryShown || (temperature && cpu != null && cpu.isEmpty());
    if (needBattery && now - batteryAt >= BATTERY_EVERY_MS) {
      batteryAt = now;
      Battery b;
      try {
        b = battery(context.registerReceiver(null, new IntentFilter(Intent.ACTION_BATTERY_CHANGED)));
      } catch (RuntimeException e) {
        b = Battery.NONE;
      }
      battery = b;
      if (!saidBattery) {
        saidBattery = true;
        Log.i(TAG, b.present ? String.format(Locale.ROOT, "info HUD battery: %d %%%s, %s", b.percent,
            b.plugged ? ", plugged in" : "", Float.isNaN(b.celsius) ? "no temperature"
                : String.format(Locale.ROOT, "%.1f °C", b.celsius))
            : "info HUD battery: none on this device (the HUD leaves it out)");
      }
    }
  }

  /** The CPU's sensors read; the first time the ones that can be read are kept, with a line saying which. */
  private void readCpu() {
    if (cpu == null) {
      final List<Sensor> all = cpuSensors(root);
      final List<Sensor> readable = new ArrayList<>();
      final StringBuilder names = new StringBuilder();
      for (Sensor s : all) {
        if (Float.isNaN(read(s))) continue;
        readable.add(s);
        if (names.length() > 0) names.append(", ");
        names.append(s.type);
      }
      cpu = readable;
      cpuNames = names.toString();
      if (readable.isEmpty()) {
        final File[] zones = root.listFiles((dir, name) -> name.startsWith("thermal_zone"));
        Log.i(TAG, "info HUD temperature: the CPU's sensors cannot be read by apps on this device ("
            + (zones == null ? "the thermal zones cannot be listed" : zones.length + " thermal zones, "
                + all.size() + " of the CPU, none readable") + "): the battery's instead");
      } else {
        Log.i(TAG, "info HUD temperature: the CPU's, the hottest of " + readable.size() + " sensors (" + cpuNames + ")"
            + (readable.size() < all.size() ? "; " + (all.size() - readable.size()) + " more cannot be read" : ""));
      }
    }
    float hottest = Float.NaN;
    for (Sensor s : cpu) {
      final float c = read(s);
      if (!Float.isNaN(c) && (Float.isNaN(hottest) || c > hottest)) hottest = c;
    }
    cpuCelsius = hottest;
  }

  /** The CPU's °C now (NaN: none can be read, or not read yet). */
  float cpuCelsius() { return cpuCelsius; }

  /** Whether the CPU's sensors were found unreadable (the battery's temperature then). */
  synchronized boolean cpuUnreadable() { return cpu != null && cpu.isEmpty(); }

  /** The battery as last read (null: not read yet). */
  Battery battery() { return battery; }

  /** The report's line (thermal.txt): the CPU's and the battery's °C now, read here (any thread but the main one). */
  static String reportLine(Context context) {
    final List<Sensor> all = cpuSensors(new File(THERMAL));
    float hottest = Float.NaN;
    int readable = 0;
    for (Sensor s : all) {
      final float c = read(s);
      if (Float.isNaN(c)) continue;
      readable++;
      if (Float.isNaN(hottest) || c > hottest) hottest = c;
    }
    Battery b;
    try {
      b = battery(context.registerReceiver(null, new IntentFilter(Intent.ACTION_BATTERY_CHANGED)));
    } catch (RuntimeException e) {
      b = Battery.NONE;
    }
    return "Temperatures now: CPU " + (readable > 0 ? String.format(Locale.ROOT, "%.1f °C (the hottest of %d sensors)",
        hottest, readable) : all.isEmpty() ? "no sensor found" : "not readable for apps (" + all.size() + " sensors)")
        + ", battery " + (b.present && !Float.isNaN(b.celsius) ? String.format(Locale.ROOT, "%.1f °C, %d %%%s",
            b.celsius, b.percent, b.plugged ? ", plugged in" : "") : "none") + "\n";
  }
}
