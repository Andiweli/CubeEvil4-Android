package com.ast.cubeevil4.ouya;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.ColorMatrix;
import android.graphics.ColorMatrixColorFilter;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Shader;
import android.util.Log;

import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;

/**
 * The achievements' chalice (1.3.0-OUYA, the main app's 1.3.0 AchievementIcon; the project owner's decision of 11.12.2026): the gold chalice of the game's own
 * treasure list from the player's disc, blue stone for the easy and medium ones, red for the hard ones. ss/<language>/
 * ss_item.dat, its archive entry 1 (the case's id textures), texture 110, pictures 24 (blue) and 25 (red), 66 x 48, C8
 * with a palette (the same pixels in every language folder of the prototype, EU, US, JP and KR discs; port/tools/
 * title_images.py reads them alike). Read once from the imported disc (prepare, a worker thread), decoded into memory
 * only: nothing of the game is written anywhere, nothing of it is in the repository or the APK. Without the file (or
 * another layout) a chalice drawn here instead (our own drawing, no game picture).
 */
final class AchievementIcon {
  private static final String TAG = "RE4OUYA";
  static final int TEXTURE = 110, BLUE = 24, RED = 25;
  private static volatile Bitmap discBlue, discRed;
  private static volatile boolean prepared;
  private static Bitmap drawnBlue, drawnRed, drawnLock;

  /** Reads the chalices from the disc in `gameRoot` (disc1, else disc0 / disc2); a worker thread. Once. */
  static void prepare(File gameRoot) {
    if (prepared || gameRoot == null) return;
    prepared = true;
    for (String disc : new String[] {"disc1", "disc0", "disc2"}) {
      File ss = child(child(new File(gameRoot, disc), "files"), "ss");
      File[] languages = ss == null ? null : ss.listFiles();
      if (languages == null) continue;
      java.util.Arrays.sort(languages);
      for (File language : languages) {
        File item = child(language, "ss_item.dat");
        if (item == null) continue;
        try {
          Bitmap[] both = read(readAll(item));
          if (both != null) {
            discBlue = both[0];
            discRed = both[1];
            Log.i(TAG, "achievements: the chalices from " + disc + "/files/ss/" + language.getName() + "/ss_item.dat");
            return;
          }
        } catch (IOException | RuntimeException e) {
          Log.w(TAG, "achievements: " + item.getName() + " not read: " + e);
        }
      }
    }
    Log.i(TAG, "achievements: no chalices on the disc, the drawn ones");
  }

  /** The chalice: the disc's (blue or red), else the drawn one. */
  static Bitmap chalice(boolean red) {
    Bitmap b = red ? discRed : discBlue;
    if (b != null) return b;
    synchronized (AchievementIcon.class) {
      if (red && drawnRed == null) drawnRed = drawn(0xffc0342c);
      if (!red && drawnBlue == null) drawnBlue = drawn(0xff3a6fc4);
      return red ? drawnRed : drawnBlue;
    }
  }

  /** Whether the disc's chalices are there (the tests, the log). */
  static boolean fromDisc() { return discBlue != null && discRed != null; }

  /** (the tests, the pictures) the disc's chalices set or cleared */
  static void use(Bitmap blue, Bitmap red) {
    discBlue = blue;
    discRed = red;
  }

  /** A locked one's look: grey and dim (a filter for the chalice's paint). */
  static ColorMatrixColorFilter lockedFilter() {
    ColorMatrix m = new ColorMatrix();
    m.setSaturation(0f);
    ColorMatrix dim = new ColorMatrix();
    dim.setScale(.45f, .45f, .45f, .8f);
    m.postConcat(dim);
    return new ColorMatrixColorFilter(m);
  }

