package com.ast.re4decomp;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.app.Application;
import android.content.res.Configuration;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.TextView;
import java.io.File;
import java.io.FileOutputStream;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;
import java.nio.ByteBuffer;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.TimeUnit;
import org.junit.After;
import org.junit.Assume;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.GraphicsMode;
import org.robolectric.shadows.ShadowLooper;

/**
 * (1.3.0) The own achievements on the app's side: the core's file read and joined (Import Player Data), the chalice
 * read from a file laid out as the disc's ss_item.dat (made here: no game data), the overlay rolling in, standing and
 * rolling out, when it may show, the menu's section, list page and cheat-page line. Pictures for the project owner only
 * with RE4_ACHV_SHOTS ("base|lang|id|out" separated by ";": a game picture at the screen's size, the language, the
 * achievement, the PNG) and RE4_ACHV_MENU_SHOTS (a folder); RE4_ACHV_DISC names the player's own ss_item.dat for the
 * disc's chalice in them (read only into memory, as the app does). 1.3.2: the ten weapons' ones (30 in all), the group
 * "Weapons" two to a row (CoreMenuLayoutTest.achievementsWeaponsInTwoColumns: every language, the D-pad), its pictures
 * with RE4_ACHV_WEAPON_SHOTS (a folder).
 */
@RunWith(org.robolectric.RobolectricTestRunner.class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = 33, application = Application.class, shadows = CoreMenuLayoutTest.Bridge.class,
    qualifiers = "w960dp-h540dp-land-mdpi")
public class AchievementsTest {
  // (dates in December 2026)
  static final String SAMPLE = "{\"format\":1,\"unlocked\":[[1,1796500000],[2,1796600000],[5,1796700000],[9,1796800000],"
      + "[31,1796850000],[16,1796900000],[19,1797000000]],\"pending\":[],\"counters\":{\"kills\":100,\"heads\":37,\"knife\":12,"
      + "\"suplex\":4,\"treasures\":30,\"spent\":213450,\"medals\":9},\"paused\":0,\"marked\":0}";

  @Before public void clean() {
    TestLooper.stopAnimations("left running before " + getClass().getSimpleName());
    CoreMenuLayoutTest.Bridge.achievementsJson = null;
    CoreMenuLayoutTest.Bridge.achievementsPoll = 0;
    CoreMenuLayoutTest.Bridge.achievementsLastOp = -1;
    AchievementIcon.use(null, null);
  }

  @After public void after() {
    CoreMenuLayoutTest.Bridge.achievementsJson = null;
    CoreMenuLayoutTest.Bridge.achievementsPoll = 0;
    AchievementIcon.use(null, null);
  }

  // --- the file ----------------------------------------------------------------------------------------------------

  @Test public void readsTheCoresState() {
    Achievements.State s = Achievements.parse(SAMPLE);
    assertNotNull(s);
    assertEquals(7, s.unlocked());
    assertEquals(19, s.last());
    assertEquals(1796700000L, s.when[5]);
    assertEquals(0L, s.when[3]);
    assertEquals(37L, s.counter("heads"));
    assertFalse(s.paused);
    assertFalse(s.marked);
    Achievements.Def heads = Achievements.def(10), spent = Achievements.def(17), kills = Achievements.def(9);
    assertEquals("37 / 50", Achievements.progress(heads, s, Locale.US));
    assertEquals("213,450 / 500,000", Achievements.progress(spent, s, Locale.US));
    assertEquals("213.450 / 500.000", Achievements.progress(spent, s, Locale.GERMANY));
    assertEquals(0.74f, Achievements.fraction(heads, s), 1e-4f);
    assertEquals(1f, Achievements.fraction(kills, s), 0f);
    assertEquals("", Achievements.progress(Achievements.def(1), s, Locale.US));
    Achievements.State flags = Achievements.parse("{\"format\":1,\"unlocked\":[],\"counters\":{},\"paused\":1,\"marked\":1}");
    assertTrue(flags.paused);
    assertTrue(flags.marked);
    assertEquals(0, flags.last());
    // not the file: another format, no text, a broken one
    assertNull(Achievements.parse("{\"format\":2,\"unlocked\":[]}"));
    assertNull(Achievements.parse(null));
    assertNull(Achievements.parse("hello"));
    // numbers outside 1..31 and the retired 13 are left out
    Achievements.State more = Achievements.parse(
        "{\"format\":1,\"unlocked\":[[0,5],[32,5],[13,6],[3,7],[27,9]],\"counters\":{\"w_handcannon\":12}}");
    assertEquals(2, more.unlocked());
    assertEquals(9L, more.when[27]);
    assertEquals(12L, more.counter("w_handcannon"));
    assertEquals(0L, more.counter("w_tmp"));
  }

