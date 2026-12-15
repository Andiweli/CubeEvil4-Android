package com.ast.re4decomp;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.app.Application;
import android.os.Handler;
import android.os.Looper;
import android.view.KeyEvent;
import java.io.File;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.List;
import java.util.regex.Matcher;
import java.util.regex.Pattern;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.Implementation;
import org.robolectric.annotation.Implements;

/**
 * Photo mode's depth of field (1.3.5, the project owner's choice "A" of 15.12.2026): the controller's L1 and R1 step it
 * back and forth, round (off, light, strong) with the static focus, from the menu's level; R3 hides the enemies (R1's Z
 * did before); the keyboard's 7/8 and the chip the same. It ends with photo mode (the menu's level and focus again) or
 * when the app menu over photo mode changes its own. The button help of every language names the new keys.
 */
@RunWith(org.robolectric.RobolectricTestRunner.class)
@Config(sdk = 33, application = Application.class, shadows = PhotoDofTest.Bridge.class)
public class PhotoDofTest {
  @Implements(CoreBridge.class)
  public static class Bridge {
    static int mask = -1;
    @Implementation public static void photoMode(int on, int hidden) { if (on == 2) mask = hidden; }
  }

  /** The host: the menu's depth of field as `menu` says, the levels photo mode sent. */
  private static final class Host implements PhotoMode.Host {
    int menu;
    final List<Integer> sent = new ArrayList<>();
    @Override public int[] pad() { return new int[8]; }
    @Override public void releaseAll() { }
    @Override public void touchControlsHidden(boolean hidden) { }
    @Override public void photoInput(boolean on) { }
    @Override public int menuDof() { return menu; }
    @Override public void dof(int level) { sent.add(level); }
  }

  private static int dof(PhotoMode p) throws Exception {
    Field f = PhotoMode.class.getDeclaredField("dof"); f.setAccessible(true); return f.getInt(p);
  }

  private static PhotoMode photo(Host host) {
    Activity a = Robolectric.buildActivity(Activity.class).create().get();
    return new PhotoMode(a, new Handler(Looper.getMainLooper()), host);
  }

  @Test public void l1AndR1StepTheDepthOfFieldRoundFromTheMenusLevel() throws Exception {
    Host host = new Host();
    host.menu = 1;  // light, the dynamic focus
    PhotoMode p = photo(host);
    assertEquals("nothing chosen yet: the menu's stands", -1, dof(p));
    p.photoButton(KeyEvent.KEYCODE_BUTTON_R1);
    assertEquals(2, dof(p));
    p.photoButton(KeyEvent.KEYCODE_BUTTON_R1);
    assertEquals("round: strong, off", 0, dof(p));
    p.photoButton(KeyEvent.KEYCODE_BUTTON_L1);
    assertEquals("back: off, strong", 2, dof(p));
    p.photoButton(KeyEvent.KEYCODE_BUTTON_L1);
    assertEquals(1, dof(p));
    assertEquals(List.of(2, 0, 2, 1), host.sent);
    // the keyboard's 7 and 8
    p.keyboardKey(KeyEvent.KEYCODE_8, true, true);
    assertEquals(2, dof(p));
    p.keyboardKey(KeyEvent.KEYCODE_7, true, true);
    assertEquals(1, dof(p));
  }

  @Test public void r3HidesTheEnemies() throws Exception {
    Host host = new Host();
    PhotoMode p = photo(host);
    Bridge.mask = -1;
    p.photoButton(KeyEvent.KEYCODE_BUTTON_THUMBR);
    assertEquals(PhotoMode.ENEMIES, Bridge.mask);
    p.photoButton(KeyEvent.KEYCODE_BUTTON_THUMBR);
    assertEquals(0, Bridge.mask);
    assertTrue("no depth of field by R3", host.sent.isEmpty());
  }

  @Test public void theMenusLevelComesBackAfterPhotoModeOrAChangeInTheMenu() throws Exception {
    Host host = new Host();
    host.menu = 2 | PhotoMode.DOF_STATIC;
    PhotoMode p = photo(host);
    p.photoButton(KeyEvent.KEYCODE_BUTTON_L1);
    assertEquals(1, dof(p));
    // the app menu over photo mode closed without a change: photo mode's stays
    p.menuClosed();
    assertEquals(1, dof(p));
    // ... with one: the menu's wins
    host.menu = 0;
    p.menuClosed();
    assertEquals(-1, dof(p));
    // photo mode ends: the menu's level and focus to the picture again (level -1)
    p.photoButton(KeyEvent.KEYCODE_BUTTON_R1);
    host.sent.clear();
    Method stop = PhotoMode.class.getDeclaredMethod("stop", String.class); stop.setAccessible(true);
    stop.invoke(p, "the test");
    assertEquals(List.of(-1), host.sent);
    assertEquals(-1, dof(p));
    // ended without a change of its own: nothing sent
    host.sent.clear();
    stop.invoke(p, "the test");
    assertTrue(host.sent.isEmpty());
  }

  /** Every language's button help (strings_ingame.xml) names L1/R1, R3, 7/8 and the chip. */
  @Test public void theButtonHelpOfEveryLanguageNamesTheNewKeys() throws Exception {
    File res = new File("src/main/res");
    int languages = 0;
    for (File dir : res.listFiles()) {
      File f = new File(dir, "strings_ingame.xml");
      if (!dir.getName().startsWith("values") || !f.isFile()) continue;
      String xml = new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8);
      String pad = string(xml, "ingame_photo_hint_pad"), keys = string(xml, "ingame_photo_hint_keys"),
          touch = string(xml, "ingame_photo_hint_touch"), help = string(xml, "ingame_photo_mode_help");
      String where = dir.getName();
      assertTrue(where + ": " + pad, pad.contains("L2/R2") && pad.contains("L1/R1") && pad.contains("R3 ")
          && !pad.contains(" Z "));
      assertTrue(where + ": " + keys, keys.contains("7/8"));
      assertTrue(where + ": " + touch, touch.contains("◐"));
      assertTrue(where + ": " + help, help.contains("L1") && help.contains("R1") && help.contains("L2"));
      languages++;
    }
    assertEquals("English and the ten translations", 11, languages);
  }

  private static String string(String xml, String name) {
    Matcher m = Pattern.compile("<string name=\"" + name + "\">(.*?)</string>").matcher(xml);
    assertTrue(name, m.find());
    return m.group(1);
  }
}
