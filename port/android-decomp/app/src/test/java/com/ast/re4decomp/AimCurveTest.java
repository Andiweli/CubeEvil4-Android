package com.ast.re4decomp;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.annotation.Config;

/**
 * "Aim curve" (1.2.4, the project owner's choice from GitHub issue 417): the aiming stick on a curve on the game's own
 * scale (CoreInput.aimCurve): the SDK's PADClamp takes 15 off each axis and clamps to an octagon (72 straight), and the
 * game turns the aim by the value it leaves. Small pushes turn slower, the full push as before, the dead zone stays, the
 * slowest turn stays 1; pad() curves only the aiming stick while L or R is held, and only with the switch on.
 */
@RunWith(org.robolectric.RobolectricTestRunner.class)
@Config(sdk = 33, application = android.app.Application.class)
public class AimCurveTest {
  /** The game's value of one axis as pad() sends it (raw = round(v * MAIN_RAW)) after PADClamp's dead zone. */
  private static int game(float v) {
    int raw = Math.abs(Math.round(v * CoreInput.MAIN_RAW));
    return Math.max(0, raw - 15);
  }

  private static float stick(int gameValue) { return (gameValue + 15) / CoreInput.MAIN_RAW; }

  @Test public void theDeadZoneAndTheFullPushStayAsTheyAre() {
    assertArrayEquals(new float[] {0f, 0f}, CoreInput.aimCurve(0f, 0f), 0f);
    assertArrayEquals(new float[] {0.1f, -0.12f}, CoreInput.aimCurve(0.1f, -0.12f), 0f);
    assertArrayEquals(new float[] {1f, 0f}, CoreInput.aimCurve(1f, 0f), 0f);
    assertArrayEquals(new float[] {0f, -1f}, CoreInput.aimCurve(0f, -1f), 0f);
    assertArrayEquals(new float[] {0.7071f, 0.7071f}, CoreInput.aimCurve(0.7071f, 0.7071f), 0f);
    // at the octagon's edge straight (72 past the dead zone) and past it
    assertEquals(72, game(CoreInput.aimCurve(stick(72), 0f)[0]));
    assertEquals(72, Math.min(72, game(CoreInput.aimCurve(0.95f, 0f)[0])));
  }

  @Test public void halfWayTurnsAQuarterAsFastAndTheSlowestTurnStays() {
    // 36 of 72 past the dead zone: (36 / 72)^2 * 72 = 18
    assertEquals(18, game(CoreInput.aimCurve(stick(36), 0f)[0]));
    assertEquals(-18, -game(CoreInput.aimCurve(-stick(36), 0f)[0]));
    assertTrue(CoreInput.aimCurve(-stick(36), 0f)[0] < 0f);
    // just past the dead zone: still the game's slowest turn, not nothing
    assertEquals(1, game(CoreInput.aimCurve(stick(1), 0f)[0]));
    assertEquals(1, game(CoreInput.aimCurve(0f, stick(5))[1]));
    // three quarters: 54 -> 40.5 (rounded either way)
    int threeQuarters = game(CoreInput.aimCurve(stick(54), 0f)[0]);
    assertTrue(String.valueOf(threeQuarters), threeQuarters == 40 || threeQuarters == 41);
  }

  @Test public void neverFasterThanBeforeAndAlwaysGrowing() {
    int last = 0;
    for (int raw = 0; raw <= 101; raw++) {
      float v = raw / CoreInput.MAIN_RAW;
      int before = Math.min(72, game(v)), now = Math.min(72, game(CoreInput.aimCurve(v, 0f)[0]));
      assertTrue("raw " + raw + ": " + now + " > " + before, now <= before);
      assertTrue("raw " + raw + ": " + now + " < " + last, now >= last);
      if (before > 0) assertTrue("raw " + raw + " moves", now >= 1);
      last = now;
    }
    assertEquals(72, last);
  }

  @Test public void aDiagonalKeepsItsDirection() {
    // 30 and 20 past the dead zone: the curve shortens both alike
    float[] c = CoreInput.aimCurve(stick(30), -stick(20));
    float gx = c[0] * CoreInput.MAIN_RAW - 15, gy = -c[1] * CoreInput.MAIN_RAW - 15;
    assertEquals(1.5f, gx / gy, 0.01f);
    assertTrue(gx < 30f && gy < 20f && c[1] < 0f);
  }

  @Test public void padCurvesTheAimingStickOnlyWhileAWeaponIsReadyAndTheSwitchIsOn() {
    CoreInput input = new CoreInput();
    final int pad = 7;
    float half = stick(36);
    // no weapon ready: the left stick walks, as before
    input.setAimCurve(true);
    input.motion(pad, half, 0f, 0f, 0f, 0f, 0f, 0f, 0f);
    assertEquals(51, input.pad()[1]);
    // R held: the left stick aims (the default "Controller aim with: Left stick"), on the curve
    input.motion(pad, half, 0f, 0f, 0f, 0f, 1f, 0f, 0f);
    assertEquals(33, input.pad()[1]);
    // the switch off: as before
    input.setAimCurve(false);
    assertEquals(51, input.pad()[1]);
    // the right stick aiming ("Controller aim with: Right Stick"): it is curved, the C stick (the scope's zoom) is not
    input.setAimCurve(true);
    input.setControllerAim(CoreInput.CONTROLLER_AIM_RIGHT);
    input.motion(pad, 0f, -0.5f, half, 0f, 0f, 1f, 0f, 0f);
    int[] p = input.pad();
    assertEquals(33, p[1]);
    assertEquals(Math.round(0.5f * CoreInput.C_RAW), p[4]);
  }
}