  /** The secret ones' lock (drawn here), grey. */
  static synchronized Bitmap lock() {
    if (drawnLock != null) return drawnLock;
    Bitmap b = Bitmap.createBitmap(66, 66, Bitmap.Config.ARGB_8888);
    Canvas c = new Canvas(b);
    Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
    p.setColor(0xff8e968c);
    p.setStyle(Paint.Style.STROKE);
    p.setStrokeWidth(7f);
    c.drawArc(new RectF(20f, 8f, 46f, 38f), 180f, 180f, false, p);
    c.drawLine(20f, 23f, 20f, 32f, p);
    c.drawLine(46f, 23f, 46f, 32f, p);
    p.setStyle(Paint.Style.FILL);
    c.drawRoundRect(new RectF(13f, 30f, 53f, 60f), 6f, 6f, p);
    p.setColor(0xff3a423b);
    c.drawCircle(33f, 42f, 4.5f, p);
    c.drawRect(31.5f, 43f, 34.5f, 52f, p);
    drawnLock = b;
    return b;
  }

  // ---- the disc's file ------------------------------------------------------------------------------------------

  private static File child(File dir, String name) {
    if (dir == null) return null;
    File[] all = dir.listFiles();
    if (all == null) return null;
    for (File f : all) if (f.getName().equalsIgnoreCase(name)) return f;
    return null;
  }

  private static byte[] readAll(File f) throws IOException {
    long size = f.length();
    if (size <= 0 || size > (8 << 20)) throw new IOException("size " + size);
    byte[] d = new byte[(int) size];
    InputStream in = new FileInputStream(f);  // (Android 4.1: no try-with-resources)
    try {
      int at = 0;
      while (at < d.length) {
        int n = in.read(d, at, d.length - at);
        if (n < 0) throw new IOException("short");
        at += n;
      }
    } finally {
      in.close();
    }
    return d;
  }

  static int be32(byte[] d, int o) {
    return (d[o] & 0xff) << 24 | (d[o + 1] & 0xff) << 16 | (d[o + 2] & 0xff) << 8 | (d[o + 3] & 0xff);
  }

  static int be16(byte[] d, int o) { return (d[o] & 0xff) << 8 | (d[o + 1] & 0xff); }

  /** ss_item.dat's chalices {blue, red}, null when the file is not laid out so. */
  static Bitmap[] read(byte[] d) {
    int[][] both = pixels(d);
    if (both == null) return null;
    Bitmap blue = Bitmap.createBitmap(both[0], 0, 66, 66, 48, Bitmap.Config.ARGB_8888);
    Bitmap red = Bitmap.createBitmap(both[1], 0, 66, 66, 48, Bitmap.Config.ARGB_8888);
    return new Bitmap[] {blue, red};
  }

  /** The two pictures' ARGB pixels (66 x 48 each), null when the file is not laid out so. Bounds are checked by Java's
   *  own array checks (an odd file throws, the caller draws the chalice itself). */
  static int[][] pixels(byte[] d) {
    if (d.length < 24) return null;
    int entries = be32(d, 0);
    if (entries < 2 || entries > 1000) return null;
    int base = be32(d, 16 + 4);
    if (base <= 0 || base + 0x1C > d.length || be32(d, base) != 0xB) return null;
    int ids = base + be32(d, base + 4), tpls = base + be32(d, base + 0x18);
    int count = be32(d, ids);
    if (count <= 0 || count > 4096) return null;
    for (int i = 0; i < count; i++) {
      if ((be16(d, ids + 4 + i * 8) & 0xff) != TEXTURE) continue;
      int tpl = tpls + be32(d, tpls + 4 + i * 4);
      int[] blue = image(d, tpl, BLUE), red = image(d, tpl, RED);
      return blue != null && red != null ? new int[][] {blue, red} : null;
    }
    return null;
  }

  /** Picture `index` of the TPL at `base` as ARGB, if it is a 66 x 48 C8 one with an RGB5A3, RGB565 or IA8 palette. */
  static int[] image(byte[] d, int base, int index) {
    if (be32(d, base) != 0x0020AF30 || index >= be32(d, base + 4)) return null;
    int table = base + be32(d, base + 8);
    int th = be32(d, table + index * 8), ch = be32(d, table + index * 8 + 4);
    if (th == 0 || ch == 0) return null;
    int t = base + th;
    int h = be16(d, t), w = be16(d, t + 2), fmt = be32(d, t + 4), data = base + be32(d, t + 8);
    if (w != 66 || h != 48 || fmt != 9) return null;
    int c = base + ch;
    int num = be16(d, c), pfmt = be32(d, c + 4), pdata = base + be32(d, c + 8);
    int[] palette = new int[256];
    for (int k = 0; k < Math.min(num, 256); k++) palette[k] = colour(be16(d, pdata + 2 * k), pfmt);
    int[] out = new int[w * h];
    int p = data;
    for (int ty = 0; ty < (h + 3) / 4; ty++) {
      for (int tx = 0; tx < (w + 7) / 8; tx++) {
        for (int k = 0; k < 32; k++) {
          int x = tx * 8 + (k & 7), y = ty * 4 + (k >> 3);
          int v = d[p + k] & 0xff;
          if (x < w && y < h) out[y * w + x] = v < num ? palette[v] : 0;
        }
        p += 32;
      }
    }
    return out;
  }

