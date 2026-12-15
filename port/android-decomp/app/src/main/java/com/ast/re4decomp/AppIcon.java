package com.ast.re4decomp;

import android.app.UiModeManager;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.res.Configuration;
import android.os.Build;
import java.util.ArrayList;
import java.util.List;

/**
 * The app icon of the player's choice (MANAGEMENT -> "App icon", 1.3.5; study reports\app-icon-choice-2026-12.md). The
 * launcher shows one of four entries of the start screen (the activity-aliases AppIcon1 .. AppIcon4 of the manifest,
 * each with its own icon); exactly one of them is on. Which one is on Android's own record (kept across updates), not a
 * setting of the app: the menu reads it from there. In the code the icons count from 0 (the menu's order).
 *
 * Switching one off closes every window of a task that the launcher opened through it (seen on Android 16, also with
 * DONT_KILL_APP and with the one-call way of Android 13; it comes with Android's "package changed" notice, about a
 * second later): so the icon changes only while the game is not running, in LauncherRestartActivity's process after
 * the game's process has gone, which removes the game's old task and then opens the game again through the new entry,
 * as the launcher would, in a task of its own.
 *
 * The icons are the project owner's pictures only in the flavours with the choice (app/build.gradle,
 * ICON_CHOICE_FLAVOURS: res/values/app_icons.xml of app/src/iconChoice, the table of their order); in the others all
 * four entries show the 1.3.4 cube and the menu hides the row (R.bool.app_icon_choice). Icon 1 is the default in every
 * flavour (the owner, 15.12.2026: the cube left the choice).
 */
final class AppIcon {
  private AppIcon() {}

  /** The entries' names (manifest; never renamed: Android keeps which one is on by its name). */
  static final String[] ALIASES = {"com.ast.re4decomp.AppIcon1", "com.ast.re4decomp.AppIcon2",
      "com.ast.re4decomp.AppIcon3", "com.ast.re4decomp.AppIcon4"};
  /** The menu's previews (the whole picture, the launcher icon of Android 7), slot by slot (res/values/app_icons.xml). */
  static final int[] PREVIEWS = {R.drawable.app_icon_preview_1, R.drawable.app_icon_preview_2,
      R.drawable.app_icon_preview_3, R.drawable.app_icon_preview_4};
  /** LauncherRestartActivity: the icon to switch to (0 .. 3) before the game opens again. */
  static final String NEW_ICON = "newAppIcon";

  static ComponentName entry(Context c, int index) { return new ComponentName(c.getPackageName(), ALIASES[index]); }

  /** The icon the launcher shows now (0 .. 3): the entry that is on (AppIcon1 by the manifest unless switched). */
  static int current(Context c) {
    PackageManager pm = c.getPackageManager();
    for (int i = 0; i < ALIASES.length; i++) {
      int state = pm.getComponentEnabledSetting(entry(c, i));
      boolean on = state == PackageManager.COMPONENT_ENABLED_STATE_ENABLED
          || (state == PackageManager.COMPONENT_ENABLED_STATE_DEFAULT && i == 0);
      if (on) return i;
    }
    return 0;
  }

  /** Whether the menu offers the choice here: in the flavours with the other icons (R.bool.app_icon_choice), and not on
   *  Android TV (it shows the banner, the same for every icon). */
  static boolean offered(Context c) {
    if (!c.getResources().getBoolean(R.bool.app_icon_choice)) return false;
    UiModeManager ui = (UiModeManager) c.getSystemService(Context.UI_MODE_SERVICE);
    return ui == null || ui.getCurrentModeType() != Configuration.UI_MODE_TYPE_TELEVISION;
  }

  /** Turns entry `index` on and the others off, the new one first (never a moment without an icon); Android 13 and
   *  later in one call. Only while no window of the app runs from an old entry (class comment). */
  static void switchTo(Context c, int index) {
    PackageManager pm = c.getPackageManager();
    if (Build.VERSION.SDK_INT >= 33) {
      List<PackageManager.ComponentEnabledSetting> all = new ArrayList<>();
      for (int i = 0; i < ALIASES.length; i++) {
        all.add(new PackageManager.ComponentEnabledSetting(entry(c, i), i == index
            ? PackageManager.COMPONENT_ENABLED_STATE_ENABLED : PackageManager.COMPONENT_ENABLED_STATE_DISABLED,
            PackageManager.DONT_KILL_APP));
      }
      pm.setComponentEnabledSettings(all);
      return;
    }
    pm.setComponentEnabledSetting(entry(c, index), PackageManager.COMPONENT_ENABLED_STATE_ENABLED,
        PackageManager.DONT_KILL_APP);
    for (int i = 0; i < ALIASES.length; i++) {
      if (i != index) pm.setComponentEnabledSetting(entry(c, i), PackageManager.COMPONENT_ENABLED_STATE_DISABLED,
          PackageManager.DONT_KILL_APP);
    }
  }

  /** The intent the launcher sends for the icon that is on: the restarted game's task then is the one a later tap on
   *  the icon brings back (no second start screen on top of it). */
  static Intent launchIntent(Context c) {
    return new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER).setComponent(entry(c, current(c)))
        .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_RESET_TASK_IF_NEEDED);
  }
}