  @Test public void theThirtyAreAsDecided() {
    assertEquals(30, Achievements.ALL.length);
    assertEquals(30, Achievements.COUNT);
    assertEquals(31, Achievements.MAX_ID);
    int secret = 0, hard = 0;
    int[] groups = new int[Achievements.GROUP_NAMES.length];
    for (int i = 0; i < Achievements.ALL.length; i++) {
      Achievements.Def d = Achievements.ALL[i];
      // in the order of their numbers, "Limited Healing" (31) in the retired 13's place
      assertEquals(i == 12 ? 31 : i + 1, d.id);
      assertSame(d, Achievements.def(d.id));
      if (d.secret) secret++;
      if (d.hard) hard++;
      groups[d.group]++;
    }
    assertEquals(3, secret);
    assertEquals(5, hard);
    assertEquals(4, groups[Achievements.PROGRESS]);
    assertEquals(4, groups[Achievements.BOSSES]);
    assertEquals(6, groups[Achievements.SKILL]);
    assertEquals(3, groups[Achievements.COLLECTING]);
    assertEquals(3, groups[Achievements.SPECIAL]);
    // 1.3.2 (the project owner, 12.12.2026): the ten weapons, 50 each, each its own counter (the core's names,
    // runtime/achievements_state.h), the Handcannon's red
    assertEquals(10, groups[Achievements.WEAPONS]);
    String[] counters = {"w_handgun", "w_punisher", "w_red9", "w_blacktail", "w_matilda", "w_killer7", "w_handcannon",
        "w_shotgun", "w_rifle", "w_tmp"};
    for (int k = 0; k < 10; k++) {
      Achievements.Def d = Achievements.def(21 + k);
      assertEquals(Achievements.WEAPONS, d.group);
      assertEquals(counters[k], d.counter);
      assertEquals(50, d.goal);
      assertFalse(d.secret);
      assertEquals(d.id == 27, d.hard);
      assertEquals(counters[k], Achievements.COUNTERS[7 + k]);
    }
    assertEquals(17, Achievements.COUNTERS.length);
  }

  // (15.12.2026, the project owner through the coordinator: "steady hands nimm raus stattdessen") "Limited Healing" (31)
  // in "Steady Hands"' (13) place: red, not secret, no counter; an old unlock of 13 is ignored everywhere
  @Test public void limitedHealingTakesSteadyHandsPlace() {
    assertNull(Achievements.def(13));
    assertNull(Achievements.def(32));
    Achievements.Def d = Achievements.def(31);
    assertEquals(Achievements.SKILL, d.group);
    assertTrue(d.hard);
    assertFalse(d.secret);
    assertNull(d.counter);
    assertEquals(0, d.goal);
    assertEquals(R.string.ingame_achv_31, d.name);
    assertEquals(R.string.ingame_achv_31_text, d.text);
    assertEquals(12, Achievements.ALL[11].id);
    assertEquals(31, Achievements.ALL[12].id);
    assertEquals(14, Achievements.ALL[13].id);
    // an old file (the core's, or a ZIP of "Export Player Data") with 13 unlocked
    String old = "{\"format\":1,\"unlocked\":[[12,50],[13,60],[14,70]],\"pending\":[13],\"counters\":{\"kills\":5}}";
    Achievements.State s = Achievements.parse(old);
    assertEquals(2, s.unlocked());
    assertEquals(0L, s.when[13]);
    assertEquals(14, s.last());
    String text = Achievements.toJson(s);
    assertFalse(text, text.contains("[13,"));
    assertTrue(text, text.startsWith("{\"format\":1,\"unlocked\":[[12,50],[14,70]],"));
    // an import of that ZIP takes nothing away, adds no 13
    String joined = Achievements.merge("{\"format\":1,\"unlocked\":[[31,80]],\"counters\":{}}", old);
    assertFalse(joined, joined.contains("[13,"));
    Achievements.State j = Achievements.parse(joined);
    assertEquals(3, j.unlocked());
    assertEquals(80L, j.when[31]);
    assertTrue(Achievements.isFile(old.getBytes(java.nio.charset.StandardCharsets.UTF_8)));
    // all 30 unlocked: 30 / 30
    StringBuilder all = new StringBuilder("{\"format\":1,\"unlocked\":[");
    for (int id = 1; id <= 31; id++) all.append(id == 1 ? "" : ",").append('[').append(id).append(",5]");
    Achievements.State full = Achievements.parse(all.append("],\"counters\":{}}").toString());
    assertEquals(30, full.unlocked());
    assertEquals(31, full.last());
  }