  /** A palette entry as ARGB: 0 IA8, 1 RGB565, 2 RGB5A3 (title_images.py). */
  static int colour(int v, int format) {
    if (format == 0) {
      int i = v & 0xff;
      return (v >> 8) << 24 | i << 16 | i << 8 | i;
    }
    if (format == 1) {
      int r = ((v >> 11) & 31) * 255 / 31, g = ((v >> 5) & 63) * 255 / 63, b = (v & 31) * 255 / 31;
      return 0xff000000 | r << 16 | g << 8 | b;
    }
    if ((v & 0x8000) != 0) {
      int r = ((v >> 10) & 31) * 255 / 31, g = ((v >> 5) & 31) * 255 / 31, b = (v & 31) * 255 / 31;
      return 0xff000000 | r << 16 | g << 8 | b;
    }
    int a = ((v >> 12) & 7) * 255 / 7, r = ((v >> 8) & 15) * 17, g = ((v >> 4) & 15) * 17, b = (v & 15) * 17;
    return a << 24 | r << 16 | g << 8 | b;
  }

  // ---- the drawn chalice (no disc) --------------------------------------------------------------------------------

  /** A gold two-handled cup with a stone of `stone`'s colour, 66 x 48 as the disc's. */
  static Bitmap drawn(int stone) {
    Bitmap b = Bitmap.createBitmap(66, 48, Bitmap.Config.ARGB_8888);
    Canvas c = new Canvas(b);
    Paint gold = new Paint(Paint.ANTI_ALIAS_FLAG);
    gold.setShader(new LinearGradient(18f, 0f, 48f, 0f, new int[] {0xff8a6420, 0xfff2d58a, 0xffb8862e},
        null, Shader.TileMode.CLAMP));
    Path cup = new Path();
    cup.moveTo(19f, 4f);
    cup.lineTo(47f, 4f);
    cup.cubicTo(47f, 20f, 41f, 27f, 35f, 29f);
    cup.lineTo(35f, 36f);
    cup.lineTo(42f, 42f);
    cup.lineTo(42f, 45f);
    cup.lineTo(24f, 45f);
    cup.lineTo(24f, 42f);
    cup.lineTo(31f, 36f);
    cup.lineTo(31f, 29f);
    cup.cubicTo(25f, 27f, 19f, 20f, 19f, 4f);
    cup.close();
    c.drawPath(cup, gold);
    Paint handle = new Paint(Paint.ANTI_ALIAS_FLAG);
    handle.setStyle(Paint.Style.STROKE);
    handle.setStrokeWidth(3.2f);
    handle.setColor(0xffc99a3c);
    c.drawArc(new RectF(9f, 7f, 24f, 22f), 90f, 180f, false, handle);
    c.drawArc(new RectF(42f, 7f, 57f, 22f), 270f, 180f, false, handle);
    Paint rim = new Paint(Paint.ANTI_ALIAS_FLAG);
    rim.setColor(0xfff7e3a8);
    c.drawRect(18f, 3f, 48f, 6f, rim);
    Paint gem = new Paint(Paint.ANTI_ALIAS_FLAG);
    gem.setColor(stone);
    c.drawCircle(33f, 15f, 5.2f, gem);
    gem.setColor(0xccffffff);
    c.drawCircle(31.5f, 13.5f, 1.6f, gem);
    return b;
  }

  private AchievementIcon() {}
}
