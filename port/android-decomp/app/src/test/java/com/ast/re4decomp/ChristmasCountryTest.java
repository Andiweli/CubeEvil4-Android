package com.ast.re4decomp;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import android.app.Application;
import android.content.Context;
import android.telephony.TelephonyManager;
import java.util.Locale;
import java.util.TimeZone;
import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;

/** Where the Christmas effects come by themselves: the SIM card, else the time zone, else the language's region. */
@RunWith(RobolectricTestRunner.class)
@Config(sdk = 28, application = Application.class)
public class ChristmasCountryTest {
  private TimeZone zone;
  private Locale language;

  @Before public void keep() {
    zone = TimeZone.getDefault();
    language = Locale.getDefault();
  }

  @After public void restore() {
    TimeZone.setDefault(zone);
    Locale.setDefault(language);
  }

  private static boolean here(String sim, String zone, Locale language) {
    Context c = RuntimeEnvironment.getApplication();
    Shadows.shadowOf((TelephonyManager) c.getSystemService(Context.TELEPHONY_SERVICE)).setSimCountryIso(sim);
    TimeZone.setDefault(TimeZone.getTimeZone(zone));
    Locale.setDefault(language);
    return ChristmasCountry.here(c);
  }

  @Test public void theList() {
    for (String on : "AT DE CH IT US GB BR FR NL CZ AU NZ PL ES MX PH ZA UY EE BJ TG ET LI FO".split(" ")) {
      assertTrue(on, ChristmasCountry.celebrates(on));
    }
    for (String off : "SA TR JP CN IN ID IR IL EG MA PK TH KR NG BA XK TD CI ER MU".split(" ")) {
      assertFalse(off, ChristmasCountry.celebrates(off));
    }
    assertFalse(ChristmasCountry.celebrates(""));
    assertFalse(ChristmasCountry.celebrates("001"));
  }

  @Test public void theSimCardFirst() {
    assertTrue(here("at", "Asia/Tokyo", Locale.JAPAN));
    assertFalse(here("tr", "Europe/Vienna", Locale.US));
    assertFalse(here("sa", "Europe/London", Locale.UK));
    assertTrue(here("br", "UTC", Locale.JAPAN));
  }

  @Test public void withoutASimCardTheTimeZone() {
    assertTrue(here("", "Europe/Vienna", Locale.JAPAN));
    assertTrue(here("", "America/Sao_Paulo", Locale.ROOT));
    // a handheld left on English (United States)
    assertFalse(here("", "Asia/Tokyo", Locale.US));
    assertFalse(here("", "Asia/Riyadh", Locale.US));
    assertFalse(here("", "Europe/Istanbul", Locale.US));
  }

  @Test public void elseTheLanguagesRegion() {
    assertTrue(here("", "UTC", Locale.US));
    assertTrue(here("", "GMT+01:00", Locale.GERMANY));
    assertFalse(here("", "UTC", Locale.JAPAN));
    assertFalse(here("", "UTC", Locale.ENGLISH));
    assertFalse(here("", "UTC", Locale.ROOT));
  }

  @Test public void whichOneNamesACountry() {
    assertEquals("AT", ChristmasCountry.country("at", "JP", "US"));
    assertEquals("JP", ChristmasCountry.country("", "JP", "US"));
    assertEquals("US", ChristmasCountry.country(null, "001", "US"));
    assertEquals("", ChristmasCountry.country("901", "", "419"));
    assertEquals("", ChristmasCountry.country(null, null, null));
  }
}
