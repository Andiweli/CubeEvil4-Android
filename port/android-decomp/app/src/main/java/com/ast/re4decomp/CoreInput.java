package com.ast.re4decomp;

import java.util.HashMap;
import java.util.Map;

/**
 * The controller of the core mode: Android keys and axes become GameCube
 * controller 0 of the original game (port/whole/runtime/pad.cpp). The values
 * are raw like the hardware's; the game applies the SDK's dead zones and
 * ranges itself (PADClamp: sticks 15, triggers 30). Independent of Android so
 * the host tests can check it (tests/CoreInputTests.java).
 *
 * Layout (decision of the project owner, 16.10.2026): A, B, X, Y by their
 * labels (a switch swaps A/B and X/Y for controllers that send the other
 * codes), D-pad, START; R2 = R (ready weapon, analog), L2 = L (knife, analog),
 * R1 = Z (map), L1 free; left stick = control stick, right stick = C stick.
 * SELECT and R3 belong to the app (decision of the project owner,
 * 17.10.2026): SELECT pressed opens the app's menu (picture options, memory
 * card, error log), held for a second the game's debug menu; R3 saves
 * graphics data for the diagnosis when the tools are on. The touch controls
 * (CoreTouch, TouchControls) are a device of their own (TOUCH).
 *
 * Alternate controls (the menu's "Alternate Controls", wish of the project
 * owner, 19.10.2026): L1 = L (ready the knife, the trigger at its end stop),
 * L2 = R (ready the weapon, analog), R1 = Y (the inventory: weapons and
 * recovery), R2 = A past half way (fire, or slash with the knife ready),
 * Y = Z (map); A, B, X (Ashley: wait / follow), D-pad and START as above.
 * While L1 or L2 holds a weapon ready the right stick aims (the control stick
 * for the game) and the left one rests (wish of the project owner,
 * 20.10.2026: the game aims with the control stick and leaves the C stick
 * unused then, CameraQuasiFPS::calcDepressionRatio); otherwise the sticks as
 * above. The touch controls keep their GameCube buttons and sticks.
 *
 * Latching (the menu's comfort controls "Latch L and R" and "Latch B", for the touch controls and
 * the controller since 23.10.2026, wish of the project owner): a press of the controller's L or R
 * (the trigger past half way, with the alternate controls L1 and L2) holds it fully until the next
 * press, a press of B holds B (Leon keeps running). The touch controls latch their own buttons
 * (CoreTouch).
 *
 * Button mapping (the menu's "Button Mapping", wish of the project owner, 29.10.2026; ActionMap): every
 * action of the game on keys of the controller or of a keyboard, the GameCube's two-button actions
 * (fire: R + A) on two keys again. A controller with its own mapping and every keyboard go that way
 * (a controller without one keeps the layout above unchanged, the alternate controls theirs); in the
 * game's menus (the title, the sub screens: the core's menu bit, setMenu) the device's default applies
 * (decision of the project owner, 29.10.2026). Not while a button prompt is shown: switching there made
 * the first version of 27.10.2026 unusable (a key changed its meaning whenever a prompt came and went).
 * The keyboard's arrows, Enter and Backspace are the D-pad, A and B at all times. The free keys of
 * 27.10.2026 (X, Y, L1, R1, L3, R3) went into the mapping.
 */
public final class CoreInput {
  // GameCube pad bits (PAD_BUTTON_*)
  public static final int GC_LEFT = 0x0001, GC_RIGHT = 0x0002, GC_DOWN = 0x0004, GC_UP = 0x0008,
      GC_Z = 0x0010, GC_R = 0x0020, GC_L = 0x0040, GC_A = 0x0100, GC_B = 0x0200, GC_X = 0x0400,
      GC_Y = 0x0800, GC_START = 0x1000;
  // what a key does for the app instead of the game
  public static final int APP_NONE = 0, APP_MENU = 1, APP_GX_DUMP = 2,
      // "Quick weapon switch" (1.1.7): the mapping's "Next weapon" / "Previous weapon"
      APP_NEXT_WEAPON = 3, APP_PREV_WEAPON = 4,
      // (1.2.8) the mapping's "Minimap on/off" and "Next grenade" / "Previous grenade"
      APP_MINIMAP = 5, APP_NEXT_GRENADE = 6, APP_PREV_GRENADE = 7,
      // (1.2.9) the mapping's "Recording mode"
      APP_RECORDING_MODE = 8;
  // android.view.KeyEvent key codes
  static final int KEYCODE_DPAD_UP = 19, KEYCODE_DPAD_DOWN = 20, KEYCODE_DPAD_LEFT = 21,
      KEYCODE_DPAD_RIGHT = 22, KEYCODE_BUTTON_A = 96, KEYCODE_BUTTON_B = 97,
      KEYCODE_BUTTON_X = 99, KEYCODE_BUTTON_Y = 100, KEYCODE_BUTTON_L1 = 102,
      KEYCODE_BUTTON_R1 = 103, KEYCODE_BUTTON_L2 = 104, KEYCODE_BUTTON_R2 = 105,
      KEYCODE_BUTTON_THUMBL = 106, KEYCODE_BUTTON_THUMBR = 107, KEYCODE_BUTTON_START = 108,
      KEYCODE_BUTTON_SELECT = 109;

  /**
   * Deflection of a genuine controller at its gate in raw units: main stick
   * about 101, C stick about 92 (averages over real controllers, 0.794 and
   * 0.722 of 127). Full deflection then reaches the clamp (72 / 59) as on the
   * GameCube.
   */
  static final float MAIN_RAW = 101f, C_RAW = 92f;
  /**
   * Where an analog trigger also presses the digital L/R (the click of a GameCube trigger), and
   * where it lets go again: a trigger held near the click that jitters across it gave a press after
   * every jitter, and the core gives a new press a frame without the button (pad.cpp, every tap
   * counts since 26.10.2026): the weapon went down for a frame.
   */
  static final float TRIGGER_CLICK = 0.85f, TRIGGER_UNCLICK = 0.70f;
  /** Alternate controls: where R2 presses A (fire), and where it lets go (the same reason). */
  static final float FIRE_PRESS = 0.5f, FIRE_RELEASE = 0.35f;
  /** A trigger value the game takes as pressed (PADClamp: past 30 of 255). */
  static final int TRIGGER_PRESSED = 31;
  /** Latching: a trigger past this counts as a press, below LATCH_RELEASE as let go again. */
  static final float LATCH_PRESS = 0.5f, LATCH_RELEASE = 0.25f;

  /** One input device (the built-in controller may report keys and axes separately). */
  private static final class Device {
    int buttons;            // GameCube bits held through keys
    boolean l2Key, r2Key;   // L2/R2 as keys (triggers without an axis)
    boolean l1Key;          // L1 (the alternate controls' knife)
    boolean keyboard;       // a keyboard (keyboardKey): its keys go through the keyboard's mapping
    final java.util.Set<Integer> held = new java.util.HashSet<>();  // the keys held (the mapping reads them)
    boolean trigL, trigR;   // the triggers past half way, as L2 and R2 for the mapping
    int mapped;             // pad(): the GameCube buttons of the mapping, -1 the layout above
    int hats;               // D-pad from the hat axes
    float lx, ly, rx, ry;   // sticks -1..1, y down as Android reports it
    float lt, rt;           // analog triggers 0..1
    // the touch controls' two ways to the C stick (touchLook): the look zone and the C stick control
    float lookX, lookY, cStickX, cStickY;
    // (1.2.5) the keys held when the quick-time prompt came up: they keep their mapped meaning until let go
    final java.util.Set<Integer> qteOld = new java.util.HashSet<>();
  }

