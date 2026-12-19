package com.ast.re4decomp;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.app.AlertDialog;
import android.app.Application;
import android.content.ComponentName;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.pm.ActivityInfo;
import android.content.pm.ResolveInfo;
import android.content.res.Configuration;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.GraphicsMode;

/**
 * MANAGEMENT -> "App icon" (1.3.5). Checks the row (four cells, the icon on now lit, the others asking first), AppIcon's
 * switch, the manifest's four launcher entries and the project owner's pictures behind them; with the environment
 * variable RE4_ICON_SHOTS set to a folder it also draws the section, the main page's title and the question in every
 * language (PNG).
 */
@RunWith(org.robolectric.RobolectricTestRunner.class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = 33, application = Application.class, shadows = CoreMenuLayoutTest.Bridge.class, qualifiers = "w960dp-h540dp-land-mdpi")
public class AppIconShotTest {
  static CoreMenu.Host host(int[] chosen) {
    return (CoreMenu.Host) Proxy.newProxyInstance(CoreMenu.Host.class.getClassLoader(), new Class<?>[] {CoreMenu.Host.class},
        (proxy, method, args) -> {
          if (method.getName().equals("appIconChanged")) { chosen[0] = (Integer) args[0]; return null; }
          if (method.getName().equals("recordingMode")) return false;
          return method.getReturnType() == boolean.class ? Boolean.TRUE
              : method.getReturnType() == float.class ? (Object) 1f : method.getReturnType() == int.class ? (Object) 0
              : method.getReturnType() == double.class ? (Object) 60.0 : null;
        });
  }

  static void cells(View v, List<Button> out, String prefix) {
    if (v instanceof Button && v.getContentDescription() != null && v.getContentDescription().toString().startsWith(prefix)) out.add((Button) v);
    if (v instanceof ViewGroup) for (int i = 0; i < ((ViewGroup) v).getChildCount(); i++) cells(((ViewGroup) v).getChildAt(i), out, prefix);
  }
  static void headings(View v, List<CoreMenu.Heading> out) {
    if (v instanceof CoreMenu.Heading) out.add((CoreMenu.Heading) v);
    if (v instanceof ViewGroup) for (int i = 0; i < ((ViewGroup) v).getChildCount(); i++) headings(((ViewGroup) v).getChildAt(i), out);
  }
  static int topIn(View v, View ancestor) {
    int y = 0;
    for (View p = v; p != ancestor && p != null; p = (View) p.getParent()) y += p.getTop();
    return y;
  }