  @Test public void anImportTakesNothingAway() {
    String here = "{\"format\":1,\"unlocked\":[[1,200],[9,300]],\"counters\":{\"kills\":120,\"heads\":10}}";
    String zip = "{\"format\":1,\"unlocked\":[[1,100],[4,400]],\"counters\":{\"kills\":80,\"heads\":40,\"spent\":7,"
        + "\"w_rifle\":33}}";
    Achievements.State joined = Achievements.parse(Achievements.merge(here, zip));
    assertEquals(3, joined.unlocked());
    assertEquals(100L, joined.when[1]);   // the earlier date
    assertEquals(300L, joined.when[9]);
    assertEquals(400L, joined.when[4]);
    assertEquals(120L, joined.counter("kills"));  // each counter the larger
    assertEquals(40L, joined.counter("heads"));
    assertEquals(7L, joined.counter("spent"));
    assertEquals(33L, joined.counter("w_rifle"));
    // nothing here yet (no core, no file): the ZIP's
    assertEquals(2, Achievements.parse(Achievements.merge(null, zip)).unlocked());
    // not the file
    assertNull(Achievements.merge(here, "{\"something\":1}"));
    assertTrue(Achievements.isFile(zip.getBytes(java.nio.charset.StandardCharsets.UTF_8)));
    assertFalse(Achievements.isFile("{\"cubeevil4_settings\":1}".getBytes(java.nio.charset.StandardCharsets.UTF_8)));
    // the file's text as the core writes it (nothing waits to be shown)
    String text = Achievements.toJson(joined);
    assertTrue(text, text.startsWith("{\"format\":1,\"unlocked\":[[1,100],[4,400],[9,300]],\"pending\":[],"));
    assertTrue(text, text.contains("\"counters\":{\"kills\":120,\"heads\":40,\"knife\":0,\"suplex\":0,\"treasures\":0,"
        + "\"spent\":7,\"medals\":0,\"w_handgun\":0,\"w_punisher\":0,\"w_red9\":0,\"w_blacktail\":0,\"w_matilda\":0,"
        + "\"w_killer7\":0,\"w_handcannon\":0,\"w_shotgun\":0,\"w_rifle\":33,\"w_tmp\":0}}"));
  }

  // --- the chalice -------------------------------------------------------------------------------------------------

  /** A file laid out as ss_item.dat (archive entry 1, the id textures, texture 110 with 26 pictures): pictures 24 and
   *  25 66 x 48 C8 with an RGB5A3 palette, all colour 1 (blue resp. red) but the top left pixel (0, clear). */
  static byte[] fakeItemFile() {
    ByteBuffer b = ByteBuffer.allocate(0x2000);
    int base = 0x40, ids = base + 0x20, tpls = base + 0x40, tpl = base + 0x50;
    b.putInt(0, 2);
    b.putInt(16, 0x30);
    b.putInt(20, base);
    b.putInt(base, 0xB);
    b.putInt(base + 4, ids - base);
    b.putInt(base + 0x18, tpls - base);
    b.putInt(ids, 1);
    b.putShort(ids + 4, (short) AchievementIcon.TEXTURE);
    b.putInt(tpls + 4, tpl - tpls);
    b.putInt(tpl, 0x0020AF30);
    b.putInt(tpl + 4, 26);
    b.putInt(tpl + 8, 0x0C);
    int[] colours = {0x801F, 0xFC00};  // blue, red (RGB5A3, opaque)
    for (int k = 0; k < 2; k++) {
      int index = k == 0 ? AchievementIcon.BLUE : AchievementIcon.RED;
      int th = 0x100 + k * 0x20, ch = th + 0x10, pal = 0x140 + k * 0x10, data = 0x200 + k * 0xE00;
      b.putInt(tpl + 0x0C + index * 8, th);
      b.putInt(tpl + 0x0C + index * 8 + 4, ch);
      b.putShort(tpl + th, (short) 48);
      b.putShort(tpl + th + 2, (short) 66);
      b.putInt(tpl + th + 4, 9);
      b.putInt(tpl + th + 8, data);
      b.putShort(tpl + ch, (short) 2);
      b.putInt(tpl + ch + 4, 2);
      b.putInt(tpl + ch + 8, pal);
      b.putShort(tpl + pal, (short) 0);
      b.putShort(tpl + pal + 2, (short) colours[k]);
      for (int i = 0; i < 9 * 12 * 32; i++) b.put(tpl + data + i, (byte) (i == 0 ? 0 : 1));
    }
    return b.array();
  }

