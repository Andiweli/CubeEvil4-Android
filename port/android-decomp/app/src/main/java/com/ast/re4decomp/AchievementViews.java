package com.ast.re4decomp;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.widget.Button;
import android.view.View;

/**
 * The achievements' own views in the app menu (1.3.0, CoreMenu: the main page's section, the list page): a progress
 * bar and the main page's button with the bar inside it.
 */
final class AchievementViews {
  private AchievementViews() {}

  static final int TRACK = 0xff343d35, FILL = CoreMenu.GOLD, FILL_DONE = 0xffc9a85e;

  /** A bar from 0 to 1: the track dark, the part done gold; rounded. */
  static final class Bar extends View {
    private float fraction;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF r = new RectF();

    Bar(Context c) {
      super(c);
      setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
    }

    void set(float f) {
      fraction = Math.max(0f, Math.min(1f, f));
      invalidate();
    }

    float fraction() { return fraction; }

    @Override protected void onDraw(Canvas c) {
      drawBar(c, paint, r, 0f, 0f, getWidth(), getHeight(), fraction, getLayoutDirection() == LAYOUT_DIRECTION_RTL);
    }
  }

  /** A bar into `c` at (`x`, `y`) with `w` x `h` pixels; right to left from the right edge. */
  static void drawBar(Canvas c, Paint p, RectF r, float x, float y, float w, float h, float fraction, boolean rtl) {
    if (w <= 0 || h <= 0) return;
    float radius = h / 2f;
    p.setStyle(Paint.Style.FILL);
    p.setColor(TRACK);
    r.set(x, y, x + w, y + h);
    c.drawRoundRect(r, radius, radius, p);
    if (fraction <= 0f) return;
    float done = Math.max(h, w * fraction);
    p.setColor(fraction >= 1f ? FILL_DONE : FILL);
    if (rtl) r.set(x + w - done, y, x + w, y + h); else r.set(x, y, x + done, y + h);
    c.drawRoundRect(r, radius, radius, p);
  }

  /** The main page's button (CoreMenu.style): the chalice, "Achievements ›", the count and the last one, and the bar
   *  along its bottom inside the padding. */
  static final class Entry extends Button {
    private float fraction;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF r = new RectF();
    private final float barHeight, barGap;

    Entry(Context c) {
      super(c);
      float density = c.getResources().getDisplayMetrics().density;
      barHeight = 5 * density;
      barGap = 10 * density;
    }

    void set(float f) {
      fraction = Math.max(0f, Math.min(1f, f));
      invalidate();
    }

    float fraction() { return fraction; }

    /** The bottom padding the bar needs (CoreMenu sets it with the others). */
    int barRoom() { return Math.round(barHeight + 2 * barGap); }

    @Override protected void onDraw(Canvas c) {
      super.onDraw(c);
      float left = getPaddingLeft(), right = getWidth() - getPaddingRight();
      float y = getHeight() - barGap - barHeight;
      drawBar(c, paint, r, left, y, right - left, barHeight, fraction, getLayoutDirection() == LAYOUT_DIRECTION_RTL);
    }
  }
}