  @Test public void rowSwitchAndPictures() throws Exception {
    String folder = System.getenv("RE4_ICON_SHOTS");
    String only = System.getenv("RE4_ICON_SHOTS_LANGUAGES");
    String[] languages = folder == null || folder.isEmpty() ? new String[] {"en"}
        : only != null && !only.isEmpty() ? only.split(",")
        : new String[] {"en", "de", "es", "fr", "it", "pt", "ru", "ar", "zh", "hi", "in"};
    if (folder != null && !folder.isEmpty()) new File(folder).mkdirs();
    Method show = CoreMenu.class.getDeclaredMethod("showPage", int.class, boolean.class); show.setAccessible(true);
    for (String language : languages) {
      for (int current : new int[] {0, 2}) {
        try (var controller = Robolectric.buildActivity(Activity.class).create()) {
          Activity activity = controller.get();
          Configuration config = new Configuration(activity.getResources().getConfiguration());
          config.setLocale(Locale.forLanguageTag(language));
          activity.getResources().updateConfiguration(config, activity.getResources().getDisplayMetrics());
          CoreMenuLayoutTest.setVersion(activity, "1.3.5-core");
          // the launcher's entry that is on (Android's record, as after a switch)
          AppIcon.switchTo(activity, current);
          assertEquals(current, AppIcon.current(activity));
          int[] chosen = {-1};
          CoreMenu menu = new CoreMenu(activity, host(chosen), false, 1920, 1080);
          Field rootField = CoreMenu.class.getDeclaredField("root"); rootField.setAccessible(true);
          Field bodyField = CoreMenu.class.getDeclaredField("body"); bodyField.setAccessible(true);
          View root = (View) rootField.get(menu), body = (View) bodyField.get(menu);
          root.setLayoutDirection(config.getLayoutDirection());
          show.invoke(menu, 6 /* MANAGEMENT */, false);
          int width = 900;
          body.measure(View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
              View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
          body.layout(0, 0, width, body.getMeasuredHeight());
          List<Button> row = new ArrayList<>();
          cells(body, row, activity.getString(R.string.ingame_app_icon_number).replace("%1$d", "").trim());
          assertEquals("four icons", 4, row.size());
          for (int i = 0; i < 4; i++) assertEquals("lit: the one on", i == current, row.get(i).isSelected());
          // all four in one row, the same size
          for (Button b : row) { assertEquals(row.get(0).getTop(), b.getTop()); assertEquals(row.get(0).getWidth(), b.getWidth()); }
          String tag = language + "-icon" + current;
          if (folder != null && !folder.isEmpty()) {
            // the focus on the next icon (the controller), to show its look beside the lit one
            int focus = (current + 1) % 4;
            row.get(focus).setFocusableInTouchMode(true);
            row.get(focus).requestFocus();
            List<CoreMenu.Heading> hs = new ArrayList<>();
            headings(body, hs);
            int from = -1, to = body.getHeight();
            String title = activity.getString(R.string.ingame_app_icon).toUpperCase(Locale.getDefault());
            for (int i = 0; i < hs.size(); i++) {
              if (hs.get(i).title().equals(title)) {
                // from the section before it (shader cache) to the end of the page: where the row sits
                from = topIn(hs.get(Math.max(0, i - 1)), body);
              }
            }
            assertTrue("the App icon heading", from >= 0);
            Bitmap page = Bitmap.createBitmap(width, body.getHeight(), Bitmap.Config.ARGB_8888);
            Canvas canvas = new Canvas(page);
            canvas.drawColor(0xff191f1c);
            body.draw(canvas);
            Bitmap part = Bitmap.createBitmap(page, 0, from, width, to - from);
            try (FileOutputStream out = new FileOutputStream(new File(folder, tag + "-management.png"))) {
              part.compress(Bitmap.CompressFormat.PNG, 100, out);
            }
            try (FileOutputStream out = new FileOutputStream(new File(folder, tag + "-management-whole.png"))) {
              page.compress(Bitmap.CompressFormat.PNG, 100, out);
            }
            row.get(focus).clearFocus();
          }
          // a touch on the lit one does nothing, on another one: the question, "Restart" hands the choice over
          row.get(current).performClick();
          assertEquals(null, menu.lastAppIconQuestion);
          int other = current == 0 ? 3 : 0;
          row.get(other).performClick();
          AlertDialog ask = menu.lastAppIconQuestion;
          assertNotNull("asks first", ask);
          TestLooper.idle();
          if (folder != null && !folder.isEmpty()) {
            View decor = ask.getWindow().getDecorView();
            int w = 640;
            decor.measure(View.MeasureSpec.makeMeasureSpec(w, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
            decor.layout(0, 0, w, decor.getMeasuredHeight());
            Bitmap pic = Bitmap.createBitmap(w, decor.getMeasuredHeight(), Bitmap.Config.ARGB_8888);
            Canvas canvas = new Canvas(pic);
            canvas.drawColor(0xff191f1c);
            decor.draw(canvas);
            try (FileOutputStream out = new FileOutputStream(new File(folder, tag + "-question-to" + other + ".png"))) {
              pic.compress(Bitmap.CompressFormat.PNG, 100, out);
            }
          }
          ask.getButton(AlertDialog.BUTTON_POSITIVE).performClick();
          TestLooper.idle();
          assertEquals("Restart hands the icon over", other, chosen[0]);
          // the main page's title shows the icon that is on
          if (folder != null && !folder.isEmpty()) {
            show.invoke(menu, 0 /* HOME */, false);
            root.measure(View.MeasureSpec.makeMeasureSpec(900, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(600, View.MeasureSpec.EXACTLY));
            root.layout(0, 0, 900, 600);
            View header = ((ViewGroup) root).getChildAt(0);
            int height = header.getBottom() + 12;
            Bitmap pic = Bitmap.createBitmap(900, height, Bitmap.Config.ARGB_8888);
            Canvas canvas = new Canvas(pic);
            canvas.drawColor(0xff191f1c);
            canvas.save(); canvas.clipRect(0, 0, 900, height); root.draw(canvas); canvas.restore();
            try (FileOutputStream out = new FileOutputStream(new File(folder, tag + "-title.png"))) {
              pic.compress(Bitmap.CompressFormat.PNG, 100, out);
            }
          }
        }
      }
    }
  }

  /** The switch: the new entry on, every other one off; the launcher's intent names the one on. */
  @Test public void switchTurnsExactlyOneOn() {
    try (var controller = Robolectric.buildActivity(Activity.class).create()) {
      Activity a = controller.get();
      assertEquals("the default from the start", 0, AppIcon.current(a));
      for (int pick : new int[] {3, 1, 0, 2}) {
        AppIcon.switchTo(a, pick);
        for (int i = 0; i < AppIcon.ALIASES.length; i++) {
          int state = a.getPackageManager().getComponentEnabledSetting(AppIcon.entry(a, i));
          assertEquals(AppIcon.ALIASES[i], i == pick ? PackageManager.COMPONENT_ENABLED_STATE_ENABLED
              : PackageManager.COMPONENT_ENABLED_STATE_DISABLED, state);
        }
        assertEquals(pick, AppIcon.current(a));
        Intent launch = AppIcon.launchIntent(a);
        assertEquals(new ComponentName(a.getPackageName(), AppIcon.ALIASES[pick]), launch.getComponent());
        assertTrue(launch.hasCategory(Intent.CATEGORY_LAUNCHER));
      }
    }
  }

  /** The manifest: four entries of the start screen in the menu's order, only the first on from the start, each with
   *  its own icon (app_icon_N), all with the launcher's and the TV's category; the app's own icon is icon 1's. */
  @Test public void fourLauncherEntries() throws Exception {
    try (var controller = Robolectric.buildActivity(Activity.class).create()) {
      Activity a = controller.get();
      PackageManager pm = a.getPackageManager();
      int[] icons = {R.drawable.app_icon_1, R.drawable.app_icon_2, R.drawable.app_icon_3, R.drawable.app_icon_4};
      for (int i = 0; i < AppIcon.ALIASES.length; i++) {
        assertEquals("com.ast.re4decomp.AppIcon" + (i + 1), AppIcon.ALIASES[i]);
        ActivityInfo info = pm.getActivityInfo(AppIcon.entry(a, i), PackageManager.MATCH_DISABLED_COMPONENTS);
        assertEquals(AppIcon.ALIASES[i], MainActivity.class.getName(), info.targetActivity);
        assertEquals(AppIcon.ALIASES[i], i == 0, info.enabled);
        assertEquals(AppIcon.ALIASES[i], a.getResources().getResourceEntryName(resolved(a, icons[i])),
            a.getResources().getResourceEntryName(resolved(a, info.icon)));
        assertEquals(AppIcon.ALIASES[i], R.drawable.tv_banner, info.banner);
      }
      assertEquals("the app's icon: the default's", a.getResources().getResourceEntryName(resolved(a, R.drawable.app_icon_1)),
          a.getResources().getResourceEntryName(resolved(a, a.getApplicationInfo().icon)));
      // the launcher finds exactly the entry that is on
      for (int pick : new int[] {0, 2}) {
        AppIcon.switchTo(a, pick);
        Intent main = new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER).setPackage(a.getPackageName());
        List<ResolveInfo> found = pm.queryIntentActivities(main, 0);
        assertEquals(1, found.size());
        assertEquals(AppIcon.ALIASES[pick], found.get(0).activityInfo.name);
      }
    }
  }

  /** A resource after its aliases (res/values/app_icons.xml; the manifest may hold either). */
  static int resolved(Activity a, int id) {
    android.util.TypedValue v = new android.util.TypedValue();
    a.getResources().getValue(id, v, true);
    return v.resourceId != 0 ? v.resourceId : id;
  }

  /** This flavour (core) has the choice: the menu's previews are the owner's four pictures (256, each its own); the
   *  launcher icons of all four entries are theirs, not the 1.3.4 cube's. */
  @Test public void theOwnersPictures() {
    try (var controller = Robolectric.buildActivity(Activity.class).create()) {
      Activity a = controller.get();
      assertTrue("the choice is offered", a.getResources().getBoolean(R.bool.app_icon_choice));
      assertTrue(AppIcon.offered(a));
      List<Integer> middles = new ArrayList<>();
      for (int i = 0; i < AppIcon.PREVIEWS.length; i++) {
        Bitmap b = BitmapFactory.decodeResource(a.getResources(), AppIcon.PREVIEWS[i]);
        assertNotNull("preview " + (i + 1), b);
        assertEquals("preview " + (i + 1), 256, b.getWidth());
        assertEquals(b.getWidth(), b.getHeight());
        int c = b.getPixel(b.getWidth() / 2, b.getHeight() / 3);
        assertTrue("preview " + (i + 1) + " differs from the others", !middles.contains(c));
        middles.add(c);
      }
      for (int id : new int[] {R.drawable.app_icon_1, R.drawable.app_icon_2, R.drawable.app_icon_3, R.drawable.app_icon_4}) {
        assertTrue(a.getResources().getResourceName(id), a.getDrawable(id).getConstantState()
            != a.getDrawable(R.drawable.ic_launcher).getConstantState());
      }
    }
  }

  /** 1.3.7 (the owner, 19.12.2026): icon 3 is the app's own icon until 1.3.3, the crest on red, in every flavour with
   *  the choice (the Play build `car` too). The resolved pictures, not the resource names: the menu's preview 3 is the
   *  file icon_choice_crest.webp pixel for pixel, launcher icon 3 is the bitmap of that file (Android 7) and the
   *  adaptive icon with its layer; no flavour folder overrides the choice's table or pictures. */
  @Test public void iconThreeIsTheCrestInEveryFlavour() throws Exception {
    try (var controller = Robolectric.buildActivity(Activity.class).create()) {
      Activity a = controller.get();
      Bitmap preview = BitmapFactory.decodeResource(a.getResources(), AppIcon.PREVIEWS[2]);
      Bitmap file = BitmapFactory.decodeFile("src/iconChoice/res/drawable-nodpi/icon_choice_crest.webp");
      assertNotNull(preview);
      assertNotNull(file);
      assertTrue("preview 3 is the crest's file", preview.sameAs(file));
      // red ground: the crest's corners
      int corner = preview.getPixel(4, 4);
      assertTrue(Integer.toHexString(corner), android.graphics.Color.red(corner) > 120
          && android.graphics.Color.green(corner) < 60 && android.graphics.Color.blue(corner) < 60);
    }
    String launcher = new String(Files.readAllBytes(new File("src/iconChoice/res/drawable/ic_launcher_crest.xml").toPath()),
        StandardCharsets.UTF_8);
    String adaptive = new String(Files.readAllBytes(new File("src/iconChoice/res/drawable-v26/ic_launcher_crest.xml").toPath()),
        StandardCharsets.UTF_8);
    String choice = new String(Files.readAllBytes(new File("src/iconChoice/res/values/app_icons.xml").toPath()), StandardCharsets.UTF_8);
    assertTrue(launcher.contains("android:src=\"@drawable/icon_choice_crest\""));
    assertTrue(adaptive.contains("android:drawable=\"@drawable/icon_choice_crest_layer\""));
    assertTrue(choice.contains("<drawable name=\"app_icon_3\">@drawable/ic_launcher_crest</drawable>"));
    assertTrue(choice.contains("<drawable name=\"app_icon_preview_3\">@drawable/icon_choice_crest</drawable>"));
    assertTrue(new File("src/iconChoice/res/drawable-nodpi/icon_choice_crest_layer.webp").isFile());
    // every flavour has the choice, and no flavour's own folder has pictures or a table of its own for it
    String gradle = new String(Files.readAllBytes(new File("build.gradle").toPath()), StandardCharsets.UTF_8);
    assertTrue(gradle.contains("def ICON_CHOICE_FLAVOURS = ['classic', 'core', 'car', 'sideload']"));
    for (String flavour : new String[] {"classic", "core", "car", "sideload"}) {
      File res = new File("src/" + flavour + "/res");
      List<File> files = new ArrayList<>();
      if (res.isDirectory()) {
        try (var walk = Files.walk(res.toPath())) {
          walk.filter(Files::isRegularFile).forEach(f -> files.add(f.toFile()));
        }
      }
      for (File f : files) {
        String name = f.getName();
        assertTrue(f.getPath(), !name.startsWith("icon_choice_") && !name.startsWith("ic_launcher_")
            && !name.equals("app_icons.xml"));
      }
    }
  }

  /** The switch for a flavour without the owner's icons (app/build.gradle ICON_CHOICE_FLAVOURS): main's values show the
   *  1.3.4 cube for every entry and hide the row; src/iconChoice's values (only in the listed flavours)
   *  override exactly these. */
  @Test public void flavoursWithoutTheChoice() throws Exception {
    String main = new String(Files.readAllBytes(new File("src/main/res/values/app_icons.xml").toPath()), StandardCharsets.UTF_8);
    String choice = new String(Files.readAllBytes(new File("src/iconChoice/res/values/app_icons.xml").toPath()), StandardCharsets.UTF_8);
    assertTrue(main.contains("<bool name=\"app_icon_choice\">false</bool>"));
    assertTrue(choice.contains("<bool name=\"app_icon_choice\">true</bool>"));
    for (int n = 1; n <= 4; n++) {
      assertTrue(main.contains("<drawable name=\"app_icon_" + n + "\">@drawable/ic_launcher</drawable>"));
      assertTrue(main.contains("<drawable name=\"app_icon_preview_" + n + "\">@drawable/icon_cubeevil4</drawable>"));
      assertTrue(choice.contains("<drawable name=\"app_icon_" + n + "\">"));
      assertTrue(choice.contains("<drawable name=\"app_icon_preview_" + n + "\">"));
    }
    String gradle = new String(Files.readAllBytes(new File("build.gradle").toPath()), StandardCharsets.UTF_8);
    assertTrue(gradle.contains("ICON_CHOICE_FLAVOURS.each { getByName(it).res.srcDir 'src/iconChoice/res' }"));
  }
}