  private final Map<Integer, Device> devices = new HashMap<>();
  private boolean swapFace, alternate;
  private boolean latchLR, latchB;               // the menu's switches
  private boolean latchedL, latchedR, latchedB;  // held by the controller's latching
  private boolean pressedL, pressedR, pressedB;  // the controller's L, R, B at the last pad()
  private boolean clickL, clickR, fire;          // the triggers' digital L/R and fire at the last pad()
  private ActionMap controllerMap;               // the controller's own mapping, null: the layout above
  private ActionMap keyboardMap = ActionMap.defaults(ActionMap.KIND_KEYBOARD);
  private static final ActionMap KEYBOARD_DEFAULT = ActionMap.defaults(ActionMap.KIND_KEYBOARD);
  private boolean menu;                          // the game shows a menu (setMenu)
  // the switch between the own mapping and the menus' default (user report 30.10.2026: "releasing the button
  // can count as a second input"; START held as the inventory opened came as a new START press there): a
  // GameCube button that a key held over the switch gives only in the new mapping waits until it is let go;
  // the ones it gave before as well stay held (B running while a prompt shows). Back in the game the held
  // actions B (run), R and L (ready the weapon, the knife) come at once (tester report 30.10.2026: A held as
  // the inventory closed, Leon did not run until it was pressed again); and A, the fire (user report 01.11.2026:
  // aim and fire held as the case closed, Leon only aimed, as the GameCube he fires at once)
  private static final int HELD_ACTIONS = GC_A | GC_B | GC_R | GC_L;
  private boolean menuChanged;
  private int lastButtons, carried;
  /**
   * (1.2.5) The quick-time prompt shown now (setQtePrompt: its GameCube buttons, 0 none). The prompts show the GameCube's
   * buttons ("A+B", "L+R", a mash of A ...); with the controller's own mapping a key whose default is one of them
   * presses just that button while the prompt stays, every other key keeps the mapping (so the mapped key of the action
   * works as well). Not a switch to the default as in the menus: the plain "A" of doors and ladders keeps the mapping
   * (switching there made the first mapping of 27.10.2026 unusable), and a key gives one button, not its two meanings
   * at once (some prompts take only the exact buttons: act_btn.cpp ACTCTR_EXACT_KEY).
   */
  private int qte;
  private static final int QTE_BUTTONS = GC_A | GC_B | GC_X | GC_Y | GC_Z | GC_L | GC_R;
  /**
   * (1.3.10) The struggle prompt, an enemy holds the player (re4_core.h RE4_QTE_STRUGGLE, with the prompt's buttons in
   * setQtePrompt). The game counts the main stick's pushes to free him. Held while he aimed, the player usually still
   * holds R (or it is latched), and "Move and aim" and the aim by the right stick kept the left stick and the move keys
   * off the main stick then: they did nothing (found with GitHub issue 590, 25.12.2026). While the prompt stays the
   * left stick and the move keys are the main stick, aim held or not; the right stick too where it aims.
   */
  public static final int QTE_STRUGGLE = 0x10000;
  private boolean struggle;
  private static final ActionMap CONTROLLER_DEFAULT = ActionMap.defaults(ActionMap.KIND_CONTROLLER);
  /**
   * (1.2.8) The actions that open a game menu (the case, the map, the options): in the menus (the devices' defaults) the
   * key a player gave one of them gives its button too, where the default has no use for that key (menuButtons). Until
   * 1.2.7 the map opened by its mapped key (L3) closed only with the default's R1 (a player's report, 05.12.2026: "when
   * closing i have to always tap r1 to close the map").
   */
  private static final int[] MENU_OPENERS = {ActionMap.INVENTORY, ActionMap.MAP, ActionMap.OPTIONS};
  /**
   * (1.2.10) Android's numbered gamepad buttons (KEYCODE_BUTTON_1 .. KEYCODE_BUTTON_16). A simple USB pad (a PS2-style
   * pad on an adapter, " USB Gamepad " 0810:0001 of a player's report, 10.12.2026: "keys: none") sends only these, no A,
   * B, X or Y: the default layout knows none of them, so in the game's menus (the default there) its mapped keys did
   * nothing, and no key confirmed Yes/No at the typewriter or the pick-up of pesetas and ammo. Such a key keeps its
   * mapped button in the menus (menuKeyAction); a controller with A and B keeps the default there as ever.
   */
  static final int KEYCODE_BUTTON_1 = 188, KEYCODE_BUTTON_16 = 203;

  /** (1.2.10) One of Android's numbered gamepad buttons (see KEYCODE_BUTTON_1). */
  static boolean numberedButton(int keyCode) {
    return keyCode >= KEYCODE_BUTTON_1 && keyCode <= KEYCODE_BUTTON_16;
  }

  /** The controller's mapping; null or the default: the layout above. */
  public void setControllerMap(ActionMap map) {
    controllerMap = map == null || map.isDefault() ? null : map;
  }

  public ActionMap controllerMap() {
    return controllerMap == null ? ActionMap.defaults(ActionMap.KIND_CONTROLLER) : controllerMap;
  }

  /** Whether the controller has a mapping of its own. */
  public boolean ownControllerMap() { return controllerMap != null; }

  /** The keyboard's mapping (null: the default). */
  public void setKeyboardMap(ActionMap map) {
    keyboardMap = map == null ? ActionMap.defaults(ActionMap.KIND_KEYBOARD) : map;
  }

  public ActionMap keyboardMap() { return keyboardMap; }

  /** The game shows a menu (the core's menu bit): the devices' defaults, not their mappings. */
  public void setMenu(boolean on) {
    if (on != menu) {
      // only when a key is held at the switch (the next pad() compares the buttons with the last ones)
      boolean held = false;
      for (Device d : devices.values())
        held |= !d.held.isEmpty() || d.buttons != 0 || d.trigL || d.trigR || d.l2Key || d.r2Key;
      menuChanged = held;
    }
    menu = on;
  }

  public boolean menu() { return menu; }

  /**
   * (1.2.5) The quick-time prompt the game shows now (CoreBridge.qtePrompt: its GameCube buttons, 0 none; see qte). The
   * keys held as it comes up keep their mapped meaning until let go (a run key held is no press of the prompt).
   */
  public void setQtePrompt(int buttons) {
    struggle = (buttons & QTE_STRUGGLE) != 0;
    buttons &= QTE_BUTTONS;
    if (buttons == qte) return;
    for (Device d : devices.values()) {
      d.qteOld.clear();
      if (buttons == 0) continue;
      d.qteOld.addAll(d.held);
      if (d.trigL || d.l2Key) d.qteOld.add(KEYCODE_BUTTON_L2);
      if (d.trigR || d.r2Key) d.qteOld.add(KEYCODE_BUTTON_R2);
    }
    qte = buttons;
  }

  public int qtePrompt() { return qte; }

  /** (1.3.10) The prompt as setQtePrompt got it: its buttons and QTE_STRUGGLE. */
  public int qtePromptBits() { return qte | (struggle ? QTE_STRUGGLE : 0); }

  /** (1.2.5) The GameCube button a controller key (its label) gives in the default layout alone, 0 for none (SELECT, L1, L3, R3, the D-pad). */
  static int defaultButton(int label) {
    int a = CONTROLLER_DEFAULT.singleOn(label);
    return a < 0 ? 0 : ActionMap.OUT[a];
  }

  /**
   * The buttons of `d`'s held keys through mapping `m` (aim or the knife latched as given), with the quick-time prompt's
   * rule (1.2.5, qte): a controller key whose default button the prompt shows gives that button alone, unless it was
   * held when the prompt came up.
   */
  private int mappedButtons(Device d, ActionMap m, boolean aimLatched, boolean knifeLatched) {
    final ActionMap.Held all = mappedHeld(d);
    if (qte == 0 || d.keyboard) return m.buttons(all, aimLatched, knifeLatched);
    // let go: the prompt's rule from its next press on (an iterator: Collection.removeIf needs Android 7)
    for (java.util.Iterator<Integer> i = d.qteOld.iterator(); i.hasNext(); ) if (!all.held(i.next())) i.remove();
    int shown = 0;
    final java.util.Set<Integer> taken = new java.util.HashSet<>();
    java.util.List<Integer> keys = new java.util.ArrayList<>(d.held);
    if (all.held(KEYCODE_BUTTON_L2)) keys.add(KEYCODE_BUTTON_L2);
    if (all.held(KEYCODE_BUTTON_R2)) keys.add(KEYCODE_BUTTON_R2);
    for (int code : keys) {
      if (d.qteOld.contains(code)) continue;
      int b = defaultButton(code) & qte;
      if (b == 0) continue;
      shown |= b;
      taken.add(code);
    }
    if (taken.isEmpty()) return m.buttons(all, aimLatched, knifeLatched);
    return m.buttons(code -> !taken.contains(code) && all.held(code), aimLatched, knifeLatched) | shown;
  }

