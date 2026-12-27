import com.ast.re4decomp.ActionMap;
import com.ast.re4decomp.CoreInput;

/**
 * The core mode's controller (CoreInput): the agreed layout, raw values that
 * the game's own PADClamp (src/lib/Padclamp.c, copied below for the check)
 * turns into the GameCube's ranges, several input devices, release on clear.
 */
public final class CoreInputTests {
  static int checks;

  static void check(boolean value) {
    checks++;
    if (!value)
      throw new AssertionError("check " + checks);
  }

  // android.view.KeyEvent key codes
  static final int UP = 19, DOWN = 20, LEFT = 21, RIGHT = 22, A = 96, B = 97, X = 99, Y = 100,
      L1 = 102, R1 = 103, L2 = 104, R2 = 105, L3 = 106, R3 = 107, START = 108, SELECT = 109;

  // src/lib/Padclamp.c ClampStick and ClampTrigger with the SDK's ClampRegion
  static int[] clampStick(int x, int y, int max, int xy, int min) {
    int signX = x >= 0 ? 1 : -1, signY = y >= 0 ? 1 : -1;
    x = Math.abs(x);
    y = Math.abs(y);
    x = x <= min ? 0 : x - min;
    y = y <= min ? 0 : y - min;
    if (x == 0 && y == 0) return new int[] {0, 0};
    int d = xy * y <= xy * x ? xy * x + (max - xy) * y : xy * y + (max - xy) * x;
    if (xy * max < d) {
      x = (byte) (xy * max * x / d);
      y = (byte) (xy * max * y / d);
    }
    return new int[] {signX * x, signY * y};
  }

  static int[] mainStick(int[] pad) { return clampStick(pad[1], pad[2], 72, 40, 15); }
  static int[] cStick(int[] pad) { return clampStick(pad[3], pad[4], 59, 31, 15); }

  static int clampTrigger(int t) { return t <= 30 ? 0 : Math.min(t, 180) - 30; }

  static int[] stick(float x, float y) {
    CoreInput in = new CoreInput();
    in.motion(1, x, y, 0, 0, 0, 0, 0, 0);
    return in.pad();
  }

