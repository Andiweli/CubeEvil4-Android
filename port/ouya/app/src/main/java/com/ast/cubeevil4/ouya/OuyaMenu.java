package com.ast.cubeevil4.ouya;

import android.app.Dialog;
import android.content.Context;
import android.content.SharedPreferences;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.StateListDrawable;
import android.util.DisplayMetrics;
import android.view.Gravity;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.util.Locale;

/**
 * The OUYA app's menu (L3; wish of the project owner, 07.11.2026): one page in the look of the main
 * app's in-game menu (port/android-decomp/.../CoreMenu.java: its colours, buttons, headings), with what
 * the owner chose for the OUYA: GRAPHICS (resolution, view distance, colour calculation, the two Potato
 * switches; since master 0.99.15 also its particles and shadows), PERFORMANCE (frame skip Off / Normal /
 * Aggressive; wish of the project owner, 07.11.2026: the main app's other
 * performance options do nothing on the OUYA or belong to its GLES 3 renderer), COMFORT CONTROLS
 * (auto aim, always run, far camera) and CHEATS (wish of the project owner, 07.11.2026: the main app's
 * switches and buttons for the player and the weapons, not its characters and extra games). The game
 * pauses while it is open.
 * Exclusive choices are selected buttons, switches show "On" / "Off". D-pad or left stick move, O
 * chooses, A, L3 or the OUYA button go back to the game. Android 4.1: no lambdas on API 17+ calls.
 */
final class OuyaMenu extends Dialog {
    /** The settings (Settings.PREFS); the activity sends them to the core and the renderer. */
    interface Host {
        void settingsChanged();
        /** A cheat button (runtime/cheats.cpp re4_core_cheat_action): 1 done, 2 already there (a weapon:
         *  raised to its highest levels), 0 not now, -1 no room, 3 queued, else unsupported. Any thread. */
        int cheatAction(int what);
        /** "Import other discs": the game ends, the app starts again with its disc installer. */
        void importDiscs();
        /** The game's data folder (disc1, disc2, memcard, instant), null before the game runs. */
        java.io.File gameData();
        /** "Delete All Data": the app starts again, the card and the instant save go before the core opens them. */
        void wipePlayerData();
        /** The game starts over in its process (the extra games' title menu), the language stays. */
        void restartGame();
        /** The European discs are installed: the game has the languages English .. Italian. */
        boolean gameLanguages();
        /** The game's language (0 the device's, 2 English .. 6 Italian, Settings.GAME_LANGUAGE): kept; `restart`: the
         *  game starts over with it now. */
        void gameLanguageChanged(int language, boolean restart);
        /** MANAGEMENT -> App icon (1.3.5-OUYA): the game ends, OuyaRestart switches the app list's entry to `icon`
         *  (0 .. 3, OuyaAppIcon) and opens the game again through it. */
        void appIconChanged(int icon);
        /** The device has a touch screen (the section "Touch Controls" shows only then). */
        boolean touchAvailable();
        /** RetroTouch's skin shown (TouchStyle.RE, GC, PS2, XBOX). */
        int touchLook();
        /** (test version 1.3.9-OUYA-tex1) The GPU cannot read compressed textures (no S3TC, the renderer's answer):
         *  "Compressed textures" is greyed out. False while no renderer has asked the GPU yet. */
        boolean noCompressedTextures();
        /** The touch settings changed (Settings), `look` the skin chosen (TouchStyle). */
        void touchSettingsChanged(int look);
    }

    /** The preferences and their defaults: the light OUYA version (port/docs/ouya-machbarkeit.md). */
    static final class Settings {
        static final String PREFS = "settings";
        static final String EIGHTHS = "resolutionEighths", FAST_TEV = "fastTev", VIEW = "viewPercent",
                WEATHER = "weatherEffects", SPECIAL = "specialEffects", AUTO_AIM = "autoAim",
                ALWAYS_RUN = "alwaysRun", FAR_CAMERA = "farCamera", FRAME_SKIP = "frameSkip", CHEATS = "cheats",
                // master 0.99.15 (merged 14.11.2026): the Potato mode's particles and shadows, frame skip in three steps
                PARTICLES = "particles", SHADOWS = "shadowsLight", FRAME_SKIP_LEVEL = "frameSkipLevel",
                GENTLE_QTE = "gentleQte", PARTICLES_ON = "particleEffects",
                // "Detailed lighting" (OUYA improvement 3, 15.11.2026): off (the default) lights the room's geometry
                // once per draw (gx_gl2 GxOptions::levelLight), about 19 % less GPU time in the village
                DETAILED_LIGHT = "detailedLight",
                // test version 1.3.9-OUYA-tex1 (the project owner, 27.12.2026, after the study
                // reports/spieldaten-konvertierung-2026-12-27.md): "Compressed textures", the GameCube's CMPR textures
                // handed to the GPU as DXT1 (S3TC) instead of unpacked to RGBA8 (gx_gl2 GxOptions::dxt); off by default
                COMPRESSED_TEXTURES = "compressedTextures",
                // 1.0.0 (wish of the project owner, 17.11.2026): "Invert vertical" (the game's own option, also with
                // the keyboard), "Use performance cores" (old phones with fast and slow cores; the OUYA's are alike)
                INVERT = "invertVertical", FAST_CORES = "fastCores",
                // 1.1.0 (the project owner, 22.11.2026): "Skip intro" (RE4_SKIP_INTRO at the start, patch 0242),
                // "Reload without aiming" (the keyboard's R, re4ipc_quick_reload, patch 0241), the cheat "Stack ammo"
                // (a slot's most: 0 Standard, 250, 500, 999; patch 0254)
                SKIP_INTRO = "skipIntro", QUICK_RELOAD = "quickReload", STACK_MAX = "stackMax",
                // 1.2.0-OUYA (the project owner, 29.11.2026; the main app's 1.1.3 to 1.1.7): "Rapid fire" (aim bit 30,
                // patch 0263), the cheats "Bloody mode" (aim bit 23, patch 0258), "All weapons" / "All tune-ups at the
                // merchant" (aim bits 6 and 7, patch 0259), "Quick weapon switch" and its grenades
                // (re4ipc_quick_weapon), the minimap and its "Treasures and items" (0 off, 1 shown, 2 the hidden too)
                RAPID_FIRE = "rapidFire", BLOODY = "bloody", MERCHANT_WEAPONS = "merchantWeapons",
                MERCHANT_TUNES = "merchantTunes", QUICK_WEAPON = "quickWeapon",
                QUICK_WEAPON_GRENADES = "quickWeaponGrenades", MINIMAP = "minimap", MINIMAP_PICKUPS = "minimapPickups",
                // 1.2.5-OUYA (the project owner, 03.12.2026; the main app's 1.1.8 to 1.2.4): the AUDIO page (music and
                // effects 0..100 %, each with its mute; re4ipc_set_sound_volume), "Knife parry" (aim bit 31, patch
                // 0264), "Rapid fire" in four steps (0 off, 1 firearms, 2 knife, 3 both: aim bits 30 and 19, patch
                // 0265), the cheat "Neck break (HUNK)" (re4ipc_set_neck_break, patch 0271), "Aim sight" (0 the laser
                // beam, 1 its dot, 2 a crosshair, 3 off: re4ipc_set_laser_colour bits 4..7, patch 0272), "Aim curve"
                // (the app's: the aiming stick on a curve while L or R is held)
                MUSIC_VOLUME = "musicVolume", EFFECTS_VOLUME = "effectsVolume", MUSIC_ON = "musicOn",
                EFFECTS_ON = "effectsOn", KNIFE_PARRY = "knifeParry", RAPID_MODE = "rapidFireMode",
                NECK_BREAK = "neckBreak", AIM_SIGHT = "aimSight", AIM_CURVE = "aimCurve",
                // 1.2.8-OUYA (the project owner, 06.12.2026; the main app's 1.2.8): "Grenades" Off / In the cycle / On
                // D-pad up/down (0, 1, 2) in place of the switch QUICK_WEAPON_GRENADES (on: In the cycle)
                QUICK_WEAPON_GRENADE_MODE = "quickWeaponGrenadeMode",
                // 1.3.0-OUYA (the project owner, 11.12.2026: "nimm bei ouya auch den roten nebel"; the main app's 1.3.0):
                // "Blood Mist", the game's fog blood red: 0 off (the default), 1 light, 2 strong (gx_gl2 SetFogTint)
                BLOOD_MIST = "bloodMist",
                // 1.3.6-OUYA (the project owner, 19.12.2026; the main app's 1.3.6): "Laser visibility" 0 Normal (the
                // game's), 1 Strong (re4_core_set_laser_colour bits 8..11, patch 0284): the sight's beam two pixels
                // wide and bright to its end, the dot twice as large
                LASER_VISIBILITY = "laserVisibility",
                // 1.3.7-OUYA (the project owner, 20.12.2026: "L1, eigener Schalter an"): "Reload with L1", the
                // controller's L1 (a PS2-style pad's button 7) alone asks for one reload (re4ipc_quick_reload, patch
                // 0241), on by default (L1 had no use before)
                RELOAD_L1 = "reloadL1",
                // 1.3.8-OUYA (the project owner, 23.12.2026: "die minimap anpassung ... in die OUYA version auch"; the
                // main app's 1.3.8): the minimap's "Enemies", the living enemies as red arrows, off by default
                MINIMAP_ENEMIES = "minimapEnemies",
                // 1.3.8-OUYA (the project owner, 24.12.2026, through the coordinator; the main app's 1.3.9): the cheat
                // "Drops stay" (aim bit 18, runtime/keep_drops.cpp, patch 0287), off by default
                KEEP_DROPS = "keepDrops";
        static final int GRENADES_OFF = 0, GRENADES_CYCLE = 1, GRENADES_UP_DOWN = 2;
        /** re4_core_set_sound_volume: music | effects << 8 in percent, a muted one 0. */
        static int sound(SharedPreferences p) {
            int music = p.getBoolean(MUSIC_ON, true) ? Math.max(0, Math.min(100, p.getInt(MUSIC_VOLUME, 100))) : 0;
            int effects = p.getBoolean(EFFECTS_ON, true) ? Math.max(0, Math.min(100, p.getInt(EFFECTS_VOLUME, 100))) : 0;
            return music | effects << 8;
        }
        /** "Rapid fire": 0 off, 1 firearms only, 2 knife only, 3 both; the switch of 1.2.0-OUYA "on" is firearms. */
        static int rapidMode(SharedPreferences p) {
            if (p.contains(RAPID_MODE))
                return Math.max(0, Math.min(3, p.getInt(RAPID_MODE, 0)));
            return p.getBoolean(RAPID_FIRE, false) ? 1 : 0;
        }
        static boolean neckBreak(SharedPreferences p) { return p.getBoolean(NECK_BREAK, false); }
        /** re4_core_set_laser_colour: the colour (0, the game's red) | the aim sight << 4 | the visibility << 8. */
        static int laser(SharedPreferences p) {
            return Math.max(0, Math.min(3, p.getInt(AIM_SIGHT, 0))) << 4 | laserVisibility(p) << 8;
        }
        /** "Laser visibility" (1.3.6-OUYA): 1 Strong, anything else Normal (0). */
        static int laserVisibility(SharedPreferences p) { return p.getInt(LASER_VISIBILITY, 0) == 1 ? 1 : 0; }
        static boolean aimCurve(SharedPreferences p) { return p.getBoolean(AIM_CURVE, false); }
        static int bloodMist(SharedPreferences p) { return Math.max(0, Math.min(2, p.getInt(BLOOD_MIST, 0))); }
        static boolean minimap(SharedPreferences p) { return p.getBoolean(MINIMAP, false); }
        static int minimapPickups(SharedPreferences p) { return Math.max(0, Math.min(2, p.getInt(MINIMAP_PICKUPS, 0))); }
        /** The minimap's "Enemies" (1.3.8-OUYA): off unless switched on. */
        static boolean minimapEnemies(SharedPreferences p) { return p.getBoolean(MINIMAP_ENEMIES, false); }
        static boolean quickWeapon(SharedPreferences p) { return p.getBoolean(QUICK_WEAPON, false); }
        /** "Grenades": GRENADES_OFF, _CYCLE or _UP_DOWN; without it the switch of 1.2.0-OUYA (on: In the cycle). */
        static int quickWeaponGrenades(SharedPreferences p) {
            if (p.contains(QUICK_WEAPON_GRENADE_MODE))
                return Math.max(GRENADES_OFF, Math.min(GRENADES_UP_DOWN, p.getInt(QUICK_WEAPON_GRENADE_MODE, 0)));
            return p.getBoolean(QUICK_WEAPON_GRENADES, false) ? GRENADES_CYCLE : GRENADES_OFF;
        }
        static final int[] STACK_STEPS = {0, 250, 500, 999};
        static boolean skipIntro(SharedPreferences p) { return p.getBoolean(SKIP_INTRO, false); }
        static boolean quickReload(SharedPreferences p) { return p.getBoolean(QUICK_RELOAD, false); }
        /** "Reload with L1" (1.3.7-OUYA): on unless switched off. */
        static boolean reloadL1(SharedPreferences p) { return p.getBoolean(RELOAD_L1, true); }
        /** "Stack ammo": the step 0..3 of STACK_STEPS (bits 21..22 of the aim bits, the main app's optStackItems). */
        static int stackStep(SharedPreferences p) {
            int max = p.getInt(STACK_MAX, 0);
            return max >= 999 ? 3 : max >= 500 ? 2 : max >= 250 ? 1 : 0;
        }
        // the first start's settings (wish of the project owner, 14.11.2026): resolution 75 %, view distance 35 %,
        // colours simplified, every Potato effect off, frame skip Normal
        static final int EIGHTHS_DEFAULT = 6, VIEW_DEFAULT = 35;

