package com.ast.cubeevil4.ouya;

import android.content.Context;
import android.content.SharedPreferences;

import java.text.DateFormat;
import java.text.NumberFormat;
import java.util.Date;
import java.util.HashMap;
import java.util.Locale;
import java.util.Map;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * The own achievements (1.3.0-OUYA, the main app's 1.3.0 Achievements; the project owner's decision of 11.12.2026). The
 * core counts and unlocks them (runtime/achievements.cpp, patch 0279) and keeps them in the data folder
 * (achievements.json, never in a save); this class knows their names, texts, groups and goals and reads the core's state
 * (OuyaActivity.nativeAchievementsState) for the menu (OuyaMenu: the main page's entry, the list page) and the overlay
 * (AchievementOverlay).
 *
 * <p>The OUYA has 19 of the main app's 20: "Seeing Red" (20, a chapter on the Berserker difficulty) is left out, the
 * OUYA has no Berserker (the coordinator's order of 11.12.2026). The core is the main app's, unchanged: number 20 stays
 * in the file (an import from the main app keeps it, an export gives it back), it is only never shown or counted here.
 * 1.3.2-OUYA (the main app's 1.3.2, the owner's decision of 12.12.2026): ten more, 50 enemies with each of ten weapons
 * (21..30, patch 0280: Leon's own hits), the group "Weapons" two to a row, the Handcannon's with the red chalice; 29 on
 * the OUYA. 1.3.5-OUYA (the main app's change, the owner's decision of 15./16.12.2026): "Limited Healing" (31, patch
 * 0282) in "Steady Hands"' (13) place; 13 is retired: an old unlock of it is dropped when read, so it is never shown,
 * counted, exported or imported. Still 29 on the OUYA. Then (the owner's choice of 16.12.2026, OUYA only) "Couch
 * Potato" (32): 2 hours of the game's play time in one game (the core, no patch), in "Special"; 30 on the OUYA again.
 * The main app has no 32 (an import there drops it).
 */
final class Achievements {
    /** The core's highest number (runtime/achievements_state.h kMaxId, 1..32): the arrays' size. */
    static final int COUNT = 32;
    /** "Steady Hands", retired (1.3.5-OUYA): never read, written or shown. */
    static final int RETIRED = 13;
    /** "Seeing Red", the main app's Berserker one: not on the OUYA. */
    static final int BERSERKER = 20;
    /** The OUYA's own: "x / 30" (the core's 31 without "Seeing Red"). */
    static final int SHOWN = 30;
    /** The file in the data folder (the game's root), the core's; the ZIP export carries it, "Delete All Data" deletes
     *  it. */
    static final String FILE = "achievements.json";
    /** The menu's switches (OuyaMenu.Settings.PREFS): the overlay, its sound (the game's treasure chime); both on by
     *  default. */
    static final String POPUPS = "achievementPopups", SOUND = "achievementSound";

    static final int PROGRESS = 0, BOSSES = 1, SKILL = 2, COLLECTING = 3, SPECIAL = 4, WEAPONS = 5;
    static final int[] GROUP_NAMES = {R.string.ingame_achv_group_progress, R.string.ingame_achv_group_bosses,
            R.string.ingame_achv_group_skill, R.string.ingame_achv_group_collecting, R.string.ingame_achv_group_special,
            R.string.ingame_achv_group_weapons};

    /** One achievement: its number, group, hard (the red chalice), secret ("???" until unlocked), counter and goal
     *  (null, 0: none), name and text. */
    static final class Def {
        final int id, group;
        final boolean hard, secret;
        final String counter;
        final long goal;
        final int name, text;

        Def(int id, int group, boolean hard, boolean secret, String counter, long goal, int name, int text) {
            this.id = id;
            this.group = group;
            this.hard = hard;
            this.secret = secret;
            this.counter = counter;
            this.goal = goal;
            this.name = name;
            this.text = text;
        }
    }

    /** The OUYA's 30 in the order of their numbers (the core's runtime/achievements_state.h), without 20, "Limited
     *  Healing" (31) in the retired 13's place, "Couch Potato" (32) after 19 in "Special". */
    static final Def[] ALL = {
            new Def(1, PROGRESS, false, false, null, 0, R.string.ingame_achv_1, R.string.ingame_achv_1_text),
            new Def(2, PROGRESS, false, false, null, 0, R.string.ingame_achv_2, R.string.ingame_achv_2_text),
            new Def(3, PROGRESS, false, false, null, 0, R.string.ingame_achv_3, R.string.ingame_achv_3_text),
            new Def(4, PROGRESS, false, false, null, 0, R.string.ingame_achv_4, R.string.ingame_achv_4_text),
            new Def(5, BOSSES, false, false, null, 0, R.string.ingame_achv_5, R.string.ingame_achv_5_text),
            new Def(6, BOSSES, false, false, null, 0, R.string.ingame_achv_6, R.string.ingame_achv_6_text),
            new Def(7, BOSSES, true, true, null, 0, R.string.ingame_achv_7, R.string.ingame_achv_7_text),
            new Def(8, BOSSES, false, true, null, 0, R.string.ingame_achv_8, R.string.ingame_achv_8_text),
            new Def(9, SKILL, false, false, "kills", 100, R.string.ingame_achv_9, R.string.ingame_achv_9_text),
            new Def(10, SKILL, false, false, "heads", 50, R.string.ingame_achv_10, R.string.ingame_achv_10_text),
            new Def(11, SKILL, false, false, "knife", 25, R.string.ingame_achv_11, R.string.ingame_achv_11_text),
            new Def(12, SKILL, false, false, "suplex", 10, R.string.ingame_achv_12, R.string.ingame_achv_12_text),
            new Def(31, SKILL, true, false, null, 0, R.string.ingame_achv_31, R.string.ingame_achv_31_text),
            new Def(14, SKILL, true, false, null, 0, R.string.ingame_achv_14, R.string.ingame_achv_14_text),
            new Def(15, COLLECTING, false, false, "medals", 15, R.string.ingame_achv_15, R.string.ingame_achv_15_text),
            new Def(16, COLLECTING, false, false, "treasures", 30, R.string.ingame_achv_16, R.string.ingame_achv_16_text),
            new Def(17, COLLECTING, false, false, "spent", 500000, R.string.ingame_achv_17, R.string.ingame_achv_17_text),
            new Def(18, SPECIAL, false, false, null, 0, R.string.ingame_achv_18, R.string.ingame_achv_18_text),
            new Def(19, SPECIAL, false, true, null, 0, R.string.ingame_achv_19, R.string.ingame_achv_19_text),
            // 1.3.5-OUYA: the OUYA's own (the couch console, the Potato version)
            new Def(32, SPECIAL, false, false, null, 0, R.string.ingame_achv_32, R.string.ingame_achv_32_text),
            // 1.3.2-OUYA: 50 enemies with each of ten weapons (the main app's 21..30)
            new Def(21, WEAPONS, false, false, "w_handgun", 50, R.string.ingame_achv_21, R.string.ingame_achv_21_text),
            new Def(22, WEAPONS, false, false, "w_punisher", 50, R.string.ingame_achv_22, R.string.ingame_achv_22_text),
            new Def(23, WEAPONS, false, false, "w_red9", 50, R.string.ingame_achv_23, R.string.ingame_achv_23_text),
            new Def(24, WEAPONS, false, false, "w_blacktail", 50, R.string.ingame_achv_24, R.string.ingame_achv_24_text),
            new Def(25, WEAPONS, false, false, "w_matilda", 50, R.string.ingame_achv_25, R.string.ingame_achv_25_text),
            new Def(26, WEAPONS, false, false, "w_killer7", 50, R.string.ingame_achv_26, R.string.ingame_achv_26_text),
            new Def(27, WEAPONS, true, false, "w_handcannon", 50, R.string.ingame_achv_27, R.string.ingame_achv_27_text),
            new Def(28, WEAPONS, false, false, "w_shotgun", 50, R.string.ingame_achv_28, R.string.ingame_achv_28_text),
            new Def(29, WEAPONS, false, false, "w_rifle", 50, R.string.ingame_achv_29, R.string.ingame_achv_29_text),
            new Def(30, WEAPONS, false, false, "w_tmp", 50, R.string.ingame_achv_30, R.string.ingame_achv_30_text),
    };

    /** One of the OUYA's 30, null for 20 (Berserker), the retired 13 and anything else. */
    static Def def(int id) {
        for (Def d : ALL)
            if (d.id == id)
                return d;
        return null;
    }

    /** The core's state (the file's text with "paused" and "marked"). */
    static final class State {
        /** The unlock's time of each (index = number, seconds since 1970), 0: locked. */
        final long[] when = new long[COUNT + 1];
        final Map<String, Long> counters = new HashMap<String, Long>();
        /** A cheat blocks them now; the game is marked (a one-time cheat button, the debug menu or a debug start). */
        boolean paused, marked;

        /** How many of the OUYA's 30 are unlocked (20 is not counted). */
        int unlocked() {
            int n = 0;
            for (Def d : ALL)
                if (when[d.id] != 0)
                    n++;
            return n;
        }

        long counter(String name) {
            Long v = name == null ? null : counters.get(name);
            return v == null ? 0 : v;
        }

        /** The last one of the 30 unlocked (0: none). */
        int last() {
            int best = 0;
            for (Def d : ALL)
                if (when[d.id] != 0 && (best == 0 || when[d.id] >= when[best]))
                    best = d.id;
            return best;
        }
    }

    private static final Pattern PAIR = Pattern.compile("\\[\\s*(\\d+)\\s*,\\s*(\\d+)\\s*\\]");
    private static final Pattern NUMBER = Pattern.compile("\"(\\w+)\"\\s*:\\s*(-?\\d+)");
    private static final Pattern FORMAT = Pattern.compile("\"format\"\\s*:\\s*(\\d+)");

    /** Reads the core's text; null when it is not the achievements' state (no core, another format). */
    static State parse(String json) {
        if (json == null)
            return null;
        Matcher format = FORMAT.matcher(json);
        if (!format.find() || !"1".equals(format.group(1)))
            return null;
        State s = new State();
        int at = json.indexOf("\"unlocked\"");
        if (at >= 0) {
            int open = json.indexOf('[', at), close = closing(json, open);
            if (open >= 0 && close > open) {
                Matcher m = PAIR.matcher(json.substring(open + 1, close));
                while (m.find()) {
                    int id = parseInt(m.group(1));
                    long when = parseLong(m.group(2));
                    if (id >= 1 && id <= COUNT && id != RETIRED && when > 0)
                        s.when[id] = when;
                }
            }
        }
        int counters = json.indexOf("\"counters\"");
        if (counters >= 0) {
            int open = json.indexOf('{', counters), close = open < 0 ? -1 : json.indexOf('}', open);
            if (open >= 0 && close > open) {
                Matcher m = NUMBER.matcher(json.substring(open + 1, close));
                while (m.find())
                    s.counters.put(m.group(1), Math.max(0, parseLong(m.group(2))));
            }
        }
        Matcher m = NUMBER.matcher(json);
        while (m.find()) {
            if ("paused".equals(m.group(1)))
                s.paused = !"0".equals(m.group(2));
            if ("marked".equals(m.group(1)))
                s.marked = !"0".equals(m.group(2));
        }
        return s;
    }

    /** The `]` that closes the `[` at `open` (nested arrays), -1 when there is none. */
    private static int closing(String s, int open) {
        if (open < 0)
            return -1;
        int depth = 0;
        for (int i = open; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c == '[')
                depth++;
            else if (c == ']' && --depth == 0)
                return i;
        }
        return -1;
    }

    private static int parseInt(String s) {
        try {
            return Integer.parseInt(s);
        } catch (NumberFormatException e) {
            return -1;
        }
    }

    private static long parseLong(String s) {
        try {
            return Long.parseLong(s);
        } catch (NumberFormatException e) {
            return Long.MAX_VALUE;
        }
    }

    /** The counters' names in the file's order (runtime/achievements_state.h). */
    static final String[] COUNTERS = {"kills", "heads", "knife", "suplex", "treasures", "spent", "medals",
            // 1.3.2-OUYA: the kills with each of the ten weapons (patch 0280: Leon's own hits only)
            "w_handgun", "w_punisher", "w_red9", "w_blacktail", "w_matilda", "w_killer7", "w_handcannon", "w_shotgun",
            "w_rifle", "w_tmp"};

    /** The file's text of `s` (format 1; none waits to be shown). All 20 numbers: a main app's 20 stays in it. */
    static String toJson(State s) {
        StringBuilder t = new StringBuilder("{\"format\":1,\"unlocked\":[");
        boolean first = true;
        for (int id = 1; id <= COUNT; id++) {
            if (s.when[id] == 0)
                continue;
            t.append(first ? "" : ",").append('[').append(id).append(',').append(s.when[id]).append(']');
            first = false;
        }
        t.append("],\"pending\":[],\"counters\":{");
        for (int i = 0; i < COUNTERS.length; i++)
            t.append(i == 0 ? "" : ",").append('"').append(COUNTERS[i]).append("\":")
                    .append(Math.min(4000000000L, s.counter(COUNTERS[i])));
        return t.append("}}").toString();
    }

    /**
     * The import of a ZIP: this device's achievements and the ZIP's together, so an older backup takes nothing away:
     * unlocked in either (the earlier date), each counter the larger. Null when `in` is not the file.
     */
    static String merge(String now, String in) {
        State a = parse(now), b = parse(in);
        if (b == null)
            return null;
        if (a == null)
            a = new State();
        for (int id = 1; id <= COUNT; id++)
            if (b.when[id] != 0 && (a.when[id] == 0 || b.when[id] < a.when[id]))
                a.when[id] = b.when[id];
        for (String c : COUNTERS)
            a.counters.put(c, Math.max(a.counter(c), b.counter(c)));
        return toJson(a);
    }

    /** Whether `data` is the achievements' file (format 1). */
    static boolean isFile(byte[] data) {
        if (data == null || data.length < 2 || data.length > 65536)
            return false;
        String t = utf8(data);
        return t.trim().startsWith("{") && t.contains("\"unlocked\"") && parse(t) != null;
    }

    /** UTF-8 text (StandardCharsets is Android 4.4's). */
    static String utf8(byte[] data) {
        try {
            return new String(data, "UTF-8");
        } catch (java.io.UnsupportedEncodingException e) {
            throw new IllegalStateException(e);
        }
    }

    static byte[] utf8(String text) {
        try {
            return text.getBytes("UTF-8");
        } catch (java.io.UnsupportedEncodingException e) {
            throw new IllegalStateException(e);
        }
    }

    /** The state from the core now; null before the game runs. */
    static State fromCore() {
        try {
            return parse(OuyaActivity.nativeAchievementsState());
        } catch (UnsatisfiedLinkError e) {
            return null;
        }
    }

    /** "37 / 100" (the language's digit groups: "123,456 / 500,000"); "" without a goal. The count stops at the goal. */
    static String progress(Def d, State s, Locale locale) {
        if (d.goal <= 0 || s == null)
            return "";
        NumberFormat n = NumberFormat.getIntegerInstance(locale);
        return n.format(Math.min(d.goal, s.counter(d.counter))) + " / " + n.format(d.goal);
    }

    /** How far: 0..1 (an unlocked one 1, one without a goal 0 until unlocked). */
    static float fraction(Def d, State s) {
        if (s == null)
            return 0f;
        if (s.when[d.id] != 0)
            return 1f;
        if (d.goal <= 0)
            return 0f;
        return Math.min(1f, (float) s.counter(d.counter) / d.goal);
    }

    /** The unlock's date in the language's medium form ("03.12.2026", "Dec 3, 2026"). */
    static String date(long seconds, Locale locale) {
        return DateFormat.getDateInstance(DateFormat.MEDIUM, locale).format(new Date(seconds * 1000L));
    }

    private static SharedPreferences prefs(Context c) {
        return c.getSharedPreferences(OuyaMenu.Settings.PREFS, Context.MODE_PRIVATE);
    }

    static boolean popups(Context c) { return prefs(c).getBoolean(POPUPS, true); }

    static boolean sound(Context c) { return prefs(c).getBoolean(SOUND, true); }

    static void set(Context c, String key, boolean on) { prefs(c).edit().putBoolean(key, on).apply(); }

    /** The languages whose letters the overlay's serif font (Droid Serif on Android 4.1) lacks or draws poorly: the
     *  system's own font for them (the project owner's decision of 11.12.2026: the band stays, nothing as boxes). */
    static boolean systemFont(Locale locale) {
        String l = locale == null ? "" : locale.getLanguage();
        return l.equals("ar") || l.equals("ja") || l.equals("ko") || l.equals("ru") || l.equals("zh") || l.equals("hi")
                || l.equals("fa") || l.equals("he") || l.equals("iw") || l.equals("th") || l.equals("uk");
    }

    /** Right to left (TextUtils.getLayoutDirectionFromLocale is Android 4.2's): Arabic, Persian, Hebrew, Urdu. */
    static boolean rightToLeft(Locale locale) {
        String l = locale == null ? "" : locale.getLanguage();
        return l.equals("ar") || l.equals("fa") || l.equals("he") || l.equals("iw") || l.equals("ur");
    }

    private Achievements() {}
}
