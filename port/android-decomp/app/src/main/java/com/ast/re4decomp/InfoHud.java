package com.ast.re4decomp;

import android.content.Context;
import android.content.SharedPreferences;
import android.graphics.Color;
import android.graphics.Typeface;
import android.text.SpannableString;
import android.text.Spanned;
import android.text.style.ForegroundColorSpan;
import android.view.View;
import android.widget.TextView;
import java.util.Locale;

/**
 * The Information HUD over the game (0.99.11, wish of the project owner, 12.11.2026; before the "FPS display"): the
 * menu's button moves it through its places as before (CoreActivity.FPS_PLACE: off, bottom left, bottom centre, top
 * left, top centre), check boxes under it choose what it shows, in this order:
 * - the game's frames per second, with "60 FPS" also the pictures on the screen (as the FPS display showed them);
 * - the screen's rate in Hz;
 * - the resolution the renderer draws at ("1920×1008 (3×)", as the FPS display showed it);
 * - the game's play time, hours:minutes:seconds, two digits each: the game's own (core command 25,
 *   runtime/instant_game.cpp re4_instant_play_seconds), which every save keeps, the typewriter's and the instant
 *   slot's, as the game's own screens show it; the app menu and the app in the background do not count.
 * - (1.2.2, wish of the project owner, 30.11.2026) the temperature: the CPU's where Android lets an app read it, else
 *   the battery's, named ("CPU 47°C", "Battery 36°C"; °F where the phone's region says so), yellow and red when
 *   Android says the device gets hot (its thermal status or headroom, ThermalWatch) (HudSensors);
 * - (1.2.2) the battery: its outline with the level in % inside, green with a bolt while plugged in (BatteryIcon).
 * The first four are on until a box is cleared (a FPS display of before shows what it showed, and the time); the
 * temperature and the battery are off until ticked (the line the testers know stays as it was).
 */
final class InfoHud {
  /** The check boxes (the graphics settings), true until cleared. */
  static final String FPS = "hudFps", HZ = "hudHz", RESOLUTION = "hudResolution", TIME = "hudTime";
  /** (1.2.2) off until ticked. */
  static final String TEMPERATURE = "hudTemperature", BATTERY = "hudBattery";
  static final String[] PARTS = {FPS, HZ, RESOLUTION, TIME, TEMPERATURE, BATTERY};
  /** The temperature's colours when Android says the device gets hot (heat). */
  static final int WARM = 0xFFFFD54F, HOT = 0xFFFF6E5A;
  /** The core's command for the play time in seconds (CoreBridge.cheatAction), -1 outside a game. */
  static final int PLAY_TIME_COMMAND = 25;
  /** Between the parts. */
  static final String GAP = " · ";

  private InfoHud() {}

  static boolean shows(SharedPreferences graphics, String part) { return graphics.getBoolean(part, !offFirst(part)); }

  /** (1.2.2) the parts off until ticked: the temperature and the battery. */
  static boolean offFirst(String part) { return TEMPERATURE.equals(part) || BATTERY.equals(part); }

  /** "07:18:43": hours, minutes and seconds, two digits each (more hours from 100 on); "--:--:--" outside a game. */
  static String time(long seconds) {
    if (seconds < 0) return "--:--:--";
    return String.format(Locale.ROOT, "%02d:%02d:%02d", seconds / 3600, seconds / 60 % 60, seconds % 60);
  }

  /** The HUD's line: the parts shown, in their order, the empty ones left out; "" when none is shown. */
  static String line(boolean fps, String fpsText, boolean hz, String hzText, boolean resolution, String resolutionText,
                     boolean time, String timeText, boolean temperature, String temperatureText, boolean battery,
                     String batteryText) {
    StringBuilder b = new StringBuilder();
    add(b, fps, fpsText);
    add(b, hz, hzText);
    add(b, resolution, resolutionText);
    add(b, time, timeText);
    add(b, temperature, temperatureText);
    add(b, battery, batteryText);
    return b.toString();
  }

