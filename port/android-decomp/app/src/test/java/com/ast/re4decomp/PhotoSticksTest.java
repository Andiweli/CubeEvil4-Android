package com.ast.re4decomp;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.annotation.Config;

/**
 * Photo mode's free camera gets a controller's sticks as they stand (1.3.5, the project owner's test of 15.12.2026: the
 * right stick no longer turned it sideways). Since 1.2.2 "Turn Leon with mouse / look area" takes the right stick's x
 * for Leon's turn while no weapon is ready (CoreInput.stickTurnRate); photo mode reads the pad itself (PhotoMode), so
 * the camera got nothing to the sides. With CoreInput.setPhotoMode the stick, L and R are the controller's again.
 */
@RunWith(org.robolectric.RobolectricTestRunner.class)
@Config(sdk = 33, application = android.app.Application.class)
public class PhotoSticksTest {
  private static final int PAD = 7;

  @Test public void turnLeonTookTheRightStickSidewaysAndPhotoModeGetsItBack() {
    CoreInput input = new CoreInput();
    input.setBodyTurn(true);
    input.motion(PAD, 0f, 0f, 1f, 0.5f, 0f, 0f, 0f, 0f);
    int[] game = input.pad();
    assertEquals("in the game the right stick's x turns Leon", 0, game[3]);
    assertTrue("... a turn", input.stickTurnRate() != 0f);
    input.setPhotoMode(true);
    int[] photo = input.pad();
    assertEquals("photo mode: the right stick's x turns the camera", Math.round(CoreInput.C_RAW), photo[3]);
    assertEquals("... and its y tilts it as before", game[4], photo[4]);
    assertEquals("no turn of Leon meanwhile", 0f, input.stickTurnRate(), 0f);
    input.setPhotoMode(false);
    assertEquals("after photo mode: Leon's again", 0, input.pad()[3]);
  }

  @Test public void latchedOrAimingTriggersLeaveTheSticksAlone() {
    CoreInput input = new CoreInput();
    input.setLatch(true, false);
    input.setControllerAim(CoreInput.CONTROLLER_AIM_RIGHT);
    input.setPhotoMode(true);
    // R2 pressed and let go (a camera effect): no latch, the right stick stays the camera's
    input.motion(PAD, 0f, 0f, 0f, 0f, 0f, 1f, 0f, 0f);
    assertTrue("R while held", (input.pad()[0] & CoreInput.GC_R) != 0 || input.pad()[6] > 127);
    input.motion(PAD, 0.5f, 0f, -1f, 0f, 0f, 0f, 0f, 0f);
    int[] p = input.pad();
    assertEquals("R not latched", 0, p[6]);
    assertEquals("the left stick moves", Math.round(0.5f * CoreInput.MAIN_RAW), p[1]);
    assertEquals("the right stick turns", -Math.round(CoreInput.C_RAW), p[3]);
    // a second press: again an edge (with the latch every second press did nothing)
    input.motion(PAD, 0f, 0f, 0f, 0f, 0f, 1f, 0f, 0f);
    assertTrue(input.pad()[6] > 127);
  }
}
