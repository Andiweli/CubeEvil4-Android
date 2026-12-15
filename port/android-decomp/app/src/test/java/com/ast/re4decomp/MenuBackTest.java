package com.ast.re4decomp;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.app.AlertDialog;
import android.app.Application;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.ScrollView;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.util.ArrayList;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;

/**
 * Back from a page of the app menu (1.3.5, the project owner's test of 15.12.2026: "beim Zurückgehen ... nicht wieder
 * oben anfangen, sondern an der Stelle, wo man ins Untermenü gegangen ist"): the focus on the button that opened the
 * page and the list where it stood, with a controller and with touch, on every level (the main page's pages, the button
 * mapping under the controls). The cause: the save slot's check as the main page opens gave the focus back to the title
 * bar (CoreMenu.instant), where Android had put it while the page's buttons went. Also with the focus on a cell of
 * MANAGEMENT's "App icon" row (1.3.5) after its question was cancelled.
 */
@RunWith(org.robolectric.RobolectricTestRunner.class)
@Config(sdk = 33, application = Application.class, shadows = CoreMenuLayoutTest.Bridge.class,
    qualifiers = "w960dp-h540dp-land-xhdpi")
public class MenuBackTest {
  private static final int HOME = 0, CONTROLS = 3, MANAGEMENT = 6, CONTROLLER = 7;
  private static final int[] PAGES = {1, 2, 3, 4, 5, 6, 8};  // the main page's: Display .. Management, Achievements

  static Object field(Object o, String name) throws Exception {
    Field f = CoreMenu.class.getDeclaredField(name); f.setAccessible(true); return f.get(o);
  }

  /** As a controller's key (out of touch mode) or a finger (into it) does: ViewRootImpl.ensureTouchMode. */
  static void touchMode(CoreMenu menu, boolean on) throws Exception {
    Object root = View.class.getMethod("getViewRootImpl").invoke(menu.getWindow().getDecorView());
    Method m = null;
    for (Class<?> c = root.getClass(); c != null && m == null; c = c.getSuperclass())
      for (Method x : c.getDeclaredMethods()) if (x.getName().equals("ensureTouchMode")) m = x;
    m.setAccessible(true);
    m.invoke(root, on);
  }

  /** The looper's work done and the save slot's check answered (its thread). */
  static void settle(CoreMenu menu) throws Exception {
    for (int i = 0; i < 200; i++) {
      TestLooper.idle();
      if (!(Boolean) field(menu, "working")) { TestLooper.idle(); return; }
      Thread.sleep(10);
    }
  }

  static String name(View v) {
    return v == null ? "nothing" : v instanceof Button ? "\"" + ((Button) v).getText().toString().replace('\n', '/') + "\"" : v.toString();
  }

  /** Somewhere down the page that opened: the focus on its last button (with touch: the list at its end). */
  static void goDown(CoreMenu menu, boolean touch) throws Exception {
    ViewGroup body = (ViewGroup) field(menu, "body");
    if (touch) { ((ScrollView) field(menu, "scroll")).fullScroll(View.FOCUS_DOWN); settle(menu); return; }
    ArrayList<View> f = new ArrayList<>();
    body.addFocusables(f, View.FOCUS_DOWN, View.FOCUSABLES_ALL);
    assertFalse(f.isEmpty());
    f.get(f.size() - 1).requestFocus();
    settle(menu);
  }

  /** From `opener` into its page and back: the opener's place again (`current` finds it on the page built anew). */
  static void intoAndBack(CoreMenu menu, String what, Button opener, boolean touch,
      java.util.concurrent.Callable<Button> current) throws Exception {
    ScrollView scroll = (ScrollView) field(menu, "scroll");
    Method goBack = CoreMenu.class.getDeclaredMethod("goBack"); goBack.setAccessible(true);
    if (touch) {
      int top = 0;
      for (View v = opener; v != scroll && v != null; v = (View) v.getParent()) top += v.getTop();
      scroll.scrollTo(0, Math.max(0, top - 120));
    } else {
      opener.requestFocus();
      assertTrue(what + ": focused", opener.isFocused());
    }
    settle(menu);
    int y = scroll.getScrollY();
    opener.performClick();
    settle(menu);
    goDown(menu, touch);
    goBack.invoke(menu);
    settle(menu);
    Button again = current.call();
    if (!touch) assertSame(what + ": the focus back on its button, not on " + name(menu.getCurrentFocus()), again,
        menu.getCurrentFocus());
    assertEquals(what + ": the list where it stood", y, scroll.getScrollY());
  }

