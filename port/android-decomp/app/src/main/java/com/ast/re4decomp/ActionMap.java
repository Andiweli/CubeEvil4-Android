package com.ast.re4decomp;

import java.util.Arrays;

/**
 * The game's actions on keys (the menu's "Button Mapping", wish of the project owner, 29.10.2026):
 * every action of the game on a key of the controller or the keyboard, and an action the GameCube
 * does with two buttons (fire: R held and A) on two keys again, the first held, the second pressed
 * (decisions of the project owner, 29.10.2026: the game's menus keep the device's default, a key an
 * other single action had moves to that one's old key). Independent of Android so the host tests can
 * check it (tests/ActionMapTests.java).
 *
 * A single action presses its GameCube button while its key is held. A combination (fire, reload,
 * slash) presses the button of the action it holds first (aim: R, knife: L) while its first key is
 * held, and its own (A, B) while the second is held too; the second key alone does only what it does
 * as a single action, if anything. While a combination's first key is held, its second key does only the
 * combination, not its single action as well (0.99.9, user report 10.11.2026: action and run swapped,
 * R2 + A and R2 + B both gave aim with A and B together, the game fired with both and never reloaded);
 * a latched L or R (the menu's "Latch L and R") counts as the first key held of the combinations that
 * hold aim or the knife. The quick turn (back and run) and the quick-time events (A+B, L+R)
 * follow from the keys of their actions. Moving (keyboard only; the controller's left stick) tilts the
 * control stick fully.
 */
public final class ActionMap {
  // the actions (their numbers are kept in the preferences: new ones come at the end; the page's order is PAGE)
  public static final int MOVE_FORWARD = 0, MOVE_BACK = 1, MOVE_LEFT = 2, MOVE_RIGHT = 3, ACTION = 4, RUN = 5,
      AIM = 6, FIRE = 7, RELOAD = 8, KNIFE = 9, SLASH = 10, ASHLEY = 11, INVENTORY = 12, MAP = 13, OPTIONS = 14,
      APP_MENU = 15,
      // the C stick on keys (0.99.15, GitHub #247: keyboard players could not zoom the scope by keys): keyboard only,
      // each tilts it fully that way; up zooms the scope and the binoculars in, down out, as on the GameCube
      C_UP = 16, C_DOWN = 17, C_LEFT = 18, C_RIGHT = 19,
      // "Quick weapon switch" (1.1.7): the case's next / previous weapon (the app's, no GameCube button; unset)
      NEXT_WEAPON = 20, PREV_WEAPON = 21,
      // (1.2.8, decisions of the project owner, 06.12.2026) the minimap on or off (the menu's "Minimap", kept), and the
      // next / previous of the grenades (the quick weapon switch's second list; with the Mine Thrower until 1.2.8): the
      // app's, unset
      MINIMAP = 22, NEXT_GRENADE = 23, PREV_GRENADE = 24,
      // (1.2.9, the project owner, 07.12.2026) the recording mode on or off (the menu's "Recording mode", off at every
      // start): the app's, unset
      RECORDING_MODE = 25, ACTIONS = 26;
  /** The actions in the order of the page: the C stick after the moves. */
  public static final int[] PAGE = {MOVE_FORWARD, MOVE_BACK, MOVE_LEFT, MOVE_RIGHT, C_UP, C_DOWN, C_LEFT, C_RIGHT,
      ACTION, RUN, AIM, FIRE, RELOAD, KNIFE, SLASH, ASHLEY, INVENTORY, MAP, MINIMAP, RECORDING_MODE, OPTIONS, APP_MENU,
      NEXT_WEAPON, PREV_WEAPON, NEXT_GRENADE, PREV_GRENADE};
  public static final int KIND_CONTROLLER = 0, KIND_KEYBOARD = 1;

