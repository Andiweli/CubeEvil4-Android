package com.ast.cubeevil4.ouya;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.app.Application;
import android.content.SharedPreferences;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.TextView;

import java.io.File;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;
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
 * Test version 1.3.9-OUYA-tex1 (the project owner, 27.12.2026, after the study
 * reports/spieldaten-konvertierung-2026-12-27.md), in 1.3.10-OUYA: "Compressed textures" in the Potato mode, beside
 * "Detailed lighting" (the project owner, 27.12.2026: "die beiden buttons ... nebeneinander"), the two as wide as the
 * switches above them, off by default, without a star (on saves work), greyed out where the GPU has no S3TC
 * (OuyaMenu.Host.noCompressedTextures); the switch goes to the renderer through settingsChanged. Pictures for the
 * project owner only with RE4_TEXCOMP_SHOTS (a folder).
 */
@RunWith(RobolectricTestRunner.class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = 33, application = Application.class, shadows = AchievementsOuyaTest.Natives.class,
        qualifiers = "w960dp-h540dp-land-mdpi")
public class CompressedTexturesOuyaTest {
    private static final String[] LANGUAGES = {"de", "fr", "es", "it", "pt", "ru", "ar", "hi", "in", "zh"};
    private SharedPreferences prefs;
    private int changes;

    @Before
    public void setUp() {
        AchievementsOuyaTest.Natives.clear();
        Locale.setDefault(Locale.US);
        prefs = RuntimeEnvironment.getApplication().getSharedPreferences(OuyaMenu.Settings.PREFS, 0);
        prefs.edit().clear().commit();
        changes = 0;
    }

    @After
    public void after() {
        Locale.setDefault(Locale.US);
    }

    /** The menu's host: `noS3tc` its answer to noCompressedTextures, settingsChanged counted. */
    private OuyaMenu.Host host(final boolean noS3tc) {
        return (OuyaMenu.Host) Proxy.newProxyInstance(OuyaMenu.Host.class.getClassLoader(),
                new Class<?>[] {OuyaMenu.Host.class}, new java.lang.reflect.InvocationHandler() {
                    @Override
                    public Object invoke(Object proxy, Method method, Object[] args) {
                        if (method.getName().equals("settingsChanged"))
                            changes++;
                        if (method.getName().equals("noCompressedTextures"))
                            return noS3tc;
                        Class<?> r = method.getReturnType();
                        return r == boolean.class ? (Object) false : r == int.class ? (Object) 0 : null;
                    }
                });
    }

    /** The PERFORMANCE page's body, laid out 900 wide. */
    private ViewGroup page(Activity activity, boolean noS3tc) throws Exception {
        OuyaMenu menu = new OuyaMenu(activity, host(noS3tc));
        AchievementsOuyaTest.show(menu, OuyaMenu.PERFORMANCE);
        ViewGroup body = AchievementsOuyaTest.body(menu);
        LaserOuyaTest.lay(body);
        return body;
    }

    private static Button compressed(Activity a, ViewGroup body) {
        return LaserOuyaTest.find(body, a.getString(R.string.ouya_compressed_textures) + " ");
    }

    @Test
    public void besideDetailedLighting() throws Exception {
        Activity activity = Robolectric.buildActivity(Activity.class).create().get();
        ViewGroup body = page(activity, false);
        Button shadows = LaserOuyaTest.find(body, activity.getString(R.string.ingame_potato_shadows));
        Button particles = LaserOuyaTest.find(body, activity.getString(R.string.ingame_potato_particles));
        Button light = LaserOuyaTest.find(body, activity.getString(R.string.ouya_light_detail));
        Button textures = compressed(activity, body);
        assertNotNull(shadows);
        assertNotNull(particles);
        assertNotNull(light);
        assertNotNull(textures);
        assertSame("one row", light.getParent(), textures.getParent());
        assertEquals("its caption column and the two", 3, ((ViewGroup) textures.getParent()).getChildCount());
        assertTrue("under the shadows and the particles",
                LaserOuyaTest.topIn(light, body) > LaserOuyaTest.topIn(shadows, body));
        // the lighting left under the shadows, the textures right under the particles, as wide as they
        assertEquals(shadows.getLeft(), light.getLeft());
        assertEquals(shadows.getRight(), light.getRight());
        assertEquals(particles.getLeft(), textures.getLeft());
        assertEquals(particles.getRight(), textures.getRight());
        List<Button> all = new ArrayList<Button>();
        AchievementsOuyaTest.buttonsOf(body, all);
        for (Button b : all)
            b.setFocusableInTouchMode(true);
        try {
            assertSame(textures, light.focusSearch(View.FOCUS_RIGHT));
            assertSame(light, textures.focusSearch(View.FOCUS_LEFT));
            assertSame(light, shadows.focusSearch(View.FOCUS_DOWN));
            assertSame(textures, particles.focusSearch(View.FOCUS_DOWN));
            assertSame(shadows, light.focusSearch(View.FOCUS_UP));
            assertSame(particles, textures.focusSearch(View.FOCUS_UP));
        } finally {
            for (Button b : all)
                b.setFocusableInTouchMode(false);
        }
        assertEquals("off by default, no star", toggle(activity, false), textures.getText().toString());
        assertFalse(textures.isSelected());
        assertTrue(textures.isEnabled());
        assertFalse(OuyaMenu.COSTS.contains(R.string.ouya_compressed_textures));
        // its help line after the lighting's
        int light2 = helpIndex(body, activity.getString(R.string.ouya_light_help));
        assertEquals(light2 + 1, helpIndex(body, activity.getString(R.string.ouya_compressed_textures_help)));
    }