  private void everyLevel(boolean touch) throws Exception {
    try (var controller = Robolectric.buildActivity(Activity.class).setup()) {
      CoreMenu menu = AchievementsTest.menu(controller.get());
      Immersive.show(menu);
      settle(menu);
      touchMode(menu, touch);
      assertEquals(touch, menu.getWindow().getDecorView().isInTouchMode());
      for (int p : PAGES) {
        intoAndBack(menu, "page " + p, ((Button[]) field(menu, "navigation"))[p], touch,
            () -> ((Button[]) field(menu, "navigation"))[p]);
        assertEquals(HOME, field(menu, "page"));
      }
      // a level deeper: the controls' button mapping and back to the controls
      ((Button[]) field(menu, "navigation"))[CONTROLS].performClick();
      settle(menu);
      intoAndBack(menu, "button mapping", (Button) field(menu, "controllerButton"), touch,
          () -> (Button) field(menu, "controllerButton"));
      assertEquals(CONTROLS, field(menu, "page"));
      menu.dismiss();
    }
  }

  @Test public void withAControllerTheFocusAndTheListGoBackToWhereThePageOpened() throws Exception {
    everyLevel(false);
  }

  @Test public void withTouchTheListGoesBackToWhereThePageOpened() throws Exception {
    everyLevel(true);
  }

  /** MANAGEMENT's "App icon" cell `n` (0 .. 3) by its description. */
  static Button iconCell(CoreMenu menu, int n) throws Exception {
    String name = menu.getContext().getString(R.string.ingame_app_icon_number, n + 1) + ",";
    ViewGroup body = (ViewGroup) field(menu, "body");
    ArrayList<View> f = new ArrayList<>();
    body.addFocusables(f, View.FOCUS_DOWN, View.FOCUSABLES_ALL);
    for (View v : f) {
      CharSequence d = v.getContentDescription();
      if (v instanceof Button && d != null && d.toString().startsWith(name)) return (Button) v;
    }
    return null;
  }

  /** On an icon of "App icon", its question cancelled: the focus on that icon again, then back as from any page. */
  @Test public void theAppIconRowsQuestionAndTheWayBack() throws Exception {
    for (boolean touch : new boolean[] {false, true}) {
      try (var controller = Robolectric.buildActivity(Activity.class).setup()) {
        CoreMenu menu = AchievementsTest.menu(controller.get());
        Immersive.show(menu);
        settle(menu);
        touchMode(menu, touch);
        ScrollView scroll = (ScrollView) field(menu, "scroll");
        Method goBack = CoreMenu.class.getDeclaredMethod("goBack"); goBack.setAccessible(true);
        Button opener = ((Button[]) field(menu, "navigation"))[MANAGEMENT];
        if (!touch) opener.requestFocus();
        settle(menu);
        int y = scroll.getScrollY();
        opener.performClick();
        settle(menu);
        // not the icon the launcher shows now (that one asks nothing)
        Button cell = iconCell(menu, AppIcon.current(controller.get()) == 2 ? 1 : 2);
        assertTrue("the row (core)", cell != null && cell.isEnabled());
        if (touch) {
          int top = 0;
          for (View v = cell; v != scroll; v = (View) v.getParent()) top += v.getTop();
          scroll.scrollTo(0, Math.max(0, top - 120));
        } else {
          cell.requestFocus();
          assertTrue(cell.isFocused());
        }
        settle(menu);
        int inPage = scroll.getScrollY();
        cell.performClick();
        settle(menu);
        AlertDialog question = menu.lastAppIconQuestion;
        assertTrue("asked first", question != null && question.isShowing());
        question.getButton(AlertDialog.BUTTON_NEGATIVE).performClick();
        settle(menu);
        assertFalse(question.isShowing());
        if (!touch) assertSame("the focus on the icon again", cell, menu.getCurrentFocus());
        assertEquals("the page where it stood", inPage, scroll.getScrollY());
        goBack.invoke(menu);
        settle(menu);
        if (!touch) assertSame("back on Management", ((Button[]) field(menu, "navigation"))[MANAGEMENT],
            menu.getCurrentFocus());
        assertEquals("the main page where it stood", y, scroll.getScrollY());
        menu.dismiss();
      }
    }
  }
}
