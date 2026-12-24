package com.ast.re4decomp;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.app.Application;
import android.content.Context;
import android.content.SharedPreferences;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.View;
import android.widget.TextView;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;
import java.util.Calendar;
import java.util.GregorianCalendar;
import java.util.TimeZone;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowLooper;
import org.robolectric.shadows.ShadowToast;

/** The Christmas effects: December 24 to 26 where Christmas is at home, and the double tap on the menu's logo from
 *  December 1 to 26. */
@RunWith(RobolectricTestRunner.class)
@Config(sdk = 28, application = Application.class, shadows = CoreMenuLayoutTest.Bridge.class)
public class ChristmasEffectsTest {
  private static final ChristmasEffects.Country AUSTRIA = () -> ChristmasCountry.celebrates("AT");
  private static final ChristmasEffects.Country JAPAN = () -> ChristmasCountry.celebrates("JP");
  private SharedPreferences prefs;

  @Before public void fresh() {
    prefs = RuntimeEnvironment.getApplication().getSharedPreferences("christmas-test", Context.MODE_PRIVATE);
    prefs.edit().clear().apply();
  }

  private static Calendar at(int year, int month, int day, int hour, int minute, int second) {
    Calendar c = new GregorianCalendar(TimeZone.getTimeZone("Europe/Vienna"));
    c.clear();
    c.set(year, month - 1, day, hour, minute, second);
    return c;
  }

  private static Calendar noon(int year, int month, int day) { return at(year, month, day, 12, 0, 0); }

  /** The preferences as the app reads them after a restart: from their file. */
  private SharedPreferences restarted() {
    Context c = RuntimeEnvironment.getApplication();
    SharedPreferences copy = c.getSharedPreferences("christmas-test-restarted", Context.MODE_PRIVATE);
    SharedPreferences.Editor e = copy.edit().clear();
    for (java.util.Map.Entry<String, ?> p : prefs.getAll().entrySet()) {
      if (p.getValue() instanceof Boolean) e.putBoolean(p.getKey(), (Boolean) p.getValue());
      else e.putInt(p.getKey(), (Integer) p.getValue());
    }
    e.commit();
    return copy;
  }

  @Test public void onTheThreeDaysOnly() {
    assertFalse(ChristmasEffects.active(prefs, at(2026, 12, 23, 0, 0, 0), AUSTRIA));
    assertFalse(ChristmasEffects.active(prefs, at(2026, 12, 23, 23, 59, 59), AUSTRIA));
    assertTrue(ChristmasEffects.active(prefs, at(2026, 12, 24, 0, 0, 0), AUSTRIA));
    assertTrue(ChristmasEffects.active(prefs, at(2026, 12, 25, 12, 0, 0), AUSTRIA));
    assertTrue(ChristmasEffects.active(prefs, at(2026, 12, 26, 23, 59, 59), AUSTRIA));
    assertFalse(ChristmasEffects.active(prefs, at(2026, 12, 27, 0, 0, 0), AUSTRIA));
    for (int day = 23; day <= 27; day++) assertFalse(ChristmasEffects.active(prefs, noon(2026, 12, day), JAPAN));
  }

  @Test public void everyYearAndNoOtherMonth() {
    for (int year = 2026; year <= 2032; year++) {
      int days = 0;
      Calendar c = noon(year, 1, 1);
      while (c.get(Calendar.YEAR) == year) {
        if (ChristmasEffects.active(prefs, c, AUSTRIA)) {
          days++;
          assertEquals(Calendar.DECEMBER, c.get(Calendar.MONTH));
        }
        c.add(Calendar.DAY_OF_MONTH, 1);
      }
      assertEquals(3, days);
    }
  }

  @Test public void theDevicesOwnTimeZone() {
    // the same moment: still the 23rd in Los Angeles, already the 24th in Vienna
    Calendar vienna = at(2026, 12, 24, 1, 0, 0);
    Calendar west = new GregorianCalendar(TimeZone.getTimeZone("America/Los_Angeles"));
    west.setTimeInMillis(vienna.getTimeInMillis());
    assertTrue(ChristmasEffects.active(prefs, vienna, AUSTRIA));
    assertFalse(ChristmasEffects.active(prefs, west, AUSTRIA));
  }

