package com.ast.cubeevil4.ouya;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.app.Application;
import android.content.SharedPreferences;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;

import java.io.File;
import java.io.FileOutputStream;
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
 * "Laser visibility" Normal / Strong of 1.3.6-OUYA (CONTROLS, under "Aim sight"; the main app's 1.3.6): the value the
 * core gets (re4_core_set_laser_colour bits 8..11), the row, its light (only where Strong acts: the aim sight Laser
 * beam or Laser dot). Pictures for the project owner only with RE4_LASER_SHOTS (a folder).
 */
@RunWith(RobolectricTestRunner.class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = 33, application = Application.class, shadows = AchievementsOuyaTest.Natives.class,
        qualifiers = "w960dp-h540dp-land-mdpi")
public class LaserOuyaTest {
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

    @Test
    public void theCoreGetsTheVisibilityInBitEight() {
        assertEquals("an app before 1.3.6 sent this", 0, OuyaMenu.Settings.laser(prefs));
        prefs.edit().putInt(OuyaMenu.Settings.AIM_SIGHT, 1).putInt(OuyaMenu.Settings.LASER_VISIBILITY, 1).commit();
        assertEquals(1 << 4 | 1 << 8, OuyaMenu.Settings.laser(prefs));
        prefs.edit().putInt(OuyaMenu.Settings.LASER_VISIBILITY, 7).commit();
        assertEquals("anything else is Normal", 1 << 4, OuyaMenu.Settings.laser(prefs));
    }

    private static Button find(View body, String start) {
        List<Button> buttons = new ArrayList<Button>();
        AchievementsOuyaTest.buttonsOf(body, buttons);
        for (Button b : buttons)
            if (b.getText().toString().startsWith(start))
                return b;
        return null;
    }

    private static int topIn(View v, View ancestor) {
        int top = 0;
        for (View at = v; at != null && at != ancestor; at = (View) at.getParent())
            top += at.getTop();
        return top;
    }

    private static void lay(View body) {
        body.measure(View.MeasureSpec.makeMeasureSpec(900, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
        body.layout(0, 0, 900, body.getMeasuredHeight());
    }

    @Test
    public void theRowUnderAimSightLitWhereStrongActs() throws Exception {
        Activity activity = Robolectric.buildActivity(Activity.class).create().get();
        OuyaMenu menu = new OuyaMenu(activity, AchievementsOuyaTest.host());
        AchievementsOuyaTest.show(menu, OuyaMenu.CONTROLS);
        ViewGroup body = AchievementsOuyaTest.body(menu);
        lay(body);
        String name = activity.getString(R.string.ingame_laser_visibility);
        Button laser = find(body, name);
        Button sight = find(body, activity.getString(R.string.ingame_aim_sight));
        assertNotNull(laser);
        assertNotNull(sight);
        assertTrue("under the aim sight", topIn(laser, body) > topIn(sight, body));
        // (the project owner, 19.12.2026) over the whole row: its caption column and the button alone
        ViewGroup row = (ViewGroup) laser.getParent();
        assertEquals("the caption and the button", 2, row.getChildCount());
        assertTrue("wider than the aim sight", laser.getWidth() > sight.getWidth() * 3 / 2);
        Button curve = find(body, activity.getString(R.string.ingame_aim_curve));
        assertNotNull(curve);
        assertEquals("from the aim sight's left edge", sight.getLeft(), laser.getLeft());
        assertEquals("to the aim curve's right edge", curve.getRight(), laser.getRight());
        // the controller: down from the aim sight and from the aim curve to it, from it up into their row
        List<Button> all = new ArrayList<Button>();
        AchievementsOuyaTest.buttonsOf(body, all);
        for (Button b : all)
            b.setFocusableInTouchMode(true);
        assertSame(laser, sight.focusSearch(View.FOCUS_DOWN));
        assertSame(laser, curve.focusSearch(View.FOCUS_DOWN));
        View up = laser.focusSearch(View.FOCUS_UP);
        assertTrue("up into the aim sight's row", up == sight || up == curve);
        View down = laser.focusSearch(View.FOCUS_DOWN);
        assertNotNull(down);
        assertTrue("down below it", topIn(down, body) > topIn(laser, body));
        for (Button b : all)
            b.setFocusableInTouchMode(false);
        assertEquals(activity.getString(R.string.ingame_toggle_value, name,
                activity.getString(R.string.ingame_laser_visibility_normal)), laser.getText().toString());
        assertFalse("Normal unlit", laser.isSelected());
        List<String> texts = new ArrayList<String>();
        AchievementsOuyaTest.texts(body, texts);
        assertTrue("its help", texts.contains(activity.getString(R.string.ingame_laser_visibility_help)));
        laser.performClick();
        assertEquals(1, prefs.getInt(OuyaMenu.Settings.LASER_VISIBILITY, 0));
        assertEquals(activity.getString(R.string.ingame_toggle_value, name,
                activity.getString(R.string.ingame_laser_visibility_strong)), laser.getText().toString());
        assertTrue("Strong with the laser beam lit", laser.isSelected());
        sight.performClick();  // Laser dot
        assertTrue("Strong with the laser dot lit", laser.isSelected());
        sight.performClick();  // Crosshair
        assertFalse("Strong with the crosshair unlit", laser.isSelected());
        sight.performClick();  // Off
        assertFalse("Strong with no sight unlit", laser.isSelected());
        assertEquals(3 << 4 | 1 << 8, OuyaMenu.Settings.laser(prefs));
        sight.performClick();  // Laser beam again
        assertTrue(laser.isSelected());
        laser.performClick();
        assertEquals(0, prefs.getInt(OuyaMenu.Settings.LASER_VISIBILITY, 1));
        assertFalse(laser.isSelected());
    }

    /** CONTROLS with Normal and with Strong, English and German: the whole page and the rows around the new one. */
    @Test
    public void controlsAsPictures() throws Exception {
        String folder = System.getenv("RE4_LASER_SHOTS");
        Assume.assumeTrue(folder != null && !folder.isEmpty());
        for (String language : new String[] {"en", "de"}) {
            for (int strong = 0; strong < 2; strong++) {
                try {
                    RuntimeEnvironment.setQualifiers((language.equals("en") ? "" : language + "-")
                            + "w960dp-h540dp-land-mdpi");
                    Locale.setDefault(new Locale(language));
                    prefs.edit().clear().putInt(OuyaMenu.Settings.LASER_VISIBILITY, strong).commit();
                    Activity activity = Robolectric.buildActivity(Activity.class).create().get();
                    OuyaMenu menu = new OuyaMenu(activity, AchievementsOuyaTest.host());
                    ViewGroup body = AchievementsOuyaTest.body(menu);
                    body.setLayoutDirection(View.LAYOUT_DIRECTION_LTR);  // Android 4.1 has none
                    AchievementsOuyaTest.show(menu, OuyaMenu.CONTROLS);
                    lay(body);
                    String look = strong == 1 ? "stark" : "normal";
                    save(body, 0, body.getMeasuredHeight(),
                            new File(folder, language + "-steuerung-ganze-seite-" + look + ".png"));
                    Button sight = find(body, activity.getString(R.string.ingame_aim_sight));
                    Button laser = find(body, activity.getString(R.string.ingame_laser_visibility));
                    int top = Math.max(0, topIn(sight, body) - 3 * sight.getHeight() - 30);
                    int bottom = Math.min(body.getMeasuredHeight(), topIn(laser, body) + 2 * laser.getHeight());
                    save(body, top, bottom, new File(folder, language + "-steuerung-laser-" + look + ".png"));
                } finally {
                    Locale.setDefault(Locale.US);
                }
            }
        }
    }

    /** The body's rows top..bottom, 900 wide, on the menu's panel colour. */
    private static void save(View body, int top, int bottom, File file) throws Exception {
        Bitmap picture = Bitmap.createBitmap(900, bottom - top, Bitmap.Config.ARGB_8888);
        Canvas canvas = new Canvas(picture);
        canvas.drawColor(0xff191f1c);
        canvas.translate(0, -top);
        body.draw(canvas);
        file.getParentFile().mkdirs();
        FileOutputStream o = new FileOutputStream(file);
        try {
            picture.compress(Bitmap.CompressFormat.PNG, 100, o);
        } finally {
            o.close();
        }
    }
}
