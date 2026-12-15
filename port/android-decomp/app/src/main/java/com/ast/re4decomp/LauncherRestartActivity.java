package com.ast.re4decomp;
import android.app.Activity;
import android.app.ActivityManager;
import android.content.Intent;
import android.os.Build;
import android.os.Bundle;
import android.os.Process;
import android.os.SystemClock;
import java.io.File;

/**
 * The way back to the start screen from a running game (Management -> "Import other discs", the disc problems;
 * wish of the project owner, 06.11.2026: with both discs imported the launcher started the game at once, and the
 * game only ended, so another release could not be imported over the discs). The core cannot be restarted inside
 * the process that ran it: this activity runs in a process of its own (":restart", manifest), ends the game's
 * process (GAME_PID), waits until it is gone and opens MainActivity in a new process with
 * MainActivity.SHOW_LAUNCHER, which keeps it from starting the game again at once. Then it ends its own process.
 * Discs, saves, the memory card and the settings stay (they are files of the app).
 */
public final class LauncherRestartActivity extends Activity {
  /** The game's process (android.os.Process.myPid() there). */
  static final String GAME_PID = "gamePid";
  /** Back into the game instead of the start screen (the menu's renderer, port/docs/vulkan-bauplan.md E7). */
  static final String BACK_TO_GAME = "backToGame";
  /** How long the game's process may take to go (in steps of 20 ms). */
  private static final int WAIT_STEPS = 100;

  @Override protected void onCreate(Bundle state) {
    super.onCreate(state);
    int pid = getIntent().getIntExtra(GAME_PID, 0);
    if (pid > 0 && pid != Process.myPid()) {
      Process.killProcess(pid);
      // until it is gone, so Android starts the launcher in a new process (the core process ends with it)
      File proc = new File("/proc/" + pid);
      for (int i = 0; i < WAIT_STEPS && proc.exists(); i++) SystemClock.sleep(20);
    }
    final boolean toGame = getIntent().getBooleanExtra(BACK_TO_GAME, false);
    // a new app icon (MANAGEMENT -> App icon, 1.3.5) is switched here, with the game's process gone, and the game
    // opens again through the new icon's entry as the launcher would open it (AppIcon)
    int icon = getIntent().getIntExtra(AppIcon.NEW_ICON, -1);
    if (icon >= 0 && icon < AppIcon.ALIASES.length) {
      removeOtherTasks();
      AppIcon.switchTo(this, icon);
      startActivity(AppIcon.launchIntent(this).putExtra(MainActivity.SHOW_LAUNCHER, !toGame)
          .addFlags(Intent.FLAG_ACTIVITY_CLEAR_TASK));
    } else {
      startActivity(new Intent(this, MainActivity.class).putExtra(MainActivity.SHOW_LAUNCHER, !toGame)
          .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TASK));
    }
    finish();
    overridePendingTransition(0, 0);
    Runtime.getRuntime().exit(0);
  }

  /**
   * The game's old task goes before the game opens again through the new icon. With the game's process gone that task
   * stays (its first window, opened by the launcher through the old icon's entry, is kept as a record), and the new
   * start would take it over (FLAG_ACTIVITY_CLEAR_TASK reuses it). Android's clean-up of the switched-off entry comes
   * with its "package changed" notice, about a second after the switch, and closes that task with the new game in it
   * ("disabled-package"; the project owner's Retroid 15.12.2026: back on the launcher after a second; emulator,
   * Android 13 and 16). A task of its own, started after this, is not touched.
   */
  private void removeOtherTasks() {
    ActivityManager am = (ActivityManager) getSystemService(ACTIVITY_SERVICE);
    if (am == null) return;
    for (ActivityManager.AppTask task : am.getAppTasks()) {
      try {
        ActivityManager.RecentTaskInfo info = task.getTaskInfo();
        @SuppressWarnings("deprecation")
        int id = Build.VERSION.SDK_INT >= 29 ? info.taskId : info.id;
        if (id != getTaskId()) task.finishAndRemoveTask();
      } catch (IllegalArgumentException gone) {
        // the task went in the meantime
      }
    }
  }
}
