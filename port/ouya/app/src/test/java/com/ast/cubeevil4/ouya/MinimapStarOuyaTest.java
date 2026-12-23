package com.ast.cubeevil4.ouya;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.app.Application;
import android.content.SharedPreferences;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.io.File;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Set;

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
 * 1.3.8-OUYA (the project owner, 23.12.2026: "die minimap anpassung und den * hinweis könntest du in die OUYA version
 * auch integrieren"; the main app's 1.3.8): the minimap's "Enemies" (off by default, usable only with the minimap on,
 * handed to the native side with the minimap's other two), and the star on the options that cost performance on the
 * OUYA (OuyaMenu.COSTS) with one footnote at the end of each section that has one. Pictures for the project owner only
 * with RE4_STAR_SHOTS (a folder).
 */
@RunWith(RobolectricTestRunner.class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = 33, application = Application.class, shadows = AchievementsOuyaTest.Natives.class,
        qualifiers = "w960dp-h540dp-land-mdpi")
public class MinimapStarOuyaTest {
    private static final String[] LANGUAGES = {"de", "fr", "es", "it", "pt", "ru", "ar", "hi", "in", "zh"};
    private static final int[] PAGES = {OuyaMenu.HOME, OuyaMenu.DISPLAY, OuyaMenu.PERFORMANCE, OuyaMenu.CONTROLS,
            OuyaMenu.CHEATS, OuyaMenu.MANAGEMENT, OuyaMenu.AUDIO};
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

    // --- the star --------------------------------------------------------------------------------------------------

    @Test
    public void costlyOptionsHaveAStarAndTheirSectionAFootnote() throws Exception {
        Activity activity = Robolectric.buildActivity(Activity.class).create().get();
        OuyaMenu menu = new OuyaMenu(activity, AchievementsOuyaTest.host());
        String footnote = activity.getString(R.string.ingame_cost_footnote);
        assertTrue(footnote, footnote.startsWith(OuyaMenu.STAR));
        assertEquals(9, OuyaMenu.COSTS.size());
        Set<String> costly = new HashSet<String>();
        for (int id : OuyaMenu.COSTS)
            costly.add(activity.getString(id) + OuyaMenu.STAR);
        Set<String> seen = new HashSet<String>();
        List<String> starredSections = new ArrayList<String>();
        for (int page : PAGES) {
            AchievementsOuyaTest.show(menu, page);
            ViewGroup body = AchievementsOuyaTest.body(menu);
            boolean star = false, lastWasNote = false;
            int notes = 0;
            String section = "page " + page + " top";
            for (int i = 0; i <= body.getChildCount(); i++) {
                View v = i < body.getChildCount() ? body.getChildAt(i) : null;
                if (v == null || heading(v)) {
                    // the section before ends here: its footnote last, once, only with a star
                    assertEquals(section, star ? 1 : 0, notes);
                    if (star) {
                        assertTrue(section + ": the footnote at its end", lastWasNote);
                        starredSections.add(section);
                    }
                    star = false;
                    lastWasNote = false;
                    notes = 0;
                    if (v != null)
                        section = "page " + page + " " + ((TextView) ((ViewGroup) v).getChildAt(0)).getText();
                    continue;
                }
                if (v instanceof TextView) {  // a help line, a status line or the footnote
                    lastWasNote = footnote.equals(((TextView) v).getText().toString());
                    notes += lastWasNote ? 1 : 0;
                    continue;
                }
                lastWasNote = false;
                List<String> texts = new ArrayList<String>();
                AchievementsOuyaTest.texts(v, texts);
                for (String t : texts) {
                    if (!t.contains(OuyaMenu.STAR))
                        continue;
                    String name = t.substring(0, t.indexOf(OuyaMenu.STAR) + 1);
                    assertTrue(section + ": \"" + t + "\" has a star but is not in COSTS", costly.contains(name));
                    seen.add(name);
                    star = true;
                }
            }
        }
        assertEquals("every costly option is on a page, with its star", costly, seen);
        assertEquals("the graphics, the Potato mode and the cheats: " + starredSections, 3, starredSections.size());
    }

    @Test
    public void theRightOptionsCost() throws Exception {
        Activity activity = Robolectric.buildActivity(Activity.class).create().get();
        OuyaMenu menu = new OuyaMenu(activity, AchievementsOuyaTest.host());
        AchievementsOuyaTest.show(menu, OuyaMenu.DISPLAY);
        ViewGroup body = AchievementsOuyaTest.body(menu);
        List<String> texts = new ArrayList<String>();
        AchievementsOuyaTest.texts(body, texts);
        for (int id : new int[] {R.string.ingame_resolution, R.string.ouya_view_distance, R.string.ouya_colours})
            assertTrue(activity.getString(id), texts.contains(activity.getString(id) + OuyaMenu.STAR));
        // what only picks a look: no star
        for (String t : texts)
            if (t.startsWith(activity.getString(R.string.ingame_minimap)) || t.startsWith(
                    activity.getString(R.string.ingame_minimap_enemies)))
                assertFalse(t, t.contains(OuyaMenu.STAR));
        AchievementsOuyaTest.show(menu, OuyaMenu.PERFORMANCE);
        texts.clear();
        AchievementsOuyaTest.texts(body, texts);
        int potato = 0;
        for (String t : texts)
            if (t.contains(OuyaMenu.STAR) && !t.equals(activity.getString(R.string.ingame_cost_footnote)))
                potato++;
        assertEquals("weather, special effects, shadows, particles, detailed lighting: " + texts, 5, potato);
        // a page without one: no footnote
        AchievementsOuyaTest.show(menu, OuyaMenu.CONTROLS);
        texts.clear();
        AchievementsOuyaTest.texts(body, texts);
        assertFalse(texts.contains(activity.getString(R.string.ingame_cost_footnote)));
    }

    // --- the minimap's "Enemies" -----------------------------------------------------------------------------------

    @Test
    public void enemiesSwitchFollowsTheMinimap() throws Exception {
        final int[] changed = {0};
        OuyaMenu.Host host = (OuyaMenu.Host) Proxy.newProxyInstance(OuyaMenu.Host.class.getClassLoader(),
                new Class<?>[] {OuyaMenu.Host.class}, new java.lang.reflect.InvocationHandler() {
                    @Override
                    public Object invoke(Object proxy, Method method, Object[] args) {
                        if (method.getName().equals("settingsChanged"))
                            changed[0]++;
                        Class<?> r = method.getReturnType();
                        return r == boolean.class ? (Object) false : r == int.class ? (Object) 0 : null;
                    }
                });
        Activity activity = Robolectric.buildActivity(Activity.class).create().get();
        OuyaMenu menu = new OuyaMenu(activity, host);
        AchievementsOuyaTest.show(menu, OuyaMenu.DISPLAY);
        ViewGroup body = AchievementsOuyaTest.body(menu);
        LaserOuyaTest.lay(body);
        String label = activity.getString(R.string.ingame_minimap_enemies);
        assertEquals("Enemies", label);
        Button enemies = LaserOuyaTest.find(body, label);
        Button map = LaserOuyaTest.find(body, activity.getString(R.string.ingame_minimap));
        Button picks = LaserOuyaTest.find(body, activity.getString(R.string.ingame_minimap_pickups));
        assertNotNull(enemies);
        assertNotNull(map);
        assertNotNull(picks);
        assertFalse("off by default", OuyaMenu.Settings.minimapEnemies(prefs));
        assertFalse(enemies.isSelected());
        assertEquals(toggle(activity, label, false), enemies.getText().toString());
        assertFalse("not usable while the minimap is off", enemies.isEnabled());
        // the minimap over the whole row, under it "Treasures and items" and "Enemies" side by side
        assertNotSame(map.getParent(), enemies.getParent());
        assertSame(picks.getParent(), enemies.getParent());
        assertEquals("its caption and the minimap", 2, ((ViewGroup) map.getParent()).getChildCount());
        assertTrue(LaserOuyaTest.topIn(map, body) < LaserOuyaTest.topIn(enemies, body));
        assertEquals(LaserOuyaTest.topIn(picks, body), LaserOuyaTest.topIn(enemies, body));
        assertTrue(picks.getLeft() < enemies.getLeft());
        // the minimap on: usable, switched on, off again
        map.performClick();
        assertEquals(1, changed[0]);
        assertTrue(enemies.isEnabled());
        enemies.performClick();
        assertEquals(2, changed[0]);
        assertTrue(OuyaMenu.Settings.minimapEnemies(prefs));
        assertTrue(enemies.isSelected());
        assertEquals(toggle(activity, label, true), enemies.getText().toString());
        // the minimap off again: greyed, the choice kept
        map.performClick();
        assertFalse(enemies.isEnabled());
        assertTrue(OuyaMenu.Settings.minimapEnemies(prefs));
        // a new page shows it as it is; its help on the page
        AchievementsOuyaTest.show(menu, OuyaMenu.DISPLAY);
        enemies = LaserOuyaTest.find(body, label);
        assertTrue(enemies.isSelected());
        assertFalse(enemies.isEnabled());
        List<String> texts = new ArrayList<String>();
        AchievementsOuyaTest.texts(body, texts);
        assertTrue(texts.contains(activity.getString(R.string.ingame_minimap_enemies_help)));
    }

    @Test
    public void theNativeSideGetsTheEnemies() throws Exception {
        OuyaActivity activity = Robolectric.buildActivity(OuyaActivity.class).create().visible().get();
        activity.settingsChanged();
        assertEquals("false 0 false", AchievementsOuyaTest.Natives.minimap);
        prefs.edit().putBoolean(OuyaMenu.Settings.MINIMAP, true).putInt(OuyaMenu.Settings.MINIMAP_PICKUPS, 2)
                .putBoolean(OuyaMenu.Settings.MINIMAP_ENEMIES, true).commit();
        activity.settingsChanged();
        assertEquals("true 2 true", AchievementsOuyaTest.Natives.minimap);
        prefs.edit().putBoolean(OuyaMenu.Settings.MINIMAP_ENEMIES, false).commit();
        activity.settingsChanged();
        assertEquals("true 2 false", AchievementsOuyaTest.Natives.minimap);
    }

    @Test
    public void everyLanguageHasItsTexts() {
        Activity english = Robolectric.buildActivity(Activity.class).create().get();
        int[] ids = {R.string.ingame_minimap_enemies, R.string.ingame_minimap_enemies_help, R.string.ingame_cost_footnote};
        String[] inEnglish = new String[ids.length];  // before the qualifiers change every activity's resources
        for (int i = 0; i < ids.length; i++)
            inEnglish[i] = english.getString(ids[i]);
        for (String language : LANGUAGES) {
            RuntimeEnvironment.setQualifiers(language + "-w960dp-h540dp-land-mdpi");
            Activity a = Robolectric.buildActivity(Activity.class).create().get();
            for (int i = 0; i < ids.length; i++) {
                String t = a.getString(ids[i]);
                assertFalse(language, t.isEmpty());
                assertNotEquals(language, inEnglish[i], t);
            }
            assertTrue(language, a.getString(R.string.ingame_cost_footnote).startsWith(OuyaMenu.STAR));
        }
    }

    // --- pictures --------------------------------------------------------------------------------------------------

    /**
     * English and German: DISPLAY, PERFORMANCE and CHEATS whole (the stars and footnotes), and the minimap's rows
     * with the minimap off ("Enemies" greyed) and on with "Enemies" on.
     */
    @Test
    public void pagesAsPictures() throws Exception {
        String folder = System.getenv("RE4_STAR_SHOTS");
        Assume.assumeTrue(folder != null && !folder.isEmpty());
        for (String language : new String[] {"en", "de"}) {
            try {
                RuntimeEnvironment.setQualifiers((language.equals("en") ? "" : language + "-")
                        + "w960dp-h540dp-land-mdpi");
                Locale.setDefault(new Locale(language));
                prefs.edit().clear().commit();
                Activity activity = Robolectric.buildActivity(Activity.class).create().get();
                OuyaMenu menu = new OuyaMenu(activity, AchievementsOuyaTest.host());
                ViewGroup body = AchievementsOuyaTest.body(menu);
                body.setLayoutDirection(View.LAYOUT_DIRECTION_LTR);  // Android 4.1 has none
                int[] pages = {OuyaMenu.DISPLAY, OuyaMenu.PERFORMANCE, OuyaMenu.CHEATS};
                String[] names = {"anzeige", "leistung", "cheats"};
                for (int i = 0; i < pages.length; i++) {
                    AchievementsOuyaTest.show(menu, pages[i]);
                    LaserOuyaTest.lay(body);
                    LaserOuyaTest.save(body, 0, body.getMeasuredHeight(),
                            new File(folder, language + "-" + names[i] + ".png"));
                }
                for (int on = 0; on <= 1; on++) {
                    prefs.edit().putBoolean(OuyaMenu.Settings.MINIMAP, on == 1)
                            .putInt(OuyaMenu.Settings.MINIMAP_PICKUPS, 1)
                            .putBoolean(OuyaMenu.Settings.MINIMAP_ENEMIES, on == 1).commit();
                    AchievementsOuyaTest.show(menu, OuyaMenu.DISPLAY);
                    LaserOuyaTest.lay(body);
                    Button map = LaserOuyaTest.find(body, activity.getString(R.string.ingame_minimap));
                    TextView help = helpLine(body, activity.getString(R.string.ingame_minimap_enemies_help));
                    int top = Math.max(0, LaserOuyaTest.topIn(map, body) - 60);
                    int bottom = Math.min(body.getMeasuredHeight(), help.getBottom() + 12);
                    LaserOuyaTest.save(body, top, bottom, new File(folder,
                            language + (on == 1 ? "-minimap-gegner-an.png" : "-minimap-aus.png")));
                }
            } finally {
                Locale.setDefault(Locale.US);
            }
        }
    }

    // --- helpers ---------------------------------------------------------------------------------------------------

    /** A heading (OuyaMenu.heading): its name and the thin rule beside it. */
    private static boolean heading(View v) {
        if (!(v instanceof LinearLayout) || ((ViewGroup) v).getChildCount() != 2)
            return false;
        View rule = ((ViewGroup) v).getChildAt(1);
        return ((ViewGroup) v).getChildAt(0) instanceof TextView && rule.getClass() == View.class;
    }

    private static TextView helpLine(ViewGroup body, String text) {
        for (int i = 0; i < body.getChildCount(); i++) {
            View v = body.getChildAt(i);
            if (v instanceof TextView && ((TextView) v).getText().toString().equals(text))
                return (TextView) v;
        }
        throw new AssertionError("no line " + text);
    }

    private static String toggle(Activity a, String label, boolean on) {
        return a.getString(R.string.ingame_toggle_value, label, a.getString(on ? R.string.ingame_on : R.string.ingame_off));
    }
}
