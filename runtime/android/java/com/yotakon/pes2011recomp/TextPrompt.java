/* El teclado de la PSP (runtime/common/osk.c) como diálogo de Android con el teclado del teléfono.
 * Tomado de PES6-RECOMP-PSP. La respuesta vuelve por done(), método nativo que registra main.c. */
package com.yotakon.pes2011recomp;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.DialogInterface;
import android.text.InputFilter;
import android.text.InputType;
import android.view.WindowManager;
import android.view.inputmethod.EditorInfo;
import android.widget.EditText;

public final class TextPrompt {
    private static native void done(boolean ok, String text);

    private static boolean answered;

    public static void show(final Activity activity, final String title, final String initial, final int max) {
        activity.runOnUiThread(() -> {
            answered = false;
            final EditText field = new EditText(activity);
            field.setSingleLine(true);
            field.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
            field.setImeOptions(EditorInfo.IME_ACTION_DONE | EditorInfo.IME_FLAG_NO_EXTRACT_UI);
            field.setFilters(filters(max));
            field.setTextColor(0xFF000000);                /* some phones draw a white field: dark letters */
            field.setBackgroundColor(0xFFFFFFFF);
            field.setText(initial);
            field.setSelectAllOnFocus(true);

            final AlertDialog dialog = new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                    .setTitle(title.isEmpty() ? ("es".equals(java.util.Locale.getDefault().getLanguage()) ? "Nombre" : "Name") : title)
                    .setView(field)
                    .setPositiveButton(android.R.string.ok, (d, w) -> answer(true, field.getText().toString().trim(), initial))
                    .setNegativeButton(android.R.string.cancel, (d, w) -> answer(false, initial, initial))
                    .setOnCancelListener(d -> answer(false, initial, initial))
                    .create();
            field.setOnEditorActionListener((v, id, ev) -> {
                if (id != EditorInfo.IME_ACTION_DONE) return false;
                dialog.getButton(DialogInterface.BUTTON_POSITIVE).performClick();
                return true;
            });
            dialog.getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_STATE_ALWAYS_VISIBLE);
            dialog.show();
            field.requestFocus();
        });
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
