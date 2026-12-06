package com.ast.re4decomp;

import android.content.Context;
import android.graphics.drawable.GradientDrawable;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.widget.TextView;

/**
 * A short note at the top of the screen over the game (1.2.8: "Minimap on" / "Minimap off" after the mapped key of
 * "Minimap on/off", the project owner's decision 06.12.2026): light words on a dark plate, top centre, for 1.5 seconds,
 * then they fade. In the language of the app's menu (the menu's own words). CoreActivity puts the view over the
 * picture, below the touch controls.
 */
final class ScreenNote {
  static final long SHOW_MS = 1500;
  static final int TEXT = 0xFFE8E8E8, PLATE = 0xB0101010;

  final TextView view;
  private final GradientDrawable plate = new GradientDrawable();
  private final Runnable hide;

  ScreenNote(Context c) {
    view = new TextView(c);
    view.setTextSize(TypedValue.COMPLEX_UNIT_SP, 16);
    view.setTextColor(TEXT);
    view.setGravity(Gravity.CENTER);
    view.setIncludeFontPadding(false);
    final float dp = c.getResources().getDisplayMetrics().density;
    plate.setColor(PLATE);
    plate.setCornerRadius(10 * dp);
    view.setBackground(plate);
    view.setPadding(Math.round(18 * dp), Math.round(9 * dp), Math.round(18 * dp), Math.round(9 * dp));
    view.setVisibility(View.GONE);
    hide = () -> view.animate().alpha(0f).setDuration(250).withEndAction(() -> {
      view.setVisibility(View.GONE);
      view.setAlpha(1f);
    });
  }

  /** The view's place in CoreActivity's frame: top centre, a little below the edge. */
  static android.widget.FrameLayout.LayoutParams place(Context c) {
    android.widget.FrameLayout.LayoutParams lp = new android.widget.FrameLayout.LayoutParams(
        android.widget.FrameLayout.LayoutParams.WRAP_CONTENT, android.widget.FrameLayout.LayoutParams.WRAP_CONTENT,
        Gravity.TOP | Gravity.CENTER_HORIZONTAL);
    lp.topMargin = Math.round(24 * c.getResources().getDisplayMetrics().density);
    return lp;
  }

  /** Shows `text` now, again for SHOW_MS. */
  void show(CharSequence text) {
    view.setText(text);
    view.animate().cancel();
    view.setAlpha(1f);
    view.setVisibility(View.VISIBLE);
    view.removeCallbacks(hide);
    view.postDelayed(hide, SHOW_MS);
  }
}
