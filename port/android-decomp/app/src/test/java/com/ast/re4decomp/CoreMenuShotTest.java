package com.ast.re4decomp;

import android.app.Activity;
import android.app.Application;
import android.content.res.Configuration;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.view.View;
import android.widget.Button;
import java.io.File;
import java.io.FileOutputStream;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;
import java.util.Locale;
import org.junit.Assume;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.GraphicsMode;

/**
 * Pictures of the menu's pages (PNG, the whole scrolled body) in every language, to look at the layout
 * without the game: only with the environment variable RE4_MENU_SHOTS set to a folder (the pictures go there).
 */
@RunWith(org.robolectric.RobolectricTestRunner.class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = 33, application = Application.class, shadows = CoreMenuLayoutTest.Bridge.class, qualifiers = "w960dp-h540dp-land-mdpi")
public class CoreMenuShotTest {
  /** The arrow selector named `name` under `v` (null: none). */
  static ArrowSelector findSelector(View v, String name) {
    if (v instanceof ArrowSelector && name.equals(((ArrowSelector) v).nameText())) return (ArrowSelector) v;
    if (v instanceof android.view.ViewGroup) {
      android.view.ViewGroup g = (android.view.ViewGroup) v;
      for (int i = 0; i < g.getChildCount(); i++) {
        ArrowSelector a = findSelector(g.getChildAt(i), name);
        if (a != null) return a;
      }
    }
    return null;
  }

