package com.ast.cubeevil4.ouya;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import android.app.Application;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.OutputStream;
import java.nio.file.Files;

import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.annotation.Config;

/**
 * 27.12.2026 (the test version 1.3.9-OUYA-tex1 on the project owner's OUYA: "the core process does not start
 * (/mnt/asec/.../lib/libre4_coreproc.so): permission denied"): the core's program runs from the library folder where it
 * can be run there, else as a fresh copy from the app's own folder; if no copy can be made, the program itself (the
 * core's message then names it as before).
 */
@RunWith(RobolectricTestRunner.class)
@Config(sdk = 33, application = Application.class)
public class CoreProgramOuyaTest {
    private File root;
    private File libraries;
    private File own;

    @Before
    public void setUp() throws IOException {
        root = Files.createTempDirectory("re4-coreprogram").toFile();
        libraries = new File(root, "lib");
        own = new File(root, "app_core");
        assertTrue(libraries.mkdirs());
        assertTrue(own.mkdirs());
    }

    @After
    public void tearDown() {
        delete(root);
    }

    private static void delete(File f) {
        File[] inside = f.listFiles();
        if (inside != null)
            for (File g : inside)
                delete(g);
        //noinspection ResultOfMethodCallIgnored
        f.delete();
    }

    private File program(byte[] bytes) throws IOException {
        File p = new File(libraries, CoreProgram.NAME);
        OutputStream out = new FileOutputStream(p);
        try {
            out.write(bytes);
        } finally {
            out.close();
        }
        return p;
    }

    private static byte[] bytes(int size, int seed) {
        byte[] b = new byte[size];
        for (int i = 0; i < size; i++)
            b[i] = (byte) (i * 31 + seed);
        return b;
    }

    @Test
    public void runnableStaysInTheLibraryFolder() throws IOException {
        File p = program(bytes(1000, 1));
        assertEquals(p.getPath(), CoreProgram.place(p, own, true));
        assertFalse("no copy", new File(own, CoreProgram.COPY).exists());
    }

    @Test
    public void notRunnableRunsAsACopy() throws IOException {
        // larger than the copy's buffer, as the real program (about 45 KB)
        byte[] first = bytes(150 * 1024 + 7, 2);
        File p = program(first);
        String placed = CoreProgram.place(p, own, false);
        File copy = new File(own, CoreProgram.COPY);
        assertEquals(copy.getPath(), placed);
        assertArrayEquals(first, Files.readAllBytes(copy.toPath()));
        assertTrue("runnable", copy.canExecute());
        assertFalse("no half copy left", new File(own, CoreProgram.COPY + ".new").exists());
        // the next start (an updated app): the copy is made again, never an older one kept
        byte[] second = bytes(45 * 1024, 3);
        program(second);
        assertEquals(copy.getPath(), CoreProgram.place(p, own, false));
        assertArrayEquals(second, Files.readAllBytes(copy.toPath()));
    }

    @Test
    public void withoutACopyTheProgramItself() {
        // no program to copy (the copy fails): the program's path, so the core's message names it as before
        File p = new File(libraries, CoreProgram.NAME);
        assertEquals(p.getPath(), CoreProgram.place(p, own, false));
        assertFalse(new File(own, CoreProgram.COPY).exists());
        assertFalse(new File(own, CoreProgram.COPY + ".new").exists());
    }
}