        static int eighths(SharedPreferences p) { return p.getInt(EIGHTHS, EIGHTHS_DEFAULT); }
        static boolean fastTev(SharedPreferences p) { return p.getBoolean(FAST_TEV, true); }
        /** The main app's Frame skip: 0 off, 1 Normal (while the graphics lag, older pictures are left out), 2
         *  Aggressive (also the game itself leaves out a picture while it falls behind: runtime/cpu_skip.cpp, patch
         *  0227; saves the processor's time). Before 14.11.2026 a switch (FRAME_SKIP): on is Normal. */
        static int frameSkip(SharedPreferences p) {
            return p.getInt(FRAME_SKIP_LEVEL, p.getBoolean(FRAME_SKIP, true) ? 1 : 0);
        }
        /** "Gentler QTEs (Professional)" (runtime/qte_touch.cpp, patch 0232): on by default, as in the main app
         *  (decision of the project owner, 14.11.2026). */
        static boolean gentleQte(SharedPreferences p) { return p.getBoolean(GENTLE_QTE, true); }
        // RetroTouch (15.11.2026): "Touch Controls" (TouchShowRule AUTO 0, FORCE 1, SUPPRESS 2), the latches
        static final String TOUCH_MODE = "touchMode", TOUCH_LATCH = "touchLatchLR", TOUCH_LATCH_B = "touchLatchB";
        // the game's language with the European discs (15.11.2026): 0 the device's, 2 English .. 6 Italian
        static final String GAME_LANGUAGE = "gameLanguage";
        static int gameLanguage(SharedPreferences p) { return p.getInt(GAME_LANGUAGE, 0); }
        static int touchMode(SharedPreferences p) { return p.getInt(TOUCH_MODE, TouchShowRule.AUTO); }
        static boolean touchLatch(SharedPreferences p) { return p.getBoolean(TOUCH_LATCH, false); }
        static boolean touchLatchB(SharedPreferences p) { return p.getBoolean(TOUCH_LATCH_B, false); }
        /** The room's light once per draw (the renderer's levelLight): when "Detailed lighting" is off. */
        static boolean simpleLight(SharedPreferences p) { return !p.getBoolean(DETAILED_LIGHT, false); }
        /** "Compressed textures" (test version 1.3.9-OUYA-tex1): off by default, the textures as before. */
        static boolean compressedTextures(SharedPreferences p) { return p.getBoolean(COMPRESSED_TEXTURES, false); }
        /** The Potato mode's particle effects, a switch since 14.11.2026 (wish of the project owner): on Normal (0),
         *  off None (2; fire and explosions stay at half as a warning). */
        static int particles(SharedPreferences p) { return p.getBoolean(PARTICLES_ON, false) ? 0 : 2; }
        /** The cheat switches (runtime/cheats.cpp): 1 health, 2 ammo, 4 one-hit kill, 8 QTEs, 512 invisibility. */
        static int cheats(SharedPreferences p) {
            // "Random items" is no longer in the menu (the project owner, 22.11.2026): left on before, it is off now
            return p.getInt(CHEATS, 0) & ~(RANDOM_ITEMS_BIT | SEED_BITS);
        }
        /** "Random items" (runtime/cheats.cpp): bit 1024 and its seed in bits 11..30; in the menu until 22.11.2026. */
        static final int RANDOM_ITEMS_BIT = 1024, SEED_SHIFT = 11, SEED_BITS = 0xFFFFF << SEED_SHIFT;
        /** "Steady aim" (1.0.0, patch 0233; the main app's CoreMenu.STEADY_AIM_BIT): the laser and the scope still. */
        static final int STEADY_AIM_BIT = 1 << 31;
        /** The special costumes of Leon and Ashley (runtime/cheats.cpp; the main app's CoreMenu.COSTUME_BIT). */
        static final int COSTUME_BIT = 256;
        /** "Costumes · Leon's jacket" (1.0.0, patches 0235/0236; the main app's CoreActivity.LEON_JACKET). */
        static final String LEON_JACKET = "leonJacket";
        static final int COSTUME_NORMAL = 0, COSTUME_JACKET = 1, COSTUME_SPECIAL = 2;
        static boolean leonJacket(SharedPreferences p) { return p.getBoolean(LEON_JACKET, false); }
        /** The costume in force (the main app's CoreMenu.costumeChoice): Special with its bit, else the jacket. */
        static int costume(SharedPreferences p) {
            return (cheats(p) & COSTUME_BIT) != 0 ? COSTUME_SPECIAL : leonJacket(p) ? COSTUME_JACKET : COSTUME_NORMAL;
        }
        static int view(SharedPreferences p) { return p.getInt(VIEW, VIEW_DEFAULT); }
        /** runtime/potato.cpp: bit 0 weather, bit 1 special effects left out (both by default on the OUYA),
         *  bits 2..3 the particle effects (0 normal, 1 less, 2 none), bit 4 shadows and light effects left out. */
        static int potato(SharedPreferences p) {
            return (p.getBoolean(WEATHER, false) ? 0 : 1) | (p.getBoolean(SPECIAL, false) ? 0 : 2)
                    | (particles(p) << 2) | (p.getBoolean(SHADOWS, false) ? 0 : 16);
        }
        /** re4_core_set_aim: speed 100 % << 8, bit 0 invert vertical, bit 1 auto aim, bit 2 always run, bit 3 far
         *  camera, bits 21..22 the cheat "Stack items" (1.1.0); 1.2.0-OUYA: bits 6/7 the merchant cheats, bit 23 "Bloody
         *  mode", bit 30 "Rapid fire" (the main app's core_mode.cpp drawGx). */
        static int aim(SharedPreferences p) {
            return 100 << 8 | (p.getBoolean(INVERT, false) ? 1 : 0) | (p.getBoolean(AUTO_AIM, false) ? 2 : 0)
                    | (p.getBoolean(ALWAYS_RUN, false) ? 4 : 0) | (p.getBoolean(FAR_CAMERA, false) ? 8 : 0)
                    | stackStep(p) << 21
                    | (p.getBoolean(MERCHANT_WEAPONS, false) ? 1 << 6 : 0) | (p.getBoolean(MERCHANT_TUNES, false) ? 1 << 7 : 0)
                    | (p.getBoolean(BLOODY, false) ? 1 << 23 : 0) | ((rapidMode(p) & 1) != 0 ? 1 << 30 : 0)
                    | ((rapidMode(p) & 2) != 0 ? 1 << 19 : 0) | (p.getBoolean(KNIFE_PARRY, false) ? 1 << 31 : 0)
                    | (p.getBoolean(KEEP_DROPS, false) ? 1 << 18 : 0);
        }
        static boolean fastCores(SharedPreferences p) { return p.getBoolean(FAST_CORES, false); }
    }

    // the main app's colours (CoreMenu)
    private static final int PANEL = 0xff191f1c, SURFACE = 0xff222a25, BORDER = 0xff414b41;
    // the gold and the olive of 1.3.3 again (the project owner, 15.12.2026); 1.3.4-OUYA only had them in the sepia of
    // its cube icon (GOLD 0xffe4b882, ACTIVE 0xff583c28)
    private static final int INK = 0xfff0eee5, MUTED = 0xffa6afa3, GOLD = 0xffd7bc7d, ACTIVE = 0xff45432e;
    private static final int GAP = 7;  // dp around each button (MenuLayout.GAP)

    private final Host host;
    private final SharedPreferences prefs;
    private final android.os.Handler main = new android.os.Handler();
    private TextView cheatStatus;
    private final LinearLayout body;
    private final Button resume;
    // the pages (1.2.0-OUYA, wish of the project owner, 29.11.2026: "in Subseiten ordnen wie das Hauptspiel"): the main
    // page with the instant save, the pages' buttons, the game's language and the source; the pages behind them
    static final int HOME = 0, DISPLAY = 1, PERFORMANCE = 2, CONTROLS = 3, CHEATS = 4, MANAGEMENT = 5, AUDIO = 6,
            ACHIEVEMENTS = 7;  // (1.3.0-OUYA) the achievements' list page
    private int page = HOME;
    private final TextView title;
    private final Button back;
    private final ScrollView scroll;
    private final Button[] navigation = new Button[8];
    // (1.3.0-OUYA) on the cheat page: "Cheats on – achievements paused" (or the game's mark), kept current while it
    // shows
    private TextView achvCheatLine;
    private final Runnable achvCheatWatch = new Runnable() {
        @Override
        public void run() {
            refreshAchvCheatLine();
        }
    };
    private Button first;
    private int stickX, stickY;  // the left stick as D-pad steps: -1, 0, 1 each axis
    private int hatX, hatY;      // the D-pad as a joystick's hat (other controllers), the same
    private static int inputLines;  // the menu's first inputs in the log (a controller that does not move it)

    private void logInput(String what) {
        if (inputLines >= 30)
            return;
        inputLines++;
        View f = getCurrentFocus();
        android.util.Log.i("RE4OUYA", "menu input: " + what + ", focus " + (f == null ? "none"
                : f.getClass().getSimpleName() + (f.isInTouchMode() ? " (touch mode)" : "")));
    }