  @Test public void pagesAsPictures() throws Exception {
    String folder = System.getenv("RE4_MENU_SHOTS");
    Assume.assumeTrue(folder != null && !folder.isEmpty());
    String only = System.getenv("RE4_MENU_SHOTS_LANGUAGES");
    String[] languages = only != null && !only.isEmpty() ? only.split(",")
        : new String[] {"en", "de", "es", "fr", "it", "pt", "ru", "ar", "zh", "hi", "in"};
    // RE4_MENU_SHOTS_RECORDING=1 (1.2.9): "Recording mode" shown on (off otherwise, as at every start)
    final boolean recording = "1".equals(System.getenv("RE4_MENU_SHOTS_RECORDING"));
    CoreMenu.Host host = (CoreMenu.Host) Proxy.newProxyInstance(CoreMenu.Host.class.getClassLoader(),
        new Class<?>[] {CoreMenu.Host.class},
        (proxy, method, args) -> method.getName().equals("recordingMode") ? (Object) recording
            : method.getReturnType() == boolean.class ? Boolean.TRUE
            : method.getReturnType() == float.class ? (Object) 1f : method.getReturnType() == int.class ? (Object) 0
            : method.getReturnType() == double.class ? (Object) 60.0 : null);
    new File(folder).mkdirs();
    Method show = CoreMenu.class.getDeclaredMethod("showPage", int.class, boolean.class); show.setAccessible(true);
    String[] names = {"home", "display", "audio", "controls", "performance", "cheats", "management"};
    for (String language : languages) {
      try (var controller = Robolectric.buildActivity(Activity.class).create()) {
        Activity activity = controller.get();
        Configuration config = new Configuration(activity.getResources().getConfiguration());
        config.setLocale(Locale.forLanguageTag(language));
        activity.getResources().updateConfiguration(config, activity.getResources().getDisplayMetrics());
        CoreMenuLayoutTest.setVersion(activity, "0.99.18-rc-core");
        // RE4_MENU_SHOTS_MINIMAP=1 (1.1.6): the minimap on, so its "Treasures and items" shows lit
        activity.getSharedPreferences(CoreActivity.GRAPHICS_PREFS, android.content.Context.MODE_PRIVATE).edit()
            .putBoolean("minimap", "1".equals(System.getenv("RE4_MENU_SHOTS_MINIMAP"))).commit();
        // RE4_MENU_SHOTS_NATIVE=1 (1.3.3): the picture format "Native", so its "Side edges" beside it shows lit
        if ("1".equals(System.getenv("RE4_MENU_SHOTS_NATIVE")))
          activity.getSharedPreferences(CoreActivity.GRAPHICS_PREFS, android.content.Context.MODE_PRIVATE).edit()
              .putInt("aspect", 5).commit();
        // RE4_MENU_SHOTS_LASER=1 (1.3.6): the laser's visibility Strong, so its cell under the laser sight shows lit
        activity.getSharedPreferences(CoreActivity.INPUT_PREFS, android.content.Context.MODE_PRIVATE).edit()
            .putInt(CoreActivity.LASER_VISIBILITY, "1".equals(System.getenv("RE4_MENU_SHOTS_LASER")) ? 1 : 0).commit();
        CoreMenu menu = new CoreMenu(activity, host, false, 1920, 1080);
        Field rootField = CoreMenu.class.getDeclaredField("root"); rootField.setAccessible(true);
        Field bodyField = CoreMenu.class.getDeclaredField("body"); bodyField.setAccessible(true);
        View root = (View) rootField.get(menu), body = (View) bodyField.get(menu);
        root.setLayoutDirection(config.getLayoutDirection());
        for (int page = 0; page < names.length; page++) {
          show.invoke(menu, page, false);
          int width = 900;
          body.measure(View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
              View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
          body.layout(0, 0, width, body.getMeasuredHeight());
          Bitmap picture = Bitmap.createBitmap(width, body.getMeasuredHeight(), Bitmap.Config.ARGB_8888);
          Canvas canvas = new Canvas(picture);
          canvas.drawColor(0xff191f1c);
          body.draw(canvas);
          if (System.getenv("RE4_MENU_SHOTS_GUIDES") != null) {
            // the buttons' grid edges (MenuLayout.GAP in from both sides): the alignment check
            android.graphics.Paint guide = new android.graphics.Paint(); guide.setColor(0x80ff3030);
            float gap = MenuLayout.GAP * activity.getResources().getDisplayMetrics().density;
            canvas.drawRect(gap - 0.5f, 0, gap + 0.5f, picture.getHeight(), guide);
            canvas.drawRect(width - gap - 0.5f, 0, width - gap + 0.5f, picture.getHeight(), guide);
          }
          try (FileOutputStream out = new FileOutputStream(new File(folder, language + "-" + names[page] + ".png"))) {
            picture.compress(Bitmap.CompressFormat.PNG, 100, out);
          }
        }
        // the menu's header with the version left of the update button (0.99.18): up to date, an update, no answer from
        // GitHub (the button hidden); 900 px wide, 480 (the buttons under the title) and 340 (no room beside them: the
        // version under them)
        show.invoke(menu, 0, false);
        String[] states = {"offline", "current", "update"};
        int[] codes = {AppUpdate.UNKNOWN, AppUpdate.CURRENT, AppUpdate.OLDER};
        for (int s = 0; s < states.length; s++) {
          menu.showUpdate(codes[s]);
          for (int width : new int[] {900, 480, 340}) {
            root.measure(View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(600, View.MeasureSpec.EXACTLY));
            root.layout(0, 0, width, 600);
            View header = ((android.view.ViewGroup) root).getChildAt(0);
            int height = header.getBottom() + 12;
            Bitmap picture = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888);
            Canvas canvas = new Canvas(picture);
            canvas.drawColor(0xff191f1c);
            canvas.save(); canvas.clipRect(0, 0, width, height); root.draw(canvas); canvas.restore();
            try (FileOutputStream out = new FileOutputStream(new File(folder, language + "-header-" + states[s] + "-" + width + ".png"))) {
              picture.compress(Bitmap.CompressFormat.PNG, 100, out);
            }
          }
        }
        menu.showUpdate(AppUpdate.UNKNOWN);
        // the view distance button in its five levels with the eyes (0.99.18): the button alone, the page 900 px and
        // 360 px wide (narrow: the eyes may go to the next line)
        android.content.SharedPreferences graphics = activity.getSharedPreferences(CoreActivity.GRAPHICS_PREFS,
            android.content.Context.MODE_PRIVATE);
        int[] levels = {CoreBridge.VIEW_FAR, CoreBridge.VIEW_NORMAL, 1, CoreBridge.VIEW_SHORT, CoreBridge.VIEW_VERY_SHORT};
        String[] levelNames = {"1-far", "2-normal", "3-medium", "4-short", "5-none"};
        for (int l = 0; l < levels.length; l++) {
          graphics.edit().putInt(CoreBridge.VIEW_DISTANCE, levels[l]).apply();
          show.invoke(menu, 4, false);
          for (int width : new int[] {900, 360}) {
            body.measure(View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
            body.layout(0, 0, width, body.getMeasuredHeight());
            Button view = firstButton(body, b -> b.getText().toString().startsWith(activity.getString(R.string.ingame_potato_view)));
            Bitmap picture = Bitmap.createBitmap(view.getWidth() + 16, view.getHeight() + 16, Bitmap.Config.ARGB_8888);
            Canvas canvas = new Canvas(picture);
            canvas.drawColor(0xff191f1c);
            canvas.translate(8, 8);
            view.draw(canvas);
            try (FileOutputStream out = new FileOutputStream(new File(folder,
                language + "-view-" + levelNames[l] + "-" + width + ".png"))) {
              picture.compress(Bitmap.CompressFormat.PNG, 100, out);
            }
          }
        }
        graphics.edit().remove(CoreBridge.VIEW_DISTANCE).apply();
        // (1.2.3) the cheat page's "Into the case": its four pickers at some steps (the long names), the last one lit as
        // after a press: <language>-cheat-picks-N.png, the section alone
        show.invoke(menu, 5, false);
        {
          int width = 900;
          body.measure(View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
              View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
          body.layout(0, 0, width, body.getMeasuredHeight());
          java.util.List<ArrowSelector> picks = new java.util.ArrayList<>();
          String[] pickNames = {activity.getString(R.string.ingame_cheat_pick_weapon),
              activity.getString(R.string.ingame_cheat_pick_special), activity.getString(R.string.ingame_cheat_pick_upgrade),
              activity.getString(R.string.ingame_cheat_pick_grenade)};
          for (String n : pickNames) picks.add(findSelector(body, n));
          int[][] steps = {{0, 0, 0, 0}, {10, 1, 4, 1}, {11, 2, 6, 2}, {3, 3, 5, 2}};
          for (int k = 0; k < steps.length; k++) {
            for (int i = 0; i < 4; i++) picks.get(i).setIndex(steps[k][i]);
            picks.get(0).flash(k == steps.length - 1);
            View group = (View) picks.get(0).getParent().getParent().getParent();
            int top = 0;
            for (View v = group; v != body; v = (View) v.getParent()) top += v.getTop();
            int height = group.getHeight() + 24;
            Bitmap picture = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888);
            Canvas canvas = new Canvas(picture);
            canvas.drawColor(0xff191f1c);
            canvas.translate(0, -top + 12);
            body.draw(canvas);
            try (FileOutputStream out = new FileOutputStream(new File(folder, language + "-cheat-picks-" + k + ".png"))) {
              picture.compress(Bitmap.CompressFormat.PNG, 100, out);
            }
          }
          picks.get(0).flash(false);
          // (1.2.4) "Health": the spray's button and the herbs' selector at each herb, the last two lit as after a press
          // (<language>-cheat-health-N.png, from the section's heading to the row under it)
          Button spray = firstButton(body, x -> x.getText().toString().equals(activity.getString(R.string.ingame_item_first_aid_spray)));
          ArrowSelector herb = findSelector(body, activity.getString(R.string.ingame_cheat_pick_herb));
          View healthGroup = (View) spray.getParent().getParent().getParent();
          for (int k = 0; k < 4; k++) {
            herb.setIndex(Math.min(k, 2));
            spray.setSelected(k == 3);
            herb.flash(k == 2);
            int top = 0;
            for (View v = healthGroup; v != body; v = (View) v.getParent()) top += v.getTop();
            int from = Math.max(0, top - 70), height = healthGroup.getHeight() + 70 + 110;
            Bitmap picture = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888);
            Canvas canvas = new Canvas(picture);
            canvas.drawColor(0xff191f1c);
            canvas.translate(0, -from);
            body.draw(canvas);
            try (FileOutputStream out = new FileOutputStream(new File(folder, language + "-cheat-health-" + k + ".png"))) {
              picture.compress(Bitmap.CompressFormat.PNG, 100, out);
            }
          }
          spray.setSelected(false);
          herb.flash(false);
          herb.setIndex(0);
        }
        // the Controls page with "Move and aim" on (1.1.5; 1.1.6: the switch puts the aiming on the touch area and the
        // right stick and locks both "aim with" choices; the pages above: the defaults, the switch off)
        android.content.SharedPreferences inputPrefs = activity.getSharedPreferences(CoreActivity.INPUT_PREFS,
            android.content.Context.MODE_PRIVATE);
        inputPrefs.edit().putInt(CoreActivity.TOUCH_AIM, CoreInput.AIM_LOOK)
            .putInt(CoreActivity.CONTROLLER_AIM, CoreInput.CONTROLLER_AIM_RIGHT).putBoolean(CoreActivity.MOVE_AIM, true).apply();
        show.invoke(menu, 3, false);
        {
          int width = 900;
          body.measure(View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
              View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
          body.layout(0, 0, width, body.getMeasuredHeight());
          Bitmap page = Bitmap.createBitmap(width, body.getMeasuredHeight(), Bitmap.Config.ARGB_8888);
          Canvas canvas = new Canvas(page);
          canvas.drawColor(0xff191f1c);
          body.draw(canvas);
          try (FileOutputStream out = new FileOutputStream(new File(folder, language + "-controls-move-aim.png"))) {
            page.compress(Bitmap.CompressFormat.PNG, 100, out);
          }
        }
        inputPrefs.edit().remove(CoreActivity.TOUCH_AIM).remove(CoreActivity.CONTROLLER_AIM).remove(CoreActivity.MOVE_AIM)
            .apply();
        // "Rapid fire" (1.1.8): the Controls page with each of its steps (1 Firearms only, 2 Knife only, 3 Both)
        for (int mode = 1; mode <= 3; mode++) {
          inputPrefs.edit().putInt(CoreActivity.RAPID_MODE, mode).apply();
          show.invoke(menu, 3, false);
          picture(body, 900, new File(folder, language + "-controls-rapid-" + mode + ".png"));
        }
        inputPrefs.edit().remove(CoreActivity.RAPID_MODE).apply();
        // "Quick weapon switch" (1.2.1): the Controls page with each of its steps (0 Off, 1 D-pad only, 2 Swipe only, 3 D-pad
        // and swipe)
        for (int mode = 0; mode <= 3; mode++) {
          inputPrefs.edit().putInt(CoreActivity.QUICK_WEAPON_MODE, mode).apply();
          show.invoke(menu, 3, false);
          picture(body, 900, new File(folder, language + "-controls-quick-weapon-" + mode + ".png"));
        }
        inputPrefs.edit().remove(CoreActivity.QUICK_WEAPON_MODE).apply();
        // (1.2.4, GitHub issue 417) "Aim curve": the controller section from its heading to PLAYER VIEW (the sticks' group
        // with the switch at its end, the helps under it), off and on (<language>-controls-aim-curve-off/on.png), and the
        // whole page with it on
        for (boolean on : new boolean[] {false, true}) {
          inputPrefs.edit().putBoolean(CoreActivity.AIM_CURVE, on).apply();
          show.invoke(menu, 3, false);
          int width = 900;
          body.measure(View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
              View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
          body.layout(0, 0, width, body.getMeasuredHeight());
          View from = withText(body, activity.getString(R.string.ingame_controller_section).toUpperCase(Locale.getDefault()));
          View to = withText(body, activity.getString(R.string.ingame_player_view).toUpperCase(Locale.getDefault()));
          int top = 0, bottom = 0;
          for (View v = from; v != body; v = (View) v.getParent()) top += v.getTop();
          for (View v = to; v != body; v = (View) v.getParent()) bottom += v.getTop();
          Bitmap picture = Bitmap.createBitmap(width, bottom - top + 12, Bitmap.Config.ARGB_8888);
          Canvas canvas = new Canvas(picture);
          canvas.drawColor(0xff191f1c);
          canvas.translate(0, -top + 12);
          body.draw(canvas);
          try (FileOutputStream out = new FileOutputStream(new File(folder,
              language + "-controls-aim-curve-" + (on ? "on" : "off") + ".png"))) {
            picture.compress(Bitmap.CompressFormat.PNG, 100, out);
          }
          if (on) picture(body, 900, new File(folder, language + "-controls-aim-curve-page.png"));
        }
        inputPrefs.edit().remove(CoreActivity.AIM_CURVE).apply();
        // (1.2.4, GitHub issue 419) "Hold higher clocks": the Performance page's EXPERIMENTAL section from its heading to
        // the switch's help, off and on (<language>-performance-hold-clocks-off/on.png), and the whole page with it on
        android.content.SharedPreferences graphicsPrefs = activity.getSharedPreferences(CoreActivity.GRAPHICS_PREFS,
            android.content.Context.MODE_PRIVATE);
        for (boolean on : new boolean[] {false, true}) {
          graphicsPrefs.edit().putBoolean(CoreMenu.HOLD_CLOCKS, on).apply();
          show.invoke(menu, 4, false);
          int width = 900;
          body.measure(View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
              View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
          body.layout(0, 0, width, body.getMeasuredHeight());
          View from = withText(body, activity.getString(R.string.ingame_experimental).toUpperCase(Locale.getDefault()));
          View to = withText(body, activity.getString(R.string.ingame_hold_clocks_help));
          int top = 0, bottom = 0;
          for (View v = from; v != body; v = (View) v.getParent()) top += v.getTop();
          for (View v = to; v != body; v = (View) v.getParent()) bottom += v.getTop();
          bottom += to.getHeight();
          Bitmap picture = Bitmap.createBitmap(width, bottom - top + 24, Bitmap.Config.ARGB_8888);
          Canvas canvas = new Canvas(picture);
          canvas.drawColor(0xff191f1c);
          canvas.translate(0, -top + 12);
          body.draw(canvas);
          try (FileOutputStream out = new FileOutputStream(new File(folder,
              language + "-performance-hold-clocks-" + (on ? "on" : "off") + ".png"))) {
            picture.compress(Bitmap.CompressFormat.PNG, 100, out);
          }
          if (on) picture(body, 900, new File(folder, language + "-performance-hold-clocks-page.png"));
        }
        graphicsPrefs.edit().remove(CoreMenu.HOLD_CLOCKS).apply();
        // the Cheats & Mods page (1.0.0, the project owner's new order): a phone upright (360 px) and a handheld on
        // its side (960 px)
        show.invoke(menu, 5, false);
        for (int width : new int[] {360, 960}) {
          body.measure(View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
              View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
          body.layout(0, 0, width, body.getMeasuredHeight());
          Bitmap page = Bitmap.createBitmap(width, body.getMeasuredHeight(), Bitmap.Config.ARGB_8888);
          Canvas canvas = new Canvas(page);
          canvas.drawColor(0xff191f1c);
          body.draw(canvas);
          try (FileOutputStream out = new FileOutputStream(new File(folder, language + "-cheats-" + width + ".png"))) {
            page.compress(Bitmap.CompressFormat.PNG, 100, out);
          }
        }
        // the note under "Source and updates" (0.99.18): the management page's end from its heading on, 900 px and a
        // handheld's 360 px wide
        show.invoke(menu, 6, false);
        for (int width : new int[] {900, 360}) {
          body.measure(View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
              View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
          body.layout(0, 0, width, body.getMeasuredHeight());
          View heading = null;
          android.view.ViewGroup page = (android.view.ViewGroup) body;
          for (int i = 0; i < page.getChildCount(); i++)
            if (page.getChildAt(i) instanceof CoreMenu.Heading) heading = page.getChildAt(i);  // the last: the source's
          int top = heading.getTop(), height = body.getMeasuredHeight() - top;
          Bitmap picture = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888);
          Canvas canvas = new Canvas(picture);
          canvas.drawColor(0xff191f1c);
          canvas.translate(0, -top);
          body.draw(canvas);
          try (FileOutputStream out = new FileOutputStream(new File(folder, language + "-source-note-" + width + ".png"))) {
            picture.compress(Bitmap.CompressFormat.PNG, 100, out);
          }
        }
        // the controller's focus (0.99.11, FocusLook): "Performance" on the start page, a resolution level beside the
        // selected one on the display page, the benchmark button
        show.invoke(menu, 0, false);
        focus(firstButton(body, b -> b.getText().toString().startsWith(activity.getString(R.string.ingame_performance))));
        picture(body, 900, new File(folder, language + "-focus-home.png"));
        show.invoke(menu, 0, false);
        focus(firstButton(body, b -> b.getText().toString().equals(activity.getString(R.string.ingame_benchmark))));
        picture(body, 900, new File(folder, language + "-focus-benchmark.png"));
        show.invoke(menu, 1, false);
        Button selected = firstButton(body, Button::isSelected);
        android.view.ViewGroup row = (android.view.ViewGroup) selected.getParent();
        int at = row.indexOfChild(selected);
        focus((Button) row.getChildAt(at + 1 < row.getChildCount() ? at + 1 : at - 1));
        picture(body, 900, new File(folder, language + "-focus-display.png"));
        // the Information HUD on (0.99.11, InfoHud): its button with the check boxes under it, the time's box cleared
        android.content.SharedPreferences g = activity.getSharedPreferences(CoreActivity.GRAPHICS_PREFS,
            android.content.Context.MODE_PRIVATE);
        g.edit().putInt(CoreActivity.FPS_PLACE, 1).putBoolean(InfoHud.TIME, false).apply();
        show.invoke(menu, 1, false);
        picture(body, 900, new File(folder, language + "-display-hud.png"));
        g.edit().remove(CoreActivity.FPS_PLACE).remove(InfoHud.TIME).apply();
        // the depth of field's focus (1.1.8): Static with Strong, and the depth of field off (the focus unlit)
        g.edit().putInt(CoreMenu.DOF_LEVEL, 2).putBoolean(CoreMenu.DOF_STATIC, true).apply();
        show.invoke(menu, 1, false);
        picture(body, 900, new File(folder, language + "-display-dof-static.png"));
        g.edit().putInt(CoreMenu.DOF_LEVEL, 0).apply();
        show.invoke(menu, 1, false);
        picture(body, 900, new File(folder, language + "-display-dof-off.png"));
        g.edit().remove(CoreMenu.DOF_LEVEL).remove(CoreMenu.DOF_STATIC).apply();
        // the warning before another player character (08.11.2026), about as wide as Android's alert in landscape
        // on a handheld (65 % of the Retroid Pocket Flip 2's 768 dp)
        show.invoke(menu, 5, false);
        View hunk = withText(body, "HUNK");
        hunk.performClick();
        TestLooper.idle();  // shown: its look is set
        android.app.AlertDialog ask = (android.app.AlertDialog) org.robolectric.shadows.ShadowAlertDialog.getLatestAlertDialog();
        View decor = ask.getWindow().getDecorView();
        decor.setLayoutDirection(config.getLayoutDirection());
        int width = 500;
        decor.measure(View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
            View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
        decor.layout(0, 0, width, decor.getMeasuredHeight());
        // as before a frame on the device: the one-line title scrolls to its text's place (right to left: the right)
        decor.getViewTreeObserver().dispatchOnPreDraw();
        Bitmap picture = Bitmap.createBitmap(width, decor.getMeasuredHeight(), Bitmap.Config.ARGB_8888);
        Canvas canvas = new Canvas(picture);
        canvas.drawColor(0xff0b0d0c);
        decor.draw(canvas);
        try (FileOutputStream out = new FileOutputStream(new File(folder, language + "-character-warning.png"))) {
          picture.compress(Bitmap.CompressFormat.PNG, 100, out);
        }
        ask.dismiss();
        // the question before "Delete All Data" (0.99.15), as wide as the warning above; the focus on Cancel
        show.invoke(menu, 6, false);
        firstButton(body, b -> b.getText().toString().equals(activity.getString(R.string.ingame_wipe))).performClick();
        TestLooper.idle();
        ask = (android.app.AlertDialog) org.robolectric.shadows.ShadowAlertDialog.getLatestAlertDialog();
        dialogPicture(ask, config, new File(folder, language + "-wipe-question.png"));
        ask.dismiss();
        // the memory card's buttons with the controller's focus on "Delete All Data"
        show.invoke(menu, 6, false);
        focus(firstButton(body, b -> b.getText().toString().equals(activity.getString(R.string.ingame_wipe))));
        picture(body, 900, new File(folder, language + "-focus-wipe.png"));
      }
    }
  }
  /**
   * (1.2.2, the project owner: "Ja, Hinweis") the display page with the hint under the resolution (a fixed level with
   * 60 FPS above the benchmark's 60 FPS level: 1.5× over 1×) and without it (1×, Dynamic), English and German, a phone
   * upright (360 px) and on its side (900 px): the page's top to below the resolution group, and the whole page; only
   * with RE4_MENU_SHOTS_60HINT set to a folder.
   */
  @Test public void sixtyHintAsPictures() throws Exception {
    String folder = System.getenv("RE4_MENU_SHOTS_60HINT");
    Assume.assumeTrue(folder != null && !folder.isEmpty());
    CoreMenu.Host host = (CoreMenu.Host) Proxy.newProxyInstance(CoreMenu.Host.class.getClassLoader(),
        new Class<?>[] {CoreMenu.Host.class},
        (proxy, method, args) -> method.getReturnType() == boolean.class ? Boolean.TRUE
            : method.getReturnType() == float.class ? (Object) 1f : method.getReturnType() == int.class ? (Object) 0
            : method.getReturnType() == double.class ? (Object) 60.0 : null);
    new File(folder).mkdirs();
    Method show = CoreMenu.class.getDeclaredMethod("showPage", int.class, boolean.class); show.setAccessible(true);
    String[] states = {"shown-1.5x", "not-shown-1x", "not-shown-dynamic"};
    int[] levels = {3, 2, 0};
    for (String language : new String[] {"en", "de"}) {
      try (var controller = Robolectric.buildActivity(Activity.class).create()) {
        Activity activity = controller.get();
        Configuration config = new Configuration(activity.getResources().getConfiguration());
        config.setLocale(Locale.forLanguageTag(language));
        activity.getResources().updateConfiguration(config, activity.getResources().getDisplayMetrics());
        CoreMenuLayoutTest.setVersion(activity, "1.2.2-core");
        android.content.SharedPreferences graphics = activity.getSharedPreferences(CoreActivity.GRAPHICS_PREFS,
            android.content.Context.MODE_PRIVATE);
        for (int s = 0; s < states.length; s++) {
          // the Infinix X6880's settings (report 20261130-034706): 60 FPS, the benchmark's 3 / 2 halves
          graphics.edit().clear().putBoolean("smooth60", true).putInt(CoreMenu.DYN_CAP_30, 3)
              .putInt(CoreMenu.DYN_CAP_60, 2).putInt("scaleHalves", levels[s]).commit();
          CoreMenu menu = new CoreMenu(activity, host, false, 1920, 1080);
          Field rootField = CoreMenu.class.getDeclaredField("root"); rootField.setAccessible(true);
          Field bodyField = CoreMenu.class.getDeclaredField("body"); bodyField.setAccessible(true);
          Field hintField = CoreMenu.class.getDeclaredField("above60Hint"); hintField.setAccessible(true);
          Field lineField = CoreMenu.class.getDeclaredField("graphicsLine"); lineField.setAccessible(true);
          View root = (View) rootField.get(menu), body = (View) bodyField.get(menu);
          root.setLayoutDirection(config.getLayoutDirection());
          show.invoke(menu, 1, false);
          View hint = (View) hintField.get(menu), line = (View) lineField.get(menu);
          org.junit.Assert.assertEquals(states[s], s == 0 ? View.VISIBLE : View.GONE, hint.getVisibility());
          for (int width : new int[] {360, 900}) {
            picture(body, width, new File(folder, language + "-display-" + states[s] + "-" + width + "-page.png"));
            // the top of the page down to the resolution group's end (its last line: the hint or the resolution line)
            View last = hint.getVisibility() == View.VISIBLE ? hint : line;
            int bottom = 0;
            for (View at = last; at != body && at != null; at = (View) at.getParent()) bottom += at.getTop();
            bottom += last.getHeight() + 24;
            Bitmap picture = Bitmap.createBitmap(width, Math.min(bottom, body.getHeight()), Bitmap.Config.ARGB_8888);
            Canvas canvas = new Canvas(picture);
            canvas.drawColor(0xff191f1c);
            body.draw(canvas);
            try (FileOutputStream out = new FileOutputStream(new File(folder,
                language + "-display-" + states[s] + "-" + width + ".png"))) {
              picture.compress(Bitmap.CompressFormat.PNG, 100, out);
            }
          }
        }
        graphics.edit().clear().commit();
      }
    }
  }

  // (1.2.2) the Information HUD's six boxes (the temperature and the battery new, all ticked) with its help: the page
  // and the HUD's group, German and English, 360 and 900 wide; only with RE4_MENU_SHOTS_HUDTEMP set to a folder
  @Test public void hudTemperatureAndBatteryAsPictures() throws Exception {
    String folder = System.getenv("RE4_MENU_SHOTS_HUDTEMP");
    Assume.assumeTrue(folder != null && !folder.isEmpty());
    CoreMenu.Host host = (CoreMenu.Host) Proxy.newProxyInstance(CoreMenu.Host.class.getClassLoader(),
        new Class<?>[] {CoreMenu.Host.class},
        (proxy, method, args) -> method.getReturnType() == boolean.class ? Boolean.TRUE
            : method.getReturnType() == float.class ? (Object) 1f : method.getReturnType() == int.class ? (Object) 0
            : method.getReturnType() == double.class ? (Object) 60.0 : null);
    new File(folder).mkdirs();
    Method show = CoreMenu.class.getDeclaredMethod("showPage", int.class, boolean.class); show.setAccessible(true);
    for (String language : new String[] {"en", "de"}) {
      try (var controller = Robolectric.buildActivity(Activity.class).create()) {
        Activity activity = controller.get();
        Configuration config = new Configuration(activity.getResources().getConfiguration());
        config.setLocale(Locale.forLanguageTag(language));
        activity.getResources().updateConfiguration(config, activity.getResources().getDisplayMetrics());
        CoreMenuLayoutTest.setVersion(activity, "1.2.2-core");
        android.content.SharedPreferences graphics = activity.getSharedPreferences(CoreActivity.GRAPHICS_PREFS,
            android.content.Context.MODE_PRIVATE);
        graphics.edit().clear().putInt(CoreActivity.FPS_PLACE, 1).putBoolean(InfoHud.TEMPERATURE, true)
            .putBoolean(InfoHud.BATTERY, true).commit();
        CoreMenu menu = new CoreMenu(activity, host, false, 1920, 1080);
        Field rootField = CoreMenu.class.getDeclaredField("root"); rootField.setAccessible(true);
        Field bodyField = CoreMenu.class.getDeclaredField("body"); bodyField.setAccessible(true);
        View root = (View) rootField.get(menu), body = (View) bodyField.get(menu);
        root.setLayoutDirection(config.getLayoutDirection());
        show.invoke(menu, 1, false);
        String help = activity.getString(R.string.ingame_hud_help) + " "
            + activity.getString(R.string.ingame_hud_temperature_help);
        for (int width : new int[] {360, 900}) {
          // the boxes' ticks at their end (their animation does not run here; the pictures of before showed none)
          body.measure(View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
              View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
          body.layout(0, 0, width, body.getMeasuredHeight());
          body.jumpDrawablesToCurrentState();
          picture(body, width, new File(folder, language + "-display-hud-" + width + "-page.png"));
          // the HUD's group: from its button's row down to its help
          View button = firstButton(body, b -> b.getText().toString().startsWith(activity.getString(R.string.ingame_info_hud)));
          View last = withText(body, help);
          org.junit.Assert.assertNotNull("the HUD's button", button);
          org.junit.Assert.assertNotNull("the HUD's help", last);
          int top = 0, bottom = 0;
          for (View at = (View) button.getParent(); at != body && at != null; at = (View) at.getParent()) top += at.getTop();
          for (View at = last; at != body && at != null; at = (View) at.getParent()) bottom += at.getTop();
          bottom += last.getHeight();
          top = Math.max(0, top - 16);
          bottom = Math.min(body.getHeight(), bottom + 16);
          Bitmap picture = Bitmap.createBitmap(width, bottom - top, Bitmap.Config.ARGB_8888);
          Canvas canvas = new Canvas(picture);
          canvas.drawColor(0xff191f1c);
          canvas.translate(0, -top);
          body.draw(canvas);
          try (FileOutputStream out = new FileOutputStream(new File(folder, language + "-display-hud-" + width + ".png"))) {
            picture.compress(Bitmap.CompressFormat.PNG, 100, out);
          }
        }
        graphics.edit().clear().commit();
      }
    }
  }

  // (1.2.2, GitHub issue 401) the cheat "Neck break (HUNK)" beside "Bloody mode" (on) with its help: the cheat page and
  // its part from the row down to the help, German and English, 360 and 900 wide; only with RE4_MENU_SHOTS_NECK set to a
  // folder
  @Test public void neckBreakAsPictures() throws Exception {
    String folder = System.getenv("RE4_MENU_SHOTS_NECK");
    Assume.assumeTrue(folder != null && !folder.isEmpty());
    CoreMenu.Host host = (CoreMenu.Host) Proxy.newProxyInstance(CoreMenu.Host.class.getClassLoader(),
        new Class<?>[] {CoreMenu.Host.class},
        (proxy, method, args) -> method.getReturnType() == boolean.class ? Boolean.TRUE
            : method.getReturnType() == float.class ? (Object) 1f : method.getReturnType() == int.class ? (Object) 0
            : method.getReturnType() == double.class ? (Object) 60.0 : null);
    new File(folder).mkdirs();
    Method show = CoreMenu.class.getDeclaredMethod("showPage", int.class, boolean.class); show.setAccessible(true);
    for (String language : new String[] {"en", "de"}) {
      try (var controller = Robolectric.buildActivity(Activity.class).create()) {
        Activity activity = controller.get();
        Configuration config = new Configuration(activity.getResources().getConfiguration());
        config.setLocale(Locale.forLanguageTag(language));
        activity.getResources().updateConfiguration(config, activity.getResources().getDisplayMetrics());
        CoreMenuLayoutTest.setVersion(activity, "1.2.2-core");
        android.content.SharedPreferences game = activity.getSharedPreferences(CoreActivity.GAME_PREFS,
            android.content.Context.MODE_PRIVATE);
        game.edit().clear().putBoolean(CoreActivity.NECK_BREAK, true).commit();
        CoreMenu menu = new CoreMenu(activity, host, false, 1920, 1080);
        Field rootField = CoreMenu.class.getDeclaredField("root"); rootField.setAccessible(true);
        Field bodyField = CoreMenu.class.getDeclaredField("body"); bodyField.setAccessible(true);
        View root = (View) rootField.get(menu), body = (View) bodyField.get(menu);
        root.setLayoutDirection(config.getLayoutDirection());
        show.invoke(menu, 5, false);
        for (int width : new int[] {360, 900}) {
          body.measure(View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
              View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
          body.layout(0, 0, width, body.getMeasuredHeight());
          body.jumpDrawablesToCurrentState();
          picture(body, width, new File(folder, language + "-cheats-" + width + "-page.png"));
          // from the row of "Bloody mode" down to the neck break's help
          View button = firstButton(body, b -> b.getText().toString().startsWith(activity.getString(R.string.ingame_cheat_bloody)));
          View last = withText(body, activity.getString(R.string.ingame_cheat_neck_break_help));
          org.junit.Assert.assertNotNull("the row", button);
          org.junit.Assert.assertNotNull("the help", last);
          org.junit.Assert.assertNotNull("the switch", firstButton(body,
              b -> b.getText().toString().startsWith(activity.getString(R.string.ingame_cheat_neck_break))));
          int top = 0, bottom = 0;
          for (View at = (View) button.getParent(); at != body && at != null; at = (View) at.getParent()) top += at.getTop();
          for (View at = last; at != body && at != null; at = (View) at.getParent()) bottom += at.getTop();
          bottom += last.getHeight();
          top = Math.max(0, top - 16);
          bottom = Math.min(body.getHeight(), bottom + 16);
          Bitmap picture = Bitmap.createBitmap(width, bottom - top, Bitmap.Config.ARGB_8888);
          Canvas canvas = new Canvas(picture);
          canvas.drawColor(0xff191f1c);
          canvas.translate(0, -top);
          body.draw(canvas);
          try (FileOutputStream out = new FileOutputStream(new File(folder, language + "-cheats-neck-" + width + ".png"))) {
            picture.compress(Bitmap.CompressFormat.PNG, 100, out);
          }
        }
        game.edit().clear().commit();
      }
    }
  }

  /** The focus on `b` as a controller puts it there (the body is not in a window here: focusable in touch mode). */
  private static void focus(Button b) {
    b.setFocusableInTouchMode(true);
    org.junit.Assert.assertTrue("focused: " + b.getText(), b.requestFocus());
  }
  private static Button firstButton(View view, java.util.function.Predicate<Button> which) {
    if (view instanceof Button && view.getVisibility() == View.VISIBLE && which.test((Button) view)) return (Button) view;
    if (view instanceof android.view.ViewGroup) {
      android.view.ViewGroup group = (android.view.ViewGroup) view;
      for (int i = 0; i < group.getChildCount(); i++) {
        Button found = firstButton(group.getChildAt(i), which);
        if (found != null) return found;
      }
    }
    return null;
  }
  /** A question of the menu as Android shows it, 500 px wide (the character warning's width). */
  private static void dialogPicture(android.app.AlertDialog ask, Configuration config, File file) throws Exception {
    View decor = ask.getWindow().getDecorView();
    decor.setLayoutDirection(config.getLayoutDirection());
    int width = 500;
    decor.measure(View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
        View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
    decor.layout(0, 0, width, decor.getMeasuredHeight());
    decor.getViewTreeObserver().dispatchOnPreDraw();
    Bitmap picture = Bitmap.createBitmap(width, decor.getMeasuredHeight(), Bitmap.Config.ARGB_8888);
    Canvas canvas = new Canvas(picture);
    canvas.drawColor(0xff0b0d0c);
    decor.draw(canvas);
    try (FileOutputStream out = new FileOutputStream(file)) { picture.compress(Bitmap.CompressFormat.PNG, 100, out); }
  }
  /**
   * (1.2.8) RE4_MENU_SHOTS_128=folder: the Controls page's quick weapon row with "Grenades" at each step
   * (<lang>-grenades-0/1/2.png, the row with the switch "D-pad and swipe", and the whole page at step 2) and the
   * controller's button mapping with the keys of the player's report (next weapon R1, previous L1) and the minimap on
   * L3, as <lang>-mapping.png (the whole page) and <lang>-mapping-rows.png (Map to Previous Grenade); English and
   * German.
   */
  @Test public void grenadesAndMinimapKeyAsPictures() throws Exception {
    String folder = System.getenv("RE4_MENU_SHOTS_128");
    Assume.assumeTrue(folder != null && !folder.isEmpty());
    new File(folder).mkdirs();
    final ActionMap mine = ActionMap.defaults(ActionMap.KIND_CONTROLLER)
        .assign(ActionMap.NEXT_WEAPON, new int[] {CoreInput.KEYCODE_BUTTON_R1})
        .assign(ActionMap.PREV_WEAPON, new int[] {CoreInput.KEYCODE_BUTTON_L1})
        .assign(ActionMap.MINIMAP, new int[] {CoreInput.KEYCODE_BUTTON_THUMBL});
    CoreMenu.Host host = (CoreMenu.Host) Proxy.newProxyInstance(CoreMenu.Host.class.getClassLoader(),
        new Class<?>[] {CoreMenu.Host.class},
        (proxy, method, args) -> method.getName().equals("mapping") ? (args[0].equals(ActionMap.KIND_CONTROLLER) ? mine
            : ActionMap.defaults(ActionMap.KIND_KEYBOARD))
            : method.getReturnType() == boolean.class ? Boolean.TRUE
            : method.getReturnType() == float.class ? (Object) 1f : method.getReturnType() == int.class ? (Object) 0
            : method.getReturnType() == double.class ? (Object) 60.0 : null);
    Method show = CoreMenu.class.getDeclaredMethod("showPage", int.class, boolean.class); show.setAccessible(true);
    for (String language : new String[] {"en", "de"}) {
      try (var controller = Robolectric.buildActivity(Activity.class).create()) {
        Activity activity = controller.get();
        Configuration config = new Configuration(activity.getResources().getConfiguration());
        config.setLocale(Locale.forLanguageTag(language));
        activity.getResources().updateConfiguration(config, activity.getResources().getDisplayMetrics());
        CoreMenuLayoutTest.setVersion(activity, "1.2.8");
        android.content.SharedPreferences inputPrefs = activity.getSharedPreferences(CoreActivity.INPUT_PREFS,
            android.content.Context.MODE_PRIVATE);
        inputPrefs.edit().clear().putInt(CoreActivity.QUICK_WEAPON_MODE, 3).commit();
        CoreMenu menu = new CoreMenu(activity, host, false, 1920, 1080);
        Field bodyField = CoreMenu.class.getDeclaredField("body"); bodyField.setAccessible(true);
        View body = (View) bodyField.get(menu);
        final int width = 900;
        for (int mode = 0; mode <= 2; mode++) {
          inputPrefs.edit().putInt(CoreActivity.QUICK_WEAPON_GRENADE_MODE, mode).commit();
          show.invoke(menu, 3, false);
          body.measure(View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
              View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
          body.layout(0, 0, width, body.getMeasuredHeight());
          ArrowSelector grenades = findSelector(body, activity.getString(R.string.ingame_quick_grenades));
          View row = (View) grenades.getParent();
          while (row.getParent() != body && row.getWidth() < width * 0.8f) row = (View) row.getParent();
          int top = 0;
          for (View v = row; v != body; v = (View) v.getParent()) top += v.getTop();
          Bitmap picture = Bitmap.createBitmap(width, row.getHeight() + 40, Bitmap.Config.ARGB_8888);
          Canvas canvas = new Canvas(picture);
          canvas.drawColor(0xff191f1c);
          canvas.translate(0, -top + 20);
          body.draw(canvas);
          try (FileOutputStream out = new FileOutputStream(new File(folder, language + "-grenades-" + mode + ".png"))) {
            picture.compress(Bitmap.CompressFormat.PNG, 100, out);
          }
          if (mode == 2) picture(body, width, new File(folder, language + "-controls-grenades-2.png"));
        }
        Field kind = CoreMenu.class.getDeclaredField("mapKind"); kind.setAccessible(true);
        kind.setInt(menu, ActionMap.KIND_CONTROLLER);
        show.invoke(menu, 7, false);
        picture(body, width, new File(folder, language + "-mapping.png"));
        View from = withText(body, activity.getString(R.string.ingame_act_map));
        View to = withText(body, activity.getString(R.string.ingame_act_prev_grenade));
        int top = 0, bottom = 0;
        for (View v = (View) from.getParent(); v != body; v = (View) v.getParent()) top += v.getTop();
        for (View v = (View) to.getParent(); v != body; v = (View) v.getParent()) bottom += v.getTop();
        bottom += ((View) to.getParent()).getHeight();
        Bitmap rows = Bitmap.createBitmap(width, bottom - top + 24, Bitmap.Config.ARGB_8888);
        Canvas canvas = new Canvas(rows);
        canvas.drawColor(0xff191f1c);
        canvas.translate(0, -top + 12);
        body.draw(canvas);
        try (FileOutputStream out = new FileOutputStream(new File(folder, language + "-mapping-rows.png"))) {
          rows.compress(Bitmap.CompressFormat.PNG, 100, out);
        }
      }
    }
  }

  private static void picture(View body, int width, File file) throws Exception {
    body.measure(View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
        View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
    body.layout(0, 0, width, body.getMeasuredHeight());
    Bitmap picture = Bitmap.createBitmap(width, body.getMeasuredHeight(), Bitmap.Config.ARGB_8888);
    Canvas canvas = new Canvas(picture);
    canvas.drawColor(0xff191f1c);
    body.draw(canvas);
    try (FileOutputStream out = new FileOutputStream(file)) { picture.compress(Bitmap.CompressFormat.PNG, 100, out); }
  }
  private static View withText(View view, String text) {
    if (view instanceof android.widget.TextView && text.equals(((android.widget.TextView) view).getText().toString())) return view;
    if (view instanceof android.view.ViewGroup) {
      android.view.ViewGroup group = (android.view.ViewGroup) view;
      for (int i = 0; i < group.getChildCount(); i++) {
        View found = withText(group.getChildAt(i), text);
        if (found != null) return found;
      }
    }
    return null;
  }
}
