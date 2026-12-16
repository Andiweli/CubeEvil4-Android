package com.ast.cubeevil4.ouya;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.os.Handler;

import java.io.File;

/**
 * Starts the app again after the game ended ("Import other discs", "Delete All Data", a new app icon): the game core
 * cannot start a second time in one process, so the app's process ends and this window, in a process of its own
 * (":restart"), waits until it is gone and opens OuyaActivity anew. Until 15.11.2026 an alarm did that; on the OUYA it
 * left the player in Android's menu (report of the project owner), and Android 10 and later do not let an alarm open a
 * window of an app in the background at all. An activity in the foreground may open one.
 *
 * A new app icon (MANAGEMENT -> App icon, 1.3.5-OUYA, OuyaAppIcon) is switched here, with the game's process gone, and
 * the game opens again through the new icon's entry as the launcher would open it. For that this window comes in a task
 * of its own (FLAG_ACTIVITY_NEW_TASK and its own task affinity, manifest), which the switch does not touch; for the other
 * restarts it stays in the game's task as before.
 */
public class OuyaRestart extends Activity {
    static final String PID = "pid";

    private final Handler handler = new Handler();
    private int tries;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        final int pid = getIntent().getIntExtra(PID, -1);
        final int icon = getIntent().getIntExtra(OuyaAppIcon.NEW_ICON, -1);
        handler.post(new Runnable() {
            @Override
            public void run() {
                // the old process gone (or after 5 s anyway): the app anew
                if (pid > 0 && new File("/proc/" + pid).exists() && tries++ < 50) {
                    handler.postDelayed(this, 100);
                    return;
                }
                Intent start;
                if (icon >= 0 && icon < OuyaAppIcon.ALIASES.length) {
                    OuyaAppIcon.removeOtherTasks(OuyaRestart.this, getTaskId());
                    OuyaAppIcon.switchTo(OuyaRestart.this, icon);
                    start = OuyaAppIcon.launchIntent(OuyaRestart.this);
                } else {
                    start = new Intent(OuyaRestart.this, OuyaActivity.class);
                }
                start.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TASK);
                startActivity(start);
                finish();
                overridePendingTransition(0, 0);
                handler.postDelayed(new Runnable() {
                    @Override
                    public void run() {
                        android.os.Process.killProcess(android.os.Process.myPid());
                    }
                }, 500);
            }
        });
    }
}
