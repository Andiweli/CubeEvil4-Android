package com.ast.cubeevil4.ouya;

import android.app.Activity;
import android.content.DialogInterface;
import android.content.SharedPreferences;
import android.graphics.Color;
import android.opengl.GLSurfaceView;
import android.os.Bundle;
import android.os.Environment;
import android.os.Handler;
import android.view.Gravity;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.TextView;

import com.ast.re4decomp.disc.DiscInstaller;
import com.ast.re4decomp.disc.GameCubeDisc;

import java.io.File;
import java.util.Locale;

import javax.microedition.khronos.egl.EGLConfig;
import javax.microedition.khronos.opengles.GL10;

/**
 * The OUYA app (stage O3 of port/docs/ouya-machbarkeit.md): the game core in a process of its own, its
 * picture through the GLES 2 renderer in the light version's settings, the OUYA controller as the
 * GameCube's. Disc 1 lies in /sdcard/RE4-OUYA/disc0 (port/scripts/ouya-app.ps1 copies it there), the
 * memory card goes to /sdcard/RE4-OUYA/memcard, the core's log to /sdcard/RE4-OUYA/core.log.
 *
 * Controller (as the main app's CoreInput, its default layout): O = A, A = B, U = X, Y = Y, R1 = Z,
 * L2 / R2 = L / R (analog), the left stick the main stick, the right stick the C stick, the D-pad the
 * D-pad. The OUYA has no START button: the system button's short press (MENU) is START. L3 opens the
 * app's menu (OuyaMenu, the main app's SELECT menu for the OUYA; wish of the project owner, 07.11.2026), and
 * SELECT of other controllers too (15.11.2026).
 * The picture fills the screen as the main app's default: the game's 16:9 rows (56..391).
 */
public class OuyaActivity extends Activity implements OuyaMenu.Host, OuyaInstaller.Host {
    static {
        // Android before 4.3 does not look in the app's library folder for what a library needs:
        // the C++ library first
        System.loadLibrary("c++_shared");
        System.loadLibrary("re4ouya");
    }

    /** gameLanguage: the European discs' language (2 English .. 6 Italian, RE4_GAME_LANGUAGE), 0 none. */
    static native String nativeStart(String dataDir, String libraryDir, String coreProgram, int gameLanguage);
    static native void nativeSurfaceCreated();
    static native void nativeSurfaceChanged(int width, int height);
    static native void nativeFrame();
    static native void nativePad(int buttons, int stickX, int stickY, int substickX, int substickY, int triggerL,
            int triggerR);
    static native void nativePause(boolean on);
    /** The mouse wheel's notches (up positive): the scope's and the binoculars' zoom (re4ipc_zoom). */
    static native void nativeZoom(int notches);
    /** The menu's settings (OuyaMenu.Settings): before the start for the core's start, then at once. */
    static native void nativeSettings(int resolutionEighths, boolean fastTev, int viewPercent, int potato, int aim,
            int frameSkip, int cheats, boolean gentleQte, boolean simpleLight, boolean leonJacket, boolean fastCores,
            boolean skipIntro, int sound, int laser, boolean neckBreak);
    /** The mouse in the game's title and options menus (1.1.0, runtime/mouse_menu.cpp): the pointer across the game's
     *  picture (u, v 0..1), `click` for a left click. */
    static native void nativeMouseMenu(float u, float v, boolean click);
    /** "Reload without aiming" (1.1.0, patch 0241): one reload, the game's own direct reload. */
    static native void nativeQuickReload();
    static native void nativeQteTap();
    /** The game shows a menu (the core's bit 4 of its rumble word, as the main app's input.menu()). */
    static native boolean nativeGameMenu();
    /** The minimap (1.2.0-OUYA): on or off, "Treasures and items" 0 off, 1 shown, 2 the hidden ones too. */
    static native void nativeMinimap(boolean on, int pickups, boolean enemies);
    /** "Blood Mist" (1.3.0-OUYA): the game's fog blood red, 0 off, 1 light, 2 strong (the renderer's next frame). */
    static native void nativeBloodMist(int level);
    /** "Compressed textures" (test version 1.3.9-OUYA-tex1): the GameCube's CMPR textures to the GPU as DXT1 (a new
     *  renderer at the next frame, the textures sent anew). */
    static native void nativeCompressedTextures(boolean on);
    /** The GPU has no S3TC (the renderer asked it at its start): "Compressed textures" cannot act. False before. */
    static native boolean nativeNoCompressedTextures();
    /** The own achievements (1.3.0-OUYA, the main app's CoreBridge.achievements; runtime/achievements.cpp, patch
     *  0279): op 0 the state for the overlay (bit 0 the player plays, bit 1 a cheat blocks them, bit 2 the game is
     *  marked, bits 8..15 how many wait to be shown), 1 the next one to show (its number, 0 none; arg 1 with the
     *  game's treasure chime), 3 reset all, 4 the file read again (after an import); -1 before the game runs. */
    static native int nativeAchievements(int op, int arg);
    /** The achievements' state for the list page: the text of achievements.json with "paused" and "marked"; null
     *  before the game runs. */
    static native String nativeAchievementsState();
    /** "Quick weapon switch" (1.2.0-OUYA): 0x40000000 | 1 on | 2 grenades the menu's switches; 1 next, -1 previous,
     *  101..109 the case's n-th. */
    static native void nativeQuickWeapon(int how);
    /** Its state: out[0] switches done, out[1] place, out[2] count, out[3] the gauge's left end (x 10000 of the picture's
     *  width), out[4] its lowest line (x 10 of the game's 448 rows), -1 unknown; the last weapon's name. */
    static native String nativeQuickWeaponState(int[] out);
    /** A cheat button of the menu (runtime/cheats.cpp); the answer as OuyaMenu.Host.cheatAction. */
    static native int nativeCheatAction(int what);
    /** The instant save (re4_core_instant): 0 its state, 1 save, 2 load; result, present, canSave, canLoad, room,
     *  chapter, play time, save time, saving refused here. */
    static native long[] nativeInstant(int operation);
    /** The memory card (the main app's CoreBridge.cardList ...): rows "index 	 name 	 blocks 	 save", null busy
     *  or none (nativeCardNote) */
    static native String[] nativeCardList();
    static native String nativeCardFileName(int index);
    static native byte[] nativeCardExport(int index);
    static native int nativeCardImport(byte[] gci, boolean replace);
    static native String nativeCardNote();
    /** The game starts over in the core process (0: the language stays) */
    static native void nativeRestartGame(int language);

