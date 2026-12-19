package com.ast.cubeevil4.ouya;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.app.AlertDialog;
import android.app.Application;
import android.content.ComponentName;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.os.Looper;
import android.view.View;
import android.view.ViewGroup;
import android.widget.ImageButton;

import java.io.File;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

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
 * The app icon choice of 1.3.5-OUYA (MANAGEMENT -> App icon, OuyaAppIcon, OuyaRestart): the manifest's four entries
 * (exactly one on, each with the intent filter OuyaActivity had, so PLAY and an app list find exactly one game), the
 * switch, the restart through the new entry, the menu's row and its question.
 */
@RunWith(RobolectricTestRunner.class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = 33, application = Application.class, shadows = AchievementsOuyaTest.Natives.class,
        qualifiers = "w960dp-h540dp-land-mdpi")
public class AppIconOuyaTest {
    private Application app;
    private final List<Integer> chosen = new ArrayList<Integer>();

    @Before
    public void setUp() {
        app = RuntimeEnvironment.getApplication();
        AchievementsOuyaTest.Natives.clear();
    }

    /** The entries a launcher finds for MAIN with `categories` (the OUYA's PLAY asks for its GAME category). */
    private List<String> found(String... categories) {
        Intent query = new Intent(Intent.ACTION_MAIN).setPackage(app.getPackageName());
        for (String c : categories)
            query.addCategory(c);
        List<String> names = new ArrayList<String>();
        for (ResolveInfo r : app.getPackageManager().queryIntentActivities(query, 0))
            names.add(r.activityInfo.name);
        return names;
    }

    @Test
    public void exactlyOneEntryForPlayAndTheAppListAlsoAfterASwitch() {
        String game = "tv.ouya.intent.category.GAME";
        assertEquals(0, OuyaAppIcon.current(app));
        for (int icon : new int[] {0, 2, 3, 1, 0}) {
            OuyaAppIcon.switchTo(app, icon);
            List<String> one = new ArrayList<String>();
            one.add(OuyaAppIcon.ALIASES[icon]);
            assertEquals("PLAY, icon " + icon, one, found(game));
            assertEquals("app list, icon " + icon, one, found(Intent.CATEGORY_LAUNCHER));
            assertEquals("both, icon " + icon, one, found(Intent.CATEGORY_LAUNCHER, game));
            assertEquals(icon, OuyaAppIcon.current(app));
            for (int i = 0; i < OuyaAppIcon.ALIASES.length; i++)
                assertEquals(i == icon ? PackageManager.COMPONENT_ENABLED_STATE_ENABLED
                                : PackageManager.COMPONENT_ENABLED_STATE_DISABLED,
                        app.getPackageManager().getComponentEnabledSetting(OuyaAppIcon.entry(app, i)));
            Intent start = OuyaAppIcon.launchIntent(app);
            assertEquals(OuyaAppIcon.ALIASES[icon], start.getComponent().getClassName());
            assertTrue(start.hasCategory(Intent.CATEGORY_LAUNCHER));
        }
    }

    @Test
    public void eachEntryOpensTheGameWithItsOwnIcon() throws Exception {
        for (int i = 0; i < OuyaAppIcon.ALIASES.length; i++) {
            android.content.pm.ActivityInfo info = app.getPackageManager().getActivityInfo(
                    OuyaAppIcon.entry(app, i), PackageManager.MATCH_DISABLED_COMPONENTS);
            assertEquals(OuyaActivity.class.getName(), info.targetActivity);
            assertEquals(picture(OuyaAppIcon.PREVIEWS[i]), picture(info.icon));
        }
        // the app's own icon is icon 1; four different pictures
        assertEquals(picture(OuyaAppIcon.PREVIEWS[0]), picture(app.getApplicationInfo().icon));
        java.util.Set<String> all = new java.util.HashSet<String>();
        for (int id : OuyaAppIcon.PREVIEWS)
            all.add(picture(id));
        assertEquals(4, all.size());
    }

    /** The picture file resource `id` comes to (the manifest names an icon by another number than R.drawable's
     *  app_icon_N, both lead to the same file). */
    private String picture(int id) {
        android.util.TypedValue v = new android.util.TypedValue();
        app.getResources().getValue(id, v, true);
        assertTrue(v.string.toString(), v.string.toString().endsWith(".webp"));
        return v.string.toString();
    }

    @Test
    public void theRestartSwitchesAndOpensTheGameThroughTheNewEntry() {
        Intent restart = new Intent(app, OuyaRestart.class).putExtra(OuyaRestart.PID, -1)
                .putExtra(OuyaAppIcon.NEW_ICON, 2);
        OuyaRestart helper = Robolectric.buildActivity(OuyaRestart.class, restart).create().get();
        shadowOf(Looper.getMainLooper()).idle();
        assertEquals(2, OuyaAppIcon.current(app));
        Intent next = shadowOf(helper).getNextStartedActivity();
        assertNotNull(next);
        assertEquals(new ComponentName(app, OuyaAppIcon.ALIASES[2]), next.getComponent());
        int flags = Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TASK;
        assertEquals(flags, next.getFlags() & flags);
        assertTrue(helper.isFinishing());

        // the other restarts ("Import other discs", "Delete All Data") stay as they were: OuyaActivity, no switch
        helper = Robolectric.buildActivity(OuyaRestart.class, new Intent(app, OuyaRestart.class)
                .putExtra(OuyaRestart.PID, -1)).create().get();
        shadowOf(Looper.getMainLooper()).idle();
        next = shadowOf(helper).getNextStartedActivity();
        assertEquals(new ComponentName(app, OuyaActivity.class), next.getComponent());
        assertEquals(2, OuyaAppIcon.current(app));
    }

