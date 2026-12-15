package com.ast.cubeevil4.ouya;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.view.View;
import android.widget.Button;

/**
 * The achievements' own views in the menu (1.3.0-OUYA, the main app's AchievementViews; OuyaMenu: the main page's
 * entry, the list page): a progress bar and the main page's button with the bar inside it. Right to left by the
 * language (Achievements.rightToLeft; Android 4.1 has no layout direction).
 */
final class AchievementViews {
    private AchievementViews() {}

    static final int TRACK = 0xff343d35, FILL = 0xffd7bc7d, FILL_DONE = 0xffc9a85e;  // FILL: the 1.3.3 gold again (1.3.4-OUYA: 0xffe4b882)

    /** A bar from 0 to 1: the track dark, the part done gold; rounded. */
    static final class Bar extends View {
        private float fraction;
        private final boolean rtl;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final RectF r = new RectF();

        Bar(Context c, boolean rtl) {
            super(c);
            this.rtl = rtl;
            setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
        }

        void set(float f) {
            fraction = Math.max(0f, Math.min(1f, f));
            invalidate();
        }

        @Override
        protected void onDraw(Canvas c) {
            drawBar(c, paint, r, 0f, 0f, getWidth(), getHeight(), fraction, rtl);
        }
    }

    /** A bar into `c` at (`x`, `y`) with `w` x `h` pixels; right to left from the right edge. */
    static void drawBar(Canvas c, Paint p, RectF r, float x, float y, float w, float h, float fraction, boolean rtl) {
        if (w <= 0 || h <= 0)
            return;
        float radius = h / 2f;
        p.setStyle(Paint.Style.FILL);
        p.setColor(TRACK);
        r.set(x, y, x + w, y + h);
        c.drawRoundRect(r, radius, radius, p);
        if (fraction <= 0f)
            return;
        float done = Math.max(h, w * fraction);
        p.setColor(fraction >= 1f ? FILL_DONE : FILL);
        if (rtl)
            r.set(x + w - done, y, x + w, y + h);
        else
            r.set(x, y, x + done, y + h);
        c.drawRoundRect(r, radius, radius, p);
    }

    /** The main page's button: the chalice, "Achievements ›", the count and the last one, and the bar along its bottom
     *  inside the padding. OuyaMenu styles it as its other buttons. */
    static final class Entry extends Button {
        private float fraction;
        private final boolean rtl;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final RectF r = new RectF();
        private final float barHeight, barGap;

        Entry(Context c, boolean rtl) {
            super(c);
            this.rtl = rtl;
            float density = c.getResources().getDisplayMetrics().density;
            barHeight = 5 * density;
            barGap = 10 * density;
        }

        void set(float f) {
            fraction = Math.max(0f, Math.min(1f, f));
            invalidate();
        }

        /** The bottom padding the bar needs. */
        int barRoom() { return Math.round(barHeight + 2 * barGap); }

        @Override
        protected void onDraw(Canvas c) {
            super.onDraw(c);
            float left = getPaddingLeft(), right = getWidth() - getPaddingRight();
            float y = getHeight() - barGap - barHeight;
            drawBar(c, paint, r, left, y, right - left, barHeight, fraction, rtl);
        }
    }
}
