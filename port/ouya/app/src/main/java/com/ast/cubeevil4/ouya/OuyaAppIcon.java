package com.ast.cubeevil4.ouya;

import android.app.ActivityManager;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.os.Build;

import java.util.ArrayList;
import java.util.List;

/**
 * The app icon of the player's choice (MANAGEMENT -> "App icon", 1.3.5-OUYA, as the main app's 1.3.5 AppIcon): the
 * app's entry in the app lists (on the OUYA MAKE -> SOFTWARE, on a phone its app drawer) is one of four
 * (the activity-aliases AppIcon1 .. AppIcon4 of the manifest, each with its own icon); exactly one of them is on. Each
 * carries the one intent filter OuyaActivity had before (MAIN, LAUNCHER and the OUYA's GAME), so the OUYA's PLAY finds
 * exactly one game as before; its tile there is the package's ouya_icon.png, the same for every icon. Which one is on is
 * Android's own record (kept across updates), not a setting of the app: the menu reads it from there. In the code the
 * icons count from 0 (the menu's order).
 *
 * The icon changes only while the game is not running, in OuyaRestart's process after the game's process has gone: from
 * Android 7 on, switching an entry off closes the windows of a task that the launcher opened through it (seen with the
 * main app on Android 13 and 16, about a second after the switch); so OuyaRestart removes the game's old task (Android 5
 * and later can list the app's own tasks: removeOtherTasks), switches, and opens the game again through the new entry,
 * as the launcher would. Android 4 has neither that clean-up nor the list of tasks: there the game's old task is reused
 * (FLAG_ACTIVITY_CLEAR_TASK) and takes the new entry as its start.
 */
final class OuyaAppIcon {
    private OuyaAppIcon() {}

    /** The entries' names (manifest; never renamed: Android keeps which one is on by its name). */
    static final String[] ALIASES = {"com.ast.cubeevil4.ouya.AppIcon1", "com.ast.cubeevil4.ouya.AppIcon2",
            "com.ast.cubeevil4.ouya.AppIcon3", "com.ast.cubeevil4.ouya.AppIcon4"};
    /** The menu's previews (the whole picture, also the icon itself), slot by slot (res/values/app_icons.xml). */
    static final int[] PREVIEWS = {R.drawable.app_icon_1, R.drawable.app_icon_2, R.drawable.app_icon_3,
            R.drawable.app_icon_4};
    /** OuyaRestart: the icon to switch to (0 .. 3) before the game opens again. */
    static final String NEW_ICON = "newAppIcon";

    static ComponentName entry(Context c, int index) {
        return new ComponentName(c.getPackageName(), ALIASES[index]);
    }

    /** The icon the app lists show now (0 .. 3): the entry that is on (AppIcon1 by the manifest unless switched). */
    static int current(Context c) {
        PackageManager pm = c.getPackageManager();
        for (int i = 0; i < ALIASES.length; i++) {
            int state = pm.getComponentEnabledSetting(entry(c, i));
            boolean on = state == PackageManager.COMPONENT_ENABLED_STATE_ENABLED
                    || (state == PackageManager.COMPONENT_ENABLED_STATE_DEFAULT && i == 0);
            if (on)
                return i;
        }
        return 0;
    }

    /** Turns entry `index` on and the others off, the new one first (never a moment without an entry); Android 13 and
     *  later in one call. Only while no window of the app runs from an old entry (class comment). */
    static void switchTo(Context c, int index) {
        PackageManager pm = c.getPackageManager();
        if (Build.VERSION.SDK_INT >= 33) {
            List<PackageManager.ComponentEnabledSetting> all = new ArrayList<>();
            for (int i = 0; i < ALIASES.length; i++)
                all.add(new PackageManager.ComponentEnabledSetting(entry(c, i), i == index
                        ? PackageManager.COMPONENT_ENABLED_STATE_ENABLED
                        : PackageManager.COMPONENT_ENABLED_STATE_DISABLED, PackageManager.DONT_KILL_APP));
            pm.setComponentEnabledSettings(all);
            return;
        }
        pm.setComponentEnabledSetting(entry(c, index), PackageManager.COMPONENT_ENABLED_STATE_ENABLED,
                PackageManager.DONT_KILL_APP);
        for (int i = 0; i < ALIASES.length; i++)
            if (i != index)
                pm.setComponentEnabledSetting(entry(c, i), PackageManager.COMPONENT_ENABLED_STATE_DISABLED,
                        PackageManager.DONT_KILL_APP);
    }

    /** The intent the launcher sends for the entry that is on: the restarted game's task then is the one a later start
     *  from the app list (or PLAY) brings back, no second game on top of it. */
    static Intent launchIntent(Context c) {
        return new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER).setComponent(entry(c, current(c)))
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_RESET_TASK_IF_NEEDED);
    }

    /**
     * Android 5 and later: the app's tasks except `keep` (OuyaRestart's own) go, before the game opens again through the
     * new entry. With the game's process gone its old task stays as a record (its first window was opened through the
     * old entry); the new start would take it over, and Android's clean-up of the switched-off entry would then close it
     * with the new game in it (the main app's LauncherRestartActivity, the project owner's Retroid 15.12.2026). Android 4
     * cannot list them and has no such clean-up: nothing to do there.
     */
    static void removeOtherTasks(Context c, int keep) {
        if (Build.VERSION.SDK_INT < 21)
            return;
        ActivityManager am = (ActivityManager) c.getSystemService(Context.ACTIVITY_SERVICE);
        if (am == null)
            return;
        for (ActivityManager.AppTask task : am.getAppTasks()) {
            try {
                ActivityManager.RecentTaskInfo info = task.getTaskInfo();
                @SuppressWarnings("deprecation")
                int id = Build.VERSION.SDK_INT >= 29 ? info.taskId : info.id;
                if (id != keep)
                    task.finishAndRemoveTask();
            } catch (IllegalArgumentException gone) {
                // the task went in the meantime
            }
        }
    }
}
