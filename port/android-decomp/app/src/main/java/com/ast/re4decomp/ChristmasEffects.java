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
 * A double tap on the logo in the menu's header (CoreMenu) turns them the other way, at once, anywhere, on any day:
 * - on: kept (also over a restart of the app) until the next double tap;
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
  /** GRAPHICS_PREFS: switched on by a double tap; the year whose three days they were switched off in. */
  static final String ON = "christmasOn", OFF_YEAR = "christmasOffYear";

  /** Whether the device is in a country with a Christmas tradition; asked only on the three days. */
  interface Country {
    boolean celebrates();
  }

  private ChristmasEffects() {}

  private static boolean days(Calendar now) {
    int day = now.get(Calendar.DAY_OF_MONTH);
    return now.get(Calendar.MONTH) == Calendar.DECEMBER && day >= FIRST_DAY && day <= LAST_DAY;
  }

  /** Whether they show at `now` (in its own time zone). */
  static boolean active(SharedPreferences prefs, Calendar now, Country country) {
    if (prefs.getBoolean(ON, false)) return true;
    return days(now) && prefs.getInt(OFF_YEAR, 0) != now.get(Calendar.YEAR) && country.celebrates();
  }

  /** The double tap: the other way round; returns whether they show now. */
  static boolean toggle(SharedPreferences prefs, Calendar now, Country country) {
    boolean on = !active(prefs, now, country);
    SharedPreferences.Editor e = prefs.edit().remove(ON).remove(OFF_YEAR);
    if (on) e.putBoolean(ON, true);
    else if (days(now)) e.putInt(OFF_YEAR, now.get(Calendar.YEAR));
    e.apply();
    return on;
  }
}
