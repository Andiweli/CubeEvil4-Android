package com.ast.cubeevil4.ouya;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.app.Application;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.TextView;

import java.io.File;
import java.io.FileOutputStream;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;
import java.nio.ByteBuffer;
import java.nio.file.Files;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.TimeUnit;

import org.junit.After;
import org.junit.Assume;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.GraphicsMode;
import org.robolectric.annotation.Implementation;
import org.robolectric.annotation.Implements;
import org.robolectric.shadows.ShadowLooper;

/**
 * (1.3.0-OUYA) The achievements on the OUYA app's side, on the PC (Robolectric, the main app's AchievementsTest for the
 * OUYA; no emulator, no OUYA): the 19 without "Seeing Red" (20) in the counts, the file joined on an import, the chalice
 * read from a file laid out as the disc's ss_item.dat (made here: no game data), the overlay rolling in, standing and
 * rolling out, the activity's watch showing one after the other (20 taken unseen), the menu's entry, list page and
 * cheat-page line. The core is replaced by Natives (its answers as runtime/achievements.cpp gives them).
 *
 * <p>Pictures for the project owner only with RE4_ACHV_SHOTS ("base|lang|id|out" separated by ";": a game picture at
 * the screen's size, the language, the achievement, the PNG) and RE4_ACHV_MENU_SHOTS (a folder); RE4_ACHV_DISC names the
 * player's own ss_item.dat for the disc's chalice in them (read only into memory, as the app does).
 */
@RunWith(RobolectricTestRunner.class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = 33, application = Application.class, shadows = AchievementsOuyaTest.Natives.class,
        qualifiers = "w960dp-h540dp-land-mdpi")
public class AchievementsOuyaTest {
    /** OuyaActivity's native calls without the library: the core's achievements as set by a test, the rest none. */
    @Implements(OuyaActivity.class)
    public static class Natives extends org.robolectric.shadows.ShadowActivity {
        static String state;                                  // op 2 (null: none)
        static int poll;                                      // op 0's bits without the count
        static final ArrayDeque<Integer> waiting = new ArrayDeque<Integer>();  // op 1, one after the other
        static final List<String> calls = new ArrayList<String>();
        static int coreRule;  // not 0: op 0's bit 1 from the app's cheat switches with this mask (the core's rule)
        static int reloads;         // nativeQuickReload's calls (1.3.7-OUYA: ReloadL1OuyaTest)
        static boolean gameMenu;    // nativeGameMenu
        static String minimap;      // nativeMinimap's last call: "on pickups enemies" (1.3.8-OUYA: MinimapStarOuyaTest)

        @Implementation
        protected static void __staticInitializer__() {}  // no System.loadLibrary

        @Implementation
        protected static int nativeAchievements(int op, int arg) {
            calls.add(op + ":" + arg);
            if (op == 0) {
                int blocks = 0;
                if (coreRule != 0) {
                    // the switches as OuyaActivity hands them to the core (RE4_CHEATS; the neck break is its own)
                    android.content.SharedPreferences p = RuntimeEnvironment.getApplication()
                            .getSharedPreferences(OuyaMenu.Settings.PREFS, 0);
                    blocks = (OuyaMenu.Settings.cheats(p) & coreRule) != 0 ? 2 : 0;
                }
                return poll | blocks | Math.min(255, waiting.size()) << 8;
            }
            if (op == 1)
                return waiting.isEmpty() ? 0 : waiting.poll();
            return 1;
        }

        @Implementation
        protected static String nativeAchievementsState() { return state; }

        @Implementation
        protected static long[] nativeInstant(int operation) { return null; }

        @Implementation
        protected static void nativeQuickReload() { reloads++; }

        @Implementation
        protected static boolean nativeGameMenu() { return gameMenu; }

        @Implementation
        protected static void nativeMinimap(boolean on, int pickups, boolean enemies) {
            minimap = on + " " + pickups + " " + enemies;
        }

        static void clear() {
            state = null;
            poll = 0;
            coreRule = 0;
            reloads = 0;
            gameMenu = false;
            minimap = null;
            waiting.clear();
            calls.clear();
        }
    }

    // dates in December 2026; 20 (the main app's Berserker one, from an import) is in the file but not the OUYA's
    static final String SAMPLE = "{\"format\":1,\"unlocked\":[[1,1796500000],[2,1796600000],[5,1796700000],"
            + "[9,1796800000],[31,1796850000],[16,1796900000],[19,1797000000],[20,1797100000]],\"pending\":[],"
            + "\"counters\":{\"kills\":100,\"heads\":37,\"knife\":12,\"suplex\":4,\"treasures\":30,\"spent\":213450,"
            + "\"medals\":9},\"paused\":0,\"marked\":0}";

    @Before
    public void clean() {
        Natives.clear();
        AchievementIcon.use(null, null);
        Locale.setDefault(Locale.US);
    }

    @After
    public void after() {
        Natives.clear();
        AchievementIcon.use(null, null);
        Locale.setDefault(Locale.US);
    }

    // --- the file ------------------------------------------------------------------------------------------------

