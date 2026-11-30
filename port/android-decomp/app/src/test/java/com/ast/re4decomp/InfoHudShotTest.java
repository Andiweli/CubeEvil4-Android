package com.ast.re4decomp;

import android.app.Activity;
import android.app.Application;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.view.Gravity;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.TextView;
import java.io.File;
import java.io.FileOutputStream;
import java.util.Locale;
import org.junit.Assume;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.GraphicsMode;

/**
 * (1.2.2) Pictures of the Information HUD with all six parts for the project owner: only with RE4_HUD_SHOTS set to a
 * folder and RE4_HUD_SHOTS_BASE to two pictures of the game at a screen's size, ";" between them (16:9 1920×1080,
 * 20:9 2400×1080): the HUD as CoreActivity shows it (InfoHud.view, its line and styling) at the bottom left of each,
 * in German and English, and a strip of its states, larger (fine, warm, hot, plugged in, low, the battery's
 * temperature as stand-in, °F).
 */
@RunWith(org.robolectric.RobolectricTestRunner.class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = 33, application = Application.class, qualifiers = "w960dp-h540dp-land-xhdpi")
public class InfoHudShotTest {
  @Test public void allSixParts() throws Exception {
    String folder = System.getenv("RE4_HUD_SHOTS"), bases = System.getenv("RE4_HUD_SHOTS_BASE");
    Assume.assumeTrue(folder != null && !folder.isEmpty() && bases != null && !bases.isEmpty());
    new File(folder).mkdirs();
    String[] base = bases.split(";");
    for (String language : new String[] {"de", "en"}) {
      // the Retroid's 16:9 at 2.0, a phone's 20:9 at 3.0 (as large as the HUD's 11 sp there)
      shot(base[0], language, "w960dp-h540dp-land-xhdpi", new File(folder, language + "-hud-16x9.png"));
      shot(base[1], language, "w800dp-h360dp-land-xxhdpi", new File(folder, language + "-hud-20x9.png"));
      strip(base[0], language, new File(folder, language + "-hud-states.png"));
    }
  }

  /** The line with every part as on a device: 60 FPS on, the play time of the report's instant slot. */
  private static CharSequence line(Activity a, float cpu, float battery, String word, boolean fahrenheit,
      HudSensors.Battery b, int heat) {
    String fps = String.format(Locale.ROOT, a.getString(R.string.ingame_fps_smooth), 30, 60);
    String temperature = InfoHud.temperature(cpu, battery, word, fahrenheit);
    String charge = InfoHud.batteryText(b);
    String text = InfoHud.line(true, fps, true, "60 Hz", true, "1920×1008 (3×)", true, "07:18:43", true, temperature,
        true, charge);
    return InfoHud.styled(text, temperature, heat, charge, b);
  }

  private static void shot(String basePath, String language, String qualifiers, File out) throws Exception {
    RuntimeEnvironment.setQualifiers(language + "-" + qualifiers);
    Bitmap game = BitmapFactory.decodeFile(basePath);
    final int w = game.getWidth(), h = game.getHeight();
    try (var controller = Robolectric.buildActivity(Activity.class).create()) {
      Activity a = controller.get();
      FrameLayout root = new FrameLayout(a);
      TextView hud = InfoHud.view(a);
      hud.setText(line(a, 47.4f, Float.NaN, a.getString(R.string.ingame_hud_battery_word), false,
          new HudSensors.Battery(true, 78, false, 33.5f), 0));
      FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(FrameLayout.LayoutParams.WRAP_CONTENT,
          FrameLayout.LayoutParams.WRAP_CONTENT, Gravity.BOTTOM | Gravity.LEFT);
      // clear of a rounded corner as CornerInset keeps it on a phone (16 dp), at the edge on the 16:9 handheld
      lp.leftMargin = w > 2 * h ? Math.round(16 * a.getResources().getDisplayMetrics().density) : 0;
      root.addView(hud, lp);
      root.measure(View.MeasureSpec.makeMeasureSpec(w, View.MeasureSpec.EXACTLY),
          View.MeasureSpec.makeMeasureSpec(h, View.MeasureSpec.EXACTLY));
      root.layout(0, 0, w, h);
      Bitmap picture = game.copy(Bitmap.Config.ARGB_8888, true);
      root.draw(new Canvas(picture));
      save(picture, out);
      // the bottom left corner, three times as large (the HUD's letters are small on the whole screen)
      int cw = Math.min(w, hud.getRight() + 40), ch = Math.min(h, hud.getHeight() + 60);
      Bitmap corner = Bitmap.createBitmap(picture, 0, h - ch, cw, ch);
      save(Bitmap.createScaledBitmap(corner, cw * 3, ch * 3, false),
          new File(out.getParentFile(), out.getName().replace(".png", "-corner-3x.png")));
    }
  }

  /** The HUD's states one under the other at 4.0 (larger letters), over a dark part of the game. */
  private static void strip(String basePath, String language, File out) throws Exception {
    RuntimeEnvironment.setQualifiers(language + "-w960dp-h540dp-land-xxxhdpi");
    Bitmap game = BitmapFactory.decodeFile(basePath);
    try (var controller = Robolectric.buildActivity(Activity.class).create()) {
      Activity a = controller.get();
      String word = a.getString(R.string.ingame_hud_battery_word);
      Object[][] states = {
          {"fine", 47.4f, Float.NaN, false, new HudSensors.Battery(true, 78, false, 33.5f), 0},
          {"warm (Android: moderate)", 71.0f, Float.NaN, false, new HudSensors.Battery(true, 100, true, 38f),
              InfoHud.heat(2, 0.8f)},
          {"hot (Android: severe)", 88.2f, Float.NaN, false, new HudSensors.Battery(true, 12, false, 41f),
              InfoHud.heat(3, 1.0f)},
          {"CPU not readable: battery's", Float.NaN, 36.1f, false, new HudSensors.Battery(true, 54, true, 36.1f), 0},
          {"USA: °F", 47.4f, Float.NaN, true, new HudSensors.Battery(true, 5, false, 33f), 0}};
      final int width = 3000, rowH = 150;
      Bitmap picture = Bitmap.createBitmap(width, rowH * states.length + 20, Bitmap.Config.ARGB_8888);
      Canvas canvas = new Canvas(picture);
      canvas.drawBitmap(Bitmap.createScaledBitmap(game, width, width * game.getHeight() / game.getWidth(), true), 0,
          -600, null);
      Paint label = new Paint(Paint.ANTI_ALIAS_FLAG);
      label.setColor(0xFFFFFFFF);
      label.setTextSize(40);
      label.setShadowLayer(4, 0, 0, 0xFF000000);
      for (int i = 0; i < states.length; i++) {
        Object[] s = states[i];
        TextView hud = InfoHud.view(a);
        hud.setText(line(a, (Float) s[1], (Float) s[2], word, (Boolean) s[3], (HudSensors.Battery) s[4], (Integer) s[5]));
        hud.measure(View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.AT_MOST),
            View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
        hud.layout(0, 0, hud.getMeasuredWidth(), hud.getMeasuredHeight());
        canvas.save();
        canvas.translate(20, 20 + i * rowH);
        hud.draw(canvas);
        canvas.restore();
        canvas.drawText((String) s[0], 20, 20 + i * rowH + hud.getMeasuredHeight() + 42, label);
      }
      save(picture, out);
    }
  }

  private static void save(Bitmap b, File f) throws Exception {
    f.getParentFile().mkdirs();
    try (FileOutputStream o = new FileOutputStream(f)) {
      b.compress(Bitmap.CompressFormat.PNG, 100, o);
    }
  }
}
