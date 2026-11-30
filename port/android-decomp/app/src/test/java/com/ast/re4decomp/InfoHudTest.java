package com.ast.re4decomp;

import static org.junit.Assert.*;

import android.app.Activity;
import android.app.Application;
import android.content.Context;
import android.content.SharedPreferences;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.CheckBox;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;

/** The Information HUD (0.99.11, before the FPS display): its line, its time and the menu's button with its boxes. */
@RunWith(org.robolectric.RobolectricTestRunner.class)
@Config(sdk = 33, application = Application.class, shadows = CoreMenuLayoutTest.Bridge.class)
public class InfoHudTest {
  @org.junit.Before public void noAnimationLeftRunning() {
    TestLooper.stopAnimations("left running before " + getClass().getSimpleName());
  }

  @Test public void playTimeHasTwoDigitsEach() {
    assertEquals("00:00:00", InfoHud.time(0));
    assertEquals("00:00:09", InfoHud.time(9));
    assertEquals("00:01:00", InfoHud.time(60));
    assertEquals("07:18:43", InfoHud.time(7 * 3600 + 18 * 60 + 43));  // the instant slot of the report
    assertEquals("99:59:59", InfoHud.time(99 * 3600 + 59 * 60 + 59));
    assertEquals("100:00:00", InfoHud.time(100 * 3600));
    assertEquals("outside a game", "--:--:--", InfoHud.time(-1));
  }

  @Test public void theLineHasTheChosenPartsInOrder() {
    String fps = "30 FPS (Game)", hz = "60 Hz", res = "1920×1008 (3×)", time = "07:18:43", heat = "CPU 47°C",
        charge = "78%";
    assertEquals("as the FPS display, and the time",
        "30 FPS (Game) · 60 Hz · 1920×1008 (3×) · 07:18:43",
        InfoHud.line(true, fps, true, hz, true, res, true, time, false, heat, false, charge));
    assertEquals("60 Hz · 07:18:43", InfoHud.line(false, fps, true, hz, false, res, true, time, false, heat, false, charge));
    assertEquals("07:18:43", InfoHud.line(false, fps, false, hz, false, res, true, time, false, heat, false, charge));
    assertEquals("an unknown part left out", "30 FPS (Game) · 07:18:43",
        InfoHud.line(true, fps, true, "", true, "", true, time, true, "", true, ""));
    assertEquals("none", "", InfoHud.line(false, fps, false, hz, false, res, false, time, false, heat, false, charge));
    // (1.2.2) the temperature and the battery last, in that order
    assertEquals("all six", "30 FPS (Game) · 60 Hz · 1920×1008 (3×) · 07:18:43 · CPU 47°C · 78%",
        InfoHud.line(true, fps, true, hz, true, res, true, time, true, heat, true, charge));
    assertEquals("CPU 47°C · 78%", InfoHud.line(false, fps, false, hz, false, res, false, time, true, heat, true, charge));
  }

  // (1.2.2) the temperature's text: the CPU's when known, else the battery's named; °F where the region says so
  @Test public void temperatureNamesWhoseItIs() {
    assertEquals("CPU 47°C", InfoHud.temperature(47.4f, 36.1f, "Battery", false));
    assertEquals("CPU 48°C", InfoHud.temperature(47.5f, Float.NaN, "Akku", false));
    assertEquals("the battery's when the CPU's cannot be read", "Akku 36°C",
        InfoHud.temperature(Float.NaN, 36.1f, "Akku", false));
    assertEquals("CPU 117°F", InfoHud.temperature(47.2f, Float.NaN, "Battery", true));
    assertEquals("neither", "", InfoHud.temperature(Float.NaN, Float.NaN, "Battery", false));
    assertTrue(InfoHud.fahrenheit(Locale.US));
    assertFalse(InfoHud.fahrenheit(Locale.GERMANY));
    assertFalse(InfoHud.fahrenheit(Locale.UK));
    assertFalse(InfoHud.fahrenheit(new Locale("es")));
    assertTrue(InfoHud.fahrenheit(Locale.forLanguageTag("en-BS")));
    // Android 14's regional preference wins over the region
    assertFalse(InfoHud.fahrenheit(Locale.forLanguageTag("en-US-u-mu-celsius")));
    assertTrue(InfoHud.fahrenheit(Locale.forLanguageTag("de-DE-u-mu-fahrenhe")));
  }

