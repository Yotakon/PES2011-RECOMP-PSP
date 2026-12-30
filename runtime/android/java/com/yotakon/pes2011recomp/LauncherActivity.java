/* Menú principal antes del juego, en dos capas: la foto (launcher_bg, 3535x1512, dibujada como 2200x941) pegada a la derecha y la
 * interfaz (launcher_ui: logo y casillas) pegada a la izquierda; el botón de actualizar también va a la
 * derecha. Alto lógico 941; el ancho (dw) es el de la pantalla, mínimo 1672. */
package com.yotakon.pes2011recomp;

import android.app.Activity;
import android.app.AlertDialog;
import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.IntentFilter;
import android.graphics.Rect;
import java.io.File;
import java.io.FileOutputStream;
import java.io.FileInputStream;
import java.io.InputStreamReader;
import java.io.StringWriter;
import java.nio.file.Files;
import java.util.Properties;
import java.util.Map;
import android.content.pm.PackageInstaller;
import android.provider.Settings;
import android.content.Context;
import android.content.Intent;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Bundle;
import android.text.InputFilter;
import android.text.InputType;
import android.text.Layout;
import android.text.StaticLayout;
import android.text.TextPaint;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowManager;
import android.widget.EditText;

import android.os.Environment;
import java.io.ByteArrayOutputStream;
import java.io.RandomAccessFile;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.util.regex.Matcher;
import java.util.regex.Pattern;
import org.json.JSONArray;
import org.json.JSONObject;

public final class LauncherActivity extends Activity {
    private static final int GREEN = 0xFF18C64A;
    private static final float W = 1672, H = 941;
    /* casillas en dos columnas: {x, y} de la esquina superior izquierda; miden TW x TH */
    private static final float TW = 386, TH = 136;
    private static final float[][] TILE = {
        { 36, 252 }, { 436, 252 }, { 36, 402 }, { 436, 402 },
        { 36, 552 }, { 436, 552 }, { 36, 702 }, { 436, 702 },
    };
    private static final int START = 0, SETTINGS = 1, CONTROLS = 2, GRAPHICS = 3, ONLINE = 4, DATA = 5, INFO = 6, EXIT = 7, UPDATER = 8;            /* 8: botón de actualización, abajo a la derecha */
    private static final String[] NAME_ES = { "Iniciar juego", "Audio", "Controles", "Gráficos",
                                              "Online", "Datos", "Información", "Salir" };
    private static final String[] NAME_EN = { "Start game", "Audio", "Controls", "Graphics",
                                              "Online", "Data", "Information", "Exit" };

    private static final String[] DESC_ES = { "Juega PES 2011", "Volumen, estéreo o mono", "Mando y botones táctiles",
            "Resolución y formato", "Multijugador LAN solo entre usuarios de este Recomp (Ad hoc y Leyendas)", "ISO y partidas",
            "Versión y créditos", "Cerrar la app" };
    private static final String[] DESC_EN = { "Play PES 2011", "Volume, stereo or mono", "Gamepad and touch buttons",
            "Resolution and aspect ratio", "LAN multiplayer only between this Recomp's users (Ad hoc and Legends)", "ISO and saves",
            "Version and credits", "Close the app" };

    private final UiSound sound = new UiSound();   /* mover, aceptar y atrás, los del juego */
    private int selected = START;
    private boolean es;
    private MenuView view;

    /* ---- pantalla de información y botón de actualización ---- */
    private static final String RELEASES =
            "https://api.github.com/repos/Yotakon/PES2011-RECOMP-PSP/releases?per_page=30";
    private static final float[] UPDATE = { -356, 852, -26, 916 };
    private boolean checking;
    private enum Screen { MENU, UPDATE, SOUND, INFO, GRAPHICS, CONTROLS, ONLINE, DATA, FILES, MAPPING }
    private Screen screen = Screen.MENU;
    private int armed = -1;                       /* casilla ya tocada: el segundo toque entra */
    private float dw = W;                         /* ancho lógico de la pantalla */
    private String status = "", apkUrl, apkVersion;
    private String notes = "";                    /* la nota de cambios de la versión nueva */
    private StaticLayout noteLayout;              /* notas ajustadas al ancho del panel */
    private String noteSource;                    /* texto con el que se armó noteLayout */
    private float noteScroll, noteMax;            /* desplazamiento y tope de las notas */
    private static final float NOTE_X = 286, NOTE_W = 1100, NOTE_TOP = 208, NOTE_BOTTOM = 724;
    private long apkSize;
    private int percent = -1;                     /* >= 0 mientras se descarga */
    private static final String INSTALLED = "com.yotakon.pes2011recomp.INSTALACION";

    private String version() {
        try { return getPackageManager().getPackageInfo(getPackageName(), 0).versionName; }
        catch (Exception ignored) { return ""; }
    }

    /* "0.12-alfa" o "v0.12-alfa" -> mayor*100000+menor; -1 si no es una versión. */
    private static long number(String tag) {
        final Matcher m = Pattern.compile("^v?(\\d+)\\.(\\d+)(-alfa)?$").matcher(tag);
        return m.matches() ? Long.parseLong(m.group(1)) * 100000 + Long.parseLong(m.group(2)) : -1;
    }

    private void update() {
        if (apkUrl != null) { open(Screen.UPDATE); return; }   /* primero, qué cambia */
        if (checking) return;
        checking = true;
        status = es ? "Buscando..." : "Checking...";
        view.invalidate();
        new Thread(() -> {
            String text, url = null, found = null, body_ = "";
            long size = 0;
            try {
                final HttpURLConnection c = (HttpURLConnection) new URL(RELEASES).openConnection();
                c.setConnectTimeout(10000);
                c.setReadTimeout(10000);
                c.setRequestProperty("Accept", "application/vnd.github+json");
                if (c.getResponseCode() != 200) throw new java.io.IOException("HTTP " + c.getResponseCode());
                final ByteArrayOutputStream body = new ByteArrayOutputStream();
                try (InputStream in = c.getInputStream()) {
                    final byte[] buf = new byte[8192];
                    for (int n; (n = in.read(buf)) > 0; ) body.write(buf, 0, n);
                }
                final JSONArray list = new JSONArray(body.toString("UTF-8"));
                long best = number(version());
                for (int i = 0; i < list.length(); i++) {
                    final JSONObject r = list.getJSONObject(i);
                    final long n = number(r.getString("tag_name"));
                    if (n <= best || r.optBoolean("draft")) continue;
                    final JSONArray assets = r.getJSONArray("assets");
                    for (int k = 0; k < assets.length(); k++) {
                        final JSONObject a = assets.getJSONObject(k);
                        if (!a.getString("name").endsWith(".apk")) continue;
                        best = n;
                        url = a.getString("browser_download_url");
                        size = a.getLong("size");
                        body_ = r.optString("body", "");
                        found = r.getString("tag_name").substring(1);
                    }
                }
                text = found == null ? (es ? "Ya tienes la última versión." : "You have the latest version.")
                                     : (es ? "Hay una versión nueva: " : "New version available: ") + found;
            } catch (Exception e) {
                text = es ? "No se pudo consultar. Revisa la conexión." : "Could not check. Check your connection.";
            }
            final String t = text, u = url, v = found;
            final long z = size;
            final String changes = body_;
            runOnUiThread(() -> { status = t; apkUrl = u; apkVersion = v; apkSize = z; notes = changes; noteLayout = null; noteScroll = 0; checking = false; view.invalidate(); });
        }).start();
    }

