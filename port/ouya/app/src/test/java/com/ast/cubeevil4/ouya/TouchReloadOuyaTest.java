package com.ast.cubeevil4.ouya;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.app.Application;
import android.content.Context;
import android.content.SharedPreferences;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Rect;
import android.graphics.Shader;
import android.view.View;
import android.widget.FrameLayout;

import com.ast.retrotouch.RetroTouchControl;
import com.ast.retrotouch.RetroTouchLayout;
import com.ast.retrotouch.RetroTouchView;

import java.io.File;
import java.io.FileOutputStream;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

import org.junit.Assume;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.GraphicsMode;
import org.robolectric.shadows.ShadowLooper;

/**
 * The touch reload button of 1.3.7-OUYA (the main app's 1.3.7) with RetroTouch 1.0.0-beta.14: RELOAD follows MENU in
 * the editor's order (ADD, then ACTION 9 times), a press asks for one reload (once per press, no GameCube button, not
 * while the editor is open), every skin draws its icon, the editor's RESET asks first. Pictures for the project owner
 * only with RE4_RELOAD_SHOTS (a folder): the touch controls over a plain dark picture (no picture of the game) before
 * and after the button was added, in each skin, the editor after ADD and ACTION, the question before RESET, and the
 * button enlarged in the four skins.
 */
@RunWith(RobolectricTestRunner.class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = 33, application = Application.class, shadows = AchievementsOuyaTest.Natives.class,
        qualifiers = "w960dp-h540dp-land-xhdpi")
public class TouchReloadOuyaTest {
    /** The added button's id and place in the pictures (left of A, above B, a little smaller than B). */
    static final String ID = "button_20";
    static final float X = 0.67f, Y = 0.70f, SIZE = 0.10f;
    /** RetroTouchView's editor tools (its applyTool): ADD, ACTION, RESET. */
    static final int TOOL_ADD = 0, TOOL_ACTION = 1, TOOL_RESET = 6;
    /** RetroTouch's key of the saved layout (the main app's TouchLayoutFile.KEY). */
    static final String LAYOUT_KEY = "layout_" + OuyaTouchControls.LAYOUT_ID;

    @Before
    public void setUp() {
        AchievementsOuyaTest.Natives.clear();
        shadowOf(RuntimeEnvironment.getApplication().getPackageManager())
                .setSystemFeature("android.hardware.touchscreen", true);
    }

    @Test
    public void reloadFollowsMenuAndIsNoGameCubeButton() {
        List<String> actions = Arrays.asList(OuyaTouch.ACTIONS);
        assertEquals(actions.indexOf(OuyaTouch.MENU) + 1, actions.indexOf(OuyaTouch.RELOAD));
        assertEquals(OuyaTouch.ACTIONS.length, OuyaTouch.LABELS.length);
        assertEquals(OuyaTouch.ACTIONS.length, OuyaTouch.COLOURS.length);
        assertEquals("RELOAD", OuyaTouch.label(OuyaTouch.RELOAD));
        assertEquals(0, OuyaTouch.gcButton(OuyaTouch.RELOAD));
        for (OuyaTouch.Control c : OuyaTouch.LAYOUT)
            assertFalse("not in the default layout", OuyaTouch.RELOAD.equals(c.action));
        assertSame(TouchStyle.RELOAD, TouchStyle.icon(OuyaTouch.RELOAD));
    }

    @Test
    public void aPressReloadsOnceWithoutAButton() {
        final int[] reloads = {0}, buttons = {0};
        OuyaTouch touch = new OuyaTouch(new OuyaTouch.Input() {
            @Override public void touchButton(int gcBit, boolean on) { buttons[0]++; }
            @Override public void touchStick(float x, float y) {}
            @Override public void touchLook(float lx, float ly, float cx, float cy) {}
            @Override public void touchClear() {}
        }, new OuyaTouch.Host() {
            @Override public void select(boolean down) {}
            @Override public void latched(String action, boolean on) {}
            @Override public void reload() { reloads[0]++; }
        });
        touch.action(OuyaTouch.RELOAD, true);
        touch.action(OuyaTouch.RELOAD, false);
        assertEquals("once per press", 1, reloads[0]);
        assertEquals("no GameCube button", 0, buttons[0]);
        touch.setLatch(true);
        touch.setLatchB(true);
        buttons[0] = 0;
        touch.action(OuyaTouch.RELOAD, true);
        touch.action(OuyaTouch.RELOAD, false);
        assertEquals("latching changes nothing", 2, reloads[0]);
        assertEquals(0, buttons[0]);
    }

