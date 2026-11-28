package com.ast.re4decomp;

import android.app.Activity;
import android.app.AlertDialog;
import android.app.Application;
import android.content.res.Configuration;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.view.View;
import android.view.ViewGroup;
import java.io.File;
import java.io.FileOutputStream;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Locale;
import org.junit.Assume;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.GraphicsMode;
import org.robolectric.shadows.ShadowAlertDialog;

/**
 * Pictures of the language packs in the menu (port/docs/sprachpakete.md), to show the project owner before they go
 * in: "Language packs" on Cheats & Mods without a pack and with three (one in use), an import refused, the "Game
 * language" row with the packs after the five languages, and the questions (where the pack is, its name after the
 * import, Delete). Only with the environment variable RE4_MENU_SHOTS set to a folder; RE4_MENU_SHOTS_LANGUAGES picks
 * the languages (en,de).
 */
@RunWith(org.robolectric.RobolectricTestRunner.class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = 33, application = Application.class, shadows = CoreMenuLayoutTest.Bridge.class, qualifiers = "w960dp-h540dp-land-mdpi")
public class LanguagePackShotTest {
  private List<LanguagePacks.Info> packs = Collections.emptyList();  // what the host says is imported
  private int inUse;

  private static LanguagePacks.Info pack(int id, String name, int language, int replaced, long bytes, String date) {
    LanguagePacks.Info i = new LanguagePacks.Info();
    i.id = id;
    i.name = name;
    i.source = name;
    i.imported = date;
    i.language = language;
    i.replaced = replaced;
    i.files = replaced;
    i.bytes = bytes;
    return i;
  }

  @Test public void languagePackPictures() throws Exception {
    String folder = System.getenv("RE4_MENU_SHOTS");
    Assume.assumeTrue(folder != null && !folder.isEmpty());
    String only = System.getenv("RE4_MENU_SHOTS_LANGUAGES");
    String[] languages = only != null && !only.isEmpty() ? only.split(",") : new String[] {"en", "de"};
    CoreMenu.Host host = (CoreMenu.Host) Proxy.newProxyInstance(CoreMenu.Host.class.getClassLoader(),
        new Class<?>[] {CoreMenu.Host.class}, (proxy, method, args) -> {
          switch (method.getName()) {
            case "languagePacks": return packs;
            case "languagePackInUse": return inUse;
            case "gameLanguageOf": {
              int choice = (Integer) args[0];
              for (LanguagePacks.Info i : packs) if (i.choice() == choice) return i.language | 0x100 | i.id << 12;
              return choice;
            }
            case "leaveLanguagePack": ((Runnable) args[0]).run(); return null;
            default: break;
          }
          return method.getReturnType() == boolean.class ? Boolean.TRUE
              : method.getReturnType() == float.class ? (Object) 1f : method.getReturnType() == int.class ? (Object) 0
              : method.getReturnType() == double.class ? (Object) 60.0 : null;
        });
    new File(folder).mkdirs();
    Method show = CoreMenu.class.getDeclaredMethod("showPage", int.class, boolean.class);
    show.setAccessible(true);
    List<LanguagePacks.Info> three = new ArrayList<>();
    three.add(pack(1, "Português (BR)", 5, 315, 631359056L, "2026-11-26 19:43"));
    three.add(pack(2, "日本語", LanguagePacks.JAPANESE, 150, 46792704L, "2026-11-28 21:21"));
    three.add(pack(3, "한국어", LanguagePacks.JAPANESE, 413, 748683264L, "2026-11-28 21:20"));
    LanguagePacks.Info korean = three.get(2);
    for (String language : languages) {
      try (var controller = Robolectric.buildActivity(Activity.class).create()) {
        Activity activity = controller.get();
        Configuration config = new Configuration(activity.getResources().getConfiguration());
        config.setLocale(Locale.forLanguageTag(language));
        activity.getResources().updateConfiguration(config, activity.getResources().getDisplayMetrics());
        CoreMenuLayoutTest.setVersion(activity, "1.1.9-core");
        CoreMenu menu = new CoreMenu(activity, host, false, 1920, 1080);
        Field bodyField = CoreMenu.class.getDeclaredField("body");
        bodyField.setAccessible(true);
        View body = (View) bodyField.get(menu);
        String heading = activity.getString(R.string.ingame_lang_packs);
        // 1 no pack, 2 three packs (Korean in use), 3 an import refused
        packs = Collections.emptyList();
        inUse = 0;
        show.invoke(menu, 5, false);
        part(body, heading, null, 900, new File(folder, language + "-1-packs-none.png"));
        packs = three;
        inUse = korean.id;
        show.invoke(menu, 5, false);
        part(body, heading, null, 900, new File(folder, language + "-2-packs-three.png"));
        part(body, heading, null, 360, new File(folder, language + "-2-packs-three-360.png"));
        Field listenerField = CoreMenu.class.getDeclaredField("languageListener");
        listenerField.setAccessible(true);
        LanguagePacks.Listener listener = (LanguagePacks.Listener) listenerField.get(menu);
        listener.done(null, new LanguagePacks.PackException(LanguagePacks.NOT_EUROPEAN, "", ""));
        part(body, heading, null, 900, new File(folder, language + "-3-refused-not-european.png"));
        // 4 "Game language" with the packs after the five languages, Korean chosen (the home page)
        activity.getSharedPreferences(CoreActivity.GAME_PREFS, android.content.Context.MODE_PRIVATE).edit()
            .putInt(CoreActivity.GAME_LANGUAGE, korean.choice()).commit();
        show.invoke(menu, 0, false);
        part(body, activity.getString(R.string.ingame_game_language), null,
            900, new File(folder, language + "-4-game-language.png"));
        part(body, activity.getString(R.string.ingame_game_language), null,
            360, new File(folder, language + "-4-game-language-360.png"));
        // 5 the questions: where the pack is, its name after the import (Japanese mode), Delete (the one in use)
        ask(menu, "askLanguageSource", new Class<?>[] {}, new Object[] {}, config,
            new File(folder, language + "-5-ask-source.png"));
        ask(menu, "askLanguageName", new Class<?>[] {LanguagePacks.Info.class}, new Object[] {korean}, config,
            new File(folder, language + "-6-imported-name.png"));
        ask(menu, "askDeleteLanguagePack", new Class<?>[] {LanguagePacks.Info.class}, new Object[] {korean}, config,
            new File(folder, language + "-7-ask-delete.png"));
      }
    }
  }

