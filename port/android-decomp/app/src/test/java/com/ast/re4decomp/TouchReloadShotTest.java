package com.ast.re4decomp;

import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.app.Application;
import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.view.View;
import android.widget.FrameLayout;
import com.ast.retrotouch.RetroTouchControl;
import com.ast.retrotouch.RetroTouchLayout;
import com.ast.retrotouch.RetroTouchView;
import java.io.File;
import java.io.FileOutputStream;
import java.util.ArrayList;
import java.util.List;
import org.junit.Assume;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.GraphicsMode;

/**
 * The reload button (1.3.7) as pictures for the project owner: with RE4_RELOAD_SHOTS = "base|out", RetroTouch as the
 * game shows it over the picture `base` (a picture of the game at the screen's size, 2400 x 1080 here), the player's
 * layout with a reload button added (left of A, above B) in each skin, the editor after ADD and ACTION until the new
 * button reloads, and the question RESET asks (RetroTouch 1.0.0-beta.14); PNGs in the folder `out`. Without the
 * variable it is skipped.
 */
@RunWith(org.robolectric.RobolectricTestRunner.class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = 33, application = Application.class, qualifiers = "w914dp-h411dp-land-420dpi")
public class TouchReloadShotTest {
  /** The added button's id and place in the game's pictures (the editor numbers added controls; left of A, above B,
   *  a little smaller than B). */
  static final String ID = "button_20";
  static final float X = 0.67f, Y = 0.70f, SIZE = 0.10f;

  @Test public void pictures() throws Exception {
    String spec = System.getenv("RE4_RELOAD_SHOTS");
    Assume.assumeTrue(spec != null && !spec.isEmpty());
    String[] f = spec.split("\\|");
    Bitmap game = BitmapFactory.decodeFile(f[0]);
    assertNotNull(f[0], game);
    File out = new File(f[1]);
    out.mkdirs();
    for (int look = 0; look < TouchStyle.LOOKS; look++) {
      shot(game, look, 0, new File(out, (look + 1) + "-spiel-" + TouchStyle.NAMES[look] + ".png"));
    }
    shot(game, TouchStyle.RE, 1, new File(out, "5-editor-hinzufuegen-RE.png"));
    shot(game, TouchStyle.PS2, 1, new File(out, "6-editor-hinzufuegen-PS2.png"));
    shot(game, TouchStyle.RE, 2, new File(out, "7-editor-reset-frage.png"));
  }

  /** mode 0: in the game with the reload button; 1: the editor, ADD and ACTION until the new button reloads (the
   *  default layout before); 2: the editor's RESET question. */
  private static void shot(Bitmap game, int look, int mode, File file) throws Exception {
    final int w = game.getWidth(), h = game.getHeight();
    try (var controller = Robolectric.buildActivity(Activity.class).create()) {
      Activity activity = controller.get();
      android.content.SharedPreferences p = activity.getSharedPreferences(TouchLayoutFile.PREFS, Context.MODE_PRIVATE);
      List<RetroTouchControl> controls = new ArrayList<>(TouchControls.defaultLayout().getControls());
      controls.add(RetroTouchControl.button(ID, CoreTouch.RELOAD, CoreTouch.label(CoreTouch.RELOAD), X, Y, SIZE));
      android.content.SharedPreferences.Editor e = p.edit().clear().putString(TouchControls.SKIN_KEY, TouchStyle.IDS[look]);
      if (mode != 1) e.putString(TouchLayoutFile.KEY, new RetroTouchLayout(TouchControls.LAYOUT_ID, controls).toJson());
      e.commit();
      FrameLayout root = new FrameLayout(activity);
      TouchControls touch = new TouchControls(activity, new CoreInput(), TouchShowRule.FORCE, new TouchControls.Host() {
        @Override public void select(boolean down, boolean finger) {}
        @Override public void editing(boolean on) {}
        @Override public void send() {}
        @Override public void r3(boolean down) {}
        @Override public void zoom(int direction, boolean down) {}
        @Override public void reload() {}
      });
      RetroTouchView view = (RetroTouchView) touch.view();
      root.addView(view, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT,
          FrameLayout.LayoutParams.MATCH_PARENT));
      touch.update();
      lay(root, w, h);
      boolean found = false;
      for (RetroTouchControl c : view.getCurrentLayout().getControls()) found |= ID.equals(c.getId());
      assertTrue("the reload button in the layout", found == (mode != 1));
      if (mode > 0) {
        view.setEditing(true);
        java.lang.reflect.Method tool = RetroTouchView.class.getDeclaredMethod("applyTool", int.class);
        tool.setAccessible(true);
        if (mode == 1) {
          tool.invoke(view, 0);  // ADD
          String added = (String) get(view, "selectedControlId");
          assertNotNull("ADD selects the new button", added);
          int presses = 0;
          while (!CoreTouch.RELOAD.equals(action(view, added)) && presses < 40) {
            tool.invoke(view, 1);  // ACTION
            presses++;
          }
          System.out.println("reload shots: " + TouchStyle.NAMES[look] + " ADD, then ACTION " + presses + " times: "
              + added + " -> " + action(view, added));
          assertTrue(CoreTouch.RELOAD.equals(action(view, added)));
        } else {
          set(view, "selectedControlId", ID);
          tool.invoke(view, 6);  // RESET (RetroTouchView.TOOL_RESET): the question first
        }
      }
      lay(root, w, h);
      Bitmap picture = game.copy(Bitmap.Config.ARGB_8888, true);
      root.draw(new Canvas(picture));
      try (FileOutputStream o = new FileOutputStream(file)) {
        picture.compress(Bitmap.CompressFormat.PNG, 100, o);
      }
    }
  }

  private static void lay(View root, int w, int h) {
    for (int pass = 0; pass < 2; pass++) {  // twice: the touch controls lay out their layout on the first
      root.measure(View.MeasureSpec.makeMeasureSpec(w, View.MeasureSpec.EXACTLY),
          View.MeasureSpec.makeMeasureSpec(h, View.MeasureSpec.EXACTLY));
      root.layout(0, 0, w, h);
      org.robolectric.shadows.ShadowLooper.idleMainLooper();
    }
  }

  private static String action(RetroTouchView view, String id) {
    for (RetroTouchControl c : view.getCurrentLayout().getControls()) if (id.equals(c.getId())) return c.getActionId();
    return null;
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