  @Test public void readsTheChaliceFromTheItemFile() {
    byte[] file = fakeItemFile();
    int[][] both = AchievementIcon.pixels(file);
    assertNotNull(both);
    assertEquals(66 * 48, both[0].length);
    assertEquals(0, both[0][0]);                      // index 0: clear
    assertEquals(0xff0000ff, both[0][1]);             // blue
    assertEquals(0xff0000ff, both[0][65 + 47 * 66]);  // the last pixel (the tiles' order)
    assertEquals(0xffff0000, both[1][1]);             // red
    Bitmap[] bitmaps = AchievementIcon.read(file);
    assertEquals(66, bitmaps[0].getWidth());
    assertEquals(48, bitmaps[0].getHeight());
    // another layout: none (the drawn chalice instead)
    byte[] broken = file.clone();
    broken[0x40 + 3] = 0x7;
    assertNull(AchievementIcon.pixels(broken));
    assertNull(AchievementIcon.pixels(new byte[8]));
    assertFalse(AchievementIcon.fromDisc());
    assertEquals(66, AchievementIcon.chalice(true).getWidth());
    AchievementIcon.use(bitmaps[0], bitmaps[1]);
    assertTrue(AchievementIcon.fromDisc());
    assertTrue(AchievementIcon.chalice(false) == bitmaps[0]);
    assertTrue(AchievementIcon.chalice(true) == bitmaps[1]);
  }

  @Test public void readsTheChaliceFromTheDataFolder() throws Exception {
    File root = Files.createTempDirectory("achv").toFile();
    File ss = new File(root, "disc1/files/SS/Eng");
    assertTrue(ss.mkdirs());
    Files.write(new File(ss, "SS_ITEM.DAT").toPath(), fakeItemFile());
    java.lang.reflect.Field prepared = AchievementIcon.class.getDeclaredField("prepared");
    prepared.setAccessible(true);
    prepared.setBoolean(null, false);
    AchievementIcon.prepare(root);
    assertTrue(AchievementIcon.fromDisc());
    assertEquals(0xff0000ff, AchievementIcon.chalice(false).getPixel(1, 0));
  }

  // --- the overlay -------------------------------------------------------------------------------------------------

  @Test public void rollsInStaysAndRollsOut() {
    try (var controller = Robolectric.buildActivity(Activity.class).setup()) {
      Activity activity = controller.get();
      FrameLayout root = new FrameLayout(activity);
      AchievementOverlay overlay = new AchievementOverlay(activity);
      root.addView(overlay, new FrameLayout.LayoutParams(1, 1, Gravity.TOP | Gravity.LEFT));
      activity.setContentView(root);
      final int[] done = {0};
      assertFalse(overlay.busy());
      overlay.show(9, 0f, 0f, 1920f, 1080f, Locale.ENGLISH, () -> done[0]++);
      assertTrue(overlay.busy());
      assertEquals(View.VISIBLE, overlay.getVisibility());
      assertEquals(1296, overlay.getLayoutParams().width);   // 1.2 x the picture's height
      assertEquals(162, overlay.getLayoutParams().height);   // 0.15 x
      assertEquals(312f, overlay.getTranslationX(), 0.5f);  // the middle
      assertTrue(overlay.getTranslationY() < 0f);            // above the picture
      assertEquals("Achievement unlocked: Hunting Season. Defeat 100 enemies", overlay.getContentDescription().toString());
      ShadowLooper.idleMainLooper(AchievementOverlay.IN_MS + 50, TimeUnit.MILLISECONDS);
      assertEquals(1080 * AchievementOverlay.TOP, overlay.getTranslationY(), 1f);
      ShadowLooper.idleMainLooper(AchievementOverlay.STAY_MS - 200, TimeUnit.MILLISECONDS);
      assertEquals(1080 * AchievementOverlay.TOP, overlay.getTranslationY(), 1f);  // still standing after 8 s
      assertTrue(overlay.busy());
      assertEquals(0, done[0]);
      ShadowLooper.idleMainLooper(200 + AchievementOverlay.OUT_MS + 100, TimeUnit.MILLISECONDS);
      assertFalse(overlay.busy());
      assertEquals(View.GONE, overlay.getVisibility());
      assertEquals(1, done[0]);
      // a narrow picture (4:3 bars): no wider than the picture
      overlay.show(4, 240f, 0f, 1440f, 1080f, Locale.ENGLISH, null);
      assertEquals(1296, overlay.getLayoutParams().width);
      overlay.show(4, 0f, 0f, 1000f, 1080f, Locale.ENGLISH, null);
      assertEquals(1000, overlay.getLayoutParams().width);
      overlay.reset();
      assertFalse(overlay.busy());
      assertEquals(View.GONE, overlay.getVisibility());
    }
  }