    @Test
    public void managementShowsTheFourIconsAndAsksBeforeTheRestart() throws Exception {
        OuyaAppIcon.switchTo(app, 1);
        Activity activity = Robolectric.buildActivity(Activity.class).create().get();
        OuyaMenu menu = new OuyaMenu(activity, host());
        AchievementsOuyaTest.show(menu, OuyaMenu.MANAGEMENT);
        List<ImageButton> cells = new ArrayList<ImageButton>();
        cellsOf(AchievementsOuyaTest.body(menu), cells);
        assertEquals(4, cells.size());
        for (int i = 0; i < cells.size(); i++) {
            assertEquals(i == 1, cells.get(i).isSelected());
            assertTrue(cells.get(i).isEnabled());
            assertTrue(cells.get(i).isFocusable());
            assertTrue(cells.get(i).getContentDescription().toString().startsWith("App icon " + (i + 1)));
        }
        // the one shown now: nothing to ask
        cells.get(1).performClick();
        assertNull(menu.lastAppIconQuestion);
        // another one: asked first, "Cancel" keeps everything
        cells.get(3).performClick();
        shadowOf(Looper.getMainLooper()).idle();
        AlertDialog question = menu.lastAppIconQuestion;
        assertNotNull(question);
        assertTrue(question.isShowing());
        question.getButton(AlertDialog.BUTTON_NEGATIVE).performClick();
        shadowOf(Looper.getMainLooper()).idle();
        assertTrue(chosen.isEmpty());
        // "Restart": the host restarts with icon 4 (the switch itself is OuyaRestart's)
        cells.get(3).performClick();
        shadowOf(Looper.getMainLooper()).idle();
        menu.lastAppIconQuestion.getButton(AlertDialog.BUTTON_POSITIVE).performClick();
        shadowOf(Looper.getMainLooper()).idle();
        assertEquals(1, chosen.size());
        assertEquals(3, (int) chosen.get(0));
        assertEquals(1, OuyaAppIcon.current(app));
        assertFalse(menu.isShowing());
    }

    /** (1.3.7-OUYA) Icon 3 is the app's own icon until 1.3.3, the dark crest on red (as the main app's 1.3.7), in
     *  place of the chainsaw blade of 1.3.5-OUYA; the alias stays AppIcon3, so who chose icon 3 gets the crest. */
    @Test
    public void iconThreeIsTheCrest() {
        assertTrue(picture(OuyaAppIcon.PREVIEWS[2]), picture(OuyaAppIcon.PREVIEWS[2]).endsWith("/icon_choice_crest.webp"));
        assertTrue(new File("src/main/res/drawable-nodpi/icon_choice_crest.webp").isFile());
        assertFalse(new File("src/main/res/drawable-nodpi/icon_choice_chainsaw.webp").exists());
    }

    /** MANAGEMENT with the icon row, English and German, icon 3 chosen, for the project owner only with RE4_ICON_SHOTS
     *  (a folder); RE4_ICON_TAG puts a word into the names (vorher, nachher). */
    @Test
    public void managementAsPictures() throws Exception {
        String folder = System.getenv("RE4_ICON_SHOTS");
        Assume.assumeTrue(folder != null && !folder.isEmpty());
        String tag = System.getenv("RE4_ICON_TAG");
        tag = tag == null || tag.isEmpty() ? "" : "-" + tag;
        for (String language : new String[] {"en", "de"}) {
            try {
                RuntimeEnvironment.setQualifiers((language.equals("en") ? "" : language + "-")
                        + "w960dp-h540dp-land-mdpi");
                Locale.setDefault(new Locale(language));
                OuyaAppIcon.switchTo(app, 2);
                Activity activity = Robolectric.buildActivity(Activity.class).create().get();
                OuyaMenu menu = new OuyaMenu(activity, host());
                AchievementsOuyaTest.show(menu, OuyaMenu.MANAGEMENT);
                ViewGroup body = AchievementsOuyaTest.body(menu);
                body.setLayoutDirection(View.LAYOUT_DIRECTION_LTR);  // Android 4.1 has none
                LaserOuyaTest.lay(body);
                LaserOuyaTest.save(body, 0, body.getMeasuredHeight(),
                        new File(folder, language + "-verwaltung" + tag + ".png"));
                List<ImageButton> cells = new ArrayList<ImageButton>();
                cellsOf(body, cells);
                int row = LaserOuyaTest.topIn(cells.get(0), body);
                LaserOuyaTest.save(body, Math.max(0, row - 70),
                        Math.min(body.getMeasuredHeight(), row + cells.get(0).getHeight() + 40),
                        new File(folder, language + "-symbole" + tag + ".png"));
            } finally {
                Locale.setDefault(Locale.US);
            }
        }
    }

    private static void cellsOf(View v, List<ImageButton> out) {
        if (v instanceof ImageButton)
            out.add((ImageButton) v);
        if (v instanceof ViewGroup)
            for (int i = 0; i < ((ViewGroup) v).getChildCount(); i++)
                cellsOf(((ViewGroup) v).getChildAt(i), out);
    }

    /** The menu's host: records appIconChanged, the rest answers nothing. */
    private OuyaMenu.Host host() {
        return (OuyaMenu.Host) Proxy.newProxyInstance(OuyaMenu.Host.class.getClassLoader(),
                new Class<?>[] {OuyaMenu.Host.class}, new java.lang.reflect.InvocationHandler() {
                    @Override
                    public Object invoke(Object proxy, Method method, Object[] args) {
                        if (method.getName().equals("appIconChanged"))
                            chosen.add((Integer) args[0]);
                        Class<?> r = method.getReturnType();
                        return r == boolean.class ? (Object) false : r == int.class ? (Object) 0 : null;
                    }
                });
    }
}