  /** The mapping a key of `keyboard` (or the controller) goes through now; null: the layout above. */
  private ActionMap mapping(boolean keyboard) {
    if (keyboard) return menu ? KEYBOARD_DEFAULT : keyboardMap;
    return controllerMap != null && !alternate && !menu ? controllerMap : null;
  }

  /** The menu's "Latch L and R" and "Latch B" for the controller (see above). */
  public void setLatch(boolean lr, boolean b) {
    if (lr != latchLR) latchedL = latchedR = false;
    if (b != latchB) latchedB = false;
    latchLR = lr;
    latchB = b;
  }

  public boolean latchLR() { return latchLR; }

  public boolean latchB() { return latchB; }

  /** Swaps A/B and X/Y (controllers that send the codes of the other layout). */
  public void setSwapFace(boolean swap) {
    if (swap != swapFace) clear();
    swapFace = swap;
  }

  public boolean swapFace() { return swapFace; }

  /**
   * The controller sticks' dead zone and range (the menu's "Stick dead zone" and "Stick range", wish of the project
   * owner, 07.11.2026, GitHub issue #168: a left stick that stuttered while walking, the D-pad did not), in percent
   * of a stick's way. Within the dead zone a stick counts as at rest (round: a diagonal keeps its direction); from
   * there to the range its way is stretched to the whole way, beyond the range it counts as fully pushed, so a stick
   * that does not reach its edge still passes the game's thresholds for walking, running and turning (game/pad.cpp
   * PadRead after the SDK's PADClamp, which stays as it is). 0 % and 100 % (the defaults) leave the sticks exactly as
   * Android reports them. Not the touch controls' sticks (touchStick) nor the mouse.
   */
  public static final int DEAD_ZONE_MAX = 30, RANGE_MIN = 50;
  private int deadZone, range = 100;

  public void setStickShape(int deadZonePercent, int rangePercent) {
    deadZone = clampDeadZone(deadZonePercent);
    range = clampRange(rangePercent);
  }

  public int deadZone() { return deadZone; }

  public int range() { return range; }

  static int clampDeadZone(int v) { return Math.max(0, Math.min(DEAD_ZONE_MAX, v)); }

  static int clampRange(int v) { return v < RANGE_MIN || v > 100 ? 100 : v; }

  /** A stick (-1..1 each way) after the dead zone and the range in percent: {x, y}. */
  static float[] shape(float x, float y, int deadZonePercent, int rangePercent) {
    if (deadZonePercent <= 0 && rangePercent >= 100) return new float[] {x, y};
    float dead = deadZonePercent / 100f, full = rangePercent / 100f;
    float m = (float) Math.sqrt((double) x * x + (double) y * y);
    if (m <= dead) return new float[] {0f, 0f};
    float k = Math.min(1f, (m - dead) / (full - dead)) / m;
    return new float[] {x * k, y * k};
  }

  /** The alternate controls (see above) or the agreed layout. */
  public void setAlternate(boolean on) {
    if (on != alternate) clear();
    alternate = on;
  }

  public boolean alternate() { return alternate; }

  /**
   * Touch aiming (the menu's "Touch Aiming", wish of the project owner, 28.10.2026): while L or R
   * holds a weapon ready, the look zone (AIM_LOOK) or the touch C stick (AIM_C_STICK) moves the aim
   * (AIM_MOVE_STICK, the default: the move stick as on the GameCube); the other one stays the C stick.
   * Not aiming, both are the C stick as before. The touch C stick aims as the control stick does; the
   * look zone by swipes (user report, 29.10.2026: as in mobile shooters, the aim follows the finger and
   * stops when it stops): its movement goes to the core as angles (takeAimSwipe, CoreBridge.aimTurn).
   */
  static final int AIM_MOVE_STICK = 0, AIM_LOOK = 1, AIM_C_STICK = 2;
  /** The swipe's turn: radians per share of the screen's shorter side (a swipe across it turns about 90 degrees). */
  static final float SWIPE_RADIANS = 1.6f;
  private int touchAim = AIM_MOVE_STICK;
  private boolean touchAiming;          // at the last pad(): L or R held with touch aiming
  private float swipeX, swipeY;         // the look zone's swipe since takeAimSwipe (shares, y down)

  public void setTouchAim(int mode) {
    touchAim = mode == AIM_LOOK || mode == AIM_C_STICK ? mode : AIM_MOVE_STICK;
  }

  public int touchAim() { return touchAim; }

  /**
   * "Controller aim with" (1.1.5, wish of the project owner, 26.11.2026; the menu's AIMING): the stick a controller
   * aims with while L or R holds a weapon ready. CONTROLLER_AIM_LEFT, the default: the left stick as on the GameCube;
   * CONTROLLER_AIM_RIGHT: the right stick, as the alternate controls do (the left stick's up and down then zooms the
   * scope and the binoculars, pad). The alternate controls aim with the right stick either way.
   */
  public static final int CONTROLLER_AIM_LEFT = 0, CONTROLLER_AIM_RIGHT = 1;
  private int controllerAim = CONTROLLER_AIM_LEFT;

  public void setControllerAim(int mode) {
    controllerAim = mode == CONTROLLER_AIM_RIGHT ? CONTROLLER_AIM_RIGHT : CONTROLLER_AIM_LEFT;
  }

  public int controllerAim() { return controllerAim; }

  /**
   * "Move and aim" (1.1.5, wish of the project owner, 26.11.2026; the menu's "Stick options", off by default): while L
   * or R holds a weapon ready, the left stick (a controller's, the touch move stick, the keyboard's move keys) walks
   * Leon (CoreBridge.moveAim, the core's runtime/move_aim.cpp) and no longer aims; the aim is the other stick's alone
   * (the right stick, the touch area or the touch C stick, the mouse). It works only where neither aims with the left
   * stick: touch aiming not by the move stick and a controller aiming with the right stick (moveAimAvailable). 1.1.6
   * (the project owner): the switch can always be turned on; it then puts the aiming there itself (moveAimTouch,
   * CONTROLLER_AIM_RIGHT; CoreActivity keeps the choices before and gives them back when it goes off) and the menu
   * locks both "aim with" choices while it is on.
   */
  private boolean moveAim;
  private float moveX, moveY;  // at the last pad(): the left stick for the core, x right, y forward (0, 0: none)

  public void setMoveAim(boolean on) { moveAim = on; }

  public boolean moveAimOption() { return moveAim; }

  /** Whether "Move and aim" can work with these choices of touch aiming and controller aiming (the menu's switch). */
  public static boolean moveAimAvailable(int touchAim, int controllerAim) {
    return touchAim != AIM_MOVE_STICK && controllerAim == CONTROLLER_AIM_RIGHT;
  }

  /** 1.1.6: the touch aiming while "Move and aim" is on: the touch area for the move stick, else as chosen. */
  public static int moveAimTouch(int touchAim) {
    return touchAim == AIM_MOVE_STICK ? AIM_LOOK : touchAim;
  }

  /** "Move and aim" is on and works with the aiming chosen. */
  public boolean moveAimActive() { return moveAim && moveAimAvailable(touchAim, controllerAim); }

  /**
   * "Aim curve" (1.2.4, the project owner's choice from a player's suggestions, GitHub issue 417; the menu's "Stick
   * options", off by default): while L or R holds a weapon or the knife ready, the stick that aims (a controller's left
   * or right stick, the touch move stick, the touch C stick) answers on a curve (aimCurve): a small push turns the aim
   * slowly for fine aiming, the full push as fast as before. Off, the sticks go to the game exactly as before. The
   * mouse, the look zone's swipes and the gyro turn the aim by angles (CoreBridge.aimTurn) and are not touched; nor
   * walking ("Move and aim" walks by the left stick apart), the C stick (the scope's zoom), the D-pad and the menus.
   */
  private boolean aimCurve;

  public void setAimCurve(boolean on) { aimCurve = on; }

  public boolean aimCurve() { return aimCurve; }

