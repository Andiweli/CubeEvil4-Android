package com.ast.cubeevil4.ouya;

import android.view.KeyEvent;

/**
 * (1.2.10-OUYA) Host test of OuyaNumberedPad.code: the PS2 places of a numbered USB pad's buttons as the OUYA
 * controller's keys, the keys the OUYA controller sends untouched. Run on the PC with Android's android.jar on the
 * class path (only its constants are used):
 *
 *   javac -cp android.jar -d out port/ouya/app/src/main/java/com/ast/cubeevil4/ouya/OuyaNumberedPad.java \
 *       port/ouya/tests/OuyaNumberedPadTests.java && java -cp out:android.jar com.ast.cubeevil4.ouya.OuyaNumberedPadTests
 */
public final class OuyaNumberedPadTests {
    private static int failures, checks;

    private static void expect(String what, int got, int want) {
        checks++;
        if (got != want) {
            failures++;
            System.out.println("FAIL " + what + ": " + got + ", want " + want);
        }
    }

    public static void main(String[] args) {
        // the project owner's mapping (10.12.2026)
        expect("1 Triangle -> Y", OuyaNumberedPad.code(KeyEvent.KEYCODE_BUTTON_1), KeyEvent.KEYCODE_BUTTON_Y);
        expect("2 Circle -> U (X)", OuyaNumberedPad.code(KeyEvent.KEYCODE_BUTTON_2), KeyEvent.KEYCODE_BUTTON_X);
        expect("3 Cross -> O (A)", OuyaNumberedPad.code(KeyEvent.KEYCODE_BUTTON_3), KeyEvent.KEYCODE_BUTTON_A);
        expect("4 Square -> A (B)", OuyaNumberedPad.code(KeyEvent.KEYCODE_BUTTON_4), KeyEvent.KEYCODE_BUTTON_B);
        expect("5 L2 -> L2 (L)", OuyaNumberedPad.code(KeyEvent.KEYCODE_BUTTON_5), KeyEvent.KEYCODE_BUTTON_L2);
        expect("6 R2 -> R2 (R)", OuyaNumberedPad.code(KeyEvent.KEYCODE_BUTTON_6), KeyEvent.KEYCODE_BUTTON_R2);
        expect("8 R1 -> R1 (Z)", OuyaNumberedPad.code(KeyEvent.KEYCODE_BUTTON_8), KeyEvent.KEYCODE_BUTTON_R1);
        expect("9 Select -> SELECT", OuyaNumberedPad.code(KeyEvent.KEYCODE_BUTTON_9), KeyEvent.KEYCODE_BUTTON_SELECT);
        expect("10 Start -> START", OuyaNumberedPad.code(KeyEvent.KEYCODE_BUTTON_10), KeyEvent.KEYCODE_BUTTON_START);
        expect("11 L3 -> L3", OuyaNumberedPad.code(KeyEvent.KEYCODE_BUTTON_11), KeyEvent.KEYCODE_BUTTON_THUMBL);
        // 7 L1, 12 R3, 13..16: no function (stay numbered: OuyaActivity.buttonOf gives them nothing)
        int[] none = {KeyEvent.KEYCODE_BUTTON_7, KeyEvent.KEYCODE_BUTTON_12, KeyEvent.KEYCODE_BUTTON_13,
                KeyEvent.KEYCODE_BUTTON_14, KeyEvent.KEYCODE_BUTTON_15, KeyEvent.KEYCODE_BUTTON_16};
        for (int k : none)
            expect("no function " + k, OuyaNumberedPad.code(k), k);
        // the OUYA controller's own keys, the D-pad and the keyboard's stay as they are
        int[] own = {KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_BUTTON_X,
                KeyEvent.KEYCODE_BUTTON_Y, KeyEvent.KEYCODE_BUTTON_L1, KeyEvent.KEYCODE_BUTTON_R1,
                KeyEvent.KEYCODE_BUTTON_L2, KeyEvent.KEYCODE_BUTTON_R2, KeyEvent.KEYCODE_BUTTON_THUMBL,
                KeyEvent.KEYCODE_BUTTON_THUMBR, KeyEvent.KEYCODE_BUTTON_START, KeyEvent.KEYCODE_BUTTON_SELECT,
                KeyEvent.KEYCODE_MENU, KeyEvent.KEYCODE_BACK, KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_DPAD_DOWN,
                KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_DPAD_RIGHT, KeyEvent.KEYCODE_DPAD_CENTER,
                KeyEvent.KEYCODE_1, KeyEvent.KEYCODE_9, KeyEvent.KEYCODE_ESCAPE, KeyEvent.KEYCODE_F1};
        for (int k : own)
            expect("unchanged " + k, OuyaNumberedPad.code(k), k);
        System.out.println(failures == 0 ? "OuyaNumberedPadTests: " + checks + " checks PASS"
                : "OuyaNumberedPadTests: " + failures + " of " + checks + " FAILED");
        System.exit(failures == 0 ? 0 : 1);
    }
}