  /** The menu's question from `method`, as Android shows it, 500 px wide. */
  private static void ask(CoreMenu menu, String method, Class<?>[] types, Object[] args, Configuration config, File file)
      throws Exception {
    Method m = CoreMenu.class.getDeclaredMethod(method, types);
    m.setAccessible(true);
    m.invoke(menu, args);
    TestLooper.idle();
    AlertDialog dialog = (AlertDialog) ShadowAlertDialog.getLatestAlertDialog();
    View decor = dialog.getWindow().getDecorView();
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
    try (FileOutputStream out = new FileOutputStream(file)) {
      picture.compress(Bitmap.CompressFormat.PNG, 100, out);
    }
    dialog.dismiss();
  }

  /** The page from the heading titled `from` up to the heading titled `to` (null: the next heading or the page's end),
   *  `width` px wide. */
  private static void part(View body, String from, String to, int width, File file) throws Exception {
    body.measure(View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
        View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
    body.layout(0, 0, width, body.getMeasuredHeight());
    ViewGroup page = (ViewGroup) body;
    int top = -1, bottom = body.getMeasuredHeight();
    for (int i = 0; i < page.getChildCount(); i++) {
      View child = page.getChildAt(i);
      if (!(child instanceof CoreMenu.Heading)) continue;
      String title = ((CoreMenu.Heading) child).title();
      if (top < 0 && title.equalsIgnoreCase(from)) top = child.getTop();
      else if (top >= 0 && (to == null || title.equalsIgnoreCase(to))) {
        bottom = child.getTop();
        break;
      }
    }
    org.junit.Assert.assertTrue("heading " + from, top >= 0);
    Bitmap picture = Bitmap.createBitmap(width, bottom - top, Bitmap.Config.ARGB_8888);
    Canvas canvas = new Canvas(picture);
    canvas.drawColor(0xff191f1c);
    canvas.translate(0, -top);
    body.draw(canvas);
    try (FileOutputStream out = new FileOutputStream(file)) {
      picture.compress(Bitmap.CompressFormat.PNG, 100, out);
    }
  }
}