  @Test public void waitsForPlay() {
    assertTrue(CoreActivity.achievementMayShow(true, true, false, false, false));
    assertFalse(CoreActivity.achievementMayShow(false, true, false, false, false));  // a cutscene, a sub screen ...
    assertFalse(CoreActivity.achievementMayShow(true, false, false, false, false));  // the app in the background
    assertFalse(CoreActivity.achievementMayShow(true, true, true, false, false));    // the app menu open
    assertFalse(CoreActivity.achievementMayShow(true, true, false, true, false));    // recording mode
    assertFalse(CoreActivity.achievementMayShow(true, true, false, false, true));    // photo mode
  }

  // --- the menu ----------------------------------------------------------------------------------------------------

  static CoreMenu menu(Activity activity) {
    CoreMenu.Host host = (CoreMenu.Host) Proxy.newProxyInstance(CoreMenu.Host.class.getClassLoader(),
        new Class<?>[] {CoreMenu.Host.class},
        (proxy, method, args) -> method.getName().equals("recordingMode") ? (Object) false
            : method.getReturnType() == boolean.class ? Boolean.TRUE
            : method.getReturnType() == float.class ? (Object) 1f : method.getReturnType() == int.class ? (Object) 0
            : method.getReturnType() == double.class ? (Object) 60.0 : null);
    return new CoreMenu(activity, host, false, 1920, 1080);
  }

  static void show(CoreMenu menu, int page) throws Exception {
    Method show = CoreMenu.class.getDeclaredMethod("showPage", int.class, boolean.class);
    show.setAccessible(true);
    show.invoke(menu, page, false);
  }

  static ViewGroup body(CoreMenu menu) throws Exception {
    Field f = CoreMenu.class.getDeclaredField("body");
    f.setAccessible(true);
    return (ViewGroup) f.get(menu);
  }

  static void texts(View v, List<String> out) {
    if (v instanceof TextView && v.getVisibility() == View.VISIBLE) out.add(((TextView) v).getText().toString());
    if (v instanceof ViewGroup) {
      ViewGroup g = (ViewGroup) v;
      for (int i = 0; i < g.getChildCount(); i++) texts(g.getChildAt(i), out);
    }
  }

  static int count(View v, Class<?> type) {
    int n = type.isInstance(v) ? 1 : 0;
    if (v instanceof ViewGroup) {
      ViewGroup g = (ViewGroup) v;
      for (int i = 0; i < g.getChildCount(); i++) n += count(g.getChildAt(i), type);
    }
    return n;
  }

  @Test public void theMenusSectionListAndCheatLine() throws Exception {
    CoreMenuLayoutTest.Bridge.achievementsJson = SAMPLE;
    try (var controller = Robolectric.buildActivity(Activity.class).create()) {
      Activity activity = controller.get();
      CoreMenu menu = menu(activity);
      show(menu, 0);
      List<String> home = new ArrayList<>();
      texts(body(menu), home);
      int achievements = home.indexOf("ACHIEVEMENTS"), instant = home.indexOf("INSTANT SAVE"),
          profile = home.indexOf("PERFORMANCE PROFILE");
      assertTrue(home.toString(), instant >= 0 && achievements > instant && profile > achievements);
      assertEquals(1, count(body(menu), AchievementViews.Entry.class));
      boolean line = false;
      for (String t : home) line |= t.contains("7 / 30 unlocked") && t.contains("Last: Puppy Love");
      assertTrue(home.toString(), line);
      // the list page: 30 rows, the secret ones locked as "???" (19 is unlocked: its name); the weapons' group last, its
      // ten on the way at 0 / 50
      show(menu, 8);
      List<String> list = new ArrayList<>();
      texts(body(menu), list);
      assertTrue(list.contains("PROGRESS") && list.contains("SPECIAL") && list.contains("WEAPONS"));
      assertTrue(list.indexOf("WEAPONS") > list.indexOf("SPECIAL"));
      assertTrue(list.contains("Standard Issue") && list.contains("Spray and Pray") && list.contains("Big Bang"));
      assertTrue(list.contains("Defeat 50 enemies with the Handcannon"));
      assertEquals(list.toString(), 10, java.util.Collections.frequency(list, "0 / 50"));
      assertTrue(list.contains("Puppy Love"));
      assertFalse(list.contains("Pest Control"));
      assertEquals(2, java.util.Collections.frequency(list, "???"));
      assertTrue(list.contains("37 / 50"));
      assertTrue(list.contains("Bigger Boat"));
      assertFalse(list.toString(), list.contains("Cheats on – achievements paused"));
      // the cheat page: the line only while a game-changing cheat is on (the core's bit 2) or the game is marked (4)
      show(menu, 5);
      List<String> cheats = new ArrayList<>();
      texts(body(menu), cheats);
      assertFalse(cheats.contains("Cheats on – achievements paused"));
      CoreMenuLayoutTest.Bridge.achievementsPoll = 2;
      show(menu, 5);
      cheats.clear();
      texts(body(menu), cheats);
      assertEquals("Cheats on – achievements paused", cheats.get(0));
      CoreMenuLayoutTest.Bridge.achievementsPoll = 4 | 2;
      show(menu, 5);
      cheats.clear();
      texts(body(menu), cheats);
      assertTrue(cheats.get(0), cheats.get(0).startsWith("This game is marked"));
    }
  }

