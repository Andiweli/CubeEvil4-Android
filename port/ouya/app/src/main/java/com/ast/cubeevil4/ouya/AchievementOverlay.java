package com.ast.cubeevil4.ouya;

import android.animation.Animator;
import android.animation.AnimatorListenerAdapter;
import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.text.TextPaint;
import android.text.TextUtils;
import android.view.View;
import android.view.ViewGroup;
import android.view.animation.AccelerateInterpolator;
import android.view.animation.DecelerateInterpolator;

import java.util.Locale;

/**
 * The overlay of an unlocked achievement (1.3.0-OUYA, the main app's 1.3.0 AchievementOverlay; the project owner's
 * decision of 11.12.2026: style B, the game look): a dark band over the top middle of the game's picture that fades out
 * to both sides, thin gold lines above and below it fading alike, the chalice (AchievementIcon) and three lines in a
 * slanted serif font (Droid Serif): "Achievement unlocked" in gold, the name large and light, its text. In 0.35 s from
 * above, 8 s still, out again in 0.35 s; OuyaActivity shows the next waiting one only after it. Its size follows the
 * picture's height (as the game's own words). For Arabic, Chinese, Hindi and Russian (Achievements.systemFont) the
 * device's own font, upright: the band stays, no letter becomes a box; right to left for Arabic (the chalice on the
 * right; Achievements.rightToLeft, Android 4.1 has no layout direction). The view takes no input.
 */
final class AchievementOverlay extends View {
    static final long IN_MS = 350, STAY_MS = 8000, OUT_MS = 350, POLL_MS = 250;
    /** Of the picture's height: the band's height and width, its gap to the picture's top. */
    static final float BAND_H = 0.15f, BAND_W = 1.2f, TOP = 0.03f;
    static final int GOLD = 0xffd9bd7a, LIGHT = 0xfff3ead6, SOFT = 0xffd6ccb8, BAND = 0xe0100e0c, LINE = 0xffc9a85e;

    private Bitmap icon;
    private String heading = "", name = "", text = "";
    private boolean system, rtl, showing;
    private final Paint band = new Paint(), line = new Paint(), picture = new Paint(Paint.FILTER_BITMAP_FLAG);
    private final TextPaint small = new TextPaint(Paint.ANTI_ALIAS_FLAG), big = new TextPaint(Paint.ANTI_ALIAS_FLAG);
    private Runnable done;
    private float hidden;

    AchievementOverlay(Context c) {
        super(c);
        setVisibility(GONE);
        setClickable(false);
        setFocusable(false);
        setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
    }

    /** Whether one is on the screen (rolling in, standing or rolling out). */
    boolean busy() { return showing; }

    private final Runnable rollOut = new Runnable() {
        @Override
        public void run() {
            animate().translationY(hidden).setDuration(OUT_MS).setInterpolator(new AccelerateInterpolator())
                    .setListener(new AnimatorListenerAdapter() {
                        @Override
                        public void onAnimationEnd(Animator a) {
                            animate().setListener(null);
                            finish();
                        }
                    }).start();
        }
    };

    /**
     * Shows `id` over the picture at (`x`, `y`) with `w` x `h` view pixels (the game's 16:9 box); `then` runs when it
     * has rolled out. `locale` the menu's language (the device's).
     */
    void show(int id, float x, float y, float w, float h, Locale locale, Runnable then) {
        Achievements.Def d = Achievements.def(id);
        if (d == null || w <= 0 || h <= 0) {
            if (then != null)
                then.run();
            return;
        }
        Context c = getContext();
        heading = c.getString(R.string.ingame_achievement_unlocked);
        name = c.getString(d.name);
        text = c.getString(d.text);
        icon = AchievementIcon.chalice(d.hard);
        system = Achievements.systemFont(locale);
        rtl = Achievements.rightToLeft(locale);
        done = then;
        final int bw = Math.round(Math.min(w, h * BAND_W)), bh = Math.round(h * BAND_H);
        ViewGroup.LayoutParams lp = getLayoutParams();
        if (lp != null && (lp.width != bw || lp.height != bh)) {
            lp.width = bw;
            lp.height = bh;
            setLayoutParams(lp);
        }
        setTranslationX(x + (w - bw) / 2f);
        final float shown = y + h * TOP;
        hidden = y - bh - 2f;
        setTranslationY(hidden);
        setContentDescription(heading + ": " + name + ". " + text);
        showing = true;
        setVisibility(VISIBLE);
        invalidate();
        removeCallbacks(rollOut);
        animate().setListener(null);
        animate().cancel();
        animate().translationY(shown).setDuration(IN_MS).setInterpolator(new DecelerateInterpolator())
                .setListener(new AnimatorListenerAdapter() {
                    @Override
                    public void onAnimationEnd(Animator a) {
                        animate().setListener(null);
                        postDelayed(rollOut, STAY_MS);
                    }
                }).start();
        announceForAccessibility(getContentDescription());
    }