  /**
   * The game's main stick after the SDK's PADClamp (src/lib/Padclamp.c ClampStick, the left stick's region): 15 off each
   * axis, then the octagon with 72 straight and its corner edge at 40 (xy), which gives 56.6 diagonally.
   */
  static final float CLAMP_DEAD = 15f, CLAMP_MAX = 72f, CLAMP_XY = 40f;
  /** The aim curve's power: past the dead zone the turn grows with the push squared (half way: a quarter as fast). */
  static final float AIM_CURVE_POWER = 2f;

  /**
   * The main stick `x`, `y` (-1..1 each, y down, as pad() sends it times MAIN_RAW) on the aim curve: {x, y}. On the
   * game's own scale: the push past PADClamp's dead zone (each axis 15 off) as a share u of the way to the octagon's
   * edge in its direction; that way becomes edge * u^AIM_CURVE_POWER, at least 1 (the game's slowest turn, as a stick
   * just past the dead zone gives it now), in the same direction. A stick inside the dead zone, and one at the edge or
   * past it (the full push, the keyboard's keys), stays as it is.
   */
  static float[] aimCurve(float x, float y) {
    // the raw values as pad() rounds them for the core, the way past the dead zone as PADClamp takes it (whole steps)
    float ax = Math.max(0f, Math.round(Math.abs(x) * MAIN_RAW) - CLAMP_DEAD);
    float ay = Math.max(0f, Math.round(Math.abs(y) * MAIN_RAW) - CLAMP_DEAD);
    float length = (float) Math.sqrt((double) ax * ax + (double) ay * ay);
    if (!(length > 0f)) return new float[] {x, y};
    // the octagon's edge in this direction: CLAMP_XY * major + (CLAMP_MAX - CLAMP_XY) * minor = CLAMP_XY * CLAMP_MAX
    float major = Math.max(ax, ay) / length, minor = Math.min(ax, ay) / length;
    float edge = CLAMP_XY * CLAMP_MAX / (CLAMP_XY * major + (CLAMP_MAX - CLAMP_XY) * minor);
    if (length >= edge) return new float[] {x, y};
    float curved = Math.max(1f, edge * (float) Math.pow(length / edge, AIM_CURVE_POWER));
    float k = curved / length;
    return new float[] {Math.signum(x) * (ax > 0f ? ax * k + CLAMP_DEAD : Math.abs(x) * MAIN_RAW) / MAIN_RAW,
        Math.signum(y) * (ay > 0f ? ay * k + CLAMP_DEAD : Math.abs(y) * MAIN_RAW) / MAIN_RAW};
  }

  /** The left stick for the core at the last pad() (CoreBridge.moveAim): x right, y forward; 0, 0 when it does not move
   *  Leon (no weapon ready, the option off or not available). */
  public float[] moveStick() { return new float[] {moveX, moveY}; }

  /**
   * The look zone's finger moved by dx/dy (shares of the shorter side, y down): true when it aims by
   * the swipe (AIM_LOOK while L or R is held, as the last pad() found), then it does not look.
   */
  public boolean touchSwipe(float dx, float dy) {
    if (touchAim != AIM_LOOK || !touchAiming) return false;
    swipeX += dx;
    swipeY += dy;
    return true;
  }

  /**
   * "Turn Leon with mouse / look area" (1.0, a player's wish the project owner took, 16.11.2026; off by default): the
   * mouse's and the look zone's movement sideways turns Leon himself (CoreBridge.bodyTurn; the core turns him while he
   * stands, walks or runs and drops it while he aims, climbs, in an event ...), as the PC version's mouse turning mods;
   * his tank controls stay. Up and down stays the camera's C stick; aiming stays as it is (the aim turns by the same
   * movement there, CoreBridge.aimTurn and the touch aiming above). Since 1.2.2 (a player's wish with an Xbox
   * controller, the project owner's "Ja, in 1.2.2") a controller's right stick sideways turns Leon too while no weapon is
   * ready (stickTurnRate: CoreActivity turns him by it every vsync, the stick being held, not moved); its up and down
   * stays the camera's. While a weapon is ready (aiming with the right stick, the alternate controls, "Move and aim") and
   * in the game's menus the sticks stay as they were.
   */
  private boolean bodyTurn;
  private float turnX;  // the look zone's movement sideways since takeBodyTurn (shares, right positive)
  // (1.2.2) Leon's turn by a controller's right stick: radians a second (left positive) at the last pad(); full
  // deflection turns STICK_TURN_RADIANS a second (times the menu's "Turn speed", CoreActivity)
  private volatile float stickTurn;
  public static final float STICK_TURN_RADIANS = 3.0f;

  public void setBodyTurn(boolean on) {
    bodyTurn = on;
    turnX = 0;
    stickTurn = 0;
  }

  /**
   * Photo mode is on (PhotoMode; 1.3.5, the project owner's test of 15.12.2026: the right stick no longer turned its
   * camera sideways, since 1.2.2 "Turn Leon" took the stick's x for Leon). Its free camera gets the sticks, L and R as
   * the controller has them: no turn of Leon by the right stick, no aiming of "Move and aim", "Controller aim with" or
   * the alternate controls, no latching of L, R or B (the latches keep their state for the game after it).
   */
  private boolean photo;
  public void setPhotoMode(boolean on) { photo = on; }

  /** A controller's right stick held sideways as Leon's turn, radians a second (left positive); 0: none. Any thread. */
  public float stickTurnRate() { return stickTurn; }

  public boolean bodyTurn() { return bodyTurn; }

  /** The look zone's finger moved sideways by dx (shares of the shorter side): Leon's turn, with the option. */
  public void touchTurn(float dx) {
    if (bodyTurn) turnX += dx;
  }

  /** The look zone's movement sideways since the last call as Leon's turn (radians, left positive); 0: none. */
  public float takeBodyTurn() {
    float yaw = -turnX * SWIPE_RADIANS;
    turnX = 0;
    return yaw;
  }

  /** The swipe since the last call as the core's yaw and pitch (radians, left and up positive); null: none. */
  public float[] takeAimSwipe() {
    if (swipeX == 0 && swipeY == 0) return null;
    float[] turn = {-swipeX * SWIPE_RADIANS, -swipeY * SWIPE_RADIANS};
    swipeX = swipeY = 0;
    return turn;
  }

  /**
   * The GameCube button of an Android key, 0 for none (the triggers: L2 and
   * R2, with the alternate controls L1 and L2, the one they drive).
   */
  public int gcButton(int keyCode) {
    ActionMap m = mapping(false);
    if (m != null) return m.buttons(code -> code == faceLabel(keyCode)) | dpad(keyCode);
    // (1.2.10) a game menu: a key that keeps its mapped button there (menuKeyAction; the log said "GC -" for it)
    final int kept = menuKeyAction(false, faceLabel(keyCode));
    return layoutButton(keyCode) | (kept >= 0 ? ActionMap.OUT[kept] : 0);
  }

  /** The GameCube button of a key of a keyboard now (alone; for the log). */
  public int keyboardButton(int keyCode) {
    return mapping(true).buttons(code -> code == keyCode) | ActionMap.fixedKeyboardButton(keyCode);
  }

  /** The GameCube button of a key in the layout above (no mapping). */
  private int layoutButton(int keyCode) {
    int label = keyCode;
    if (swapFace) {
      switch (keyCode) {
        case KEYCODE_BUTTON_A: label = KEYCODE_BUTTON_B; break;
        case KEYCODE_BUTTON_B: label = KEYCODE_BUTTON_A; break;
        case KEYCODE_BUTTON_X: label = KEYCODE_BUTTON_Y; break;
        case KEYCODE_BUTTON_Y: label = KEYCODE_BUTTON_X; break;
        default: break;
      }
    }
    switch (label) {
      case KEYCODE_BUTTON_A: return GC_A;
      case KEYCODE_BUTTON_B: return GC_B;
      case KEYCODE_BUTTON_X: return GC_X;
      case KEYCODE_BUTTON_Y: return alternate ? GC_Z : GC_Y;
      case KEYCODE_BUTTON_L1: return alternate ? GC_L : 0;
      case KEYCODE_BUTTON_R1: return alternate ? GC_Y : GC_Z;
      case KEYCODE_BUTTON_L2: return alternate ? GC_R : GC_L;
      case KEYCODE_BUTTON_R2: return alternate ? GC_A : GC_R;
      case KEYCODE_BUTTON_START: return GC_START;
      case KEYCODE_DPAD_UP: return GC_UP;
      case KEYCODE_DPAD_DOWN: return GC_DOWN;
      case KEYCODE_DPAD_LEFT: return GC_LEFT;
      case KEYCODE_DPAD_RIGHT: return GC_RIGHT;
      default: return 0;
    }
  }

