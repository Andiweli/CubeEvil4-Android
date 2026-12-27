package com.ast.cubeevil4.ouya;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;

import android.app.Application;

import java.lang.reflect.Field;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.annotation.Config;

/**
 * 1.3.10-OUYA (the project owner, 27.12.2026: "mach bitte nicht 1.4.0 sondern 1.3.10 daraus"): the update button's
 * comparison takes the versions part by part as numbers, so 1.3.10 is newer than 1.3.9 (as text it would be older), and
 * the release's APK name "CubeEvil4-1.3.10-OUYA.apk" gives the whole version.
 */
@RunWith(RobolectricTestRunner.class)
@Config(sdk = 33, application = Application.class)
public class UpdateVersionOuyaTest {
    @Test
    public void tenIsNewerThanNine() {
        assertEquals(1, OuyaUpdate.compare("1.3.10", "1.3.9"));
        assertEquals(-1, OuyaUpdate.compare("1.3.9", "1.3.10"));
        assertEquals(0, OuyaUpdate.compare("1.3.10", "1.3.10"));
        assertEquals(1, OuyaUpdate.compare("1.4.0", "1.3.10"));
        assertEquals(-1, OuyaUpdate.compare("1.3.10", "1.3.11"));
        assertEquals(0, OuyaUpdate.compare("1.3", "1.3.0"));
    }

    @Test
    public void theApkNameGivesTheWholeVersion() throws Exception {
        Field f = OuyaUpdate.class.getDeclaredField("OUYA_APK");
        f.setAccessible(true);
        Matcher m = ((Pattern) f.get(null)).matcher("CubeEvil4-1.3.10-OUYA.apk");
        assertTrue(m.matches());
        assertEquals("1.3.10", m.group(1));
    }
}
