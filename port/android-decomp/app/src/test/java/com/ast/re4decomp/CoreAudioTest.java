package com.ast.re4decomp;

import static org.junit.Assert.assertEquals;

import android.media.AudioAttributes;
import android.media.AudioFormat;
import android.media.AudioManager;
import android.media.AudioTrack;
import java.util.ArrayList;
import java.util.List;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.annotation.Config;

/**
 * The sound thread of Android 7 (1.3.7): before Android 8 the track gets a position period of 100 ms (3200 frames at
 * 32 kHz) after play(), so that the system's AudioTrack thread sleeps instead of spinning on a core (the overflow of
 * its "endless" wait on 32-bit Android 7); from Android 8 on nothing is set. API 24 (Android 7.0) and 27 (the Android 8
 * framework Robolectric has here; the rule is "below 26").
 */
@RunWith(org.robolectric.RobolectricTestRunner.class)
@Config(application = android.app.Application.class)
public class CoreAudioTest {
  /** A track that notes the position periods asked for. */
  static final class Track extends AudioTrack {
    final List<Integer> periods = new ArrayList<>();

    Track() {
      super(new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_GAME).build(),
          new AudioFormat.Builder().setSampleRate(32000).setChannelMask(AudioFormat.CHANNEL_OUT_STEREO)
              .setEncoding(AudioFormat.ENCODING_PCM_16BIT).build(),
          4096, AudioTrack.MODE_STREAM, AudioManager.AUDIO_SESSION_ID_GENERATE);
    }

    @Override public int setPositionNotificationPeriod(int periodInFrames) {
      periods.add(periodInFrames);
      return AudioTrack.SUCCESS;
    }
  }

  @Test public void theRuleIsBelowAndroid8() {
    assertEquals(3200, CoreAudio.positionPeriodFrames(21));
    assertEquals(3200, CoreAudio.positionPeriodFrames(24));
    assertEquals(3200, CoreAudio.positionPeriodFrames(25));
    assertEquals(0, CoreAudio.positionPeriodFrames(26));
    assertEquals(0, CoreAudio.positionPeriodFrames(36));
  }

  @Config(sdk = 24)
  @Test public void android7GetsAPositionPeriod() {
    final Track track = new Track();
    CoreAudio.calmTrackThread(track);
    assertEquals(1, track.periods.size());
    assertEquals(3200, (int) track.periods.get(0));
    track.release();
  }

  @Config(sdk = 27)
  @Test public void android8AndLaterGetNone() {
    final Track track = new Track();
    CoreAudio.calmTrackThread(track);
    assertEquals(0, track.periods.size());
    track.release();
  }
}