  // (1.2.2) its colour from Android's heat; the battery drawn as its icon over its text, the last part
  @Test public void heatColoursAndTheBatteryIcon() {
    assertEquals(0, InfoHud.heat(-1, Float.NaN));
    assertEquals(0, InfoHud.heat(1, 0.6f));
    assertEquals(InfoHud.WARM, InfoHud.heat(2, Float.NaN));
    assertEquals(InfoHud.WARM, InfoHud.heat(0, 0.85f));
    assertEquals(InfoHud.HOT, InfoHud.heat(3, 0.5f));
    assertEquals(InfoHud.HOT, InfoHud.heat(1, 1.02f));
    HudSensors.Battery b = new HudSensors.Battery(true, 78, false, 36.1f);
    assertEquals("78%", InfoHud.batteryText(b));
    assertEquals("", InfoHud.batteryText(HudSensors.Battery.NONE));
    assertEquals("", InfoHud.batteryText(null));
    String line = "30 FPS (Game) · CPU 47°C · 78%";
    CharSequence styled = InfoHud.styled(line, "CPU 47°C", InfoHud.HOT, "78%", b);
    assertEquals(line, styled.toString());
    android.text.Spanned s = (android.text.Spanned) styled;
    BatteryIcon[] icons = s.getSpans(0, line.length(), BatteryIcon.class);
    assertEquals(1, icons.length);
    assertEquals(line.length() - 3, s.getSpanStart(icons[0]));
    assertEquals(line.length(), s.getSpanEnd(icons[0]));
    android.text.style.ForegroundColorSpan[] colours =
        s.getSpans(0, line.length(), android.text.style.ForegroundColorSpan.class);
    assertEquals(1, colours.length);
    assertEquals(InfoHud.HOT, colours[0].getForegroundColor());
    assertEquals(line.indexOf("CPU"), s.getSpanStart(colours[0]));
    assertEquals(line.indexOf(" · 78%"), s.getSpanEnd(colours[0]));
    // fine: no colour; no battery shown: no icon
    s = (android.text.Spanned) InfoHud.styled("CPU 47°C", "CPU 47°C", 0, "", b);
    assertEquals(0, s.getSpans(0, s.length(), Object.class).length);
    assertEquals(BatteryIcon.FILL_PLUGGED, BatteryIcon.fill(100, true));
    assertEquals(BatteryIcon.FILL_LOW, BatteryIcon.fill(15, false));
    assertEquals(BatteryIcon.FILL, BatteryIcon.fill(16, false));
  }

  // (1.2.2) the battery from Android's sticky intent: level by scale, plugged in, its temperature in tenths
  @Test public void batteryFromAndroidsIntent() {
    android.content.Intent i = new android.content.Intent(android.content.Intent.ACTION_BATTERY_CHANGED)
        .putExtra(android.os.BatteryManager.EXTRA_LEVEL, 39).putExtra(android.os.BatteryManager.EXTRA_SCALE, 50)
        .putExtra(android.os.BatteryManager.EXTRA_PLUGGED, android.os.BatteryManager.BATTERY_PLUGGED_USB)
        .putExtra(android.os.BatteryManager.EXTRA_TEMPERATURE, 361);
    HudSensors.Battery b = HudSensors.battery(i);
    assertTrue(b.present);
    assertEquals(78, b.percent);
    assertTrue(b.plugged);
    assertEquals(36.1f, b.celsius, 0.001f);
    // a TV box: no battery, or one that only pretends (no temperature)
    assertFalse(HudSensors.battery(null).present);
    i = new android.content.Intent(android.content.Intent.ACTION_BATTERY_CHANGED)
        .putExtra(android.os.BatteryManager.EXTRA_PRESENT, false).putExtra(android.os.BatteryManager.EXTRA_LEVEL, 100);
    assertFalse(HudSensors.battery(i).present);
    i = new android.content.Intent(android.content.Intent.ACTION_BATTERY_CHANGED)
        .putExtra(android.os.BatteryManager.EXTRA_LEVEL, 100).putExtra(android.os.BatteryManager.EXTRA_TEMPERATURE, 0);
    b = HudSensors.battery(i);
    assertTrue(b.present);
    assertEquals(100, b.percent);
    assertFalse(b.plugged);
    assertTrue(Float.isNaN(b.celsius));
  }

