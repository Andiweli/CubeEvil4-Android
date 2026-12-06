package com.ast.re4decomp;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.app.Application;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.view.View;
import android.widget.FrameLayout;
import java.io.File;
import java.io.FileOutputStream;
import org.junit.Assume;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.GraphicsMode;
import org.robolectric.shadows.ShadowLooper;

/**
 * (1.2.8) The short note at the top ("Minimap on" / "Minimap off" after the mapped key of "Minimap on/off"): shown at
 * once, gone after its time, shown again by the next press. With RE4_NOTE_SHOTS pictures for the project owner, ";"
 * between them, each "base|lang|on|out": a picture of the game at the screen's size (gx_chunk_render with
 * RE4_GX_SCREEN), the language (de, en), 1 for "Minimap on" (0 off) and the picture's file.
 */
@RunWith(org.robolectric.RobolectricTestRunner.class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = 33, application = Application.class, qualifiers = "w960dp-h540dp-land-xhdpi")
public class ScreenNoteTest {
  @Test public void showsAndGoes() {
    try (var controller = Robolectric.buildActivity(Activity.class).setup()) {
      Activity activity = controller.get();
      ScreenNote note = new ScreenNote(activity);
      FrameLayout root = new FrameLayout(activity);
      root.addView(note.view, ScreenNote.place(activity));
      activity.setContentView(root);  // (attached: its delayed hide runs)
      assertEquals(View.GONE, note.view.getVisibility());
      note.show(activity.getString(R.string.ingame_minimap_on));
      assertEquals(View.VISIBLE, note.view.getVisibility());
      assertEquals("Minimap on", note.view.getText().toString());
      FrameLayout.LayoutParams lp = (FrameLayout.LayoutParams) note.view.getLayoutParams();
      assertEquals(android.view.Gravity.TOP | android.view.Gravity.CENTER_HORIZONTAL, lp.gravity);
      ShadowLooper.idleMainLooper(ScreenNote.SHOW_MS + 400, java.util.concurrent.TimeUnit.MILLISECONDS);
      assertEquals(View.GONE, note.view.getVisibility());
      note.show(activity.getString(R.string.ingame_minimap_off));
      assertEquals(View.VISIBLE, note.view.getVisibility());
      assertEquals("Minimap off", note.view.getText().toString());
      assertEquals(1f, note.view.getAlpha(), 0f);
    }
  }

  @Test public void overTheGame() throws Exception {
    String list = System.getenv("RE4_NOTE_SHOTS");
    Assume.assumeTrue(list != null && !list.isEmpty());
    for (String one : list.split(";")) {
      String[] f = one.split("\\|");  // base | lang | on | out
      RuntimeEnvironment.setQualifiers((f[1].isEmpty() ? "" : f[1] + "-") + "w960dp-h540dp-land-xhdpi");
      Bitmap game = BitmapFactory.decodeFile(f[0]);
      final int w = game.getWidth(), h = game.getHeight();
      try (var controller = Robolectric.buildActivity(Activity.class).create()) {
        Activity activity = controller.get();
        FrameLayout root = new FrameLayout(activity);
        ScreenNote note = new ScreenNote(activity);
        root.addView(note.view, ScreenNote.place(activity));
        note.show(activity.getString("1".equals(f[2]) ? R.string.ingame_minimap_on : R.string.ingame_minimap_off));
        root.measure(View.MeasureSpec.makeMeasureSpec(w, View.MeasureSpec.EXACTLY),
            View.MeasureSpec.makeMeasureSpec(h, View.MeasureSpec.EXACTLY));
        root.layout(0, 0, w, h);
        assertTrue(note.view.getTop() > 0 && note.view.getBottom() < h / 4);
        Bitmap picture = game.copy(Bitmap.Config.ARGB_8888, true);
        root.draw(new Canvas(picture));
        File file = new File(f[3]);
        file.getParentFile().mkdirs();
        try (FileOutputStream o = new FileOutputStream(file)) {
          picture.compress(Bitmap.CompressFormat.PNG, 100, o);
        }
      }
    }
  }
}
