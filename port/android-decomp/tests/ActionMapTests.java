package com.ast.re4decomp;

import java.util.HashSet;
import java.util.Set;

/**
 * The game's actions on keys (ActionMap): the defaults of the controller and the keyboard, single actions
 * and combinations (fire only with aim held), the swap when a key is taken, the move keys as the stick,
 * the preferences' text.
 */
public final class ActionMapTests {
  static int checks;

  static void check(boolean value) {
    checks++;
    if (!value) throw new AssertionError("check " + checks);
  }

  static int press(ActionMap m, int... keys) {
    Set<Integer> held = new HashSet<>();
    for (int k : keys) held.add(k);
    return m.buttons(held::contains);
  }

  public static void main(String[] args) {
    final int A = CoreInput.KEYCODE_BUTTON_A, B = CoreInput.KEYCODE_BUTTON_B, X = CoreInput.KEYCODE_BUTTON_X,
        Y = CoreInput.KEYCODE_BUTTON_Y, L1 = CoreInput.KEYCODE_BUTTON_L1, R1 = CoreInput.KEYCODE_BUTTON_R1,
        L2 = CoreInput.KEYCODE_BUTTON_L2, R2 = CoreInput.KEYCODE_BUTTON_R2;

    // the controller's default: the layout without a mapping
    ActionMap c = ActionMap.defaults(ActionMap.KIND_CONTROLLER);
    check(c.isDefault() && c.encode() == null);
    check(press(c, A) == CoreInput.GC_A && press(c, B) == CoreInput.GC_B && press(c, X) == CoreInput.GC_X);
    check(press(c, Y) == CoreInput.GC_Y && press(c, R1) == CoreInput.GC_Z && press(c, L1) == 0);
    check(press(c, R2) == CoreInput.GC_R && press(c, L2) == CoreInput.GC_L);
    check(press(c, R2, A) == (CoreInput.GC_R | CoreInput.GC_A));  // aim and fire
    check(press(c, L2, A) == (CoreInput.GC_L | CoreInput.GC_A));  // knife and slash
    check(press(c, CoreInput.KEYCODE_BUTTON_START) == CoreInput.GC_START);
    check(press(c, CoreInput.KEYCODE_BUTTON_SELECT) == 0 && c.singleOn(CoreInput.KEYCODE_BUTTON_SELECT) == ActionMap.APP_MENU);
    check(!ActionMap.available(ActionMap.KIND_CONTROLLER, ActionMap.MOVE_FORWARD));
    check(c.assign(ActionMap.MAP, new int[] {CoreInput.KEYCODE_DPAD_LEFT}) == null);  // the D-pad stays the D-pad
    check(c.assign(ActionMap.MOVE_FORWARD, new int[] {A}) == null);

    // fire on L2 + R2 (the owner's example): R2 alone no longer fires with A, A alone stays the action
    ActionMap f = c.assign(ActionMap.FIRE, new int[] {L2, R2});
    check(f != null && !f.isDefault());
    check(press(f, L2) == (CoreInput.GC_R | CoreInput.GC_L));  // L2 holds aim (fire's first) and the knife
    check(press(f, L2, R2) == (CoreInput.GC_R | CoreInput.GC_L | CoreInput.GC_A));
    check(press(f, R2) == CoreInput.GC_R);  // aim alone, no fire
    check(press(f, A) == CoreInput.GC_A);
    // a combination needs two different keys
    check(c.assign(ActionMap.FIRE, new int[] {R2}) == null && c.assign(ActionMap.FIRE, new int[] {R2, R2}) == null);
    check(c.assign(ActionMap.AIM, new int[] {R2, A}) == null);

    // a single action on a key another single action had: they swap
    ActionMap s = c.assign(ActionMap.RUN, new int[] {L1});
    check(s.keys(ActionMap.RUN)[0] == L1 && press(s, L1) == CoreInput.GC_B && press(s, B) == 0);
    s = s.assign(ActionMap.ACTION, new int[] {L1});
    check(s.keys(ActionMap.ACTION)[0] == L1 && s.keys(ActionMap.RUN)[0] == A);
    check(press(s, A) == CoreInput.GC_B && press(s, L1) == CoreInput.GC_A);
    // combinations keep their keys (fire is still R2 + A)
    check(press(s, R2, A) == (CoreInput.GC_R | CoreInput.GC_A));
    // 0.99.9 (user report 10.11.2026): action and run swapped; aim + A fires, aim + B reloads, not both A and B
    ActionMap ab = c.assign(ActionMap.ACTION, new int[] {B});
    check(ab.keys(ActionMap.RUN)[0] == A && press(ab, A) == CoreInput.GC_B && press(ab, B) == CoreInput.GC_A);
    check(press(ab, R2, A) == (CoreInput.GC_R | CoreInput.GC_A));
    check(press(ab, R2, B) == (CoreInput.GC_R | CoreInput.GC_B));
    check(press(ab, L2, A) == (CoreInput.GC_L | CoreInput.GC_A));  // slash, no run with it
    check(press(ab, L2, B) == (CoreInput.GC_L | CoreInput.GC_A));  // B's action (A) with the knife, as before
    // fire and reload swapped (fire on R2 + B, reload goes to fire's old R2 + A)
    ActionMap fr = c.assign(ActionMap.FIRE, new int[] {R2, B});
    check(fr.keys(ActionMap.RELOAD)[0] == R2 && fr.keys(ActionMap.RELOAD)[1] == A);
    check(press(fr, R2, B) == (CoreInput.GC_R | CoreInput.GC_A) && press(fr, R2, A) == (CoreInput.GC_R | CoreInput.GC_B));
    check(press(fr, A) == CoreInput.GC_A && press(fr, B) == CoreInput.GC_B);  // alone: action and run
    check(c.assign(ActionMap.FIRE, new int[] {B, R2}).keys(ActionMap.RELOAD)[1] == A);  // the other order too
    // a latched aim: fire's and reload's second key alone (the right one with the swapped action and run)
    check(ab.buttons(code -> code == A, true, false) == CoreInput.GC_A);
    check(ab.buttons(code -> code == B, true, false) == CoreInput.GC_B);
    check(ab.buttons(code -> code == A, false, true) == CoreInput.GC_A);  // the knife latched: A slashes
    check(c.buttons(code -> code == A, true, false) == CoreInput.GC_A && c.buttons(code -> code == B, true, false) == CoreInput.GC_B);
    // the app's menu moves like any single action
    ActionMap menu = c.assign(ActionMap.APP_MENU, new int[] {CoreInput.KEYCODE_BUTTON_THUMBR});
    check(menu.singleOn(CoreInput.KEYCODE_BUTTON_THUMBR) == ActionMap.APP_MENU
        && menu.singleOn(CoreInput.KEYCODE_BUTTON_SELECT) == -1 && menu.uses(CoreInput.KEYCODE_BUTTON_THUMBR));

    // the preferences' text
    check(ActionMap.decode(ActionMap.KIND_CONTROLLER, f.encode()).equals(f));
    check(ActionMap.decode(ActionMap.KIND_CONTROLLER, s.encode()).equals(s));
    check(ActionMap.decode(ActionMap.KIND_CONTROLLER, null).isDefault());
    check(ActionMap.decode(ActionMap.KIND_CONTROLLER, "7=105").isDefault());  // fire with one key: not taken
    check(ActionMap.decode(ActionMap.KIND_CONTROLLER, "0=51").isDefault());   // a move on the controller
    check(ActionMap.decode(ActionMap.KIND_CONTROLLER, "x").isDefault());

    // the keyboard with the mouse: WASD as the stick, E acts, Shift runs, the right button aims, right + left
    // fire, right + R reload, C knife, C + left slash
    ActionMap k = ActionMap.defaults(ActionMap.KIND_KEYBOARD);
    float[] st = k.stick(code -> code == ActionMap.KEY_W);
    check(st[0] == 0 && st[1] == -1);
    st = k.stick(code -> code == ActionMap.KEY_S || code == ActionMap.KEY_D);
    check(Math.abs(st[0] - 0.7071f) < 1e-3f && Math.abs(st[1] - 0.7071f) < 1e-3f);
    check(k.stick(code -> code == ActionMap.KEY_A || code == ActionMap.KEY_D)[0] == 0);
    check(press(k, ActionMap.KEY_E) == CoreInput.GC_A && press(k, ActionMap.KEY_SHIFT_LEFT) == CoreInput.GC_B);
    check(press(k, ActionMap.MOUSE_LEFT) == 0);  // fire's button alone: nothing
    check(press(k, ActionMap.MOUSE_RIGHT) == CoreInput.GC_R);
    check(press(k, ActionMap.MOUSE_RIGHT, ActionMap.MOUSE_LEFT) == (CoreInput.GC_R | CoreInput.GC_A));
    check(press(k, ActionMap.KEY_C, ActionMap.MOUSE_LEFT) == (CoreInput.GC_L | CoreInput.GC_A));
    check(press(k, ActionMap.MOUSE_RIGHT, ActionMap.KEY_R) == (CoreInput.GC_R | CoreInput.GC_B));
    check(press(k, ActionMap.KEY_ESCAPE) == CoreInput.GC_START && k.singleOn(ActionMap.KEY_F1) == ActionMap.APP_MENU);
    // the mouse's buttons by Android's bits; a side button takes an action like a key
    check(ActionMap.mouseButton(1) == ActionMap.MOUSE_LEFT && ActionMap.mouseButton(2) == ActionMap.MOUSE_RIGHT
        && ActionMap.mouseButton(4) == ActionMap.MOUSE_MIDDLE && ActionMap.mouseButton(16) == ActionMap.MOUSE_FORWARD
        && ActionMap.mouseButton(32) == 0);
    ActionMap side = k.assign(ActionMap.ASHLEY, new int[] {ActionMap.MOUSE_BACK});
    check(press(side, ActionMap.MOUSE_BACK) == CoreInput.GC_X && press(side, ActionMap.KEY_Q) == 0);
    check(ActionMap.decode(ActionMap.KIND_KEYBOARD, side.encode()).equals(side));
    // the fixed keys: arrows, Enter, Backspace are not mapped
    check(ActionMap.fixedKeyboardButton(CoreInput.KEYCODE_DPAD_UP) == CoreInput.GC_UP
        && ActionMap.fixedKeyboardButton(ActionMap.KEY_ENTER) == CoreInput.GC_A
        && ActionMap.fixedKeyboardButton(ActionMap.KEY_DEL) == CoreInput.GC_B);
    check(k.assign(ActionMap.ACTION, new int[] {ActionMap.KEY_ENTER}) == null);
    check(k.assign(ActionMap.FIRE, new int[] {ActionMap.MOUSE_RIGHT, CoreInput.KEYCODE_DPAD_UP}) == null);
    // moving with I J K L: W goes to the old place of forward's new key (since 0.99.15 C up's: I and W swap)
    ActionMap kk = k.assign(ActionMap.MOVE_FORWARD, new int[] {37});
    check(kk.stick(code -> code == 37)[1] == -1 && kk.stick(code -> code == ActionMap.KEY_W)[1] == 0);
    check(kk.cStick(code -> code == ActionMap.KEY_W)[1] == -1);
    check(ActionMap.decode(ActionMap.KIND_KEYBOARD, kk.encode()).equals(kk));

    // the C stick on keys (0.99.15, GitHub #247): I K J L by default, keyboard only, no GameCube button
    check(k.cStick(code -> code == ActionMap.KEY_I)[1] == -1 && k.cStick(code -> code == ActionMap.KEY_K)[1] == 1
        && k.cStick(code -> code == ActionMap.KEY_J)[0] == -1 && k.cStick(code -> code == ActionMap.KEY_L)[0] == 1);
    check(k.cStick(code -> false)[0] == 0 && k.cStick(code -> false)[1] == 0);
    float[] cd = k.cStick(code -> code == ActionMap.KEY_I || code == ActionMap.KEY_L);
    check(Math.abs(cd[0] - 0.7071f) < 1e-3f && Math.abs(cd[1] + 0.7071f) < 1e-3f);
    check(press(k, ActionMap.KEY_I) == 0 && press(k, ActionMap.KEY_K) == 0);
    check(ActionMap.available(ActionMap.KIND_KEYBOARD, ActionMap.C_UP)
        && !ActionMap.available(ActionMap.KIND_CONTROLLER, ActionMap.C_UP));
    check(ActionMap.PAGE.length == ActionMap.ACTIONS && ActionMap.PAGE[4] == ActionMap.C_UP);
    // "Quick weapon switch" (1.1.7): "Next weapon" / "Previous weapon" for both kinds, without keys by default, no
    // GameCube button; a key put on one is its single action (CoreInput.appFunctionOf)
    for (int kind : new int[] {ActionMap.KIND_CONTROLLER, ActionMap.KIND_KEYBOARD}) {
      ActionMap d = ActionMap.defaults(kind);
      check(ActionMap.available(kind, ActionMap.NEXT_WEAPON) && ActionMap.available(kind, ActionMap.PREV_WEAPON));
      check(d.keys(ActionMap.NEXT_WEAPON).length == 0 && d.keys(ActionMap.PREV_WEAPON).length == 0);
      check(!ActionMap.combination(ActionMap.NEXT_WEAPON) && ActionMap.OUT[ActionMap.NEXT_WEAPON] == 0);
    }
    ActionMap qw = ActionMap.defaults(ActionMap.KIND_CONTROLLER)
        .assign(ActionMap.NEXT_WEAPON, new int[] {CoreInput.KEYCODE_BUTTON_R1});
    check(qw != null && qw.singleOn(CoreInput.KEYCODE_BUTTON_R1) == ActionMap.NEXT_WEAPON);
    check(qw.keys(ActionMap.MAP).length == 0);  // the map's R1 went (a key does one single action)
    check(ActionMap.decode(ActionMap.KIND_CONTROLLER, qw.encode()).equals(qw));
    // (1.2.8) "Minimap on/off", "Next grenade", "Previous grenade": for both kinds, at the end of the numbers (saved
    // mappings keep theirs), without keys by default, no GameCube button; the page has the minimap after the map and the
    // grenades after the weapons; a key on one is its single action (CoreInput.appFunctionOf)
    check(ActionMap.MINIMAP == 22 && ActionMap.NEXT_GRENADE == 23 && ActionMap.PREV_GRENADE == 24
        && ActionMap.ACTIONS == 26 && ActionMap.NAMES.length == ActionMap.ACTIONS
        && ActionMap.OUT.length == ActionMap.ACTIONS && ActionMap.HOLD.length == ActionMap.ACTIONS);
    for (int kind : new int[] {ActionMap.KIND_CONTROLLER, ActionMap.KIND_KEYBOARD}) {
      ActionMap d = ActionMap.defaults(kind);
      for (int a : new int[] {ActionMap.MINIMAP, ActionMap.NEXT_GRENADE, ActionMap.PREV_GRENADE}) {
        check(ActionMap.available(kind, a) && d.keys(a).length == 0 && !ActionMap.combination(a)
            && ActionMap.OUT[a] == 0);
      }
    }
    {
      int at = -1, map = -1, prev = -1, nextG = -1, prevG = -1;
      boolean[] once = new boolean[ActionMap.ACTIONS];
      for (int i = 0; i < ActionMap.PAGE.length; i++) {
        check(!once[ActionMap.PAGE[i]]);
        once[ActionMap.PAGE[i]] = true;
        if (ActionMap.PAGE[i] == ActionMap.MINIMAP) at = i;
        if (ActionMap.PAGE[i] == ActionMap.MAP) map = i;
        if (ActionMap.PAGE[i] == ActionMap.PREV_WEAPON) prev = i;
        if (ActionMap.PAGE[i] == ActionMap.NEXT_GRENADE) nextG = i;
        if (ActionMap.PAGE[i] == ActionMap.PREV_GRENADE) prevG = i;
      }
      check(at == map + 1 && nextG == prev + 1 && prevG == nextG + 1);
    }
    ActionMap mm = ActionMap.defaults(ActionMap.KIND_CONTROLLER)
        .assign(ActionMap.MINIMAP, new int[] {CoreInput.KEYCODE_BUTTON_THUMBL})
        .assign(ActionMap.NEXT_GRENADE, new int[] {CoreInput.KEYCODE_BUTTON_R1})
        .assign(ActionMap.PREV_GRENADE, new int[] {CoreInput.KEYCODE_BUTTON_L1});
    check(mm.singleOn(CoreInput.KEYCODE_BUTTON_THUMBL) == ActionMap.MINIMAP
        && mm.singleOn(CoreInput.KEYCODE_BUTTON_R1) == ActionMap.NEXT_GRENADE
        && mm.singleOn(CoreInput.KEYCODE_BUTTON_L1) == ActionMap.PREV_GRENADE);
    check(mm.keys(ActionMap.MAP).length == 0);  // the map's R1 went to the grenades
    check(press(mm, CoreInput.KEYCODE_BUTTON_THUMBL) == 0 && press(mm, CoreInput.KEYCODE_BUTTON_R1) == 0);
    check(ActionMap.decode(ActionMap.KIND_CONTROLLER, mm.encode()).equals(mm));
    check(mm.encode().contains("22=106") && mm.encode().contains("23=103") && mm.encode().contains("24=102"));
    // the player's mapping of the report (1.2.7: next weapon R1, previous L1, the map L3), saved before 1.2.8: it stays
    // as it was, the three new actions without keys
    {
      ActionMap was = ActionMap.defaults(ActionMap.KIND_CONTROLLER)
          .assign(ActionMap.NEXT_WEAPON, new int[] {CoreInput.KEYCODE_BUTTON_R1})
          .assign(ActionMap.PREV_WEAPON, new int[] {CoreInput.KEYCODE_BUTTON_L1})
          .assign(ActionMap.MAP, new int[] {CoreInput.KEYCODE_BUTTON_THUMBL});
      StringBuilder saved = new StringBuilder();
      for (String part : was.encode().split(";")) {
        int n = Integer.parseInt(part.substring(0, part.indexOf('=')));
        if (n < ActionMap.MINIMAP) saved.append(saved.length() == 0 ? "" : ";").append(part);
      }
      check(!saved.toString().contains("22=") && saved.toString().contains("21=102"));
      ActionMap back = ActionMap.decode(ActionMap.KIND_CONTROLLER, saved.toString());
      check(back.equals(was));
      check(back.keys(ActionMap.MINIMAP).length == 0 && back.keys(ActionMap.NEXT_GRENADE).length == 0
          && back.keys(ActionMap.PREV_GRENADE).length == 0);
      check(back.singleOn(CoreInput.KEYCODE_BUTTON_THUMBL) == ActionMap.MAP
          && back.singleOn(CoreInput.KEYCODE_BUTTON_L1) == ActionMap.PREV_WEAPON);
      // ... and the minimap then put on L3: the map takes the minimap's old key, none
      ActionMap moved = back.assign(ActionMap.MINIMAP, new int[] {CoreInput.KEYCODE_BUTTON_THUMBL});
      check(moved.singleOn(CoreInput.KEYCODE_BUTTON_THUMBL) == ActionMap.MINIMAP && moved.keys(ActionMap.MAP).length == 0);
    }
    // (1.2.9) "Recording mode": for both kinds, at the end of the numbers, without keys by default, no GameCube button,
    // on the page right after the minimap; a key on it is its single action (CoreInput.appFunctionOf); a mapping saved
    // before 1.2.9 keeps its keys and leaves the new action without one
    {
      check(ActionMap.RECORDING_MODE == 25 && ActionMap.NAMES[ActionMap.RECORDING_MODE].equals("recording mode"));
      for (int kind : new int[] {ActionMap.KIND_CONTROLLER, ActionMap.KIND_KEYBOARD}) {
        ActionMap d = ActionMap.defaults(kind);
        check(ActionMap.available(kind, ActionMap.RECORDING_MODE) && d.keys(ActionMap.RECORDING_MODE).length == 0
            && !ActionMap.combination(ActionMap.RECORDING_MODE) && ActionMap.OUT[ActionMap.RECORDING_MODE] == 0
            && ActionMap.HOLD[ActionMap.RECORDING_MODE] == -1);
      }
      int mini = -1, rec = -1;
      for (int i = 0; i < ActionMap.PAGE.length; i++) {
        if (ActionMap.PAGE[i] == ActionMap.MINIMAP) mini = i;
        if (ActionMap.PAGE[i] == ActionMap.RECORDING_MODE) rec = i;
      }
      check(mini >= 0 && rec == mini + 1);
      ActionMap rm = ActionMap.defaults(ActionMap.KIND_CONTROLLER)
          .assign(ActionMap.RECORDING_MODE, new int[] {CoreInput.KEYCODE_BUTTON_THUMBL});
      check(rm.singleOn(CoreInput.KEYCODE_BUTTON_THUMBL) == ActionMap.RECORDING_MODE
          && press(rm, CoreInput.KEYCODE_BUTTON_THUMBL) == 0);
      check(rm.encode().contains("25=106") && ActionMap.decode(ActionMap.KIND_CONTROLLER, rm.encode()).equals(rm));
      CoreInput in = new CoreInput();
      in.setControllerMap(rm);
      check(in.appFunctionOf(CoreInput.KEYCODE_BUTTON_THUMBL, false) == CoreInput.APP_RECORDING_MODE);
      ActionMap was = ActionMap.defaults(ActionMap.KIND_CONTROLLER)
          .assign(ActionMap.MINIMAP, new int[] {CoreInput.KEYCODE_BUTTON_THUMBL});
      StringBuilder saved = new StringBuilder();
      for (String part : was.encode().split(";")) {
        if (Integer.parseInt(part.substring(0, part.indexOf('='))) < ActionMap.RECORDING_MODE) {
          saved.append(saved.length() == 0 ? "" : ";").append(part);
        }
      }
      ActionMap back = ActionMap.decode(ActionMap.KIND_CONTROLLER, saved.toString());
      check(back.equals(was) && back.keys(ActionMap.RECORDING_MODE).length == 0
          && back.singleOn(CoreInput.KEYCODE_BUTTON_THUMBL) == ActionMap.MINIMAP);
    }
    // a mapping saved before 0.99.15 (no C stick in it): the C stick takes its default keys where they are free
    String old = "0=51;1=47;2=29;3=32;4=33;5=59;6=65538;7=65538+65537;8=65538+46;9=31;10=31+65537;11=45;12=61;13=41;"
        + "14=111;15=131";
    ActionMap before = ActionMap.decode(ActionMap.KIND_KEYBOARD, old);
    check(before.isDefault());
    // ... and where the player put I on Ashley: C up stays without a key, the others get theirs
    ActionMap busy = ActionMap.decode(ActionMap.KIND_KEYBOARD, old.replace("11=45", "11=37"));
    check(busy.keys(ActionMap.C_UP).length == 0 && busy.keys(ActionMap.C_DOWN)[0] == ActionMap.KEY_K
        && press(busy, ActionMap.KEY_I) == CoreInput.GC_X);
    // a C direction the player left without a key stays so
    ActionMap none = ActionMap.decode(ActionMap.KIND_KEYBOARD, k.encode() == null ? old + ";16=" : k.encode());
    check(none.keys(ActionMap.C_UP).length == 0);

    // 1.2.2: aim moved to L2 (the knife takes R2): fire and reload hold aim on L2 now, slash the knife on R2 (until 1.2.1
    // they kept R2 and L2: both triggers pressed aim and the knife); the second keys stay; the keyboard alike
    {
      ActionMap moved = ActionMap.defaults(ActionMap.KIND_CONTROLLER).assign(ActionMap.AIM, new int[] {L2});
      check(moved.keys(ActionMap.AIM)[0] == L2 && moved.keys(ActionMap.KNIFE)[0] == R2);
      check(moved.keys(ActionMap.FIRE)[0] == L2 && moved.keys(ActionMap.FIRE)[1] == A);
      check(moved.keys(ActionMap.RELOAD)[0] == L2 && moved.keys(ActionMap.RELOAD)[1] == B);
      check(moved.keys(ActionMap.SLASH)[0] == R2 && moved.keys(ActionMap.SLASH)[1] == A);
      check(press(moved, L2) == CoreInput.GC_R && press(moved, R2) == CoreInput.GC_L);
      check(press(moved, L2, A) == (CoreInput.GC_R | CoreInput.GC_A) && press(moved, R2, A) == (CoreInput.GC_L | CoreInput.GC_A));
      // the knife moved to a free key: slash follows, fire and reload stay on aim's R2
      ActionMap knife = ActionMap.defaults(ActionMap.KIND_CONTROLLER).assign(ActionMap.KNIFE, new int[] {L1});
      check(knife.keys(ActionMap.SLASH)[0] == L1 && knife.keys(ActionMap.FIRE)[0] == R2);
      // aim onto fire's second key (A): fire would hold and press A, it keeps its keys (the player maps it)
      ActionMap onA = ActionMap.defaults(ActionMap.KIND_CONTROLLER).assign(ActionMap.AIM, new int[] {A});
      check(onA.keys(ActionMap.FIRE)[0] == R2 && onA.keys(ActionMap.RELOAD)[0] == A);
      // a combination mapped by the player stays where it is when aim moves from elsewhere
      ActionMap own = ActionMap.defaults(ActionMap.KIND_CONTROLLER).assign(ActionMap.FIRE, new int[] {L1, A});
      ActionMap own2 = own.assign(ActionMap.AIM, new int[] {R1});
      check(own2.keys(ActionMap.FIRE)[0] == L1 && own2.keys(ActionMap.RELOAD)[0] == R1);
      ActionMap kb = ActionMap.defaults(ActionMap.KIND_KEYBOARD).assign(ActionMap.AIM, new int[] {ActionMap.KEY_Q});
      check(kb.keys(ActionMap.FIRE)[0] == ActionMap.KEY_Q && kb.keys(ActionMap.RELOAD)[0] == ActionMap.KEY_Q);
    }
    // 1.2.2: secondOfHeld: R1 is reload's second key with aim's key held (or aim latched), not otherwise
    {
      ActionMap m = ActionMap.defaults(ActionMap.KIND_CONTROLLER).assign(ActionMap.RELOAD, new int[] {R2, R1})
          .assign(ActionMap.NEXT_WEAPON, new int[] {R1});
      Set<Integer> held = new HashSet<>();
      check(!m.secondOfHeld(R1, held::contains, false, false));
      held.add(R2);
      check(m.secondOfHeld(R1, held::contains, false, false));
      held.clear();
      check(m.secondOfHeld(R1, held::contains, true, false) && !m.secondOfHeld(R1, held::contains, false, true));
      check(!m.secondOfHeld(Y, held::contains, true, true));
    }
    // 1.2.2: an app function's key that is a combination's second key belongs to the combination while its first key is
    // held (reload = R2 + R1 with "Next weapon" on R1), else to the app function
    {
      CoreInput in = new CoreInput();
      ActionMap rm = ActionMap.defaults(ActionMap.KIND_CONTROLLER)
          .assign(ActionMap.RELOAD, new int[] {CoreInput.KEYCODE_BUTTON_R2, CoreInput.KEYCODE_BUTTON_R1})
          .assign(ActionMap.NEXT_WEAPON, new int[] {CoreInput.KEYCODE_BUTTON_R1});
      in.setControllerMap(rm);
      check(in.appFunctionOf(CoreInput.KEYCODE_BUTTON_R1, false) == CoreInput.APP_NEXT_WEAPON);
      check(!in.combinationSecond(1, CoreInput.KEYCODE_BUTTON_R1, false));
      in.key(1, CoreInput.KEYCODE_BUTTON_R2, true);
      check(in.combinationSecond(1, CoreInput.KEYCODE_BUTTON_R1, false));
      check(!in.combinationSecond(2, CoreInput.KEYCODE_BUTTON_R1, false));  // another controller holds nothing
      in.key(1, CoreInput.KEYCODE_BUTTON_R1, true);
      check((in.pad()[0] & CoreInput.GC_B) != 0);  // R1 with R2: reload's B (and aim's R)
      in.key(1, CoreInput.KEYCODE_BUTTON_R1, false);
      in.key(1, CoreInput.KEYCODE_BUTTON_R2, false);
      check(!in.combinationSecond(1, CoreInput.KEYCODE_BUTTON_R1, false));
    }
    System.out.println("ActionMapTests: " + checks + " checks passed");
  }
}
