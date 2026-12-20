package com.ast.cubeevil4.ouya;

import android.view.KeyEvent;

/**
 * (1.2.10-OUYA) Simple USB pads whose buttons only have numbers: a PS2-style pad on an adapter (" USB Gamepad "
 * 0810:0001 of a player's report to the main app, 10.12.2026) sends only Android's KEYCODE_BUTTON_1 .. _16, no A, B, X
 * or Y. The OUYA app has no button mapping of its own (OuyaActivity.buttonOf: the OUYA controller's keys), so such a
 * pad did nothing at all. Its buttons now stand for the OUYA controller's by their place on a PS2 pad (the project
 * owner's choice, 10.12.2026; the mapping of the player's report): 3 Cross = O (A), 4 Square = A (B), 2 Circle = U
 * (X), 1 Triangle = Y, 8 R1 = R1 (Z), 5 L2 = L2 (L), 6 R2 = R2 (R), 10 Start = START, 9 Select = SELECT and 11 L3 =
 * L3 (the app's menu); since 1.3.7-OUYA 7 L1 = L1 ("Reload with L1"); 12 R3 and 13..16 nothing. Everywhere: the
 * game and its menus, the app's menu and its dialogs (3 chooses, 4 goes back), the installer. The OUYA controller and
 * pads with A and B send none of these.
 */
final class OuyaNumberedPad {
    private OuyaNumberedPad() {}

    /** The OUYA controller's key a numbered button stands for; any other key (and 12..16) as it is. */
    static int code(int keyCode) {
        switch (keyCode) {
        case KeyEvent.KEYCODE_BUTTON_1: return KeyEvent.KEYCODE_BUTTON_Y;       // Triangle
        case KeyEvent.KEYCODE_BUTTON_2: return KeyEvent.KEYCODE_BUTTON_X;       // Circle
        case KeyEvent.KEYCODE_BUTTON_3: return KeyEvent.KEYCODE_BUTTON_A;       // Cross: O, GameCube A
        case KeyEvent.KEYCODE_BUTTON_4: return KeyEvent.KEYCODE_BUTTON_B;       // Square: A, GameCube B
        case KeyEvent.KEYCODE_BUTTON_5: return KeyEvent.KEYCODE_BUTTON_L2;      // L2: GameCube L
        case KeyEvent.KEYCODE_BUTTON_6: return KeyEvent.KEYCODE_BUTTON_R2;      // R2: GameCube R
        case KeyEvent.KEYCODE_BUTTON_7: return KeyEvent.KEYCODE_BUTTON_L1;      // L1: "Reload with L1" (1.3.7-OUYA)
        case KeyEvent.KEYCODE_BUTTON_8: return KeyEvent.KEYCODE_BUTTON_R1;      // R1: GameCube Z
        case KeyEvent.KEYCODE_BUTTON_9: return KeyEvent.KEYCODE_BUTTON_SELECT;  // Select: the app's menu
        case KeyEvent.KEYCODE_BUTTON_10: return KeyEvent.KEYCODE_BUTTON_START;  // Start
        case KeyEvent.KEYCODE_BUTTON_11: return KeyEvent.KEYCODE_BUTTON_THUMBL; // L3: the app's menu
        default: return keyCode;
        }
    }

    /** The event with the key a numbered button stands for (the same event for any other key). */
    static KeyEvent translate(KeyEvent e) {
        final int to = code(e.getKeyCode());
        if (to == e.getKeyCode())
            return e;
        return new KeyEvent(e.getDownTime(), e.getEventTime(), e.getAction(), to, e.getRepeatCount(), e.getMetaState(),
                e.getDeviceId(), e.getScanCode(), e.getFlags(), e.getSource());
    }
}