  @Test public void withoutTheCoreNoneUnlocked() throws Exception {
    try (var controller = Robolectric.buildActivity(Activity.class).create()) {
      CoreMenu menu = menu(controller.get());
      show(menu, 8);
      List<String> list = new ArrayList<>();
      texts(body(menu), list);
      assertTrue(list.toString(), list.contains("0 / 30 unlocked"));
      assertEquals(3, java.util.Collections.frequency(list, "???"));
    }
  }

  // --- pictures (only with the environment variables) --------------------------------------------------------------

  private static void discChalice() throws Exception {
    String disc = System.getenv("RE4_ACHV_DISC");
    if (disc == null || disc.isEmpty()) return;
    Bitmap[] both = AchievementIcon.read(Files.readAllBytes(new File(disc).toPath()));
    assertNotNull("the chalices in " + disc, both);
    AchievementIcon.use(both[0], both[1]);
  }

  private static void save(Bitmap picture, File file) throws Exception {
    file.getParentFile().mkdirs();
    try (FileOutputStream o = new FileOutputStream(file)) {
      picture.compress(Bitmap.CompressFormat.PNG, 100, o);
    }
  }

  @Test public void overlayAsPictures() throws Exception {
    String list = System.getenv("RE4_ACHV_SHOTS");
    Assume.assumeTrue(list != null && !list.isEmpty());
    discChalice();
    for (String one : list.split(";")) {
      String[] f = one.split("\\|");  // base | lang | id | out
      RuntimeEnvironment.setQualifiers((f[1].equals("en") ? "" : f[1] + "-") + "w960dp-h540dp-land-xhdpi");
      Bitmap game = BitmapFactory.decodeFile(f[0]);
      final int w = game.getWidth(), h = game.getHeight();
      try (var controller = Robolectric.buildActivity(Activity.class).create()) {
        Activity activity = controller.get();
        Locale locale = Locale.forLanguageTag(f[1]);
        FrameLayout root = new FrameLayout(activity);
        root.setLayoutDirection(View.LAYOUT_DIRECTION_LTR);
        AchievementOverlay overlay = new AchievementOverlay(activity);
        root.addView(overlay, new FrameLayout.LayoutParams(1, 1, Gravity.TOP | Gravity.LEFT));
        overlay.show(Integer.parseInt(f[2]), 0f, 0f, w, h, locale, null);
        overlay.standStill(0f, h);
        root.measure(View.MeasureSpec.makeMeasureSpec(w, View.MeasureSpec.EXACTLY),
            View.MeasureSpec.makeMeasureSpec(h, View.MeasureSpec.EXACTLY));
        root.layout(0, 0, w, h);
        Bitmap picture = game.copy(Bitmap.Config.ARGB_8888, true);
        root.draw(new Canvas(picture));
        save(picture, new File(f[3]));
        overlay.reset();
      }
    }
  }

