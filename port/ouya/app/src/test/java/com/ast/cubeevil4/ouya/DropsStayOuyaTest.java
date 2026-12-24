package com.ast.cubeevil4.ouya;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.app.Application;
import android.content.SharedPreferences;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.TextView;

import java.io.File;
import java.util.Locale;

import org.junit.After;
import org.junit.Assume;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.GraphicsMode;

/**
 * 1.3.8-OUYA (the project owner, 24.12.2026, through the coordinator; the main app's 1.3.9): the cheat "Drops stay"
 * (aim bit 18, runtime/keep_drops.cpp, patch 0287) on the cheat page under "Bloody mode" and "Neck break (HUNK)",
 * alone over the whole row, off by default; it changes nothing of the cheats' word the core judges the achievements
 * by (Enemies and world pause none) and has no star. Pictures for the project owner only with RE4_DROPS_SHOTS (a
 * folder).
 */
@RunWith(RobolectricTestRunner.class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = 33, application = Application.class, shadows = AchievementsOuyaTest.Natives.class,
        qualifiers = "w960dp-h540dp-land-mdpi")
public class DropsStayOuyaTest {
    private static final String[] LANGUAGES = {"de", "fr", "es", "it", "pt", "ru", "ar", "hi", "in", "zh"};
    private static final int BIT = 1 << 18;
    private SharedPreferences prefs;

    @Before
    public void setUp() {
        AchievementsOuyaTest.Natives.clear();
        Locale.setDefault(Locale.US);
        prefs = RuntimeEnvironment.getApplication().getSharedPreferences(OuyaMenu.Settings.PREFS, 0);
        prefs.edit().clear().commit();
    }

    @After
    public void after() {
        Locale.setDefault(Locale.US);
    }

    /** The cheat page's body, laid out 900 wide. */
    private static ViewGroup page(Activity activity) throws Exception {
        OuyaMenu menu = new OuyaMenu(activity, AchievementsOuyaTest.host());
        AchievementsOuyaTest.show(menu, OuyaMenu.CHEATS);
        ViewGroup body = AchievementsOuyaTest.body(menu);
        LaserOuyaTest.lay(body);
        return body;
    }

    private static Button drops(Activity a, ViewGroup body) {
        return LaserOuyaTest.find(body, a.getString(R.string.ingame_cheat_keep_drops) + " ");
    }

    @Test
    public void underBloodyModeOverTheWholeRow() throws Exception {
        Activity activity = Robolectric.buildActivity(Activity.class).create().get();
        ViewGroup body = page(activity);
        Button drops = drops(activity, body);
        WideRowsOuyaTest.wideUnder(body, LaserOuyaTest.find(body, activity.getString(R.string.ingame_cheat_bloody)),
                LaserOuyaTest.find(body, activity.getString(R.string.ingame_cheat_neck_break)), drops);
        assertEquals("off by default, no star", toggle(activity, false), drops.getText().toString());
        assertFalse(drops.isSelected());
        // its help line after the neck break's
        int neck = helpIndex(body, activity.getString(R.string.ingame_cheat_neck_break_help));
        assertEquals(neck + 1, helpIndex(body, activity.getString(R.string.ingame_cheat_keep_drops_help)));
    }

    @Test
    public void theCoreGetsBit18() throws Exception {
        assertEquals("off by default", 0, OuyaMenu.Settings.aim(prefs) & BIT);
        // every other switch of the aim word on: bit 18 stays free, the aim speed in bits 8..17
        prefs.edit().putBoolean(OuyaMenu.Settings.INVERT, true).putBoolean(OuyaMenu.Settings.AUTO_AIM, true)
                .putBoolean(OuyaMenu.Settings.ALWAYS_RUN, true).putBoolean(OuyaMenu.Settings.FAR_CAMERA, true)
                .putInt(OuyaMenu.Settings.STACK_MAX, 999).putBoolean(OuyaMenu.Settings.MERCHANT_WEAPONS, true)
                .putBoolean(OuyaMenu.Settings.MERCHANT_TUNES, true).putBoolean(OuyaMenu.Settings.BLOODY, true)
                .putInt(OuyaMenu.Settings.RAPID_MODE, 3).putBoolean(OuyaMenu.Settings.KNIFE_PARRY, true).commit();
        int others = OuyaMenu.Settings.aim(prefs);
        assertEquals(0, others & BIT);
        assertEquals(100, others >> 8 & 0x3FF);
        prefs.edit().putBoolean(OuyaMenu.Settings.KEEP_DROPS, true).commit();
        assertEquals(others | BIT, OuyaMenu.Settings.aim(prefs));
        // the switch on the page
        prefs.edit().clear().commit();
        Activity activity = Robolectric.buildActivity(Activity.class).create().get();
        int cheats = OuyaMenu.Settings.cheats(prefs);
        ViewGroup body = page(activity);
        Button drops = drops(activity, body);
        assertNotNull(drops);
        drops.performClick();
        assertTrue(prefs.getBoolean(OuyaMenu.Settings.KEEP_DROPS, false));
        assertEquals(BIT, OuyaMenu.Settings.aim(prefs) & BIT);
        assertTrue(drops.isSelected());
        assertEquals(toggle(activity, true), drops.getText().toString());
        // the achievements: the core's word of the cheats (RE4_CHEATS) does not change, no star
        assertEquals(cheats, OuyaMenu.Settings.cheats(prefs));
        assertFalse(OuyaMenu.COSTS.contains(R.string.ingame_cheat_keep_drops));
        drops.performClick();
        assertFalse(prefs.getBoolean(OuyaMenu.Settings.KEEP_DROPS, true));
        assertEquals(0, OuyaMenu.Settings.aim(prefs) & BIT);
    }