  // (1.2.2) the CPU's sensors: which zones count, their units, the hottest; unreadable ones left out
  @Test public void cpuSensorsFromTheThermalZones() throws Exception {
    assertTrue(HudSensors.cpuType("cpu-0-0-usr"));
    assertTrue(HudSensors.cpuType("cpuss-1"));
    assertTrue(HudSensors.cpuType("mtktscpu"));
    assertTrue(HudSensors.cpuType("cpu-big-core0"));
    assertTrue(HudSensors.cpuType("BIG"));
    assertTrue(HudSensors.cpuType("LITTLE"));
    assertTrue(HudSensors.cpuType("apc1"));
    assertTrue(HudSensors.cpuType("soc-thermal"));
    assertTrue(HudSensors.cpuType("tsens_tz_sensor3"));
    for (String not : new String[] {"gpuss-0", "G3D", "battery", "soc", "skin-therm", "xo-therm", "pa-therm0",
        "pm8350b-ibat-lvl0", "modem-0-usr", "charger", "usb", "ddr", "nsp0", "", "  "}) {
      assertFalse(not, HudSensors.cpuType(not));
    }
    assertFalse(HudSensors.cpuType(null));
    assertEquals(45.2f, HudSensors.celsius(45200), 0.001f);
    assertEquals(45.2f, HudSensors.celsius(452), 0.001f);
    assertEquals(45f, HudSensors.celsius(45), 0.001f);
    assertTrue(Float.isNaN(HudSensors.celsius(0)));
    assertTrue(Float.isNaN(HudSensors.celsius(-40000)));
    assertTrue(Float.isNaN(HudSensors.celsius(200000)));
    java.io.File root = java.nio.file.Files.createTempDirectory("thermal").toFile();
    String[][] zones = {{"aoss0", "35000"}, {"cpu-0-0-usr", "51200"}, {"cpu-1-0-usr", "58700"}, {"gpuss-0", "64000"},
        {"cpu-1-1-usr", "-273000"}, {"battery", "36000"}};
    for (int z = 0; z < zones.length; z++) {
      java.io.File d = new java.io.File(root, "thermal_zone" + (z == 5 ? 10 : z));
      assertTrue(d.mkdirs());
      java.nio.file.Files.write(new java.io.File(d, "type").toPath(), (zones[z][0] + "\n").getBytes("UTF-8"));
      java.nio.file.Files.write(new java.io.File(d, "temp").toPath(), (zones[z][1] + "\n").getBytes("UTF-8"));
    }
    java.util.List<HudSensors.Sensor> cpu = HudSensors.cpuSensors(root);
    assertEquals(3, cpu.size());
    assertEquals("cpu-0-0-usr", cpu.get(0).type);
    assertEquals("cpu-1-1-usr", cpu.get(2).type);
    // the hottest readable one (a switched-off sensor's -273 °C left out); the battery not read for it
    HudSensors h = new HudSensors(root);
    h.read(null, true, false, 0);
    assertEquals(58.7f, h.cpuCelsius(), 0.001f);
    assertFalse(h.cpuUnreadable());
    assertNull("the battery not needed", h.battery());
    // read again only after CPU_EVERY_MS
    java.nio.file.Files.write(new java.io.File(root, "thermal_zone2/temp").toPath(), "61000\n".getBytes("UTF-8"));
    h.read(null, true, false, HudSensors.CPU_EVERY_MS - 1);
    assertEquals(58.7f, h.cpuCelsius(), 0.001f);
    h.read(null, true, false, HudSensors.CPU_EVERY_MS);
    assertEquals(61f, h.cpuCelsius(), 0.001f);
    // a device whose zones cannot be read (or are not there): the battery's instead
    HudSensors none = new HudSensors(new java.io.File(root, "missing"));
    Activity activity = Robolectric.buildActivity(Activity.class).setup().get();
    none.read(activity, true, false, 0);
    assertTrue(Float.isNaN(none.cpuCelsius()));
    assertTrue(none.cpuUnreadable());
    assertNotNull("the battery read as the temperature's stand-in", none.battery());
  }

  private static void boxes(View v, List<CheckBox> into) {
    if (v instanceof CheckBox) into.add((CheckBox) v);
    if (v instanceof ViewGroup) for (int i = 0; i < ((ViewGroup) v).getChildCount(); i++) boxes(((ViewGroup) v).getChildAt(i), into);
  }

  private static Button button(View v, String start) {
    if (v instanceof Button && !(v instanceof CheckBox) && ((Button) v).getText().toString().startsWith(start)) return (Button) v;
    if (v instanceof ViewGroup)
      for (int i = 0; i < ((ViewGroup) v).getChildCount(); i++) {
        Button b = button(((ViewGroup) v).getChildAt(i), start);
        if (b != null) return b;
      }
    return null;
  }

