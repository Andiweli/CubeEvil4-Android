package com.ast.cubeevil4.ouya;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.app.Application;
import android.content.SharedPreferences;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.TextView;

import java.io.File;
import java.lang.reflect.Field;
import java.util.ArrayList;
import java.util.List;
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
 * "Reload with L1" of 1.3.7-OUYA (the project owner, 20.12.2026: "L1, eigener Schalter an"): the controller's L1 and a
 * PS2-style pad's button 7 ask the core for one reload (nativeQuickReload, patch 0241) in play, once per press, with
 * the switch on (the default); no GameCube button. CONTROLS has the switch in a row "Controller" above the keyboard's
 * "Reload without aiming", its help in all the menu's languages. Pictures for the project owner only with
 * RE4_RELOAD_L1_SHOTS (a folder).
 */
@RunWith(RobolectricTestRunner.class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = 33, application = Application.class, shadows = AchievementsOuyaTest.Natives.class,
        qualifiers = "w960dp-h540dp-land-mdpi")
public class ReloadL1OuyaTest {
    private static final String[] LANGUAGES = {"de", "fr", "es", "it", "pt", "ru", "ar", "hi", "in", "zh"};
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

    // --- the key ---------------------------------------------------------------------------------------------------

    @Test
    public void l1ReloadsOncePerPressInPlay() throws Exception {
        OuyaActivity activity = playing();
        assertTrue("on by default", OuyaMenu.Settings.reloadL1(prefs));
        assertTrue(activity.dispatchKeyEvent(key(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_BUTTON_L1, 0)));
        assertEquals(1, AchievementsOuyaTest.Natives.reloads);
        assertEquals("no GameCube button", 0, field(activity, "keys"));
        assertTrue(activity.dispatchKeyEvent(key(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_BUTTON_L1, 1)));
        assertTrue(activity.dispatchKeyEvent(key(KeyEvent.ACTION_UP, KeyEvent.KEYCODE_BUTTON_L1, 0)));
        assertEquals("not again while held, nor on its release", 1, AchievementsOuyaTest.Natives.reloads);
        assertEquals(0, field(activity, "keys"));
        press(activity, KeyEvent.KEYCODE_BUTTON_L1);
        assertEquals("the next press", 2, AchievementsOuyaTest.Natives.reloads);
    }

    @Test
    public void notWithTheSwitchOffNorOutsideOfPlay() throws Exception {
        OuyaActivity activity = playing();
        prefs.edit().putBoolean(OuyaMenu.Settings.RELOAD_L1, false).commit();
        activity.settingsChanged();
        assertTrue("taken with the switch off too", press(activity, KeyEvent.KEYCODE_BUTTON_L1));
        assertEquals(0, AchievementsOuyaTest.Natives.reloads);
        prefs.edit().putBoolean(OuyaMenu.Settings.RELOAD_L1, true).commit();
        activity.settingsChanged();
        // a game menu (the title, the options, the case ...)
        AchievementsOuyaTest.Natives.gameMenu = true;
        press(activity, KeyEvent.KEYCODE_BUTTON_L1);
        assertEquals(0, AchievementsOuyaTest.Natives.reloads);
        AchievementsOuyaTest.Natives.gameMenu = false;
        // the app's menu open
        set(activity, "menu", new OuyaMenu(activity, AchievementsOuyaTest.host()));
        press(activity, KeyEvent.KEYCODE_BUTTON_L1);
        assertEquals(0, AchievementsOuyaTest.Natives.reloads);
        set(activity, "menu", null);
        // the core not running yet
        set(activity, "running", false);
        press(activity, KeyEvent.KEYCODE_BUTTON_L1);
        assertEquals(0, AchievementsOuyaTest.Natives.reloads);
        set(activity, "running", true);
        press(activity, KeyEvent.KEYCODE_BUTTON_L1);
        assertEquals(1, AchievementsOuyaTest.Natives.reloads);
    }