    @Test
    public void everyLanguageHasItsTexts() {
        Activity english = Robolectric.buildActivity(Activity.class).create().get();
        int[] ids = {R.string.ingame_cheat_keep_drops, R.string.ingame_cheat_keep_drops_help};
        String[] inEnglish = new String[ids.length];  // before the qualifiers change every activity's resources
        for (int i = 0; i < ids.length; i++)
            inEnglish[i] = english.getString(ids[i]);
        assertEquals("Drops stay", inEnglish[0]);
        for (String language : LANGUAGES) {
            RuntimeEnvironment.setQualifiers(language + "-w960dp-h540dp-land-mdpi");
            Activity a = Robolectric.buildActivity(Activity.class).create().get();
            for (int i = 0; i < ids.length; i++) {
                String t = a.getString(ids[i]);
                assertFalse(language, t.isEmpty());
                assertNotEquals(language, inEnglish[i], t);
            }
            // the help line begins with the switch's name, as every help line of the page
            assertTrue(language, a.getString(ids[1]).startsWith(a.getString(ids[0])));
        }
    }

    /** English and German: the whole cheat page, and its rows from "Merchant" to the new one, off and on. */
    @Test
    public void pageAsPictures() throws Exception {
        String folder = System.getenv("RE4_DROPS_SHOTS");
        Assume.assumeTrue(folder != null && !folder.isEmpty());
        for (String language : new String[] {"en", "de"}) {
            try {
                RuntimeEnvironment.setQualifiers((language.equals("en") ? "" : language + "-")
                        + "w960dp-h540dp-land-mdpi");
                Locale.setDefault(new Locale(language));
                for (int on = 0; on <= 1; on++) {
                    prefs.edit().clear().putBoolean(OuyaMenu.Settings.KEEP_DROPS, on == 1).commit();
                    Activity activity = Robolectric.buildActivity(Activity.class).create().get();
                    ViewGroup body = page(activity);
                    body.setLayoutDirection(View.LAYOUT_DIRECTION_LTR);  // Android 4.1 has none
                    LaserOuyaTest.lay(body);
                    if (on == 0)
                        LaserOuyaTest.save(body, 0, body.getMeasuredHeight(),
                                new File(folder, language + "-cheats-ganze-seite.png"));
                    Button first = LaserOuyaTest.find(body, activity.getString(R.string.ingame_cheat_merchant_weapons));
                    Button drops = drops(activity, body);
                    int top = Math.max(0, LaserOuyaTest.topIn(first, body) - 20);
                    int bottom = Math.min(body.getMeasuredHeight(), LaserOuyaTest.topIn(drops, body)
                            + drops.getHeight() + 24);
                    LaserOuyaTest.save(body, top, bottom, new File(folder,
                            language + (on == 1 ? "-cheats-ausschnitt-an.png" : "-cheats-ausschnitt-aus.png")));
                }
            } finally {
                Locale.setDefault(Locale.US);
            }
        }
    }

    private static int helpIndex(ViewGroup body, String text) {
        for (int i = 0; i < body.getChildCount(); i++) {
            View v = body.getChildAt(i);
            if (v instanceof TextView && ((TextView) v).getText().toString().equals(text))
                return i;
        }
        throw new AssertionError("no line " + text);
    }

    private static String toggle(Activity a, boolean on) {
        return a.getString(R.string.ingame_toggle_value, a.getString(R.string.ingame_cheat_keep_drops),
                a.getString(on ? R.string.ingame_on : R.string.ingame_off));
    }
}