  @Test public void theCountryIsAskedOnTheThreeDaysOnly() {
    ChristmasEffects.Country never = () -> { throw new AssertionError("asked"); };
    assertFalse(ChristmasEffects.active(prefs, noon(2026, 12, 23), never));
    assertFalse(ChristmasEffects.active(prefs, noon(2026, 7, 1), never));
  }

  /** 1.3.9 (the project owner, 24.12.2026): "jedes Jahr von 1.12 bis inkl 26.12." */
  @Test public void doubleTapFromDecember1To26Only() {
    for (ChristmasEffects.Country country : new ChristmasEffects.Country[] {AUSTRIA, JAPAN}) {
      for (int year = 2026; year <= 2028; year++) {
        Calendar c = noon(year, 1, 1);
        while (c.get(Calendar.YEAR) == year) {
          prefs.edit().clear().apply();
          boolean time = c.get(Calendar.MONTH) == Calendar.DECEMBER && c.get(Calendar.DAY_OF_MONTH) <= 26;
          boolean before = ChristmasEffects.active(prefs, c, country);
          Boolean on = ChristmasEffects.toggle(prefs, c, country);
          if (time) assertEquals(c.getTime().toString(), !before, on);
          else {
            assertNull(c.getTime().toString(), on);
            assertTrue("nothing kept", prefs.getAll().isEmpty());
            assertFalse(ChristmasEffects.active(prefs, c, country));
          }
          c.add(Calendar.DAY_OF_MONTH, 1);
        }
      }
    }
    prefs.edit().clear().apply();
    assertNull(ChristmasEffects.toggle(prefs, at(2026, 11, 30, 23, 59, 59), JAPAN));
    assertEquals(true, ChristmasEffects.toggle(prefs, at(2026, 12, 1, 0, 0, 0), JAPAN));
    assertEquals(false, ChristmasEffects.toggle(prefs, at(2026, 12, 26, 23, 59, 59), JAPAN));
    assertNull(ChristmasEffects.toggle(prefs, at(2026, 12, 27, 0, 0, 0), JAPAN));
  }

  @Test public void switchedOnEndsAfterDecember26() {
    for (ChristmasEffects.Country country : new ChristmasEffects.Country[] {AUSTRIA, JAPAN}) {
      prefs.edit().clear().apply();
      assertEquals(true, ChristmasEffects.toggle(prefs, noon(2026, 12, 5), country));
      assertTrue(ChristmasEffects.active(restarted(), at(2026, 12, 26, 23, 59, 59), country));
      assertFalse(ChristmasEffects.active(restarted(), at(2026, 12, 27, 0, 0, 0), country));
      assertFalse(ChristmasEffects.active(restarted(), noon(2027, 1, 1), country));
      // the next December: off until the double tap or, where Christmas is at home, the 24th
      assertFalse(ChristmasEffects.active(restarted(), noon(2027, 12, 5), country));
      assertEquals(country == AUSTRIA, ChristmasEffects.active(restarted(), noon(2027, 12, 24), country));
    }
  }

  /** Switched on in 1.3.8 (a switch without a year, for ever): on to 26.12.2026, then no more. */
  @Test public void switchedOnIn138() {
    prefs.edit().clear().putBoolean(ChristmasEffects.ON, true).apply();
    assertTrue(ChristmasEffects.active(prefs, noon(2026, 12, 23), JAPAN));
    assertTrue(ChristmasEffects.active(prefs, at(2026, 12, 26, 23, 59, 59), JAPAN));
    assertFalse(ChristmasEffects.active(prefs, at(2026, 12, 27, 0, 0, 0), JAPAN));
    assertFalse(ChristmasEffects.active(prefs, noon(2027, 7, 1), JAPAN));
    assertFalse(ChristmasEffects.active(prefs, noon(2027, 12, 25), JAPAN));
    assertEquals(false, ChristmasEffects.toggle(prefs, noon(2026, 12, 25), JAPAN));
    assertFalse(ChristmasEffects.active(restarted(), noon(2026, 12, 26), JAPAN));
  }