    @Test
    public void theEditorAddsItAfterNineActionsAndRetroTouchAsksBeforeReset() throws Exception {
        Activity activity = Robolectric.buildActivity(Activity.class).create().get();
        clear(activity, TouchStyle.RE, false);
        int[] reloads = {0};
        OuyaTouchControls controls = controls(activity, reloads);
        RetroTouchView view = (RetroTouchView) controls.view();
        FrameLayout root = root(activity, view);
        lay(root, 1920, 1080);
        assertTrue("shown (a touch screen, Force)", controls.shown());

        // a press reaches the host, but not while the editor is open
        OuyaTouch touch = (OuyaTouch) get(controls, "touch");
        touch.action(OuyaTouch.RELOAD, true);
        touch.action(OuyaTouch.RELOAD, false);
        assertEquals(1, reloads[0]);

        view.setEditing(true);
        lay(root, 1920, 1080);
        assertTrue(controls.editing());
        touch.action(OuyaTouch.RELOAD, true);
        assertEquals("not while editing", 1, reloads[0]);
        assertEquals("nine ACTION presses after ADD", 9, addReload(view));

        assertTrue("beta.14: RESET asks first by default", view.isResetConfirmation());
        tool(view, TOOL_RESET);
        assertTrue("the question is up", (Boolean) get(view, "confirmReset"));
        assertNotNull("RESET has not reset yet: the new button is still there",
                action(view, (String) get(view, "selectedControlId")));
    }

    @Test
    public void pictures() throws Exception {
        String folder = System.getenv("RE4_RELOAD_SHOTS");
        Assume.assumeTrue(folder != null && !folder.isEmpty());
        File out = new File(folder);
        out.mkdirs();
        Bitmap[] big = new Bitmap[TouchStyle.LOOKS];
        for (int look = 0; look < TouchStyle.LOOKS; look++) {
            String name = TouchStyle.NAMES[look];
            shot(look, 0, new File(out, (look + 1) + "a-vorher-" + name + ".png"));
            Bitmap after = shot(look, 1, new File(out, (look + 1) + "b-nachher-" + name + ".png"));
            big[look] = enlarge(after);
        }
        shot(TouchStyle.RE, 2, new File(out, "5-editor-hinzufuegen-RE.png"));
        shot(TouchStyle.PS2, 2, new File(out, "6-editor-hinzufuegen-PS2.png"));
        shot(TouchStyle.RE, 3, new File(out, "7-editor-reset-frage.png"));
        int w = big[0].getWidth(), h = big[0].getHeight();
        Bitmap strip = Bitmap.createBitmap(w * big.length, h, Bitmap.Config.ARGB_8888);
        Canvas canvas = new Canvas(strip);
        for (int i = 0; i < big.length; i++)
            canvas.drawBitmap(big[i], i * w, 0, null);
        save(strip, new File(out, "8-knopf-vergroessert-RE-GC-PS2-XBOX.png"));
    }

    /**
     * mode 0: the default layout (before); 1: the layout with the reload button (after); 2: the editor after ADD and
     * ACTION until the new button reloads; 3: the editor's question before RESET.
     */
    private static Bitmap shot(int look, int mode, File file) throws Exception {
        int w = 1920, h = 1080;
        Activity activity = Robolectric.buildActivity(Activity.class).create().get();
        clear(activity, look, mode == 1 || mode == 3);
        OuyaTouchControls controls = controls(activity, new int[1]);
        RetroTouchView view = (RetroTouchView) controls.view();
        FrameLayout root = root(activity, view);
        lay(root, w, h);
        assertEquals("the reload button in the layout", mode == 1 || mode == 3, action(view, ID) != null);
        if (mode >= 2) {
            view.setEditing(true);
            lay(root, w, h);
            if (mode == 2) {
                int presses = addReload(view);
                System.out.println("reload shots: " + TouchStyle.NAMES[look] + " ADD, then ACTION " + presses + " times");
            } else {
                set(view, "selectedControlId", ID);
                tool(view, TOOL_RESET);
            }
        }
        lay(root, w, h);
        Bitmap picture = background(w, h);
        root.draw(new Canvas(picture));
        save(picture, file);
        return picture;
    }

    /** ADD, then ACTION until the new button reloads; the presses of ACTION. */
    private static int addReload(RetroTouchView view) throws Exception {
        tool(view, TOOL_ADD);
        String added = (String) get(view, "selectedControlId");
        assertNotNull("ADD selects the new button", added);
        int presses = 0;
        while (!OuyaTouch.RELOAD.equals(action(view, added)) && presses < 40) {
            tool(view, TOOL_ACTION);
            presses++;
        }
        assertEquals(OuyaTouch.RELOAD, action(view, added));
        return presses;
    }

