package com.ast.cubeevil4.ouya;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.app.Application;
import android.content.SharedPreferences;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import java.io.File;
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
 * Rows of one button over the whole width (the project owner, 19.12.2026): PERFORMANCE "Detailed lighting" under the
 * Potato mode's switches and CONTROLS "Reload without aiming" (Keyboard & Mouse), as "Laser visibility" above it. Each
 * button alone in its row from the left edge of the buttons above to their right edge; the controller goes down onto
 * it from both buttons above and from it up into their row. Pictures for the project owner only with RE4_WIDE_SHOTS (a
 * folder) and RE4_WIDE_TAG (a word in the names, "vorher" or "nachher").
 */
@RunWith(RobolectricTestRunner.class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = 33, application = Application.class, shadows = AchievementsOuyaTest.Natives.class,
        qualifiers = "w960dp-h540dp-land-mdpi")
public class WideRowsOuyaTest {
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

    /** The page's body, laid out 900 wide. */
    private static ViewGroup page(Activity activity, int page) throws Exception {
        OuyaMenu menu = new OuyaMenu(activity, AchievementsOuyaTest.host());
        AchievementsOuyaTest.show(menu, page);
        ViewGroup body = AchievementsOuyaTest.body(menu);
        LaserOuyaTest.lay(body);
        return body;
    }

    /** `wide` alone in its row, as wide as `left` and `right` above it together; the controller's way down and up. */
    private static void wideUnder(ViewGroup body, Button left, Button right, Button wide) {
        assertNotNull(left);
        assertNotNull(right);
        assertNotNull(wide);
        assertTrue("under them", LaserOuyaTest.topIn(wide, body) > LaserOuyaTest.topIn(left, body));
        assertEquals("its caption column and the button alone", 2, ((ViewGroup) wide.getParent()).getChildCount());
        assertEquals("from the left button's left edge", left.getLeft(), wide.getLeft());
        assertEquals("to the right button's right edge", right.getRight(), wide.getRight());
        List<Button> all = new ArrayList<Button>();
        AchievementsOuyaTest.buttonsOf(body, all);
        for (Button b : all)
            b.setFocusableInTouchMode(true);
        try {
            assertSame(wide, left.focusSearch(View.FOCUS_DOWN));
            assertSame(wide, right.focusSearch(View.FOCUS_DOWN));
            View up = wide.focusSearch(View.FOCUS_UP);
            assertTrue("up into the row above", up == left || up == right);
            View down = wide.focusSearch(View.FOCUS_DOWN);
            assertTrue("not back up", down != left && down != right && down != wide);
        } finally {
            for (Button b : all)
                b.setFocusableInTouchMode(false);
        }
    }

    @Test
    public void detailedLightingOverTheWholeRow() throws Exception {
        Activity activity = Robolectric.buildActivity(Activity.class).create().get();
        ViewGroup body = page(activity, OuyaMenu.PERFORMANCE);
        wideUnder(body, LaserOuyaTest.find(body, activity.getString(R.string.ingame_potato_shadows)),
                LaserOuyaTest.find(body, activity.getString(R.string.ingame_potato_particles)),
                LaserOuyaTest.find(body, activity.getString(R.string.ouya_light_detail)));
    }

    @Test
    public void reloadWithoutAimingOverTheWholeRow() throws Exception {
        Activity activity = Robolectric.buildActivity(Activity.class).create().get();
        ViewGroup body = page(activity, OuyaMenu.CONTROLS);
        Button laser = LaserOuyaTest.find(body, activity.getString(R.string.ingame_laser_visibility));
        Button reload = LaserOuyaTest.find(body, activity.getString(R.string.ingame_quick_reload));
        // under the laser's row (itself over the whole width): from the aim sight's left edge to the aim curve's right
        wideUnder(body, LaserOuyaTest.find(body, activity.getString(R.string.ingame_aim_sight)),
                LaserOuyaTest.find(body, activity.getString(R.string.ingame_aim_curve)), laser);
        assertNotNull(reload);
        assertEquals("its caption column and the button alone", 2, ((ViewGroup) reload.getParent()).getChildCount());
        assertEquals(laser.getLeft(), reload.getLeft());
        assertEquals(laser.getRight(), reload.getRight());
        // (1.3.7-OUYA) "Reload with L1" in a row of its own between them, as wide
        Button l1 = LaserOuyaTest.find(body, activity.getString(R.string.ouya_reload_l1));
        assertNotNull(l1);
        assertEquals(2, ((ViewGroup) l1.getParent()).getChildCount());
        assertEquals(laser.getLeft(), l1.getLeft());
        assertEquals(laser.getRight(), l1.getRight());
        List<Button> all = new ArrayList<Button>();
        AchievementsOuyaTest.buttonsOf(body, all);
        for (Button b : all)
            b.setFocusableInTouchMode(true);
        assertSame(l1, laser.focusSearch(View.FOCUS_DOWN));
        assertSame(reload, l1.focusSearch(View.FOCUS_DOWN));
        assertSame(l1, reload.focusSearch(View.FOCUS_UP));
        assertSame(laser, l1.focusSearch(View.FOCUS_UP));
        View down = reload.focusSearch(View.FOCUS_DOWN);
        assertNotNull(down);
        assertTrue("down into the assists", LaserOuyaTest.topIn(down, body) > LaserOuyaTest.topIn(reload, body));
        for (Button b : all)
            b.setFocusableInTouchMode(false);
    }

    /** PERFORMANCE and CONTROLS, English and German: the whole page and the rows around the button. */
    @Test
    public void rowsAsPictures() throws Exception {
        String folder = System.getenv("RE4_WIDE_SHOTS"), tag = System.getenv("RE4_WIDE_TAG");
        Assume.assumeTrue(folder != null && !folder.isEmpty() && tag != null && !tag.isEmpty());
        for (String language : new String[] {"en", "de"}) {
            try {
                RuntimeEnvironment.setQualifiers((language.equals("en") ? "" : language + "-")
                        + "w960dp-h540dp-land-mdpi");
                Locale.setDefault(new Locale(language));
                prefs.edit().clear().commit();
                Activity activity = Robolectric.buildActivity(Activity.class).create().get();
                for (int page : new int[] {OuyaMenu.PERFORMANCE, OuyaMenu.CONTROLS}) {
                    ViewGroup body = page(activity, page);
                    body.setLayoutDirection(View.LAYOUT_DIRECTION_LTR);  // Android 4.1 has none
                    LaserOuyaTest.lay(body);
                    boolean performance = page == OuyaMenu.PERFORMANCE;
                    String name = language + (performance ? "-leistung-" : "-steuerung-");
                    LaserOuyaTest.save(body, 0, body.getMeasuredHeight(),
                            new File(folder, name + "ganze-seite-" + tag + ".png"));
                    Button first = LaserOuyaTest.find(body, activity.getString(performance
                            ? R.string.ingame_potato_weather : R.string.ingame_aim_sight));
                    Button last = LaserOuyaTest.find(body, activity.getString(performance
                            ? R.string.ouya_light_detail : R.string.ingame_quick_reload));
                    int top = Math.max(0, LaserOuyaTest.topIn(first, body) - first.getHeight() - 30);
                    int bottom = Math.min(body.getMeasuredHeight(),
                            LaserOuyaTest.topIn(last, body) + 2 * last.getHeight() + 20);
                    LaserOuyaTest.save(body, top, bottom, new File(folder, name + "ausschnitt-" + tag + ".png"));
                }
            } finally {
                Locale.setDefault(Locale.US);
            }
        }
    }
}