    @Test
    public void aPs2PadsButtonSevenIsL1() throws Exception {
        assertEquals(KeyEvent.KEYCODE_BUTTON_L1, OuyaNumberedPad.code(KeyEvent.KEYCODE_BUTTON_7));
        // the others as in 1.2.10-OUYA; 12 (R3) still nothing
        int[][] pairs = {{KeyEvent.KEYCODE_BUTTON_1, KeyEvent.KEYCODE_BUTTON_Y},
                {KeyEvent.KEYCODE_BUTTON_2, KeyEvent.KEYCODE_BUTTON_X}, {KeyEvent.KEYCODE_BUTTON_3, KeyEvent.KEYCODE_BUTTON_A},
                {KeyEvent.KEYCODE_BUTTON_4, KeyEvent.KEYCODE_BUTTON_B}, {KeyEvent.KEYCODE_BUTTON_5, KeyEvent.KEYCODE_BUTTON_L2},
                {KeyEvent.KEYCODE_BUTTON_6, KeyEvent.KEYCODE_BUTTON_R2}, {KeyEvent.KEYCODE_BUTTON_8, KeyEvent.KEYCODE_BUTTON_R1},
                {KeyEvent.KEYCODE_BUTTON_9, KeyEvent.KEYCODE_BUTTON_SELECT},
                {KeyEvent.KEYCODE_BUTTON_10, KeyEvent.KEYCODE_BUTTON_START},
                {KeyEvent.KEYCODE_BUTTON_11, KeyEvent.KEYCODE_BUTTON_THUMBL},
                {KeyEvent.KEYCODE_BUTTON_12, KeyEvent.KEYCODE_BUTTON_12}};
        for (int[] p : pairs)
            assertEquals(KeyEvent.keyCodeToString(p[0]), p[1], OuyaNumberedPad.code(p[0]));
        OuyaActivity activity = playing();
        assertTrue(press(activity, KeyEvent.KEYCODE_BUTTON_7));
        assertEquals(1, AchievementsOuyaTest.Natives.reloads);
        assertEquals(0, field(activity, "keys"));
    }

    // --- the menu --------------------------------------------------------------------------------------------------

    @Test
    public void controlsHaveTheSwitchOnInARowOfItsOwn() throws Exception {
        Activity activity = Robolectric.buildActivity(Activity.class).create().get();
        OuyaMenu menu = new OuyaMenu(activity, AchievementsOuyaTest.host());
        AchievementsOuyaTest.show(menu, OuyaMenu.CONTROLS);
        ViewGroup body = AchievementsOuyaTest.body(menu);
        LaserOuyaTest.lay(body);
        String label = activity.getString(R.string.ouya_reload_l1);
        assertEquals("Reload with L1", label);
        Button l1 = LaserOuyaTest.find(body, label);
        assertNotNull(l1);
        assertTrue("on by default", l1.isSelected());
        assertEquals(activity.getString(R.string.ingame_toggle_value, label, activity.getString(R.string.ingame_on)),
                l1.getText().toString());
        // the row: "Controller", then the switch alone over the rest
        ViewGroup row = (ViewGroup) l1.getParent();
        assertEquals(2, row.getChildCount());
        assertEquals("Controller", ((TextView) row.getChildAt(0)).getText().toString());
        // above the keyboard's "Reload without aiming"
        Button keyboard = LaserOuyaTest.find(body, activity.getString(R.string.ingame_quick_reload));
        assertTrue(LaserOuyaTest.topIn(l1, body) < LaserOuyaTest.topIn(keyboard, body));
        List<String> texts = new ArrayList<String>();
        AchievementsOuyaTest.texts(body, texts);
        assertTrue(texts.contains(activity.getString(R.string.ouya_reload_l1_help)));
        // off and on again
        l1.performClick();
        assertFalse(OuyaMenu.Settings.reloadL1(prefs));
        assertFalse(l1.isSelected());
        l1.performClick();
        assertTrue(OuyaMenu.Settings.reloadL1(prefs));
        assertTrue(l1.isSelected());
    }

