package com.yotakon.pes2011recomp;

import android.media.AudioAttributes;
import android.media.AudioFormat;
import android.media.AudioTrack;

import java.io.File;
import java.io.RandomAccessFile;
import java.util.zip.CRC32;

/* Los sonidos de interfaz de PES 2011 (mover, aceptar y atrás). No van en la app: se leen de la copia del
 * juego del usuario. Son tres muestras PS-ADPCM dentro de USRDIR/0TEXT.cpk, identificadas en los
 * menús del juego con el registro del sintetizador (PSP_SAS_LOG=1). Si la copia no tiene esos
 * bytes exactos (comprobación CRC), el menú queda sin sonido. */
final class UiSound {
    static final int MOVE = 0, OK = 1, BACK = 2;
    /* {posición dentro de 0TEXT.cpk, bytes, CRC32, tono del sintetizador} */
    private static final long[][] SAMPLE = { { 208814800L, 688, 0x52458d5cL, 0x659 },
                                             { 208817440L, 1504, 0x1c69af64L, 0xBAC },
                                             { 208815488L, 1952, 0x8bc09b72L, 0xB9C } };
    private static final float GAME_VOLUME = 1315f / 4096;        /* el que usa el juego al reproducirlos */

    private final AudioTrack[] track = new AudioTrack[SAMPLE.length];

    void load(File iso) {
        try (RandomAccessFile in = new RandomAccessFile(iso, "r")) {
            final long base = find(in, "PSP_GAME", "USRDIR", "0TEXT.CPK");
            if (base < 0) return;
            for (int i = 0; i < SAMPLE.length; i++) {
                if (track[i] != null) continue;
                final byte[] vag = new byte[(int) SAMPLE[i][1]];
                in.seek(base + SAMPLE[i][0]);
                in.readFully(vag);
                final CRC32 crc = new CRC32();
                crc.update(vag);
                if (crc.getValue() != SAMPLE[i][2]) continue;
                final short[] pcm = decode(vag);
                final AudioTrack t = new AudioTrack.Builder()
                        .setAudioAttributes(new AudioAttributes.Builder()
                                .setUsage(AudioAttributes.USAGE_GAME)
                                .setContentType(AudioAttributes.CONTENT_TYPE_SONIFICATION).build())
                        .setAudioFormat(new AudioFormat.Builder()
                                .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                                .setSampleRate((int) (44100 * SAMPLE[i][3] / 0x1000))
                                .setChannelMask(AudioFormat.CHANNEL_OUT_MONO).build())
                        .setTransferMode(AudioTrack.MODE_STATIC)
                        .setBufferSizeInBytes(pcm.length * 2).build();
                t.write(pcm, 0, pcm.length);
                track[i] = t;
            }
        } catch (Exception ignored) { }                /* sin ISO o sin permiso: sin sonido */
    }

    /* volume: el volumen general de la app, 0..100 */
    void play(int which, int volume) {
        final AudioTrack t = track[which];
        if (t == null) return;
        t.stop();
        t.reloadStaticData();
        t.setVolume(GAME_VOLUME * volume / 100);
        t.play();
    }

    /* posición en bytes de un archivo del disco (ISO 9660); -1 si no está */
    private static long find(RandomAccessFile in, String... path) throws Exception {
        final byte[] pvd = new byte[2048];
        in.seek(16 * 2048);
        in.readFully(pvd);
        long lba = le32(pvd, 158), size = le32(pvd, 166);
        for (String name : path) {
            final byte[] dir = new byte[(int) Math.min(size, 65536)];
            in.seek(lba * 2048);
            in.readFully(dir);
            boolean found = false;
            for (int i = 0; i + 33 < dir.length && !found; ) {
                final int len = dir[i] & 255;
                if (len == 0) { i = (i / 2048 + 1) * 2048; continue; }
                final String entry = new String(dir, i + 33, dir[i + 32] & 255, "US-ASCII");
                if (entry.equalsIgnoreCase(name) || entry.equalsIgnoreCase(name + ";1")) {
                    lba = le32(dir, i + 2);
                    size = le32(dir, i + 10);
                    found = true;
                }
                i += len;
            }
            if (!found) return -1;
        }
        return lba * 2048;
    }

    private static long le32(byte[] b, int i) {
        return (b[i] & 255L) | (b[i + 1] & 255L) << 8 | (b[i + 2] & 255L) << 16 | (b[i + 3] & 255L) << 24;
    }

    /* PS-ADPCM: bloques de 16 bytes, 28 muestras cada uno; el indicador 7 marca el final */
    static short[] decode(byte[] vag) {
        final int[][] k = { { 0, 0 }, { 60, 0 }, { 115, -52 }, { 98, -55 }, { 122, -60 } };
        final short[] out = new short[vag.length / 16 * 28];
        int n = 0, h1 = 0, h2 = 0;
        for (int b = 0; b + 16 <= vag.length; b += 16) {
            if (vag[b + 1] == 7) break;
            final int shift = vag[b] & 15, f = Math.min((vag[b] >> 4) & 15, 4);
            for (int i = 0; i < 28; i++) {
                final int nibble = (vag[b + 2 + i / 2] >> (i % 2 * 4)) & 15;
                int s = (short) (nibble << 12) >> shift;
                s += (h1 * k[f][0] + h2 * k[f][1]) >> 6;
                s = Math.max(-32768, Math.min(32767, s));
                h2 = h1;
                h1 = s;
                out[n++] = (short) s;
            }
        }
        return java.util.Arrays.copyOf(out, n);
    }
}