  /** The GameCube button of each action (the moves: the stick; the app's menu: none). */
  static final int[] OUT = {0, 0, 0, 0, CoreInput.GC_A, CoreInput.GC_B, CoreInput.GC_R, CoreInput.GC_A,
      CoreInput.GC_B, CoreInput.GC_L, CoreInput.GC_A, CoreInput.GC_X, CoreInput.GC_Y, CoreInput.GC_Z,
      CoreInput.GC_START, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
  /** The action a combination holds with its first key; -1: a single key. */
  static final int[] HOLD = {-1, -1, -1, -1, -1, -1, -1, AIM, AIM, -1, KNIFE, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
      -1, -1, -1, -1, -1};

  // android.view.KeyEvent key codes
  static final int KEY_I = 37, KEY_J = 38, KEY_K = 39, KEY_L = 40;
  static final int KEY_A = 29, KEY_C = 31, KEY_D = 32, KEY_E = 33, KEY_F = 34, KEY_M = 41, KEY_Q = 45, KEY_R = 46,
      KEY_S = 47, KEY_W = 51, KEY_SHIFT_LEFT = 59, KEY_SPACE = 62, KEY_ENTER = 66, KEY_DEL = 67, KEY_TAB = 61,
      KEY_ESCAPE = 111, KEY_F1 = 131, KEY_NUMPAD_ENTER = 160;
  /**
   * The mouse's buttons as keys of the keyboard's mapping (step 2, 29.10.2026): codes above Android's key
   * codes (left, right, middle, back = 4, forward = 5).
   */
  public static final int MOUSE_LEFT = 0x10001, MOUSE_RIGHT = 0x10002, MOUSE_MIDDLE = 0x10003, MOUSE_BACK = 0x10004,
      MOUSE_FORWARD = 0x10005;

  /** The mouse button of Android's MotionEvent.BUTTON_* bit (primary 1, secondary 2, tertiary 4, back 8, forward 16), 0 for none. */
  public static int mouseButton(int buttonBit) {
    switch (buttonBit) {
      case 1: return MOUSE_LEFT;
      case 2: return MOUSE_RIGHT;
      case 4: return MOUSE_MIDDLE;
      case 8: return MOUSE_BACK;
      case 16: return MOUSE_FORWARD;
      default: return 0;
    }
  }

  /**
   * The keyboard's keys for the game's menus and dialogs, at all times and not to be mapped: the arrows
   * are the D-pad, Enter confirms (A), Backspace goes back (B).
   */
  static int fixedKeyboardButton(int keyCode) {
    switch (keyCode) {
      case CoreInput.KEYCODE_DPAD_UP: return CoreInput.GC_UP;
      case CoreInput.KEYCODE_DPAD_DOWN: return CoreInput.GC_DOWN;
      case CoreInput.KEYCODE_DPAD_LEFT: return CoreInput.GC_LEFT;
      case CoreInput.KEYCODE_DPAD_RIGHT: return CoreInput.GC_RIGHT;
      case KEY_ENTER:
      case KEY_NUMPAD_ENTER: return CoreInput.GC_A;
      case KEY_DEL: return CoreInput.GC_B;
      default: return 0;
    }
  }

  /** Whether `action` is on the page of `kind` (the controller moves with its left stick, its C stick is its right). */
  public static boolean available(int kind, int action) {
    return action >= 0 && action < ACTIONS && (kind == KIND_KEYBOARD || (action > MOVE_RIGHT && !cStick(action)));
  }

  /** One of the C stick's directions. */
  public static boolean cStick(int action) { return action >= C_UP && action <= C_RIGHT; }

  public static boolean combination(int action) { return HOLD[action] >= 0; }

  public final int kind;
  private final int[][] keys = new int[ACTIONS][];

  private ActionMap(int kind) {
    this.kind = kind;
    for (int a = 0; a < ACTIONS; a++) keys[a] = new int[0];
  }

  /**
   * The default of `kind`. The controller's is its layout without a mapping (CoreInput): A action, B run,
   * R2 aim, R2+A fire, R2+B reload, L2 knife, L2+A slash, X Ashley, Y inventory, R1 map, START options,
   * SELECT the app's menu. The keyboard's with the mouse: WASD move, E action, left Shift run, the right
   * mouse button aims, right + left fire, right + R reload, C knife, C + left slash, Q Ashley, Tab
   * inventory, M map, Esc options, F1 the app's menu.
   */
  public static ActionMap defaults(int kind) {
    ActionMap m = new ActionMap(kind);
    if (kind == KIND_CONTROLLER) {
      int a = CoreInput.KEYCODE_BUTTON_A, b = CoreInput.KEYCODE_BUTTON_B, l2 = CoreInput.KEYCODE_BUTTON_L2,
          r2 = CoreInput.KEYCODE_BUTTON_R2;
      m.keys[ACTION] = new int[] {a};
      m.keys[RUN] = new int[] {b};
      m.keys[AIM] = new int[] {r2};
      m.keys[FIRE] = new int[] {r2, a};
      m.keys[RELOAD] = new int[] {r2, b};
      m.keys[KNIFE] = new int[] {l2};
      m.keys[SLASH] = new int[] {l2, a};
      m.keys[ASHLEY] = new int[] {CoreInput.KEYCODE_BUTTON_X};
      m.keys[INVENTORY] = new int[] {CoreInput.KEYCODE_BUTTON_Y};
      m.keys[MAP] = new int[] {CoreInput.KEYCODE_BUTTON_R1};
      m.keys[OPTIONS] = new int[] {CoreInput.KEYCODE_BUTTON_START};
      m.keys[APP_MENU] = new int[] {CoreInput.KEYCODE_BUTTON_SELECT};
    } else {
      m.keys[MOVE_FORWARD] = new int[] {KEY_W};
      m.keys[MOVE_BACK] = new int[] {KEY_S};
      m.keys[MOVE_LEFT] = new int[] {KEY_A};
      m.keys[MOVE_RIGHT] = new int[] {KEY_D};
      m.keys[ACTION] = new int[] {KEY_E};
      m.keys[RUN] = new int[] {KEY_SHIFT_LEFT};
      m.keys[AIM] = new int[] {MOUSE_RIGHT};
      m.keys[FIRE] = new int[] {MOUSE_RIGHT, MOUSE_LEFT};
      m.keys[RELOAD] = new int[] {MOUSE_RIGHT, KEY_R};
      m.keys[KNIFE] = new int[] {KEY_C};
      m.keys[SLASH] = new int[] {KEY_C, MOUSE_LEFT};
      m.keys[ASHLEY] = new int[] {KEY_Q};
      m.keys[INVENTORY] = new int[] {KEY_TAB};
      m.keys[MAP] = new int[] {KEY_M};
      m.keys[OPTIONS] = new int[] {KEY_ESCAPE};
      m.keys[APP_MENU] = new int[] {KEY_F1};
      // the C stick (0.99.15): I K J L, a second WASD for the right hand; I zooms the scope in, K out
      m.keys[C_UP] = new int[] {KEY_I};
      m.keys[C_DOWN] = new int[] {KEY_K};
      m.keys[C_LEFT] = new int[] {KEY_J};
      m.keys[C_RIGHT] = new int[] {KEY_L};
    }
    return m;
  }

  /** The keys of `action`: one, two (held, pressed) or none. */
  public int[] keys(int action) { return keys[action].clone(); }

  public boolean isDefault() { return equals(defaults(kind)); }

  @Override public boolean equals(Object o) {
    if (!(o instanceof ActionMap)) return false;
    ActionMap m = (ActionMap) o;
    if (m.kind != kind) return false;
    for (int a = 0; a < ACTIONS; a++) if (!Arrays.equals(m.keys[a], keys[a])) return false;
    return true;
  }

  @Override public int hashCode() { return Arrays.deepHashCode(keys) * 31 + kind; }

  private ActionMap copy() {
    ActionMap m = new ActionMap(kind);
    for (int a = 0; a < ACTIONS; a++) m.keys[a] = keys[a].clone();
    return m;
  }

  /**
   * `action` on `newKeys` (one key for a single action, two different ones for a combination); null when
   * they do not fit, a key is a fixed keyboard key (or the controller's D-pad) or the action is not on this kind's page. A single
   * action's key that another single action had goes to that one's old key (they swap); so do the keys of a
   * combination that another combination had (0.99.9: fire and reload on the same two keys fired and never
   * reloaded); combinations may share single keys with the others (aim's key is fire's first).
   */
  public ActionMap assign(int action, int[] newKeys) {
    if (!available(kind, action) || newKeys == null) return null;
    int need = combination(action) ? 2 : 1;
    if (newKeys.length != need || (need == 2 && newKeys[0] == newKeys[1])) return null;
    for (int k : newKeys) {
      if (k <= 0 || (kind == KIND_KEYBOARD ? fixedKeyboardButton(k) != 0 : CoreInput.dpad(k) != 0)) return null;
    }
    ActionMap m = copy();
    int[] old = m.keys[action];
    for (int a = 0; a < ACTIONS; a++) {
      if (a == action || combination(a) != (need == 2) || m.keys[a].length != need) continue;
      boolean same = need == 1 ? m.keys[a][0] == newKeys[0]
          : m.keys[a][0] == newKeys[0] && m.keys[a][1] == newKeys[1]
              || m.keys[a][0] == newKeys[1] && m.keys[a][1] == newKeys[0];
      if (same) m.keys[a] = old.clone();
    }
    m.keys[action] = newKeys.clone();
    // (1.2.2) aim's or the knife's key moved (or the two swapped): the combinations they hold (fire and reload, slash)
    // take their first key along. Until 1.2.1 those kept the old key: Aim on L2 gave the knife R2, and then L2 held aim
    // and the knife (slash's first key) and R2 both too (fire's and reload's), until the three were mapped again by hand
    for (int h : new int[] {AIM, KNIFE}) {
      if (keys[h].length != 1 || m.keys[h].length != 1 || keys[h][0] == m.keys[h][0]) continue;
      for (int c = 0; c < ACTIONS; c++) {
        if (c == action || HOLD[c] != h || m.keys[c].length != 2 || m.keys[c][0] != keys[h][0]) continue;
        if (m.keys[c][1] == m.keys[h][0]) continue;  // (it would hold and press one key)
        m.keys[c] = new int[] {m.keys[h][0], m.keys[c][1]};
      }
    }
    return m;
  }

  /**
   * (1.2.2) Whether `keyCode` is the second key of a combination whose first key is held now (or whose hold, aim or the
   * knife, is latched): then it is that combination's, not a single action's of the app (the next weapon on R1 made
   * reload, L2+R1, impossible: R1 always switched the weapon).
   */
  public boolean secondOfHeld(int keyCode, Held h, boolean aimLatched, boolean knifeLatched) {
    for (int a = 0; a < ACTIONS; a++) {
      int[] k = keys[a];
      if (HOLD[a] < 0 || k.length != 2 || k[1] != keyCode) continue;
      boolean latched = HOLD[a] == AIM ? aimLatched : HOLD[a] == KNIFE && knifeLatched;
      if (latched || h.held(k[0])) return true;
    }
    return false;
  }

  /** The single action whose key is `keyCode` (-1: none). */
  public int singleOn(int keyCode) {
    for (int a = 0; a < ACTIONS; a++) if (!combination(a) && keys[a].length == 1 && keys[a][0] == keyCode) return a;
    return -1;
  }

  /** Whether some action uses `keyCode` (alone or in a combination). */
  public boolean uses(int keyCode) {
    for (int[] k : keys) for (int c : k) if (c == keyCode) return true;
    return false;
  }

  /** The keys held of a device. */
  public interface Held { boolean held(int keyCode); }

  /** The GameCube buttons the held keys press. */
  public int buttons(Held h) { return buttons(h, false, false); }

  /**
   * The GameCube buttons the held keys press, with R (aim) or L (the knife) latched: the combinations that hold
   * it then act on their second key alone. The second key of a combination that acts (its first key held, or
   * its hold latched) gives only the combination's button, not its single action's as well (see above).
   */
  public int buttons(Held h, boolean aimLatched, boolean knifeLatched) {
    int out = 0;
    int[] taken = new int[ACTIONS];
    int nTaken = 0;
    for (int a = 0; a < ACTIONS; a++) {
      int[] k = keys[a];
      if (HOLD[a] < 0 || k.length != 2) continue;
      boolean first = h.held(k[0]);
      boolean latched = HOLD[a] == AIM ? aimLatched : HOLD[a] == KNIFE && knifeLatched;
      if (!first && !latched) continue;
      if (first) out |= OUT[HOLD[a]];
      if (h.held(k[1])) {
        out |= OUT[a];
        taken[nTaken++] = k[1];
      }
    }
    for (int a = 0; a < ACTIONS; a++) {
      int[] k = keys[a];
      if (HOLD[a] >= 0 || k.length != 1 || !h.held(k[0])) continue;
      boolean quiet = false;
      for (int i = 0; i < nTaken; i++) quiet |= taken[i] == k[0];
      if (!quiet) out |= OUT[a];
    }
    return out;
  }

  /** The control stick of the move keys: x right, y down, -1..1 (a diagonal of length 1). */
  public float[] stick(Held h) {
    float x = (held(h, MOVE_RIGHT) ? 1 : 0) - (held(h, MOVE_LEFT) ? 1 : 0);
    float y = (held(h, MOVE_BACK) ? 1 : 0) - (held(h, MOVE_FORWARD) ? 1 : 0);
    if (x != 0 && y != 0) {
      x *= 0.70710677f;
      y *= 0.70710677f;
    }
    return new float[] {x, y};
  }

  /** The C stick of its keys (0.99.15): x right, y down, -1..1, 0 0 when none is held. */
  public float[] cStick(Held h) {
    float x = (held(h, C_RIGHT) ? 1 : 0) - (held(h, C_LEFT) ? 1 : 0);
    float y = (held(h, C_DOWN) ? 1 : 0) - (held(h, C_UP) ? 1 : 0);
    if (x != 0 && y != 0) {
      x *= 0.70710677f;
      y *= 0.70710677f;
    }
    return new float[] {x, y};
  }

  private boolean held(Held h, int action) { return keys[action].length == 1 && h.held(keys[action][0]); }

  static final String[] NAMES = {"forward", "back", "left", "right", "action", "run", "aim", "fire", "reload",
      "knife", "slash", "Ashley", "inventory", "map", "options", "app menu", "C up", "C down", "C left", "C right",
      "next weapon", "previous weapon", "minimap", "next grenade", "previous grenade", "recording mode"};

  /** For the log: "action = A, run = B, …, fire = R2+A" with the keys' names. */
  public String describe(java.util.function.IntFunction<String> keyName) {
    StringBuilder s = new StringBuilder();
    for (int a = 0; a < ACTIONS; a++) {
      if (!available(kind, a)) continue;
      s.append(s.length() == 0 ? "" : ", ").append(NAMES[a]).append(" = ");
      if (keys[a].length == 0) s.append("none");
      for (int i = 0; i < keys[a].length; i++) s.append(i == 0 ? "" : "+").append(keyName.apply(keys[a][i]));
    }
    return s.toString();
  }

  /** As kept in the preferences ("4=96;7=105+96"); null for the default. */
  public String encode() {
    if (isDefault()) return null;
    StringBuilder s = new StringBuilder();
    for (int a = 0; a < ACTIONS; a++) {
      if (!available(kind, a)) continue;
      if (s.length() > 0) s.append(';');
      s.append(a).append('=');
      for (int i = 0; i < keys[a].length; i++) s.append(i == 0 ? "" : "+").append(keys[a][i]);
    }
    return s.toString();
  }

  /** The preferences' text back; the default of `kind` when there is none or it does not fit. */
  public static ActionMap decode(int kind, String text) {
    if (text == null || text.isEmpty()) return defaults(kind);
    ActionMap m = new ActionMap(kind);
    boolean[] seen = new boolean[ACTIONS];
    try {
      for (String part : text.split(";")) {
        int eq = part.indexOf('=');
        if (eq < 0) return defaults(kind);
        int a = Integer.parseInt(part.substring(0, eq).trim());
        if (!available(kind, a)) return defaults(kind);
        seen[a] = true;  // (also when it is left without keys)
        String rest = part.substring(eq + 1).trim();
        if (rest.isEmpty()) continue;
        String[] codes = rest.split("\\+");
        int[] k = new int[codes.length];
        for (int i = 0; i < k.length; i++) k[i] = Integer.parseInt(codes[i].trim());
        if (k.length != (combination(a) ? 2 : 1)) return defaults(kind);
        m.keys[a] = k;
      }
    } catch (NumberFormatException e) {
      return defaults(kind);
    }
    // an action the text does not name (a mapping saved before the action came, 0.99.15: the C stick) takes its
    // default keys, unless the player's mapping uses them for something else
    ActionMap def = defaults(kind);
    for (int a = 0; a < ACTIONS; a++) {
      if (seen[a] || !available(kind, a)) continue;
      boolean free = true;
      for (int k : def.keys[a]) free &= !m.uses(k);
      if (free) m.keys[a] = def.keys[a].clone();
    }
    return m;
  }
}
