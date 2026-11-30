package com.ast.re4decomp;

import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.text.style.ReplacementSpan;

/**
 * The Information HUD's battery (1.2.2, wish of the project owner, 30.11.2026: "den Akkustand als Akkusymbol mit
 * %-Stand darin"): a battery's outline in the HUD's colour, filled by its level, the % inside; green while plugged in
 * with a bolt before it, red at LOW and below. Drawn over the part's text ("78%", InfoHud.batteryText) in the HUD's
 * line, as large as its letters (the HUD's text size, any screen).
 */
final class BatteryIcon extends ReplacementSpan {
  static final int LOW = 15;
  static final int FILL = 0xFF8A8A8A, FILL_PLUGGED = 0xFF35A04A, FILL_LOW = 0xFFD8443A;

  private final int percent;
  private final boolean plugged;

  BatteryIcon(int percent, boolean plugged) {
    this.percent = Math.max(0, Math.min(100, percent));
    this.plugged = plugged;
  }

  /** The fill's colour: green plugged in, red at LOW % and below, else grey. */
  static int fill(int percent, boolean plugged) { return plugged ? FILL_PLUGGED : percent <= LOW ? FILL_LOW : FILL; }

  private Paint inner(Paint p) {
    Paint t = new Paint(Paint.ANTI_ALIAS_FLAG);
    t.setTypeface(Typeface.create(p.getTypeface(), Typeface.BOLD));
    t.setTextSize(p.getTextSize() * 0.78f);
    t.setColor(Color.WHITE);
    t.setShadowLayer(Math.max(1f, p.getTextSize() * 0.12f), 0, 0, Color.BLACK);
    return t;
  }

  private String label() { return percent + "%"; }

  /** The parts' widths for the text size `ts` and the inner text's width `tw`: bolt, body, nub. */
  private static float[] widths(float ts, float tw, boolean plugged) {
    float bolt = plugged ? ts * 0.55f : 0, body = tw + ts * 0.75f, nub = ts * 0.16f;
    return new float[] {bolt, body, nub};
  }

  @Override
  public int getSize(Paint paint, CharSequence text, int start, int end, Paint.FontMetricsInt fm) {
    if (fm != null) {
      Paint.FontMetricsInt m = paint.getFontMetricsInt();
      fm.ascent = m.ascent;
      fm.descent = m.descent;
      fm.top = m.top;
      fm.bottom = m.bottom;
      fm.leading = m.leading;
    }
    final float ts = paint.getTextSize();
    final float[] w = widths(ts, inner(paint).measureText(label()), plugged);
    return (int) Math.ceil(w[0] + w[1] + w[2] + ts * 0.1f);
  }

  @Override
  public void draw(Canvas canvas, CharSequence text, int start, int end, float x, int top, int y, int bottom,
      Paint paint) {
    final float ts = paint.getTextSize();
    final Paint t = inner(paint);
    final String label = label();
    final float tw = t.measureText(label);
    final float[] w = widths(ts, tw, plugged);
    final Paint.FontMetrics m = paint.getFontMetrics();
    final float mid = y + (m.ascent + m.descent) / 2f;
    final float h = (m.descent - m.ascent) * 0.95f;
    final float stroke = Math.max(1f, ts * 0.09f);
    final Paint line = new Paint(Paint.ANTI_ALIAS_FLAG);
    line.setColor(paint.getColor());
    if (plugged) {
      // the bolt before the battery
      final float bx = x, bw = w[0] * 0.8f, bt = mid - h * 0.5f, bh = h;
      Path bolt = new Path();
      bolt.moveTo(bx + bw * 0.62f, bt);
      bolt.lineTo(bx + bw * 0.05f, bt + bh * 0.58f);
      bolt.lineTo(bx + bw * 0.45f, bt + bh * 0.58f);
      bolt.lineTo(bx + bw * 0.32f, bt + bh);
      bolt.lineTo(bx + bw * 0.95f, bt + bh * 0.40f);
      bolt.lineTo(bx + bw * 0.55f, bt + bh * 0.40f);
      bolt.close();
      Paint b = new Paint(Paint.ANTI_ALIAS_FLAG);
      b.setColor(0xFFFFD54F);
      b.setStyle(Paint.Style.FILL);
      canvas.drawPath(bolt, b);
    }
    final float left = x + w[0], right = left + w[1];
    final RectF body = new RectF(left + stroke / 2, mid - h / 2, right - stroke / 2, mid + h / 2);
    final float r = h * 0.18f;
    // the fill by the level, inside the outline
    final float inset = stroke * 1.4f;
    final RectF fill = new RectF(body.left + inset, body.top + inset, body.right - inset, body.bottom - inset);
    fill.right = fill.left + fill.width() * percent / 100f;
    if (fill.width() > 0) {
      Paint f = new Paint(Paint.ANTI_ALIAS_FLAG);
      f.setColor(fill(percent, plugged));
      canvas.drawRoundRect(fill, r * 0.6f, r * 0.6f, f);
    }
    line.setStyle(Paint.Style.STROKE);
    line.setStrokeWidth(stroke);
    canvas.drawRoundRect(body, r, r, line);
    // the nub
    line.setStyle(Paint.Style.FILL);
    final float nh = h * 0.42f;
    canvas.drawRoundRect(new RectF(right, mid - nh / 2, right + w[2], mid + nh / 2), w[2] * 0.4f, w[2] * 0.4f, line);
    // the % inside, in the middle
    final Paint.FontMetrics im = t.getFontMetrics();
    canvas.drawText(label, left + (w[1] - tw) / 2f, mid - (im.ascent + im.descent) / 2f, t);
  }
}