  @Test public void doubleTapInAnyCountry() {
    for (ChristmasEffects.Country country : new ChristmasEffects.Country[] {AUSTRIA, JAPAN}) {
      prefs.edit().clear().apply();
      assertTrue(ChristmasEffects.toggle(prefs, noon(2028, 12, 2), country));
      assertTrue("at once", ChristmasEffects.active(prefs, noon(2028, 12, 2), country));
      assertTrue("after a restart", ChristmasEffects.active(restarted(), noon(2028, 12, 3), country));
      assertTrue("weeks later", ChristmasEffects.active(restarted(), noon(2028, 12, 23), country));
      assertFalse(ChristmasEffects.toggle(prefs, noon(2028, 12, 23), country));
      assertFalse(ChristmasEffects.active(restarted(), noon(2028, 12, 23), country));
      // off before the three days: the rule again
      assertEquals(country == AUSTRIA, ChristmasEffects.active(restarted(), noon(2028, 12, 24), country));
    }
  }

  @Test public void doubleTapOffOnTheThreeDays() {
    assertFalse(ChristmasEffects.toggle(prefs, noon(2026, 12, 25), AUSTRIA));
    assertFalse(ChristmasEffects.active(prefs, noon(2026, 12, 25), AUSTRIA));
    assertFalse("after a restart", ChristmasEffects.active(restarted(), noon(2026, 12, 25), AUSTRIA));
    assertFalse("the next day too", ChristmasEffects.active(restarted(), noon(2026, 12, 26), AUSTRIA));
    assertTrue("the next Christmas", ChristmasEffects.active(restarted(), noon(2027, 12, 25), AUSTRIA));
    // on again on the same day, to the end of the 26th
    assertTrue(ChristmasEffects.toggle(prefs, noon(2026, 12, 25), AUSTRIA));
    assertTrue(ChristmasEffects.active(restarted(), noon(2026, 12, 26), AUSTRIA));
    assertFalse(ChristmasEffects.active(restarted(), noon(2026, 12, 28), AUSTRIA));
  }

  @Test public void switchedOnBeforeAndOffAtChristmas() {
    assertTrue(ChristmasEffects.toggle(prefs, noon(2026, 12, 10), AUSTRIA));
    assertFalse(ChristmasEffects.toggle(prefs, noon(2026, 12, 24), AUSTRIA));
    assertFalse(ChristmasEffects.active(prefs, noon(2026, 12, 26), AUSTRIA));
    assertTrue(ChristmasEffects.active(prefs, noon(2027, 12, 24), AUSTRIA));
  }

  @Test public void theCoresMask() {
    int without = CoreBridge.potatoSent(prefs);
    assertEquals(0, without & ChristmasEffects.CORE_BIT);
    CoreBridge.christmasBit = ChristmasEffects.CORE_BIT;
    try {
      assertEquals(without | 128, CoreBridge.potatoSent(prefs));
      // no Potato switch: the menu's own mask (the bloom's rule) stays as it was
      assertEquals(0, CoreBridge.potatoMask(prefs) & ChristmasEffects.CORE_BIT);
    } finally {
      CoreBridge.christmasBit = 0;
    }
  }

  // ---- the logo in the menu's header

  private static long time;

  private static void touch(View v, int action, float x, float y, long down, int source) {
    MotionEvent e = MotionEvent.obtain(down, time, action, x, y, 0);
    e.setSource(source);
    v.dispatchTouchEvent(e);
    e.recycle();
  }

  private static void tap(View v, float x, float y, int source) {
    long down = time;
    touch(v, MotionEvent.ACTION_DOWN, x, y, down, source);
    time += 50;
    touch(v, MotionEvent.ACTION_UP, x, y, down, source);
    time += 100;
  }

  /** Long enough that the next tap is a new one. */
  private static void rest() {
    ShadowLooper.idleMainLooper(1000, java.util.concurrent.TimeUnit.MILLISECONDS);
    time += 1000;
  }

  private static Object field(CoreMenu menu, String name) throws Exception {
    Field f = CoreMenu.class.getDeclaredField(name);
    f.setAccessible(true);
    return f.get(menu);
  }

  private static void layout(CoreMenu menu, int width) throws Exception {
    View root = (View) field(menu, "root");
    root.measure(View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
        View.MeasureSpec.makeMeasureSpec(1080, View.MeasureSpec.EXACTLY));
    root.layout(0, 0, width, 1080);
  }