  public static void main(String[] args) {
    CoreInput in = new CoreInput();
    // face buttons by their labels, D-pad, START, R1 = Z; L1 and L3 have no game function
    int[][] keys = {{A, CoreInput.GC_A}, {B, CoreInput.GC_B}, {X, CoreInput.GC_X},
        {Y, CoreInput.GC_Y}, {R1, CoreInput.GC_Z}, {START, CoreInput.GC_START},
        {UP, CoreInput.GC_UP}, {DOWN, CoreInput.GC_DOWN}, {LEFT, CoreInput.GC_LEFT},
        {RIGHT, CoreInput.GC_RIGHT}};
    for (int[] k : keys) {
      check(in.key(1, k[0], true));
      check(in.pad()[0] == k[1]);
      check(in.key(1, k[0], false));
      check(in.pad()[0] == 0);
    }
    check(!in.key(1, L1, true) && CoreInput.unused(L1) && CoreInput.unused(L3));
    check(in.pad()[0] == 0);
    check(CoreInput.appFunction(SELECT) == CoreInput.APP_MENU);
    check(CoreInput.appFunction(R3) == CoreInput.APP_GX_DUMP);
    check(CoreInput.appFunction(A) == CoreInput.APP_NONE && !in.key(1, SELECT, true));
    // the switch for controllers that send the other layout's codes
    in.setSwapFace(true);
    check(in.gcButton(A) == CoreInput.GC_B && in.gcButton(B) == CoreInput.GC_A
        && in.gcButton(X) == CoreInput.GC_Y && in.gcButton(Y) == CoreInput.GC_X);
    in.key(1, A, true);
    check(in.pad()[0] == CoreInput.GC_B);
    in.setSwapFace(false);  // releases everything
    check(in.pad()[0] == 0 && in.gcButton(A) == CoreInput.GC_A);

    // the alternate controls: L1 = L at its end stop (knife), L2 = R (aim,
    // analog), R1 = Y (inventory), R2 = A past half way (fire), Y = Z (map);
    // A, B, X (Ashley), START, D-pad as before
    in.key(1, A, true);
    in.setAlternate(true);  // releases everything
    check(in.alternate() && in.pad()[0] == 0);
    int[][] alt = {{A, CoreInput.GC_A}, {B, CoreInput.GC_B}, {X, CoreInput.GC_X},
        {Y, CoreInput.GC_Z}, {R1, CoreInput.GC_Y}, {START, CoreInput.GC_START},
        {UP, CoreInput.GC_UP}, {LEFT, CoreInput.GC_LEFT}};
    for (int[] k : alt) {
      check(in.key(1, k[0], true) && in.gcButton(k[0]) == k[1]);
      check(in.pad()[0] == k[1]);
      check(in.key(1, k[0], false));
      check(in.pad()[0] == 0);
    }
    check(in.key(1, L1, true) && in.gcButton(L1) == CoreInput.GC_L);
    int[] a = in.pad();
    check(a[0] == CoreInput.GC_L && a[5] == 255 && a[6] == 0);
    check(in.key(1, L1, false) && in.pad()[0] == 0 && in.pad()[5] == 0);
    // L2: the R trigger, analog (a light press aims, the click at the end stop)
    in.motion(1, 0, 0, 0, 0, 0.4f, 0, 0, 0);
    a = in.pad();
    check(a[0] == 0 && a[5] == 0 && clampTrigger(a[6]) > 0 && in.gcButton(L2) == CoreInput.GC_R);
    in.motion(1, 0, 0, 0, 0, 1f, 0, 0, 0);
    check(in.pad()[0] == CoreInput.GC_R && in.pad()[6] == 255);
    // R2: A from half way, no trigger value
    in.motion(1, 0, 0, 0, 0, 0, 0.4f, 0, 0);
    check(in.pad()[0] == 0 && in.pad()[6] == 0 && in.pad()[5] == 0);
    in.motion(1, 0, 0, 0, 0, 0, 0.6f, 0, 0);
    check(in.pad()[0] == CoreInput.GC_A && in.pad()[5] == 0 && in.gcButton(R2) == CoreInput.GC_A);
    in.motion(1, 0, 0, 0, 0, 0, 0.45f, 0, 0);  // resting near half way: still the same shot, no new press
    check(in.pad()[0] == CoreInput.GC_A);
    in.motion(1, 0, 0, 0, 0, 0, 0.3f, 0, 0);
    check(in.pad()[0] == 0);
    in.motion(1, 0, 0, 0, 0, 0, 0.45f, 0, 0);
    check(in.pad()[0] == 0);
    in.motion(1, 0, 0, 0, 0, 0, 0, 0, 0);
    // L2/R2 as keys
    in.key(1, L2, true);
    in.key(1, R2, true);
    a = in.pad();
    check(a[0] == (CoreInput.GC_R | CoreInput.GC_A) && a[6] == 255 && a[5] == 0);
    in.key(1, L2, false);
    in.key(1, R2, false);
    check(in.pad()[0] == 0);
    // aim and fire together, the knife: L2 + R2, L1 + R2
    in.motion(1, 0, 0, 0, 0, 1f, 1f, 0, 0);
    check(in.pad()[0] == (CoreInput.GC_R | CoreInput.GC_A));
    in.motion(1, 0, 0, 0, 0, 0, 1f, 0, 0);
    in.key(1, L1, true);
    check(in.pad()[0] == (CoreInput.GC_L | CoreInput.GC_A) && in.pad()[5] == 255);
    in.key(1, L1, false);
    in.motion(1, 0, 0, 0, 0, 0, 0, 0, 0);
    // aiming with the right stick: while L2 (or L1) holds a weapon ready the right stick is the
    // control stick, the left one's up and down the C stick's (it zooms the scope), its sideways
    // nothing; a light L2 the game does not take as pressed (30 of 255) changes nothing
    in.motion(1, 0, -1, 0.5f, 0, 0, 0, 0, 0);  // running forward, looking right
    a = in.pad();
    check(a[2] == 101 && a[1] == 0 && a[3] == Math.round(0.5f * 92) && a[4] == 0);
    in.motion(1, 0, -1, 0.5f, 0, 0.1f, 0, 0, 0);  // L2 light: 26 of 255
    a = in.pad();
    check(a[6] == 26 && a[2] == 101 && a[3] == Math.round(0.5f * 92));
    in.motion(1, 0, -1, 0.5f, 0, 0.4f, 0, 0, 0);  // L2 held: the right stick aims, the left one up zooms in
    a = in.pad();
    check(a[1] == Math.round(0.5f * 101) && a[2] == 0 && a[3] == 0 && a[4] == 92);
    in.motion(1, 0.3f, -1, 0, 0.8f, 1f, 0, 0, 0);  // aiming down; the left stick sideways ignored, up zooms in
    a = in.pad();
    check(a[1] == 0 && a[2] == Math.round(-0.8f * 101) && a[3] == 0 && a[4] == 92 && a[0] == CoreInput.GC_R);
    in.motion(1, 0.9f, 0.5f, 0, 0.8f, 1f, 0, 0, 0);  // the left stick down half way: zooms out, sideways nothing
    a = in.pad();
    check(a[1] == 0 && a[2] == Math.round(-0.8f * 101) && a[3] == 0 && a[4] == Math.round(-0.5f * 92));
    in.motion(1, 0.3f, -1, 0, 0.8f, 0, 0, 0, 0);
    in.key(2, L2, true);  // L2 as a key of another device (the built-in controller)
    a = in.pad();
    check(a[2] == Math.round(-0.8f * 101) && a[1] == 0 && a[3] == 0 && a[4] == 92);
    in.key(2, L2, false);
    in.key(2, L1, true);  // the knife: the right stick aims as well (the C stick does nothing there)
    a = in.pad();
    check(a[2] == Math.round(-0.8f * 101) && a[1] == 0 && a[0] == CoreInput.GC_L && a[3] == 0);
    in.key(2, L1, false);
    a = in.pad();  // nothing held: the sticks as they are
    check(a[1] == Math.round(0.3f * 101) && a[2] == 101 && a[4] == Math.round(-0.8f * 92));
    // the touch controls' sticks stay as they are while aiming
    in.motion(1, 0, 0, 0, 0, 1f, 0, 0, 0);
    in.touchStick(false, 0, -1);
    in.touchStick(true, 1, 0);
    a = in.pad();
    check(a[2] == 101 && a[3] == 92);
    in.touchClear();
    in.motion(1, 0, 0, 0, 0, 0, 0, 0, 0);
    // with the swap: the labels first (the button labelled Y sends X's code)
    in.setSwapFace(true);
    check(in.gcButton(X) == CoreInput.GC_Z && in.gcButton(Y) == CoreInput.GC_X
        && in.gcButton(A) == CoreInput.GC_B && in.gcButton(B) == CoreInput.GC_A);
    in.setSwapFace(false);
    // the touch controls keep their GameCube buttons (L and R the triggers)
    in.touchButton(CoreInput.GC_L | CoreInput.GC_R, true);
    a = in.pad();
    check(a[0] == (CoreInput.GC_L | CoreInput.GC_R) && a[5] == 255 && a[6] == 255);
    in.touchClear();
    in.setAlternate(false);
    check(!in.alternate() && in.pad()[0] == 0 && in.gcButton(Y) == CoreInput.GC_Y
        && in.gcButton(R1) == CoreInput.GC_Z && !in.key(1, L1, true));
    // the agreed layout keeps the left stick while L2 (the knife there) is held
    in.motion(1, 0, -1, 0.5f, 0, 1f, 0, 0, 0);
    a = in.pad();
    check(a[2] == 101 && a[3] == Math.round(0.5f * 92));
    in.clear();

    // sticks: full deflection reaches the GameCube's range after PADClamp, up is positive
    int[] p = stick(1, 0);
    check(p[1] == 101 && p[2] == 0 && mainStick(p)[0] == 72);
    p = stick(0, -1);  // Android: up is negative
    check(p[2] == 101 && mainStick(p)[1] == 72);
    p = stick((float) -Math.sqrt(0.5), (float) Math.sqrt(0.5));  // down left: the octagon
    check(mainStick(p)[0] == -40 && mainStick(p)[1] == -40);
    // a stick at rest or barely moved stays in the dead zone (15 of 101)
    p = stick(0.12f, -0.14f);
    check(mainStick(p)[0] == 0 && mainStick(p)[1] == 0);
    // halfway past the dead zone: linear
    p = stick(0.5f, 0);
    check(mainStick(p)[0] == 51 - 15);
    // C stick: up to 59, as cam_qfps.cpp expects (it divides by 59)
    in.motion(1, 0, 0, -1, 0, 0, 0, 0, 0);
    p = in.pad();
    check(p[3] == -92 && cStick(p)[0] == -59);
    in.motion(1, 0, 0, 0, 1, 0, 0, 0, 0);
    p = in.pad();
    check(p[4] == -92 && cStick(p)[1] == -59);
    in.motion(1, 0, 0, 0.1f, 0.1f, 0, 0, 0, 0);
    check(cStick(in.pad())[0] == 0 && cStick(in.pad())[1] == 0);

    // triggers: analog 0..255; a light press counts once past 30 (12 %), the
    // digital L/R only at the end stop
    in.motion(1, 0, 0, 0, 0, 0.05f, 0.11f, 0, 0);
    p = in.pad();
    check(clampTrigger(p[5]) == 0 && clampTrigger(p[6]) == 0 && p[0] == 0);
    in.motion(1, 0, 0, 0, 0, 0.2f, 0.5f, 0, 0);
    p = in.pad();
    check(clampTrigger(p[5]) > 0 && clampTrigger(p[6]) > 0 && p[0] == 0);
    in.motion(1, 0, 0, 0, 0, 1f, 0.9f, 0, 0);
    p = in.pad();
    check(p[5] == 255 && clampTrigger(p[5]) == 150 && p[0] == (CoreInput.GC_L | CoreInput.GC_R));
    in.motion(1, 0, 0, 0, 0, 0, 0, 0, 0);
    check(in.pad()[0] == 0 && in.pad()[5] == 0);
    // a trigger held near the click: R stays pressed until below 70 % (jitter is no new press, which
    // the core would show as a frame without R, 26.10.2026), and is pressed again only at 85 %
    in.motion(1, 0, 0, 0, 0, 0, 0.86f, 0, 0);
    check(in.pad()[0] == CoreInput.GC_R);
    in.motion(1, 0, 0, 0, 0, 0, 0.80f, 0, 0);
    check(in.pad()[0] == CoreInput.GC_R);
    in.motion(1, 0, 0, 0, 0, 0, 0.86f, 0, 0);
    check(in.pad()[0] == CoreInput.GC_R);
    in.motion(1, 0, 0, 0, 0, 0, 0.65f, 0, 0);
    check(in.pad()[0] == 0 && in.pad()[6] == Math.round(0.65f * 255));  // the analog value stays
    in.motion(1, 0, 0, 0, 0, 0, 0.80f, 0, 0);
    check(in.pad()[0] == 0);
    in.motion(1, 0, 0, 0, 0, 0, 0, 0, 0);
    // L2/R2 as keys (digital triggers): fully pressed
    in.key(1, R2, true);
    p = in.pad();
    check(p[6] == 255 && p[0] == CoreInput.GC_R && p[5] == 0);
    in.key(1, R2, false);
    in.key(1, L2, true);
    check(in.pad()[5] == 255 && in.pad()[0] == CoreInput.GC_L);
    in.key(1, L2, false);
    check(in.pad()[0] == 0 && in.pad()[5] == 0);

    // the hat axes are the D-pad
    in.motion(1, 0, 0, 0, 0, 0, 0, -1, 1);
    check(in.pad()[0] == (CoreInput.GC_LEFT | CoreInput.GC_DOWN));
    in.motion(1, 0, 0, 0, 0, 0, 0, 0, 0);

    // two devices (keys from one, axes from another): both count, an idle
    // device does not cancel the other's stick
    in.key(7, A, true);
    in.motion(8, 0.9f, 0, 0, 0, 0, 0.6f, 0, 0);
    in.motion(9, 0, 0, 0, 0, 0, 0, 0, 0);
    p = in.pad();
    check(p[0] == CoreInput.GC_A && p[1] == Math.round(0.9f * 101) && p[6] == Math.round(0.6f * 255));
    in.remove(8);
    p = in.pad();
    check(p[0] == CoreInput.GC_A && p[1] == 0 && p[6] == 0);
    in.clear();
    check(in.pad()[0] == 0);
    // out-of-range and broken values
    in.motion(1, 3f, Float.NaN, -2f, Float.POSITIVE_INFINITY, 2f, -1f, 0, 0);
    p = in.pad();
    check(p[1] == 101 && p[2] == 0 && p[3] == -92 && p[4] == 0 && p[5] == 255 && p[6] == 0);
    check(CoreInput.names(CoreInput.GC_A | CoreInput.GC_B | CoreInput.GC_START).equals("A+B+START")
        && CoreInput.names(0).equals("-"));

    // latching (the menu's comfort controls): a press of R2 holds R fully until the next press, an
    // analog trigger only past half way (and let go below a quarter), B the same; clear lets go
    {
      CoreInput l = new CoreInput();
      l.setLatch(true, true);
      l.key(2, R2, true);
      int[] q = l.pad();
      check((q[0] & CoreInput.GC_R) != 0 && q[6] == 255);
      l.key(2, R2, false);
      q = l.pad();
      check((q[0] & CoreInput.GC_R) != 0 && q[6] == 255);  // still held
      l.key(2, R2, true);
      l.pad();
      l.key(2, R2, false);
      q = l.pad();
      check((q[0] & CoreInput.GC_R) == 0 && q[6] == 0);  // the second press lets go
      l.motion(2, 0, 0, 0, 0, 0.4f, 0, 0, 0);  // L2 not past half way: no press
      check(l.pad()[5] == 0);
      l.motion(2, 0, 0, 0, 0, 0.6f, 0, 0, 0);
      q = l.pad();
      check((q[0] & CoreInput.GC_L) != 0 && q[5] == 255);
      l.motion(2, 0, 0, 0, 0, 0.3f, 0, 0, 0);  // above a quarter: still the same press
      l.pad();
      l.motion(2, 0, 0, 0, 0, 0.6f, 0, 0, 0);
      check(l.pad()[5] == 255);  // no new press: stays latched
      l.motion(2, 0, 0, 0, 0, 0.1f, 0, 0, 0);
      l.pad();
      l.motion(2, 0, 0, 0, 0, 0.6f, 0, 0, 0);
      check(l.pad()[5] == 0);  // let go and pressed again: released
      l.motion(2, 0, 0, 0, 0, 0, 0, 0, 0);
      l.key(2, B, true);
      check((l.pad()[0] & CoreInput.GC_B) != 0);
      l.key(2, B, false);
      check((l.pad()[0] & CoreInput.GC_B) != 0);  // Leon keeps running
      l.key(2, B, true);
      l.pad();
      l.key(2, B, false);
      check((l.pad()[0] & CoreInput.GC_B) == 0);
      // the touch controls' own buttons are not latched here (CoreTouch latches them)
      l.touchButton(CoreInput.GC_R, true);
      check(l.pad()[6] == 255);
      l.touchButton(CoreInput.GC_R, false);
      check(l.pad()[6] == 0);
      // clear (focus lost): the latched buttons go too
      l.key(2, R2, true);
      l.pad();
      l.clear();
      check(l.pad()[6] == 0 && l.pad()[0] == 0);
      // switched off: as before
      l.setLatch(false, false);
      l.key(2, R2, true);
      check(l.pad()[6] == 255);
      l.key(2, R2, false);
      check(l.pad()[6] == 0);
      // the alternate controls: L2 latches R (the weapon ready) and the right stick aims meanwhile
      l.setAlternate(true);
      l.setLatch(true, false);
      l.key(2, L2, true);
      l.pad();
      l.key(2, L2, false);
      l.motion(2, 0, 0, 1f, 0, 0, 0, 0, 0);
      q = l.pad();
      check((q[0] & CoreInput.GC_R) != 0 && q[6] == 255 && q[1] > 0 && q[3] == 0);
    }
    {
      // the button mapping (29.10.2026, ActionMap): a controller with its own mapping, the game's menus with
      // the default, the alternate controls with theirs; the keyboard
      final int keyE = 33, keyF = 0x10001 /* the left mouse button */, keyW = 51, keyD = 32,
          keySpace = 0x10002 /* the right one */, keyShift = 59, keyEsc = 111, keyF1 = 131, keyEnter = 66, keyDel = 67,
          keyR = 46;
      com.ast.re4decomp.ActionMap own = com.ast.re4decomp.ActionMap.defaults(com.ast.re4decomp.ActionMap.KIND_CONTROLLER)
          .assign(com.ast.re4decomp.ActionMap.FIRE, new int[] {L2, R2})
          .assign(com.ast.re4decomp.ActionMap.RUN, new int[] {L1});
      CoreInput k = new CoreInput();
      check(!k.ownControllerMap());
      k.setControllerMap(com.ast.re4decomp.ActionMap.defaults(com.ast.re4decomp.ActionMap.KIND_CONTROLLER));
      check(!k.ownControllerMap());  // the default is no mapping of its own
      k.setControllerMap(own);
      check(k.ownControllerMap());
      // L1 runs, B no longer
      check(k.key(1, L1, true) && k.pad()[0] == CoreInput.GC_B);
      k.key(1, L1, false);
      k.key(1, B, true);
      check(k.pad()[0] == 0);
      k.key(1, B, false);
      // fire on L2 + R2: L2 holds aim and the knife, R2 then fires; R2 alone aims, A alone acts
      k.key(1, L2, true);
      int[] q = k.pad();
      check(q[6] == 255 && q[5] == 255 && (q[0] & CoreInput.GC_A) == 0);
      k.key(1, R2, true);
      check((k.pad()[0] & CoreInput.GC_A) != 0);
      k.key(1, L2, false);
      q = k.pad();
      check(q[6] == 255 && q[5] == 0 && (q[0] & CoreInput.GC_A) == 0);
      k.key(1, R2, false);
      // a trigger as an axis counts as its key past half way
      k.motion(1, 0, 0, 0, 0, 0.8f, 0, 0, 0);
      check(k.pad()[6] == 255);
      k.motion(1, 0, 0, 0, 0, 0, 0, 0, 0);
      check(k.pad()[6] == 0 && k.pad()[5] == 0);
      // the D-pad stays the D-pad, the sticks stay the sticks
      k.key(1, UP, true);
      check(k.pad()[0] == CoreInput.GC_UP);
      k.key(1, UP, false);
      k.motion(1, 1f, 0, 0, 0, 0, 0, 0, 0);
      check(k.pad()[1] > 90);
      k.motion(1, 0, 0, 0, 0, 0, 0, 0, 0);
      // a key held over the switch to a menu: there the default (B backs again, L1 nothing); the button it gives
      // only in the new mapping waits until it is let go (30.10.2026: no second press from the switch)
      k.key(1, B, true);
      check(k.pad()[0] == 0);
      k.setMenu(true);
      check(k.pad()[0] == 0);
      k.key(1, B, false);
      check(k.pad()[0] == 0);
      k.key(1, B, true);
      check(k.pad()[0] == CoreInput.GC_B);  // pressed again: B in the menu
      k.key(1, B, false);
      k.key(1, L1, true);
      check(k.pad()[0] == 0);
      k.setMenu(false);
      check(k.pad()[0] == CoreInput.GC_B);  // L1 held as the menu closes: Leon runs at once (tester, 30.10.2026)
      k.key(1, L1, false);
      check(k.pad()[0] == 0);
      // a pressed action (here Ashley's on L1) still waits until the key is let go (1.2.8: not the case's key, which
      // gives its Y in the menus too, as the default's Y does: no new press at the switch either)
      k.setControllerMap(own.assign(com.ast.re4decomp.ActionMap.ASHLEY, new int[] {L1}));
      k.setMenu(true);
      k.key(1, L1, true);
      check(k.pad()[0] == 0);
      k.setMenu(false);
      check(k.pad()[0] == 0);
      k.key(1, L1, false);
      check(k.pad()[0] == 0);
      k.key(1, L1, true);
      check(k.pad()[0] == CoreInput.GC_X);
      k.key(1, L1, false);
      check(k.pad()[0] == 0);
      k.setControllerMap(own.assign(com.ast.re4decomp.ActionMap.INVENTORY, new int[] {L1}));
      k.setMenu(true);
      k.key(1, L1, true);
      check(k.pad()[0] == CoreInput.GC_Y);
      k.setMenu(false);
      check(k.pad()[0] == CoreInput.GC_Y);  // held on: no new press
      k.key(1, L1, false);
      check(k.pad()[0] == 0);
      // R (the weapon ready, here on L1) held over the closing comes at once as well
      k.setControllerMap(own.assign(com.ast.re4decomp.ActionMap.AIM, new int[] {L1}));
      k.setMenu(true);
      k.key(1, L1, true);
      check(k.pad()[0] == 0);
      k.setMenu(false);
      check((k.pad()[0] & CoreInput.GC_R) != 0);
      k.key(1, L1, false);
      check(k.pad()[0] == 0);
      k.setControllerMap(own);
      // a button both mappings give stays held over the switch (here the D-pad)
      k.key(1, UP, true);
      check(k.pad()[0] == CoreInput.GC_UP);
      k.setMenu(true);
      check(k.pad()[0] == CoreInput.GC_UP);
      k.setMenu(false);
      check(k.pad()[0] == CoreInput.GC_UP);
      k.key(1, UP, false);
      check(k.pad()[0] == 0);
      // the app's menu: SELECT, or where the mapping puts it; R3 the graphics capture without a function
      check(k.appFunctionOf(SELECT, false) == CoreInput.APP_MENU && k.appFunctionOf(R3, false) == CoreInput.APP_GX_DUMP);
      k.setControllerMap(own.assign(com.ast.re4decomp.ActionMap.APP_MENU, new int[] {R3}));
      check(k.appFunctionOf(R3, false) == CoreInput.APP_MENU && k.appFunctionOf(SELECT, false) == CoreInput.APP_NONE);
      k.setMenu(true);
      check(k.appFunctionOf(SELECT, false) == CoreInput.APP_MENU);  // menus: the default
      k.setMenu(false);
      // latching through the mapping (L1 runs)
      k.setControllerMap(own);
      k.setLatch(false, true);
      k.key(1, L1, true);
      k.pad();
      k.key(1, L1, false);
      check(k.pad()[0] == CoreInput.GC_B);
      k.key(1, L1, true);
      k.pad();
      k.key(1, L1, false);
      check(k.pad()[0] == 0);
      k.setLatch(false, false);
      // 0.99.9: action and run swapped, R latched (aim): A fires, B reloads (not A and B together)
      k.setControllerMap(com.ast.re4decomp.ActionMap.defaults(com.ast.re4decomp.ActionMap.KIND_CONTROLLER)
          .assign(com.ast.re4decomp.ActionMap.ACTION, new int[] {B}));
      k.key(1, R2, true);
      k.key(1, A, true);
      check(k.pad()[0] == (CoreInput.GC_R | CoreInput.GC_A));
      k.key(1, A, false);
      k.key(1, B, true);
      check(k.pad()[0] == (CoreInput.GC_R | CoreInput.GC_B));
      k.key(1, B, false);
      k.key(1, R2, false);
      k.pad();
      k.setLatch(true, false);
      k.key(1, R2, true);
      k.pad();
      k.key(1, R2, false);
      check(k.pad()[6] == 255);  // latched
      k.key(1, A, true);
      int[] lq = k.pad();
      check(lq[6] == 255 && (lq[0] & (CoreInput.GC_A | CoreInput.GC_B)) == CoreInput.GC_A);
      k.key(1, A, false);
      k.key(1, B, true);
      lq = k.pad();
      check(lq[6] == 255 && (lq[0] & (CoreInput.GC_A | CoreInput.GC_B)) == CoreInput.GC_B);
      k.key(1, B, false);
      k.key(1, R2, true);
      k.pad();
      k.key(1, R2, false);
      check(k.pad()[6] == 0);  // let go again
      k.key(1, A, true);
      check(k.pad()[0] == CoreInput.GC_B);  // not aiming: A runs
      k.key(1, A, false);
      k.setLatch(false, false);
      k.setControllerMap(own);
      // the alternate controls keep their layout
      k.setAlternate(true);
      check(k.gcButton(R1) == CoreInput.GC_Y && k.gcButton(L1) == CoreInput.GC_L);
      k.setAlternate(false);
      k.clear();

      // the keyboard and the mouse: WASD the stick, E acts, Shift runs, the right button aims, right + left
      // fire (a keyboard and the mouse are one device: right + R reloads), Esc options, F1 the app
      CoreInput kb = new CoreInput();
      check(kb.keyboardKey(5, keyW, true));
      q = kb.pad();
      check(q[1] == 0 && q[2] > 90);
      kb.keyboardKey(5, keyD, true);
      q = kb.pad();
      check(q[1] > 60 && q[2] > 60);
      kb.keyboardKey(5, keyW, false);
      kb.keyboardKey(5, keyD, false);
      check(kb.pad()[1] == 0 && kb.pad()[2] == 0);
      kb.keyboardKey(5, keyE, true);
      check(kb.pad()[0] == CoreInput.GC_A);
      kb.keyboardKey(5, keyE, false);
      kb.keyboardKey(5, keyF, true);
      check(kb.pad()[0] == 0);  // fire's key alone does nothing
      kb.keyboardKey(5, keySpace, true);
      q = kb.pad();
      check(q[6] == 255 && (q[0] & CoreInput.GC_A) != 0);
      kb.keyboardKey(5, keyF, false);
      kb.keyboardKey(7, keyR, true);  // R on another device (the keyboard), the right button held on the mouse
      q = kb.pad();
      check(q[6] == 255 && (q[0] & CoreInput.GC_B) != 0);
      kb.keyboardKey(7, keyR, false);
      kb.keyboardKey(5, keySpace, false);
      // the mouse moving: the C stick (the camera)
      kb.mouseLook(1f, 0);
      check(kb.pad()[3] > 80);
      kb.mouseLook(0, 0);
      check(kb.pad()[3] == 0);
      // 0.99.12: in the scope or the binoculars (the core's bit 6) the mouse keeps off the C stick (it zoomed them);
      // the C stick it held goes at once, a controller's stays
      kb.mouseLook(0, 1f);
      check(kb.pad()[4] < -80);
      kb.setZoomView(true);
      check(kb.zoomView() && kb.pad()[3] == 0 && kb.pad()[4] == 0);
      kb.mouseLook(1f, -1f);
      check(kb.pad()[3] == 0 && kb.pad()[4] == 0);
      kb.motion(9, 0, 0, 0, -1f, 0, 0, 0, 0);
      check(kb.pad()[4] > 80);
      kb.motion(9, 0, 0, 0, 0, 0, 0, 0, 0);
      kb.setZoomView(false);
      kb.mouseLook(0, -1f);
      check(!kb.zoomView() && kb.pad()[4] > 80);
      kb.mouseLook(0, 0);
      // 0.99.15 (GitHub #247): the C stick's keys, I K J L by default: I up, J left; in the scope and the binoculars
      // too (there they zoom: I in, K out), where the mouse keeps off the C stick
      check(kb.keyboardKey(5, 37, true));
      check(kb.pad()[4] > 80 && kb.pad()[3] == 0);
      kb.keyboardKey(5, 37, false);
      kb.keyboardKey(5, 38, true);
      check(kb.pad()[3] < -80);
      kb.keyboardKey(5, 38, false);
      kb.setZoomView(true);
      kb.keyboardKey(5, 39, true);
      check(kb.pad()[4] < -80);
      kb.keyboardKey(5, 39, false);
      kb.setZoomView(false);
      check(kb.pad()[3] == 0 && kb.pad()[4] == 0);
      // the mouse's aim (0.99.12, "Invert vertical" for the mouse too): right turns right (yaw negative), the mouse
      // moved down (dy positive) aims down; with the switch it aims up; the sensitivity scales both
      float[] aim = CoreInput.mouseAim(10f, 20f, 0.0025f, false);
      check(Math.abs(aim[0] + 0.025f) < 1e-6f && Math.abs(aim[1] + 0.05f) < 1e-6f);
      float[] inverted = CoreInput.mouseAim(10f, 20f, 0.0025f, true);
      check(Math.abs(inverted[0] - aim[0]) < 1e-6f && Math.abs(inverted[1] - 0.05f) < 1e-6f);
      float[] fast = CoreInput.mouseAim(10f, -20f, 0.0025f * 3f, true);
      check(Math.abs(fast[0] + 0.075f) < 1e-6f && Math.abs(fast[1] + 0.15f) < 1e-6f);
      // 1.0, "Turn Leon with mouse / look area": off (the default) the mouse turns no one and looks around with the C
      // stick as before; on, its movement sideways turns Leon (the aim's yaw, also handed over for the aim, which the
      // core turns where he aims) and the camera only looks up and down; off again: as before
      check(!kb.bodyTurn());
      float[] moved = kb.mouseMoved(10f, 20f, 0.0025f, 0.05f, false);
      check(moved[2] == 0 && Math.abs(moved[0] - aim[0]) < 1e-6f && Math.abs(moved[1] - aim[1]) < 1e-6f);
      check(kb.pad()[3] > 30 && kb.pad()[4] < -60);
      kb.setBodyTurn(true);
      moved = kb.mouseMoved(10f, 20f, 0.0025f, 0.05f, false);
      check(kb.bodyTurn() && Math.abs(moved[2] + 0.025f) < 1e-6f && Math.abs(moved[0] - aim[0]) < 1e-6f
          && Math.abs(moved[1] - aim[1]) < 1e-6f);
      check(kb.pad()[3] == 0 && kb.pad()[4] < -60);
      moved = kb.mouseMoved(-4f, 0, 0.0025f * 2f, 0.05f, true);  // left, the sensitivity twice: 0.02 to the left
      check(Math.abs(moved[2] - 0.02f) < 1e-6f && kb.pad()[3] == 0 && kb.pad()[4] == 0);
      kb.touchTurn(0.1f);  // (the look zone's turn: below in CoreTouchTests)
      check(Math.abs(kb.takeBodyTurn() + 0.1f * 1.6f) < 1e-6f && kb.takeBodyTurn() == 0);  // (SWIPE_RADIANS 1.6)
      kb.setBodyTurn(false);
      kb.touchTurn(0.1f);
      check(kb.takeBodyTurn() == 0);
      moved = kb.mouseMoved(10f, 0, 0.0025f, 0.05f, false);
      check(moved[2] == 0 && kb.pad()[3] > 30);
      kb.mouseLook(0, 0);
      // the wheel: whole notches, a fine wheel's parts add up, the other way drops the part left
      check(kb.wheel(1f) == 1 && kb.wheel(-1f) == -1 && kb.wheel(3f) == 3 && kb.wheel(0) == 0);
      check(kb.wheel(Float.NaN) == 0 && kb.wheel(Float.POSITIVE_INFINITY) == 0);
      int tenths = 0;
      for (int i = 0; i < 10; i++) tenths += kb.wheel(0.1f);
      check(tenths == 1);
      check(kb.wheel(0.5f) == 0 && kb.wheel(-0.5f) == 0 && kb.wheel(-0.5f) == -1);
      check(kb.wheel(0.75f) == 0 && kb.wheel(0.75f) == 1 && kb.wheel(0.5f) == 1);
      kb.keyboardKey(5, keyShift, true);
      check(kb.pad()[0] == CoreInput.GC_B);
      kb.keyboardKey(5, keyShift, false);
      check(kb.keyboardKey(5, keyEsc, true) && kb.pad()[0] == CoreInput.GC_START);
      kb.keyboardKey(5, keyEsc, false);
      check(kb.appFunctionOf(keyF1, true) == CoreInput.APP_MENU && kb.appFunctionOf(keyE, true) == CoreInput.APP_NONE);
      // the fixed keys: arrows the D-pad, Enter A, Backspace B
      kb.keyboardKey(5, UP, true);
      kb.keyboardKey(5, keyEnter, true);
      check(kb.pad()[0] == (CoreInput.GC_UP | CoreInput.GC_A));
      kb.keyboardKey(5, UP, false);
      kb.keyboardKey(5, keyEnter, false);
      check(kb.keyboardKey(5, keyDel, true) && kb.pad()[0] == CoreInput.GC_B);
      kb.keyboardKey(5, keyDel, false);
      // a key of no action is not the game's
      check(!kb.keyboardKey(5, 50 /* V */, true));
      // the keyboard's own mapping in the game, the default in the menus
      kb.setKeyboardMap(com.ast.re4decomp.ActionMap.defaults(com.ast.re4decomp.ActionMap.KIND_KEYBOARD)
          .assign(com.ast.re4decomp.ActionMap.ACTION, new int[] {50}));
      check(kb.pad()[0] == CoreInput.GC_A);  // V held: now the action
      kb.setMenu(true);
      check(kb.pad()[0] == 0);
      kb.keyboardKey(5, 50, false);
      kb.keyboardKey(5, keyE, true);
      check(kb.pad()[0] == CoreInput.GC_A);  // E confirms in the menus
      kb.keyboardKey(5, keyE, false);
      kb.setMenu(false);
      // a keyboard next to a controller: the keyboard's mapping, the controller's layout
      kb.key(1, A, true);
      kb.keyboardKey(5, keyShift, true);
      check(kb.pad()[0] == (CoreInput.GC_A | CoreInput.GC_B));
    }
    // the menu's stick dead zone and range (0.99.2, issue #168): the defaults leave every value as it was
    {
      CoreInput plain = new CoreInput(), shaped = new CoreInput();
      shaped.setStickShape(0, 100);
      for (float x = -1f; x <= 1f; x += 0.05f) {
        for (float y = -1f; y <= 1f; y += 0.05f) {
          plain.motion(1, x, y, -y, x, 0, 0, 0, 0);
          shaped.motion(1, x, y, -y, x, 0, 0, 0, 0);
          check(java.util.Arrays.equals(plain.pad(), shaped.pad()));
        }
      }
      // a square controller's corner as before as well
      plain.motion(1, 1f, -1f, 0, 0, 0, 0, 0, 0);
      check(plain.pad()[1] == 101 && plain.pad()[2] == 101);
      // the dead zone is round: 0.1 each way (0.14 from the centre) is at rest with 15 %, a diagonal past it keeps
      // its direction
      CoreInput dz = new CoreInput();
      dz.setStickShape(15, 100);
      dz.motion(1, 0.1f, 0.1f, 0, 0, 0, 0, 0, 0);
      check(dz.pad()[1] == 0 && dz.pad()[2] == 0);
      dz.motion(1, 0.5f, -0.5f, 0, 0, 0, 0, 0, 0);
      int[] d = dz.pad();
      check(d[1] == d[2] && d[1] > 0);
      // full deflection stays full
      dz.motion(1, 0f, -1f, 0, 0, 0, 0, 0, 0);
      check(dz.pad()[2] == 101);
      // the range: a stick that reaches only 60 % of its way passes the walking threshold (game: 30 of 72 after
      // the clamp) with a range of 70 %, not without; at 70 % it counts as pushed all the way
      int[] short60 = stick(0f, -0.6f);
      CoreInput rg = new CoreInput();
      rg.setStickShape(0, 70);
      rg.motion(1, 0f, -0.6f, 0, 0, 0, 0, 0, 0);
      int[] longer = rg.pad();
      check(mainStick(longer)[1] > mainStick(short60)[1]);
      rg.motion(1, 0f, -0.7f, 0, 0, 0, 0, 0, 0);
      check(rg.pad()[2] == 101 && mainStick(rg.pad())[1] == 72);
      // a half-pushed stick at 45 degrees with the range: the diagonal is kept (no tilt to one axis)
      rg.motion(1, 0.3f, -0.3f, 0, 0, 0, 0, 0, 0);
      check(rg.pad()[1] == rg.pad()[2]);
      // the right stick too, the triggers not
      rg.motion(1, 0, 0, 0.7f, 0, 0.5f, 0, 0, 0);
      check(rg.pad()[3] == 92 && rg.pad()[5] == Math.round(0.5f * 255f));
      // out of range settings fall back: dead zone at most 30, a range below 50 or above 100 is 100
      CoreInput bad = new CoreInput();
      bad.setStickShape(80, 20);
      check(bad.deadZone() == CoreInput.DEAD_ZONE_MAX && bad.range() == 100);
      // the touch controls' sticks are not shaped by these settings (their own curve, touchWalk)
      CoreInput touch = new CoreInput();
      touch.setStickShape(30, 50);
      touch.touchStick(false, 0.2f, 0f);
      check(touch.pad()[1] == Math.round(CoreInput.touchWalk(0.2f, 0f)[0] * 101f));
    }
    // the touch move stick walks after a short push (touchWalk, the project owner, 10.11.2026): at rest within 8 %,
    // past it just out of PADClamp's dead zone, walking (past 30 after PADClamp) from 22 % of the way, the full
    // stick (72) from 80 %, the ring 101 as before; the direction kept
    {
      CoreInput t = new CoreInput();
      t.touchStick(false, 0.07f, 0f);
      check(t.pad()[1] == 0 && t.pad()[2] == 0);
      t.touchStick(false, 0.09f, 0f);
      check(mainStick(t.pad())[0] >= 0 && mainStick(t.pad())[0] <= 3);
      t.touchStick(false, 0.15f, 0f);
      check(mainStick(t.pad())[0] < 30);
      t.touchStick(false, 0f, -0.22f);  // up: walking
      check(mainStick(t.pad())[1] > 30 && t.pad()[1] == 0);
      t.touchStick(false, 0.5f, 0f);
      check(mainStick(t.pad())[0] > 50 && mainStick(t.pad())[0] < 72);
      t.touchStick(false, 0.8f, 0f);
      check(mainStick(t.pad())[0] == 72);
      t.touchStick(false, 0f, -1f);
      check(t.pad()[2] == 101);
      t.touchStick(false, (float) -Math.sqrt(0.045), (float) Math.sqrt(0.045));  // 30 % down left: both ways alike
      check(t.pad()[1] == t.pad()[2] && t.pad()[1] < 0);  // the pad: up positive
      // with R held (aiming) the old, plain way: 0.2 of the way is 20 of 101
      t.touchButton(CoreInput.GC_R, true);
      t.touchStick(false, 0.2f, 0f);
      check(t.pad()[1] == Math.round(0.2f * 101f));
      t.touchButton(CoreInput.GC_R, false);
      // a controller's stick stays as it is
      check(stick(0.2f, 0f)[1] == Math.round(0.2f * 101f));
    }
    // 1.1.5: "Controller aim with: Right Stick" and "Move and aim"
    {
      CoreInput c = new CoreInput();
      c.setControllerAim(CoreInput.CONTROLLER_AIM_RIGHT);
      check(!c.moveAimActive());
      // 1.2.2, "Turn Leon with mouse / look area": off, the right stick is the C stick as before and turns no one; on, its
      // x turns Leon (3 radians a second at full deflection, left positive) and the C stick keeps only its y; with R
      // held (a weapon ready) nothing changes: it aims; off again: as before
      c.motion(1, 0f, 0f, 1f, -0.8f, 0f, 0f, 0f, 0f);
      int[] t0 = c.pad();
      check(t0[3] > 60 && t0[4] > 60 && c.stickTurnRate() == 0);
      c.setBodyTurn(true);
      t0 = c.pad();
      check(t0[3] == 0 && t0[4] > 60 && Math.abs(c.stickTurnRate() + CoreInput.STICK_TURN_RADIANS) < 1e-6f);
      c.motion(1, 0f, 0f, -0.5f, 0f, 0f, 0f, 0f, 0f);
      t0 = c.pad();
      check(t0[3] == 0 && t0[4] == 0 && c.stickTurnRate() > 0);
      c.motion(1, 0f, 0f, 1f, -0.8f, 0f, 1f, 0f, 0f);  // R held: the right stick aims (Controller aim with: Right Stick)
      t0 = c.pad();
      check(t0[1] > 60 && c.stickTurnRate() == 0);
      c.setControllerAim(CoreInput.CONTROLLER_AIM_LEFT);  // aiming with the left stick: the right stick stays the C stick
      t0 = c.pad();
      check(t0[3] > 60 && c.stickTurnRate() == 0);
      c.setControllerAim(CoreInput.CONTROLLER_AIM_RIGHT);
      c.motion(1, 0f, 0f, 1f, 0f, 0f, 0f, 0f, 0f);
      c.setMenu(true);  // the game's menus (the case turns the item with the C stick): as before
      t0 = c.pad();
      check(t0[3] > 60 && c.stickTurnRate() == 0);
      c.setMenu(false);
      c.setBodyTurn(false);
      t0 = c.pad();
      check(t0[3] > 60 && c.stickTurnRate() == 0);
      c.motion(1, 0f, 0f, 0f, 0f, 0f, 0f, 0f, 0f);
      c.pad();
      // not aiming: the left stick is the main stick as before
      c.motion(1, 0.5f, -0.6f, 0f, -0.8f, 0f, 0f, 0f, 0f);
      int[] q = c.pad();
      check(q[1] == Math.round(0.5f * 101f) && q[2] == Math.round(0.6f * 101f));
      check(c.moveStick()[0] == 0 && c.moveStick()[1] == 0);
      // R held: the right stick aims, the left stick's up and down is the C stick (zoom), nothing walks
      c.motion(1, 0.5f, -0.6f, 0f, -0.8f, 0f, 1f, 0f, 0f);
      q = c.pad();
      check(q[1] == 0 && q[2] == Math.round(0.8f * 101f) && q[3] == 0 && q[4] > 0);
      check(c.moveStick()[0] == 0 && c.moveStick()[1] == 0);
      // "Move and aim" on: not available while touch aiming is the move stick (the menu greys it out)
      c.setMoveAim(true);
      check(c.moveAimOption() && !c.moveAimActive());
      c.pad();
      check(c.moveStick()[0] == 0 && c.moveStick()[1] == 0);
      check(!CoreInput.moveAimAvailable(0, CoreInput.CONTROLLER_AIM_RIGHT));
      check(!CoreInput.moveAimAvailable(1, CoreInput.CONTROLLER_AIM_LEFT));
      check(CoreInput.moveAimAvailable(1, CoreInput.CONTROLLER_AIM_RIGHT));
      check(CoreInput.moveAimAvailable(2, CoreInput.CONTROLLER_AIM_RIGHT));
      // touch aiming by the touch area: available; R held, the left stick walks Leon (x right, y forward)
      c.setTouchAim(1);
      check(c.moveAimActive());
      q = c.pad();
      check(q[1] == 0 && q[2] == Math.round(0.8f * 101f));
      check(c.moveStick()[0] == 0.5f && Math.abs(c.moveStick()[1] - 0.6f) < 1e-6f);
      // R let go: the left stick is the main stick again, nothing walks
      c.motion(1, 0.5f, -0.6f, 0f, -0.8f, 0f, 0f, 0f, 0f);
      q = c.pad();
      check(q[1] == Math.round(0.5f * 101f) && c.moveStick()[0] == 0 && c.moveStick()[1] == 0);
      // the option off: aiming as without it
      c.setMoveAim(false);
      c.motion(1, 0.5f, -0.6f, 0f, -0.8f, 0f, 1f, 0f, 0f);
      c.pad();
      check(c.moveStick()[0] == 0 && c.moveStick()[1] == 0);
      // the touch controls with the touch C stick aiming: R held, the move stick walks, the C stick alone aims
      CoreInput t = new CoreInput();
      t.setControllerAim(CoreInput.CONTROLLER_AIM_RIGHT);
      t.setTouchAim(2);
      t.setMoveAim(true);
      t.touchButton(CoreInput.GC_R, true);
      t.touchStick(false, 0f, -1f);
      t.touchLook(0f, 0f, 0.5f, 0f);
      q = t.pad();
      check(q[1] == Math.round(0.5f * 101f) && q[2] == 0);
      check(t.moveStick()[0] == 0 && t.moveStick()[1] == 1f);
      // ... with the touch area aiming (by swipes): the main stick rests
      t.setTouchAim(1);
      q = t.pad();
      check(q[1] == 0 && q[2] == 0 && t.moveStick()[1] == 1f);
      t.touchButton(CoreInput.GC_R, false);
      q = t.pad();
      check(t.moveStick()[1] == 0);
      // the left stick aims by default (as before 1.1.5)
      CoreInput d = new CoreInput();
      d.motion(1, 0.5f, 0f, 0f, -0.8f, 0f, 1f, 0f, 0f);
      check(d.pad()[1] == Math.round(0.5f * 101f) && d.controllerAim() == CoreInput.CONTROLLER_AIM_LEFT);
    }
    // (1.3.10) held by an enemy (QTE_STRUGGLE): the left stick and the move keys are the main stick with the aim held too
    {
      final int held = CoreInput.GC_A | CoreInput.QTE_STRUGGLE;
      // keyboard and mouse, "Move and aim" on, the right mouse button held (R): A and D walk; held by an enemy they push
      // the main stick, and walk again after it
      CoreInput k = new CoreInput();
      k.setControllerAim(CoreInput.CONTROLLER_AIM_RIGHT);
      k.setTouchAim(1);
      k.setMoveAim(true);
      k.keyboardKey(5, com.ast.re4decomp.ActionMap.MOUSE_RIGHT, true);
      k.keyboardKey(5, 29, true);  // A
      int[] pads = k.pad();
      check(pads[1] == 0 && k.moveStick()[0] == -1f && (pads[0] & CoreInput.GC_R) != 0);
      k.setQtePrompt(held);
      check(k.qtePrompt() == CoreInput.GC_A && k.qtePromptBits() == held);
      pads = k.pad();
      check(pads[1] == -101 && k.moveStick()[0] == 0 && (pads[0] & CoreInput.GC_R) != 0);
      k.keyboardKey(5, 29, false);
      k.keyboardKey(5, 32, true);  // D
      check(k.pad()[1] == 101);
      // the action key counts as before
      k.keyboardKey(5, 33, true);
      check((k.pad()[0] & CoreInput.GC_A) != 0);
      k.keyboardKey(5, 33, false);
      k.setQtePrompt(0);
      check(k.qtePromptBits() == 0);
      pads = k.pad();
      check(pads[1] == 0 && k.moveStick()[0] == 1f);
      // another prompt (a mash of A): as before
      k.setQtePrompt(CoreInput.GC_A);
      pads = k.pad();
      check(pads[1] == 0 && k.moveStick()[0] == 1f);
      // a controller aiming with its right stick, R held: the left stick shakes, the right one too; without R as well
      for (int own = 0; own < 2; own++) {
        CoreInput c = new CoreInput();
        if (own == 1) {
          c.setControllerMap(com.ast.re4decomp.ActionMap.defaults(com.ast.re4decomp.ActionMap.KIND_CONTROLLER)
              .assign(com.ast.re4decomp.ActionMap.MAP, new int[] {106}));
          check(c.ownControllerMap());
        }
        c.setControllerAim(CoreInput.CONTROLLER_AIM_RIGHT);
        c.motion(1, -1f, 0f, 0f, 0f, 0f, 1f, 0f, 0f);
        check(c.pad()[1] == 0);
        c.setQtePrompt(held);
        check(c.pad()[1] == -101);
        c.motion(1, 0f, 0f, 1f, 0f, 0f, 1f, 0f, 0f);
        check(c.pad()[1] == 101);
        c.motion(1, 1f, 0f, 0f, 0f, 0f, 0f, 0f, 0f);
        check(c.pad()[1] == 101);
        c.setQtePrompt(0);
        c.motion(1, 0f, 0f, 1f, 0f, 0f, 1f, 0f, 0f);
        check(c.pad()[1] == 101);  // aims with it again
      }
      // the default aim (left stick): the right stick stays the C stick
      CoreInput d = new CoreInput();
      d.setQtePrompt(held);
      d.motion(1, 0f, 0f, 1f, 0f, 0f, 1f, 0f, 0f);
      pads = d.pad();
      check(pads[1] == 0 && pads[3] > 60);
      // the alternate controls with L2 held (aiming)
      CoreInput l2r2 = new CoreInput();
      l2r2.setAlternate(true);
      l2r2.motion(1, 1f, 0f, 0f, 0f, 1f, 0f, 0f, 0f);
      check(l2r2.pad()[1] == 0);
      l2r2.setQtePrompt(held);
      check(l2r2.pad()[1] == 101);
      // the touch controls, "Move and aim" by the touch area, R held (or latched): the move stick shakes
      CoreInput t = new CoreInput();
      t.setControllerAim(CoreInput.CONTROLLER_AIM_RIGHT);
      t.setTouchAim(1);
      t.setMoveAim(true);
      t.touchButton(CoreInput.GC_R, true);
      t.touchStick(false, -1f, 0f);
      check(t.pad()[1] == 0);
      t.setQtePrompt(held);
      check(t.pad()[1] == -101 && t.moveStick()[0] == 0);
      t.setQtePrompt(0);
      check(t.pad()[1] == 0 && t.moveStick()[0] == -1f);
    }
    {
      // (1.2.5, the project owner: every controller key free but the D-pad; A and B confirm and go back in the menus)
      final int ACTION = com.ast.re4decomp.ActionMap.ACTION, RUN = com.ast.re4decomp.ActionMap.RUN,
          FIRE = com.ast.re4decomp.ActionMap.FIRE, AIM = com.ast.re4decomp.ActionMap.AIM,
          INVENTORY = com.ast.re4decomp.ActionMap.INVENTORY, OPTIONS = com.ast.re4decomp.ActionMap.OPTIONS,
          APP_MENU = com.ast.re4decomp.ActionMap.APP_MENU;
      final int gA = CoreInput.GC_A, gB = CoreInput.GC_B, gX = CoreInput.GC_X, gL = CoreInput.GC_L,
          gR = CoreInput.GC_R;
      com.ast.re4decomp.ActionMap def = com.ast.re4decomp.ActionMap.defaults(com.ast.re4decomp.ActionMap.KIND_CONTROLLER);
      // the D-pad stays fixed; A, B, START, SELECT, L2, R2 take actions, a key taken swaps the two actions
      check(def.assign(ACTION, new int[] {UP}) == null && def.assign(FIRE, new int[] {R2, LEFT}) == null);
      com.ast.re4decomp.ActionMap own = def.assign(RUN, new int[] {A}).assign(FIRE, new int[] {R2, X});
      check(java.util.Arrays.equals(own.keys(ACTION), new int[] {B}) && java.util.Arrays.equals(own.keys(RUN), new int[] {A}));
      com.ast.re4decomp.ActionMap starts = def.assign(INVENTORY, new int[] {START});
      check(java.util.Arrays.equals(starts.keys(OPTIONS), new int[] {Y}));
      check(java.util.Arrays.equals(def.assign(APP_MENU, new int[] {B}).keys(RUN), new int[] {SELECT}));
      // a player's layout (GitHub #433: A runs, B acts, R2 + X fires, R2 + B reloads) in the game
      CoreInput m = new CoreInput();
      m.setControllerMap(own);
      m.key(1, A, true);
      check(m.pad()[0] == gB);
      m.key(1, A, false);
      m.key(1, B, true);
      check(m.pad()[0] == gA);
      m.key(1, B, false);
      m.key(1, R2, true);
      m.key(1, X, true);
      int[] r = m.pad();
      check((r[0] & (gR | gA)) == (gR | gA) && (r[0] & gX) == 0 && r[6] == 255);
      m.key(1, X, false);
      m.key(1, B, true);
      r = m.pad();
      check((r[0] & gB) != 0 && (r[0] & gA) == 0);  // R2 + B: reload, not the action
      m.key(1, B, false);
      m.key(1, R2, false);
      check(m.pad()[0] == 0);
      // ... and in a game menu A confirms, B goes back (the device's default)
      m.setMenu(true);
      m.key(1, A, true);
      check(m.pad()[0] == gA);
      m.key(1, A, false);
      m.key(1, B, true);
      check(m.pad()[0] == gB);
      m.key(1, B, false);
      m.setMenu(false);
      // START and Y swapped: the inventory on START, the options on Y
      m.setControllerMap(starts);
      m.key(1, START, true);
      check(m.pad()[0] == CoreInput.GC_Y);
      m.key(1, START, false);
      m.key(1, Y, true);
      check(m.pad()[0] == CoreInput.GC_START);
      m.key(1, Y, false);
      // the app's menu moved to L3: there in the game and in the menus (SELECT too, the default there); on A it is
      // the game's A in the menus (A confirms), the app's menu stays on SELECT there
      m.setControllerMap(def.assign(APP_MENU, new int[] {L3}));
      check(m.appFunctionOf(L3, false) == CoreInput.APP_MENU && m.appFunctionOf(SELECT, false) == CoreInput.APP_NONE);
      m.setMenu(true);
      check(m.appFunctionOf(L3, false) == CoreInput.APP_MENU && m.appFunctionOf(SELECT, false) == CoreInput.APP_MENU);
      m.setMenu(false);
      m.setControllerMap(def.assign(APP_MENU, new int[] {A}));
      check(m.appFunctionOf(A, false) == CoreInput.APP_MENU);
      m.setMenu(true);
      check(m.appFunctionOf(A, false) == CoreInput.APP_NONE && m.appFunctionOf(SELECT, false) == CoreInput.APP_MENU);
      m.setMenu(false);
      // quick-time prompts: the key that shows a button presses it alone, the mapped key of the action as well
      CoreInput q = new CoreInput();
      q.setControllerMap(def.assign(ACTION, new int[] {X}));  // the action on X, Ashley on A
      q.key(1, A, true);
      check(q.pad()[0] == gX);
      q.key(1, A, false);
      q.setQtePrompt(gA);
      check(q.qtePrompt() == gA);
      q.key(1, A, true);
      check(q.pad()[0] == gA);
      q.key(1, A, false);
      q.key(1, X, true);
      check(q.pad()[0] == gA);
      q.key(1, X, false);
      check(q.pad()[0] == 0);
      // a key held as the prompt comes up keeps its meaning until let go (no press of the prompt by a held key)
      q.setQtePrompt(0);
      q.key(1, A, true);
      check(q.pad()[0] == gX);
      q.setQtePrompt(gA);
      check(q.pad()[0] == gX);
      q.key(1, A, false);
      check(q.pad()[0] == 0);
      q.key(1, A, true);
      check(q.pad()[0] == gA);
      q.key(1, A, false);
      // A + B with A and B swapped in the mapping: each shows its own
      q.setQtePrompt(0);
      q.setControllerMap(own);
      q.setQtePrompt(gA | gB);
      q.key(1, A, true);
      q.key(1, B, true);
      check(q.pad()[0] == (gA | gB));
      q.key(1, A, false);
      check(q.pad()[0] == gB);
      q.key(1, B, false);
      // L + R with the aim moved to L1 (R2 has no action then): the triggers show L and R, L1 aims as mapped
      q.setQtePrompt(0);
      q.setControllerMap(def.assign(AIM, new int[] {L1}));
      q.key(1, R2, true);
      check((q.pad()[0] & gR) == 0);
      q.key(1, R2, false);
      q.setQtePrompt(gL | gR);
      q.key(1, L2, true);
      q.key(1, R2, true);
      r = q.pad();
      check((r[0] & (gL | gR)) == (gL | gR) && r[5] == 255 && r[6] == 255);
      q.key(1, R2, false);
      q.key(1, L1, true);
      check((q.pad()[0] & (gL | gR)) == (gL | gR));
      q.key(1, L1, false);
      q.key(1, L2, false);
      // the app's menu on A: during an A prompt A is the game's
      q.setQtePrompt(0);
      q.setControllerMap(def.assign(APP_MENU, new int[] {A}));
      q.setQtePrompt(gA);
      check(q.appFunctionOf(A, false) == CoreInput.APP_NONE);
      q.key(1, A, true);
      check(q.pad()[0] == gA);
      q.key(1, A, false);
      q.setQtePrompt(0);
      check(q.appFunctionOf(A, false) == CoreInput.APP_MENU);
      // without a mapping of its own nothing changes (the prompt's rule is the mapping's)
      CoreInput n = new CoreInput();
      n.setQtePrompt(gA | gB);
      n.key(1, A, true);
      check(n.pad()[0] == gA);
      n.key(1, A, false);
      n.key(1, R1, true);
      check(n.pad()[0] == CoreInput.GC_Z);
      n.key(1, R1, false);
      check(n.appFunctionOf(SELECT, false) == CoreInput.APP_MENU);
    }
    // (1.2.8) a player's report: next weapon on R1, previous on L1, the map on L3: the map opened by L3 closed only with
    // R1. In a game menu the mapped key of the map, the case or the options gives its button too, where the default has
    // no use for that key; keys the default uses keep their meaning there
    {
      ActionMap own = ActionMap.defaults(ActionMap.KIND_CONTROLLER)
          .assign(ActionMap.NEXT_WEAPON, new int[] {R1}).assign(ActionMap.PREV_WEAPON, new int[] {L1})
          .assign(ActionMap.MAP, new int[] {L3});
      CoreInput m = new CoreInput();
      m.setControllerMap(own);
      check(m.appFunctionOf(R1, false) == CoreInput.APP_NEXT_WEAPON && m.appFunctionOf(L1, false) == CoreInput.APP_PREV_WEAPON);
      check(m.key(1, L3, true));
      check(m.pad()[0] == CoreInput.GC_Z);  // in play: the map
      m.setMenu(true);
      check(m.pad()[0] == CoreInput.GC_Z);  // held over the switch: still Z (no new press)
      m.key(1, L3, false);
      check(m.pad()[0] == 0);
      check(m.key(1, L3, true));            // in the map: L3 closes it as R1 does
      check(m.pad()[0] == CoreInput.GC_Z);
      m.key(1, L3, false);
      m.key(1, R1, true);
      check(m.pad()[0] == CoreInput.GC_Z);  // the default's R1 too
      m.key(1, R1, false);
      m.key(1, L1, true);
      check(m.pad()[0] == 0);               // a weapon key does nothing in a menu
      m.key(1, L1, false);
      // the case on R3: R3 gives Y in a menu, not the graphics capture
      CoreInput c = new CoreInput();
      c.setControllerMap(ActionMap.defaults(ActionMap.KIND_CONTROLLER).assign(ActionMap.INVENTORY, new int[] {R3}));
      c.setMenu(true);
      check(c.appFunctionOf(R3, false) == CoreInput.APP_NONE);
      c.key(1, R3, true);
      check(c.pad()[0] == CoreInput.GC_Y);
      c.key(1, R3, false);
      // the map on X (the default's Ashley key): in a menu X stays X
      CoreInput x = new CoreInput();
      x.setControllerMap(ActionMap.defaults(ActionMap.KIND_CONTROLLER).assign(ActionMap.MAP, new int[] {X}));
      x.setMenu(true);
      x.key(1, X, true);
      check(x.pad()[0] == CoreInput.GC_X);
      x.key(1, X, false);
      // the alternate controls: their own layout, no mapping
      CoreInput alternate = new CoreInput();
      alternate.setControllerMap(own);
      alternate.setAlternate(true);
      alternate.setMenu(true);
      alternate.key(1, L3, true);
      check((alternate.pad()[0] & CoreInput.GC_Z) == 0);
      alternate.key(1, L3, false);
      // the keyboard: the map on N gives Z in a menu, M (the default's map key) as well
      CoreInput k = new CoreInput();
      final int keyN = 42, keyM = 41;
      k.setKeyboardMap(ActionMap.defaults(ActionMap.KIND_KEYBOARD).assign(ActionMap.MAP, new int[] {keyN}));
      k.setMenu(true);
      check(k.keyboardKey(5, keyN, true));
      check(k.pad()[0] == CoreInput.GC_Z);
      k.keyboardKey(5, keyN, false);
      k.keyboardKey(5, keyM, true);
      check(k.pad()[0] == CoreInput.GC_Z);
      k.keyboardKey(5, keyM, false);
      // without a mapping of its own: as before
      CoreInput n = new CoreInput();
      n.setMenu(true);
      check(!n.key(1, L3, true));
      check(n.pad()[0] == 0);
    }
    // (1.2.8, the project owner's decision 06.12.2026) "Minimap on/off", "Next grenade", "Previous grenade": the app's in
    // play (no GameCube button), nothing of the app's in a game menu (the default applies there); the keyboard and the
    // mouse's buttons alike
    {
      ActionMap own = ActionMap.defaults(ActionMap.KIND_CONTROLLER)
          .assign(ActionMap.MINIMAP, new int[] {L3}).assign(ActionMap.NEXT_GRENADE, new int[] {R1})
          .assign(ActionMap.PREV_GRENADE, new int[] {L1});
      CoreInput m = new CoreInput();
      m.setControllerMap(own);
      check(m.appFunctionOf(L3, false) == CoreInput.APP_MINIMAP);
      check(m.appFunctionOf(R1, false) == CoreInput.APP_NEXT_GRENADE && m.appFunctionOf(L1, false) == CoreInput.APP_PREV_GRENADE);
      m.key(1, L3, true);
      check(m.pad()[0] == 0);  // no button of the game
      m.key(1, L3, false);
      m.setMenu(true);
      check(m.appFunctionOf(L3, false) == CoreInput.APP_NONE && m.appFunctionOf(R1, false) == CoreInput.APP_NONE);
      m.key(1, R1, true);
      check(m.pad()[0] == CoreInput.GC_Z);  // the default's R1 in a menu
      m.key(1, R1, false);
      CoreInput k = new CoreInput();
      final int keyN = 42, keyG = 35;
      k.setKeyboardMap(ActionMap.defaults(ActionMap.KIND_KEYBOARD).assign(ActionMap.MINIMAP, new int[] {keyN})
          .assign(ActionMap.NEXT_GRENADE, new int[] {keyG})
          .assign(ActionMap.PREV_GRENADE, new int[] {ActionMap.MOUSE_BACK}));
      check(k.appFunctionOf(keyN, true) == CoreInput.APP_MINIMAP && k.appFunctionOf(keyG, true) == CoreInput.APP_NEXT_GRENADE);
      check(k.appFunctionOf(ActionMap.MOUSE_BACK, true) == CoreInput.APP_PREV_GRENADE);
      check(k.appFunctionOf(41, true) == CoreInput.APP_NONE);  // M, the map's key, stays the map's
    }
    // (1.2.10) a player's report, 10.12.2026: a PS2-style USB pad (" USB Gamepad " 0810:0001) sends only Android's
    // numbered buttons (KEYCODE_BUTTON_1 ..); mapped by hand everything worked in play, but in the game's menus (the
    // default there) no key confirmed Yes/No at the typewriter or the pick-up of pesetas and ammo. Its log: BUTTON_3 ->
    // GC A in play, "no function, not passed on" in the menu. A numbered button keeps its mapped button in the menus now
    {
      final int b1 = 188, b2 = 189, b3 = 190, b4 = 191, b5 = 192, b6 = 193, b7 = 194, b8 = 195, b10 = 197;
      ActionMap pad = ActionMap.defaults(ActionMap.KIND_CONTROLLER)
          .assign(ActionMap.ACTION, new int[] {b3}).assign(ActionMap.RUN, new int[] {b4})
          .assign(ActionMap.AIM, new int[] {b6}).assign(ActionMap.FIRE, new int[] {b6, b3})
          .assign(ActionMap.RELOAD, new int[] {b6, b4}).assign(ActionMap.KNIFE, new int[] {b5})
          .assign(ActionMap.SLASH, new int[] {b5, b3}).assign(ActionMap.ASHLEY, new int[] {b2})
          .assign(ActionMap.INVENTORY, new int[] {b1}).assign(ActionMap.MAP, new int[] {b8})
          .assign(ActionMap.OPTIONS, new int[] {b10}).assign(ActionMap.NEXT_WEAPON, new int[] {b7});
      CoreInput usb = new CoreInput();
      usb.setControllerMap(pad);
      // in play: as the player mapped them (and as before)
      check(usb.key(1, b3, true) && usb.pad()[0] == CoreInput.GC_A && usb.gcButton(b3) == CoreInput.GC_A);
      // the action at a pick-up opens the game's window with the key still held: no second press from the switch
      usb.setMenu(true);
      check(usb.pad()[0] == CoreInput.GC_A);
      usb.key(1, b3, false);
      check(usb.pad()[0] == 0);
      // pressed again: A confirms (until 1.2.9 nothing), the log names it
      check(usb.key(1, b3, true));
      check(usb.pad()[0] == CoreInput.GC_A && usb.gcButton(b3) == CoreInput.GC_A);
      usb.key(1, b3, false);
      check(usb.pad()[0] == 0);
      // B goes back, as Run's key in play
      check(usb.key(1, b4, true) && usb.pad()[0] == CoreInput.GC_B);
      usb.key(1, b4, false);
      // R and L as the triggers' end stop (the click and the full analog value)
      usb.key(1, b6, true);
      int[] r = usb.pad();
      check(r[0] == CoreInput.GC_R && r[6] == 255 && r[5] == 0);
      usb.key(1, b6, false);
      usb.key(1, b5, true);
      r = usb.pad();
      check(r[0] == CoreInput.GC_L && r[5] == 255 && r[6] == 0);
      usb.key(1, b5, false);
      // Ashley's X, the case's Y, the map's Z, the options' START
      usb.key(1, b2, true);
      check(usb.pad()[0] == CoreInput.GC_X);
      usb.key(1, b2, false);
      usb.key(1, b1, true);
      check(usb.pad()[0] == CoreInput.GC_Y && usb.gcButton(b1) == CoreInput.GC_Y);
      usb.key(1, b1, false);
      usb.key(1, b8, true);
      check(usb.pad()[0] == CoreInput.GC_Z);
      usb.key(1, b8, false);
      usb.key(1, b10, true);
      check(usb.pad()[0] == CoreInput.GC_START);
      usb.key(1, b10, false);
      // a key of the app (next weapon) does nothing in a menu
      check(!usb.key(1, b7, true) && usb.pad()[0] == 0 && usb.appFunctionOf(b7, false) == CoreInput.APP_NONE);
      usb.key(1, b7, false);
      // the hat stays the D-pad
      usb.motion(1, 0, 0, 0, 0, 0, 0, 0, -1f);
      check(usb.pad()[0] == CoreInput.GC_UP);
      usb.motion(1, 0, 0, 0, 0, 0, 0, 0, 0);
      // "Latch B": the kept B latches as the default's B does
      usb.setLatch(false, true);
      usb.key(1, b4, true);
      check(usb.pad()[0] == CoreInput.GC_B);
      usb.key(1, b4, false);
      check(usb.pad()[0] == CoreInput.GC_B);
      usb.key(1, b4, true);
      check(usb.pad()[0] == 0);
      usb.key(1, b4, false);
      usb.setLatch(false, false);
      check(usb.pad()[0] == 0);
      // back in play: the mapping
      usb.setMenu(false);
      usb.key(1, b6, true);
      usb.key(1, b3, true);
      r = usb.pad();
      check((r[0] & (CoreInput.GC_R | CoreInput.GC_A)) == (CoreInput.GC_R | CoreInput.GC_A));  // fire
      usb.key(1, b3, false);
      usb.key(1, b6, false);
      check(usb.pad()[0] == 0);
      // the alternate controls: their own layout, no mapping, in the menus as in play
      CoreInput usbAlt = new CoreInput();
      usbAlt.setControllerMap(pad);
      usbAlt.setAlternate(true);
      usbAlt.setMenu(true);
      check(!usbAlt.key(1, b3, true) && usbAlt.pad()[0] == 0);
      usbAlt.key(1, b3, false);
      // without a mapping of its own: nothing (the pad needs one in play as well)
      CoreInput none = new CoreInput();
      none.setMenu(true);
      check(!none.key(1, b3, true) && none.pad()[0] == 0);
      // a controller with A and B: unchanged, its keys without a default meaning keep nothing in the menus (L1 runs)
      CoreInput std = new CoreInput();
      std.setControllerMap(ActionMap.defaults(ActionMap.KIND_CONTROLLER).assign(ActionMap.RUN, new int[] {L1}));
      std.setMenu(true);
      std.key(1, L1, true);
      check(std.pad()[0] == 0);
      std.key(1, L1, false);
      std.key(1, B, true);
      check(std.pad()[0] == CoreInput.GC_B);
      std.key(1, B, false);
    }
    System.out.println("Core controller: layout, swap, alternate controls, free keys, sticks and triggers through "
        + "PADClamp, devices, button mapping, keyboard, stick dead zone and range, controller aim and move and aim, "
        + "every key free with A and B in the menus and the quick-time prompts (1.2.5), the mapped map, case and options "
        + "keys in the menus, the minimap's and the grenades' keys (1.2.8), a numbered USB pad's keys in the menus "
        + "(1.2.10): " + checks + " checks PASS");
  }
}