    @Test
    public void theSwitchGoesToTheRenderer() throws Exception {
        assertFalse("off by default", OuyaMenu.Settings.compressedTextures(prefs));
        Activity activity = Robolectric.buildActivity(Activity.class).create().get();
        ViewGroup body = page(activity, false);
        Button textures = compressed(activity, body);
        textures.performClick();
        assertTrue(prefs.getBoolean(OuyaMenu.Settings.COMPRESSED_TEXTURES, false));
        assertTrue(OuyaMenu.Settings.compressedTextures(prefs));
        assertEquals(1, changes);
        assertTrue(textures.isSelected());
        assertEquals(toggle(activity, true), textures.getText().toString());
        textures.performClick();
        assertFalse(OuyaMenu.Settings.compressedTextures(prefs));
        assertEquals(2, changes);
    }

    @Test
    public void greyedOutWithoutS3tc() throws Exception {
        prefs.edit().putBoolean(OuyaMenu.Settings.COMPRESSED_TEXTURES, true).commit();
        Activity activity = Robolectric.buildActivity(Activity.class).create().get();
        ViewGroup body = page(activity, true);
        Button textures = compressed(activity, body);
        assertNotNull(textures);
        assertFalse(textures.isEnabled());
        assertFalse(textures.isFocusable());
        // it keeps its place beside the lighting, under the particles: the page does not jump
        Button light = LaserOuyaTest.find(body, activity.getString(R.string.ouya_light_detail));
        Button particles = LaserOuyaTest.find(body, activity.getString(R.string.ingame_potato_particles));
        assertSame(light.getParent(), textures.getParent());
        assertEquals(particles.getLeft(), textures.getLeft());
        assertEquals(particles.getRight(), textures.getRight());
    }

    @Test
    public void everyLanguageHasItsTexts() {
        Activity english = Robolectric.buildActivity(Activity.class).create().get();
        int[] ids = {R.string.ouya_compressed_textures, R.string.ouya_compressed_textures_help};
        String[] inEnglish = new String[ids.length];  // before the qualifiers change every activity's resources
        for (int i = 0; i < ids.length; i++)
            inEnglish[i] = english.getString(ids[i]);
        assertEquals("Compressed textures", inEnglish[0]);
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

    /** English and German: the whole PERFORMANCE page, and the Potato rows off, on and greyed out. */
    @Test
    public void rowsAsPictures() throws Exception {
        String folder = System.getenv("RE4_TEXCOMP_SHOTS");
        Assume.assumeTrue(folder != null && !folder.isEmpty());
        for (String language : new String[] {"en", "de"}) {
            try {
                RuntimeEnvironment.setQualifiers((language.equals("en") ? "" : language + "-")
                        + "w960dp-h540dp-land-mdpi");
                Locale.setDefault(new Locale(language));
                for (String state : new String[] {"aus", "an", "ausgegraut"}) {
                    prefs.edit().clear().putBoolean(OuyaMenu.Settings.COMPRESSED_TEXTURES, state.equals("an")).commit();
                    Activity activity = Robolectric.buildActivity(Activity.class).create().get();
                    ViewGroup body = page(activity, state.equals("ausgegraut"));
                    body.setLayoutDirection(View.LAYOUT_DIRECTION_LTR);  // Android 4.1 has none
                    LaserOuyaTest.lay(body);
                    if (state.equals("aus"))
                        LaserOuyaTest.save(body, 0, body.getMeasuredHeight(),
                                new File(folder, language + "-leistung-ganze-seite.png"));
                    Button first = LaserOuyaTest.find(body, activity.getString(R.string.ingame_potato_weather));
                    Button textures = compressed(activity, body);
                    int top = Math.max(0, LaserOuyaTest.topIn(first, body) - first.getHeight() - 30);
                    int bottom = Math.min(body.getMeasuredHeight(), LaserOuyaTest.topIn(textures, body)
                            + textures.getHeight() + 24);
                    LaserOuyaTest.save(body, top, bottom, new File(folder,
                            language + "-potato-ausschnitt-" + state + ".png"));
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
        return a.getString(R.string.ingame_toggle_value, a.getString(R.string.ouya_compressed_textures),
                a.getString(on ? R.string.ingame_on : R.string.ingame_off));
    }
}