  @Test public void menuAsPictures() throws Exception {
    String folder = System.getenv("RE4_ACHV_MENU_SHOTS");
    Assume.assumeTrue(folder != null && !folder.isEmpty());
    discChalice();
    String only = System.getenv("RE4_ACHV_MENU_LANGUAGES");
    String[] languages = only != null && !only.isEmpty() ? only.split(",") : new String[] {"en", "de", "ar"};
    CoreMenuLayoutTest.Bridge.achievementsJson = SAMPLE;
    for (String language : languages) {
      try (var controller = Robolectric.buildActivity(Activity.class).create()) {
        Activity activity = controller.get();
        Configuration config = new Configuration(activity.getResources().getConfiguration());
        config.setLocale(Locale.forLanguageTag(language));
        activity.getResources().updateConfiguration(config, activity.getResources().getDisplayMetrics());
        CoreMenuLayoutTest.setVersion(activity, "1.3.0");
        Locale.setDefault(Locale.forLanguageTag(language));
        CoreMenu menu = menu(activity);
        Field rootField = CoreMenu.class.getDeclaredField("root");
        rootField.setAccessible(true);
        ((View) rootField.get(menu)).setLayoutDirection(config.getLayoutDirection());
        ViewGroup body = body(menu);
        CoreMenuLayoutTest.Bridge.achievementsPoll = 0;
        show(menu, 0);
        picture(body, 900, new File(folder, language + "-main-page.png"), 0);
        show(menu, 8);
        picture(body, 900, new File(folder, language + "-list-page.png"), 0);
        CoreMenuLayoutTest.Bridge.achievementsPoll = 2;
        show(menu, 5);
        picture(body, 900, new File(folder, language + "-cheats-paused.png"), 420);
      } finally {
        Locale.setDefault(Locale.US);
      }
    }
  }

