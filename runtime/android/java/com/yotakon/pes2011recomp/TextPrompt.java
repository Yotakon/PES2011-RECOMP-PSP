/* El teclado de la PSP (runtime/common/osk.c) como diálogo de Android con el teclado del teléfono.
 * Tomado de la base upstream. La respuesta vuelve por done(), método nativo que registra main.c. */
package com.yotakon.pes2011recomp;

import android.app.Activity;
import android.app.Dialog;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.text.InputFilter;
import android.text.InputType;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.WindowManager;
import android.view.inputmethod.EditorInfo;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.TextView;

public final class TextPrompt {
    private static native void done(boolean ok, String text);

    private static boolean answered;

    /* Colores del menú de partidas (savemenu.c). */
    private static final int GREEN = 0xFF18C64A, PANEL = 0xFF212121, ROW = 0xFF181818, EDGE = 0xFF101010,
                             WHITE = 0xFFE7E7E7, DIM = 0xFF9C9C9C;

    /* Un panel arriba del todo, bajo: en horizontal el teclado del teléfono ocupa dos tercios de la
     * pantalla y lo que se escribe tiene que quedar a la vista. */
    public static void show(final Activity activity, final String title, final String initial, final int max) {
        activity.runOnUiThread(() -> {
            answered = false;
            final boolean es = "es".equals(java.util.Locale.getDefault().getLanguage());
            final float dp = activity.getResources().getDisplayMetrics().density;
            final Dialog dialog = new Dialog(activity, android.R.style.Theme_Translucent_NoTitleBar_Fullscreen);

            final TextView head = new TextView(activity);
            head.setText(title.isEmpty() ? (es ? "Nombre" : "Name") : title);
            head.setTextColor(WHITE);
            head.setTextSize(15);
            head.setSingleLine(true);
            head.setTypeface(Typeface.DEFAULT_BOLD);

            final EditText field = new EditText(activity);
            field.setSingleLine(true);
            field.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
            field.setImeOptions(EditorInfo.IME_ACTION_DONE | EditorInfo.IME_FLAG_NO_EXTRACT_UI);
            field.setFilters(filters(max));
            field.setTextColor(WHITE);
            field.setTextSize(18);
            field.setHighlightColor(0x8018C64A);
            field.setBackground(box(ROW, GREEN, 2 * dp, 4 * dp));
            field.setPadding((int) (10 * dp), 0, (int) (10 * dp), 0);
            field.setText(initial);
            field.setSelectAllOnFocus(true);

            final TextView cancel = button(activity, es ? "CANCELAR" : "CANCEL", EDGE, DIM, dp);
            final TextView accept = button(activity, es ? "ACEPTAR" : "OK", GREEN, WHITE, dp);
            cancel.setOnClickListener(v -> { answer(false, initial, initial); dialog.dismiss(); });
            accept.setOnClickListener(v -> { answer(true, field.getText().toString().trim(), initial); dialog.dismiss(); });
            field.setOnEditorActionListener((v, id, ev) -> {
                final boolean enter = ev != null && ev.getKeyCode() == KeyEvent.KEYCODE_ENTER
                        && ev.getAction() == KeyEvent.ACTION_DOWN;
                if (id != EditorInfo.IME_ACTION_DONE && !enter) return false;
                accept.performClick();
                return true;
            });
            dialog.setOnCancelListener(d -> answer(false, initial, initial));

            final LinearLayout row = new LinearLayout(activity);
            row.addView(field, new LinearLayout.LayoutParams(0, (int) (44 * dp), 1));
            for (TextView b : new TextView[] { cancel, accept }) {
                final LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams((int) (108 * dp), (int) (44 * dp));
                lp.leftMargin = (int) (8 * dp);
                row.addView(b, lp);
            }

            final LinearLayout panel = new LinearLayout(activity);
            panel.setOrientation(LinearLayout.VERTICAL);
            panel.setBackground(box(PANEL, GREEN, 1.5f * dp, 6 * dp));
            panel.setPadding((int) (12 * dp), (int) (6 * dp), (int) (12 * dp), (int) (10 * dp));
            panel.addView(head);
            final LinearLayout.LayoutParams below = new LinearLayout.LayoutParams(-1, -2);
            below.topMargin = (int) (6 * dp);
            panel.addView(row, below);

            final FrameLayout root = new FrameLayout(activity);
            root.setBackgroundColor(0x99000000);
            final int width = Math.min((int) (640 * dp), activity.getResources().getDisplayMetrics().widthPixels);
            final FrameLayout.LayoutParams top = new FrameLayout.LayoutParams(width, -2, Gravity.TOP | Gravity.CENTER_HORIZONTAL);
            top.topMargin = (int) (8 * dp);
            root.addView(panel, top);

            dialog.setContentView(root);
            dialog.getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_STATE_ALWAYS_VISIBLE
                    | WindowManager.LayoutParams.SOFT_INPUT_ADJUST_NOTHING);
            dialog.show();
            field.requestFocus();
        });
    }

    private static GradientDrawable box(int fill, int edge, float stroke, float radius) {
        final GradientDrawable d = new GradientDrawable();
        d.setColor(fill);
        d.setStroke(Math.round(stroke), edge);
        d.setCornerRadius(radius);
        return d;
    }

    private static TextView button(Activity activity, String label, int edge, int ink, float dp) {
        final TextView b = new TextView(activity);
        b.setText(label);
        b.setTextColor(ink);
        b.setTextSize(14);
        b.setTypeface(Typeface.DEFAULT_BOLD);
        b.setGravity(Gravity.CENTER);
        b.setBackground(box(ROW, edge, 2 * dp, 4 * dp));
        return b;
    }

    /* Latin-1 imprimible, hasta `max` caracteres. */
    private static InputFilter[] filters(int max) {
        final InputFilter ascii = (src, start, end, dst, dstart, dend) -> {
            StringBuilder kept = new StringBuilder();
            for (int i = start; i < end; i++) {
                char c = src.charAt(i);
                if ((c >= 0x20 && c < 0x7F) || (c >= 0xA0 && c <= 0xFF)) kept.append(c);
            }
            return kept.length() == end - start ? null : kept.toString();
        };
        return max > 0 ? new InputFilter[] { ascii, new InputFilter.LengthFilter(max) } : new InputFilter[] { ascii };
    }

    private static void answer(boolean ok, String text, String initial) {
        if (answered) return;
        answered = true;
        if (ok && text.isEmpty()) { ok = false; text = initial; }   /* an empty name is no name */
        done(ok, text);
    }
}
