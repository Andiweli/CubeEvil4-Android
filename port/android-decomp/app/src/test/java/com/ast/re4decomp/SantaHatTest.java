package com.ast.re4decomp;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import android.app.Application;
import android.content.Context;
import android.content.SharedPreferences;
import java.util.Calendar;
import java.util.GregorianCalendar;
import java.util.TimeZone;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;

/** The Christmas hat's days: December 24 to 26, a debug build always. */
@RunWith(RobolectricTestRunner.class)
@Config(sdk = 28, application = Application.class, shadows = CoreMenuLayoutTest.Bridge.class)
public class SantaHatTest {
  private static Calendar at(int year, int month, int day, int hour, int minute, int second) {
    Calendar c = new GregorianCalendar(TimeZone.getTimeZone("Europe/Vienna"));
    c.clear();
    c.set(year, month - 1, day, hour, minute, second);
    return c;
  }

  @Test public void releaseOnTheThreeDaysOnly() {
    assertFalse(SantaHat.worn(false, at(2026, 12, 23, 0, 0, 0), () -> true));
    assertFalse(SantaHat.worn(false, at(2026, 12, 23, 23, 59, 59), () -> true));
    assertTrue(SantaHat.worn(false, at(2026, 12, 24, 0, 0, 0), () -> true));
    assertTrue(SantaHat.worn(false, at(2026, 12, 25, 12, 0, 0), () -> true));
    assertTrue(SantaHat.worn(false, at(2026, 12, 26, 23, 59, 59), () -> true));
    assertFalse(SantaHat.worn(false, at(2026, 12, 27, 0, 0, 0), () -> true));
  }

  @Test public void everyYearAndNoOtherMonth() {
    for (int year = 2026; year <= 2032; year++) {
      int days = 0;
      Calendar c = at(year, 1, 1, 12, 0, 0);
      while (c.get(Calendar.YEAR) == year) {
        if (SantaHat.worn(false, c, () -> true)) {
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
    assertTrue(SantaHat.worn(false, vienna, () -> true));
    assertFalse(SantaHat.worn(false, west, () -> true));
  }

  @Test public void onlyWhereChristmasIsAtHome() {
    assertFalse(SantaHat.worn(false, at(2026, 12, 25, 12, 0, 0), () -> false));
    assertTrue(SantaHat.worn(true, at(2026, 12, 25, 12, 0, 0), () -> false));
    // on the other days, and in a debug build, the country is not even asked
    SantaHat.Country never = () -> { throw new AssertionError("asked"); };
    assertFalse(SantaHat.worn(false, at(2026, 12, 23, 12, 0, 0), never));
    assertTrue(SantaHat.worn(true, at(2026, 7, 1, 12, 0, 0), never));
  }

  @Test public void debugAlways() {
    assertTrue(SantaHat.worn(true, at(2026, 12, 23, 12, 0, 0), () -> true));
    assertTrue(SantaHat.worn(true, at(2026, 12, 24, 12, 0, 0), () -> true));
    assertTrue(SantaHat.worn(true, at(2026, 12, 27, 12, 0, 0), () -> true));
    assertTrue(SantaHat.worn(true, at(2027, 7, 1, 12, 0, 0), () -> true));
  }

  @Test public void theCoresMask() {
    Context c = RuntimeEnvironment.getApplication();
    SharedPreferences g = c.getSharedPreferences("santa-hat-test", Context.MODE_PRIVATE);
    int without = CoreBridge.potatoSent(g);
    assertEquals(0, without & SantaHat.CORE_BIT);
    CoreBridge.hatBit = SantaHat.CORE_BIT;
    try {
      assertEquals(without | 128, CoreBridge.potatoSent(g));
      // no Potato switch: the menu's own mask (the bloom's rule) stays as it was
      assertEquals(0, CoreBridge.potatoMask(g) & SantaHat.CORE_BIT);
    } finally {
      CoreBridge.hatBit = 0;
    }
  }
}