  /** What a key does for the app (menu, graphics capture), APP_NONE for the rest. */
  public static int appFunction(int keyCode) {
    switch (keyCode) {
      case KEYCODE_BUTTON_SELECT: return APP_MENU;
      case KEYCODE_BUTTON_THUMBR: return APP_GX_DUMP;
      default: return APP_NONE;
    }
  }

  /**
   * (1.2.2) Whether `keyCode` of `device` (a controller's id; the keyboard and the mouse: any, they are one) is the second
   * key of a combination of its mapping whose first key is held now or whose hold is latched (ActionMap.secondOfHeld):
   * CoreActivity then gives it to the game, not to the app function the same key has alone.
   */
  public boolean combinationSecond(int device, int keyCode, boolean keyboard) {
    ActionMap m = mapping(keyboard);
    if (m == null) return false;
    Device d = devices.get(keyboard ? KEYBOARD : device);
    if (d == null) return false;
    return m.secondOfHeld(keyboard ? keyCode : faceLabel(keyCode), mappedHeld(d), latchLR && latchedR,
        latchLR && latchedL);
  }

  /** What a key of a controller or of a keyboard does for the app now (its mapping's menu key; R3 without a function). */
  public int appFunctionOf(int keyCode, boolean keyboard) {
    ActionMap m = mapping(keyboard);
    if (m == null) {
      // (1.2.8) a game menu: a menu opener's mapped key (R3 on the map, say) gives its button, not the graphics capture
      if (!keyboard && menuKeyAction(false, faceLabel(keyCode)) >= 0) return APP_NONE;
      // (1.2.5) a game menu with the controller's own mapping: its "App menu" key opens the app's menu there too, unless
      // the default gives that key a button of the game (A confirms and B goes back there as ever)
      if (!keyboard && menu && !alternate && controllerMap != null
          && controllerMap.singleOn(keyCode) == ActionMap.APP_MENU && layoutButton(keyCode) == 0) {
        return APP_MENU;
      }
      return appFunction(keyCode);
    }
    // (1.2.5) a quick-time prompt: a key that shows one of its buttons is the game's (never the app's menu or a weapon
    // switch the mapping gave it)
    if (!keyboard && qte != 0 && (defaultButton(keyCode) & qte) != 0) return APP_NONE;
    int single = m.singleOn(keyCode);
    if (single == ActionMap.APP_MENU) return APP_MENU;
    if (single == ActionMap.NEXT_WEAPON) return APP_NEXT_WEAPON;
    if (single == ActionMap.PREV_WEAPON) return APP_PREV_WEAPON;
    if (single == ActionMap.MINIMAP) return APP_MINIMAP;
    if (single == ActionMap.NEXT_GRENADE) return APP_NEXT_GRENADE;
    if (single == ActionMap.PREV_GRENADE) return APP_PREV_GRENADE;
    if (single == ActionMap.RECORDING_MODE) return APP_RECORDING_MODE;
    return !keyboard && keyCode == KEYCODE_BUTTON_THUMBR && !m.uses(keyCode) ? APP_GX_DUMP : APP_NONE;
  }

  /** The D-pad's GameCube button of a D-pad key (or a keyboard's arrow), 0 for others. */
  static int dpad(int keyCode) {
    switch (keyCode) {
      case KEYCODE_DPAD_UP: return GC_UP;
      case KEYCODE_DPAD_DOWN: return GC_DOWN;
      case KEYCODE_DPAD_LEFT: return GC_LEFT;
      case KEYCODE_DPAD_RIGHT: return GC_RIGHT;
      default: return 0;
    }
  }

  /**
   * Keys the game controller takes without a function (L1 but with the
   * alternate controls, L3): consumed so Android does not act on them.
   */
  public static boolean unused(int keyCode) {
    return keyCode == KEYCODE_BUTTON_L1 || keyCode == KEYCODE_BUTTON_THUMBL;
  }

  private Device device(int id) {
    Device d = devices.get(id);
    if (d == null) {
      d = new Device();
      devices.put(id, d);
    }
    return d;
  }

  /** A key of `device` went down or up; false when it is no game button. */
  public boolean key(int device, int keyCode, boolean down) {
    Device d = device(device);
    int label = faceLabel(keyCode);
    if (down) d.held.add(label); else d.held.remove(label);
    ActionMap own = mapping(false);
    if (own != null && (own.uses(label) || dpad(label) != 0) || menuKeyAction(false, label) >= 0) {
      // the layout above keeps its own record too (for the game's menus and the alternate controls)
      keyLayout(d, keyCode, down);
      return true;
    }
    return keyLayout(d, keyCode, down);
  }

  /**
   * In a game menu, the action of the own mapping a key keeps there, where the device's default has no use for that key:
   * (1.2.8) a menu opener's (MENU_OPENERS) key (a controller's label, a key of the keyboard or a mouse button); (1.2.10)
   * a numbered button of a controller (numberedButton): any single action with a button of the game (A confirms, B goes
   * back). -1 otherwise (no menu, no own mapping, the alternate controls, a key the default uses: its default meaning
   * stays, as in every menu).
   */
  private int menuKeyAction(boolean keyboard, int code) {
    if (!menu) return -1;
    ActionMap own = keyboard ? keyboardMap : alternate ? null : controllerMap;
    ActionMap def = keyboard ? KEYBOARD_DEFAULT : CONTROLLER_DEFAULT;
    if (own == null || own == def || def.uses(code)
        || (keyboard ? ActionMap.fixedKeyboardButton(code) : dpad(code)) != 0) {
      return -1;
    }
    if (!keyboard && numberedButton(code)) {
      int a = own.singleOn(code);
      return a >= 0 && ActionMap.OUT[a] != 0 ? a : -1;
    }
    for (int a : MENU_OPENERS) {
      int[] k = own.keys(a);
      if (k.length == 1 && k[0] == code) return a;
    }
    return -1;
  }

  /** The buttons the keys `d` holds keep in a game menu (menuKeyAction). */
  private int menuButtons(Device d) {
    if (!menu) return 0;
    int out = 0;
    for (int code : d.held) {
      int a = menuKeyAction(d.keyboard, code);
      if (a >= 0) out |= ActionMap.OUT[a];
    }
    return out;
  }

  /**
   * The keyboards and the mouse: one device for the game (KEYBOARD), so a combination may take a key and a
   * mouse button (right button + R reloads).
   */
  static final int KEYBOARD = -3;

  /**
   * A key of a keyboard or a mouse button (ActionMap.MOUSE_*); true when the game takes it (its mapping,
   * the default for the menus, the fixed keys). `device`: Android's, for the log only.
   */
  public boolean keyboardKey(int device, int keyCode, boolean down) {
    Device d = device(KEYBOARD);
    d.keyboard = true;
    if (down) d.held.add(keyCode); else d.held.remove(keyCode);
    return keyboardMap.uses(keyCode) || KEYBOARD_DEFAULT.uses(keyCode) || ActionMap.fixedKeyboardButton(keyCode) != 0;
  }

  /**
   * The mouse moving (captured, CoreActivity): the C stick of the keyboard and mouse, -1..1 with y down
   * (the camera; while aiming the core turns the aim by the movement instead, CoreBridge.aimTurn); 0, 0:
   * the mouse rests.
   */
  public void mouseLook(float x, float y) {
    Device d = device(KEYBOARD);
    d.keyboard = true;
    d.rx = zoomView ? 0 : clamp(x, -1, 1);
    d.ry = zoomView ? 0 : clamp(y, -1, 1);
  }

  // ---- the mouse wheel and the scope (0.99.12, wish of the project owner, 12.11.2026) ----
  private boolean zoomView;  // setZoomView
  private float wheelRest;   // a fine wheel's part of a notch