    // GameCube buttons (PADStatus)
    static final int GC_LEFT = 0x0001, GC_RIGHT = 0x0002, GC_DOWN = 0x0004, GC_UP = 0x0008, GC_Z = 0x0010,
            GC_R = 0x0020, GC_L = 0x0040, GC_A = 0x0100, GC_B = 0x0200, GC_X = 0x0400, GC_Y = 0x0800,
            GC_START = 0x1000;

    private GLSurfaceView view;
    private TextView message;
    private volatile boolean running;
    private int keys;                       // GameCube buttons held by keys
    private float lx, ly, rx, ry, lt, rt;   // the axes
    private int hat;                        // D-pad from the hat axes (other controllers)
    private int tapped;                     // buttons pressed for a moment (the OUYA button)
    // the keyboard and the mouse (1.0.0, wish of the project owner, 17.11.2026; the main app's default keys)
    private final OuyaKeyboard keyboard = new OuyaKeyboard();
    private boolean keyboardLogged;
    private boolean quickReload;  // "Reload without aiming" (1.1.0, OuyaMenu.Settings.QUICK_RELOAD)
    private boolean reloadL1 = true;  // "Reload with L1" (1.3.7-OUYA, OuyaMenu.Settings.RELOAD_L1)
    private boolean quickWeapon;  // "Quick weapon switch" (1.2.0-OUYA, OuyaMenu.Settings.QUICK_WEAPON)
    private boolean aimCurve;     // "Aim curve" (1.2.5-OUYA, OuyaMenu.Settings.AIM_CURVE)
    private OuyaQuickWeaponLabel quickLabel;
    // (1.3.0-OUYA) the overlay of an unlocked achievement over the picture's top middle (AchievementOverlay, style B)
    private AchievementOverlay achvOverlay;
    private final int[] quickState = new int[5];
    private int menuPointerLines; // log lines of the mouse in the game's menus
    private OuyaMenu menu;                  // the app's menu while it is open
    private OuyaInstaller installer;        // the disc installer while it is shown
    private FrameLayout root;
    private boolean paused;                 // the activity is in the background
    private final Handler handler = new Handler();
    // RetroTouch (wish of the project owner, 15.11.2026): the touch controls' controller beside the real one
    private OuyaTouchControls touchControls;
    private int touchKeys;                                   // GameCube buttons held by touch
    private float touchX, touchY, lookX, lookY, cStickX, cStickY;  // -1..1, y down
    private boolean touchEditing;
    private final Runnable touchWatch = new Runnable() {
        @Override
        public void run() {
            // twice a second: a controller connected or gone shows or hides the touch controls
            if (touchControls != null)
                touchControls.update();
            handler.postDelayed(this, 500);
        }
    };
    private final Runnable untap = new Runnable() {
        @Override
        public void run() {
            tapped = 0;
            sendPad();
        }
    };

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN | WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        root = new FrameLayout(this);
        root.setBackgroundColor(Color.BLACK);
        view = new GLSurfaceView(this);
        view.setEGLContextClientVersion(2);
        view.setEGLConfigChooser(8, 8, 8, 0, 0, 0);
        view.setPreserveEGLContextOnPause(true);
        view.setRenderer(new GLSurfaceView.Renderer() {
            @Override
            public void onSurfaceCreated(GL10 gl, EGLConfig config) {
                nativeSurfaceCreated();
            }

            @Override
            public void onSurfaceChanged(GL10 gl, int width, int height) {
                nativeSurfaceChanged(width, height);
            }

            @Override
            public void onDrawFrame(GL10 gl) {
                nativeFrame();
            }
        });
        root.addView(view);
        // "Quick weapon switch" (1.2.0-OUYA): the new weapon's name to the left of the life gauge
        quickLabel = new OuyaQuickWeaponLabel(this);
        root.addView(quickLabel.view, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.WRAP_CONTENT,
                FrameLayout.LayoutParams.WRAP_CONTENT));
        achvOverlay = new AchievementOverlay(this);
        root.addView(achvOverlay, new FrameLayout.LayoutParams(1, 1, Gravity.TOP | Gravity.LEFT));
        message = new TextView(this);
        message.setTextColor(Color.WHITE);
        message.setTextSize(22);
        message.setGravity(Gravity.CENTER);
        message.setPadding(80, 80, 80, 80);
        root.addView(message, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT));
        setContentView(root);
        fullScreen();

        // the discs: installed by the app's installer (OuyaInstaller), else the developer's folder of
        // port/scripts/ouya-app.ps1 (disc 1 as /sdcard/RE4-OUYA/disc0), else the installer
        File data = OuyaInstaller.installedRoot(this);
        if (data == null) {
            File legacy = new File(Environment.getExternalStorageDirectory(), "RE4-OUYA");
            if (new File(legacy, "disc0/sys/fst.bin").isFile())
                data = legacy;
        }
        final boolean again = getSharedPreferences(OuyaInstaller.PREFS, MODE_PRIVATE).getBoolean(OuyaInstaller.AGAIN, false);
        if (data == null || again) {
            existing = data;
            message.setVisibility(View.GONE);
            installer = new OuyaInstaller(this, this, data);
            root.addView(installer, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT,
                    FrameLayout.LayoutParams.MATCH_PARENT));
            return;
        }
        startGame(data);
    }

    private File existing;  // the discs installed before, while the installer runs again

    /**
     * The whole screen (15.11.2026: on a Retroid the picture had grey stripes at its sides): the system bars hidden for
     * good (immersive, Android 4.4 and later; before only the navigation until a touch), and from Android 9 on into
     * the camera cutout. The manifest lets the window take any aspect up to 2.4 (an app for Android 4.1 got at most
     * 1.86 otherwise).
     */
    @SuppressWarnings("deprecation")
    private void fullScreen() {
        int flags = View.SYSTEM_UI_FLAG_LOW_PROFILE | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION;
        if (android.os.Build.VERSION.SDK_INT >= 19)
            flags |= View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                    | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                    | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY;
        getWindow().getDecorView().setSystemUiVisibility(flags);
        if (android.os.Build.VERSION.SDK_INT >= 28) {
            WindowManager.LayoutParams lp = getWindow().getAttributes();
            if (lp.layoutInDisplayCutoutMode != WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES) {
                lp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
                getWindow().setAttributes(lp);
            }
        }
    }

    @Override
    public void onWindowFocusChanged(boolean focus) {
        super.onWindowFocusChanged(focus);
        if (focus)
            fullScreen();
    }

    @Override
    public void cancelled() {
        getSharedPreferences(OuyaInstaller.PREFS, MODE_PRIVATE).edit().putBoolean(OuyaInstaller.AGAIN, false).apply();
        root.removeView(installer);
        installer = null;
        message.setVisibility(View.VISIBLE);
        startGame(existing);
    }

    /** The menu's "Import other discs": the game ends (its core cannot start again in this process), the app
     *  starts anew with the installer */
    @Override
    public void importDiscs() {
        getSharedPreferences(OuyaInstaller.PREFS, MODE_PRIVATE).edit().putBoolean(OuyaInstaller.AGAIN, true).commit();
        restartApp();
    }

    /** The app ends and starts again in a moment (the core cannot start a second time in this process) */
    private void restartApp() {
        restartApp(-1);
    }

    /** The menu's "App icon" (1.3.5-OUYA): the app ends, OuyaRestart switches to the new icon and opens it again */
    @Override
    public void appIconChanged(int icon) {
        restartApp(icon);
    }

    /** restartApp(), with a new app icon (0 .. 3, OuyaAppIcon) when `icon` >= 0 */
    private void restartApp(int icon) {
        // OuyaRestart (a process of its own) opens the app again once this process is gone (15.11.2026: the alarm
        // before left the OUYA in Android's menu); for a new icon in a task of its own (OuyaRestart)
        android.content.Intent start = new android.content.Intent(this, OuyaRestart.class);
        start.putExtra(OuyaRestart.PID, android.os.Process.myPid());
        if (icon >= 0)
            start.putExtra(OuyaAppIcon.NEW_ICON, icon).addFlags(android.content.Intent.FLAG_ACTIVITY_NEW_TASK);
        startActivity(start);
        overridePendingTransition(0, 0);
        finish();
        handler.postDelayed(new Runnable() {
            @Override
            public void run() {
                android.os.Process.killProcess(android.os.Process.myPid());
            }
        }, 300);
    }

    @Override
    public void installed(File data) {
        root.removeView(installer);
        installer = null;
        message.setVisibility(View.VISIBLE);
        startGame(data);
    }

    /** The European discs: the game's language, the menu's choice (OuyaMenu.Settings.GAME_LANGUAGE) or the
     *  device's (as the main app's default, CoreActivity) */
    private int gameLanguage(File data) {
        if (!GameCubeDisc.EUROPEAN.equals(DiscInstaller.release(new File(data, "disc1"))))
            return 0;
        return effectiveLanguage(OuyaMenu.Settings.gameLanguage(getSharedPreferences(OuyaMenu.Settings.PREFS,
                MODE_PRIVATE)));
    }

    /** RE4_GAME_LANGUAGE of a choice: 2 English .. 6 Italian as they are, 0 (the device's) by the device's language */
    static int effectiveLanguage(int choice) {
        if (choice >= 2 && choice <= 6)
            return choice;
        String language = Locale.getDefault().getLanguage();
        return "de".equals(language) ? 3 : "fr".equals(language) ? 4 : "es".equals(language) ? 5
                : "it".equals(language) ? 6 : 2;
    }

    private boolean european;  // the European discs are installed (the menu's game language)

    @Override
    public boolean gameLanguages() {
        return european;
    }

    @Override
    public void gameLanguageChanged(int language, boolean restart) {
        getSharedPreferences(OuyaMenu.Settings.PREFS, MODE_PRIVATE).edit().putInt(OuyaMenu.Settings.GAME_LANGUAGE,
                language).apply();
        if (restart && running)
            nativeRestartGame(effectiveLanguage(language));
    }

    private File gameData;  // the running game's data folder (the menu's MANAGEMENT)

    private void startGame(final File data) {
        // "Delete All Data" of the menu: the card and the instant save go before the core opens them
        SharedPreferences wipe = getSharedPreferences(OuyaPlayerData.PREFS, MODE_PRIVATE);
        if (wipe.getBoolean(OuyaPlayerData.WIPE_AT_START, false)) {
            android.util.Log.i("RE4OUYA", OuyaPlayerData.wipe(data));
            wipe.edit().remove(OuyaPlayerData.WIPE_AT_START).commit();
        }
        gameData = data;
        startTouch();
        final int language = gameLanguage(data);
        european = language != 0;
        message.setText("Starting the game ...");
        settingsChanged();
        new Thread(new Runnable() {
            @Override
            public void run() {
                // the core process lies among the app's libraries (Android 4.1's dladdr gives no folder); where
                // Android installed the app so that it cannot be run from there, a copy of it (CoreProgram)
                final String libraries = getApplicationInfo().nativeLibraryDir;
                final String problem = nativeStart(data.getPath(), libraries,
                        CoreProgram.place(OuyaActivity.this, libraries), language);
                runOnUiThread(new Runnable() {
                    @Override
                    public void run() {
                        if (problem.isEmpty()) {
                            running = true;
                            message.setVisibility(View.GONE);
                            quickWeaponSend();  // its switches go to the core once it runs
                            // (1.3.0-OUYA) the achievements: the disc's chalice read once, the watch for the overlay
                            new Thread(new Runnable() {
                                @Override
                                public void run() {
                                    AchievementIcon.prepare(data);
                                }
                            }, "achievements").start();
                            handler.removeCallbacks(achvWatch);
                            handler.postDelayed(achvWatch, AchievementOverlay.POLL_MS);
                        } else {
                            message.setText("The game did not start:\n\n" + problem);
                        }
                    }
                });
                // the core process ends with the thread that started it (PR_SET_PDEATHSIG goes by
                // the thread, not the process): this one stays for the app's life
                while (problem.isEmpty()) {
                    try {
                        Thread.sleep(Long.MAX_VALUE);
                    } catch (InterruptedException e) {
                        // on
                    }
                }
            }
        }, "re4-start").start();
    }

    @Override
    protected void onPause() {
        super.onPause();
        paused = true;
        view.onPause();
        nativePause(true);
        handler.removeCallbacks(touchWatch);
        handler.removeCallbacks(quickWatch);
        keyboard.reset();
        if (touchControls != null)
            touchControls.reset();
    }

    @Override
    protected void onResume() {
        super.onResume();
        paused = false;
        view.onResume();
        if (menu == null && !touchEditing) {
            nativePause(false);
        }
        if (touchControls != null)
            handler.post(touchWatch);
        if (quickWeapon && running)
            handler.postDelayed(quickWatch, OuyaQuickWeaponLabel.POLL_MS);
    }

    // --- RetroTouch (wish of the project owner, 15.11.2026) ----------------------------------------
    // For the APK on a phone or tablet with Android 4.x: the OUYA has no touch screen, the controls show only where
    // Android has one (OuyaTouchControls), by the menu's "Touch Controls".

    private void startTouch() {
        if (touchControls != null)
            return;
        SharedPreferences p = getSharedPreferences(OuyaMenu.Settings.PREFS, MODE_PRIVATE);
        touchControls = new OuyaTouchControls(this, new OuyaTouch.Input() {
            @Override
            public void touchButton(int gcBit, boolean on) {
                touchKeys = on ? touchKeys | gcBit : touchKeys & ~gcBit;
            }

            @Override
            public void touchStick(float x, float y) {
                touchX = x;
                touchY = y;
            }

            @Override
            public void touchLook(float lx, float ly, float cx, float cy) {
                lookX = lx;
                lookY = ly;
                cStickX = cx;
                cStickY = cy;
            }

            @Override
            public void touchClear() {
                touchKeys = 0;
                touchX = touchY = lookX = lookY = cStickX = cStickY = 0;
            }
        }, OuyaMenu.Settings.touchMode(p), new OuyaTouchControls.Host() {
            @Override
            public void openMenu() {
                OuyaActivity.this.openMenu();
            }

            @Override
            public void editing(boolean on) {
                // the game stands while the layout is edited
                touchEditing = on;
                if (!paused && menu == null)
                    nativePause(on);
            }

            @Override
            public void send() {
                sendPad();
            }

            @Override
            public void reload() {
                // the touch reload button (1.3.7-OUYA, the main app's 1.3.7): one reload as the keyboard's "Reload
                // without aiming" asks for it (patch 0241: the game reloads only standing or walking with a weapon
                // that can, a request lapses after half a second); not in a game menu or the app's, independent of
                // that keyboard switch
                if (!running || menu != null || nativeGameMenu())
                    return;
                nativeQuickReload();
                android.util.Log.i("RE4OUYA", "reload without aiming: touch");
            }
        });
        touchControls.setLatch(OuyaMenu.Settings.touchLatch(p));
        touchControls.setLatchB(OuyaMenu.Settings.touchLatchB(p));
        // above the picture, below the start message
        root.addView(touchControls.view(), 1, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT));
        handler.post(touchWatch);
    }

    @Override
    public boolean dispatchTouchEvent(MotionEvent event) {
        // the mouse's buttons (Android 4.1 sends a press as a touch of the mouse): the keyboard's, not RetroTouch's
        if (installer == null && OuyaKeyboard.fromMouse(event)) {
            mouseEvent(event);
            return true;
        }
        qteTap(event);
        if (touchControls == null)
            return super.dispatchTouchEvent(event);
        touchControls.before(event);
        boolean handled = super.dispatchTouchEvent(event);
        touchControls.after(event);
        return handled;
    }

    /**
     * (1.2.5, a player's wish) A finger touching down on the picture beside the touch controls presses the quick-time
     * prompt's buttons, as in the main app (CoreActivity.watchTap, CoreBridge.touchDown; runtime/qte_touch.cpp): at
     * once, any finger, a second one too (two thumbs in turn mash twice as fast). Not while the app's menu or the
     * installer is up; the core ignores it without a prompt, in sub screens and outside the game.
     */
    private void qteTap(MotionEvent e) {
        int a = e.getActionMasked();
        if (a != MotionEvent.ACTION_DOWN && a != MotionEvent.ACTION_POINTER_DOWN)
            return;
        if (!running || menu != null || installer != null || touchEditing)
            return;
        int i = e.getActionIndex();
        if (touchControls != null && touchControls.onControl(e.getX(i), e.getY(i)))
            return;
        nativeQteTap();
    }

    @Override
    public boolean touchAvailable() {
        return getPackageManager().hasSystemFeature("android.hardware.touchscreen");
    }

    @Override
    public boolean noCompressedTextures() {
        return nativeNoCompressedTextures();
    }

    @Override
    public int touchLook() {
        return touchControls == null ? TouchStyle.DEFAULT_LOOK : touchControls.look();
    }

    @Override
    public void touchSettingsChanged(int look) {
        if (touchControls == null)
            return;
        SharedPreferences p = getSharedPreferences(OuyaMenu.Settings.PREFS, MODE_PRIVATE);
        touchControls.setMode(OuyaMenu.Settings.touchMode(p));
        touchControls.setLatch(OuyaMenu.Settings.touchLatch(p));
        touchControls.setLatchB(OuyaMenu.Settings.touchLatchB(p));
        if (look != touchControls.look())
            touchControls.setLook(look);
    }

    // --- the app's menu (L3) -----------------------------------------------------------------------

    @Override
    public void settingsChanged() {
        SharedPreferences p = getSharedPreferences(OuyaMenu.Settings.PREFS, MODE_PRIVATE);
        nativeSettings(OuyaMenu.Settings.eighths(p), OuyaMenu.Settings.fastTev(p), OuyaMenu.Settings.view(p),
                OuyaMenu.Settings.potato(p), OuyaMenu.Settings.aim(p), OuyaMenu.Settings.frameSkip(p),
                OuyaMenu.Settings.cheats(p), OuyaMenu.Settings.gentleQte(p), OuyaMenu.Settings.simpleLight(p),
                OuyaMenu.Settings.leonJacket(p), OuyaMenu.Settings.fastCores(p), OuyaMenu.Settings.skipIntro(p),
                OuyaMenu.Settings.sound(p), OuyaMenu.Settings.laser(p), OuyaMenu.Settings.neckBreak(p));
        aimCurve = OuyaMenu.Settings.aimCurve(p);
        quickReload = OuyaMenu.Settings.quickReload(p);
        reloadL1 = OuyaMenu.Settings.reloadL1(p);
        nativeMinimap(OuyaMenu.Settings.minimap(p), OuyaMenu.Settings.minimapPickups(p),
                OuyaMenu.Settings.minimapEnemies(p));
        nativeBloodMist(OuyaMenu.Settings.bloodMist(p));
        nativeCompressedTextures(OuyaMenu.Settings.compressedTextures(p));
        if (running)
            quickWeaponSend();
    }

    @Override
    public int cheatAction(int what) {
        return running ? nativeCheatAction(what) : -2;
    }

    @Override
    public File gameData() {
        return running ? gameData : null;
    }

    /** "Delete All Data": the wish is kept, the app starts anew (a new core process), the next start deletes */
    @Override
    public void wipePlayerData() {
        getSharedPreferences(OuyaPlayerData.PREFS, MODE_PRIVATE).edit().putBoolean(OuyaPlayerData.WIPE_AT_START, true)
                .commit();
        restartApp();
    }

    @Override
    public void restartGame() {
        if (running)
            nativeRestartGame(0);
    }

    private void openMenu() {
        if (menu != null || !running) {
            return;
        }
        // no button stays held while the game waits; the game and its sound stop
        keys = hat = tapped = 0;
        lx = ly = rx = ry = lt = rt = 0;
        keyboard.reset();
        handler.removeCallbacks(untap);
        if (touchControls != null)
            touchControls.reset();
        sendPad();
        nativePause(true);
        menu = new OuyaMenu(this, this);
        menu.setOnDismissListener(new DialogInterface.OnDismissListener() {
            @Override
            public void onDismiss(DialogInterface dialog) {
                menu = null;
                if (!paused) {
                    nativePause(false);
                }
            }
        });
        menu.show();
    }

    // --- the controller --------------------------------------------------------------------------

    private static int buttonOf(int keyCode) {
        switch (keyCode) {
        case KeyEvent.KEYCODE_BUTTON_A: return GC_A;      // O
        case KeyEvent.KEYCODE_BUTTON_B: return GC_B;      // A
        case KeyEvent.KEYCODE_BACK: return GC_B;
        case KeyEvent.KEYCODE_BUTTON_X: return GC_X;      // U
        case KeyEvent.KEYCODE_BUTTON_Y: return GC_Y;      // Y
        case KeyEvent.KEYCODE_BUTTON_R1: return GC_Z;
        case KeyEvent.KEYCODE_BUTTON_L2: return GC_L;
        case KeyEvent.KEYCODE_BUTTON_R2: return GC_R;
        case KeyEvent.KEYCODE_BUTTON_START: return GC_START;
        case KeyEvent.KEYCODE_DPAD_UP: return GC_UP;
        case KeyEvent.KEYCODE_DPAD_DOWN: return GC_DOWN;
        case KeyEvent.KEYCODE_DPAD_LEFT: return GC_LEFT;
        case KeyEvent.KEYCODE_DPAD_RIGHT: return GC_RIGHT;
        default: return 0;
        }
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        // (1.2.10-OUYA) a numbered button of a simple USB pad as the OUYA controller's key it stands for
        event = OuyaNumberedPad.translate(event);
        if (installer != null) {
            // the installer: D-pad between its buttons, O chooses
            if (event.getKeyCode() == KeyEvent.KEYCODE_BUTTON_A)
                return super.dispatchKeyEvent(new KeyEvent(event.getDownTime(), event.getEventTime(), event.getAction(),
                        KeyEvent.KEYCODE_DPAD_CENTER, event.getRepeatCount()));
            return super.dispatchKeyEvent(event);
        }
        // the OUYA's system button (short): Android gets only its release (KEYCODE_MENU), no press;
        // START for a fifth of a second (the game reads the pad once a frame)
        if (event.getKeyCode() == KeyEvent.KEYCODE_MENU) {
            if (event.getRepeatCount() == 0) {
                tapped = GC_START;
                sendPad();
                handler.removeCallbacks(untap);
                handler.postDelayed(untap, 200);
            }
            return true;
        }
        // L3, and SELECT of other controllers (wish of the project owner, 15.11.2026; the OUYA's has none)
        if (event.getKeyCode() == KeyEvent.KEYCODE_BUTTON_THUMBL || event.getKeyCode() == KeyEvent.KEYCODE_BUTTON_SELECT) {
            if (event.getAction() == KeyEvent.ACTION_DOWN && event.getRepeatCount() == 0) {
                openMenu();
            }
            return true;
        }
        // (1.3.7-OUYA) L1, and a PS2-style pad's button 7 (OuyaNumberedPad): "Reload with L1"; the game has no use
        // for it, so it is taken with the switch off too
        if (event.getKeyCode() == KeyEvent.KEYCODE_BUTTON_L1) {
            if (event.getAction() == KeyEvent.ACTION_DOWN && event.getRepeatCount() == 0) {
                if (touchControls != null
                        && (event.getSource() & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD)
                    touchControls.controllerUsed();
                reloadL1Key();
            }
            return true;
        }
        // the keyboard and the mouse (OuyaKeyboard): a BACK made from the mouse's right button is that button
        final boolean down = event.getAction() == KeyEvent.ACTION_DOWN;
        if (event.getKeyCode() == KeyEvent.KEYCODE_BACK && OuyaKeyboard.fromMouse(event)) {
            if (event.getRepeatCount() == 0 && keyboard.rightButton(down))
                keyboardChanged();
            return true;
        }
        if (OuyaKeyboard.menuKey(event.getKeyCode())) {
            if (down && event.getRepeatCount() == 0)
                openMenu();
            return true;
        }
        if (quickWeaponKey(event))
            return true;
        if (OuyaKeyboard.takes(event.getKeyCode())) {
            if (down && event.getRepeatCount() == 0 && event.getKeyCode() == OuyaKeyboard.KEY_R)
                quickReloadKey();
            if (event.getAction() != KeyEvent.ACTION_MULTIPLE && keyboard.key(event.getKeyCode(), down))
                keyboardChanged();
            return true;
        }
        int bit = buttonOf(event.getKeyCode());
        if (bit == 0) {
            return super.dispatchKeyEvent(event);
        }
        if (touchControls != null && event.getAction() == KeyEvent.ACTION_DOWN
                && (event.getSource() & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD)
            touchControls.controllerUsed();
        if (event.getAction() == KeyEvent.ACTION_DOWN) {
            keys |= bit;
        } else if (event.getAction() == KeyEvent.ACTION_UP) {
            keys &= ~bit;
        }
        sendPad();
        return true;
    }

    /**
     * A mouse event that is not its wheel (a press, a release, a move with or without a button): its buttons as the
     * keyboard's; in a game menu (the title, the difficulty, the options; 1.1.0) its place for the entry under it and
     * a left click to choose it (runtime/mouse_menu.cpp). The main app moves a pointer of its own, as it holds the mouse
     * (pointer capture, Android 8); here Android's own pointer is on the screen, so its place goes over.
     */
    private void mouseEvent(MotionEvent event) {
        final boolean leftBefore = keyboard.leftHeld();
        if (keyboard.mouse(event.getButtonState()))
            keyboardChanged();
        final boolean click = !leftBefore && keyboard.leftHeld();
        final int action = event.getActionMasked();
        if (!running || menu != null || !(click || action == MotionEvent.ACTION_HOVER_MOVE
                || action == MotionEvent.ACTION_MOVE) || !nativeGameMenu())
            return;
        // the game's picture: a 16:9 box in the middle of the window of its rows 56..391 of 448 (ouya_app.cpp
        // nativeFrame, as the main app's full screen)
        View root = getWindow().getDecorView();
        float vw = root.getWidth(), vh = root.getHeight();
        if (vw <= 0 || vh <= 0)
            return;
        float bw = vw, bh = vw * 9f / 16f;
        if (bh > vh) {
            bh = vh;
            bw = vh * 16f / 9f;
        }
        float u = (event.getX() - (vw - bw) / 2f) / bw, inBox = (event.getY() - (vh - bh) / 2f) / bh;
        if (u < 0f || u > 1f || inBox < 0f || inBox > 1f)
            return;
        float v = (56f + inBox * 336f) / 448f;
        nativeMouseMenu(u, v, false);
        if (click)
            nativeMouseMenu(u, v, true);
        if (click && menuPointerLines < 20) {
            menuPointerLines++;
            android.util.Log.i("RE4OUYA", String.format(java.util.Locale.ROOT, "mouse: click in a game menu at (%.2f %.2f)", u, v));
        }
    }

    // the game's main stick after the SDK's PADClamp (15 off each axis, the octagon with 72 straight and 40 at its corner
    // edges), the app's scale (nativePad sends x 100); the curve's power: half way a quarter as fast
    static final float MAIN_RAW = 100f, CLAMP_DEAD = 15f, CLAMP_MAX = 72f, CLAMP_XY = 40f, AIM_CURVE_POWER = 2f;

    /**
     * "Aim curve" (the main app's CoreInput.aimCurve, 1.2.4): the push past PADClamp's dead zone as a share u of the way
     * to the octagon's edge in its direction becomes edge * u^2, at least 1 (the game's slowest turn); inside the dead
     * zone and at the edge (the full push, the keyboard's keys) it stays as it is.
     */
    static float[] aimCurve(float x, float y) {
        float ax = Math.max(0f, Math.round(Math.abs(x) * MAIN_RAW) - CLAMP_DEAD);
        float ay = Math.max(0f, Math.round(Math.abs(y) * MAIN_RAW) - CLAMP_DEAD);
        float length = (float) Math.sqrt((double) ax * ax + (double) ay * ay);
        if (!(length > 0f))
            return new float[] {x, y};
        float major = Math.max(ax, ay) / length, minor = Math.min(ax, ay) / length;
        float edge = CLAMP_XY * CLAMP_MAX / (CLAMP_XY * major + (CLAMP_MAX - CLAMP_XY) * minor);
        if (length >= edge)
            return new float[] {x, y};
        float curved = Math.max(1f, edge * (float) Math.pow(length / edge, AIM_CURVE_POWER));
        float k = curved / length;
        return new float[] {Math.signum(x) * (ax > 0f ? ax * k + CLAMP_DEAD : Math.abs(x) * MAIN_RAW) / MAIN_RAW,
                Math.signum(y) * (ay > 0f ? ay * k + CLAMP_DEAD : Math.abs(y) * MAIN_RAW) / MAIN_RAW};
    }

    /** The menu's quick weapon switches to the core, and the label's watch on or off (1.2.0-OUYA): 0x40000000 | on |
     *  grenades in the cycle << 1, since 1.2.8-OUYA | 16 the grenades on the D-pad's up and down (the main app's
     *  quickWeaponHow; the OUYA keeps the D-pad and has no touch gauge, so neither 4 nor 8). */
    private void quickWeaponSend() {
        SharedPreferences p = getSharedPreferences(OuyaMenu.Settings.PREFS, MODE_PRIVATE);
        quickWeapon = OuyaMenu.Settings.quickWeapon(p);
        final int grenades = OuyaMenu.Settings.quickWeaponGrenades(p);
        nativeQuickWeapon(0x40000000 | (quickWeapon ? 1 : 0) | (grenades == OuyaMenu.Settings.GRENADES_CYCLE ? 2 : 0)
                | (grenades == OuyaMenu.Settings.GRENADES_UP_DOWN ? 16 : 0));
        handler.removeCallbacks(quickWatch);
        quickLabel.reset();
        if (quickWeapon)
            handler.postDelayed(quickWatch, OuyaQuickWeaponLabel.POLL_MS);
    }

    /**
     * (1.3.0-OUYA, the main app's CoreActivity.achvWatch) Every 250 ms while the game runs: the next waiting
     * achievement is shown once the player plays (the core: a second of play without an event, film, sub screen ...),
     * the app is in front and its menu, the disc installer and the touch editor are closed (the OUYA has no photo and
     * no recording mode); one after the other (the overlay rolled out first). With "Pop-ups" off it is taken off the
     * list unseen (it stays unlocked, the list page has it). "Seeing Red" (20) is not the OUYA's: taken unseen.
     */
    private final Runnable achvWatch = new Runnable() {
        @Override
        public void run() {
            if (!running || isFinishing())
                return;
            handler.postDelayed(this, AchievementOverlay.POLL_MS);
            if (achvOverlay == null || achvOverlay.busy())
                return;
            int state = nativeAchievements(0, 0);
            if (state < 0 || ((state >> 8) & 0xFF) == 0)
                return;
            if (!Achievements.popups(OuyaActivity.this)) {
                int id = nativeAchievements(1, 0);
                if (id > 0)
                    android.util.Log.i("RE4OUYA", "achievement " + id + " unlocked (pop-ups off: not shown)");
                return;
            }
            if (!achievementMayShow((state & 1) != 0, !paused, menu != null || installer != null || touchEditing))
                return;
            View window = getWindow().getDecorView();
            float vw = window.getWidth(), vh = window.getHeight();
            if (vw <= 0 || vh <= 0)
                return;
            int id = nativeAchievements(1, Achievements.sound(OuyaActivity.this) ? 1 : 0);
            if (id <= 0)
                return;
            if (Achievements.def(id) == null) {
                android.util.Log.i("RE4OUYA", "achievement " + id + " is not the OUYA's: not shown");
                return;
            }
            // the picture: the 16:9 box in the middle (ouya_app.cpp nativeFrame), as the quick weapon's label
            float bw = vw, bh = vw * 9f / 16f;
            if (bh > vh) {
                bh = vh;
                bw = vh * 16f / 9f;
            }
            android.util.Log.i("RE4OUYA", "achievement " + id + " shown");
            achvOverlay.show(id, (vw - bw) / 2f, (vh - bh) / 2f, bw, bh, java.util.Locale.getDefault(), null);
        }
    };

    /** Whether the overlay may show one now: the core says the player plays, the app is in front, nothing of the app
     *  is open over the game. */
    static boolean achievementMayShow(boolean plays, boolean front, boolean appOpen) {
        return plays && front && !appOpen;
    }

    /** Every 100 ms while the switch is on: a new switch shows its weapon next to the life gauge. */
    private final Runnable quickWatch = new Runnable() {
        @Override
        public void run() {
            if (!quickWeapon || !running)
                return;
            String name = paused || menu != null ? null : nativeQuickWeaponState(quickState);
            View window = getWindow().getDecorView();
            float vw = window.getWidth(), vh = window.getHeight();
            if (name != null && vw > 0 && vh > 0) {
                // the picture: the 16:9 box in the middle (ouya_app.cpp nativeFrame), the game's rows 56..391 of 448
                float bw = vw, bh = vw * 9f / 16f;
                if (bh > vh) {
                    bh = vh;
                    bw = vh * 16f / 9f;
                }
                float bx = (vw - bw) / 2f, by = (vh - bh) / 2f;
                float left = quickState[3] < 0 ? -1f : bx + quickState[3] / 10000f * bw;
                float bottom = quickState[4] < 0 ? -1f : by + (quickState[4] / 4480f - 56f / 448f) / (336f / 448f) * bh;
                // the count | 0x10000: a switch in the grenades' list (1.2.8-OUYA)
                quickLabel.update(quickState[0], name, quickState[1], quickState[2] & 0xFFFF,
                        (quickState[2] & 0x10000) != 0, bx, by, bw, bh, left, bottom);
            }
            handler.postDelayed(this, OuyaQuickWeaponLabel.POLL_MS);
        }
    };

    /** The keyboard's 1..9 with the quick weapon switch on: the case's 1st..9th weapon, in play (the main app's
     *  quickWeaponKey); true when the key was taken. */
    private boolean quickWeaponKey(KeyEvent event) {
        final int code = event.getKeyCode();
        if (!quickWeapon || code < KeyEvent.KEYCODE_1 || code > KeyEvent.KEYCODE_9 || !running || menu != null)
            return false;
        if (event.getAction() == KeyEvent.ACTION_DOWN && event.getRepeatCount() == 0 && !nativeGameMenu())
            nativeQuickWeapon(100 + code - KeyEvent.KEYCODE_0);
        return true;
    }

    /** "Reload without aiming" (1.1.0, the main app's quickReloadKey): R alone, the right mouse button not held, in
     *  play (not in a game menu, not in this app's). */
    private void quickReloadKey() {
        if (!quickReload || !running || menu != null || keyboard.aimHeld() || nativeGameMenu())
            return;
        nativeQuickReload();
        android.util.Log.i("RE4OUYA", "reload without aiming: R");
    }

    /** "Reload with L1" (1.3.7-OUYA): L1 alone asks for one reload, as the touch button RELOAD (patch 0241: the game
     *  reloads only standing or walking with a weapon that can, a request lapses after half a second); in play (not in
     *  a game menu, not in this app's). */
    private void reloadL1Key() {
        if (!reloadL1 || !running || menu != null || nativeGameMenu())
            return;
        nativeQuickReload();
        android.util.Log.i("RE4OUYA", "reload without aiming: L1");
    }

    @Override
    public boolean dispatchGenericMotionEvent(MotionEvent event) {
        // the mouse: its wheel zooms, its buttons as the keyboard's (hover moves carry them too)
        if (installer == null && OuyaKeyboard.fromMouse(event)) {
            if (event.getActionMasked() == MotionEvent.ACTION_SCROLL) {
                int notches = keyboard.wheel(event.getAxisValue(MotionEvent.AXIS_VSCROLL));
                if (notches != 0 && running) {
                    nativeZoom(notches);
                    logKeyboard();
                }
            } else {
                mouseEvent(event);
            }
            return true;
        }
        if ((event.getSource() & InputDevice.SOURCE_CLASS_JOYSTICK) == 0 || event.getAction() != MotionEvent.ACTION_MOVE) {
            return super.dispatchGenericMotionEvent(event);
        }
        lx = event.getAxisValue(MotionEvent.AXIS_X);
        ly = event.getAxisValue(MotionEvent.AXIS_Y);
        rx = event.getAxisValue(MotionEvent.AXIS_Z);
        ry = event.getAxisValue(MotionEvent.AXIS_RZ);
        lt = Math.max(event.getAxisValue(MotionEvent.AXIS_LTRIGGER), event.getAxisValue(MotionEvent.AXIS_BRAKE));
        rt = Math.max(event.getAxisValue(MotionEvent.AXIS_RTRIGGER), event.getAxisValue(MotionEvent.AXIS_GAS));
        float hx = event.getAxisValue(MotionEvent.AXIS_HAT_X), hy = event.getAxisValue(MotionEvent.AXIS_HAT_Y);
        hat = (hx < -0.5f ? GC_LEFT : 0) | (hx > 0.5f ? GC_RIGHT : 0) | (hy < -0.5f ? GC_UP : 0) | (hy > 0.5f ? GC_DOWN : 0);
        if (touchControls != null && TouchShowRule.moved(lx, ly, rx, ry, lt, rt, hx, hy))
            touchControls.controllerUsed();
        sendPad();
        return true;
    }

    private void keyboardChanged() {
        logKeyboard();
        sendPad();
    }

    private void logKeyboard() {
        if (!keyboardLogged && keyboard.used()) {
            keyboardLogged = true;
            android.util.Log.i("RE4OUYA", "keyboard and mouse: in use (WASD, E, Shift, mouse buttons, wheel; F1 the menu)");
        }
    }

    private void sendPad() {
        if (!running) {
            return;
        }
        int buttons = keys | hat | tapped | touchKeys | keyboard.buttons();
        // the analog triggers pressed through: the digital L / R as well (as on the GameCube)
        if (lt > 0.9f) {
            buttons |= GC_L;
        }
        if (rt > 0.9f) {
            buttons |= GC_R;
        }
        int triggerL = (buttons & GC_L) != 0 && lt <= 0.9f ? 255 : Math.round(lt * 255);
        int triggerR = (buttons & GC_R) != 0 && rt <= 0.9f ? 255 : Math.round(rt * 255);
        // the touch controls' sticks where they are tilted further than the controller's
        float sx = lx, sy = ly, cx = rx, cy = ry;
        if (touchX * touchX + touchY * touchY > sx * sx + sy * sy) {
            sx = touchX;
            sy = touchY;
        }
        // W A S D and I J K L (the keyboard tilts fully)
        float kx = keyboard.stickX(), ky = keyboard.stickY(), kcx = keyboard.cX(), kcy = keyboard.cY();
        if (kx * kx + ky * ky > sx * sx + sy * sy) {
            sx = kx;
            sy = ky;
        }
        float tcx = lookX, tcy = lookY;
        if (cStickX * cStickX + cStickY * cStickY > tcx * tcx + tcy * tcy) {
            tcx = cStickX;
            tcy = cStickY;
        }
        if (kcx * kcx + kcy * kcy > tcx * tcx + tcy * tcy) {
            tcx = kcx;
            tcy = kcy;
        }
        if (tcx * tcx + tcy * tcy > cx * cx + cy * cy) {
            cx = Math.max(-1f, Math.min(1f, tcx));
            cy = Math.max(-1f, Math.min(1f, tcy));
        }
        // "Aim curve" (1.2.5-OUYA, the main app's CoreInput.aimCurve): the main stick on a curve while L or R holds a
        // weapon or the knife ready, not in a game menu
        if (aimCurve && ((buttons & (GC_L | GC_R)) != 0 || lt > 0.3f || rt > 0.3f) && !nativeGameMenu()) {
            float[] curved = aimCurve(sx, sy);
            sx = curved[0];
            sy = curved[1];
        }
        // Android's y grows downwards, the GameCube's upwards; the game applies its own dead zones
        nativePad(buttons, Math.round(sx * 100), Math.round(-sy * 100), Math.round(cx * 90), Math.round(-cy * 90),
                triggerL, triggerR);
    }
}