    /** RetroTouch's preferences: only the skin, and the default layout with the reload button added (or none). */
    private static void clear(Context context, int look, boolean withReload) {
        SharedPreferences.Editor e = context.getSharedPreferences(OuyaTouchControls.PREFS, Context.MODE_PRIVATE).edit()
                .clear().putString(OuyaTouchControls.SKIN_KEY, TouchStyle.IDS[look]);
        if (withReload) {
            List<RetroTouchControl> controls = new ArrayList<RetroTouchControl>();
            for (OuyaTouch.Control c : OuyaTouch.LAYOUT) {
                if (c.kind == OuyaTouch.LOOK)
                    controls.add(RetroTouchControl.lookZone(c.id, c.x, c.y, c.width, c.height));
                else if (c.kind == OuyaTouch.STICK)
                    controls.add(RetroTouchControl.moveStick(c.id, c.x, c.y, c.width));
                else if (c.kind == OuyaTouch.DPAD)
                    controls.add(RetroTouchControl.dPad(c.id, c.x, c.y, c.width));
                else
                    controls.add(RetroTouchControl.button(c.id, c.action, OuyaTouch.label(c.action), c.x, c.y,
                            c.width));
            }
            controls.add(RetroTouchControl.button(ID, OuyaTouch.RELOAD, OuyaTouch.label(OuyaTouch.RELOAD), X, Y, SIZE));
            e.putString(LAYOUT_KEY, new RetroTouchLayout(OuyaTouchControls.LAYOUT_ID, controls).toJson());
        }
        e.commit();
    }

    private static OuyaTouchControls controls(Activity activity, final int[] reloads) {
        return new OuyaTouchControls(activity, new OuyaTouch.Input() {
            @Override public void touchButton(int gcBit, boolean on) {}
            @Override public void touchStick(float x, float y) {}
            @Override public void touchLook(float lx, float ly, float cx, float cy) {}
            @Override public void touchClear() {}
        }, TouchShowRule.FORCE, new OuyaTouchControls.Host() {
            @Override public void openMenu() {}
            @Override public void editing(boolean on) {}
            @Override public void send() {}
            @Override public void reload() { reloads[0]++; }
        });
    }

    private static FrameLayout root(Activity activity, View view) {
        FrameLayout root = new FrameLayout(activity);
        root.addView(view, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT));
        return root;
    }

    private static void lay(View root, int w, int h) {
        for (int pass = 0; pass < 2; pass++) {  // twice: the touch controls lay out their layout on the first
            root.measure(View.MeasureSpec.makeMeasureSpec(w, View.MeasureSpec.EXACTLY),
                    View.MeasureSpec.makeMeasureSpec(h, View.MeasureSpec.EXACTLY));
            root.layout(0, 0, w, h);
            ShadowLooper.idleMainLooper();
        }
    }

    /** A plain dark picture under the controls (no picture of the game). */
    private static Bitmap background(int w, int h) {
        Bitmap picture = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888);
        Paint paint = new Paint();
        paint.setShader(new LinearGradient(0, 0, 0, h, 0xff3a4038, 0xff141714, Shader.TileMode.CLAMP));
        new Canvas(picture).drawRect(0, 0, w, h, paint);
        return picture;
    }

    /** The added button and some room round it, three times as large. */
    private static Bitmap enlarge(Bitmap picture) {
        int w = picture.getWidth(), h = picture.getHeight();
        int half = Math.round(SIZE * Math.min(w, h) * 0.8f);
        int cx = Math.round(X * w), cy = Math.round(Y * h);
        Rect from = new Rect(cx - half, cy - half, cx + half, cy + half);
        Bitmap big = Bitmap.createBitmap(half * 6, half * 6, Bitmap.Config.ARGB_8888);
        Paint paint = new Paint();
        paint.setFilterBitmap(true);
        new Canvas(big).drawBitmap(picture, from, new Rect(0, 0, half * 6, half * 6), paint);
        return big;
    }

    private static void save(Bitmap picture, File file) throws Exception {
        file.getParentFile().mkdirs();
        FileOutputStream o = new FileOutputStream(file);
        try {
            picture.compress(Bitmap.CompressFormat.PNG, 100, o);
        } finally {
            o.close();
        }
    }

    private static String action(RetroTouchView view, String id) {
        if (id == null)
            return null;
        for (RetroTouchControl c : view.getCurrentLayout().getControls())
            if (id.equals(c.getId()))
                return c.getActionId();
        return null;
    }

    private static void tool(RetroTouchView view, int which) throws Exception {
        java.lang.reflect.Method tool = RetroTouchView.class.getDeclaredMethod("applyTool", int.class);
        tool.setAccessible(true);
        tool.invoke(view, which);
    }

    private static Object get(Object o, String field) throws Exception {
        java.lang.reflect.Field f = o.getClass().getDeclaredField(field);
        f.setAccessible(true);
        return f.get(o);
    }

    private static void set(Object o, String field, Object value) throws Exception {
        java.lang.reflect.Field f = o.getClass().getDeclaredField(field);
        f.setAccessible(true);
        f.set(o, value);
    }
}