    @Test
    public void everyLanguageHasItsTexts() {
        Activity english = Robolectric.buildActivity(Activity.class).create().get();
        String label = english.getString(R.string.ouya_reload_l1), help = english.getString(R.string.ouya_reload_l1_help);
        for (String language : LANGUAGES) {
            RuntimeEnvironment.setQualifiers(language + "-w960dp-h540dp-land-mdpi");
            Activity a = Robolectric.buildActivity(Activity.class).create().get();
            String l = a.getString(R.string.ouya_reload_l1), h = a.getString(R.string.ouya_reload_l1_help);
            assertNotEquals(language, label, l);
            assertNotEquals(language, help, h);
            assertTrue(language + ": " + l, l.contains("L1"));
            assertTrue(language + ": " + h, h.contains("L1") && h.contains("PS2") && h.contains("7"));
            assertFalse(language, a.getString(R.string.ingame_map_controller).isEmpty());
        }
    }

    /** CONTROLS in English and German: the whole page, and its rows around the new one with the switch on and off. */
    @Test
    public void controlsAsPictures() throws Exception {
        String folder = System.getenv("RE4_RELOAD_L1_SHOTS");
        Assume.assumeTrue(folder != null && !folder.isEmpty());
        for (String language : new String[] {"en", "de"}) {
            for (int on = 1; on >= 0; on--) {
                try {
                    RuntimeEnvironment.setQualifiers((language.equals("en") ? "" : language + "-")
                            + "w960dp-h540dp-land-mdpi");
                    Locale.setDefault(new Locale(language));
                    prefs.edit().clear().putBoolean(OuyaMenu.Settings.RELOAD_L1, on == 1).commit();
                    Activity activity = Robolectric.buildActivity(Activity.class).create().get();
                    OuyaMenu menu = new OuyaMenu(activity, AchievementsOuyaTest.host());
                    ViewGroup body = AchievementsOuyaTest.body(menu);
                    body.setLayoutDirection(View.LAYOUT_DIRECTION_LTR);  // Android 4.1 has none
                    AchievementsOuyaTest.show(menu, OuyaMenu.CONTROLS);
                    LaserOuyaTest.lay(body);
                    String look = on == 1 ? "an" : "aus";
                    if (on == 1)
                        LaserOuyaTest.save(body, 0, body.getMeasuredHeight(),
                                new File(folder, language + "-steuerung-ganze-seite.png"));
                    Button laser = LaserOuyaTest.find(body, activity.getString(R.string.ingame_laser_visibility));
                    Button keyboard = LaserOuyaTest.find(body, activity.getString(R.string.ingame_quick_reload));
                    int top = Math.max(0, LaserOuyaTest.topIn(laser, body) - laser.getHeight() - 20);
                    int bottom = Math.min(body.getMeasuredHeight(),
                            LaserOuyaTest.topIn(keyboard, body) + 2 * keyboard.getHeight() + 20);
                    LaserOuyaTest.save(body, top, bottom, new File(folder, language + "-steuerung-l1-" + look + ".png"));
                } finally {
                    Locale.setDefault(Locale.US);
                }
            }
        }
    }

    // --- helpers ---------------------------------------------------------------------------------------------------

    /** The app as it plays: the disc installer closed, the core running. */
    private static OuyaActivity playing() throws Exception {
        OuyaActivity activity = Robolectric.buildActivity(OuyaActivity.class).create().visible().get();
        set(activity, "installer", null);
        set(activity, "running", true);
        return activity;
    }

    private static KeyEvent key(int action, int code, int repeat) {
        return new KeyEvent(0, 0, action, code, repeat, 0, 1, 0, 0, InputDevice.SOURCE_GAMEPAD);
    }

    /** A press and its release; whether the activity took both. */
    private static boolean press(Activity activity, int code) {
        boolean down = activity.dispatchKeyEvent(key(KeyEvent.ACTION_DOWN, code, 0));
        boolean up = activity.dispatchKeyEvent(key(KeyEvent.ACTION_UP, code, 0));
        return down && up;
    }

    private static Object field(Object o, String name) throws Exception {
        Field f = o.getClass().getDeclaredField(name);
        f.setAccessible(true);
        return f.get(o);
    }

    private static void set(Object o, String name, Object value) throws Exception {
        Field f = o.getClass().getDeclaredField(name);
        f.setAccessible(true);
        f.set(o, value);
    }
}