  /** Outside December 1 to 26 the host answers null: no message, nothing breaks. */
  @Test public void theLogoIsQuietOutsideItsTime() throws Exception {
    int[] asked = {0};
    CoreMenu.Host host = (CoreMenu.Host) Proxy.newProxyInstance(CoreMenu.Host.class.getClassLoader(),
        new Class<?>[] {CoreMenu.Host.class}, (proxy, method, args) -> {
          if (method.getName().equals("toggleChristmas")) {
            asked[0]++;
            return null;
          }
          Class<?> r = method.getReturnType();
          return r == boolean.class ? Boolean.FALSE : r == int.class ? 0 : r == float.class ? (Object) 1f
              : r == double.class ? (Object) 60.0 : null;
        });
    try (var controller = Robolectric.buildActivity(Activity.class).create()) {
      time = 10000;
      CoreMenu menu = new CoreMenu(controller.get(), host, false, 1920, 1080);
      layout(menu, 1200);
      TextView title = (TextView) field(menu, "title");
      ShadowToast.reset();
      tap(title, 10, title.getHeight() / 2f, InputDevice.SOURCE_TOUCHSCREEN);
      tap(title, 10, title.getHeight() / 2f, InputDevice.SOURCE_TOUCHSCREEN);
      rest();
      assertEquals(1, asked[0]);
      assertEquals(0, ShadowToast.shownToastCount());
    }
  }

  private void logo(int width) throws Exception {
    int[] toggles = {0};
    CoreMenu.Host host = (CoreMenu.Host) Proxy.newProxyInstance(CoreMenu.Host.class.getClassLoader(),
        new Class<?>[] {CoreMenu.Host.class}, (proxy, method, args) -> {
          if (method.getName().equals("toggleChristmas")) return ++toggles[0] % 2 == 1;
          Class<?> r = method.getReturnType();
          return r == boolean.class ? Boolean.FALSE : r == int.class ? 0 : r == float.class ? (Object) 1f
              : r == double.class ? (Object) 60.0 : null;
        });
    try (var controller = Robolectric.buildActivity(Activity.class).create()) {
      Activity activity = controller.get();
      time = 10000;
      CoreMenu menu = new CoreMenu(activity, host, false, 1920, 1080);
      layout(menu, width);
      TextView title = (TextView) field(menu, "title");
      boolean rtl = title.getLayoutDirection() == View.LAYOUT_DIRECTION_RTL;
      float y = title.getHeight() / 2f, x = rtl ? title.getWidth() - 10 : 10;
      float empty = rtl ? 2 : title.getWidth() - 2;
      assertFalse("the controller's focus passes it", title.isFocusable());
      assertFalse(title.isClickable());
      ShadowToast.reset();
      // one tap, and two with a pause between them: nothing
      tap(title, x, y, InputDevice.SOURCE_TOUCHSCREEN);
      rest();
      tap(title, x, y, InputDevice.SOURCE_TOUCHSCREEN);
      rest();
      assertEquals(0, toggles[0]);
      assertEquals(0, ShadowToast.shownToastCount());
      tap(title, x, y, InputDevice.SOURCE_TOUCHSCREEN);
      tap(title, x, y, InputDevice.SOURCE_TOUCHSCREEN);
      rest();
      assertEquals(1, toggles[0]);
      assertEquals(activity.getString(R.string.ingame_christmas_on), ShadowToast.getTextOfLatestToast());
      // a mouse's double click
      tap(title, x, y, InputDevice.SOURCE_MOUSE);
      tap(title, x, y, InputDevice.SOURCE_MOUSE);
      rest();
      assertEquals(2, toggles[0]);
      assertEquals(activity.getString(R.string.ingame_christmas_off), ShadowToast.getTextOfLatestToast());
      // beside the logo and its name
      tap(title, empty, y, InputDevice.SOURCE_TOUCHSCREEN);
      tap(title, empty, y, InputDevice.SOURCE_TOUCHSCREEN);
      rest();
      assertEquals(2, toggles[0]);
      // the other pages have a title without the logo
      Method show = CoreMenu.class.getDeclaredMethod("showPage", int.class, boolean.class);
      show.setAccessible(true);
      show.invoke(menu, 1, false);
      layout(menu, width);
      tap(title, x, y, InputDevice.SOURCE_TOUCHSCREEN);
      tap(title, x, y, InputDevice.SOURCE_TOUCHSCREEN);
      rest();
      assertEquals(2, toggles[0]);
    }
  }

  @Test public void theLogo() throws Exception { logo(1920); }

  @Config(qualifiers = "de")
  @Test public void theLogoInGerman() throws Exception { logo(1920); }

  @Config(qualifiers = "ar-ldrtl")
  @Test public void theLogoInArabic() throws Exception { logo(1920); }
}