    /* Descarga el APK dentro de la app, directo a una sesión del instalador de Android. */
    private void download() {
        if (percent >= 0) return;
        if (!getPackageManager().canRequestPackageInstalls()) {   /* permiso de Android, una sola vez */
            status = es ? "Permite instalar desde esta app y vuelve a pulsar." : "Allow installs from this app, then press again.";
            startActivity(new Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES, Uri.parse("package:" + getPackageName())));
            view.invalidate();
            return;
        }
        percent = 0;
        status = es ? "Descargando la versión " + apkVersion + "..." : "Downloading version " + apkVersion + "...";
        view.invalidate();
        final String url = apkUrl;
        final long total = apkSize;
        new Thread(() -> {
            final PackageInstaller installer = getPackageManager().getPackageInstaller();
            int id = -1;
            try {
                final PackageInstaller.SessionParams params =
                        new PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL);
                params.setAppPackageName(getPackageName());
                id = installer.createSession(params);
                try (PackageInstaller.Session session = installer.openSession(id)) {
                    final HttpURLConnection c = (HttpURLConnection) new URL(url).openConnection();
                    c.setConnectTimeout(10000);
                    c.setReadTimeout(20000);
                    if (c.getResponseCode() != 200) throw new java.io.IOException("HTTP " + c.getResponseCode());
                    long done = 0;
                    try (InputStream in = c.getInputStream(); OutputStream out = session.openWrite("apk", 0, total)) {
                        final byte[] buf = new byte[65536];
                        for (int n; (n = in.read(buf)) > 0; ) {
                            out.write(buf, 0, n);
                            done += n;
                            final int now = (int) (done * 100 / total);
                            if (now != percent) runOnUiThread(() -> { percent = now; view.invalidate(); });
                        }
                        session.fsync(out);
                    }
                    if (done != total) throw new java.io.IOException("descarga incompleta");
                    final Intent result = new Intent(INSTALLED).setPackage(getPackageName());
                    session.commit(PendingIntent.getBroadcast(this, id, result,
                            PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_MUTABLE).getIntentSender());
                }
                runOnUiThread(() -> { percent = -1; status = es ? "Confirma la instalación." : "Confirm the install."; view.invalidate(); });
            } catch (Exception e) {
                if (id >= 0) try { installer.abandonSession(id); } catch (Exception ignored) { }
                runOnUiThread(() -> {
                    percent = -1;
                    status = es ? "No se pudo descargar. Pulsa para reintentar." : "Download failed. Press to retry.";
                    view.invalidate();
                });
            }
        }).start();
    }

    /* Respuesta del instalador: pide la confirmación del usuario o dice por qué falló. */
    private final BroadcastReceiver installResult = new BroadcastReceiver() {
        @Override public void onReceive(Context context, Intent intent) {
            final int code = intent.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE);
            if (code == PackageInstaller.STATUS_PENDING_USER_ACTION) {
                startActivity((Intent) intent.getParcelableExtra(Intent.EXTRA_INTENT));
            } else if (code != PackageInstaller.STATUS_SUCCESS) {
                status = (es ? "No se instaló: " : "Not installed: ")
                        + intent.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE);
                view.invalidate();
            }
        }
    };

    @Override protected void onDestroy() {
        unregisterReceiver(installResult);
        super.onDestroy();
    }

    /* ---- paneles propios: cada uno es una lista de botones (zona, texto, acción) ---- */
    private static final class Item {
        final float[] r; final String label; final boolean chosen, twice; final Runnable action;
        int icon = -1;                      /* botón de PS2 que se dibuja delante del texto */
        Item(float[] r, String label, boolean chosen, boolean twice, Runnable action) {
            this.r = r; this.label = label; this.chosen = chosen; this.twice = twice; this.action = action;
        }
    }
    private final List<Item> items = new ArrayList<>();
    private int focus;
    private int scaleChoice;                      /* 0: automática; 1..4 */
    private int fullChoice;                       /* 0: original; 1: pantalla completa */
    private int controlsChoice;                   /* 0: ocultar con mando; 1: visibles; 2: ocultos */
    private int volume = 100, mono;               /* volumen general 0..100; 1: salida mono */
    private static final int LAN_NAME_MAX = 16;
    private String lanName = "";                  /* nombre del dispositivo en la LAN (P11N2) */

    /* Mapeo del mando: qué tecla de Android hace de cada botón de PS2 (el mismo orden que en main.c).
     * Los 12 primeros conservan el orden de las versiones anteriores. */
    private static final int[] PAD_DEFAULT = { KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_DPAD_DOWN,
            KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_DPAD_RIGHT, KeyEvent.KEYCODE_BUTTON_A,
            KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_BUTTON_X, KeyEvent.KEYCODE_BUTTON_Y,
            KeyEvent.KEYCODE_BUTTON_L1, KeyEvent.KEYCODE_BUTTON_R1, KeyEvent.KEYCODE_BUTTON_START,
            KeyEvent.KEYCODE_BUTTON_SELECT, KeyEvent.KEYCODE_BUTTON_L2, KeyEvent.KEYCODE_BUTTON_R2,
            KeyEvent.KEYCODE_BUTTON_THUMBL, KeyEvent.KEYCODE_BUTTON_THUMBR };
    private final int[] pad = PAD_DEFAULT.clone();
    private int waiting = -1;                     /* botón de PS2 que espera su tecla */
    private boolean trigL, trigR;                 /* gatillos que llegan como eje */

    private static String keyName(int code) {
        switch (code) {
            case 0: return "\u2014";
            case KeyEvent.KEYCODE_DPAD_UP: return "Cruceta \u2191";
            case KeyEvent.KEYCODE_DPAD_DOWN: return "Cruceta \u2193";
            case KeyEvent.KEYCODE_DPAD_LEFT: return "Cruceta \u2190";
            case KeyEvent.KEYCODE_DPAD_RIGHT: return "Cruceta \u2192";
            default: return KeyEvent.keyCodeToString(code).replace("KEYCODE_", "").replace("BUTTON_", "");
        }
    }

    /* El mapeo vale también en los menús: la tecla asignada a un botón de PS2 hace lo que hace ese
     * botón de fábrica. Una tecla de fábrica que ya no tiene botón no hace nada (0); las demás pasan igual. */
    private int mapped(int code) {
        for (int i = 0; i < pad.length; i++) if (pad[i] == code) return PAD_DEFAULT[i];
        for (int d : PAD_DEFAULT) if (d == code) return 0;
        return code;
    }

    /* La tecla queda en el botón que se estaba cambiando; si ya la tenía otro, se intercambian. */
    private void assign(int code) {
        for (int i = 0; i < pad.length; i++) if (pad[i] == code) pad[i] = pad[waiting];
        pad[waiting] = code;
        waiting = -1;
        sound.play(UiSound.OK, volume);
        saveChoices();
    }

    private static final String DATA_DIR = "/sdcard/PES2011Recomp";   /* todos los datos, aquí */
    private static final String DEFAULT_ISO = DATA_DIR + "/PES2011.iso";
    private boolean stored;                       /* ajustes ya leídos de la carpeta del Recomp */
    private static final int ROWS = 7;
    private String iso = DEFAULT_ISO, isoNote = "";
    private File folder;                          /* null: lista de almacenamientos */
    private final List<File> entries = new ArrayList<>();
    private int first;                            /* primera fila visible del explorador */

    /* Lo que viaja en el saludo P11N2 y se enseña en la configuración LAN. */
    private static String cleanLanName(String s) {
        final StringBuilder b = new StringBuilder();
        for (int i = 0; s != null && i < s.length(); i++) {
            final char c = s.charAt(i);
            if (c >= 0x20 && c < 0x7F && c != '|' && c != '=') b.append(c);
        }
        String t = b.toString().trim();
        return t.length() > LAN_NAME_MAX ? t.substring(0, LAN_NAME_MAX).trim() : t;
    }

    private void editLanName() {
        final EditText field = new EditText(this);
        field.setSingleLine(true);
        field.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        field.setFilters(new InputFilter[] { new InputFilter.LengthFilter(LAN_NAME_MAX) });
        field.setText(lanName);
        field.setSelectAllOnFocus(true);
        final AlertDialog dlg = new AlertDialog.Builder(this)
                .setTitle(t("Nombre del dispositivo en la LAN", "Device name on the LAN"))
                .setView(field)
                .setPositiveButton(android.R.string.ok, (d, w) -> {
                    final String n = cleanLanName(field.getText().toString());
                    if (!n.isEmpty()) { lanName = n; saveChoices(); }
                })
                .setNegativeButton(android.R.string.cancel, null)
                .create();
        dlg.setOnShowListener(d -> {
            field.requestFocus();
            dlg.getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_STATE_ALWAYS_VISIBLE);
        });
        dlg.show();
    }

    /* Lo guardado; el formato, si no se ha elegido, pantalla completa en móviles más anchos que 16:9. */
    private void loadChoices() {
        final Rect b = getWindowManager().getCurrentWindowMetrics().getBounds();
        final long wide = Math.max(b.width(), b.height()), tall = Math.min(b.width(), b.height());
        /* ajustes.txt de la carpeta del Recomp; si aún no existe, lo que guardaron versiones
         * anteriores en la carpeta interna (se borra en cuanto ajustes.txt queda escrito). */
        final Properties pref = new Properties();
        final File file = new File(DATA_DIR, "ajustes.txt");
        stored = Environment.isExternalStorageManager();
        if (file.isFile()) {
            try (InputStreamReader in = new InputStreamReader(new FileInputStream(file), "UTF-8")) {
                pref.load(in);
            } catch (java.io.IOException ignored) { }
        } else {
            for (Map.Entry<String, ?> e : getSharedPreferences("graficos", MODE_PRIVATE).getAll().entrySet())
                pref.setProperty(e.getKey(), String.valueOf(e.getValue()));
        }
        scaleChoice = number(pref, "escala", 0);
        fullChoice = number(pref, "completa", wide * 9 > tall * 16 ? 1 : 0);
        controlsChoice = number(pref, "tactiles", 0);
        iso = pref.getProperty("iso", DEFAULT_ISO);
        volume = number(pref, "volumen", 100);
        mono = number(pref, "mono", 0);
        lanName = cleanLanName(pref.getProperty("lan_nombre", ""));
        if (lanName.isEmpty()) lanName = cleanLanName(android.os.Build.MODEL);
        if (lanName.isEmpty()) lanName = "PES2011";
        for (int i = 0; i < pad.length; i++) pad[i] = number(pref, "mando" + i, PAD_DEFAULT[i]);
    }

    /* El juego lee ajustes.txt al arrancar. */
    private boolean write(String name, String text) {
        new File(DATA_DIR).mkdirs();
        try (FileOutputStream out = new FileOutputStream(new File(DATA_DIR, name))) {
            out.write(text.getBytes("UTF-8"));
            return true;
        } catch (java.io.IOException e) {
            return false;                         /* sin permiso de archivos todavía */
        }
    }

    private static int number(Properties p, String key, int def) {
        try {
            return Integer.parseInt(p.getProperty(key, "").trim());
        } catch (NumberFormatException e) {
            return def;
        }
    }

    private static final String[] OLD_FILES = { "mando.txt", "graficos.txt", "controles.txt", "iso.txt",
                                                "sonido.txt", "lan_nombre.txt" };

    private static void load(Properties p, File f) {
        if (!f.isFile()) return;
        try (InputStreamReader in = new InputStreamReader(new FileInputStream(f), "UTF-8")) {
            p.load(in);
        } catch (java.io.IOException ignored) { }
    }

    /* env.txt (aparte de ajustes.txt) de versiones anteriores: a la carpeta del Recomp. */
    private boolean moveEnv(File old) {
        if (!old.isFile()) return false;
        try {
            Files.copy(old.toPath(), new File(DATA_DIR, "env.txt").toPath());
            return true;
        } catch (java.io.IOException e) {
            return false;
        }
    }

    private void saveChoices() {
        /* ajustes.txt reúne toda la configuración; se conservan las claves que no escribe el menú. */
        final Properties all = new Properties();
        load(all, new File(DATA_DIR, "ajustes.txt"));
        all.setProperty("escala", "" + scaleChoice);
        all.setProperty("completa", "" + fullChoice);
        all.setProperty("tactiles", "" + controlsChoice);
        all.setProperty("iso", iso);
        all.setProperty("volumen", "" + volume);
        all.setProperty("mono", "" + mono);
        all.setProperty("lan_nombre", lanName);
        for (int i = 0; i < pad.length; i++) all.setProperty("mando" + i, "" + pad[i]);
        final StringWriter text = new StringWriter();
        try {
            all.store(text, null);
        } catch (java.io.IOException ignored) { }
        if (write("ajustes.txt", text.toString())) {   /* ya a salvo: fuera los archivos sueltos */
            deleteSharedPreferences("graficos");
            for (String n : OLD_FILES) {
                new File(getFilesDir(), n).delete();
                new File(DATA_DIR, n).delete();
            }
            final File env = new File(getFilesDir(), "env.txt");
            if (new File(DATA_DIR, "env.txt").isFile() || moveEnv(env)) env.delete();
        }
        view.invalidate();
    }

    /* Una ISO de PES 2011 (ULUS10553): sistema ISO 9660 con UMD_DATA.BIN = "ULUS-10553|...". */
    private static boolean isPes2011(File f) {
        try (RandomAccessFile in = new RandomAccessFile(f, "r")) {
            final byte[] sector = new byte[2048];
            in.seek(16 * 2048);
            in.readFully(sector);
            if (!new String(sector, 1, 5, "US-ASCII").equals("CD001")) return false;
            final byte[] dir = new byte[(int) Math.min(le32(sector, 166), 65536)];
            in.seek(le32(sector, 158) * 2048L);
            in.readFully(dir);
            for (int i = 0; i + 33 < dir.length && dir[i] != 0; i += dir[i] & 255) {
                if (!new String(dir, i + 33, dir[i + 32] & 255, "US-ASCII").startsWith("UMD_DATA.BIN")) continue;
                final byte[] id = new byte[10];
                in.seek(le32(dir, i + 2) * 2048L);
                in.readFully(id);
                return new String(id, "US-ASCII").equals("ULUS-10553");
            }
        } catch (Exception ignored) { }
        return false;
    }

    private static long le32(byte[] b, int i) {
        return (b[i] & 255L) | (b[i + 1] & 255L) << 8 | (b[i + 2] & 255L) << 16 | (b[i + 3] & 255L) << 24;
    }

    private boolean ready() { return Environment.isExternalStorageManager() && isPes2011(new File(iso)); }

    private void open(Screen next) {
        waiting = -1;
        screen = next;
        focus = 0;
        armed = -1;
        if (next == Screen.UPDATE) { noteScroll = 0; noteLayout = null; noteMax = 0; }
        view.invalidate();
    }

    private void back() {
        sound.play(UiSound.BACK, volume);
        open(screen == Screen.FILES ? Screen.DATA : screen == Screen.MAPPING ? Screen.CONTROLS : Screen.MENU);
    }

    /* una opción de panel: "Volver" suena como atrás (lo pone back()), el resto como aceptar */
    private void press(Item it) {
        if (!it.label.equals(t("VOLVER", "BACK"))) sound.play(UiSound.OK, volume);
        it.action.run();
    }

    /* dir == null: las raíces, memoria interna y tarjetas. */
    private void list(File dir) {
        folder = dir;
        entries.clear();
        first = 0;
        if (dir == null) {
            for (File f : getExternalFilesDirs(null)) {
                if (f == null) continue;
                final String path = f.getAbsolutePath();
                final int cut = path.indexOf("/Android/");
                if (cut > 0) entries.add(new File(path.substring(0, cut)));
            }
        } else {
            final File[] found = dir.listFiles(f -> !f.getName().startsWith(".")
                    && (f.isDirectory() || f.getName().toLowerCase(java.util.Locale.ROOT).endsWith(".iso")));
            if (found != null) {
                Arrays.sort(found, (a, b) -> a.isDirectory() != b.isDirectory() ? (a.isDirectory() ? -1 : 1)
                        : a.getName().compareToIgnoreCase(b.getName()));
                entries.addAll(Arrays.asList(found));
            }
        }
        open(Screen.FILES);
    }

    private boolean isRoot(File dir) {
        for (File f : getExternalFilesDirs(null))
            if (f != null && f.getAbsolutePath().startsWith(dir.getAbsolutePath() + "/Android/")) return true;
        return false;
    }

    private void pick(File f) {
        if (f.isDirectory()) { list(f); return; }
        if (!isPes2011(f)) {
            isoNote = f.getName() + t(" no es PES 2011 (ULUS10553).", " is not PES 2011 (ULUS10553).");
        } else {
            iso = f.getAbsolutePath();
                        sound.load(f);
            isoNote = t("ISO cargada. Ya puedes iniciar el juego.", "ISO loaded. You can start the game.");
            new File(DATA_DIR, "EBOOT.elf").delete();     /* se vuelve a sacar de la ISO elegida */
            saveChoices();
        }
        open(Screen.DATA);
    }

    private static float[] rect(float x, float y, float w, float h) { return new float[] { x, y, x + w, y + h }; }

    private void add(float[] r, String label, boolean chosen, boolean twice, Runnable action) {
        items.add(new Item(r, label, chosen, twice, action));
    }

    private String t(String spanish, String english) { return es ? spanish : english; }

    private void title(Canvas c, Paint p, String name, String note) {
        line(c, p, name, 132, 54, 0xFFE7E7E7, true);
        line(c, p, note, 166, 24, 0xFF9C9C9C, false);
    }

    /* Ajusta las notas al ancho del panel: cada viñeta puede ocupar varias líneas. El alto se
     * guarda en noteMax para poder desplazar la ventana cuando no cabe todo. */
    private void layoutNotes() {
        final String src = notes == null ? "" : notes;
        if (noteLayout != null && src.equals(noteSource)) return;
        noteSource = src;
        noteScroll = 0;
        final StringBuilder sb = new StringBuilder();
        for (String row : src.split("\n")) {                 /* las líneas "- Apartado: cambio" */
            String s = row.trim();
            if (s.isEmpty()) continue;
            if (s.startsWith("- ")) s = "\u2022 " + s.substring(2).trim();
            else if (s.startsWith("* ")) s = "\u2022 " + s.substring(2).trim();
            if (sb.length() > 0) sb.append('\n');
            sb.append(s);
        }
        final TextPaint tp = new TextPaint(Paint.ANTI_ALIAS_FLAG);
        tp.setColor(0xFFE7E7E7);
        tp.setTypeface(Typeface.DEFAULT);
        tp.setTextSize(28);
        noteLayout = StaticLayout.Builder.obtain(sb, 0, sb.length(), tp, (int) NOTE_W)
                .setAlignment(Layout.Alignment.ALIGN_NORMAL)
                .setLineSpacing(10f, 1f)
                .setIncludePad(false)
                .setBreakStrategy(Layout.BREAK_STRATEGY_HIGH_QUALITY)
                .setHyphenationFrequency(Layout.HYPHENATION_FREQUENCY_NONE)
                .build();
        noteMax = Math.max(0f, noteLayout.getHeight() - (NOTE_BOTTOM - NOTE_TOP));
        if (noteScroll > noteMax) noteScroll = noteMax;
    }

    private void scrollNotes(float delta) {
        noteScroll = Math.max(0f, Math.min(noteMax, noteScroll + delta));
    }

    /* Dibuja el panel abierto y arma sus botones. */
    private void drawPanel(Canvas c, Paint p) {
        final int white = 0xFFE7E7E7, dim = 0xFF9C9C9C;
        final String later = t("Se aplica al iniciar el juego.", "Applied when the game starts.");
        items.clear();
        p.setStyle(Paint.Style.FILL);
        p.setColor(0xFF212121);
        /* El mapeo tiene cuatro columnas de 318 px (178..1504): su ventana es más ancha. */
        final boolean map = screen == Screen.MAPPING;
        c.drawRoundRect(map ? 140 : 236, 60, map ? 1540 : 1436, 881, 22, 22, p);
        p.setColor(GREEN);
        c.drawRect(286, 178, 1386, 182, p);
        if (screen == Screen.UPDATE) {
            title(c, p, t("VERSIÓN ", "VERSION ") + apkVersion, t("Cambios de esta versión", "Changes in this version"));
            layoutNotes();
            c.save();
            c.clipRect(NOTE_X, NOTE_TOP, NOTE_X + NOTE_W + 4, NOTE_BOTTOM);
            c.translate(NOTE_X, NOTE_TOP - noteScroll);
            noteLayout.draw(c);
            c.restore();
            if (noteMax > 0) {                               /* barra de desplazamiento */
                final float track = NOTE_BOTTOM - NOTE_TOP;
                final float th = Math.max(40f, track * track / (track + noteMax));
                final float ty = NOTE_TOP + (track - th) * (noteScroll / noteMax);
                p.setStyle(Paint.Style.FILL);
                p.setColor(0xFF3A3A3A);
                c.drawRoundRect(1402, NOTE_TOP, 1410, NOTE_BOTTOM, 4, 4, p);
                p.setColor(0xFF9C9C9C);
                c.drawRoundRect(1402, ty, 1410, ty + th, 4, 4, p);
            }
            line(c, p, status, 736, 26, dim, false);
            add(rect(404, 776, 420, 74), percent >= 0 ? percent + "%" : t("ACTUALIZAR", "UPDATE"), true, false, this::download);
        } else if (screen == Screen.SOUND) {
            title(c, p, "AUDIO", later);
            line(c, p, t("Volumen general", "Master volume"), 258, 30, GREEN, true);
            for (int i = 0; i < 5; i++) {
                final int v = i * 25;
                add(rect(286 + i * 224, 290, 204, 74), v + "%", volume == v, false, () -> { volume = v; saveChoices(); });
            }
            line(c, p, t("Salida de audio", "Audio output"), 468, 30, GREEN, true);
            add(rect(286, 500, 540, 74), t("Estéreo", "Stereo"), mono == 0, false, () -> { mono = 0; saveChoices(); });
            add(rect(846, 500, 540, 74), "Mono", mono == 1, false, () -> { mono = 1; saveChoices(); });
            line(c, p, t("El idioma se elige dentro del juego.", "The language is chosen inside the game."), 616, 24, dim, false);
        } else if (screen == Screen.INFO) {
            drawInfo(c, p);
        } else if (screen == Screen.GRAPHICS) {
            title(c, p, t("GRÁFICOS", "GRAPHICS"), later);
            line(c, p, t("Resolución interna", "Internal resolution"), 258, 30, GREEN, true);
            for (int i = 0; i < 5; i++) {
                final int v = i;
                add(rect(286 + i * 224, 290, 204, 74), i == 0 ? "Auto" : i + "x", scaleChoice == i, false,
                        () -> { scaleChoice = v; saveChoices(); });
            }
            line(c, p, scaleChoice == 0 ? t("Auto: según el alto de la pantalla, hasta 3x; con pantalla completa baja si el cuadro es más ancho.",
                                            "Auto: from the screen height, up to 3x; in full screen it steps down for a wider frame.")
                    : (480 * scaleChoice) + " x " + (272 * scaleChoice)
                      + (scaleChoice == 4 ? t("  (puede bajar la fluidez)", "  (may lower the frame rate)") : ""), 392, 24, dim, false);
            line(c, p, t("Formato de la imagen", "Picture format"), 442, 30, GREEN, true);
            add(rect(286, 466, 540, 74), "Original (PSP)", fullChoice == 0, false, () -> { fullChoice = 0; saveChoices(); });
            add(rect(846, 466, 540, 74), t("Pantalla completa", "Full screen"), fullChoice == 1, false,
                    () -> { fullChoice = 1; saveChoices(); });
            line(c, p, fullChoice == 1 ? t("La imagen llena la pantalla: en el partido la cámara ve más campo y el resto se centra sin deformarse.",
                                            "The picture fills the screen: the match camera sees more of the pitch and the rest stays centred without stretching.")
                    : t("Como el juego original, con bordes negros donde sobre pantalla.",
                        "As the original game, with black bars on spare screen."), 566, 24, dim, false);
            line(c, p, t("Cámara PS2 y gráficos en hilo aparte: siempre activos.",
                         "PS2 camera and separate graphics thread: always on."), 626, 24, dim, false);
        } else if (screen == Screen.ONLINE) {
            title(c, p, t("CONFIGURACIÓN LAN", "LAN SETTINGS"),
                    t("Solo entre usuarios de este Recomp, en la misma red local.",
                      "Only between users of this Recomp, on the same local network."));
            add(rect(936, 116, 500, 66), t("Nombre: ", "Name: ") + lanName, false, false, this::editLanName);
            line(c, p, t("Cómo jugar", "How to play"), 238, 30, GREEN, true);
            line(c, p, t("En el juego: Partido \u2192 Ad hoc. Leyendas usa el mismo Ad hoc (requiere jugador Ser una Leyenda).",
                         "In the game: Match \u2192 Ad hoc. Legends uses the same Ad hoc (needs a Become a Legend player)."), 286, 26, white, false);
            line(c, p, t("Uno crea la sala (Crear sala) y el otro la busca (Buscar salón de juego).",
                         "One creates the room (Create room) and the other searches (Search for room)."), 326, 26, white, false);
            line(c, p, t("Sin internet ni servidores externos: mismo protocolo P11N2 y misma versión de la app.",
                         "No internet or external servers: same P11N2 protocol and same app version."), 366, 26, white, false);
            line(c, p, t("El nombre del dispositivo (arriba) identifica a este móvil en la LAN; pulsa el recuadro para cambiarlo.",
                         "The device name (above) identifies this phone on the LAN; press the box to change it."), 406, 26, white, false);
            line(c, p, t("En Android: pueden jugar 2 o más instancias en la misma WiFi; con partidas guardadas y mando.",
                         "On Android: 2 or more instances can play on the same Wi-Fi; with saved data and a gamepad."), 446, 26, white, false);
            line(c, p, t("Nota: el primer partido puede tardar unos segundos en sincronizar (cuenta atrás).",
                         "Note: the first match may take a few seconds to synchronise (countdown)."), 486, 24, dim, false);
            add(rect(404, 776, 420, 74), t("INICIAR JUEGO", "START GAME"), false, false, () -> {
                if (ready()) startActivity(new Intent(this, android.app.NativeActivity.class));
                else open(Screen.DATA);
            });
        } else if (screen == Screen.CONTROLS) {
            title(c, p, t("CONTROLES", "CONTROLS"), later);
            line(c, p, t("Botones táctiles en pantalla", "On-screen touch buttons"), 258, 30, GREEN, true);
            final String[] names = { t("Ocultar con mando", "Hide with gamepad"), t("Siempre visibles", "Always shown"),
                                     t("Siempre ocultos", "Always hidden") };
            for (int i = 0; i < 3; i++) {
                final int v = i;
                add(rect(286 + i * 372, 290, 356, 74), names[i], controlsChoice == i, false,
                        () -> { controlsChoice = v; saveChoices(); });
            }
            line(c, p, controlsChoice == 0 ? t("Se ocultan al conectar un mando y vuelven al desconectarlo.",
                                               "Hidden while a gamepad is connected.")
                    : controlsChoice == 1 ? t("Visibles aunque haya un mando.", "Shown even with a gamepad.")
                    : t("Solo se puede jugar con mando.", "A gamepad is needed to play."), 406, 24, dim, false);
            line(c, p, t("Mando físico", "Gamepad"), 468, 30, GREEN, true);
            add(rect(286, 500, 540, 74), t("MAPEAR BOTONES", "MAP BUTTONS"), false, false, () -> open(Screen.MAPPING));
        } else if (screen == Screen.MAPPING) {
            title(c, p, t("MANDO", "GAMEPAD"), later);
            for (int i = 0; i < pad.length; i++) {          /* cuatro columnas por cuatro filas */
                final int v = i;
                add(rect(178 + (i / 4) * 336, 246 + (i % 4) * 92, 318, 74),
                        waiting == i ? t("pulsa...", "press...") : keyName(pad[i]),
                        waiting == i, false, () -> waiting = waiting == v ? -1 : v);
                items.get(items.size() - 1).icon = i;
            }
            line(c, p, waiting >= 0 ? t("Pulsa en el mando el botón que quieres usar.", "Press the gamepad button to use.")
                    : t("Elige un botón de PS2 para cambiarlo.", "Choose a PS2 button to change it."), 640, 24, dim, false);
            add(rect(404, 776, 420, 74), t("RESTABLECER", "RESET"), false, false, () -> {
                System.arraycopy(PAD_DEFAULT, 0, pad, 0, pad.length);
                waiting = -1;
                saveChoices();
            });
        } else if (screen == Screen.DATA) {
            final boolean access = Environment.isExternalStorageManager();
            final boolean ok = access && isPes2011(new File(iso));
            title(c, p, t("DATOS", "DATA"), t("La app no incluye el juego.", "The app does not include the game."));
            line(c, p, t("Tu copia del juego", "Your copy of the game"), 258, 30, GREEN, true);
            line(c, p, ok ? iso : t("No hay ninguna ISO de PES 2011 cargada.", "No PES 2011 ISO loaded."), 306, 26, white, false);
            line(c, p, !access ? t("Android exige permitir el acceso a archivos antes de leer la ISO.",
                                   "Android requires file access before the ISO can be read.")
                    : !isoNote.isEmpty() ? isoNote : ok ? t("PES 2011 (ULUS10553), lista.", "PES 2011 (ULUS10553), ready.")
                    : t("Pulsa CARGAR ISO y elige tu archivo .iso.", "Press LOAD ISO and choose your .iso file."), 350, 24, dim, false);
            if (access)
                add(rect(286, 400, 540, 74), t("CARGAR ISO", "LOAD ISO"), true, false, () -> list(null));
            else
                add(rect(286, 400, 540, 74), t("PERMITIR ACCESO", "ALLOW ACCESS"), true, false,
                        () -> startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                                Uri.parse("package:" + getPackageName()))));
        } else if (screen == Screen.FILES) {
            title(c, p, t("CARGAR ISO", "LOAD ISO"), folder == null ? t("Almacenamiento", "Storage") : folder.getAbsolutePath());
            float y = 198;
            if (folder != null) {
                add(rect(286, y, 1100, 62), t("\u2191  Subir", "\u2191  Up"), false, true,
                        () -> list(isRoot(folder) ? null : folder.getParentFile()));
                y += 70;
            }
            final int rows = folder == null ? ROWS : ROWS - 1;
            first = Math.max(0, Math.min(first, entries.size() - rows));
            for (int i = first; i < Math.min(entries.size(), first + rows); i++, y += 70) {
                final File f = entries.get(i);
                add(rect(286, y, 1100, 62), folder == null ? f.getAbsolutePath()
                        : f.isDirectory() ? f.getName() + "/" : f.getName(), false, true, () -> pick(f));
            }
            if (entries.isEmpty()) line(c, p, t("No hay carpetas ni archivos .iso aquí.", "No folders or .iso files here."), y + 40, 26, dim, false);
        }
        /* En el panel de actualización los dos botones van en pareja, centrados en el panel. */
        add(screen == Screen.UPDATE || screen == Screen.ONLINE || screen == Screen.MAPPING
                        ? rect(848, 776, 420, 74) : rect(620, 776, 432, 74),
                t("VOLVER", "BACK"), false, false, this::back);
        focus = Math.max(0, Math.min(focus, items.size() - 1));
        for (int i = 0; i < items.size(); i++) {
            final Item it = items.get(i);
            final float[] r = it.r;
            /* ACTUALIZAR no lleva marco: su brillo late, más fuerte cuando está seleccionado. */
            final boolean shine = screen == Screen.UPDATE && it.chosen;
            if (shine) glow(c, p, r, 14, i == focus ? 1.6f : 0.6f);
            p.setStyle(Paint.Style.FILL);
            p.setColor(it.chosen ? GREEN : 0xFF181818);
            c.drawRoundRect(r[0], r[1], r[2], r[3], 14, 14, p);
            if (i == focus && !shine) outline(c, p, r[0], r[1], r[2], r[3], it.chosen);
            p.setColor(it.chosen ? 0xFF101010 : 0xFFE7E7E7);
            p.setTypeface(Typeface.DEFAULT_BOLD);
            p.setTextSize(28);
            final float left = it.icon >= 0 ? r[0] + 76 : r[0];
            final float room = r[2] - left - 30, w = p.measureText(it.label);
            if (w > room) p.setTextScaleX(room / w);
            p.setTextAlign(Paint.Align.CENTER);
            c.drawText(it.label, (left + r[2]) / 2, (r[1] + r[3]) / 2 + 10, p);
            p.setTextAlign(Paint.Align.LEFT);
            p.setTextScaleX(1);
            if (it.icon >= 0) pspIcon(c, p, it.icon, r[0] + 44, (r[1] + r[3]) / 2);
        }
    }

    /* Los botones de PS2, en el orden del mapeo: cruceta, ✕ ○ □ △, L1 R1 START SELECT L2 R2 L3 R3. */
    private void pspIcon(Canvas c, Paint p, int i, float x, float y) {
        final int body = 0xFF2B2B2B, edge = 0xFF8A8A8A, white = 0xFFE7E7E7;
        p.setStyle(Paint.Style.FILL);
        p.setColor(body);
        if (i < 4) {                                        /* cruceta, con la dirección encendida */
            c.drawRoundRect(x - 9, y - 27, x + 9, y + 27, 4, 4, p);
            c.drawRoundRect(x - 27, y - 9, x + 27, y + 9, 4, 4, p);
            final int[][] dir = { { 0, -1 }, { 0, 1 }, { -1, 0 }, { 1, 0 } };
            final float dx = dir[i][0], dy = dir[i][1];
            final Path arrow = new Path();
            arrow.moveTo(x + dx * 25, y + dy * 25);
            arrow.lineTo(x + dx * 11 - dy * 8, y + dy * 11 + dx * 8);
            arrow.lineTo(x + dx * 11 + dy * 8, y + dy * 11 - dx * 8);
            arrow.close();
            p.setColor(white);
            c.drawPath(arrow, p);
        } else if (i < 8) {                                 /* botones de acción, con su color */
            c.drawCircle(x, y, 27, p);
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth(4);
            if (i == 4) {
                p.setColor(0xFF8FA8E8);
                c.drawLine(x - 11, y - 11, x + 11, y + 11, p);
                c.drawLine(x - 11, y + 11, x + 11, y - 11, p);
            } else if (i == 5) {
                p.setColor(0xFFF07870);
                c.drawCircle(x, y, 13, p);
            } else if (i == 6) {
                p.setColor(0xFFE29AD0);
                c.drawRect(x - 11, y - 11, x + 11, y + 11, p);
            } else {
                p.setColor(0xFF4FD1B0);
                final Path tri = new Path();
                tri.moveTo(x, y - 14);
                tri.lineTo(x + 13, y + 9);
                tri.lineTo(x - 13, y + 9);
                tri.close();
                c.drawPath(tri, p);
            }
        } else if (i >= 14) {                               /* L3 y R3: pulsación de los sticks */
            c.drawCircle(x, y, 24, p);
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth(2);
            p.setColor(edge);
            c.drawCircle(x, y, 24, p);
            p.setStyle(Paint.Style.FILL);
            p.setColor(white);
            p.setTextAlign(Paint.Align.CENTER);
            p.setTextSize(20);
            c.drawText(i == 14 ? "L3" : "R3", x, y + 7, p);
            p.setTextAlign(Paint.Align.LEFT);
        } else {                                            /* L1/R1, L2/R2, START y SELECT */
            final boolean pill = i == 10 || i == 11;
            final float hw = 29, hh = pill ? 12 : 18, round = pill ? 12 : 8;
            c.drawRoundRect(x - hw, y - hh, x + hw, y + hh, round, round, p);
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth(2);
            p.setColor(edge);
            c.drawRoundRect(x - hw, y - hh, x + hw, y + hh, round, round, p);
            p.setStyle(Paint.Style.FILL);
            p.setColor(white);
            p.setTextAlign(Paint.Align.CENTER);
            p.setTextSize(pill ? 13 : 22);
            final String label = i == 8 ? "L1" : i == 9 ? "R1" : i == 10 ? "START" : i == 11 ? "SELECT"
                    : i == 12 ? "L2" : "R2";
            c.drawText(label, x, y + (pill ? 5 : 8), p);
            p.setTextAlign(Paint.Align.LEFT);
        }
        p.setStyle(Paint.Style.FILL);
    }

    /* Mando: izquierda/derecha dentro de la fila; arriba/abajo a la fila vecina (o desplaza la lista). */
    private void move(int dx, int dy) {
        if (items.isEmpty()) return;
        if (screen == Screen.FILES && dy != 0) {
            final int rows = folder == null ? ROWS : ROWS - 1;
            if (dy > 0 && focus == items.size() - 2 && first + rows < entries.size()) { first++; return; }
            if (dy < 0 && focus == (folder == null ? 0 : 1) && first > 0) { first--; return; }
        }
        final float[] a = items.get(focus).r;
        int best = -1;
        float score = Float.MAX_VALUE;
        for (int i = 0; i < items.size(); i++) {
            final float[] b = items.get(i).r;
            final float x = (b[0] + b[2] - a[0] - a[2]) / 2, y = (b[1] + b[3] - a[1] - a[3]) / 2;
            if (dx != 0 ? Math.abs(y) > 1 || x * dx <= 0 : y * dy <= 1) continue;
            final float d = dx != 0 ? Math.abs(x) : Math.abs(y) * 10 + Math.abs(x) / 100;
            if (d < score) { score = d; best = i; }
        }
        if (best >= 0) focus = best;
    }

    private void line(Canvas c, Paint p, String text, float y, float size, int color, boolean bold) {
        p.setStyle(Paint.Style.FILL);
        p.setColor(color);
        p.setTypeface(bold ? Typeface.DEFAULT_BOLD : Typeface.DEFAULT);
        p.setTextSize(size);
        p.setTextScaleX(1);
        final float w = p.measureText(text);
        if (w > 1100) p.setTextScaleX(1100 / w);   /* nunca se sale del panel */
        c.drawText(text, 286, y, p);
        p.setTextScaleX(1);
    }

    private void drawInfo(Canvas c, Paint p) {
        final int white = 0xFFE7E7E7, dim = 0xFF9C9C9C;
        line(c, p, "PES 2011 RECOMP", 132, 54, white, true);
        line(c, p, (es ? "Versión " : "Version ") + version(), 166, 24, dim, false);
        line(c, p, es ? "El proyecto" : "The project", 232, 30, GREEN, true);
        line(c, p, es ? "Recompilación estática no oficial de Pro Evolution Soccer 2011 (PSP) para Android, con Vulkan."
                      : "Unofficial static recompilation of Pro Evolution Soccer 2011 (PSP) for Android, on Vulkan.", 278, 26, white, false);
        line(c, p, es ? "Versión Alfa: la 1.0 será la primera con el juego original completo."
                      : "Alpha: 1.0 will be the first with the complete original game.", 318, 26, white, false);
        line(c, p, es ? "Necesita tu propia copia (ULUS10553): se carga en Datos."
                      : "Needs your own copy (ULUS10553): load it in Data.", 358, 26, white, false);
        line(c, p, es ? "Agradecimientos" : "Thanks", 424, 30, GREEN, true);
        line(c, p, es ? "sp00nznet, creador de psprecomp, la herramienta de recompilación que usamos (MIT)."
                      : "sp00nznet, author of psprecomp, the recompilation toolkit we use (MIT).", 470, 26, white, true);
        line(c, p, es ? "Base del host y del renderizador: ver NOTICE."
                      : "Host and renderer base: see NOTICE.", 510, 26, white, false);
        line(c, p, es ? "FFmpeg (video y sonido), pspdecrypt y libkirk, y la letra Montserrat."
                      : "FFmpeg (video and sound), pspdecrypt and libkirk, and the Montserrat typeface.", 550, 26, white, false);
        line(c, p, es ? "Código (GPL-3.0): github.com/Yotakon/PES2011-RECOMP-PSP"
                      : "Source (GPL-3.0): github.com/Yotakon/PES2011-RECOMP-PSP", 630, 24, dim, false);
        line(c, p, es ? "PES es propiedad de Konami. Proyecto no afiliado ni autorizado por Konami."
                      : "PES belongs to Konami. This project is not affiliated with or endorsed by Konami.", 664, 24, dim, false);
    }

    /* Halo verde que late (1,4 s): avisa de la versión nueva. Es un brillo, no el marco de selección. */
    private static void glow(Canvas c, Paint p, float[] r, float radius, float strength) {
        final double t = System.currentTimeMillis() % 1400 / 1400.0;
        final float k = (float) (0.5 - 0.5 * Math.cos(2 * Math.PI * t));
        p.setStyle(Paint.Style.STROKE);
        p.setColor(GREEN);
        for (int i = 4; i >= 1; i--) {
            p.setAlpha((int) ((25 + 75 * k) * strength * (5 - i) / 4));
            p.setStrokeWidth(i * (6 + 6 * k));
            c.drawRoundRect(r[0], r[1], r[2], r[3], radius, radius, p);
        }
        p.setAlpha(255);
    }

    /* Píldora abajo a la derecha: su texto es el estado de la búsqueda. */
    private void drawUpdate(Canvas c, Paint p) {
        final float[] r = { dw + UPDATE[0], UPDATE[1], dw + UPDATE[2], UPDATE[3] };
        final float cx = r[0] + 40, cy = (r[1] + r[3]) / 2;
        /* Con versión nueva: verde y con el brillo de ACTUALIZAR. Sin ella, apagado y en blanco; el marco
         * solo marca la selección. */
        final boolean on = apkUrl != null;
        if (on) {
            glow(c, p, r, 32, selected == UPDATER ? 1.6f : 0.8f);
            view.postInvalidateDelayed(40);
        }
        p.setStyle(Paint.Style.FILL);
        p.setColor(on ? GREEN : 0xFF181818);
        c.drawRoundRect(r[0], r[1], r[2], r[3], 32, 32, p);
        if (!on) {
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth(selected == UPDATER ? 7 : 3);
            p.setColor(selected == UPDATER ? 0xFFFFFFFF : 0xFF3A3A3A);
            c.drawRoundRect(r[0], r[1], r[2], r[3], 32, 32, p);
        }
        final android.graphics.Path arrow = new android.graphics.Path();   /* flecha gruesa hacia abajo */
        arrow.moveTo(cx - 6, cy - 17);
        arrow.lineTo(cx + 6, cy - 17);
        arrow.lineTo(cx + 6, cy);
        arrow.lineTo(cx + 17, cy);
        arrow.lineTo(cx, cy + 18);
        arrow.lineTo(cx - 17, cy);
        arrow.lineTo(cx - 6, cy);
        arrow.close();
        p.setStyle(Paint.Style.FILL);
        p.setColor(0xFFFFFFFF);
        c.drawPath(arrow, p);
        final String label = checking ? (es ? "Buscando..." : "Checking...")
                : percent >= 0 ? (es ? "Descargando " : "Downloading ") + percent + "%"
                : apkUrl != null ? (es ? "Actualizar " : "Update ") + apkVersion
                : (es ? "Buscar actualización" : "Check for updates");
        p.setStyle(Paint.Style.FILL);
        p.setColor(on ? 0xFF101010 : 0xFFEBEBEB);
        p.setTypeface(Typeface.DEFAULT_BOLD);
        p.setTextSize(25);
        final float w = p.measureText(label);
        if (w > 244) p.setTextScaleX(244 / w);
        c.drawText(label, r[0] + 68, cy + 9, p);
        p.setTextScaleX(1);
    }

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN);
        es = "es".equals(java.util.Locale.getDefault().getLanguage());
        view = new MenuView(this);
        view.setFocusable(true);
        view.setFocusableInTouchMode(true);
        setContentView(view);
        view.requestFocus();
        loadChoices();
        saveChoices();
        registerReceiver(installResult, new IntentFilter(INSTALLED), Context.RECEIVER_NOT_EXPORTED);
        update();                                 /* al abrir: si hay versión nueva, el botón brilla */
        if (!ready()) open(Screen.DATA);          /* sin ISO, lo primero es pedirla */
    }

    @Override protected void onResume() {
        super.onResume();
        if (!stored && Environment.isExternalStorageManager()) {   /* permiso recién dado */
            if (new File(DATA_DIR, "ajustes.txt").isFile()) loadChoices();
            stored = true;
            saveChoices();
        }
        view.invalidate();                        /* al volver de dar un permiso */
        sound.load(new File(iso));
    }

    @Override public void onWindowFocusChanged(boolean focus) {
        super.onWindowFocusChanged(focus);
        if (focus) getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_FULLSCREEN
                | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
    }

    private void activate(int item) {
        sound.play(UiSound.OK, volume);
        if (item == START) {
            if (ready()) startActivity(new Intent(this, android.app.NativeActivity.class));
            else open(Screen.DATA);
        } else if (item == EXIT) {
            finishAffinity();
        } else if (item == SETTINGS) {
            open(Screen.SOUND);
        } else if (item == INFO) {
            open(Screen.INFO);
        } else if (item == GRAPHICS) {
            open(Screen.GRAPHICS);
        } else if (item == CONTROLS) {
            open(Screen.CONTROLS);
        } else if (item == ONLINE) {
            open(Screen.ONLINE);
        } else if (item == DATA) {
            isoNote = "";
            open(Screen.DATA);
        } else if (item == UPDATER) {
            update();
        }
        /* las demás casillas todavía no hacen nada: la barra de ayuda lo dice */
    }

    /* la línea de arriba de la barra: qué hace la casilla marcada */
    private String help() {
        if (selected == UPDATER)                       /* el resultado de la búsqueda se lee aquí */
            return !status.isEmpty() ? status : es ? "Buscar actualización" : "Check for updates";
        return (es ? DESC_ES : DESC_EN)[selected];
    }

    /* Latido del contorno, medido en PES 2011 (pantalla de idioma) en PPSSPP y en una grabación del
     * juego: ciclo de 50 cuadros a 59,94 Hz; el verde va de 231 a 135 y el contorno se abre hasta 3
     * píxeles de PSP a lo ancho y 2 a lo alto; grosor 4. Se calcula como curva continua para que el
     * movimiento no salte de píxel en píxel en pantallas de más resolución. */
    private static final double PERIOD_NS = 50 * 1e9 / 59.94;
    private static final float PSP = H / 272;       /* un píxel de PSP en este menú */

    /* el contorno sobre el rectángulo dado; white: sobre una opción ya rellena de verde */
    private static void outline(Canvas c, Paint p, float x0, float y0, float x1, float y1, boolean white) {
        /* 0: cerrado y brillante; 1: abierto y oscuro */
        final float k = (float) (0.5 - 0.5 * Math.cos(2 * Math.PI * (System.nanoTime() % (long) PERIOD_NS) / PERIOD_NS));
        final float w = 4 * PSP, dx = 3 * k * PSP - w / 2, dy = 2 * k * PSP - w / 2;
        p.setStyle(Paint.Style.STROKE);
        p.setStrokeWidth(w);
        p.setColor(white ? 0xFFFFFFFF : 0xFF000000 | 24 << 16 | (int) (231 - 96 * k) << 8 | (int) (82 - 28 * k));
        c.drawRoundRect(x0 - dx, y0 - dy, x1 + dx, y1 + dy, 14, 14, p);
        p.setStyle(Paint.Style.FILL);
    }

    /* la línea de abajo de la barra: cada botón de PSP dibujado, con lo que hace */
    private void drawButtons(Canvas c, Paint p, boolean back) {
        final float y = 909;
        float x = 70;
        x = hint(c, p, x, y, 0, es ? "Seleccionar" : "Select");
        if (back) x = hint(c, p, x, y, 1, es ? "Atrás" : "Back");
        hint(c, p, x, y, 2, screen == Screen.UPDATE && noteMax > 0 ? t("Desplazar", "Scroll")
                                                                  : t("Mover", "Move"));
    }

    /* icono: 0 = cruz, 1 = triángulo, 2 = cruceta; devuelve dónde empieza el siguiente */
    private float hint(Canvas c, Paint p, float x, float y, int icon, String label) {
        if (icon < 2) {
            p.setStyle(Paint.Style.FILL);
            p.setColor(0xFF202430);
            c.drawCircle(x, y, 14, p);
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth(2);
            p.setColor(0xFF969CAA);
            c.drawCircle(x, y, 14, p);
            p.setStrokeWidth(3);
            if (icon == 0) {
                p.setColor(0xFF7CB2E8);
                c.drawLine(x - 6, y - 6, x + 6, y + 6, p);
                c.drawLine(x - 6, y + 6, x + 6, y - 6, p);
            } else {
                p.setColor(0xFF40E2A0);
                c.drawLine(x, y - 8, x + 7.5f, y + 5, p);
                c.drawLine(x + 7.5f, y + 5, x - 7.5f, y + 5, p);
                c.drawLine(x - 7.5f, y + 5, x, y - 8, p);
            }
        } else {
            p.setStyle(Paint.Style.FILL);
            p.setColor(0xFF969CAA);
            c.drawRect(x - 5, y - 15, x + 5, y + 15, p);
            c.drawRect(x - 15, y - 5, x + 15, y + 5, p);
        }
        p.setStyle(Paint.Style.FILL);
        p.setColor(0xFFC4CAD6);
        p.setTypeface(Typeface.DEFAULT);
        p.setTextSize(22);
        c.drawText(label, x + 22, y + 8, p);
        return x + 22 + p.measureText(label) + 46;
    }

    private final class MenuView extends View {
        private final Bitmap back, ui;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
        private float scale, top;

        MenuView(Context context) {
            super(context);
            final BitmapFactory.Options o = new BitmapFactory.Options();
            o.inScaled = false;
            back = BitmapFactory.decodeResource(getResources(),
                    getResources().getIdentifier("launcher_bg", "drawable", getPackageName()), o);
            ui = BitmapFactory.decodeResource(getResources(),
                    getResources().getIdentifier("launcher_ui", "drawable", getPackageName()), o);
        }

        @Override protected void onDraw(Canvas c) {
            scale = Math.min(getWidth() / W, getHeight() / H);
            dw = getWidth() / scale;
            top = (getHeight() - H * scale) / 2;
            c.drawColor(0xFF070B16);
            c.translate(0, top);
            c.scale(scale, scale);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(0xFFFFFFFF);
            c.drawBitmap(back, null, new android.graphics.RectF(dw - 2200, 0, dw, H), paint);   /* derecha */
            c.drawBitmap(ui, null, new android.graphics.RectF(0, 0, 880, H), paint);            /* izquierda */

            /* barra de ayuda: el texto de la casilla */
            paint.setColor(0xFFE7E7E7);
            paint.setTypeface(Typeface.DEFAULT);
            paint.setTextSize(27);
            final float wide = paint.measureText(help());
            if (wide > 740) paint.setTextScaleX(740 / wide);
            c.drawText(help(), 64, 878, paint);
            paint.setTextScaleX(1);
            drawButtons(c, paint, false);

            drawUpdate(c, paint);
            if (selected != UPDATER) {
                final float[] q = TILE[selected];
                outline(c, paint, q[0], q[1], q[0] + TW, q[1] + TH, false);
            }
            if (screen != Screen.MENU) {              /* panel centrado sobre el menú atenuado */
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(0xD0000000);
                c.drawRect(0, 0, dw, H, paint);
                drawButtons(c, paint, true);
                c.translate((dw - W) / 2, 0);
                drawPanel(c, paint);
            }
            postInvalidateOnAnimation();              /* mantiene el latido */
        }

        private int tileAt(float x, float y) {
            final float px = x / scale, py = (y - top) / scale;
            for (int i = 0; i < TILE.length; i++) {
                final float[] q = TILE[i];
                if (px >= q[0] && px <= q[0] + TW && py >= q[1] && py <= q[1] + TH) return i;
            }
            if (px >= dw + UPDATE[0] && px <= dw + UPDATE[2] && py >= UPDATE[1] && py <= UPDATE[3]) return UPDATER;
            return -1;
        }

        private int down = -1;
        private float downY;
        private boolean scrolled;

        private int itemAt(MotionEvent e) {
            final float x = e.getX() / scale - (dw - W) / 2, y = (e.getY() - top) / scale;
            for (int i = 0; i < items.size(); i++) {
                final float[] r = items.get(i).r;
                if (x >= r[0] && x <= r[2] && y >= r[1] && y <= r[3]) return i;
            }
            return -1;
        }

        /* Un toque selecciona; en las casillas y en el explorador, el segundo entra. */
        @Override public boolean onTouchEvent(MotionEvent e) {
            final int action = e.getActionMasked();
            if (screen == Screen.MENU) {
                final int item = tileAt(e.getX(), e.getY());
                if (action == MotionEvent.ACTION_DOWN) down = item;
                else if (action == MotionEvent.ACTION_UP && item >= 0 && item == down) {
                    selected = item;
                    invalidate();
                    if (armed == item) { armed = -1; activate(item); }
                    else { armed = item; sound.play(UiSound.MOVE, volume); }
                }
                return true;
            }
            if (action == MotionEvent.ACTION_DOWN) {
                down = itemAt(e);
                downY = e.getY();
                scrolled = false;
            } else if (action == MotionEvent.ACTION_MOVE && screen == Screen.FILES) {
                final int rows = (int) ((downY - e.getY()) / (70 * scale));      /* arrastrar desplaza la lista */
                if (rows != 0) {
                    first = Math.max(0, first + rows);
                    downY = e.getY();
                    scrolled = true;
                    armed = -1;
                    invalidate();
                }
            } else if (action == MotionEvent.ACTION_MOVE && screen == Screen.UPDATE) {
                final float dy = downY - e.getY();                  /* arrastrar desplaza las notas */
                if (!scrolled && Math.abs(dy) < 16 * scale) return true;
                scrollNotes(dy / scale);
                downY = e.getY();
                scrolled = true;
                armed = -1;
                invalidate();
            } else if (action == MotionEvent.ACTION_UP && !scrolled) {
                final int hit = itemAt(e);
                if (hit < 0 || hit != down) return true;
                final Item it = items.get(hit);
                focus = hit;
                invalidate();
                if (!it.twice || armed == hit) { armed = -1; press(it); }
                else { armed = hit; sound.play(UiSound.MOVE, volume); }
            }
            return true;
        }

        /* L2/R2 en los mandos que los mandan como eje: se asignan como sus teclas. */
        @Override public boolean onGenericMotionEvent(MotionEvent e) {
            final boolean l = Math.max(e.getAxisValue(MotionEvent.AXIS_LTRIGGER), e.getAxisValue(MotionEvent.AXIS_BRAKE)) > 0.5f;
            final boolean r = Math.max(e.getAxisValue(MotionEvent.AXIS_RTRIGGER), e.getAxisValue(MotionEvent.AXIS_GAS)) > 0.5f;
            final int code = l && !trigL ? KeyEvent.KEYCODE_BUTTON_L2 : r && !trigR ? KeyEvent.KEYCODE_BUTTON_R2 : 0;
            trigL = l;
            trigR = r;
            if (waiting >= 0 && code != 0) {
                assign(code);
                invalidate();
                return true;
            }
            return super.onGenericMotionEvent(e);
        }

        @Override public boolean onKeyDown(int code, KeyEvent e) {
            armed = -1;
            if (waiting >= 0) {                     /* la siguiente tecla es la elegida */
                if (e.getRepeatCount() > 0) return true;
                if (code == KeyEvent.KEYCODE_BACK) waiting = -1;
                else assign(code);
                invalidate();
                return true;
            }
            code = mapped(code);
            if (code == 0) return true;             /* consumida: Android no le inventa otra tecla */
            final boolean ok = code == KeyEvent.KEYCODE_BUTTON_A || code == KeyEvent.KEYCODE_ENTER
                    || code == KeyEvent.KEYCODE_DPAD_CENTER;
            final int before = screen == Screen.MENU ? selected : focus;
            if (screen != Screen.MENU) {
                final boolean dpad = code >= KeyEvent.KEYCODE_DPAD_UP && code <= KeyEvent.KEYCODE_DPAD_RIGHT;
                final int top = first;
                if (code == KeyEvent.KEYCODE_DPAD_LEFT) move(-1, 0);
                else if (code == KeyEvent.KEYCODE_DPAD_RIGHT) move(1, 0);
                else if (code == KeyEvent.KEYCODE_DPAD_UP && screen == Screen.UPDATE) {
                    final float beforeScroll = noteScroll;
                    scrollNotes(-96);
                    if (noteScroll != beforeScroll) sound.play(UiSound.MOVE, volume);
                } else if (code == KeyEvent.KEYCODE_DPAD_DOWN && screen == Screen.UPDATE) {
                    final float beforeScroll = noteScroll;
                    scrollNotes(96);
                    if (noteScroll != beforeScroll) sound.play(UiSound.MOVE, volume);
                } else if (code == KeyEvent.KEYCODE_DPAD_UP) move(0, -1);
                else if (code == KeyEvent.KEYCODE_DPAD_DOWN) move(0, 1);
                else if (code == KeyEvent.KEYCODE_BACK || code == KeyEvent.KEYCODE_BUTTON_B
                        || code == KeyEvent.KEYCODE_BUTTON_Y) back();       /* en PES se vuelve con triángulo */
                else if (ok) {
                    if (e.getRepeatCount() == 0 && !items.isEmpty()) press(items.get(focus));
                }
                else return super.onKeyDown(code, e);
                if (dpad && (focus != before || first != top)) sound.play(UiSound.MOVE, volume);
                invalidate();
                return true;
            }
            switch (code) {
            /* el botón de actualización queda a la derecha de "Salir" */
            case KeyEvent.KEYCODE_DPAD_LEFT:  selected = selected == UPDATER ? EXIT : selected ^ 1; break;
            case KeyEvent.KEYCODE_DPAD_RIGHT: selected = selected == EXIT ? UPDATER : selected == UPDATER ? INFO : selected ^ 1; break;
            case KeyEvent.KEYCODE_DPAD_UP:    selected = selected == UPDATER ? EXIT : (selected + 6) % 8; break;
            case KeyEvent.KEYCODE_DPAD_DOWN:  selected = selected == UPDATER ? 1 : (selected + 2) % 8; break;
            case KeyEvent.KEYCODE_BUTTON_A:
            case KeyEvent.KEYCODE_ENTER:
            case KeyEvent.KEYCODE_DPAD_CENTER:
                if (e.getRepeatCount() == 0) activate(selected);
                return true;
            default: return super.onKeyDown(code, e);
            }
            if (selected != before) sound.play(UiSound.MOVE, volume);
            invalidate();
            return true;
        }
    }
}