    /** Off at once (the game gone, the activity ending); `then` is not run. */
    void reset() {
        removeCallbacks(rollOut);
        animate().setListener(null);
        animate().cancel();
        showing = false;
        done = null;
        setVisibility(GONE);
    }

    private void finish() {
        showing = false;
        setVisibility(GONE);
        Runnable then = done;
        done = null;
        if (then != null)
            then.run();
    }

    @Override
    protected void onDraw(Canvas c) {
        draw(c, getWidth(), getHeight(), icon, heading, name, text, system, rtl, band, line, picture, small, big);
    }

    /**
     * The band into `c` with `w` x `h` pixels (onDraw; the tests' pictures draw it the same way without a view).
     */
    static void draw(Canvas c, float w, float h, Bitmap icon, String heading, String name, String text, boolean system,
            boolean rtl, Paint band, Paint line, Paint picture, TextPaint small, TextPaint big) {
        if (w <= 0 || h <= 0)
            return;
        // the band: dark in the middle, fading out to both sides
        band.setShader(new LinearGradient(0f, 0f, w, 0f, new int[] {0x00100e0c, BAND, BAND, 0x00100e0c},
                new float[] {0f, .2f, .8f, 1f}, Shader.TileMode.CLAMP));
        c.drawRect(0f, 0f, w, h, band);
        // the gold lines above and below, fading alike
        line.setShader(new LinearGradient(0f, 0f, w, 0f, new int[] {0x00c9a85e, LINE, LINE, 0x00c9a85e},
                new float[] {0f, .25f, .75f, 1f}, Shader.TileMode.CLAMP));
        final float stroke = Math.max(1f, h * .012f);
        c.drawRect(0f, 0f, w, stroke, line);
        c.drawRect(0f, h - stroke, w, h, line);
        // the chalice (66 x 48 on the disc) as high as 72 % of the band
        final float iconH = h * .72f;
        final float iconW = icon == null ? 0f : iconH * icon.getWidth() / icon.getHeight();
        final float gap = h * .14f;
        Typeface regular = system ? Typeface.create(Typeface.DEFAULT, Typeface.NORMAL)
                : Typeface.create(Typeface.SERIF, Typeface.ITALIC);
        Typeface bold = system ? Typeface.create(Typeface.DEFAULT, Typeface.BOLD)
                : Typeface.create(Typeface.SERIF, Typeface.BOLD_ITALIC);
        small.setTypeface(regular);
        big.setTypeface(bold);
        float smallSize = h * .19f, bigSize = h * .29f;
        small.setTextSize(smallSize);
        big.setTextSize(bigSize);
        // the text's room: the band without its faded ends, the chalice and the gap
        final float room = w * .64f - iconW - gap;
        float widest = Math.max(big.measureText(name), Math.max(small.measureText(heading), small.measureText(text)));
        if (widest > room && widest > 0f) {
            float k = Math.max(.6f, room / widest);
            smallSize *= k;
            bigSize *= k;
            small.setTextSize(smallSize);
            big.setTextSize(bigSize);
        }
        final String h1 = ellipsize(heading, small, room), h2 = ellipsize(name, big, room),
                h3 = ellipsize(text, small, room);
        widest = Math.max(big.measureText(h2), Math.max(small.measureText(h1), small.measureText(h3)));
        final float group = iconW + gap + widest;
        final float left = (w - group) / 2f;
        // the lines' baselines: three rows in the band's middle
        final float total = smallSize * 1.25f + bigSize * 1.2f + smallSize * 1.25f;
        final float top = (h - total) / 2f;
        final float b1 = top + smallSize, b2 = b1 + bigSize * 1.2f, b3 = b2 + smallSize * 1.3f;
        final float iconLeft = rtl ? left + widest + gap : left, textLeft = rtl ? left : left + iconW + gap;
        if (icon != null)
            c.drawBitmap(icon, null, new RectF(iconLeft, (h - iconH) / 2f, iconLeft + iconW, (h + iconH) / 2f),
                    picture);
        small.setShadowLayer(smallSize * .15f, 0f, smallSize * .06f, 0xe6000000);
        big.setShadowLayer(bigSize * .15f, 0f, bigSize * .06f, 0xe6000000);
        small.setColor(GOLD);
        drawLine(c, h1, small, textLeft, widest, b1, rtl);
        big.setColor(LIGHT);
        drawLine(c, h2, big, textLeft, widest, b2, rtl);
        small.setColor(SOFT);
        drawLine(c, h3, small, textLeft, widest, b3, rtl);
    }

    /** A line at the text block's start (its right edge in a right-to-left language). */
    private static void drawLine(Canvas c, String s, TextPaint p, float left, float width, float baseline,
            boolean rtl) {
        float x = rtl ? left + width - p.measureText(s) : left;
        c.drawText(s, x, baseline, p);
    }

    private static String ellipsize(String s, TextPaint p, float width) {
        return TextUtils.ellipsize(s, p, Math.max(1f, width), TextUtils.TruncateAt.END).toString();
    }
}
