/* Menú principal antes del juego, sobre la guía gráfica del autor (res/drawable-nodpi/launcher_bg.jpg):
 * las casillas van en la imagen; aquí solo el resalte (el verde del menú de partidas), la barra de
 * ayuda y lo que hace cada casilla. Coordenadas: las de la imagen, 1672x941. */
package com.yotakon.pes2011recomp;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;
import android.content.Intent;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Typeface;
import android.os.Bundle;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowManager;

public final class LauncherActivity extends Activity {
    private static final int GREEN = 0xFF18C64A;
    private static final float W = 1672, H = 941;
    /* esquinas de cada casilla: arriba izquierda, arriba derecha, abajo derecha, abajo izquierda */
    private static final float[][] TILE = {
        { 68, 321, 438, 321, 426, 555, 52, 555 },     { 475, 322, 826, 322, 822, 555, 458, 555 },
        { 858, 322, 1215, 322, 1214, 555, 855, 555 }, { 1251, 322, 1612, 322, 1612, 555, 1248, 555 },
        { 55, 583, 429, 583, 429, 806, 54, 806 },     { 463, 583, 826, 583, 827, 806, 461, 806 },
        { 859, 583, 1219, 583, 1219, 806, 858, 806 }, { 1251, 583, 1619, 583, 1619, 806, 1251, 806 },
    };
    private static final int START = 0, INFO = 6, EXIT = 7;
    private static final String[] NAME_ES = { "Iniciar juego", "Ajustes del juego", "Controles", "Gráficos",
                                              "Mods", "Administrar datos", "Información", "Salir" };
    private static final String[] NAME_EN = { "Start game", "Game settings", "Controls", "Graphics",
                                              "Mods", "Manage data", "Information", "Exit" };

    private int selected = START;
    private boolean es;

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN);
        es = "es".equals(java.util.Locale.getDefault().getLanguage());
        final MenuView view = new MenuView(this);
        view.setFocusable(true);
        view.setFocusableInTouchMode(true);
        setContentView(view);
        view.requestFocus();
    }

    @Override public void onWindowFocusChanged(boolean focus) {
        super.onWindowFocusChanged(focus);
        if (focus) getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_FULLSCREEN
                | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
    }

    private void activate(int item) {
        if (item == START) {
            startActivity(new Intent(this, android.app.NativeActivity.class));
        } else if (item == EXIT) {
            finishAffinity();
        } else if (item == INFO) {
            String version = "";
            try { version = getPackageManager().getPackageInfo(getPackageName(), 0).versionName; }
            catch (Exception ignored) { }
            new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                    .setTitle("PES 2011 Recomp " + version)
                    .setMessage(es ? "Recompilación no oficial para Android. Necesita tu propia ISO en "
                                   + "/sdcard/PES2011Recomp/PES2011.iso"
                                   : "Unofficial Android recompilation. It needs your own ISO at "
                                   + "/sdcard/PES2011Recomp/PES2011.iso")
                    .setPositiveButton(android.R.string.ok, null)
                    .show();
        }
        /* las demás casillas todavía no hacen nada: la barra de ayuda lo dice */
    }

    private String help() {
        final String name = (es ? NAME_ES : NAME_EN)[selected];
        if (selected == START) return es ? "Pulsa \u2715 o toca para iniciar el juego." : "Press \u2715 or tap to start the game.";
        if (selected == INFO || selected == EXIT) return (es ? "Pulsa \u2715 o toca: " : "Press \u2715 or tap: ") + name + ".";
        return name + (es ? ": todavía no disponible." : ": not available yet.");
    }

    private final class MenuView extends View {
        private final Bitmap back;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
        private float scale, left, top;

        MenuView(Context context) {
            super(context);
            final BitmapFactory.Options o = new BitmapFactory.Options();
            o.inScaled = false;
            back = BitmapFactory.decodeResource(getResources(),
                    getResources().getIdentifier("launcher_bg", "drawable", getPackageName()), o);
        }

        @Override protected void onDraw(Canvas c) {
            scale = Math.min(getWidth() / W, getHeight() / H);
            left = (getWidth() - W * scale) / 2;
            top = (getHeight() - H * scale) / 2;
            c.drawColor(0xFF070B16);
            c.translate(left, top);
            c.scale(scale, scale);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(0xFFFFFFFF);
            c.drawBitmap(back, null, new android.graphics.RectF(0, 0, W, H), paint);

            /* barra de ayuda: se tapa el texto de la guía y se escribe el de la casilla */
            paint.setColor(0xFF0C1222);
            c.drawRect(105, 855, 1215, 904, paint);
            paint.setColor(0xFFE7E7E7);
            paint.setTypeface(Typeface.DEFAULT);
            paint.setTextSize(30);
            c.drawText(help(), 126, 889, paint);

            final float[] q = TILE[selected];
            final Path p = new Path();
            p.moveTo(q[0], q[1]);
            for (int i = 2; i < 8; i += 2) p.lineTo(q[i], q[i + 1]);
            p.close();
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeJoin(Paint.Join.ROUND);
            paint.setColor(0x5018C64A);
            paint.setStrokeWidth(18);
            c.drawPath(p, paint);
            paint.setColor(GREEN);
            paint.setStrokeWidth(7);
            c.drawPath(p, paint);
        }

        private int tileAt(float x, float y) {
            final float px = (x - left) / scale, py = (y - top) / scale;
            for (int i = 0; i < TILE.length; i++) {
                final float[] q = TILE[i];
                if (px >= Math.min(q[0], q[6]) && px <= Math.max(q[2], q[4]) && py >= q[1] && py <= q[5]) return i;
            }
            return -1;
        }

        @Override public boolean onTouchEvent(MotionEvent e) {
            final int item = tileAt(e.getX(), e.getY());
            if (item < 0) return true;
            if (e.getActionMasked() == MotionEvent.ACTION_DOWN) { selected = item; invalidate(); }
            else if (e.getActionMasked() == MotionEvent.ACTION_UP && item == selected) activate(item);
            return true;
        }

        @Override public boolean onKeyDown(int code, KeyEvent e) {
            switch (code) {
            case KeyEvent.KEYCODE_DPAD_LEFT:  selected = selected / 4 * 4 + (selected + 3) % 4; break;
            case KeyEvent.KEYCODE_DPAD_RIGHT: selected = selected / 4 * 4 + (selected + 1) % 4; break;
            case KeyEvent.KEYCODE_DPAD_UP:
            case KeyEvent.KEYCODE_DPAD_DOWN:  selected = (selected + 4) % 8; break;
            case KeyEvent.KEYCODE_BUTTON_A:
            case KeyEvent.KEYCODE_ENTER:
            case KeyEvent.KEYCODE_DPAD_CENTER:
                if (e.getRepeatCount() == 0) activate(selected);
                return true;
            default: return super.onKeyDown(code, e);
            }
            invalidate();
            return true;
        }
    }
}
