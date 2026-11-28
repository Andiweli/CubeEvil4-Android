package com.ast.cubeevil4.ouya;

import android.content.Context;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.widget.TextView;

/**
 * "Quick weapon switch" (1.2.0-OUYA, the main app's QuickWeaponLabel of 1.1.7, for Android 4.1): after a switch the new
 * weapon's name and its place in the case's order ("‹  Red9  ›   2/5") to the left of the life gauge in the bottom right
 * corner of the game's picture, its bottom on the gauge's lowest line, for 1.5 seconds; in the colour of the player's
 * name on the gauge. OuyaActivity asks the core every 100 ms while the switch is on and hands the state over (update);
 * a new count of switches shows the label. No touch controls to keep clear of here (the OUYA has none; a phone's sit
 * at the screen's sides, the label beside the gauge).
 */
final class OuyaQuickWeaponLabel {
    static final long SHOW_MS = 1500, POLL_MS = 100;
    // the main app's colours: the player's name on the gauge, the place a little darker, a dark plate, a soft edge
    static final int NAME = 0xFF969688, PLACE = 0xFF7A7A6E, PLATE = 0x99101010, SHADOW = 0xE6000000;
    /** The text's size and the gap to the gauge, of the picture's height (the gauge's own words: "Leon" ~3 %). */
    static final float SIZE = 0.042f, GAP = 0.015f;

    final TextView view;
    private int seen = -1;
    private final GradientDrawable plate = new GradientDrawable();
    private final Runnable hide = new Runnable() {
        @Override
        public void run() {
            view.setVisibility(View.GONE);
        }
    };

    OuyaQuickWeaponLabel(Context c) {
        view = new TextView(c);
        view.setTextSize(TypedValue.COMPLEX_UNIT_SP, 17);
        // the game's words on the gauge: bold, slanted, with serifs
        view.setTypeface(Typeface.create(Typeface.SERIF, Typeface.BOLD_ITALIC));
        view.setTextColor(NAME);
        view.setGravity(Gravity.CENTER);
        view.setIncludeFontPadding(false);
        plate.setColor(PLATE);
        view.setBackgroundDrawable(plate);
        view.setVisibility(View.GONE);
    }

    /** The label's text: "‹  name  ›   place/count" (the place only with a count). */
    static CharSequence text(String name, int place, int count) {
        String s = "‹  " + name + "  ›";
        if (count <= 0 || place <= 0)
            return s;
        android.text.SpannableString t = new android.text.SpannableString(s + "   " + place + "/" + count);
        t.setSpan(new android.text.style.ForegroundColorSpan(PLACE), s.length(), t.length(), 0);
        t.setSpan(new android.text.style.RelativeSizeSpan(0.75f), s.length(), t.length(), 0);
        return t;
    }

    /**
     * The core's state: `serial` the switches done; a new one shows `name` (its place, the case's count) to the left of
     * the life gauge, whose left end and lowest line are at `gaugeLeft`, `gaugeBottom` (window pixels; below 0 when the
     * core does not know them: then above the gauge's corner), the picture at (`x`, `y`) with `w` x `h` pixels.
     */
    void update(int serial, String name, int place, int count, float x, float y, float w, float h, float gaugeLeft,
            float gaugeBottom) {
        boolean fresh = seen >= 0 && serial != seen && name != null && name.length() > 0;
        seen = serial;
        if (fresh)
            show(name, place, count, x, y, w, h, gaugeLeft, gaugeBottom);
    }

    private void show(String name, int place, int count, float x, float y, float w, float h, float gaugeLeft,
            float gaugeBottom) {
        final float size = Math.max(10f, h * SIZE), gap = h * GAP;
        view.setTextSize(TypedValue.COMPLEX_UNIT_PX, size);
        view.setShadowLayer(size * 0.12f, size * 0.04f, size * 0.05f, SHADOW);
        plate.setCornerRadius(size * 0.3f);
        view.setPadding(Math.round(size * 0.45f), Math.round(size * 0.12f), Math.round(size * 0.45f),
                Math.round(size * 0.16f));
        view.setText(text(name, place, count));
        view.setVisibility(View.VISIBLE);
        view.measure(View.MeasureSpec.UNSPECIFIED, View.MeasureSpec.UNSPECIFIED);
        final boolean known = gaugeLeft >= 0 && gaugeBottom >= 0;
        // without the core's gauge: the corner's place of the 16:9 picture (the gauge's left end at 77 % of the width,
        // its lowest line at 96 % of the height)
        final float right = (known ? gaugeLeft : x + w - h * 0.43f) - gap, bottom = known ? gaugeBottom : y + h * 0.96f;
        final float lw = view.getMeasuredWidth(), lh = view.getMeasuredHeight();
        view.setTranslationX(Math.max(x, right - lw));
        view.setTranslationY(bottom - lh);
        view.removeCallbacks(hide);
        view.postDelayed(hide, SHOW_MS);
    }

    /** Off: nothing shown, the next state starts the count anew. */
    void reset() {
        seen = -1;
        view.removeCallbacks(hide);
        view.setVisibility(View.GONE);
    }
}