  /** The achievements page's head in the whole menu window (RE4_ACHV_HEADER_SHOTS, a folder; the project owner,
   *  11.12.2026: the three buttons in one row): the window as CoreMenu.resizeWindow makes it (96 % x 94 % of the screen,
   *  at most 1000 x 650 dp) on a 16:9 screen (1920 x 1080 at 2.5: 768 x 432 dp) and a Native 20:9 one (2400 x 1080 at
   *  2.625: 914 x 411 dp), drawn at xhdpi; German, English, Russian, Arabic. */
  @Test public void pageHeaderAsPictures() throws Exception {
    String folder = System.getenv("RE4_ACHV_HEADER_SHOTS");
    Assume.assumeTrue(folder != null && !folder.isEmpty());
    discChalice();
    CoreMenuLayoutTest.Bridge.achievementsJson = SAMPLE;
    RuntimeEnvironment.setQualifiers("+xhdpi");
    String[][] screens = {{"16x9", "737", "406"}, {"native-20x9", "878", "387"}};
    for (String language : new String[] {"de", "en", "ru", "ar"}) for (String[] screen : screens) {
      try (var controller = Robolectric.buildActivity(Activity.class).create()) {
        Activity activity = controller.get();
        Configuration config = new Configuration(activity.getResources().getConfiguration());
        config.setLocale(Locale.forLanguageTag(language));
        activity.getResources().updateConfiguration(config, activity.getResources().getDisplayMetrics());
        CoreMenuLayoutTest.setVersion(activity, "1.3.0");
        Locale.setDefault(Locale.forLanguageTag(language));
        CoreMenu menu = menu(activity);
        Field rootField = CoreMenu.class.getDeclaredField("root");
        rootField.setAccessible(true);
        View root = (View) rootField.get(menu);
        root.setLayoutDirection(config.getLayoutDirection());
        show(menu, 8);
        float density = activity.getResources().getDisplayMetrics().density;
        int w = Math.round(Integer.parseInt(screen[1]) * density), h = Math.round(Integer.parseInt(screen[2]) * density);
        CoreMenuLayoutTest.measure(root, w, h);
        Bitmap picture = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888);
        Canvas canvas = new Canvas(picture);
        canvas.drawColor(0xff191f1c);
        root.draw(canvas);
        save(picture, new File(folder, "achievements-head-" + language + "-" + screen[0] + ".png"));
      } finally {
        Locale.setDefault(Locale.US);
      }
    }
  }

  // (1.3.2, pictures for the project owner) the weapons' group: some unlocked, the others on the way
  static final String WEAPON_SAMPLE = "{\"format\":1,\"unlocked\":[[1,1796500000],[2,1796600000],[5,1796700000],"
      + "[9,1796800000],[31,1796850000],[16,1796900000],[19,1797000000],[21,1797100000],[27,1797105000],[28,1797110000]],"
      + "\"pending\":[],"
      + "\"counters\":{\"kills\":212,\"heads\":37,\"knife\":12,\"suplex\":4,\"treasures\":30,\"spent\":213450,\"medals\":9,"
      + "\"w_handgun\":50,\"w_punisher\":12,\"w_red9\":31,\"w_blacktail\":0,\"w_matilda\":0,\"w_killer7\":7,"
      + "\"w_handcannon\":50,\"w_shotgun\":50,\"w_rifle\":26,\"w_tmp\":44},\"paused\":0,\"marked\":0}";

  @Test public void weaponsAsPictures() throws Exception {
    String folder = System.getenv("RE4_ACHV_WEAPON_SHOTS");
    Assume.assumeTrue(folder != null && !folder.isEmpty());
    discChalice();
    CoreMenuLayoutTest.Bridge.achievementsJson = WEAPON_SAMPLE;
    String only = System.getenv("RE4_ACHV_MENU_LANGUAGES");
    String[] languages = only != null && !only.isEmpty() ? only.split(",") : new String[] {"de", "en"};
    for (String language : languages) {
      try (var controller = Robolectric.buildActivity(Activity.class).create()) {
        Activity activity = controller.get();
        Configuration config = new Configuration(activity.getResources().getConfiguration());
        config.setLocale(Locale.forLanguageTag(language));
        activity.getResources().updateConfiguration(config, activity.getResources().getDisplayMetrics());
        CoreMenuLayoutTest.setVersion(activity, "1.3.2");
        Locale.setDefault(Locale.forLanguageTag(language));
        CoreMenu menu = menu(activity);
        Field rootField = CoreMenu.class.getDeclaredField("root");
        rootField.setAccessible(true);
        ((View) rootField.get(menu)).setLayoutDirection(config.getLayoutDirection());
        ViewGroup body = body(menu);
        show(menu, 0);
        picture(body, 900, new File(folder, language + "-main-page.png"), 0);
        show(menu, 8);
        picture(body, 900, new File(folder, language + "-list-page.png"), 0);
        // a phone's window (16:9, 737 dp wide)
        picture(body, 737, new File(folder, language + "-list-page-737dp.png"), 0);
      } finally {
        Locale.setDefault(Locale.US);
      }
    }
  }

  // (15.12.2026, pictures for the project owner) "Limited Healing" locked and unlocked on the list page
  @Test public void limitedHealingAsPictures() throws Exception {
    String folder = System.getenv("RE4_ACHV_HEAL_SHOTS");
    Assume.assumeTrue(folder != null && !folder.isEmpty());
    discChalice();
    String locked = WEAPON_SAMPLE.replace("[31,1796850000],", "");
    String only = System.getenv("RE4_ACHV_MENU_LANGUAGES");
    String[] languages = only != null && !only.isEmpty() ? only.split(",") : new String[] {"de", "en"};
    for (String language : languages) {
      for (int open = 0; open < 2; open++) {
        CoreMenuLayoutTest.Bridge.achievementsJson = open == 1 ? WEAPON_SAMPLE : locked;
        try (var controller = Robolectric.buildActivity(Activity.class).create()) {
          Activity activity = controller.get();
          Configuration config = new Configuration(activity.getResources().getConfiguration());
          config.setLocale(Locale.forLanguageTag(language));
          activity.getResources().updateConfiguration(config, activity.getResources().getDisplayMetrics());
          CoreMenuLayoutTest.setVersion(activity, "1.3.6");
          Locale.setDefault(Locale.forLanguageTag(language));
          CoreMenu menu = menu(activity);
          Field rootField = CoreMenu.class.getDeclaredField("root");
          rootField.setAccessible(true);
          ((View) rootField.get(menu)).setLayoutDirection(config.getLayoutDirection());
          ViewGroup body = body(menu);
          show(menu, 8);
          String name = language + "-list-page-737dp-" + (open == 1 ? "unlocked" : "locked") + ".png";
          picture(body, 737, new File(folder, name), 0);
        } finally {
          Locale.setDefault(Locale.US);
        }
      }
    }
  }

  /** The page's body `width` wide (all of it, or its top `height` pixels). */
  private static void picture(View body, int width, File file, int height) throws Exception {
    body.measure(View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
        View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
    body.layout(0, 0, width, body.getMeasuredHeight());
    int h = height > 0 ? Math.min(height, body.getMeasuredHeight()) : body.getMeasuredHeight();
    Bitmap picture = Bitmap.createBitmap(width, h, Bitmap.Config.ARGB_8888);
    Canvas canvas = new Canvas(picture);
    canvas.drawColor(0xff191f1c);
    body.draw(canvas);
    save(picture, file);
  }
}