  /**
   * (1.2.2) "CPU 47°C" (the CPU's, when it can be read), else "Battery 36°C" (`batteryWord` in the menu's language),
   * in °F where `fahrenheit`; "" when neither is known.
   */
  static String temperature(float cpu, float battery, String batteryWord, boolean fahrenheit) {
    final boolean isCpu = !Float.isNaN(cpu);
    final float c = isCpu ? cpu : battery;
    if (Float.isNaN(c)) return "";
    final long shown = Math.round(fahrenheit ? c * 9f / 5f + 32f : c);
    return (isCpu ? "CPU" : batteryWord) + " " + shown + (fahrenheit ? "°F" : "°C");
  }

  /**
   * (1.2.2) whether `locale` shows °F: Android 14's regional preference ("mu": "fahrenhe" or "celsius") where set,
   * else the regions that use it (CLDR: the USA, the Bahamas, Belize, the Cayman Islands, Puerto Rico, Palau).
   */
  static boolean fahrenheit(Locale locale) {
    final String mu = locale.getUnicodeLocaleType("mu");
    if (mu != null && !mu.isEmpty()) return mu.equals("fahrenhe");
    switch (locale.getCountry()) {
      case "US": case "BS": case "BZ": case "KY": case "PR": case "PW":
        return true;
      default:
        return false;
    }
  }

  /**
   * (1.2.2) the temperature's colour from Android's view of the heat (ThermalWatch): 0 (the HUD's white) while it is
   * fine, WARM from "moderate" or a headroom of 0.85, HOT from "severe" or a headroom of 1.0 (Android throttles hard).
   */
  static int heat(int status, float headroom) {
    if (status >= 3 || headroom >= 1.0f) return HOT;  // PowerManager.THERMAL_STATUS_SEVERE
    if (status >= 2 || headroom >= 0.85f) return WARM;  // THERMAL_STATUS_MODERATE
    return 0;
  }

  /** (1.2.2) the battery part's text, drawn over by BatteryIcon: "78%"; "" without a battery. */
  static String batteryText(HudSensors.Battery b) { return b != null && b.present ? b.percent + "%" : ""; }

  /**
   * (1.2.2) the line as the HUD shows it: the temperature in the heat's colour (`heatColour` 0: as the rest), the
   * battery (the last part, when shown) as its icon.
   */
  static CharSequence styled(String line, String temperatureText, int heatColour, String batteryText,
      HudSensors.Battery battery) {
    if (line.isEmpty()) return line;
    final SpannableString s = new SpannableString(line);
    if (heatColour != 0 && !temperatureText.isEmpty()) {
      final int at = line.lastIndexOf(temperatureText);
      if (at >= 0)
        s.setSpan(new ForegroundColorSpan(heatColour), at, at + temperatureText.length(),
            Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
    }
    if (battery != null && battery.present && !batteryText.isEmpty() && line.endsWith(batteryText)) {
      s.setSpan(new BatteryIcon(battery.percent, battery.plugged), line.length() - batteryText.length(), line.length(),
          Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
    }
    return s;
  }

  /** The HUD's view (CoreActivity; the pictures): small white letters on a dark see-through band, left to right. */
  static TextView view(Context context) {
    TextView v = new TextView(context);
    v.setTypeface(Typeface.MONOSPACE);
    v.setTextSize(11);
    v.setTextColor(Color.WHITE);
    v.setBackgroundColor(0x60000000);
    v.setPadding(8, 2, 8, 2);
    // bottom left and left to right in every language, Arabic too (the menu's switch says so)
    v.setTextDirection(View.TEXT_DIRECTION_LTR);
    return v;
  }

  private static void add(StringBuilder b, boolean on, String text) {
    if (!on || text == null || text.isEmpty()) return;
    if (b.length() > 0) b.append(GAP);
    b.append(text);
  }
}