    @Test
    public void thirtyWithoutSeeingRed() {
        // 1..19 and (1.3.2-OUYA) the ten weapons 21..30; "Seeing Red" (20) left out; (1.3.5-OUYA) "Couch Potato" (32)
        assertEquals(30, Achievements.ALL.length);
        assertEquals(Achievements.SHOWN, Achievements.ALL.length);
        assertEquals(32, Achievements.COUNT);
        int[] order = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 31, 14, 15, 16, 17, 18, 19, 32, 21, 22, 23, 24, 25, 26, 27,
                28, 29, 30};
        for (int i = 0; i < Achievements.ALL.length; i++) {
            // (1.3.5-OUYA) "Limited Healing" (31) in the retired 13's place, "Couch Potato" (32) after 19
            assertEquals(order[i], Achievements.ALL[i].id);
            assertTrue(Achievements.def(Achievements.ALL[i].id) == Achievements.ALL[i]);
        }
        String[] weapons = {"w_handgun", "w_punisher", "w_red9", "w_blacktail", "w_matilda", "w_killer7",
                "w_handcannon", "w_shotgun", "w_rifle", "w_tmp"};
        for (int id = 21; id <= 30; id++) {
            Achievements.Def d = Achievements.def(id);
            assertEquals(Achievements.WEAPONS, d.group);
            assertEquals(weapons[id - 21], d.counter);
            assertEquals(50, d.goal);
            assertEquals(id == 27, d.hard);  // "Big Bang", the Handcannon: the red chalice
            assertFalse(d.secret);
        }
        assertEquals(17, Achievements.COUNTERS.length);
        assertEquals(Achievements.WEAPONS + 1, Achievements.GROUP_NAMES.length);
        assertNull(Achievements.def(20));
        assertNull(Achievements.def(13));
        assertNull(Achievements.def(33));
        assertNull(Achievements.def(0));
        Achievements.State s = Achievements.parse(SAMPLE);
        assertNotNull(s);
        assertEquals(1797100000L, s.when[20]);  // kept from the file
        assertEquals(7, s.unlocked());           // 20 not counted
        assertEquals(19, s.last());              // 20 (later) not the last one
        assertEquals(37L, s.counter("heads"));
        assertEquals("37 / 50", Achievements.progress(Achievements.def(10), s, Locale.ENGLISH));
        assertEquals("213,450 / 500,000", Achievements.progress(Achievements.def(17), s, Locale.ENGLISH));
        assertEquals(1f, Achievements.fraction(Achievements.def(9), s), 0f);
        assertEquals(.48f, Achievements.fraction(Achievements.def(11), s), 1e-6f);  // 12 / 25
        // an export gives the main app its 20 back
        assertTrue(Achievements.toJson(s).contains("[20,1797100000]"));
        // a 1.3.0 file (no weapon counters) loads with them at 0; the weapons' counters and unlocks go through
        assertEquals(0L, s.counter("w_handcannon"));
        Achievements.State w = Achievements.parse("{\"format\":1,\"unlocked\":[[1,100],[27,900],[30,800]],"
                + "\"counters\":{\"kills\":300,\"w_handcannon\":50,\"w_tmp\":61,\"w_red9\":12}}");
        assertEquals(3, w.unlocked());
        assertEquals(27, w.last());
        assertEquals("12 / 50", Achievements.progress(Achievements.def(23), w, Locale.ENGLISH));
        assertEquals(1f, Achievements.fraction(Achievements.def(30), w), 0f);
        String back = Achievements.toJson(w);
        assertTrue(back, back.contains("\"w_handcannon\":50") && back.contains("\"w_red9\":12"));
        assertTrue(back, back.contains("[27,900]"));
    }

    // (1.3.5-OUYA, the main app's change of 15./16.12.2026) "Limited Healing" (31) in "Steady Hands"' (13) place: red,
    // not secret, no counter; an old unlock of 13 is dropped everywhere (read, export, import); 29, 30 with 32
    @Test
    public void limitedHealingTakesSteadyHandsPlace() {
        Achievements.Def d = Achievements.def(31);
        assertEquals(Achievements.SKILL, d.group);
        assertTrue(d.hard);
        assertFalse(d.secret);
        assertNull(d.counter);
        assertEquals(0, d.goal);
        assertEquals(R.string.ingame_achv_31, d.name);
        assertEquals(R.string.ingame_achv_31_text, d.text);
        assertEquals(12, Achievements.ALL[11].id);
        assertEquals(14, Achievements.ALL[13].id);
        String old = "{\"format\":1,\"unlocked\":[[12,50],[13,60],[14,70],[20,80]],\"pending\":[13],"
                + "\"counters\":{\"kills\":5}}";
        Achievements.State s = Achievements.parse(old);
        assertEquals(2, s.unlocked());
        assertEquals(0L, s.when[13]);
        assertEquals(14, s.last());
        String text = Achievements.toJson(s);
        assertFalse(text, text.contains("[13,"));
        assertTrue(text, text.contains("[12,50],[14,70],[20,80]"));
        String joined = Achievements.merge("{\"format\":1,\"unlocked\":[[31,90]],\"counters\":{}}", old);
        assertFalse(joined, joined.contains("[13,"));
        Achievements.State j = Achievements.parse(joined);
        assertEquals(3, j.unlocked());
        assertEquals(90L, j.when[31]);
        // all of the core's 1..32: 30 on the OUYA (without 13 and 20)
        StringBuilder all = new StringBuilder("{\"format\":1,\"unlocked\":[");
        for (int id = 1; id <= 32; id++) all.append(id == 1 ? "" : ",").append('[').append(id).append(',').append(id).append(']');
        Achievements.State full = Achievements.parse(all.append("],\"counters\":{}}").toString());
        assertEquals(Achievements.SHOWN, full.unlocked());
        assertEquals(32, full.last());
    }

    // (1.3.5-OUYA, the owner's choice of 16.12.2026) "Couch Potato" (32), the OUYA's own: 2 hours of the game's play
    // time (the core); in "Special" after 19, the normal chalice, not secret, no counter; read, written and joined
    @Test
    public void couchPotatoIsTheOuyasOwn() {
        Achievements.Def d = Achievements.def(32);
        assertNotNull(d);
        assertEquals(Achievements.SPECIAL, d.group);
        assertFalse(d.hard);
        assertFalse(d.secret);
        assertNull(d.counter);
        assertEquals(0, d.goal);
        assertEquals(R.string.ingame_achv_32, d.name);
        assertEquals(R.string.ingame_achv_32_text, d.text);
        assertEquals(19, Achievements.ALL[18].id);
        assertEquals(32, Achievements.ALL[19].id);
        assertEquals(21, Achievements.ALL[20].id);
        Achievements.State s = Achievements.parse("{\"format\":1,\"unlocked\":[[1,10],[32,20]],\"pending\":[32],"
                + "\"counters\":{}}");
        assertEquals(2, s.unlocked());
        assertEquals(32, s.last());
        assertTrue(Achievements.toJson(s), Achievements.toJson(s).contains("[1,10],[32,20]"));
        Achievements.State j = Achievements.parse(Achievements.merge("{\"format\":1,\"unlocked\":[[32,30]],"
                + "\"counters\":{}}", "{\"format\":1,\"unlocked\":[[32,25],[4,5]],\"counters\":{}}"));
        assertEquals(25L, j.when[32]);
        assertEquals(2, j.unlocked());
        assertEquals("", Achievements.progress(d, s, Locale.ENGLISH));
        assertEquals("Couch Potato", org.robolectric.RuntimeEnvironment.getApplication().getString(d.name));
    }

    @Test
    public void anImportTakesNothingAway() throws Exception {
        String here = "{\"format\":1,\"unlocked\":[[1,200],[9,300]],\"counters\":{\"kills\":120,\"heads\":10}}";
        String zip = "{\"format\":1,\"unlocked\":[[1,100],[4,400],[20,500]],\"counters\":{\"kills\":80,\"heads\":40,"
                + "\"spent\":7}}";
        Achievements.State joined = Achievements.parse(Achievements.merge(here, zip));
        assertEquals(3, joined.unlocked());
        assertEquals(100L, joined.when[1]);
        assertEquals(400L, joined.when[4]);
        assertEquals(500L, joined.when[20]);
        assertEquals(120L, joined.counter("kills"));
        assertEquals(40L, joined.counter("heads"));
        assertNull(Achievements.merge(here, "{\"something\":1}"));
        assertTrue(Achievements.isFile(Achievements.utf8(zip)));
        assertFalse(Achievements.isFile(Achievements.utf8("{\"cubeevil4_settings\":1}")));
        // the data folder (OuyaPlayerData): joined, written, read again; "Delete All Data" removes it
        File data = Files.createTempDirectory("achv").toFile();
        Files.write(new File(data, Achievements.FILE).toPath(), Achievements.utf8(here));
        assertEquals(3, OuyaPlayerData.mergeAchievements(data, null, Achievements.utf8(zip)));
        byte[] written = OuyaPlayerData.achievements(data);
        assertNotNull(written);
        assertEquals(500L, Achievements.parse(Achievements.utf8(written)).when[20]);
        assertFalse(new File(data, Achievements.FILE + ".import").exists());
        String note = OuyaPlayerData.wipe(data);
        assertTrue(note, note.contains("achievements.json deleted"));
        assertFalse(new File(data, Achievements.FILE).exists());
    }

    @Test
    public void theZipCarriesThem() throws Exception {
        File data = Files.createTempDirectory("achv").toFile();
        File zip = new File(data, "backup.zip");
        byte[] file = Achievements.utf8(SAMPLE);
        OuyaPlayerData.writeZip(zip, new ArrayList<String>(), new ArrayList<byte[]>(), null, file, "test", "PC");
        OuyaPlayerData.Zip z = OuyaPlayerData.readZip(zip);
        assertNotNull(z.achievements);
        assertEquals(SAMPLE, Achievements.utf8(z.achievements));
        assertTrue(z.files.isEmpty());
    }

    // --- the chalice ---------------------------------------------------------------------------------------------

    /** A file laid out as ss_item.dat (archive entry 1, the id textures, texture 110 with 26 pictures): pictures 24
     *  and 25 66 x 48 C8 with an RGB5A3 palette, all colour 1 (blue resp. red) but the top left pixel (0, clear). */
    static byte[] fakeItemFile() {
        ByteBuffer b = ByteBuffer.allocate(0x2000);
        int base = 0x40, ids = base + 0x20, tpls = base + 0x40, tpl = base + 0x50;
        b.putInt(0, 2);
        b.putInt(16, 0x30);
        b.putInt(20, base);
        b.putInt(base, 0xB);
        b.putInt(base + 4, ids - base);
        b.putInt(base + 0x18, tpls - base);
        b.putInt(ids, 1);
        b.putShort(ids + 4, (short) AchievementIcon.TEXTURE);
        b.putInt(tpls + 4, tpl - tpls);
        b.putInt(tpl, 0x0020AF30);
        b.putInt(tpl + 4, 26);
        b.putInt(tpl + 8, 0x0C);
        int[] colours = {0x801F, 0xFC00};
        for (int k = 0; k < 2; k++) {
            int index = k == 0 ? AchievementIcon.BLUE : AchievementIcon.RED;
            int th = 0x100 + k * 0x20, ch = th + 0x10, pal = 0x140 + k * 0x10, data = 0x200 + k * 0xE00;
            b.putInt(tpl + 0x0C + index * 8, th);
            b.putInt(tpl + 0x0C + index * 8 + 4, ch);
            b.putShort(tpl + th, (short) 48);
            b.putShort(tpl + th + 2, (short) 66);
            b.putInt(tpl + th + 4, 9);
            b.putInt(tpl + th + 8, data);
            b.putShort(tpl + ch, (short) 2);
            b.putInt(tpl + ch + 4, 2);
            b.putInt(tpl + ch + 8, pal);
            b.putShort(tpl + pal, (short) 0);
            b.putShort(tpl + pal + 2, (short) colours[k]);
            for (int i = 0; i < 9 * 12 * 32; i++)
                b.put(tpl + data + i, (byte) (i == 0 ? 0 : 1));
        }
        return b.array();
    }

    @Test
    public void readsTheChaliceFromTheDiscFolder() throws Exception {
        byte[] file = fakeItemFile();
        int[][] both = AchievementIcon.pixels(file);
        assertNotNull(both);
        assertEquals(0, both[0][0]);
        assertEquals(0xff0000ff, both[0][1]);
        assertEquals(0xffff0000, both[1][1]);
        assertNull(AchievementIcon.pixels(new byte[8]));
        assertFalse(AchievementIcon.fromDisc());
        assertEquals(66, AchievementIcon.chalice(true).getWidth());  // the drawn one
        // the OUYA's folder: disc 1 as disc0 (port/scripts/ouya-app.ps1, the installer)
        File root = Files.createTempDirectory("achv").toFile();
        File ss = new File(root, "disc0/files/ss/eng");
        assertTrue(ss.mkdirs());
        Files.write(new File(ss, "ss_item.dat").toPath(), file);
        Field prepared = AchievementIcon.class.getDeclaredField("prepared");
        prepared.setAccessible(true);
        prepared.setBoolean(null, false);
        AchievementIcon.prepare(root);
        assertTrue(AchievementIcon.fromDisc());
        assertEquals(0xff0000ff, AchievementIcon.chalice(false).getPixel(1, 0));
        assertEquals(0xffff0000, AchievementIcon.chalice(true).getPixel(1, 0));
    }

    // --- the overlay ---------------------------------------------------------------------------------------------

    @Test
    public void rollsInStaysAndRollsOut() {
        Activity activity = Robolectric.buildActivity(Activity.class).setup().get();
        FrameLayout root = new FrameLayout(activity);
        AchievementOverlay overlay = new AchievementOverlay(activity);
        root.addView(overlay, new FrameLayout.LayoutParams(1, 1, Gravity.TOP | Gravity.LEFT));
        activity.setContentView(root);
        final int[] done = {0};
        assertFalse(overlay.busy());
        overlay.show(9, 0f, 0f, 1280f, 720f, Locale.ENGLISH, new Runnable() {
            @Override
            public void run() {
                done[0]++;
            }
        });
        assertTrue(overlay.busy());
        assertEquals(View.VISIBLE, overlay.getVisibility());
        assertEquals(864, overlay.getLayoutParams().width);   // 1.2 x the picture's height
        assertEquals(108, overlay.getLayoutParams().height);  // 0.15 x
        assertEquals(208f, overlay.getTranslationX(), 0.5f);  // the middle
        assertTrue(overlay.getTranslationY() < 0f);           // above the picture
        assertEquals("Achievement unlocked: Hunting Season. Defeat 100 enemies",
                overlay.getContentDescription().toString());
        ShadowLooper.idleMainLooper(AchievementOverlay.IN_MS + 50, TimeUnit.MILLISECONDS);
        assertEquals(720 * AchievementOverlay.TOP, overlay.getTranslationY(), 1f);
        ShadowLooper.idleMainLooper(AchievementOverlay.STAY_MS - 200, TimeUnit.MILLISECONDS);
        assertEquals(720 * AchievementOverlay.TOP, overlay.getTranslationY(), 1f);  // still standing after 8 s
        assertTrue(overlay.busy());
        assertEquals(0, done[0]);
        ShadowLooper.idleMainLooper(200 + AchievementOverlay.OUT_MS + 100, TimeUnit.MILLISECONDS);
        assertFalse(overlay.busy());
        assertEquals(View.GONE, overlay.getVisibility());
        assertEquals(1, done[0]);
        // 20 is not the OUYA's: nothing shows
        overlay.show(20, 0f, 0f, 1280f, 720f, Locale.ENGLISH, null);
        assertFalse(overlay.busy());
        overlay.show(4, 0f, 0f, 1280f, 720f, Locale.ENGLISH, null);
        assertTrue(overlay.busy());
        overlay.reset();
        assertFalse(overlay.busy());
        assertEquals(View.GONE, overlay.getVisibility());
    }

    @Test
    public void waitsForPlay() {
        assertTrue(OuyaActivity.achievementMayShow(true, true, false));
        assertFalse(OuyaActivity.achievementMayShow(false, true, false));  // a cutscene, a sub screen ...
        assertFalse(OuyaActivity.achievementMayShow(true, false, false));  // the app in the background
        assertFalse(OuyaActivity.achievementMayShow(true, true, true));    // the app's menu, the installer ...
    }

    private static Object field(Object o, String name) throws Exception {
        Field f = o.getClass().getDeclaredField(name);
        f.setAccessible(true);
        return f.get(o);
    }

    private static void set(Object o, String name, Object value) throws Exception {
        Field f = o.getClass().getDeclaredField(name);
        f.setAccessible(true);
        f.set(o, value);
    }

    /**
     * The scenario: the core unlocks 9 and 4 while the player plays, then 20 comes (an import's, not the OUYA's). The
     * activity's watch shows 9 (with the chime), 4 only after 9 has rolled out, takes 20 unseen; nothing while the
     * menu is open or the player does not play; with "Pop-ups" off one is taken unseen without the chime.
     */
    @Test
    public void theWatchShowsOneAfterTheOther() throws Exception {
        OuyaActivity activity = Robolectric.buildActivity(OuyaActivity.class).create().visible().get();
        set(activity, "installer", null);  // the disc installer (no discs here) closed
        set(activity, "running", true);
        AchievementOverlay overlay = (AchievementOverlay) field(activity, "achvOverlay");
        Runnable watch = (Runnable) field(activity, "achvWatch");
        View decor = activity.getWindow().getDecorView();
        assertTrue(decor.getWidth() > 0);
        Natives.waiting.add(9);
        Natives.waiting.add(4);
        // a cutscene: it waits (the watch asks every 250 ms from now on, as after the game's start)
        Natives.poll = 0;
        watch.run();
        ShadowLooper.idleMainLooper(1000, TimeUnit.MILLISECONDS);
        assertFalse(overlay.busy());
        assertEquals(2, Natives.waiting.size());
        // the player plays: 9 rolls in with the chime
        Natives.poll = 1;
        ShadowLooper.idleMainLooper(260, TimeUnit.MILLISECONDS);
        assertTrue(overlay.busy());
        assertTrue(Natives.calls.toString(), Natives.calls.contains("1:1"));
        assertEquals("Achievement unlocked: Hunting Season. Defeat 100 enemies",
                overlay.getContentDescription().toString());
        // in the 16:9 picture's top middle
        float w = decor.getWidth(), h = decor.getHeight(), bh = Math.min(h, w * 9f / 16f), bw = bh * 16f / 9f;
        assertEquals(Math.round(bh * AchievementOverlay.BAND_W), overlay.getLayoutParams().width);
        assertEquals((w - bw) / 2f + (bw - Math.round(bh * AchievementOverlay.BAND_W)) / 2f, overlay.getTranslationX(),
                1f);
        // while it stands, 4 waits
        ShadowLooper.idleMainLooper(AchievementOverlay.IN_MS + 1000, TimeUnit.MILLISECONDS);
        assertEquals((h - bh) / 2f + bh * AchievementOverlay.TOP, overlay.getTranslationY(), 1f);
        assertEquals(1, Natives.waiting.size());
        // rolled out: 4 next, by the watch itself
        ShadowLooper.idleMainLooper(AchievementOverlay.STAY_MS - 1000 + AchievementOverlay.OUT_MS + 300,
                TimeUnit.MILLISECONDS);
        assertTrue(overlay.busy());
        assertTrue(overlay.getContentDescription().toString().startsWith("Achievement unlocked: Mission Accomplished"));
        assertTrue(Natives.waiting.isEmpty());
        ShadowLooper.idleMainLooper(AchievementOverlay.IN_MS + AchievementOverlay.STAY_MS + AchievementOverlay.OUT_MS
                + 100, TimeUnit.MILLISECONDS);
        assertFalse(overlay.busy());
        assertEquals(View.GONE, overlay.getVisibility());
        // 20: taken, not shown
        Natives.waiting.add(20);
        ShadowLooper.idleMainLooper(300, TimeUnit.MILLISECONDS);
        assertFalse(overlay.busy());
        assertTrue(Natives.waiting.isEmpty());
        // the menu open: it waits
        Natives.waiting.add(11);
        set(activity, "menu", new OuyaMenu(activity, host()));
        ShadowLooper.idleMainLooper(1000, TimeUnit.MILLISECONDS);
        assertFalse(overlay.busy());
        assertEquals(1, Natives.waiting.size());
        set(activity, "menu", null);
        // "Pop-ups" off: taken unseen, without the chime
        Achievements.set(activity, Achievements.POPUPS, false);
        Natives.calls.clear();
        ShadowLooper.idleMainLooper(300, TimeUnit.MILLISECONDS);
        assertFalse(overlay.busy());
        assertTrue(Natives.waiting.isEmpty());
        assertTrue(Natives.calls.toString(), Natives.calls.contains("1:0"));
        Achievements.set(activity, Achievements.POPUPS, true);
        set(activity, "running", false);
        ShadowLooper.idleMainLooper(300, TimeUnit.MILLISECONDS);  // the watch stops
    }

    // --- the menu ------------------------------------------------------------------------------------------------

    static OuyaMenu.Host host() {
        return (OuyaMenu.Host) Proxy.newProxyInstance(OuyaMenu.Host.class.getClassLoader(),
                new Class<?>[] {OuyaMenu.Host.class}, new java.lang.reflect.InvocationHandler() {
                    @Override
                    public Object invoke(Object proxy, Method method, Object[] args) {
                        Class<?> r = method.getReturnType();
                        return r == boolean.class ? (Object) false : r == int.class ? (Object) 0 : null;
                    }
                });
    }

    static void show(OuyaMenu menu, int page) throws Exception {
        Field working = OuyaMenu.class.getDeclaredField("working");
        working.setAccessible(true);
        working.setBoolean(menu, false);  // the instant save's check (a thread) not waited for
        Method show = OuyaMenu.class.getDeclaredMethod("showPage", int.class, android.widget.Button.class);
        show.setAccessible(true);
        show.invoke(menu, page, null);
    }

    static ViewGroup body(OuyaMenu menu) throws Exception {
        Field f = OuyaMenu.class.getDeclaredField("body");
        f.setAccessible(true);
        return (ViewGroup) f.get(menu);
    }

    static void texts(View v, List<String> out) {
        if (v instanceof TextView && v.getVisibility() == View.VISIBLE)
            out.add(((TextView) v).getText().toString());
        if (v instanceof ViewGroup) {
            ViewGroup g = (ViewGroup) v;
            for (int i = 0; i < g.getChildCount(); i++)
                texts(g.getChildAt(i), out);
        }
    }

    static void buttonsOf(View v, List<android.widget.Button> out) {
        if (v instanceof android.widget.Button && v.getVisibility() == View.VISIBLE)
            out.add((android.widget.Button) v);
        if (v instanceof ViewGroup) {
            ViewGroup g = (ViewGroup) v;
            for (int i = 0; i < g.getChildCount(); i++)
                buttonsOf(g.getChildAt(i), out);
        }
    }

    static int count(View v, Class<?> type) {
        int n = type.isInstance(v) ? 1 : 0;
        if (v instanceof ViewGroup) {
            ViewGroup g = (ViewGroup) v;
            for (int i = 0; i < g.getChildCount(); i++)
                n += count(g.getChildAt(i), type);
        }
        return n;
    }

    @Test
    public void theMenusEntryListAndCheatLine() throws Exception {
        Natives.state = SAMPLE;
        Activity activity = Robolectric.buildActivity(Activity.class).create().get();
        OuyaMenu menu = new OuyaMenu(activity, host());
        show(menu, OuyaMenu.HOME);
        List<String> home = new ArrayList<String>();
        texts(body(menu), home);
        int instant = home.indexOf("INSTANT SAVE"), achievements = home.indexOf("ACHIEVEMENTS"),
                settings = home.indexOf("SETTINGS & MANAGEMENT");
        assertTrue(home.toString(), instant >= 0 && achievements > instant && settings > achievements);
        assertEquals(1, count(body(menu), AchievementViews.Entry.class));
        boolean line = false;
        for (String t : home)
            line |= t.contains("7 / 30 unlocked") && t.contains("Last: Puppy Love");
        assertTrue(home.toString(), line);
        // the list page: 30 rows (no "Seeing Red"), the locked secret ones as "???", the group "Weapons"
        show(menu, OuyaMenu.ACHIEVEMENTS);
        List<String> list = new ArrayList<String>();
        texts(body(menu), list);
        assertTrue(list.contains("PROGRESS") && list.contains("SPECIAL"));
        assertTrue(list.contains("Puppy Love"));
        assertFalse(list.contains("Seeing Red"));
        assertFalse(list.toString(), list.toString().contains("Berserker"));
        assertFalse(list.contains("Pest Control"));
        assertEquals(2, Collections.frequency(list, "???"));
        assertTrue(list.contains("37 / 50"));
        assertTrue(list.contains("7 / 30 unlocked"));
        assertTrue(list.contains("Couch Potato") && list.contains("Reach 2 hours of play time in one game"));
        assertTrue(list.contains("WEAPONS") && list.contains("Big Bang") && list.contains("Spray and Pray"));
        assertTrue(list.contains("Defeat 50 enemies with the Handcannon"));
        assertTrue(list.contains("Pop-ups · On") || list.toString().contains("Pop-ups"));
        assertTrue(list.contains("Reset…"));
        int rows = 0;
        for (Achievements.Def d : Achievements.ALL)
            rows += list.contains(d.secret && d.id != 19 ? "???" : activity.getString(d.name)) ? 1 : 0;
        assertEquals(30, rows);
        // the cheat page: the line only while a game-changing cheat is on (bit 1) or the game is marked (bit 2)
        show(menu, OuyaMenu.CHEATS);
        List<String> cheats = new ArrayList<String>();
        texts(body(menu), cheats);
        assertFalse(cheats.contains("Cheats on – achievements paused"));
        Natives.poll = 2;
        show(menu, OuyaMenu.CHEATS);
        cheats.clear();
        texts(body(menu), cheats);
        assertEquals("Cheats on – achievements paused", cheats.get(0));
        Natives.poll = 4 | 2;
        show(menu, OuyaMenu.CHEATS);
        cheats.clear();
        texts(body(menu), cheats);
        assertTrue(cheats.get(0), cheats.get(0).startsWith("This game is marked"));
        // "Back" from the list page: the main page with the entry focused
        show(menu, OuyaMenu.ACHIEVEMENTS);
        Method back = OuyaMenu.class.getDeclaredMethod("goBack");
        back.setAccessible(true);
        Field working = OuyaMenu.class.getDeclaredField("working");
        working.setAccessible(true);
        working.setBoolean(menu, false);
        back.invoke(menu);
        Field page = OuyaMenu.class.getDeclaredField("page");
        page.setAccessible(true);
        assertEquals(OuyaMenu.HOME, page.getInt(menu));
    }

    /** re4achv::kBlockingCheatBits as port/whole/runtime/achievements_state.h has it (the core's rule, checked by
     *  achievements_test there): "1u | 2u | ... | (7u << 5) | 0x80000000u". */
    static int coreBlockingBits() throws Exception {
        File h = new File("../../whole/runtime/achievements_state.h");
        String text = new String(Files.readAllBytes(h.toPath()), "UTF-8");
        java.util.regex.Matcher m = java.util.regex.Pattern.compile("kBlockingCheatBits\\s*=\\s*([^;]+);").matcher(text);
        assertTrue(h.getAbsolutePath(), m.find());
        long bits = 0;
        for (String term : m.group(1).split("\\|")) {
            String t = term.replace("(", "").replace(")", "").replace("u", "").trim();
            String[] shift = t.split("<<");
            long v = Long.decode(shift[0].trim());
            bits |= shift.length > 1 ? v << Integer.parseInt(shift[1].trim()) : v;
        }
        return (int) bits;
    }

    static android.widget.Button switchOf(View v, String label) {
        if (v instanceof android.widget.Button && ((TextView) v).getText().toString().contains(label))
            return (android.widget.Button) v;
        if (v instanceof ViewGroup) {
            ViewGroup g = (ViewGroup) v;
            for (int i = 0; i < g.getChildCount(); i++) {
                android.widget.Button b = switchOf(g.getChildAt(i), label);
                if (b != null)
                    return b;
            }
        }
        return null;
    }

    /** The owner's rule of 11.12.2026 (main 789b97d6 + eb3bd6d1): Steady aim alone pauses them (the line shows), the
     *  costumes and HUNK's neck break ("Enemies and world") do not. */
    @Test
    public void theCheatLineFollowsTheNewRule() throws Exception {
        int rule = coreBlockingBits();
        assertTrue((rule & OuyaMenu.Settings.STEADY_AIM_BIT) != 0);
        assertEquals(0, rule & OuyaMenu.Settings.COSTUME_BIT);
        assertEquals(0, rule & OuyaMenu.Settings.RANDOM_ITEMS_BIT);
        Natives.state = SAMPLE;
        Natives.coreRule = rule;
        Activity activity = Robolectric.buildActivity(Activity.class).create().get();
        activity.getSharedPreferences(OuyaMenu.Settings.PREFS, 0).edit().clear().commit();
        OuyaMenu menu = new OuyaMenu(activity, host());
        String paused = "Cheats on – achievements paused";
        show(menu, OuyaMenu.CHEATS);
        List<String> t = new ArrayList<String>();
        texts(body(menu), t);
        assertFalse(t.contains(paused));
        // HUNK's neck break alone: no line
        android.widget.Button neck = switchOf(body(menu), activity.getString(R.string.ingame_cheat_neck_break));
        assertNotNull(neck);
        neck.performClick();
        assertTrue(OuyaMenu.Settings.neckBreak(activity.getSharedPreferences(OuyaMenu.Settings.PREFS, 0)));
        show(menu, OuyaMenu.CHEATS);
        t.clear();
        texts(body(menu), t);
        assertFalse(t.toString(), t.contains(paused));
        // Steady aim alone (the neck break off again): the line
        switchOf(body(menu), activity.getString(R.string.ingame_cheat_neck_break)).performClick();
        android.widget.Button steady = switchOf(body(menu), activity.getString(R.string.ingame_cheat_steady));
        assertNotNull(steady);
        steady.performClick();
        show(menu, OuyaMenu.CHEATS);
        t.clear();
        texts(body(menu), t);
        assertEquals(paused, t.get(0));
        // the help text names the OUYA's own side labels
        show(menu, OuyaMenu.ACHIEVEMENTS);
        t.clear();
        texts(body(menu), t);
        boolean help = false;
        for (String line : t)
            help |= line.contains("Player, Into the case, Health, Unlocks, Stacking or Merchant")
                    && line.contains("Enemies and world are allowed");
        assertTrue(t.toString(), help);
    }

    /** The list page's three buttons in one row, equally wide (the project owner, 11.12.2026): Pop-ups | Sound |
     *  Reset…, mirrored in Arabic; the switches show their value, Reset… asks first. */
    @Test
    public void theListPagesButtonsInOneRow() throws Exception {
        Natives.state = SAMPLE;
        for (String language : new String[] {"en", "ar"}) {
            try {
                RuntimeEnvironment.setQualifiers((language.equals("en") ? "" : language + "-")
                        + "w960dp-h540dp-land-mdpi");
                Locale.setDefault(new Locale(language));
                Activity activity = Robolectric.buildActivity(Activity.class).create().get();
                OuyaMenu menu = new OuyaMenu(activity, host());
                show(menu, OuyaMenu.ACHIEVEMENTS);
                String popups = activity.getString(R.string.ingame_achv_popups),
                        sound = activity.getString(R.string.ingame_achv_sound),
                        reset = activity.getString(R.string.ingame_achv_reset),
                        on = activity.getString(R.string.ingame_on);
                android.widget.Button p = switchOf(body(menu), popups), t = switchOf(body(menu), sound),
                        r = switchOf(body(menu), reset);
                assertNotNull(language, p);
                assertNotNull(language, t);
                assertNotNull(language, r);
                ViewGroup row = (ViewGroup) r.getParent();
                assertTrue(language, p.getParent() == row && t.getParent() == row);
                assertEquals(language, 3, row.getChildCount());
                List<View> order = new ArrayList<View>();
                for (int i = 0; i < 3; i++) {
                    order.add(row.getChildAt(i));
                    android.widget.LinearLayout.LayoutParams lp =
                            (android.widget.LinearLayout.LayoutParams) row.getChildAt(i).getLayoutParams();
                    assertEquals(0, lp.width);
                    assertEquals(1f, lp.weight, 0f);
                }
                List<View> expected = language.equals("ar") ? java.util.Arrays.<View>asList(r, t, p)
                        : java.util.Arrays.<View>asList(p, t, r);
                assertEquals(language, expected, order);
                assertTrue(p.getText().toString(), p.getText().toString().contains(on));
                assertTrue(t.getText().toString().contains(on));
                // laid out at 900 px: side by side on one line, equally wide, focusable (the controller's left/right
                // is Android's focus search, OuyaMenu.onKeyDown: the next one beside it)
                body(menu).measure(View.MeasureSpec.makeMeasureSpec(900, View.MeasureSpec.EXACTLY),
                        View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
                body(menu).layout(0, 0, 900, body(menu).getMeasuredHeight());
                for (int i = 0; i < 3; i++) {
                    View b = order.get(i);
                    assertTrue(b.isFocusable());
                    assertEquals(order.get(0).getTop(), b.getTop());
                    assertTrue(Math.abs(order.get(0).getWidth() - b.getWidth()) <= 1);
                    if (i > 0)
                        assertTrue(order.get(i - 1).getRight() <= b.getLeft());
                }
                assertTrue(order.get(0).getWidth() > 200);
                // Reset… still asks first
                r.performClick();
                android.app.AlertDialog asked = (android.app.AlertDialog)
                        org.robolectric.shadows.ShadowDialog.getLatestDialog();
                assertNotNull(asked);
                assertTrue(asked.isShowing());
                asked.dismiss();
                assertFalse(Natives.calls.contains("3:0"));
            } finally {
                RuntimeEnvironment.setQualifiers("w960dp-h540dp-land-mdpi");
                Locale.setDefault(Locale.US);
            }
        }
    }

    /** The group "Weapons" (1.3.2-OUYA, the main app's layout B): two to a row, equally wide and high, the Handcannon's
     *  red, mirrored in Arabic; the texts not cut (no line limit); the reset question names 30. */
    @Test
    public void theWeaponsTwoToARow() throws Exception {
        Natives.state = "{\"format\":1,\"unlocked\":[[27,1797200000]],\"counters\":{\"w_red9\":12}}";
        for (String language : new String[] {"en", "de", "ar", "ru"}) {
            try {
                RuntimeEnvironment.setQualifiers((language.equals("en") ? "" : language + "-")
                        + "w960dp-h540dp-land-mdpi");
                Locale.setDefault(new Locale(language));
                Activity activity = Robolectric.buildActivity(Activity.class).create().get();
                OuyaMenu menu = new OuyaMenu(activity, host());
                show(menu, OuyaMenu.ACHIEVEMENTS);
                ViewGroup body = body(menu);
                body.measure(View.MeasureSpec.makeMeasureSpec(900, View.MeasureSpec.EXACTLY),
                        View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
                body.layout(0, 0, 900, body.getMeasuredHeight());
                List<View> rows = new ArrayList<View>();
                for (int id = 21; id <= 30; id++) {
                    View row = rowOf(body, activity.getString(Achievements.def(id).name));
                    assertNotNull(language + " " + id, row);
                    rows.add(row);
                }
                for (int i = 0; i < 10; i += 2) {
                    View first = rows.get(i), second = rows.get(i + 1);
                    assertTrue(language, first.getParent() == second.getParent());
                    assertEquals(language, 2, ((ViewGroup) first.getParent()).getChildCount());
                    assertEquals(language, first.getTop(), second.getTop());
                    assertEquals(language, first.getHeight(), second.getHeight());
                    assertTrue(language, Math.abs(first.getWidth() - second.getWidth()) <= 1);
                    assertTrue(language, first.getWidth() > 380);
                    // left to right 21 | 22, right to left 22 | 21
                    if (language.equals("ar"))
                        assertTrue(language, second.getRight() <= first.getLeft());
                    else
                        assertTrue(language, first.getRight() <= second.getLeft());
                    assertTrue(first.isFocusable() && second.isFocusable());
                    if (i > 0)
                        assertTrue(rows.get(i - 2).getParent() != first.getParent());
                }
                // the texts in full (no line limit, nothing ellipsized)
                for (View row : rows)
                    assertNoCut(row);
                // the reset question names the OUYA's 30
                switchOf(body, activity.getString(R.string.ingame_achv_reset)).performClick();
                android.app.AlertDialog asked = (android.app.AlertDialog)
                        org.robolectric.shadows.ShadowDialog.getLatestDialog();
                String question = org.robolectric.Shadows.shadowOf(asked).getMessage().toString();
                assertFalse(question, question.contains("%"));
                assertTrue(question, question.contains(String.format(new Locale(language), "%d", 30)));
                asked.dismiss();
            } finally {
                RuntimeEnvironment.setQualifiers("w960dp-h540dp-land-mdpi");
                Locale.setDefault(Locale.US);
            }
        }
        // the Handcannon's chalice red: the same one as the hard ones
        assertTrue(Achievements.def(27).hard);
    }

    /** The row (an achievement's card) whose name is `name`. */
    static View rowOf(View v, String name) {
        if (v instanceof ViewGroup) {
            ViewGroup g = (ViewGroup) v;
            if (g.isFocusable() && g.getContentDescription() != null
                    && g.getContentDescription().toString().startsWith(name + ". "))
                return g;
            for (int i = 0; i < g.getChildCount(); i++) {
                View r = rowOf(g.getChildAt(i), name);
                if (r != null)
                    return r;
            }
        }
        return null;
    }

    static void assertNoCut(View v) {
        if (v instanceof TextView) {
            TextView t = (TextView) v;
            assertNull(t.getText().toString(), t.getEllipsize());
            assertEquals(t.getText().toString(), Integer.MAX_VALUE, t.getMaxLines());
            if (t.getLayout() != null)
                for (int l = 0; l < t.getLayout().getLineCount(); l++)
                    assertEquals(t.getText().toString(), 0, t.getLayout().getEllipsisCount(l));
        }
        if (v instanceof ViewGroup)
            for (int i = 0; i < ((ViewGroup) v).getChildCount(); i++)
                assertNoCut(((ViewGroup) v).getChildAt(i));
    }

    @Test
    public void withoutTheGameNoneUnlocked() throws Exception {
        Activity activity = Robolectric.buildActivity(Activity.class).create().get();
        OuyaMenu menu = new OuyaMenu(activity, host());
        show(menu, OuyaMenu.ACHIEVEMENTS);
        List<String> list = new ArrayList<String>();
        texts(body(menu), list);
        assertTrue(list.toString(), list.contains("0 / 30 unlocked"));
        assertEquals(3, Collections.frequency(list, "???"));
    }

    // --- pictures (only with the environment variables) ----------------------------------------------------------

    private static void discChalice() throws Exception {
        String disc = System.getenv("RE4_ACHV_DISC");
        if (disc == null || disc.isEmpty())
            return;
        Bitmap[] both = AchievementIcon.read(Files.readAllBytes(new File(disc).toPath()));
        assertNotNull("the chalices in " + disc, both);
        AchievementIcon.use(both[0], both[1]);
    }

    private static void save(Bitmap picture, File file) throws Exception {
        file.getParentFile().mkdirs();
        FileOutputStream o = new FileOutputStream(file);
        try {
            picture.compress(Bitmap.CompressFormat.PNG, 100, o);
        } finally {
            o.close();
        }
    }

    @Test
    public void overlayAsPictures() throws Exception {
        String list = System.getenv("RE4_ACHV_SHOTS");
        Assume.assumeTrue(list != null && !list.isEmpty());
        discChalice();
        for (String one : list.split(";")) {
            String[] f = one.split("\\|");  // base | lang | id | out
            RuntimeEnvironment.setQualifiers((f[1].equals("en") ? "" : f[1] + "-") + "w960dp-h540dp-land-xhdpi");
            Bitmap game = BitmapFactory.decodeFile(f[0]);
            final int w = game.getWidth(), h = game.getHeight();
            Activity activity = Robolectric.buildActivity(Activity.class).create().get();
            Locale locale = new Locale(f[1]);
            FrameLayout root = new FrameLayout(activity);
            root.setLayoutDirection(View.LAYOUT_DIRECTION_LTR);  // Android 4.1 has none
            AchievementOverlay overlay = new AchievementOverlay(activity);
            root.addView(overlay, new FrameLayout.LayoutParams(1, 1, Gravity.TOP | Gravity.LEFT));
            overlay.show(Integer.parseInt(f[2]), 0f, 0f, w, h, locale, null);
            ShadowLooper.idleMainLooper(AchievementOverlay.IN_MS + 100, TimeUnit.MILLISECONDS);  // standing
            root.measure(View.MeasureSpec.makeMeasureSpec(w, View.MeasureSpec.EXACTLY),
                    View.MeasureSpec.makeMeasureSpec(h, View.MeasureSpec.EXACTLY));
            root.layout(0, 0, w, h);
            Bitmap picture = game.copy(Bitmap.Config.ARGB_8888, true);
            root.draw(new Canvas(picture));
            save(picture, new File(f[3]));
            overlay.reset();
        }
    }

    @Test
    public void menuAsPictures() throws Exception {
        String folder = System.getenv("RE4_ACHV_MENU_SHOTS");
        Assume.assumeTrue(folder != null && !folder.isEmpty());
        discChalice();
        Natives.state = SAMPLE;
        for (String language : new String[] {"en", "de", "ar", "ru"}) {
            try {
                RuntimeEnvironment.setQualifiers((language.equals("en") ? "" : language + "-")
                        + "w960dp-h540dp-land-mdpi");
                Locale.setDefault(new Locale(language));
                Activity activity = Robolectric.buildActivity(Activity.class).create().get();
                OuyaMenu menu = new OuyaMenu(activity, host());
                ViewGroup body = body(menu);
                body.setLayoutDirection(View.LAYOUT_DIRECTION_LTR);  // Android 4.1 has none
                Natives.poll = 0;
                show(menu, OuyaMenu.HOME);
                picture(body, 900, new File(folder, language + "-main-page.png"), 0);
                show(menu, OuyaMenu.ACHIEVEMENTS);
                picture(body, 900, new File(folder, language + "-list-page.png"), 0);
                picture(body, 900, new File(folder, language + "-list-head.png"), 360);
                Natives.poll = 2;
                show(menu, OuyaMenu.CHEATS);
                picture(body, 900, new File(folder, language + "-cheats-paused.png"), 420);
                // the menu's colours: the display page with its selected choices, one button focused (the OUYA's
                // white focus frame) and one pressed
                show(menu, OuyaMenu.DISPLAY);
                List<android.widget.Button> buttons = new ArrayList<>();
                buttonsOf(body, buttons);
                android.widget.Button focus = null, press = null;
                for (android.widget.Button b : buttons)
                    if (!b.isSelected() && b.isEnabled()) {
                        if (focus == null) focus = b; else if (press == null) press = b;
                    }
                if (focus != null) {
                    focus.setFocusableInTouchMode(true);
                    focus.requestFocus();
                }
                if (press != null) press.setPressed(true);
                picture(body, 900, new File(folder, language + "-display-focus.png"), 540);
                // (1.3.4-OUYA) buttons that can't be used: the instant save on the title screen (can't save, can load)
                // and in a game (both), "Treasures and items" (on) with the minimap off
                Method instant = OuyaMenu.class.getDeclaredMethod("showInstant", long[].class);
                instant.setAccessible(true);
                show(menu, OuyaMenu.HOME);
                instant.invoke(menu, (Object) new long[] {0, 1, 0, 1, 0x100, 1, 3600 * 60, 1765700000L, 0});
                picture(body, 900, new File(folder, language + "-instant-title.png"), 170);
                instant.invoke(menu, (Object) new long[] {0, 1, 1, 1, 0x100, 1, 3600 * 60, 1765700000L, 0});
                picture(body, 900, new File(folder, language + "-instant-game.png"), 170);
                Field prefs = OuyaMenu.class.getDeclaredField("prefs");
                prefs.setAccessible(true);
                ((android.content.SharedPreferences) prefs.get(menu)).edit().putBoolean("minimap", false)
                        .putInt("minimapPickups", 1).commit();
                show(menu, OuyaMenu.DISPLAY);
                picture(body, 900, new File(folder, language + "-minimap-off.png"), 0);
            } finally {
                Locale.setDefault(Locale.US);
            }
        }
    }

    /** (1.3.5-OUYA) "Couch Potato" for the owner: the menu's entry, the list page and the group "Special" (from its
     *  heading to "Couch Potato"), locked and unlocked, English and German, into RE4_ACHV_COUCH_SHOTS. */
    @Test
    public void couchPotatoAsPictures() throws Exception {
        String folder = System.getenv("RE4_ACHV_COUCH_SHOTS");
        Assume.assumeTrue(folder != null && !folder.isEmpty());
        discChalice();
        for (String language : new String[] {"en", "de"}) {
            for (boolean on : new boolean[] {false, true}) {
                try {
                    RuntimeEnvironment.setQualifiers((language.equals("en") ? "" : language + "-")
                            + "w960dp-h540dp-land-mdpi");
                    Locale.setDefault(new Locale(language));
                    Natives.state = on ? SAMPLE.replace("[20,1797100000]]", "[20,1797100000],[32,1797200000]]")
                            : SAMPLE;
                    Natives.poll = 0;
                    Activity activity = Robolectric.buildActivity(Activity.class).create().get();
                    OuyaMenu menu = new OuyaMenu(activity, host());
                    ViewGroup body = body(menu);
                    body.setLayoutDirection(View.LAYOUT_DIRECTION_LTR);  // Android 4.1 has none
                    String name = language + (on ? "-unlocked" : "-locked");
                    show(menu, OuyaMenu.HOME);
                    picture(body, 900, new File(folder, name + "-main-page.png"), 0);
                    show(menu, OuyaMenu.ACHIEVEMENTS);
                    picture(body, 900, new File(folder, name + "-list-page.png"), 0);
                    // the group "Special": from Fairground Ace's row (18) to Couch Potato's (32), with a margin
                    View from = rowOf(body, activity.getString(Achievements.def(18).name));
                    View to = rowOf(body, activity.getString(Achievements.def(32).name));
                    assertNotNull(from);
                    assertNotNull(to);
                    int top = topIn(from, body) - 60, bottom = topIn(to, body) + to.getHeight() + 12;
                    Bitmap all = BitmapFactory.decodeFile(new File(folder, name + "-list-page.png").getPath());
                    top = Math.max(0, top);
                    bottom = Math.min(all.getHeight(), bottom);
                    save(Bitmap.createBitmap(all, 0, top, all.getWidth(), bottom - top),
                            new File(folder, name + "-special.png"));
                } finally {
                    Locale.setDefault(Locale.US);
                    RuntimeEnvironment.setQualifiers("w960dp-h540dp-land-mdpi");
                }
            }
        }
    }

    /** `v`'s top in `ancestor`'s pixels. */
    private static int topIn(View v, View ancestor) {
        int top = 0;
        for (View at = v; at != null && at != ancestor; at = (View) at.getParent())
            top += at.getTop();
        return top;
    }

    /** The page's body `width` wide (all of it, or its top `height` pixels), on the menu's panel colour. */
    private static void picture(View body, int width, File file, int height) throws Exception {
        body.measure(View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
        body.layout(0, 0, width, body.getMeasuredHeight());
        int h = height > 0 ? Math.min(height, body.getMeasuredHeight()) : body.getMeasuredHeight();
        Bitmap picture = Bitmap.createBitmap(width, h, Bitmap.Config.ARGB_8888);
        Canvas canvas = new Canvas(picture);
        canvas.drawColor(0xff191f1c);
        body.draw(canvas);
        save(picture, file);
    }
}