  @Test public void theButtonMovesTheHudAndItsBoxesChooseWhatItShows() throws Exception {
    final List<Integer> places = new ArrayList<>();
    CoreMenu.Host host = (CoreMenu.Host) Proxy.newProxyInstance(CoreMenu.Host.class.getClassLoader(),
        new Class<?>[] {CoreMenu.Host.class},
        (proxy, method, args) -> {
          if (method.getName().equals("fpsChanged")) places.add((Integer) args[0]);
          return method.getReturnType() == boolean.class ? Boolean.TRUE
              : method.getReturnType() == float.class ? (Object) 1f : method.getReturnType() == int.class ? (Object) 0
              : method.getReturnType() == double.class ? (Object) 60.0 : null;
        });
    try (var controller = Robolectric.buildActivity(Activity.class).setup()) {
      Activity activity = controller.get();
      SharedPreferences g = activity.getSharedPreferences(CoreActivity.GRAPHICS_PREFS, Context.MODE_PRIVATE);
      // a FPS display of before (the old switch, bottom left): the HUD there, everything shown
      g.edit().clear().putBoolean("fps", true).apply();
      CoreMenu menu = new CoreMenu(activity, host, false, 1920, 1080);
      Method show = CoreMenu.class.getDeclaredMethod("showPage", int.class, boolean.class); show.setAccessible(true);
      Field bodyField = CoreMenu.class.getDeclaredField("body"); bodyField.setAccessible(true);
      show.invoke(menu, 1, false);
      View body = (View) bodyField.get(menu);
      Button hud = button(body, activity.getString(R.string.ingame_info_hud));
      assertNotNull("the Information HUD's button", hud);
      assertTrue("on (bottom left)", hud.isSelected());
      assertTrue(hud.getText().toString().endsWith(activity.getString(R.string.ingame_fps_bottom_left)));
      List<CheckBox> found = new ArrayList<>();
      boxes(body, found);
      assertEquals("six boxes", 6, found.size());
      String[] labels = {activity.getString(R.string.ingame_hud_fps), activity.getString(R.string.ingame_hud_hz),
          activity.getString(R.string.ingame_resolution), activity.getString(R.string.ingame_hud_time),
          activity.getString(R.string.ingame_hud_temperature), activity.getString(R.string.ingame_hud_battery)};
      for (int i = 0; i < 6; i++) {
        assertEquals(labels[i], found.get(i).getText().toString());
        // (1.2.2) the temperature and the battery off until ticked
        assertEquals(labels[i] + (i < 4 ? " on until cleared" : " off until ticked"), i < 4, found.get(i).isChecked());
        assertEquals(labels[i] + " shown", View.VISIBLE, ((View) found.get(i).getParent()).getVisibility());
      }
      found.get(4).performClick();
      assertTrue(InfoHud.shows(g, InfoHud.TEMPERATURE));
      found.get(5).performClick();
      assertTrue(InfoHud.shows(g, InfoHud.BATTERY));
      found.get(5).performClick();
      assertFalse(InfoHud.shows(g, InfoHud.BATTERY));
      // a box: stored, the HUD takes it at once
      found.get(0).performClick();
      assertFalse(InfoHud.shows(g, InfoHud.FPS));
      assertEquals(Integer.valueOf(1), places.get(places.size() - 1));
      found.get(0).performClick();
      assertTrue(InfoHud.shows(g, InfoHud.FPS));
      found.get(3).performClick();
      assertFalse(InfoHud.shows(g, InfoHud.TIME));
      // the button: on through the four places, then off (the boxes hidden)
      int[] next = {2, 3, 4, 0};
      for (int place : next) {
        hud.performClick();
        assertEquals(place, CoreActivity.fpsPlace(g));
        assertEquals(Integer.valueOf(place), places.get(places.size() - 1));
      }
      assertFalse("off", hud.isSelected());
      assertTrue(hud.getText().toString().endsWith(activity.getString(R.string.ingame_off)));
      assertEquals("the boxes hidden while off", View.GONE, ((View) found.get(0).getParent()).getVisibility());
      // the page shown again: the boxes keep what was chosen and stay hidden while off
      show.invoke(menu, 1, false);
      body = (View) bodyField.get(menu);
      found.clear();
      boxes(body, found);
      assertEquals(6, found.size());
      assertFalse("the time's box kept", found.get(3).isChecked());
      assertTrue("the temperature's box kept", found.get(4).isChecked());
      assertEquals(View.GONE, ((View) found.get(0).getParent()).getVisibility());
      button(body, activity.getString(R.string.ingame_info_hud)).performClick();
      assertEquals(1, CoreActivity.fpsPlace(g));
      assertEquals(View.VISIBLE, ((View) found.get(0).getParent()).getVisibility());
    }
  }
}