  /**
   * The scope or the binoculars are up (the core's rumble word, bit 6): their C stick zooms, so the mouse's
   * movement keeps off it (mouseLook; moving it up and down zoomed them, the wheel zooms now). The aim still turns
   * by it (CoreBridge.aimTurn); the controllers' and the touch controls' C stick stay as they are.
   */
  public void setZoomView(boolean on) {
    zoomView = on;
    Device d = on ? devices.get(KEYBOARD) : null;
    if (d != null) d.rx = d.ry = 0;
  }

  public boolean zoomView() { return zoomView; }

  /**
   * The captured mouse's movement as the aim's turn (CoreBridge.aimTurn: yaw positive left, pitch positive up), `k`
   * radians a count (sensitivity included). "Invert vertical" (the menu's switch of aiming, the game's own option)
   * turns up and down round for the mouse as well (decision of the project owner, 12.11.2026: "Vertikal umkehren soll
   * auch für die Maus gelten"): aiming, the scope and the binoculars alike; the camera (mouseLook) stays as it is.
   */
  public static float[] mouseAim(float dx, float dy, float k, boolean invertVertical) {
    return new float[] {-dx * k, (invertVertical ? dy : -dy) * k};
  }

  /**
   * The captured mouse moved by dx, dy counts: the aim's turn (mouseAim, `aimK` radians a count), the camera's C stick
   * (mouseLook, `lookK` a count) and, with "Turn Leon with mouse / look area", Leon's turn: the movement sideways as
   * the aim's yaw, the camera then only up and down. {aim's yaw, aim's pitch, Leon's yaw (0 without the option)}.
   */
  public float[] mouseMoved(float dx, float dy, float aimK, float lookK, boolean invertVertical) {
    return mouseMoved(dx, dy, dx, dy, aimK, lookK, invertVertical, 1f);
  }

  /**
   * As above, the camera from `lookX`, `lookY` (the counts per a usual mouse report, MouseLookRate, 1.1.3: the camera
   * no longer slower with a mouse that reports more often) and Leon's turn times `turnScale` (the menu's "Turn speed"
   * beside "Turn Leon with mouse / look area", 1.1.3; 1 as before).
   */
  public float[] mouseMoved(float dx, float dy, float lookX, float lookY, float aimK, float lookK,
      boolean invertVertical, float turnScale) {
    float[] aim = mouseAim(dx, dy, aimK, invertVertical);
    mouseLook(bodyTurn ? 0 : lookX * lookK, lookY * lookK);
    return new float[] {aim[0], aim[1], bodyTurn ? aim[0] * turnScale : 0};
  }

  /**
   * A turn of the mouse wheel (Android's AXIS_VSCROLL, up positive): the whole notches it completes, for the core
   * (CoreBridge.zoom). A fine wheel's parts of a notch add up; turned the other way, the part left goes.
   */
  public int wheel(float v) {
    if (Float.isNaN(v) || Float.isInfinite(v) || v == 0) return 0;
    if (wheelRest * v < 0) wheelRest = 0;
    wheelRest += v;
    // towards 0, ten tenths a whole notch too (0.1 added ten times is 0.99999994)
    int notches = (int) (wheelRest + (wheelRest > 0 ? 1e-3f : -1e-3f));
    wheelRest -= notches;
    return notches;
  }

  /** A key as its label: with "swap A/B and X/Y" the controller's A sends B's code and so on. */
  public int faceLabel(int keyCode) {
    if (!swapFace) return keyCode;
    switch (keyCode) {
      case KEYCODE_BUTTON_A: return KEYCODE_BUTTON_B;
      case KEYCODE_BUTTON_B: return KEYCODE_BUTTON_A;
      case KEYCODE_BUTTON_X: return KEYCODE_BUTTON_Y;
      case KEYCODE_BUTTON_Y: return KEYCODE_BUTTON_X;
      default: return keyCode;
    }
  }

  /** The layout above: what a key does without a mapping. */
  private boolean keyLayout(Device d, int keyCode, boolean down) {
    if (keyCode == KEYCODE_BUTTON_L1) {
      d.l1Key = down;
      return alternate;
    }
    if (keyCode == KEYCODE_BUTTON_L2) {
      d.l2Key = down;
      return true;
    }
    if (keyCode == KEYCODE_BUTTON_R2) {
      d.r2Key = down;
      return true;
    }
    int bit = layoutButton(keyCode);
    if (bit == 0) return false;
    d.buttons = down ? d.buttons | bit : d.buttons & ~bit;
    return true;
  }

  /**
   * The axes of `device`: sticks -1..1 (y down, as Android reports it),
   * triggers 0..1, hat -1..1; 0 for axes the device does not have.
   */
  public void motion(int device, float lx, float ly, float rx, float ry, float lt, float rt,
      float hatX, float hatY) {
    Device d = device(device);
    // the menu's dead zone and range (setStickShape), each stick on its own
    float[] left = shape(clamp(lx, -1, 1), clamp(ly, -1, 1), deadZone, range);
    float[] right = shape(clamp(rx, -1, 1), clamp(ry, -1, 1), deadZone, range);
    d.lx = left[0];
    d.ly = left[1];
    d.rx = right[0];
    d.ry = right[1];
    d.lt = clamp(lt, 0, 1);
    d.rt = clamp(rt, 0, 1);
    d.hats = (hatY < -0.5f ? GC_UP : 0) | (hatY > 0.5f ? GC_DOWN : 0)
        | (hatX < -0.5f ? GC_LEFT : 0) | (hatX > 0.5f ? GC_RIGHT : 0);
  }

  /**
   * The touch controls' move stick walks after a short push (the project owner, 10.11.2026: "Leon only walks when
   * the stick is almost at the ring"). As it was, its way (RetroTouch: 0 .. 1 of the ring's radius) went straight
   * to the pad (times MAIN_RAW, 101): the SDK's PADClamp takes 15 off (0 below 15 % of the way) and the game walks
   * and turns only past 30 after it (game/pad.cpp STICK_ON, the JOY_S* bits), at 45 % of the way; with the
   * knob under the thumb that felt like the ring. Now the way past TOUCH_DEAD starts just past PADClamp's dead zone
   * and reaches the walking threshold at TOUCH_WALK (a quarter of the way), then rises on to the full stick at the
   * ring (PADClamp's top, 72, at 80 % instead of 86 %). Not while L or R is held: the move stick aims then (pl_wep:
   * the turn follows the stick's value) and keeps its old, finer way. The C stick and the controllers stay as they are.
   */
  static final float TOUCH_DEAD = 0.08f, TOUCH_WALK = 0.22f;
  /** The pad's values (of MAIN_RAW) where PADClamp starts (15) and where the game walks (30 past it, with 2 to spare). */
  static final float CLAMP_START = 15f / MAIN_RAW, WALK_START = 47f / MAIN_RAW;

  /** The touch move stick's way `x`, `y` (-1..1 each, up to 1 long) on the curve above: {x, y}. */
  public static float[] touchWalk(float x, float y) {
    float m = (float) Math.sqrt((double) x * x + (double) y * y);
    if (m <= TOUCH_DEAD) return new float[] {0f, 0f};
    float out = m <= TOUCH_WALK
        ? CLAMP_START + (m - TOUCH_DEAD) / (TOUCH_WALK - TOUCH_DEAD) * (WALK_START - CLAMP_START)
        : WALK_START + (Math.min(m, 1f) - TOUCH_WALK) / (1f - TOUCH_WALK) * (1f - WALK_START);
    float k = out / m;
    return new float[] {x * k, y * k};
  }

  /** The touch controls' device (CoreTouch): no Android device has this id. */
  static final int TOUCH = Integer.MIN_VALUE;

  /** Buttons of the touch controls (GameCube bits); L and R are the triggers at their end stop. */
  public void touchButton(int bits, boolean down) {
    Device d = device(TOUCH);
    if ((bits & GC_L) != 0) d.l2Key = down;
    if ((bits & GC_R) != 0) d.r2Key = down;
    bits &= ~(GC_L | GC_R);
    d.buttons = down ? d.buttons | bits : d.buttons & ~bits;
  }