    OuyaMenu(Context context, Host host) {
        super(context);
        this.host = host;
        prefs = context.getSharedPreferences(Settings.PREFS, Context.MODE_PRIVATE);
        requestWindowFeature(Window.FEATURE_NO_TITLE);
        LinearLayout root = column();
        root.setPadding(dp(20), dp(16), dp(20), dp(12));
        root.setBackgroundDrawable(shape(PANEL, BORDER, 10));
        LinearLayout header = row();
        title = text(s(R.string.ingame_title), 22, true);
        title.setPadding(dp(GAP), 0, dp(8), 0);
        // the app's icon before "CubeEvil4 Potato Options" (the project owner, 22.11.2026, as the main app's 1.1.0
        // title; Android 4.1 lays no language out right to left, so always on the left); since 1.3.5-OUYA the one the
        // app list shows (MANAGEMENT -> App icon)
        android.graphics.drawable.Drawable icon = context.getResources().getDrawable(
                OuyaAppIcon.PREVIEWS[OuyaAppIcon.current(context)]);
        if (icon != null) {
            icon.setBounds(0, 0, dp(30), dp(30));
            title.setCompoundDrawables(icon, null, null, null);
            title.setCompoundDrawablePadding(dp(12));
        }
        title.setGravity(Gravity.CENTER_VERTICAL);
        header.addView(title, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1));
        resume = button(s(R.string.ingame_back), new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                dismiss();
            }
        });
        // the version, as in the main app's menu ("v0.99-Ouya"), left of the button with some room (wish of the
        // project owner, 15.11.2026)
        try {
            String version = context.getPackageManager().getPackageInfo(context.getPackageName(), 0).versionName;
            if (version != null) {
                TextView v = text("v" + version, 14, false);
                LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT);
                lp.leftMargin = dp(GAP);
                lp.rightMargin = dp(18);
                header.addView(v, lp);
            }
        } catch (android.content.pm.PackageManager.NameNotFoundException e) {
            // no version line
        }
        // "Back" to the main page on the other pages (as the main app's), left of the update button
        back = button(s(R.string.ingame_return), new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                goBack();
            }
        });
        LinearLayout.LayoutParams backGap = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT,
                ViewGroup.LayoutParams.WRAP_CONTENT);
        backGap.rightMargin = dp(GAP);
        header.addView(back, backGap);
        // the update button left of "Back to the game", as in the main app (wish of the project owner, 15.11.2026;
        // OuyaUpdate): "Up to date" until GitHub names a newer OUYA APK, also without the internet
        update = button("", new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                openUpdate();
            }
        });
        LinearLayout.LayoutParams gap = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT,
                ViewGroup.LayoutParams.WRAP_CONTENT);
        gap.rightMargin = dp(GAP);
        header.addView(update, gap);
        showUpdate(OuyaUpdate.state(context));
        OuyaUpdate.check(context, new OuyaUpdate.Listener() {
            @Override
            public void checked(int state) {
                if (isShowing())
                    showUpdate(state);
            }
        });
        header.addView(resume);
        root.addView(header, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));
        separator(root);
        scroll = new ScrollView(context);
        body = column();
        body.setPadding(0, dp(4), 0, dp(8));
        scroll.addView(body);
        root.addView(scroll, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
        setContentView(root);
        setCanceledOnTouchOutside(false);
        showPage(HOME, null);
        Window w = getWindow();
        w.setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT));
        DisplayMetrics m = context.getResources().getDisplayMetrics();
        w.setLayout(Math.min(dp(1000), Math.round(m.widthPixels * .96f)),
                Math.min(dp(650), Math.round(m.heightPixels * .94f)));
    }

    /**
     * Shows a page (1.2.0-OUYA, the main app's CoreMenu.showPage): the main page with the app's icon before its title,
     * the others with their name and "Back"; `from` the page's button to focus on the main page (null: the first one).
     */
    private void showPage(int next, Button from) {
        if (working)
            return;
        page = next;
        body.removeAllViews();
        starred = false;
        cheatStatus = null;
        lastChoices = null;
        achvCheatLine = null;
        main.removeCallbacks(achvCheatWatch);
        first = null;
        back.setVisibility(page == HOME ? View.GONE : View.VISIBLE);
        final int[] titles = {R.string.ingame_title, R.string.ingame_display, R.string.ingame_performance,
                R.string.ingame_controls_page, R.string.ouya_cheats, R.string.ingame_management, R.string.ingame_audio,
                R.string.ingame_achievements};
        title.setText(s(titles[page]));
        // the app's icon before "CubeEvil4 Potato Options" on the main page only, as in the main app (the one the app
        // list shows, 1.3.5-OUYA)
        android.graphics.drawable.Drawable icon = page == HOME ? getContext().getResources().getDrawable(
                OuyaAppIcon.PREVIEWS[OuyaAppIcon.current(getContext())]) : null;
        if (icon != null)
            icon.setBounds(0, 0, dp(30), dp(30));
        title.setCompoundDrawables(icon, null, null, null);
        if (page == HOME)
            home();
        else if (page == DISPLAY)
            display();
        else if (page == PERFORMANCE)
            performance();
        else if (page == CONTROLS)
            controls();
        else if (page == CHEATS)
            cheats();
        else if (page == AUDIO)
            audio();
        else if (page == ACHIEVEMENTS)
            achievements();
        else
            management();
        footnote();
        final Button focus = page == HOME ? (from != null ? from : navigation[DISPLAY]) : back;
        main.post(new Runnable() {
            @Override
            public void run() {
                scroll.scrollTo(0, 0);
                if (focus != null)
                    focus.requestFocus();
            }
        });
    }

    /** "Back": from a page to the main page (on the page's button), from the main page to the game. */
    private void goBack() {
        if (working)
            return;
        if (page == HOME)
            dismiss();
        else
            showPage(HOME, navigation[page]);
    }

    /** The main page: the instant save, the pages (two a row, as the main app's), the game's language, the source. */
    private void home() {
        instantSave();
        // (1.3.0-OUYA, as the main app's 1.3.0) the achievements between the instant save and the pages
        achievementsSection();
        heading(R.string.ingame_settings);
        LinearLayout one = buttonsRow(), second = buttonsRow(), third = buttonsRow();
        // (1.2.5-OUYA) six pages in three rows, as the main app's: Display | Audio, Performance | Controls,
        // Cheats | Management
        navigation[DISPLAY] = nav(one, R.string.ingame_display, R.string.ouya_display_summary, DISPLAY);
        navigation[AUDIO] = nav(one, R.string.ingame_audio, R.string.ingame_audio_summary, AUDIO);
        navigation[PERFORMANCE] = nav(second, R.string.ingame_performance, R.string.ouya_performance_summary,
                PERFORMANCE);
        navigation[CONTROLS] = nav(second, R.string.ingame_controls_page, R.string.ouya_controls_summary, CONTROLS);
        navigation[CHEATS] = nav(third, R.string.ouya_cheats, R.string.ouya_cheats_summary, CHEATS);
        navigation[MANAGEMENT] = nav(third, R.string.ingame_management, R.string.ouya_management_summary, MANAGEMENT);
        // the game's language before "Source and updates", as in the main app (wish of the project owner, 15.11.2026)
        if (host.gameLanguages())
            gameLanguage();
        sourceSection();
    }

    /** A page's button: its name in bold with "›", what it holds in smaller letters under it (CoreMenu.nav). */
    private Button nav(LinearLayout parent, int name, int summary, final int target) {
        android.text.SpannableStringBuilder label = new android.text.SpannableStringBuilder(s(name) + "   ›\n");
        int from = label.length();
        label.append(s(summary));
        label.setSpan(new android.text.style.StyleSpan(Typeface.BOLD), 0, from, 0);
        label.setSpan(new android.text.style.RelativeSizeSpan(15f / 19f), from, label.length(), 0);
        Button b = button("", new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                showPage(target, null);
            }
        });
        b.setTypeface(Typeface.DEFAULT, Typeface.NORMAL);
        b.setTextSize(19);
        b.setText(label);
        b.setGravity(Gravity.LEFT | Gravity.CENTER_VERTICAL);
        b.setMinHeight(dp(66));
        b.setMinimumHeight(dp(66));
        parent.addView(b, cell());
        return b;
    }

    /** DISPLAY: resolution, view distance, colours and the minimap. */
    private void display() {
        heading(R.string.ingame_graphics);
        Button resolution = choices(name(R.string.ingame_resolution), new String[] {"62 %", "75 %", "100 %"},
                new int[] {5, 6, 8}, Settings.eighths(prefs), Settings.EIGHTHS)[0];
        first = resolution;
        // 35 %: fewer vertices for the core and the GPU (wish of the project owner, 07.11.2026: a steady
        // 30, whatever it takes)
        choices(name(R.string.ouya_view_distance), new String[] {"35 %", "50 %", "75 %", "100 %"},
                new int[] {35, 50, 75, 100}, Settings.view(prefs), Settings.VIEW);
        // the two as wide as the rows above together (wish of the project owner, 14.11.2026)
        final Button[] colours = choices(name(R.string.ouya_colours),
                new String[] {s(R.string.ouya_colours_simple), s(R.string.ouya_colours_exact)}, new int[] {1, 0},
                Settings.fastTev(prefs) ? 1 : 0, null, false);
        colours[0].setOnClickListener(choose(colours, 0, Settings.FAST_TEV, true));
        colours[1].setOnClickListener(choose(colours, 1, Settings.FAST_TEV, false));
        help(R.string.ouya_graphics_help);
        // 1.3.0-OUYA: "Blood Mist" under the colours (the main app's 1.3.0 puts it under Colour); the name stays English
        choices(s(R.string.ingame_blood_mist), new String[] {s(R.string.ingame_off), s(R.string.ingame_dof_light),
                s(R.string.ingame_dof_strong)}, new int[] {0, 1, 2}, Settings.bloodMist(prefs), Settings.BLOOD_MIST);
        help(R.string.ingame_blood_mist_help);
        minimapRows();
    }

    /**
     * AUDIO (1.2.5-OUYA, a player's wish through the project owner, 03.12.2026; the main app's audio page): the music's
     * and the sound effects' volume (0..100 % in steps of 5; the D-pad's left and right move a focused slider), each
     * with its mute switch; the core's re4_core_set_sound_volume at once.
     */
    private void audio() {
        heading(R.string.ingame_volume);
        LinearLayout levels = captionRow(s(R.string.ingame_side_levels));
        volumeSlider(levels, R.string.ingame_music_volume, Settings.MUSIC_VOLUME);
        volumeSlider(levels, R.string.ingame_effects_volume, Settings.EFFECTS_VOLUME);
        LinearLayout mute = captionRow(s(R.string.ingame_side_mute));
        toggle(mute, R.string.ingame_music_volume, Settings.MUSIC_ON, true);
        toggle(mute, R.string.ingame_effects_volume, Settings.EFFECTS_ON, true);
        help(R.string.ingame_volume_help);
    }

    /** A volume as a slider in a cell: "Music · 80 %" over it; 0..100 % in steps of 5, kept in `key`. */
    private void volumeSlider(LinearLayout parent, final int label, final String key) {
        LinearLayout cellView = column();
        cellView.setBackgroundDrawable(shape(SURFACE, BORDER, 6));
        cellView.setPadding(dp(12), dp(6), dp(12), dp(6));
        final TextView name = text("", 16, true);
        cellView.addView(name);
        final android.widget.SeekBar bar = new android.widget.SeekBar(getContext());
        bar.setMax(20);
        bar.setKeyProgressIncrement(1);
        int now = Math.max(0, Math.min(100, prefs.getInt(key, 100)));
        bar.setProgress(Math.round(now / 5f));
        name.setText(getContext().getString(R.string.ingame_toggle_value, s(label), now + " %"));
        bar.setOnSeekBarChangeListener(new android.widget.SeekBar.OnSeekBarChangeListener() {
            @Override
            public void onProgressChanged(android.widget.SeekBar seekBar, int progress, boolean fromUser) {
                name.setText(getContext().getString(R.string.ingame_toggle_value, s(label), progress * 5 + " %"));
                prefs.edit().putInt(key, progress * 5).apply();
                host.settingsChanged();
            }

            @Override
            public void onStartTrackingTouch(android.widget.SeekBar seekBar) {
            }

            @Override
            public void onStopTrackingTouch(android.widget.SeekBar seekBar) {
            }
        });
        cellView.addView(bar, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));
        parent.addView(cellView, cell());
    }

    /**
     * A switch through several values, "Name · value", each press the next (the main app's arrow selectors as one
     * button): `values` the texts, the step kept in `key` (int), lit when not the first.
     */
    private void cycle(LinearLayout parent, final int label, final String[] values, final String key, int now) {
        cycle(parent, label, values, key, now, null);
    }

    /** (1.3.6-OUYA) `changed` runs after each press: a cell that depends on this one (the laser visibility). */
    private void cycle(LinearLayout parent, final int label, final String[] values, final String key, int now,
            final Runnable changed) {
        final Button b = button("", null);
        final int[] step = {Math.max(0, Math.min(values.length - 1, now))};
        b.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                step[0] = (step[0] + 1) % values.length;
                prefs.edit().putInt(key, step[0]).apply();
                cycleLabel(b, label, values[step[0]], step[0] != 0);
                if (changed != null)
                    changed.run();
                host.settingsChanged();
            }
        });
        cycleLabel(b, label, values[step[0]], step[0] != 0);
        parent.addView(b, cell());
    }

    /**
     * "Laser visibility · Normal/Strong" (1.3.6-OUYA): lit only where Strong acts, with the aim sight Laser beam or
     * Laser dot (the main app's CoreMenu.showLaserVisibility); with the crosshair or off it stays, unlit.
     */
    private void showLaserVisibility(Button b) {
        boolean strong = Settings.laserVisibility(prefs) == 1;
        int sight = prefs.getInt(Settings.AIM_SIGHT, 0);
        cycleLabel(b, R.string.ingame_laser_visibility, s(strong ? R.string.ingame_laser_visibility_strong
                : R.string.ingame_laser_visibility_normal), strong && (sight == 0 || sight == 1));
    }

    private void cycleLabel(Button b, int label, String value, boolean lit) {
        b.setSelected(lit);
        b.setText(getContext().getString(R.string.ingame_toggle_value, s(label), value));
    }

    /** PERFORMANCE: frame skip, the performance cores and the Potato mode's effects. */
    private void performance() {
        heading(R.string.ingame_perf_section);
        choices(s(R.string.ingame_frame_skip), new String[] {s(R.string.ingame_off), s(R.string.ingame_skip_normal),
                s(R.string.ingame_skip_aggressive)}, new int[] {0, 1, 2}, Settings.frameSkip(prefs),
                Settings.FRAME_SKIP_LEVEL);
        // "Use performance cores" (1.0.0, wish of the project owner, 17.11.2026; off by default): one switch under
        // the frame skip's three, indented by the label column and as wide as the three (the project owner, 18.11.2026),
        // the label "Profile" beside it (22.11.2026)
        LinearLayout cores = captionRow(s(R.string.ingame_side_profile));
        toggle(cores, R.string.ingame_perf_cores, Settings.FAST_CORES);
        help(R.string.ingame_skip_normal_help);
        help(R.string.ingame_skip_aggressive_help);
        help(R.string.ingame_perf_help);
        // the Potato mode below PERFORMANCE (the project owner, 29.11.2026: from DISPLAY)
        // four switches, the particle effects one of them (wish of the project owner, 14.11.2026)
        heading(R.string.ingame_potato);
        // with the label "Effects" in the left column, the switches in two columns beside it (the project owner,
        // 22.11.2026)
        LinearLayout potato = captionRow(s(R.string.ingame_effects));
        toggle(potato, R.string.ingame_potato_weather, Settings.WEATHER);
        toggle(potato, R.string.ingame_potato_special, Settings.SPECIAL);
        LinearLayout light = captionRow("");
        toggle(light, R.string.ingame_potato_shadows, Settings.SHADOWS);
        toggle(light, R.string.ingame_potato_particles, Settings.PARTICLES_ON);
        // "Detailed lighting" alone over the whole row (the project owner, 19.12.2026)
        LinearLayout detail = captionRow("");
        toggle(detail, R.string.ouya_light_detail, Settings.DETAILED_LIGHT);
        // (test version 1.3.9-OUYA-tex1, the project owner, 27.12.2026) "Compressed textures" alone over the whole row
        // under "Detailed lighting", off by default, no star (on saves work); greyed out where the GPU has no S3TC
        LinearLayout textures = captionRow("");
        Button compressed = toggle(textures, R.string.ouya_compressed_textures, Settings.COMPRESSED_TEXTURES);
        if (host.noCompressedTextures())
            usable(compressed, false);
        help(R.string.ingame_potato_help);
        help(R.string.ouya_light_help);
        help(R.string.ouya_compressed_textures_help);
    }

    /** CONTROLS: with a touch screen the touch controls first, then the comfort controls and the assists. */
    private void controls() {
        // the touch controls first (the project owner, 29.11.2026), the comfort controls under them
        if (host.touchAvailable())
            touch();
        heading(R.string.ingame_comfort);
        // labels in the left column, the switches in two columns (the project owner, 22.11.2026): "Control type"
        // auto aim, always run, far camera, invert vertical; "Keyboard & mouse" reload without aiming (1.1.0);
        // "Assists" gentler QTEs, skip intro (1.1.0, from the next start)
        LinearLayout comfort = captionRow(s(R.string.ingame_side_control_type));
        toggle(comfort, R.string.ingame_auto_aim, Settings.AUTO_AIM);
        toggle(comfort, R.string.ingame_always_run, Settings.ALWAYS_RUN);
        LinearLayout camera = captionRow("");
        toggle(camera, R.string.ingame_far_camera, Settings.FAR_CAMERA);
        toggle(camera, R.string.ingame_aim_invert_v, Settings.INVERT);
        // 1.2.5-OUYA: "Aim sight" (laser beam, laser dot, crosshair, off) and "Aim curve"
        // 1.3.6-OUYA: "Laser visibility" Normal / Strong under them (the main app's 1.3.6), lit only where Strong acts,
        // over the whole row (the project owner, 19.12.2026, as in the main app)
        final Button laserVisibility = button("", null);
        final Runnable showLaser = new Runnable() {
            @Override
            public void run() {
                showLaserVisibility(laserVisibility);
            }
        };
        LinearLayout aiming = captionRow("");
        cycle(aiming, R.string.ingame_aim_sight, new String[] {s(R.string.ingame_aim_sight_beam),
                s(R.string.ingame_aim_sight_dot), s(R.string.ingame_aim_sight_cross), s(R.string.ingame_off)},
                Settings.AIM_SIGHT, prefs.getInt(Settings.AIM_SIGHT, 0), showLaser);
        toggle(aiming, R.string.ingame_aim_curve, Settings.AIM_CURVE);
        LinearLayout laser = captionRow("");
        laserVisibility.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                prefs.edit().putInt(Settings.LASER_VISIBILITY, 1 - Settings.laserVisibility(prefs)).apply();
                showLaserVisibility(laserVisibility);
                host.settingsChanged();
            }
        });
        showLaserVisibility(laserVisibility);
        laser.addView(laserVisibility, cell());
        // 1.3.7-OUYA: "Reload with L1" alone over the whole row, "Controller" beside it (the project owner,
        // 20.12.2026: its own switch, on), above the keyboard's
        LinearLayout controller = captionRow(s(R.string.ingame_map_controller));
        toggle(controller, R.string.ouya_reload_l1, Settings.RELOAD_L1, true);
        // "Reload without aiming" alone over the whole row (the project owner, 19.12.2026)
        LinearLayout reload = captionRow(s(R.string.ingame_map_keyboard));
        toggle(reload, R.string.ingame_quick_reload, Settings.QUICK_RELOAD);
        LinearLayout assists = captionRow(s(R.string.ingame_side_assists));
        toggle(assists, R.string.ingame_gentle_qte, Settings.GENTLE_QTE, true);
        toggle(assists, R.string.ingame_skip_intro, Settings.SKIP_INTRO);
        // 1.2.0-OUYA: "Rapid fire" and "Quick weapon switch" with its grenades (the main app's Controls -> Assists)
        // (the project owner, 29.11.2026) the quick weapon switch beside its grenades, rapid fire last
        LinearLayout assists2 = captionRow("");
        toggle(assists2, R.string.ingame_quick_weapon, Settings.QUICK_WEAPON);
        // 1.2.8-OUYA: "Grenades" Off / In the cycle / On D-pad up/down (the main app's 1.2.8)
        cycle(assists2, R.string.ingame_quick_grenades, new String[] {s(R.string.ingame_off),
                s(R.string.ingame_grenades_cycle), s(R.string.ingame_grenades_up_down)},
                Settings.QUICK_WEAPON_GRENADE_MODE, Settings.quickWeaponGrenades(prefs));
        // 1.2.5-OUYA: "Rapid fire" in four steps beside "Knife parry"
        LinearLayout assists3 = captionRow("");
        cycle(assists3, R.string.ingame_rapid_fire, new String[] {s(R.string.ingame_off),
                s(R.string.ingame_rapid_firearms), s(R.string.ingame_rapid_knife), s(R.string.ingame_rapid_both)},
                Settings.RAPID_MODE, Settings.rapidMode(prefs));
        toggle(assists3, R.string.ingame_knife_parry, Settings.KNIFE_PARRY);
        help(R.string.ingame_auto_aim_help);
        help(R.string.ingame_always_run_help);
        help(R.string.ingame_far_camera_help);
        help(R.string.ouya_invert_help);
        help(R.string.ingame_aim_sight_help);
        help(R.string.ingame_laser_visibility_help);
        help(R.string.ingame_aim_curve_help);
        help(R.string.ouya_reload_l1_help);
        // keyboard and mouse (1.0.0): the main app's default keys (OuyaKeyboard); "Reload without aiming" (1.1.0)
        help(R.string.ouya_keyboard_help);
        help(R.string.ingame_quick_reload_help);
        help(R.string.ouya_gentle_qte_help);
        help(R.string.ingame_skip_intro_help);
        help(R.string.ouya_quick_weapon_help);
        help(R.string.ingame_rapid_fire_help);
        help(R.string.ingame_knife_parry_help);
        // Ashley's catch-up (1.1.0, runtime/ashley_catchup.cpp): no switch, the game always does it
        help(R.string.ingame_ashley_hold_help);
    }

    /**
     * The minimap (1.2.0-OUYA, the main app's DISPLAY "Features"): on or off, beside it "Treasures and items" Off / On /
     * With hidden, which works only with the minimap on (greyed while it is off). Since 1.3.8-OUYA (the main app's 1.3.8)
     * the minimap over the whole row, under it "Treasures and items" and "Enemies" (only with the minimap on too).
     */
    private void minimapRows() {
        heading(R.string.ingame_minimap);
        LinearLayout row = captionRow(s(R.string.ingame_side_features));
        LinearLayout shows = captionRow("");
        final Button map = button("", null);
        final Button picks = button("", null);
        final Button enemies = button("", null);
        final int[] values = {R.string.ingame_off, R.string.ingame_on, R.string.ingame_minimap_pickups_hidden};
        map.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                boolean next = !map.isSelected();
                toggleLabel(map, R.string.ingame_minimap, next);
                prefs.edit().putBoolean(Settings.MINIMAP, next).apply();
                usable(picks, next);
                usable(enemies, next);
                host.settingsChanged();
            }
        });
        picks.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                int next = (Settings.minimapPickups(prefs) + 1) % 3;
                prefs.edit().putInt(Settings.MINIMAP_PICKUPS, next).apply();
                picksLabel(picks, values[next], next != 0);
                host.settingsChanged();
            }
        });
        enemies.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                boolean next = !enemies.isSelected();
                toggleLabel(enemies, R.string.ingame_minimap_enemies, next);
                prefs.edit().putBoolean(Settings.MINIMAP_ENEMIES, next).apply();
                host.settingsChanged();
            }
        });
        toggleLabel(map, R.string.ingame_minimap, Settings.minimap(prefs));
        int now = Settings.minimapPickups(prefs);
        picksLabel(picks, values[now], now != 0);
        toggleLabel(enemies, R.string.ingame_minimap_enemies, Settings.minimapEnemies(prefs));
        usable(picks, Settings.minimap(prefs));
        usable(enemies, Settings.minimap(prefs));
        row.addView(map, cell());
        shows.addView(picks, cell());
        shows.addView(enemies, cell());
        help(R.string.ingame_minimap_pickups_help);
        help(R.string.ingame_minimap_enemies_help);
    }

    private void picksLabel(Button b, int value, boolean lit) {
        b.setSelected(lit);
        b.setText(getContext().getString(R.string.ingame_toggle_value, s(R.string.ingame_minimap_pickups), s(value)));
    }

    // --- RetroTouch (wish of the project owner, 15.11.2026; the main app's touch settings) ----------------------

    private void touch() {
        heading(R.string.ingame_touch_controls);
        choices(s(R.string.ingame_touch_controls), new String[] {s(R.string.ingame_touch_auto),
                s(R.string.ingame_touch_force), s(R.string.ingame_touch_suppress)},
                new int[] {TouchShowRule.AUTO, TouchShowRule.FORCE, TouchShowRule.SUPPRESS}, Settings.touchMode(prefs),
                null);
        final Button[] mode = lastChoices;
        for (int i = 0; i < mode.length; i++) {
            final int index = i, value = i == 0 ? TouchShowRule.AUTO : i == 1 ? TouchShowRule.FORCE : TouchShowRule.SUPPRESS;
            mode[i].setOnClickListener(new View.OnClickListener() {
                @Override
                public void onClick(View v) {
                    select(mode, index);
                    prefs.edit().putInt(Settings.TOUCH_MODE, value).apply();
                    host.touchSettingsChanged(host.touchLook());
                }
            });
        }
        // the four skins of 1.0.0 across the row (RE, GC, PS2, XBOX; wish of the project owner, 17.11.2026)
        final Button[] style = choices(s(R.string.ingame_button_style), TouchStyle.NAMES,
                new int[] {TouchStyle.RE, TouchStyle.GC, TouchStyle.PS2, TouchStyle.XBOX}, host.touchLook(), null,
                false);
        for (int i = 0; i < style.length; i++) {
            final int index = i;
            style[i].setOnClickListener(new View.OnClickListener() {
                @Override
                public void onClick(View v) {
                    select(style, index);
                    host.touchSettingsChanged(index);
                }
            });
        }
        // the two switches beside the label "Comfort Controls", as wide as the rows above (wish of the project
        // owner, 15.11.2026)
        LinearLayout latches = captionRow(s(R.string.ingame_comfort));
        touchToggle(latches, R.string.ingame_latch, Settings.TOUCH_LATCH);
        touchToggle(latches, R.string.ingame_latch_b, Settings.TOUCH_LATCH_B);
        help(R.string.ingame_touch_help);
        help(R.string.ingame_button_style_help);
        help(R.string.ingame_latch_help);
    }

    private void touchToggle(LinearLayout parent, final int label, final String key) {
        final Button b = button("", null);
        b.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                boolean next = !b.isSelected();
                toggleLabel(b, label, next);
                prefs.edit().putBoolean(key, next).apply();
                host.touchSettingsChanged(host.touchLook());
            }
        });
        toggleLabel(b, label, prefs.getBoolean(key, false));
        parent.addView(b, cell());
    }

    // --- the cheats (the main app's CoreMenu.cheats, without the characters and the extra games) ---

    private void cheats() {
        // (1.3.0-OUYA) at the top, while a cheat that pauses them is on (the core's rule: Player incl. Steady aim,
        // Into the case to Merchant; not the costumes, not Enemies and world) or the game is marked
        achvCheatLine = text("", 15, true);
        achvCheatLine.setTextColor(GOLD);
        achvCheatLine.setPadding(dp(GAP), dp(10), dp(GAP), 0);
        body.addView(achvCheatLine);
        refreshAchvCheatLine();
        // the sections' names in the left column, their buttons in two columns beside them (the project owner,
        // 22.11.2026): Player, Weapons, Unlocks (before "General and inventory"); "Random items" left out
        LinearLayout player = captionRow(s(R.string.ingame_cheat_section_player));
        cheatSwitch(player, R.string.ingame_cheat_health, 1);
        cheatSwitch(player, R.string.ingame_cheat_ammo, 2);
        LinearLayout player2 = captionRow("");
        cheatSwitch(player2, R.string.ingame_cheat_invisible, 512);
        cheatSwitch(player2, R.string.ingame_cheat_onehit, 4);
        LinearLayout player3 = captionRow("");
        cheatSwitch(player3, R.string.ingame_cheat_steady, Settings.STEADY_AIM_BIT);
        costumeSwitch(player3);
        // 1.2.5-OUYA (the main app's 1.2.3): "Into the case" instead of the six weapon buttons, four pickers
        LinearLayout weapons = captionRow(s(R.string.ingame_side_into_case));
        cheatPicker(weapons, R.string.ingame_cheat_pick_weapon, PICK_WEAPONS, PICK_WEAPON_NAMES);
        cheatPicker(weapons, R.string.ingame_cheat_pick_special, PICK_SPECIALS, PICK_SPECIAL_NAMES);
        LinearLayout weapons2 = captionRow("");
        cheatPicker(weapons2, R.string.ingame_cheat_pick_upgrade, PICK_UPGRADES, PICK_UPGRADE_NAMES);
        cheatPicker(weapons2, R.string.ingame_cheat_pick_grenade, PICK_GRENADES, PICK_GRENADE_NAMES);
        // (the main app's 1.2.4) "Health": a First Aid Spray, the herbs
        LinearLayout health = captionRow(s(R.string.ingame_side_health));
        final Button spray = button(s(R.string.ingame_item_first_aid_spray), null);
        spray.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                flash(spray);
                putInCase(FIRST_AID_SPRAY, s(R.string.ingame_item_first_aid_spray), false);
            }
        });
        health.addView(spray, cell());
        cheatPicker(health, R.string.ingame_cheat_pick_herb, PICK_HERBS, PICK_HERB_NAMES);
        LinearLayout unlocks = captionRow(s(R.string.ingame_side_unlocks));
        cheatSwitch(unlocks, R.string.ingame_cheat_qte, 8);
        final Button extras = button(s(R.string.ingame_cheat_extras), null);
        extras.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                flash(extras);
                unlockExtras();
            }
        });
        unlocks.addView(extras, cell());
        LinearLayout inventory = captionRow("");
        cheatButton(inventory, 2, R.string.ingame_cheat_case);
        cheatButton(inventory, 3, R.string.ingame_cheat_money);
        // "Stack items" and "Refill ammo" (1.1.0, the main app's; action 10) under "Stacking" (1.2.0-OUYA)
        LinearLayout ammo = captionRow(s(R.string.ingame_side_stacking));
        stackSwitch(ammo);
        cheatButton(ammo, 10, R.string.ingame_cheat_refill);
        // 1.2.0-OUYA (the main app's 1.1.3): every weapon and every tune-up at the merchant; "Bloody mode"
        LinearLayout merchant = captionRow(s(R.string.ingame_side_merchant));
        toggle(merchant, R.string.ingame_cheat_merchant_weapons, Settings.MERCHANT_WEAPONS);
        toggle(merchant, R.string.ingame_cheat_merchant_tunes, Settings.MERCHANT_TUNES);
        LinearLayout world = captionRow(s(R.string.ingame_cheat_section_world));
        toggle(world, R.string.ingame_cheat_bloody, Settings.BLOODY);
        toggle(world, R.string.ingame_cheat_neck_break, Settings.NECK_BREAK);
        // 1.3.8-OUYA (the main app's 1.3.9): "Drops stay" under them, alone over the whole row as the OUYA's other
        // single buttons (the project owner, 19.12.2026)
        LinearLayout drops = captionRow("");
        toggle(drops, R.string.ingame_cheat_keep_drops, Settings.KEEP_DROPS);
        cheatStatus = text("", 15, false);
        cheatStatus.setTextColor(GOLD);
        cheatStatus.setPadding(dp(GAP), dp(6), dp(GAP), dp(2));
        cheatStatus.setVisibility(View.GONE);
        body.addView(cheatStatus);
        help(R.string.ingame_cheats_help);
        help(R.string.ingame_cheat_stack_help);
        help(R.string.ingame_cheat_refill_help);
        help(R.string.ingame_cheat_merchant_help);
        help(R.string.ingame_cheat_bloody_help);
        help(R.string.ingame_cheat_neck_break_help);
        help(R.string.ingame_cheat_keep_drops_help);
    }

    // "Into the case" (1.2.5-OUYA, the main app's CoreMenu.PICK_*): the core's action 0x100 + the item (runtime/cheats.cpp)
    static final int CHEAT_PUT = 0x100;
    static final int[] PICK_WEAPONS = {0x23, 0x21, 0x30, 0x25, 0x27, 0x36, 0x2C, 0x2E, 0x94, 0x2D, 0x2F, 0x29, 0x2A, 0x35};
    static final int[] PICK_WEAPON_NAMES = {R.string.ingame_item_handgun, R.string.ingame_item_punisher,
            R.string.ingame_item_tmp, R.string.ingame_item_red9, R.string.ingame_item_blacktail, R.string.ingame_cheat_mine,
            R.string.ingame_item_shotgun, R.string.ingame_item_rifle, R.string.ingame_item_riot_gun,
            R.string.ingame_item_striker, R.string.ingame_item_rifle_semi, R.string.ingame_item_broken_butterfly,
            R.string.ingame_cheat_killer7, R.string.ingame_cheat_rocket};
    static final int[] PICK_SPECIALS = {0x03, 0x34, 0x37, 0x6D};
    static final int[] PICK_SPECIAL_NAMES = {R.string.ingame_cheat_matilda, R.string.ingame_cheat_chicago,
            R.string.ingame_cheat_handcannon, R.string.ingame_item_infinite_launcher};
    static final int[] PICK_UPGRADES = {0x3F, 0x42, 0x43, 0x44, 0x45, 0xC5, 0xAA};
    static final int[] PICK_UPGRADE_NAMES = {R.string.ingame_item_silencer, R.string.ingame_item_stock_red9,
            R.string.ingame_item_stock_tmp, R.string.ingame_item_scope_rifle, R.string.ingame_item_scope_semi,
            R.string.ingame_item_scope_infrared, R.string.ingame_item_scope_mine};
    static final int[] PICK_GRENADES = {0x0E, 0x02, 0x01};
    static final int[] PICK_GRENADE_NAMES = {R.string.ingame_item_flash_grenade, R.string.ingame_item_incendiary,
            R.string.ingame_item_hand_grenade};
    static final int FIRST_AID_SPRAY = 0x05;
    static final int[] PICK_HERBS = {0x06, 0x19, 0x1C};
    static final int[] PICK_HERB_NAMES = {R.string.ingame_item_green_herb, R.string.ingame_item_red_herb,
            R.string.ingame_item_yellow_herb};

    /**
     * A picker of "Into the case" in a cell: "‹" and "›" choose, the middle ("Weapon" over "Red9") puts the item shown
     * into the case once (the main app's ArrowSelector with its action).
     */
    private void cheatPicker(LinearLayout parent, final int name, final int[] ids, final int[] names) {
        LinearLayout group = row();
        final int[] index = {0};
        final Button middle = button("", null);
        final Runnable show = new Runnable() {
            @Override
            public void run() {
                android.text.SpannableStringBuilder t = new android.text.SpannableStringBuilder(s(name) + "\n");
                int from = t.length();
                t.append(s(names[index[0]]));
                t.setSpan(new android.text.style.RelativeSizeSpan(0.75f), 0, from, 0);
                t.setSpan(new android.text.style.StyleSpan(Typeface.NORMAL), 0, from, 0);
                middle.setText(t);
            }
        };
        show.run();
        middle.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                flash(middle);
                putInCase(ids[index[0]], s(names[index[0]]), ids == PICK_SPECIALS);
            }
        });
        Button left = button("‹", new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                index[0] = (index[0] + ids.length - 1) % ids.length;
                show.run();
            }
        });
        Button right = button("›", new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                index[0] = (index[0] + 1) % ids.length;
                show.run();
            }
        });
        LinearLayout.LayoutParams arrow = new LinearLayout.LayoutParams(dp(44), ViewGroup.LayoutParams.MATCH_PARENT);
        LinearLayout.LayoutParams mid = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1);
        mid.leftMargin = dp(4);
        mid.rightMargin = dp(4);
        group.addView(left, arrow);
        group.addView(middle, mid);
        group.addView(right, arrow);
        LinearLayout.LayoutParams lp = cell();
        parent.addView(group, lp);
    }

    /** The core's action "into the case" for `item` (0x100 + item), its answer under the cheats. */
    private void putInCase(final int item, final String name, final boolean raises) {
        new Thread(new Runnable() {
            @Override
            public void run() {
                final int done = host.cheatAction(CHEAT_PUT + item);
                main.post(new Runnable() {
                    @Override
                    public void run() {
                        showCheatText(CHEAT_PUT + item, name, raises, done);
                    }
                });
            }
        }, "cheat").start();
    }

    /** "Stack ammo · Standard / 250 / 500 / 999" (1.1.0, the main app's selector): each press the next step. */
    private void stackSwitch(LinearLayout parent) {
        final Button b = button("", null);
        b.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                int next = (Settings.stackStep(prefs) + 1) % Settings.STACK_STEPS.length;
                prefs.edit().putInt(Settings.STACK_MAX, Settings.STACK_STEPS[next]).apply();
                stackLabel(b, next);
                host.settingsChanged();
            }
        });
        stackLabel(b, Settings.stackStep(prefs));
        parent.addView(b, cell());
    }

    private void stackLabel(Button b, int step) {
        b.setSelected(step != 0);
        b.setText(getContext().getString(R.string.ingame_toggle_value, s(R.string.ingame_cheat_stack),
                step == 0 ? s(R.string.ingame_stack_standard) : String.valueOf(Settings.STACK_STEPS[step])));
    }

    /** "Costumes · Normal / Leon's jacket / Special" (the main app's CoreMenu.costumeSwitch, 1.0.0): each press the
     *  next. Normal: the game's own. Leon's jacket: Leon keeps his brown jacket for the whole story (patches 0235,
     *  0236). Special: the special costumes of Leon and Ashley (COSTUME_BIT). */
    private void costumeSwitch(LinearLayout parent) {
        final int[] labels = {R.string.ingame_cheat_costume_normal, R.string.ingame_cheat_costume_jacket,
                R.string.ingame_cheat_costume_special};
        final Button b = button("", null);
        b.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                int next = (Settings.costume(prefs) + 1) % 3;
                int bits = Settings.cheats(prefs);
                bits = next == Settings.COSTUME_SPECIAL ? bits | Settings.COSTUME_BIT : bits & ~Settings.COSTUME_BIT;
                prefs.edit().putInt(Settings.CHEATS, bits)
                        .putBoolean(Settings.LEON_JACKET, next == Settings.COSTUME_JACKET).apply();
                costumeLabel(b, labels[next], next != Settings.COSTUME_NORMAL);
                host.settingsChanged();
            }
        });
        int now = Settings.costume(prefs);
        costumeLabel(b, labels[now], now != Settings.COSTUME_NORMAL);
        parent.addView(b, cell());
    }

    private void costumeLabel(Button b, int value, boolean lit) {
        b.setSelected(lit);
        b.setText(getContext().getString(R.string.ingame_toggle_value, s(R.string.ingame_cheat_costume), s(value)));
    }

    private void flash(final Button b) {
        b.setSelected(true);
        main.postDelayed(new Runnable() {
            @Override
            public void run() {
                b.setSelected(false);
            }
        }, 600);
    }

    private void cheatLine(String text) {
        if (cheatStatus == null)
            return;
        cheatStatus.setText(text);
        cheatStatus.setVisibility(View.VISIBLE);
    }

    /** "Unlock extra games" (re4_core_cheat_action 4): Assignment Ada and The Mercenaries; the title menu shows them
     *  after a restart of the game, now or later (the main app's CoreMenu.askRestartForExtras). */
    private void unlockExtras() {
        new Thread(new Runnable() {
            @Override
            public void run() {
                final int done = host.cheatAction(4);
                main.post(new Runnable() {
                    @Override
                    public void run() {
                        if (!isShowing())
                            return;
                        if (done == 1 || done == 2 || done == 3) {
                            // kept by the app as well: a system file read without it (no save since) gets it back
                            prefs.edit().putInt(Settings.CHEATS, Settings.cheats(prefs) | 16).apply();
                            host.settingsChanged();
                            if (done == 2)
                                cheatLine(s(R.string.ingame_cheat_extras_already));
                            else
                                askRestartForExtras();
                        } else {
                            showCheatResult(4, R.string.ingame_cheat_extras, done);
                        }
                    }
                });
            }
        }, "cheat").start();
    }

    private void askRestartForExtras() {
        android.app.AlertDialog dialog = new android.app.AlertDialog.Builder(getContext())
                .setTitle(R.string.ingame_language_restart_title)
                .setMessage(R.string.ingame_cheat_extras_text)
                .setNegativeButton(R.string.ingame_later, new android.content.DialogInterface.OnClickListener() {
                    @Override
                    public void onClick(android.content.DialogInterface d, int which) {
                        cheatLine(s(R.string.ingame_cheat_extras_later));
                    }
                })
                .setPositiveButton(R.string.ingame_restart, new android.content.DialogInterface.OnClickListener() {
                    @Override
                    public void onClick(android.content.DialogInterface d, int which) {
                        dismiss();
                        host.restartGame();
                    }
                }).create();
        showDialog(dialog, true);
    }

    private void cheatSwitch(LinearLayout parent, final int label, final int bit) {
        final Button b = button("", null);
        b.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                boolean next = !b.isSelected();
                toggleLabel(b, label, next);
                int bits = Settings.cheats(prefs);
                prefs.edit().putInt(Settings.CHEATS, next ? bits | bit : bits & ~bit).apply();
                host.settingsChanged();
            }
        });
        toggleLabel(b, label, (Settings.cheats(prefs) & bit) != 0);
        parent.addView(b, cell());
    }

    /** A button that changes the game once (the weapon, the case and the money stay in the next save): lit
     *  up for a moment, its answer below the buttons */
    private void cheatButton(LinearLayout parent, final int what, final int label) {
        final Button b = button(s(label), null);
        b.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                b.setSelected(true);
                main.postDelayed(new Runnable() {
                    @Override
                    public void run() {
                        b.setSelected(false);
                    }
                }, 600);
                new Thread(new Runnable() {
                    @Override
                    public void run() {
                        final int done = host.cheatAction(what);
                        main.post(new Runnable() {
                            @Override
                            public void run() {
                                showCheatResult(what, label, done);
                            }
                        });
                    }
                }, "cheat").start();
            }
        });
        parent.addView(b, cell());
    }

    private void showCheatResult(int what, int label, int done) {
        showCheatText(what, s(label), what == 1 || (what >= 5 && what < CHEAT_PUT), done);
    }

    private void showCheatText(int what, String label, boolean raises, int done) {
        if (!isShowing() || cheatStatus == null)
            return;
        final String text;
        if (done == 2 && what == 10)
            text = s(R.string.ingame_cheat_refill_full);
        else if (done == 1)
            text = getContext().getString(R.string.ingame_cheat_done, label);
        else if (done == 2 && raises)
            text = getContext().getString(R.string.ingame_cheat_raised, label);
        else if (done == 2)
            text = getContext().getString(R.string.ingame_cheat_already, label);
        else if (done == 0)
            text = s(R.string.ingame_cheat_not_now);
        else if (done == -1)
            text = s(R.string.ingame_cheat_no_room);
        else if (done == 3)
            text = s(R.string.ingame_cheat_queued);
        else
            text = s(R.string.ingame_cheat_unsupported);
        cheatStatus.setText(text);
        cheatStatus.setVisibility(View.VISIBLE);
    }

    @Override
    protected void onStart() {
        super.onStart();
        if (first != null)
            first.requestFocus();
    }

    // --- the instant save (wish of the project owner, 14.11.2026; the main app's CoreMenu.home) ------------

    private Button[] lastChoices;  // the buttons of the last choices() row
    private Button update;         // the update button in the header (OuyaUpdate)
    private static final int UPDATE_GREEN = 0xff2d5233, UPDATE_GREEN_EDGE = 0xff4f8a57;  // the main app's
    private static final int UPDATE_RED = 0xff7a2a26, UPDATE_RED_EDGE = 0xffb2463f;

    /** Green "Up to date" (off) or red "Update" (opens the release's page), as in the main app. */
    private void showUpdate(int state) {
        boolean older = state == OuyaUpdate.OLDER;
        int fill = older ? UPDATE_RED : UPDATE_GREEN, stroke = older ? UPDATE_RED_EDGE : UPDATE_GREEN_EDGE;
        StateListDrawable look = new StateListDrawable();
        look.addState(new int[] {android.R.attr.state_focused}, focused(fill));
        look.addState(new int[] {android.R.attr.state_pressed}, shape(fill, INK, 6));
        look.addState(new int[0], shape(fill, stroke, 6));
        update.setBackgroundDrawable(look);
        update.setTextColor(INK);
        update.setText(s(older ? R.string.ingame_update : R.string.ingame_up_to_date));
        update.setEnabled(older);
        update.setFocusable(older);
    }

    /** The newest release's page on GitHub in the browser; the OUYA may have none: then its address */
    private void openUpdate() {
        String page = OuyaUpdate.page(getContext());
        try {
            android.content.Intent view = new android.content.Intent(android.content.Intent.ACTION_VIEW,
                    android.net.Uri.parse(page));
            view.addFlags(android.content.Intent.FLAG_ACTIVITY_NEW_TASK);
            getContext().startActivity(view);
            android.widget.Toast.makeText(getContext(), R.string.ingame_update_page, android.widget.Toast.LENGTH_LONG)
                    .show();
        } catch (android.content.ActivityNotFoundException e) {
            android.widget.Toast.makeText(getContext(), getContext().getString(R.string.ouya_no_browser, page),
                    android.widget.Toast.LENGTH_LONG).show();
        }
    }
    private Button saveSlot, loadSlot;
    private TextView slotDetails, slotDate, slotStatus;
    private boolean slotPresent, working;

    private void instantSave() {
        heading(R.string.ingame_instant);
        LinearLayout slot = row();
        slot.setBackgroundDrawable(shape(0xff202720, BORDER, 6));
        LinearLayout metadata = column();
        metadata.setPadding(dp(12), dp(6), dp(12), dp(6));
        metadata.addView(text(s(R.string.ingame_slot), 18, true));
        slotDetails = text("", 15, false);
        slotDate = text("", 15, false);
        metadata.addView(slotDetails);
        metadata.addView(slotDate);
        slot.addView(metadata, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1));
        saveSlot = button(s(R.string.ingame_instant_save), new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                confirmInstant(1);
            }
        });
        loadSlot = button(s(R.string.ingame_instant_load), new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                confirmInstant(2);
            }
        });
        for (Button b : new Button[] {saveSlot, loadSlot}) {
            usable(b, false);
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(dp(170), ViewGroup.LayoutParams.WRAP_CONTENT);
            lp.setMargins(dp(GAP), dp(GAP), dp(GAP), dp(GAP));
            slot.addView(b, lp);
        }
        LinearLayout.LayoutParams frame = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT);
        frame.setMargins(dp(GAP), dp(GAP), dp(GAP), dp(GAP));
        body.addView(slot, frame);
        slotStatus = text(s(R.string.ingame_instant_checking), 15, false);
        slotStatus.setPadding(dp(GAP), dp(4), dp(GAP), dp(4));
        body.addView(slotStatus);
        main.post(new Runnable() {
            @Override
            public void run() {
                instant(0);
            }
        });
    }

    private void confirmInstant(final int operation) {
        if (working)
            return;
        if (operation == 1 && !slotPresent) {
            instant(1);
            return;
        }
        android.app.AlertDialog dialog = new android.app.AlertDialog.Builder(getContext())
                .setTitle(operation == 1 ? R.string.ingame_instant_overwrite_title : R.string.ingame_instant_load_title)
                .setMessage(operation == 1 ? R.string.ingame_instant_overwrite : R.string.ingame_instant_load_warning)
                .setNegativeButton(android.R.string.cancel, null)
                .setPositiveButton(operation == 1 ? R.string.ingame_replace : R.string.ingame_instant_load,
                        new android.content.DialogInterface.OnClickListener() {
                            @Override
                            public void onClick(android.content.DialogInterface d, int which) {
                                instant(operation);
                            }
                        }).create();
        showDialog(dialog, true);
    }

    /** 0 the slot's state, 1 save, 2 load (re4_core_instant), on a thread of its own */
    private void instant(final int operation) {
        if (working)
            return;
        working = true;
        saveSlot.setEnabled(false);
        loadSlot.setEnabled(false);
        showSlotStatus(operation == 0 ? R.string.ingame_instant_checking : R.string.ingame_instant_working);
        new Thread(new Runnable() {
            @Override
            public void run() {
                long[] result;
                try {
                    result = OuyaActivity.nativeInstant(operation);
                } catch (RuntimeException e) {
                    result = null;
                }
                final long[] done = result;
                main.post(new Runnable() {
                    @Override
                    public void run() {
                        working = false;
                        if (!isShowing())
                            return;
                        if (done == null || done.length < 9) {
                            showSlotStatus(R.string.ingame_instant_failed);
                            return;
                        }
                        showInstant(done);
                        if (operation == 2 && done[0] == 0)
                            dismiss();
                        else if (operation == 1 && done[0] == 0)
                            showSlotStatus(R.string.ingame_instant_saved);
                        if (!saveSlot.hasFocus() && !loadSlot.hasFocus() && getCurrentFocus() == null && first != null)
                            first.requestFocus();
                    }
                });
            }
        }, "InstantSlot").start();
    }

    private void showInstant(long[] data) {
        usable(saveSlot, data[2] != 0);  // the core: saving only while a game runs (not on the title screen)
        usable(loadSlot, data[3] != 0);
        if (data[0] == -1) {
            showSlotStatus(R.string.ingame_instant_unavailable);
            return;
        }
        slotPresent = data[1] != 0;
        if (slotPresent) {
            String room = String.format(Locale.ROOT, "r%03x", data[4]);
            String play = String.format(Locale.ROOT, "%02d:%02d:%02d", data[6] / 3600, data[6] / 60 % 60, data[6] % 60);
            slotDetails.setText(getContext().getString(R.string.ingame_slot_details,
                    String.format(Locale.ROOT, "%d–%d", data[5] / 100, data[5] % 100), room, play));
            String when = java.text.DateFormat.getDateTimeInstance(java.text.DateFormat.SHORT,
                    java.text.DateFormat.SHORT).format(new java.util.Date(data[7] * 1000));
            slotDate.setText(getContext().getString(R.string.ingame_slot_date, when));
        } else {
            slotDetails.setText(s(R.string.ingame_instant_empty));
            slotDate.setText("");
        }
        int status = R.string.ingame_instant_ready;
        if (data[0] == -5)
            status = R.string.ingame_instant_unsupported;
        else if (data[0] == -3)
            status = R.string.ingame_instant_damaged;
        else if (data[0] == -4)
            status = R.string.ingame_instant_failed;
        else if (data[2] == 0 && data[8] != 0)
            status = R.string.ingame_instant_no_save;
        else if (data[2] == 0 && data[3] == 0)
            status = R.string.ingame_instant_unavailable;
        showSlotStatus(status);
    }

    private void showSlotStatus(int message) {
        slotStatus.setText(s(message));
        slotStatus.setVisibility(message == R.string.ingame_instant_ready ? View.GONE : View.VISIBLE);
    }

    // --- MANAGEMENT and SOURCE (wish of the project owner, 14.11.2026; the main app's CoreMenu.management) -----
    // Android 4.1 has no file dialog: the exports go to the folder CubeEvil4-Potato on the drive with the game data,
    // the import lists the .gci and .zip files there and in the Download folders (OuyaPlayerData).

    static final String SOURCE_URL = "https://github.com/Andiweli/CubeEvil4-Android";
    private static final int WIPE_RED = 0xff4a2323, WIPE_RED_EDGE = 0xff7d3b3b, WIPE_TEXT = 0xffffd9d2;
    // re4_card_files.h
    private static final int CARD_OK = 0, CARD_NOCARD = -1, CARD_EXISTS = -2, CARD_NOSPACE = -3, CARD_BAD = -4,
            CARD_BUSY = -5;
    private TextView cardLine, sourceLine;

    private void management() {
        help(R.string.ouya_card_help);
        cardLine = text("", 15, false);
        cardLine.setTextColor(GOLD);
        cardLine.setPadding(dp(GAP), dp(2), dp(GAP), dp(2));
        cardLine.setVisibility(View.GONE);
        body.addView(cardLine);
        LinearLayout exports = buttonsRow();
        exports.addView(button(s(R.string.ingame_export), new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                export(false);
            }
        }), cell());
        exports.addView(button(s(R.string.ingame_export_zip), new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                export(true);
            }
        }), cell());
        LinearLayout imports = buttonsRow();
        imports.addView(button(s(R.string.ingame_import), new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                chooseImport();
            }
        }), cell());
        imports.addView(wipeButton(), cell());
        // "Import other discs" across the whole width
        LinearLayout discs = buttonsRow();
        discs.addView(button(s(R.string.ingame_import_discs), new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                dismiss();
                host.importDiscs();
            }
        }), cell());
        help(R.string.ingame_discs_help);
        appIconSection();
    }

    /**
     * "App icon" at the bottom of MANAGEMENT (1.3.5-OUYA, the project owner, 16.12.2026: "die icon wahl wie auch aus
     * der android version übernehmen und unter "management" platzieren"; the main app's CoreMenu.appIconSection): the
     * four icons side by side as square cells (the picture with the rounded corners of a launcher tile), the one the
     * app list shows now lit as a chosen button; the controller's focus moves along them, O on another one asks first
     * (the game restarts for it). Android 4.1 has no foreground on a button: the cells are image buttons in the
     * buttons' look.
     */
    private void appIconSection() {
        heading(R.string.ingame_app_icon);
        help(R.string.ouya_app_icon_help);
        LinearLayout row = buttonsRow();
        int current = OuyaAppIcon.current(getContext());
        for (int i = 0; i < OuyaAppIcon.PREVIEWS.length; i++) {
            final int index = i;
            android.widget.ImageButton b = new android.widget.ImageButton(getContext());
            b.setBackgroundDrawable(look());
            b.setImageDrawable(iconPreview(OuyaAppIcon.PREVIEWS[i], 52));
            b.setScaleType(android.widget.ImageView.ScaleType.CENTER);
            b.setPadding(dp(8), dp(10), dp(8), dp(10));
            b.setMinimumHeight(dp(72));
            b.setSelected(i == current);
            // the game must be able to restart for it (as "Delete All Data")
            b.setEnabled(host != null);
            b.setFocusable(host != null);
            b.setContentDescription(getContext().getString(R.string.ingame_app_icon_number, i + 1) + ", "
                    + s(i == current ? R.string.ingame_on : R.string.ingame_off));
            b.setOnClickListener(new View.OnClickListener() {
                @Override
                public void onClick(View v) {
                    if (index != OuyaAppIcon.current(getContext()))
                        askAppIcon(index);
                }
            });
            row.addView(b, cell());
        }
    }

    /** An app icon's picture for the menu: `sizeDp` square with the rounded corners of a launcher tile (22 %). */
    private android.graphics.drawable.Drawable iconPreview(int picture, int sizeDp) {
        int px = dp(sizeDp);
        android.graphics.Bitmap whole = android.graphics.BitmapFactory.decodeResource(getContext().getResources(),
                picture);
        android.graphics.Bitmap small = android.graphics.Bitmap.createScaledBitmap(whole, px, px, true);
        android.graphics.Bitmap tile = android.graphics.Bitmap.createBitmap(px, px,
                android.graphics.Bitmap.Config.ARGB_8888);
        android.graphics.Paint paint = new android.graphics.Paint(android.graphics.Paint.ANTI_ALIAS_FLAG);
        paint.setShader(new android.graphics.BitmapShader(small, android.graphics.Shader.TileMode.CLAMP,
                android.graphics.Shader.TileMode.CLAMP));
        float r = px * 0.22f;
        new android.graphics.Canvas(tile).drawRoundRect(new android.graphics.RectF(0, 0, px, px), r, r, paint);
        return new android.graphics.drawable.BitmapDrawable(getContext().getResources(), tile);
    }

    /** "Change the app icon?" with the new icon: the game restarts for it (progress not saved is lost), so the menu
     *  asks first; the focus starts on "Cancel" as the other restarts' questions. */
    private void askAppIcon(final int index) {
        android.app.AlertDialog dialog = new android.app.AlertDialog.Builder(getContext())
                .setTitle(R.string.ingame_app_icon)
                .setIcon(iconPreview(OuyaAppIcon.PREVIEWS[index], 40))
                .setMessage(R.string.ingame_app_icon_text)
                .setNegativeButton(R.string.ingame_cancel, null)
                .setPositiveButton(R.string.ingame_restart, new android.content.DialogInterface.OnClickListener() {
                    @Override
                    public void onClick(android.content.DialogInterface d, int which) {
                        dismiss();
                        host.appIconChanged(index);
                    }
                }).create();
        lastAppIconQuestion = dialog;
        showDialog(dialog, true);
    }
    /** The last "App icon" question, for the tests and the pictures. */
    android.app.AlertDialog lastAppIconQuestion;

    /** SOURCE AND UPDATES at the bottom of the main page (as the main app's since 1.1.0). */
    private void sourceSection() {
        heading(R.string.ingame_source);
        LinearLayout source = buttonsRow();
        source.addView(button(getContext().getString(R.string.ingame_source_line, SOURCE_URL),
                new View.OnClickListener() {
                    @Override
                    public void onClick(View v) {
                        openSource();
                    }
                }), cell());
        sourceLine = text("", 15, false);
        sourceLine.setPadding(dp(GAP), dp(2), dp(GAP), dp(2));
        sourceLine.setVisibility(View.GONE);
        body.addView(sourceLine);
        // below the link, centred (wish of the project owner, 15.11.2026): where the app comes from
        TextView only = text(s(R.string.ouya_source_only), 15, false);
        only.setGravity(Gravity.CENTER_HORIZONTAL);
        only.setPadding(dp(GAP), dp(6), dp(GAP), dp(10));
        body.addView(only, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));
    }

    /** The game's language with the European discs, as in the main app (CoreMenu.gameLanguage): the device's or one
     *  of the five; another language than now restarts the game (asked first). At the bottom of the menu (wish of
     *  the project owner, 15.11.2026). */
    private void gameLanguage() {
        heading(R.string.ingame_game_language);
        final String[] labels = {s(R.string.ingame_language_device), "English", "Deutsch", "Français", "Español",
                "Italiano"};
        final int[] values = {0, 2, 3, 4, 5, 6};
        final Button[] buttons = new Button[labels.length];
        final int now = Settings.gameLanguage(prefs);
        LinearLayout row = null;
        for (int i = 0; i < labels.length; i++) {
            if (i % 3 == 0)
                row = buttonsRow();
            final int index = i;
            buttons[i] = button(labels[i], new View.OnClickListener() {
                @Override
                public void onClick(View v) {
                    chooseLanguage(buttons, values, index);
                }
            });
            buttons[i].setSelected(values[i] == now);
            row.addView(buttons[i], cell());
        }
        help(R.string.ingame_language_help);
    }

    private void chooseLanguage(final Button[] buttons, final int[] values, final int index) {
        final int was = Settings.gameLanguage(prefs), want = values[index];
        if (want == was)
            return;
        if (OuyaActivity.effectiveLanguage(want) == OuyaActivity.effectiveLanguage(was)) {
            // the same language for the game (the device's is that one): kept, no restart
            select(buttons, index);
            host.gameLanguageChanged(want, false);
            return;
        }
        android.app.AlertDialog dialog = new android.app.AlertDialog.Builder(getContext())
                .setTitle(R.string.ingame_language_restart_title)
                .setMessage(R.string.ingame_language_restart_text)
                .setNegativeButton(android.R.string.cancel, null)
                .setPositiveButton(R.string.ingame_restart, new android.content.DialogInterface.OnClickListener() {
                    @Override
                    public void onClick(android.content.DialogInterface d, int which) {
                        select(buttons, index);
                        dismiss();
                        host.gameLanguageChanged(want, true);
                    }
                }).create();
        showDialog(dialog, true);
    }

    private void cardMessage(final String text) {
        main.post(new Runnable() {
            @Override
            public void run() {
                if (cardLine == null)
                    return;
                cardLine.setText(text);
                cardLine.setVisibility(View.VISIBLE);
            }
        });
    }

    /** "Delete All Data" in a quiet red, as the main app's */
    private Button wipeButton() {
        Button wipe = button(s(R.string.ingame_wipe), new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                askWipe();
            }
        });
        return quietRed(wipe);
    }

    /** The quiet red of "Delete All Data" (and the achievements' "Reset…") */
    private Button quietRed(Button wipe) {
        StateListDrawable quiet = new StateListDrawable();
        quiet.addState(new int[] {android.R.attr.state_focused}, focused(WIPE_RED));
        quiet.addState(new int[] {android.R.attr.state_pressed}, shape(WIPE_RED, GOLD, 6));
        quiet.addState(new int[0], shape(WIPE_RED, WIPE_RED_EDGE, 6));
        wipe.setBackgroundDrawable(quiet);
        wipe.setTextColor(WIPE_TEXT);
        return wipe;
    }

    private void askWipe() {
        android.app.AlertDialog dialog = new android.app.AlertDialog.Builder(getContext())
                .setTitle(R.string.ingame_wipe)
                .setMessage(R.string.ouya_wipe_text)
                .setNegativeButton(R.string.ingame_wipe_cancel, null)
                .setPositiveButton(R.string.ingame_wipe_yes, new android.content.DialogInterface.OnClickListener() {
                    @Override
                    public void onClick(android.content.DialogInterface d, int which) {
                        dismiss();
                        host.wipePlayerData();
                    }
                }).create();
        showDialog(dialog, true);
    }

    /** The card's files as .gci (Dolphin's names), or with the instant save in one .zip (the main app's format) */
    private void export(final boolean zip) {
        final java.io.File data = host.gameData();
        if (data == null)
            return;
        new Thread(new Runnable() {
            @Override
            public void run() {
                String[] rows = OuyaActivity.nativeCardList();
                if (rows == null) {
                    cardMessage(s("busy".equals(OuyaActivity.nativeCardNote()) ? R.string.ingame_card_busy
                            : R.string.ingame_card_none));
                    return;
                }
                java.util.List<String> names = new java.util.ArrayList<String>();
                java.util.List<byte[]> files = new java.util.ArrayList<byte[]>();
                for (String row : rows) {
                    String[] f = row.split("\t");
                    int index;
                    try {
                        index = Integer.parseInt(f[0]);
                    } catch (NumberFormatException e) {
                        continue;
                    }
                    byte[] gci = OuyaActivity.nativeCardExport(index);
                    if (gci == null)
                        continue;
                    String name = OuyaActivity.nativeCardFileName(index);
                    names.add(OuyaPlayerData.safeName(name != null ? name : (f.length > 1 ? f[1] : "file" + index)
                            + (name != null && name.endsWith(".gci") ? "" : ".gci")));
                    files.add(gci);
                }
                java.io.File folder = OuyaPlayerData.exportFolder(data);
                java.io.File target = folder;
                boolean withAchievements = false;
                try {
                    if (zip) {
                        target = new java.io.File(folder, OuyaPlayerData.zipName(System.currentTimeMillis()));
                        // (1.3.0-OUYA) the achievements: the core writes its counters first (op 0), then the file
                        OuyaActivity.nativeAchievements(0, 0);
                        byte[] achievements = OuyaPlayerData.achievements(data);
                        withAchievements = achievements != null;
                        OuyaPlayerData.writeZip(target, names, files, OuyaPlayerData.instant(data), achievements,
                                appVersion(), android.os.Build.MODEL);
                    } else {
                        for (int i = 0; i < files.size(); i++)
                            OuyaPlayerData.write(new java.io.File(folder, names.get(i)), files.get(i));
                    }
                } catch (java.io.IOException e) {
                    cardMessage(getContext().getString(R.string.ouya_export_failed, target.getPath()) + " ("
                            + e.getMessage() + ")");
                    return;
                }
                String count = getContext().getResources().getQuantityString(R.plurals.ingame_exported,
                        zip ? 1 : files.size(), zip ? 1 : files.size());
                cardMessage(count + " " + getContext().getString(R.string.ouya_exported_to, target.getPath())
                        + (withAchievements ? "\n" + s(R.string.ingame_backup_with_achievements) : ""));
            }
        }, "Export").start();
    }

    private String appVersion() {
        try {
            return "CubeEvil4 Potato " + getContext().getPackageManager()
                    .getPackageInfo(getContext().getPackageName(), 0).versionName;
        } catch (android.content.pm.PackageManager.NameNotFoundException e) {
            return "CubeEvil4 Potato";
        }
    }

    /** The .gci and .zip files of the export folder and the Download folders, newest first; one is imported */
    private void chooseImport() {
        final java.io.File data = host.gameData();
        if (data == null)
            return;
        final java.util.List<java.io.File> found = OuyaPlayerData.candidates(data);
        if (found.isEmpty()) {
            cardMessage(getContext().getString(R.string.ouya_import_none, OuyaPlayerData.exportFolder(data).getPath()));
            return;
        }
        String[] labels = new String[found.size()];
        for (int i = 0; i < labels.length; i++)
            labels[i] = found.get(i).getName() + "\n" + found.get(i).getParent();
        android.app.AlertDialog dialog = new android.app.AlertDialog.Builder(getContext())
                .setTitle(R.string.ingame_import)
                .setItems(labels, new android.content.DialogInterface.OnClickListener() {
                    @Override
                    public void onClick(android.content.DialogInterface d, int which) {
                        importFile(found.get(which), data);
                    }
                })
                .setNegativeButton(android.R.string.cancel, null).create();
        showDialog(dialog, false);
    }

    private void importFile(final java.io.File file, final java.io.File data) {
        new Thread(new Runnable() {
            @Override
            public void run() {
                final java.util.List<String> names = new java.util.ArrayList<String>();
                final java.util.List<byte[]> files = new java.util.ArrayList<byte[]>();
                byte[] instant = null, achievements = null;
                try {
                    if (file.getName().toLowerCase(Locale.ROOT).endsWith(".zip")) {
                        OuyaPlayerData.Zip z = OuyaPlayerData.readZip(file);
                        names.addAll(z.names);
                        files.addAll(z.files);
                        instant = z.instant;
                        achievements = z.achievements;
                    } else {
                        names.add(file.getName());
                        files.add(OuyaPlayerData.read(file, 4 << 20));
                    }
                } catch (java.io.IOException e) {
                    cardMessage(getContext().getString(R.string.ingame_import_bad, file.getName(), e.getMessage()));
                    return;
                }
                StringBuilder report = new StringBuilder();
                final java.util.List<Integer> exist = new java.util.ArrayList<Integer>();
                for (int i = 0; i < files.size(); i++) {
                    int r = OuyaActivity.nativeCardImport(files.get(i), false);
                    if (r == CARD_EXISTS)
                        exist.add(i);
                    else
                        line(report, importResult(r, names.get(i)));
                }
                if (instant != null) {
                    try {
                        OuyaPlayerData.writeInstant(data, instant);
                        line(report, getContext().getString(R.string.ingame_imported, s(R.string.ingame_instant)));
                    } catch (java.io.IOException e) {
                        line(report, getContext().getString(R.string.ingame_import_bad, s(R.string.ingame_instant),
                                e.getMessage()));
                    }
                }
                if (achievements != null)
                    line(report, importAchievements(data, achievements));
                if (report.length() > 0)
                    cardMessage(report.toString());
                if (!exist.isEmpty()) {
                    final String before = report.toString();
                    main.post(new Runnable() {
                        @Override
                        public void run() {
                            askReplace(names, files, exist, before);
                        }
                    });
                } else if (report.length() == 0) {
                    cardMessage(getContext().getString(R.string.ingame_import_bad, file.getName(), "-"));
                }
                if (instant != null)
                    main.post(new Runnable() {
                        @Override
                        public void run() {
                            if (isShowing() && !working)
                                instant(0);
                        }
                    });
            }
        }, "Import").start();
    }

    /** (1.3.0-OUYA, the main app's CoreActivity.importAchievements) The ZIP's achievements joined with this device's
     *  (nothing taken away), written to the data folder and read again by the core (op 4); the report's line. */
    private String importAchievements(java.io.File data, byte[] file) {
        try {
            int n = OuyaPlayerData.mergeAchievements(data, OuyaActivity.nativeAchievementsState(), file);
            OuyaActivity.nativeAchievements(4, 0);
            android.util.Log.i("RE4OUYA", "import: achievements joined, " + n + " of " + Achievements.SHOWN
                    + " unlocked");
            return getContext().getString(R.string.ingame_backup_achievements_imported, n, Achievements.SHOWN);
        } catch (java.io.IOException e) {
            android.util.Log.w("RE4OUYA", "import: achievements: " + e);
            return getContext().getString(R.string.ingame_backup_achievements_bad, String.valueOf(e.getMessage()));
        } catch (RuntimeException e) {
            android.util.Log.w("RE4OUYA", "import: achievements: " + e);
            return getContext().getString(R.string.ingame_backup_achievements_bad, String.valueOf(e.getMessage()));
        }
    }

    private static void line(StringBuilder report, String text) {
        if (report.length() > 0)
            report.append('\n');
        report.append(text);
    }

    private String importResult(int r, String name) {
        switch (r) {
        case CARD_OK: return getContext().getString(R.string.ingame_imported, name);
        case CARD_NOSPACE: return getContext().getString(R.string.ingame_import_no_space, name);
        case CARD_BUSY: return getContext().getString(R.string.ingame_import_busy, name);
        case CARD_NOCARD: return getContext().getString(R.string.ingame_import_no_card, name);
        default: return getContext().getString(R.string.ingame_import_bad, name, OuyaActivity.nativeCardNote());
        }
    }

    /** Files of that name are on the card already: replace them all, or keep the card's */
    private void askReplace(final java.util.List<String> names, final java.util.List<byte[]> files,
            final java.util.List<Integer> exist, final String before) {
        StringBuilder which = new StringBuilder();
        for (int i : exist) {
            if (which.length() > 0)
                which.append(", ");
            which.append(names.get(i));
        }
        android.app.AlertDialog dialog = new android.app.AlertDialog.Builder(getContext())
                .setMessage(getContext().getString(R.string.ingame_import_exists, which.toString()))
                .setNegativeButton(android.R.string.cancel, null)
                .setPositiveButton(R.string.ingame_replace, new android.content.DialogInterface.OnClickListener() {
                    @Override
                    public void onClick(android.content.DialogInterface d, int w) {
                        new Thread(new Runnable() {
                            @Override
                            public void run() {
                                StringBuilder report = new StringBuilder(before);
                                for (int i : exist)
                                    line(report, importResult(OuyaActivity.nativeCardImport(files.get(i), true),
                                            names.get(i)));
                                cardMessage(report.toString());
                            }
                        }, "Import").start();
                    }
                }).create();
        showDialog(dialog, true);
    }

    /** The source on GitHub; the OUYA may have no browser: then the address below the button */
    private void openSource() {
        try {
            android.content.Intent view = new android.content.Intent(android.content.Intent.ACTION_VIEW,
                    android.net.Uri.parse(SOURCE_URL));
            view.addFlags(android.content.Intent.FLAG_ACTIVITY_NEW_TASK);
            getContext().startActivity(view);
        } catch (android.content.ActivityNotFoundException e) {
            sourceLine.setText(getContext().getString(R.string.ouya_no_browser, SOURCE_URL));
            sourceLine.setVisibility(View.VISIBLE);
        }
    }

    /** A dialog over the menu with the OUYA controller: O chooses, A cancels; the focus on "Cancel" first */
    private void showDialog(final android.app.AlertDialog dialog, final boolean focusCancel) {
        dialog.setOnKeyListener(new android.content.DialogInterface.OnKeyListener() {
            @Override
            public boolean onKey(android.content.DialogInterface d, int key, KeyEvent event) {
                key = OuyaNumberedPad.code(key);  // (1.2.10-OUYA) a numbered button: 3 chooses, 4 cancels
                if (key == KeyEvent.KEYCODE_BUTTON_A)
                    return dialog.getWindow().superDispatchKeyEvent(new KeyEvent(event.getDownTime(),
                            event.getEventTime(), event.getAction(), KeyEvent.KEYCODE_DPAD_CENTER,
                            event.getRepeatCount()));
                if (key == KeyEvent.KEYCODE_BUTTON_B) {
                    if (event.getAction() == KeyEvent.ACTION_UP)
                        dialog.cancel();
                    return true;
                }
                return false;
            }
        });
        if (focusCancel)
            dialog.setOnShowListener(new android.content.DialogInterface.OnShowListener() {
                @Override
                public void onShow(android.content.DialogInterface d) {
                    Button cancel = dialog.getButton(android.app.AlertDialog.BUTTON_NEGATIVE);
                    if (cancel != null)
                        cancel.requestFocus();
                }
            });
        dialog.show();
    }

    // --- ACHIEVEMENTS (1.3.0-OUYA, the main app's 1.3.0 CoreMenu; the project owner's decision of 11.12.2026: the main
    // page's entry between the instant save and the pages, a list page; Achievements; 19, without "Seeing Red"; 29 since 1.3.2-OUYA, 30 since 1.3.5-OUYA) -----

    /** The core's achievements now; none unlocked before the game runs. */
    private Achievements.State achievementState() {
        Achievements.State st = Achievements.fromCore();
        return st != null ? st : new Achievements.State();
    }

    /** Right to left (Arabic): Android 4.1 has no layout direction, the rows are put together the other way round. */
    private static boolean rightToLeft() { return Achievements.rightToLeft(Locale.getDefault()); }

    /** A text of the achievements' pages, at the row's start (its right edge right to left). */
    private TextView achvText(String label, int size, boolean bold, boolean rtl) {
        TextView v = text(label, size, bold);
        v.setGravity(rtl ? Gravity.RIGHT : Gravity.LEFT);
        return v;
    }

    /** "7 / 30 unlocked · Last: Hunting Season" (only the count before the first one). */
    private String achievementLine(Achievements.State st) {
        String count = getContext().getString(R.string.ingame_achv_summary, st.unlocked(), Achievements.SHOWN);
        int last = st.last();
        return last == 0 ? count
                : count + "  ·  " + getContext().getString(R.string.ingame_achv_last, s(Achievements.def(last).name));
    }

    /** The main page's section: one button over the whole width with the chalice, "Achievements ›", the count with the
     *  last one, and the bar inside it; it opens the list page. */
    private void achievementsSection() {
        heading(R.string.ingame_achievements);
        Achievements.State st = achievementState();
        final boolean rtl = rightToLeft();
        LinearLayout r = buttonsRow();
        AchievementViews.Entry entry = new AchievementViews.Entry(getContext(), rtl);
        style(entry, "", new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                showPage(ACHIEVEMENTS, null);
            }
        });
        android.text.SpannableStringBuilder label = new android.text.SpannableStringBuilder(
                s(R.string.ingame_achievements) + (rtl ? "   ‹\n" : "   ›\n"));
        int from = label.length();
        label.append(achievementLine(st));
        label.setSpan(new android.text.style.StyleSpan(Typeface.BOLD), 0, from, 0);
        label.setSpan(new android.text.style.RelativeSizeSpan(15f / 19f), from, label.length(), 0);
        entry.setTypeface(Typeface.DEFAULT, Typeface.NORMAL);
        entry.setTextSize(19);
        entry.setText(label);
        entry.setGravity((rtl ? Gravity.RIGHT : Gravity.LEFT) | Gravity.CENTER_VERTICAL);
        android.graphics.drawable.BitmapDrawable cup = new android.graphics.drawable.BitmapDrawable(
                getContext().getResources(), AchievementIcon.chalice(false));
        cup.setFilterBitmap(true);
        cup.setBounds(0, 0, dp(44), dp(32));
        entry.setCompoundDrawables(rtl ? null : cup, null, rtl ? cup : null, null);
        entry.setCompoundDrawablePadding(dp(14));
        entry.setPadding(dp(14), dp(10), dp(14), entry.barRoom());
        entry.setMinHeight(dp(84));
        entry.setMinimumHeight(dp(84));
        entry.set((float) st.unlocked() / Achievements.SHOWN);
        entry.setContentDescription(s(R.string.ingame_achievements) + ". " + achievementLine(st));
        r.addView(entry, cell());
        navigation[ACHIEVEMENTS] = entry;
    }

    /**
     * The list page (the main app's: "Erfolgsseite als Liste"): the summary with its bar; the switches "Pop-ups" and
     * "Sound" and "Reset…" in the quiet red (it asks first); what blocks them now; the help; then the 30 in their
     * groups, each with the chalice (grey while locked, a lock for a secret one), its name ("???" while a secret one is
     * locked), its text, the progress of a counted one and the date it was unlocked. The controller moves through the
     * rows (focusable, not pressable).
     */
    private void achievements() {
        final Achievements.State st = achievementState();
        final Locale locale = Locale.getDefault();
        final boolean rtl = rightToLeft();
        LinearLayout card = row();
        card.setBackgroundDrawable(shape(0xff202720, BORDER, 6));
        card.setPadding(dp(rtl ? 16 : 14), dp(12), dp(rtl ? 14 : 16), dp(12));
        android.widget.ImageView cup = new android.widget.ImageView(getContext());
        cup.setImageBitmap(AchievementIcon.chalice(false));
        cup.setScaleType(android.widget.ImageView.ScaleType.FIT_CENTER);
        cup.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        LinearLayout words = column();
        words.setPadding(rtl ? 0 : dp(14), 0, rtl ? dp(14) : 0, 0);
        words.addView(achvText(getContext().getString(R.string.ingame_achv_summary, st.unlocked(), Achievements.SHOWN),
                20, true, rtl));
        int last = st.last();
        words.addView(achvText(last == 0 ? s(R.string.ingame_achv_none_yet)
                : getContext().getString(R.string.ingame_achv_last, s(Achievements.def(last).name)) + "  ·  "
                        + Achievements.date(st.when[last], locale), 15, false, rtl));
        AchievementViews.Bar bar = new AchievementViews.Bar(getContext(), rtl);
        bar.set((float) st.unlocked() / Achievements.SHOWN);
        LinearLayout.LayoutParams barPlace = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(6));
        barPlace.topMargin = dp(10);
        words.addView(bar, barPlace);
        LinearLayout.LayoutParams cupPlace = new LinearLayout.LayoutParams(dp(66), dp(48));
        LinearLayout.LayoutParams wordsPlace = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1);
        if (rtl) {
            card.addView(words, wordsPlace);
            card.addView(cup, cupPlace);
        } else {
            card.addView(cup, cupPlace);
            card.addView(words, wordsPlace);
        }
        LinearLayout.LayoutParams frame = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT);
        frame.setMargins(dp(GAP), dp(GAP + 4), dp(GAP), dp(GAP));
        body.addView(card, frame);
        // the three in one row, equally wide (the project owner, 11.12.2026, as in the main app): Pop-ups | Sound |
        // Reset… (red, asks first); mirrored right to left; the controller moves left/right through them
        LinearLayout buttons = buttonsRow();
        Button reset = quietRed(button(s(R.string.ingame_achv_reset), new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                askResetAchievements();
            }
        }));
        if (rtl)
            buttons.addView(reset, cell());
        toggle(buttons, rtl ? R.string.ingame_achv_sound : R.string.ingame_achv_popups,
                rtl ? Achievements.SOUND : Achievements.POPUPS, true);
        toggle(buttons, rtl ? R.string.ingame_achv_popups : R.string.ingame_achv_sound,
                rtl ? Achievements.POPUPS : Achievements.SOUND, true);
        if (!rtl)
            buttons.addView(reset, cell());
        if (st.paused || st.marked) {
            TextView why = achvText(s(st.marked ? R.string.ingame_achv_marked : R.string.ingame_achv_paused), 15, true,
                    rtl);
            why.setTextColor(GOLD);
            why.setPadding(dp(GAP), dp(6), dp(GAP), dp(2));
            body.addView(why);
        }
        help(R.string.ingame_achv_help);
        for (int group = 0; group < Achievements.GROUP_NAMES.length; group++) {
            heading(Achievements.GROUP_NAMES[group]);
            // the group "Weapons" (1.3.2-OUYA, the main app's layout B of 12.12.2026) two to a row, equally wide and
            // high, mirrored right to left; the controller moves up/down and left/right between them
            boolean two = group == Achievements.WEAPONS;
            LinearLayout pair = null;
            for (Achievements.Def d : Achievements.ALL)
                if (d.group == group) {
                    if (two && (pair == null || pair.getChildCount() == 2)) {
                        pair = buttonsRow();
                        pair.setPadding(dp(GAP / 2), 0, dp(GAP / 2), 0);
                    }
                    achievementRow(d, st, locale, rtl, two ? pair : null);
                }
        }
    }

    /** One of the list: focusable (the controller scrolls through them), not pressable; into `pair` (two to a row)
     *  when given. */
    private void achievementRow(Achievements.Def d, Achievements.State st, Locale locale, boolean rtl, LinearLayout pair) {
        final boolean open = st.when[d.id] != 0, hidden = d.secret && !open;
        final int fill = open ? SURFACE : 0xff1c221e;
        LinearLayout row = row();
        StateListDrawable look = new StateListDrawable();
        look.addState(new int[] {android.R.attr.state_focused}, focused(fill));
        look.addState(new int[0], shape(fill, open ? 0xff5a5640 : BORDER, 6));
        row.setBackgroundDrawable(look);
        row.setFocusable(true);
        row.setPadding(dp(rtl ? 16 : 12), dp(10), dp(rtl ? 12 : 16), dp(10));
        android.widget.ImageView icon = new android.widget.ImageView(getContext());
        icon.setScaleType(android.widget.ImageView.ScaleType.FIT_CENTER);
        icon.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        if (hidden) {
            icon.setImageBitmap(AchievementIcon.lock());
        } else {
            icon.setImageBitmap(AchievementIcon.chalice(d.hard));
            if (!open) {
                icon.setColorFilter(AchievementIcon.lockedFilter());
                icon.setImageAlpha(150);
            }
        }
        LinearLayout.LayoutParams iconPlace = new LinearLayout.LayoutParams(dp(55), dp(40));
        iconPlace.gravity = Gravity.CENTER_VERTICAL;
        LinearLayout words = column();
        words.setPadding(rtl ? 0 : dp(14), 0, rtl ? dp(14) : 0, 0);
        String nameText = hidden ? "???" : s(d.name), whatText = hidden ? s(R.string.ingame_achv_secret_text) : s(d.text);
        TextView name = achvText(nameText, 17, true, rtl);
        if (!open)
            name.setTextColor(0xffc9ccc2);
        words.addView(name);
        TextView what = achvText(whatText, 15, false, rtl);
        if (!open)
            what.setTextColor(0xff8d968b);
        words.addView(what);
        StringBuilder said = new StringBuilder(nameText).append(". ").append(whatText);
        if (d.goal > 0 && !hidden) {
            LinearLayout progress = row();
            AchievementViews.Bar bar = new AchievementViews.Bar(getContext(), rtl);
            bar.set(Achievements.fraction(d, st));
            LinearLayout.LayoutParams barPlace = new LinearLayout.LayoutParams(0, dp(6), 1);
            barPlace.gravity = Gravity.CENTER_VERTICAL;
            String counted = Achievements.progress(d, st, locale);
            TextView number = text(counted, 14, false);
            number.setTextColor(open ? GOLD : MUTED);
            if (rtl) {
                barPlace.leftMargin = dp(12);
                progress.addView(number);
                progress.addView(bar, barPlace);
            } else {
                barPlace.rightMargin = dp(12);
                progress.addView(bar, barPlace);
                progress.addView(number);
            }
            LinearLayout.LayoutParams place = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT);
            place.topMargin = dp(6);
            words.addView(progress, place);
            said.append(". ").append(counted);
        }
        if (open) {
            String on = getContext().getString(R.string.ingame_achv_unlocked_on, Achievements.date(st.when[d.id], locale));
            TextView date = achvText(on, 14, false, rtl);
            date.setTextColor(GOLD);
            date.setPadding(0, dp(4), 0, 0);
            words.addView(date);
            said.append(". ").append(on);
        }
        LinearLayout.LayoutParams wordsPlace = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1);
        if (rtl) {
            row.addView(words, wordsPlace);
            row.addView(icon, iconPlace);
        } else {
            row.addView(icon, iconPlace);
            row.addView(words, wordsPlace);
        }
        row.setContentDescription(said);
        if (pair != null) {
            LinearLayout.LayoutParams half = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1);
            half.setMargins(dp(GAP / 2), dp(GAP / 2 + 1), dp(GAP / 2), dp(GAP / 2 + 1));
            pair.addView(row, rtl ? 0 : pair.getChildCount(), half);
            return;
        }
        LinearLayout.LayoutParams place = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT);
        place.setMargins(dp(GAP), dp(GAP / 2 + 1), dp(GAP), dp(GAP / 2 + 1));
        body.addView(row, place);
    }

    /** "Reset…": asks first (as "Delete All Data", the focus on "Cancel"), then all of them and their counters go (the
     *  core, op 3). */
    private void askResetAchievements() {
        android.app.AlertDialog dialog = new android.app.AlertDialog.Builder(getContext())
                .setTitle(R.string.ingame_achv_reset_title)
                .setMessage(getContext().getString(R.string.ingame_achv_reset_text, Achievements.SHOWN))
                .setNegativeButton(R.string.ingame_wipe_cancel, null)
                .setPositiveButton(R.string.ingame_achv_reset_yes, new android.content.DialogInterface.OnClickListener() {
                    @Override
                    public void onClick(android.content.DialogInterface d, int which) {
                        int r;
                        try {
                            r = OuyaActivity.nativeAchievements(3, 0);
                        } catch (UnsatisfiedLinkError e) {
                            r = -1;
                        }
                        android.util.Log.i("RE4OUYA", "achievements reset in the menu (" + r + ")");
                        if (isShowing() && page == ACHIEVEMENTS)
                            showPage(ACHIEVEMENTS, null);
                    }
                }).create();
        showDialog(dialog, true);
    }

    /** The cheat page's line: "Cheats on – achievements paused" while a cheat that pauses them is on (the core's bit 1:
     *  the sections Player, Steady aim too, to Merchant; not the costumes, not Enemies and world), the game's mark when
     *  it has one; nothing else. Asked of the core twice a second while the page shows. */
    private void refreshAchvCheatLine() {
        if (achvCheatLine == null || page != CHEATS)
            return;
        int state;
        try {
            state = OuyaActivity.nativeAchievements(0, 0);
        } catch (UnsatisfiedLinkError e) {
            state = -1;
        }
        int line = state < 0 ? 0 : (state & 4) != 0 ? R.string.ingame_achv_marked
                : (state & 2) != 0 ? R.string.ingame_achv_paused : 0;
        achvCheatLine.setText(line == 0 ? "" : s(line));
        achvCheatLine.setVisibility(line == 0 ? View.GONE : View.VISIBLE);
        main.removeCallbacks(achvCheatWatch);
        if (isShowing())
            main.postDelayed(achvCheatWatch, 500);
    }

    // --- the main app's building blocks (CoreMenu), for Android 4.1 --------------------------------

    private String s(int id) { return getContext().getString(id); }

    private int dp(int n) { return Math.round(n * getContext().getResources().getDisplayMetrics().density); }

    private LinearLayout column() {
        LinearLayout v = new LinearLayout(getContext());
        v.setOrientation(LinearLayout.VERTICAL);
        return v;
    }

    private LinearLayout row() {
        LinearLayout v = new LinearLayout(getContext());
        v.setBaselineAligned(false);
        v.setGravity(Gravity.CENTER_VERTICAL);
        return v;
    }

    private TextView text(String label, int size, boolean bold) {
        TextView v = new TextView(getContext());
        v.setText(label);
        v.setTextSize(size);
        v.setTextColor(bold ? INK : MUTED);
        if (bold)
            v.setTypeface(Typeface.DEFAULT, Typeface.BOLD);
        return v;
    }

    private GradientDrawable shape(int fill, int stroke, int radius) {
        GradientDrawable d = new GradientDrawable();
        d.setColor(fill);
        d.setCornerRadius(dp(radius));
        d.setStroke(dp(1), stroke);
        return d;
    }

    /** (1.3.4-OUYA) `b` usable or not: a button that can't be used is also skipped by the controller's focus
     *  (Android 4.1 would focus it); one that has the focus right now keeps it (only the white frame) */
    private static void usable(Button b, boolean on) {
        b.setEnabled(on);
        if (on || !b.isFocused())
            b.setFocusable(on);
    }

    private GradientDrawable focused(int fill) {
        GradientDrawable d = shape(fill, INK, 6);
        d.setStroke(dp(2), INK);
        return d;
    }

    private Button button(String label, View.OnClickListener click) {
        return style(new Button(getContext()), label, click);
    }

    /** A button's look (the main app's CoreMenu.style): `b` made a menu button with `label` and `click`. */
    private Button style(Button b, String label, View.OnClickListener click) {
        b.setBackgroundDrawable(look());
        b.setTextSize(16);
        b.setTypeface(Typeface.DEFAULT, Typeface.BOLD);
        b.setTextColor(new ColorStateList(new int[][] {new int[] {-android.R.attr.state_enabled},
                new int[] {android.R.attr.state_selected}, new int[0]}, new int[] {0xff70796f, GOLD, INK}));
        b.setPadding(dp(12), dp(8), dp(12), dp(8));
        b.setMinHeight(dp(48));
        b.setMinimumHeight(dp(48));
        b.setMinWidth(0);
        b.setMinimumWidth(0);
        b.setText(label);
        b.setOnClickListener(click);
        return b;
    }

    /** A button's background in all its states (also the app icon's cells, 1.3.5-OUYA). */
    private StateListDrawable look() {
        StateListDrawable state = new StateListDrawable();
        // (1.3.4-OUYA, the project owner's report) a button that can't be used looks like a plain one, never with the
        // sepia fill or gold frame of a selected one, even when it is selected (e.g. "Treasures and items" with the
        // minimap off); its text grey (below); focused (Android 4.1 can focus it) only the white frame
        state.addState(new int[] {-android.R.attr.state_enabled, android.R.attr.state_focused}, focused(SURFACE));
        state.addState(new int[] {-android.R.attr.state_enabled}, shape(SURFACE, BORDER, 6));
        state.addState(new int[] {android.R.attr.state_focused, android.R.attr.state_selected}, focused(ACTIVE));
        state.addState(new int[] {android.R.attr.state_focused}, focused(SURFACE));
        state.addState(new int[] {android.R.attr.state_pressed}, shape(ACTIVE, GOLD, 6));
        state.addState(new int[] {android.R.attr.state_selected}, shape(ACTIVE, GOLD, 6));
        state.addState(new int[0], shape(SURFACE, BORDER, 6));
        return state;
    }

    private LinearLayout.LayoutParams cell() {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1);
        lp.setMargins(dp(GAP), dp(GAP), dp(GAP), dp(GAP));
        return lp;
    }

    private void separator(LinearLayout parent) {
        View v = new View(getContext());
        v.setBackgroundColor(BORDER);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(1));
        lp.setMargins(0, dp(10), 0, dp(8));
        parent.addView(v, lp);
    }

    /** A section's heading (upper case, muted) with a faint line to the row's end, as in the main app. */
    /**
     * (1.3.8-OUYA, the main app's 1.3.8 CoreMenu.COSTS; the project owner, 23.12.2026: "den * hinweis ... in die OUYA
     * version auch") The options that cost performance on the OUYA: switched on or set higher they give its Tegra 3
     * more to do, so their name has a star and their section a footnote (footnote()). Chosen by the OUYA's own
     * measurements (port/docs/ouya-machbarkeit.md), not the main app's list: the resolution (pixels), the view distance
     * (vertices; 0.5 took 356 to 322 ms in the village), the exact colour calculation (about 50 ms of a village picture
     * per pixel), the Potato mode's four switches (each 13 to 17 %, shadows 12 to 25 % of the GPU time on the PC),
     * "Detailed lighting" (19 % more GPU time in the village), and the cheat "Bloody mode" (up to 160 blood pools stay to
     * be drawn). Not: Blood Mist (only the fog's colour), the minimap and what it shows, the laser's look, the frame
     * skip and the performance cores (made to help), the controls and the other cheats.
     */
    static final java.util.Set<Integer> COSTS = java.util.Collections.unmodifiableSet(new java.util.HashSet<Integer>(
            java.util.Arrays.asList(R.string.ingame_resolution, R.string.ouya_view_distance, R.string.ouya_colours,
                    R.string.ingame_potato_weather, R.string.ingame_potato_special, R.string.ingame_potato_shadows,
                    R.string.ingame_potato_particles, R.string.ouya_light_detail, R.string.ingame_cheat_bloody)));
    static final String STAR = "*";
    /** The section being built has a star (its footnote comes at its end). */
    private boolean starred;

    /** An option's name: with the star when it costs performance. */
    private String name(int id) {
        if (!COSTS.contains(id))
            return s(id);
        starred = true;
        return s(id) + STAR;
    }

    /** The star's footnote at the end of a section that has one: before the next heading and at the page's end. */
    private void footnote() {
        if (!starred)
            return;
        starred = false;
        help(R.string.ingame_cost_footnote);
    }

    private void heading(int id) {
        footnote();
        LinearLayout line = row();
        line.setPadding(dp(GAP), dp(16), dp(GAP), dp(8));
        TextView v = text(s(id).toUpperCase(Locale.getDefault()), 14, true);
        v.setTextColor(MUTED);
        v.setPadding(0, 0, dp(3), 0);
        line.addView(v);
        View rule = new View(getContext());
        rule.setBackgroundColor(BORDER);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, dp(1), 1);
        lp.leftMargin = dp(12);
        lp.gravity = Gravity.CENTER_VERTICAL;
        line.addView(rule, lp);
        body.addView(line);
    }

    private void help(int id) {
        TextView t = text(s(id), 15, false);
        t.setPadding(dp(GAP), dp(4), dp(GAP), dp(8));
        body.addView(t);
    }

    private LinearLayout buttonsRow() {
        LinearLayout r = row();
        body.addView(r, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));
        return r;
    }

    /** A row: its label (a column of 170 dp, as in the main app), then one button per choice. */
    private Button[] choices(String label, String[] labels, int[] values, int selected, final String key) {
        return choices(label, labels, values, selected, key, true);
    }

    /** A row with its label in the column of 170 dp (as choices), for buttons added after it. */
    private LinearLayout captionRow(String label) {
        LinearLayout r = buttonsRow();
        TextView caption = text(label, 16, true);
        caption.setPadding(dp(GAP), 0, dp(8), 0);
        caption.setMinHeight(dp(48 + 2 * GAP));
        caption.setGravity(Gravity.LEFT | Gravity.CENTER_VERTICAL);
        r.addView(caption, new LinearLayout.LayoutParams(dp(170), ViewGroup.LayoutParams.WRAP_CONTENT));
        return r;
    }

    /** lineUp false: the buttons share the whole row, however few (the colour calculation's two). */
    private Button[] choices(String label, String[] labels, int[] values, int selected, final String key,
            boolean lineUp) {
        LinearLayout r = captionRow(label);
        final Button[] buttons = new Button[labels.length];
        for (int i = 0; i < labels.length; i++) {
            final int value = values[i], index = i;
            buttons[i] = button(labels[i], key == null ? null : new View.OnClickListener() {
                @Override
                public void onClick(View v) {
                    select(buttons, index);
                    prefs.edit().putInt(key, value).apply();
                    host.settingsChanged();
                }
            });
            buttons[i].setSelected(value == selected);
            r.addView(buttons[i], cell());
        }
        // three columns of choices whatever their count (the rows line up)
        for (int i = labels.length; lineUp && i < 3; i++)
            r.addView(new View(getContext()), cell());
        lastChoices = buttons;
        return buttons;
    }

    private View.OnClickListener choose(final Button[] buttons, final int index, final String key, final boolean on) {
        return new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                select(buttons, index);
                prefs.edit().putBoolean(key, on).apply();
                host.settingsChanged();
            }
        };
    }

    private static void select(Button[] buttons, int index) {
        for (int k = 0; k < buttons.length; k++)
            buttons[k].setSelected(k == index);
    }

    /** A switch "Label · On" (selected) or "Label · Off", as the main app's. */
    private Button toggle(LinearLayout parent, int label, String key) {
        return toggle(parent, label, key, false);
    }

    private Button toggle(LinearLayout parent, final int label, final String key, boolean fallback) {
        final Button b = button("", null);
        b.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                boolean next = !b.isSelected();
                toggleLabel(b, label, next);
                prefs.edit().putBoolean(key, next).apply();
                host.settingsChanged();
            }
        });
        toggleLabel(b, label, prefs.getBoolean(key, fallback));
        parent.addView(b, cell());
        return b;
    }

    private void toggleLabel(Button b, int label, boolean on) {
        b.setSelected(on);
        b.setText(getContext().getString(R.string.ingame_toggle_value, name(label),
                s(on ? R.string.ingame_on : R.string.ingame_off)));
    }

    // --- the OUYA controller ---------------------------------------------------------------------

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        // (1.2.10-OUYA) a numbered button of a simple USB pad as the OUYA controller's key (3 chooses, 4 goes back)
        event = OuyaNumberedPad.translate(event);
        final int key = event.getKeyCode();
        if (event.getAction() == KeyEvent.ACTION_DOWN && event.getRepeatCount() == 0)
            logInput("key " + KeyEvent.keyCodeToString(key) + " source 0x" + Integer.toHexString(event.getSource()));
        // A (KEYCODE_BUTTON_B), L3, SELECT, the OUYA button (only its release arrives: KEYCODE_MENU), START: back;
        // the keyboard's F1 and Esc too (1.0.0, OuyaKeyboard)
        // (1.2.0-OUYA, the pages) A, BACK and Esc go back a page first, as B in the main app
        if (key == KeyEvent.KEYCODE_BUTTON_B || key == KeyEvent.KEYCODE_BACK || key == OuyaKeyboard.KEY_ESCAPE) {
            if (event.getRepeatCount() == 0 && event.getAction() == KeyEvent.ACTION_DOWN)
                goBack();
            return true;
        }
        if (key == KeyEvent.KEYCODE_BUTTON_THUMBL || key == KeyEvent.KEYCODE_BUTTON_SELECT
                || key == KeyEvent.KEYCODE_BUTTON_START || key == KeyEvent.KEYCODE_MENU || key == OuyaKeyboard.KEY_F1) {
            if (event.getRepeatCount() == 0 && (event.getAction() == KeyEvent.ACTION_DOWN || key == KeyEvent.KEYCODE_MENU))
                dismiss();
            return true;
        }
        // O chooses; in touch mode (nothing focused, a device with a touch screen) it first shows where the focus is
        View focused = getCurrentFocus();
        if (key == KeyEvent.KEYCODE_BUTTON_A && (focused == null || focused.isInTouchMode())) {
            if (event.getAction() == KeyEvent.ACTION_DOWN && event.getRepeatCount() == 0)
                step(KeyEvent.KEYCODE_DPAD_DOWN);
            return true;
        }
        if (key == KeyEvent.KEYCODE_BUTTON_A)
            return super.dispatchKeyEvent(new KeyEvent(event.getDownTime(), event.getEventTime(), event.getAction(),
                    KeyEvent.KEYCODE_DPAD_CENTER, event.getRepeatCount()));
        return super.dispatchKeyEvent(event);
    }

    @Override
    public boolean dispatchGenericMotionEvent(MotionEvent event) {
        if ((event.getSource() & InputDevice.SOURCE_CLASS_JOYSTICK) == 0 || event.getAction() != MotionEvent.ACTION_MOVE)
            return super.dispatchGenericMotionEvent(event);
        // the left stick as D-pad steps: one step each time it leaves the middle (the D-pad sends keys)
        float x = event.getAxisValue(MotionEvent.AXIS_X), y = event.getAxisValue(MotionEvent.AXIS_Y);
        int sx = x < -0.6f ? -1 : x > 0.6f ? 1 : 0, sy = y < -0.6f ? -1 : y > 0.6f ? 1 : 0;
        if (sx != stickX && sx != 0)
            step(sx < 0 ? KeyEvent.KEYCODE_DPAD_LEFT : KeyEvent.KEYCODE_DPAD_RIGHT);
        if (sy != stickY && sy != 0)
            step(sy < 0 ? KeyEvent.KEYCODE_DPAD_UP : KeyEvent.KEYCODE_DPAD_DOWN);
        stickX = sx;
        stickY = sy;
        // the D-pad as a hat (1.2.0-OUYA, the owner's Retroid: the menu did not move; the OUYA's D-pad sends keys):
        // one step each time it is pressed
        float hx = event.getAxisValue(MotionEvent.AXIS_HAT_X), hy = event.getAxisValue(MotionEvent.AXIS_HAT_Y);
        int px = hx < -0.5f ? -1 : hx > 0.5f ? 1 : 0, py = hy < -0.5f ? -1 : hy > 0.5f ? 1 : 0;
        if ((px != hatX && px != 0) || (py != hatY && py != 0) || (sx != 0 && sx != stickX) || (sy != 0 && sy != stickY))
            logInput(String.format(Locale.ROOT, "motion hat %.1f %.1f stick %.1f %.1f source 0x%x", hx, hy, x, y,
                    event.getSource()));
        if (px != hatX && px != 0)
            step(px < 0 ? KeyEvent.KEYCODE_DPAD_LEFT : KeyEvent.KEYCODE_DPAD_RIGHT);
        if (py != hatY && py != 0)
            step(py < 0 ? KeyEvent.KEYCODE_DPAD_UP : KeyEvent.KEYCODE_DPAD_DOWN);
        hatX = px;
        hatY = py;
        return true;
    }

    /**
     * One step of the stick or a hat D-pad (the Retroid's). A key handed to the dialog's views does not move the
     * focus (Android moves it only for a key that comes through its own input path) and does not leave touch mode,
     * where nothing has the focus on a device with a touch screen (the owner's Retroid, 29.11.2026: the menu did not
     * react). So the focus is moved here: the first step out of touch mode onto the page's first button, then on to
     * the next button that way (the ScrollView scrolls to it).
     */
    private void step(int keyCode) {
        View focused = getCurrentFocus();
        if (focused == null || focused.isInTouchMode()) {
            View start = focused != null ? focused : page == HOME ? navigation[DISPLAY] : back;
            if (start != null)
                start.requestFocusFromTouch();
            return;
        }
        if (focused instanceof android.widget.SeekBar
                && (keyCode == KeyEvent.KEYCODE_DPAD_LEFT || keyCode == KeyEvent.KEYCODE_DPAD_RIGHT)) {
            android.widget.SeekBar bar = (android.widget.SeekBar) focused;
            bar.setProgress(bar.getProgress() + (keyCode == KeyEvent.KEYCODE_DPAD_LEFT ? -1 : 1));
            return;
        }
        final int direction = keyCode == KeyEvent.KEYCODE_DPAD_LEFT ? View.FOCUS_LEFT
                : keyCode == KeyEvent.KEYCODE_DPAD_RIGHT ? View.FOCUS_RIGHT
                : keyCode == KeyEvent.KEYCODE_DPAD_UP ? View.FOCUS_UP : View.FOCUS_DOWN;
        View next = focused.focusSearch(direction);
        if (next != null)
            next.requestFocus(direction);
    }
}
