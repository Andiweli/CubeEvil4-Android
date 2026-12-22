package com.ast.re4decomp;

import android.content.Context;
import android.os.Build;
import android.telephony.TelephonyManager;
import java.util.Arrays;
import java.util.HashSet;
import java.util.Locale;
import java.util.Set;
import java.util.TimeZone;

/**
 * Where the Christmas effects (ChristmasEffects) come by themselves: in the countries with a Christmas tradition (the project
 * owner, 22.12.2026: "Prüfe auch die Möglichkeit, dass dieser Weihnachts-Gag nur in mehrheitlich christlichen Ländern
 * automatisch aktiv ist", 23.12.2026 from three lists: "Länder mit Weihnachtstradition").
 *
 * The country is the SIM card's, else the time zone's, else the region of the system language (the last, as many
 * handhelds stay on "English (United States)"); unknown: none. No permission, no location, no network; it is asked only on
 * the three days, kept nowhere, not logged and not sent.
 */
final class ChristmasCountry {
  /** The countries and territories with a Christian majority (Pew Research, Global Religious Change, appendix B, 2020;
   *  the small ones that table leaves out by their own custom), ISO 3166 codes. */
  private static final String MAJORITY =
      // Europe and the Caucasus
      "AD AM AT AX BE BG BY CH CY DE DK EE ES FI FO GE GG GI GR HR HU IE IS IT JE LI LT LU LV MC MD ME MK MT NO PL PT RO RS RU SE SI"
          + " SJ SK SM UA VA"
          // the Americas
          + " AG AI AR AW BB BL BM BO BQ BR BS BZ CA CL CO CR CU CW DM DO EC FK GD GF GL GP GT GY HN HT JM KN KY LC MF MQ MS"
          + " MX NI PA PE PM PR PY SR SV SX TC TT US VC VE VG VI"
          // Africa
          + " AO BI BJ BW CD CF CG CM CV ET GA GH GQ KE LR LS MG MW MZ NA RE RW SC SH SS ST SZ TG TZ UG ZA ZM ZW"
          // Asia and the Pacific
          + " AS CK FJ FM GU KI MH MP NC NF NR NU PF PG PH PN PW SB TK TL TO TV VU WF WS";
  /** No Christian majority (any more), but Christmas is everyone's holiday. */
  private static final String TRADITION = "AU CX CZ FR GB IM NL NZ UY";

  private static final Set<String> ALL = new HashSet<>(Arrays.asList((MAJORITY + " " + TRADITION).split(" ")));

  private ChristmasCountry() {}

  /** Whether this device is in one of them. */
  static boolean here(Context c) {
    return celebrates(country(simCountry(c), zoneCountry(TimeZone.getDefault().getID()), Locale.getDefault().getCountry()));
  }

  static boolean celebrates(String country) {
    return ALL.contains(country);
  }

  /** The first of the three that names a country, in capitals; "": none does. */
  static String country(String sim, String zone, String language) {
    for (String s : new String[] {sim, zone, language}) {
      String code = s == null ? "" : s.trim().toUpperCase(Locale.ROOT);
      if (code.length() == 2 && letter(code.charAt(0)) && letter(code.charAt(1))) return code;
    }
    return "";
  }

  private static boolean letter(char c) {
    return c >= 'A' && c <= 'Z';
  }

  /** The SIM card's country, "" without one or on a device without a phone. */
  private static String simCountry(Context c) {
    try {
      TelephonyManager phone = (TelephonyManager) c.getSystemService(Context.TELEPHONY_SERVICE);
      return phone == null ? "" : phone.getSimCountryIso();
    } catch (RuntimeException e) {  // no telephony (UnsupportedOperationException since Android 15), a maker's own check
      return "";
    }
  }

  /** The time zone's country ("Europe/Vienna": AT), "001" for one without (UTC); "" before Android 7. */
  static String zoneCountry(String zone) {
    if (Build.VERSION.SDK_INT < 24) return "";
    try {
      return android.icu.util.TimeZone.getRegion(zone);
    } catch (IllegalArgumentException e) {  // a zone it does not know ("GMT+01:00")
      return "";
    }
  }
}