  /** The touch controls hold one of the GameCube buttons `bits` (L and R: at their end stop). */
  public boolean touchHeld(int bits) {
    Device d = devices.get(TOUCH);
    if (d == null) return false;
    return (d.buttons & bits) != 0 || ((bits & GC_L) != 0 && d.l2Key) || ((bits & GC_R) != 0 && d.r2Key);
  }

  /** A stick of the touch controls (the C stick or the control stick), -1..1 with y down. */
  public void touchStick(boolean cStick, float x, float y) {
    Device d = device(TOUCH);
    if (cStick) {
      d.rx = clamp(x, -1, 1);
      d.ry = clamp(y, -1, 1);
    } else {
      d.lx = clamp(x, -1, 1);
      d.ly = clamp(y, -1, 1);
    }
  }

  /**
   * The touch controls' look zone and C stick control, -1..1 with y down: the C stick is the one that
   * tilts further; with touch aiming one of them aims while L or R is held (pad).
   */
  public void touchLook(float lookX, float lookY, float cStickX, float cStickY) {
    Device d = device(TOUCH);
    d.lookX = clamp(lookX, -1, 1);
    d.lookY = clamp(lookY, -1, 1);
    d.cStickX = clamp(cStickX, -1, 1);
    d.cStickY = clamp(cStickY, -1, 1);
    boolean look = d.lookX * d.lookX + d.lookY * d.lookY > d.cStickX * d.cStickX + d.cStickY * d.cStickY;
    d.rx = look ? d.lookX : d.cStickX;
    d.ry = look ? d.lookY : d.cStickY;
  }

  /** The touch controls hold nothing any more. */
  public void touchClear() { devices.remove(TOUCH); }

  /** A device went away: its keys count as released. */
  public void remove(int device) { devices.remove(device); }

  /** Everything released (the app lost the focus, the layout changed), the latched buttons too. */
  public void clear() {
    devices.clear();
    latchedL = latchedR = latchedB = false;
    pressedL = pressedR = pressedB = false;
  }

