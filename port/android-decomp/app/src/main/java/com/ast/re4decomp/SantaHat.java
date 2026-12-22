package com.ast.re4decomp;

import java.util.Calendar;

/**
 * The Christmas hat on the player's head (the project owner, 22.12.2026: "Sie soll aber vorerst nur am 24. , 25, und 26.
 * Dezember automatisch auf Leons Kopf sein. In der Debug Version soll sie vorerst immer zu sehen sein."): on December
 * 24, 25 and 26 of every year by the device's own clock and time zone, from midnight to midnight; a debug build always
 * has it. A release build only where Christmas is at home (ChristmasCountry). The enemies' hats come with it
 * (runtime/elf_hat.cpp). There is no switch in the menu. CoreActivity asks twice a second, so it comes and goes at midnight while the
 * game runs. The core draws it (runtime/santa_hat.cpp, patch 0285) and gets the word as bit 7 of the Potato mask
 * (CoreBridge.potatoSent); the benchmark sends its own mask, so it measures without the hat.
 */
final class SantaHat {
  /** Bit 7 of the Potato mask the core gets (potato_bits.h kPotatoHat). */
  static final int CORE_BIT = 128;
  static final int FIRST_DAY = 24, LAST_DAY = 26;

  /** Whether the device is in a country with a Christmas tradition; asked only on the three days. */
  interface Country {
    boolean celebrates();
  }

  private SantaHat() {}

  /** Whether the hat is worn at `now` (in its own time zone); a debug build always wears it. */
  static boolean worn(boolean debugBuild, Calendar now, Country country) {
    if (debugBuild) return true;
    int day = now.get(Calendar.DAY_OF_MONTH);
    return now.get(Calendar.MONTH) == Calendar.DECEMBER && day >= FIRST_DAY && day <= LAST_DAY && country.celebrates();
  }
}
