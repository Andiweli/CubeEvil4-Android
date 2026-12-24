package com.ast.re4decomp;

import android.content.SharedPreferences;
import java.util.Calendar;

/**
 * The Christmas effects (Leon's Santa hat, the enemies' elf hats ...), all together. The project owner, 23.12.2026: "sollen
 * wie besprochen von 24.12. bis inkl 26.12. aktiv sein, sich aber per Doppel-Tap auf das CubeEvil4 Logo oben links im
 * Ingame-Menu aktivieren und deaktivieren lassen. Das soll auch für alle gelten, auch Länder ohne Weihnachtstradition. Und
 * ebenso für meine Debugversion".
 *
 * By themselves on December 24, 25 and 26 of every year, by the device's own clock and time zone, from midnight to
 * midnight, in the countries with a Christmas tradition (ChristmasCountry); a debug build has no rule of its own any more.
 * A double tap on the logo in the menu's header (CoreMenu) turns them the other way, at once, anywhere, but since 1.3.9
 * only from December 1 to 26 (the project owner, 24.12.2026: "nur bis inklusive 26.12 nutzbar ... (auch mit Doppeltippen
 * aufs Icon)", "jedes Jahr von 1.12 bis inkl 26.12."); on every other day they never show and the double tap does nothing:
 * - on: kept (also over a restart of the app) until the next double tap, at most to the end of that December 26;
 * - off: back to the rule above; on one of the three days they stay off for the rest of that year's three days, so that
 *   they come by themselves again the next Christmas.
 *
 * CoreActivity asks twice a second, so they come and go at midnight while the game runs. The core draws them
 * (runtime/santa_hat.cpp, elf_hat.cpp, patch 0285) and gets the word as bit 7 of the Potato mask (CoreBridge.potatoSent);
 * the benchmark sends its own mask, so it measures without them.
 */
final class ChristmasEffects {
  /** Bit 7 of the Potato mask the core gets (potato.cpp re4_potato_set). */
  static final int CORE_BIT = 128;
  static final int FIRST_DAY = 24, LAST_DAY = 26;
  /** The double tap works from this day of December on, to LAST_DAY. */
  static final int FIRST_TAP_DAY = 1;
  /** GRAPHICS_PREFS: the year they were switched on in by a double tap; the year whose three days they were switched off
   *  in. ON is 1.3.8's switch without a year (it came out on 23.12.2026): it counts for 2026. */
  static final String ON_YEAR = "christmasOnYear", OFF_YEAR = "christmasOffYear", ON = "christmasOn";
  private static final int YEAR_OF_1_3_8 = 2026;

  /** Whether the device is in a country with a Christmas tradition; asked only on the three days. */
  interface Country {
    boolean celebrates();
  }

  private ChristmasEffects() {}

  private static boolean december(Calendar now, int first) {
    int day = now.get(Calendar.DAY_OF_MONTH);
    return now.get(Calendar.MONTH) == Calendar.DECEMBER && day >= first && day <= LAST_DAY;
  }

  private static boolean days(Calendar now) {
    return december(now, FIRST_DAY);
  }

  private static boolean switchedOn(SharedPreferences prefs, int year) {
    return prefs.getInt(ON_YEAR, prefs.getBoolean(ON, false) ? YEAR_OF_1_3_8 : 0) == year;
  }

  /** Whether they show at `now` (in its own time zone). */
  static boolean active(SharedPreferences prefs, Calendar now, Country country) {
    if (!december(now, FIRST_TAP_DAY)) return false;
    if (switchedOn(prefs, now.get(Calendar.YEAR))) return true;
    return days(now) && prefs.getInt(OFF_YEAR, 0) != now.get(Calendar.YEAR) && country.celebrates();
  }

  /** The double tap: the other way round; returns whether they show now, null (and nothing changes) outside December 1 to
   *  26. */
  static Boolean toggle(SharedPreferences prefs, Calendar now, Country country) {
    if (!december(now, FIRST_TAP_DAY)) return null;
    boolean on = !active(prefs, now, country);
    SharedPreferences.Editor e = prefs.edit().remove(ON).remove(ON_YEAR).remove(OFF_YEAR);
    if (on) e.putInt(ON_YEAR, now.get(Calendar.YEAR));
    else if (days(now)) e.putInt(OFF_YEAR, now.get(Calendar.YEAR));
    e.apply();
    return on;
  }
}
