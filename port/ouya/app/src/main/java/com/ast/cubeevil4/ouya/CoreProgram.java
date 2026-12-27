package com.ast.cubeevil4.ouya;

import android.content.Context;
import android.util.Log;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;

/**
 * The game core's process: the program libre4_coreproc.so among the app's libraries, run from there (since 0.99-OUYA).
 * Where Android installed the app so that the files of its library folder cannot be run, a copy of it in the app's own
 * folder on the internal memory, made runnable, and run from there; the core still loads its libraries from the
 * library folder (LD_LIBRARY_PATH, core_ipc_client.cpp). 27.12.2026, the test version 1.3.9-OUYA-tex1 on the project
 * owner's OUYA: "the core process does not start (/mnt/asec/com.ast.cubeevil4.ouya-1/lib/libre4_coreproc.so):
 * permission denied". Android 4.1 had put the app into an ASEC container (/mnt/asec), whose files it gives the mode
 * 0644: libraries load from there (they are only read and mapped), a program does not start.
 */
final class CoreProgram {
    static final String NAME = "libre4_coreproc.so";
    static final String COPY = "re4_coreproc";

    private CoreProgram() {
    }

    /** The program to run: the library folder's, or the runnable copy where that one cannot be run. */
    static String place(Context context, String libraryDir) {
        File program = new File(libraryDir, NAME);
        if (!program.isFile() || program.canExecute())
            return program.getPath();  // a missing program: the core's own message names it
        return place(program, context.getDir("core", Context.MODE_PRIVATE), false);
    }

    /** As above with the check done: runnable, the program itself; else a fresh copy in privateDir (each start: the
     *  program is about 45 KB, so a copy of an older version can never stay), or the program itself if that fails. */
    static String place(File program, File privateDir, boolean runnable) {
        if (runnable)
            return program.getPath();
        File copy = new File(privateDir, COPY);
        File temp = new File(privateDir, COPY + ".new");
        try {
            copyFile(program, temp);
            if (!temp.setExecutable(true, true) || !temp.setReadable(true, true))
                throw new IOException("cannot make " + temp + " runnable");
            if (copy.exists() && !copy.delete())
                throw new IOException("cannot replace " + copy);
            if (!temp.renameTo(copy))
                throw new IOException("cannot rename " + temp);
            Log.i("RE4OUYA", "core process: " + program + " cannot be run here (where Android installed the app), "
                    + "a copy runs: " + copy);
            return copy.getPath();
        } catch (IOException | RuntimeException e) {
            Log.w("RE4OUYA", "core process: no runnable copy of " + program + ": " + e);
            //noinspection ResultOfMethodCallIgnored
            temp.delete();
            return program.getPath();
        }
    }

    private static void copyFile(File from, File to) throws IOException {
        InputStream in = new FileInputStream(from);
        try {
            OutputStream out = new FileOutputStream(to);
            try {
                byte[] buffer = new byte[64 * 1024];
                int n;
                while ((n = in.read(buffer)) > 0)
                    out.write(buffer, 0, n);
            } finally {
                out.close();
            }
        } finally {
            in.close();
        }
    }
}