  /**
   * The GameCube controller for the core: buttons, main stick x/y, C stick
   * x/y (raw, up positive), triggers L/R (0..255). Buttons of all devices
   * count; of each stick and trigger the device that moves it furthest.
   */
  public int[] pad() {
    // the controller's L, R (0..1) and B, of all its devices: with the alternate controls L1 = L
    // at its end stop and L2 = R; then latched where the menu says so
    float padL = 0, padR = 0;
    boolean padB = false;
    for (Map.Entry<Integer, Device> e : devices.entrySet()) {
      if (e.getKey() == TOUCH) continue;
      Device d = e.getValue();
      ActionMap m = mapping(d.keyboard);
      d.mapped = -1;
      if (m != null) {
        // the mapping: the held keys, the triggers past half way as L2 and R2; L, R and B through the
        // latching below, the rest in the loop after it
        d.trigL = d.lt >= (d.trigL ? LATCH_RELEASE : LATCH_PRESS);
        d.trigR = d.rt >= (d.trigR ? LATCH_RELEASE : LATCH_PRESS);
        final Device dev = d;
        int bits = mappedButtons(d, m, false, false);
        d.mapped = bits;  // (again below, after the latching)
        if ((bits & GC_L) != 0) padL = 1f;
        if ((bits & GC_R) != 0) padR = 1f;
        continue;
      }
      if (d.keyboard) continue;
      float l2 = d.l2Key ? 1f : d.lt, r2 = d.r2Key ? 1f : d.rt;
      padL = Math.max(padL, alternate ? (d.l1Key ? 1f : 0f) : l2);
      padR = Math.max(padR, alternate ? l2 : r2);
      padB |= (d.buttons & GC_B) != 0;
      // (1.2.10) a game menu: the mapped L, R and B of a numbered button (menuKeyAction) as the mapping's above
      final int kept = menuButtons(d);
      if ((kept & GC_L) != 0) padL = 1f;
      if ((kept & GC_R) != 0) padR = 1f;
      padB |= (kept & GC_B) != 0;
    }
    if (latchLR && !photo) {
      boolean downL = padL >= (pressedL ? LATCH_RELEASE : LATCH_PRESS);
      boolean downR = padR >= (pressedR ? LATCH_RELEASE : LATCH_PRESS);
      if (downL && !pressedL) latchedL = !latchedL;
      if (downR && !pressedR) latchedR = !latchedR;
      pressedL = downL;
      pressedR = downR;
      padL = latchedL ? 1f : 0f;
      padR = latchedR ? 1f : 0f;
    }
    // the mapping's buttons: a latched L or R holds its combinations (fire, reload, slash: their second key alone);
    // B through its latching below
    for (Map.Entry<Integer, Device> e : devices.entrySet()) {
      Device d = e.getValue();
      if (e.getKey() == TOUCH || d.mapped < 0) continue;
      int bits = mappedButtons(d, mapping(d.keyboard), latchLR && latchedR, latchLR && latchedL);
      for (int code : d.held) bits |= d.keyboard ? ActionMap.fixedKeyboardButton(code) : dpad(code);
      bits |= menuButtons(d);  // (1.2.8) the keyboard's map, case and options keys in a game menu
      if (!d.keyboard) bits |= d.hats;
      d.mapped = bits;
      padB |= (bits & GC_B) != 0;
    }
    if (latchB && !photo) {
      if (padB && !pressedB) latchedB = !latchedB;
      pressedB = padB;
      padB = latchedB;
    }
    // the alternate controls aim with the right stick while L1 or L2 holds a weapon ready (on any
    // device: the built-in controller may report the trigger and the sticks apart)
    boolean aiming = !photo && alternate
        && (Math.round(padL * 255f) >= TRIGGER_PRESSED || Math.round(padR * 255f) >= TRIGGER_PRESSED);
    // touch aiming: L or R held, on the touch controls or any controller
    Device touchDevice = devices.get(TOUCH);
    boolean touchAiming = !photo && touchAim != AIM_MOVE_STICK
        && (touchDevice != null && (touchDevice.l2Key || touchDevice.r2Key)
            || Math.round(padL * 255f) >= TRIGGER_PRESSED || Math.round(padR * 255f) >= TRIGGER_PRESSED);
    if (!touchAiming) swipeX = swipeY = 0;  // a swipe left over from the aim before turns nothing
    // L or R held (a weapon or the knife ready): the touch move stick keeps its plain way (touchWalk)
    // (1.3.10) not while an enemy holds the player (QTE_STRUGGLE): the sticks shake him off then, none aims or walks
    final boolean struggling = struggle && !photo && !menu;
    boolean weaponReady = !photo && !struggling && (touchDevice != null && (touchDevice.l2Key || touchDevice.r2Key)
        || Math.round(padL * 255f) >= TRIGGER_PRESSED || Math.round(padR * 255f) >= TRIGGER_PRESSED);
    this.touchAiming = touchAiming;
    // "Move and aim": with a weapon ready the left sticks walk Leon (moveX, moveY) and keep off the main stick; a
    // controller aims with its right stick ("Controller aim with: Right Stick", or the alternate controls)
    final boolean moving = weaponReady && moveAimActive();
    final boolean rightAim = weaponReady && controllerAim == CONTROLLER_AIM_RIGHT;
    final boolean rightToo = struggling && (alternate || controllerAim == CONTROLLER_AIM_RIGHT);
    // (1.2.2) "Turn Leon with mouse / look area": a controller's right stick sideways turns Leon, not the camera
    final boolean stickTurns = bodyTurn && !weaponReady && !aiming && !menu && !photo;
    float turnStick = 0;
    float mvX = 0, mvY = 0;
    int buttons = padB ? GC_B : 0;
    float lx = 0, ly = 0, rx = 0, ry = 0, lt = padL, rt = padR, fireR2 = 0;
    for (Map.Entry<Integer, Device> e : devices.entrySet()) {
      Device d = e.getValue();
      boolean touch = e.getKey() == TOUCH;
      if (!touch && d.mapped >= 0) {
        // the mapping: its buttons (L, R, B above), the keyboard's move keys or the controller's sticks
        buttons |= d.mapped & ~(GC_L | GC_R | GC_B);
        float mainX = d.lx, mainY = d.ly, cX = d.rx, cY = d.ry;
        if (d.keyboard) {
          final Device dev = d;
          float[] st = mapping(true).stick(dev.held::contains);
          mainX = st[0];
          mainY = st[1];
          cX = d.rx;  // the mouse (mouseLook)
          cY = d.ry;
          // the C stick's keys (0.99.15): they win over the mouse, also in the scope and the binoculars (they zoom)
          float[] c = mapping(true).cStick(dev.held::contains);
          if (c[0] != 0 || c[1] != 0) {
            cX = c[0];
            cY = c[1];
          }
          if (moving) {
            // the move keys walk Leon, the mouse aims (CoreBridge.aimTurn)
            if (mainX * mainX + mainY * mainY > mvX * mvX + mvY * mvY) {
              mvX = mainX;
              mvY = mainY;
            }
            mainX = mainY = 0;
          }
        } else if (rightAim) {
          // a mapped controller aiming with its right stick: as the alternate controls below
          if (moving && d.lx * d.lx + d.ly * d.ly > mvX * mvX + mvY * mvY) {
            mvX = d.lx;
            mvY = d.ly;
          }
          mainX = d.rx;
          mainY = d.ry;
          cX = 0;
          cY = d.ly;
        } else if (rightToo && d.rx * d.rx + d.ry * d.ry > mainX * mainX + mainY * mainY) {
          mainX = d.rx;  // (1.3.10) held by an enemy: the stick that aims shakes him off as well
          mainY = d.ry;
        }
        if (stickTurns && !d.keyboard) {
          if (Math.abs(cX) > Math.abs(turnStick)) turnStick = cX;
          cX = 0;
        }
        if (mainX * mainX + mainY * mainY > lx * lx + ly * ly) {
          lx = mainX;
          ly = mainY;
        }
        if (cX * cX + cY * cY > rx * rx + ry * ry) {
          rx = cX;
          ry = cY;
        }
        continue;
      }
      if (!touch && d.keyboard) continue;
      buttons |= (touch ? d.buttons : d.buttons & ~GC_B) | d.hats;
      // (1.2.8) a mapped controller's map, case and options keys in a game menu; (1.2.10) a numbered button's mapped
      // button there (L, R and B in the loop at the top: the latching, the triggers' click)
      if (!touch) buttons |= menuButtons(d) & ~(GC_L | GC_R | GC_B);
      float mainX = d.lx, mainY = d.ly, cX = d.rx, cY = d.ry;
      if (touch && !weaponReady) {
        float[] walk = touchWalk(mainX, mainY);
        mainX = walk[0];
        mainY = walk[1];
      }
      if (rightToo && !touch) {
        if (d.rx * d.rx + d.ry * d.ry > mainX * mainX + mainY * mainY) {
          mainX = d.rx;  // (1.3.10) held by an enemy: the stick that aims shakes him off as well
          mainY = d.ry;
        }
      } else if ((aiming || rightAim) && !touch) {
        if (moving && d.lx * d.lx + d.ly * d.ly > mvX * mvX + mvY * mvY) {
          mvX = d.lx;  // "Move and aim": the left stick walks Leon
          mvY = d.ly;
        }
        mainX = d.rx;
        mainY = d.ry;
        // the left stick, free while Leon stands to aim, up and down is the C stick: it zooms the rifles' scope and
        // the binoculars (cam_extra.cpp reads only the C stick's y). While a weapon is ready nothing else in the game
        // reads the C stick (the camera looks around with it only while none is, cam_qfps.cpp), so the other
        // weapons and the knife do not notice; its x stays at rest (a player's report, 16.11.2026: no zoom before)
        cX = 0;
        cY = d.ly;
      }
      if (stickTurns && !touch) {
        if (Math.abs(cX) > Math.abs(turnStick)) turnStick = cX;
        cX = 0;
      }
      if (moving && touch) {
        // "Move and aim": the move stick walks Leon; only the touch C stick aims as a stick (the touch area by swipes)
        if (d.lx * d.lx + d.ly * d.ly > mvX * mvX + mvY * mvY) {
          mvX = d.lx;
          mvY = d.ly;
        }
        if (touchAim == AIM_LOOK) {
          mainX = mainY = 0;
          cX = d.cStickX;
          cY = d.cStickY;
        } else {
          mainX = d.cStickX;
          mainY = d.cStickY;
          cX = d.lookX;
          cY = d.lookY;
        }
      } else if (touchAiming && touch && touchAim == AIM_LOOK) {
        // the look zone aims by swipes (takeAimSwipe), not as a stick; the C stick stays the C stick
        cX = d.cStickX;
        cY = d.cStickY;
      } else if (touchAiming && touch) {
        // the touch C stick aims (the move stick too: the further wins), the look zone stays the C stick
        if (d.cStickX * d.cStickX + d.cStickY * d.cStickY > mainX * mainX + mainY * mainY) {
          mainX = d.cStickX;
          mainY = d.cStickY;
        }
        cX = d.lookX;
        cY = d.lookY;
      }
      if (mainX * mainX + mainY * mainY > lx * lx + ly * ly) {
        lx = mainX;
        ly = mainY;
      }
      if (cX * cX + cY * cY > rx * rx + ry * ry) {
        rx = cX;
        ry = cY;
      }
      float l2 = d.l2Key ? 1f : d.lt, r2 = d.r2Key ? 1f : d.rt;
      if (touch) {
        lt = Math.max(lt, l2);
        rt = Math.max(rt, r2);
      } else if (alternate) {
        // (L1 = L and L2 = R above) R2 = A
        fireR2 = Math.max(fireR2, r2);
      }
    }
    // (1.2.4) "Aim curve": the stick that aims, while a weapon or the knife is ready and no menu shows
    if (aimCurve && weaponReady && !menu) {
      float[] curved = aimCurve(lx, ly);
      lx = curved[0];
      ly = curved[1];
    }
    moveX = moving ? mvX : 0;
    moveY = moving ? -mvY : 0;  // (the sticks' y is down)
    stickTurn = -turnStick * STICK_TURN_RADIANS;  // (the stick's x is right, a turn to the left positive)
    fire = alternate && fireR2 >= (fire ? FIRE_RELEASE : FIRE_PRESS);
    if (fire) buttons |= GC_A;
    // the triggers' digital L/R: only at the end stop, the game reads the analog
    // value (PadRead: any value past the dead zone counts as L/R)
    clickL = lt >= (clickL ? TRIGGER_UNCLICK : TRIGGER_CLICK);
    clickR = rt >= (clickR ? TRIGGER_UNCLICK : TRIGGER_CLICK);
    if (clickL) buttons |= GC_L;
    if (clickR) buttons |= GC_R;
    if (menuChanged) {
      carried = buttons & ~lastButtons;
      if (!menu) carried &= ~HELD_ACTIONS;
      menuChanged = false;
    }
    carried &= buttons;
    buttons &= ~carried;
    lastButtons = buttons;
    return new int[] {buttons, raw(lx, MAIN_RAW), raw(-ly, MAIN_RAW), raw(rx, C_RAW),
        raw(-ry, C_RAW), Math.round(lt * 255f), Math.round(rt * 255f)};
  }

  /** The keys a mapped device holds: its keys, the triggers past half way as L2 and R2. */
  private static ActionMap.Held mappedHeld(Device d) {
    return code -> d.held.contains(code) || code == KEYCODE_BUTTON_L2 && (d.trigL || d.l2Key)
        || code == KEYCODE_BUTTON_R2 && (d.trigR || d.r2Key);
  }

  private static int raw(float v, float range) {
    return Math.round(v * range);
  }

  private static float clamp(float v, float min, float max) {
    if (Float.isNaN(v) || Float.isInfinite(v)) return 0;
    return Math.max(min, Math.min(max, v));
  }

  /** GameCube buttons as text ("A+B"), for the overlay and the log. */
  public static String names(int bits) {
    StringBuilder s = new StringBuilder();
    String[] names = {"LEFT", "RIGHT", "DOWN", "UP", "Z", "R", "L", "", "A", "B", "X", "Y", "START"};
    for (int i = 0; i < names.length; i++) {
      if ((bits & (1 << i)) != 0 && !names[i].isEmpty()) {
        if (s.length() > 0) s.append('+');
        s.append(names[i]);
      }
    }
    return s.length() == 0 ? "-" : s.toString();
  }
}
