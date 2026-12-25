/* PES11PORT (copied from la base upstream, without its music replacement) — sceAtrac3plus: the firmware's ATRAC3 / ATRAC3plus stream decoder,
 * as far as a game's own music player needs it to *run*.
 *
 * PES11 streams its music from disc: it hands the library the first 128 KB of a
 * RIFF/WAVE file, then loops "how many frames are left buffered? -> where do I
 * put more, and from which file offset? -> here are N more bytes -> decode one
 * frame". This implements that protocol with exact accounting (frames
 * buffered, file offsets, end of stream, loop points), so the player's state
 * machine runs at the stream's own pace and the game sees the music "playing".
 *
 * Every byte the game feeds in is kept host-side at its file offset, so the
 * guest buffer is only a transfer area and a loop never needs a re-read.
 *
 * Frames are decoded by at3.c (libavcodec) when the host is built with it;
 * otherwise hle_DecodeData writes silence.
 */
#include "atrac.h"
#include "at3.h"

#include <psprecomp/hle.h>
#include <psprecomp/mem.h>
#include <psprecomp/cpu.h>

#include <stdlib.h>
#include <string.h>

#define ERROR_BAD_ATRACID          0x80630005u
#define ERROR_UNKNOWN_FORMAT       0x80630006u
#define ERROR_ALL_DATA_LOADED      0x80630009u
#define ERROR_NO_ATRACID           0x80630003u
#define ERROR_NO_LOOP_INFORMATION  0x80630021u
#define ERROR_SECOND_BUFFER_NOT_NEEDED 0x80630022u
#define ERROR_BUFFER_IS_EMPTY      0x80630023u
#define ERROR_ALL_DATA_DECODED     0x80630024u

#define ALLDATA_IS_ON_MEMORY             (-1)
#define NONLOOP_STREAM_DATA_IS_ON_MEMORY (-2)

#define MAX_ATRAC      6
#define MAX_FILE_SIZE  (64u << 20)

typedef struct {
    int      used, all_loaded;       /* all_loaded: the whole file came in the first buffer */
    uint32_t buf, buf_size;          /* the game's transfer buffer */
    uint8_t *file;                   /* host copy of the stream, by file offset */
    uint32_t file_size, fed;         /* fed = bytes of the file received so far */
    uint32_t data_off, frame_bytes, frame_samples;
    int32_t  end_sample;
    int32_t  loop_start, loop_end;   /* file samples; loop_end < 0 = no loop */
    int32_t  loop_num;               /* remaining loops, -1 = forever */
    int32_t  cur;                    /* next sample to decode, in file samples */
    int32_t  first;                  /* file sample of the song's sample 0: encoder + decoder delay */
    int      preroll;                /* frames to decode and drop before the next one (start, loop) */
    int      plus, channels, rate;
    uint8_t  extra[32];
    int      extra_len;
    pes11_at3 *dec;                   /* NULL: no decoder, silence */
    /* Traza de comentarios (MSOUND: ATRAC3plus mono 44.1 kHz, bloque 192):
     * se registra cada frase para medir frases cortadas o solapadas. */
    int      voice;
    uint64_t vhash;
    int      vfin;
    int64_t  vdec;
    int      vcalls;
} atrac;

static atrac g_atrac[MAX_ATRAC];
static int g_log = -1;                   /* PES11_ATRAC_LOG=1: the player's calls, for diagnosis */
#define ALOG(...) do { if (g_log < 0) { const char *e_ = getenv("PES11_ATRAC_LOG"); g_log = e_ && *e_ == '1'; } \
                       if (g_log) { fprintf(stderr, "[atrac %8.3f] ", (double)psp_time_usec() / 1e6); \
                                    fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

static void guest_read(uint8_t *dst, uint32_t addr, uint32_t len) {
    if (psp_mem_read_block(dst, addr, len) != 0)
        for (uint32_t i = 0; i < len; i++) dst[i] = psp_read8(addr + i);
}

static uint32_t le32(const uint8_t *p) {
    return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static atrac *id_arg(void) {
    uint32_t id = psp_arg(0);
    return id < MAX_ATRAC && g_atrac[id].used ? &g_atrac[id] : NULL;
}

/* File offset of the frame holding the next sample to decode. */
static uint32_t frame_offset(const atrac *a) {
    return a->data_off + (uint32_t)(a->cur / (int32_t)a->frame_samples) * a->frame_bytes;
}

/* Whole frames buffered ahead of the decode position; negative once nothing
 * more will ever be needed from the game. */
static int32_t remain_frames(const atrac *a) {
    if (a->all_loaded) return ALLDATA_IS_ON_MEMORY;
    if (a->fed >= a->file_size)
        return a->loop_end >= 0 ? ALLDATA_IS_ON_MEMORY : NONLOOP_STREAM_DATA_IS_ON_MEMORY;
    uint32_t pos = frame_offset(a);
    return a->fed > pos ? (int32_t)((a->fed - pos) / a->frame_bytes) : 0;
}

static int32_t decoder_delay(const atrac *a) { return a->plus ? 368 : 69; }

/* Traza de voces MSOUND: FNV-1a 64 igual que tools/msound_index.py. */
static int voice_log_on(void) {
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("PES11_MSOUND_LOG");
        on = !(e && *e == '0');
    }
    return on;
}

static uint64_t fnv1a64(uint64_t h, const uint8_t *p, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) { h ^= p[i]; h *= 0x100000001b3ull; }
    return h;
}

static uint64_t atrac_hash(const atrac *a) {
    return fnv1a64(0xcbf29ce484222325ull, a->file, a->fed);
}

static int voices_active(const atrac *self) {
    int n = 0;
    for (int i = 0; i < MAX_ATRAC; i++) {
        const atrac *o = &g_atrac[i];
        if (o != self && o->used && o->voice && !o->vfin) n++;
    }
    return n;
}

static void voice_log(const atrac *a, const char *ev) {
    if (!voice_log_on() || !a->voice) return;
    const int64_t resto = (int64_t)a->first + a->end_sample - a->cur;
    fprintf(stderr, "[voz] ev=%s t=%.3f aid=%d hash=%016llx dur=%.3f muestras=%d primer=%d "
            "cur=%d resto=%lld dec=%lld fin=%d llam=%d activas=%d\n",
            ev, (double)psp_time_usec() / 1e6, (int)(a - g_atrac),
            (unsigned long long)a->vhash, (double)a->end_sample / (a->rate ? a->rate : 44100),
            a->end_sample, a->first, a->cur, (long long)(resto > 0 ? resto : 0),
            (long long)a->vdec, a->vfin, a->vcalls, voices_active(a));
}

/* Parse the RIFF/WAVE header: `fmt ` (codec, block size), `fact` (length in
 * samples), `smpl` (loop points), `data` (where the frames start). */
static int parse_header(atrac *a, const uint8_t *h, uint32_t len) {
    if (len < 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) return -1;
    uint32_t data_size = 0;
    a->file_size = le32(h + 4) + 8;
    a->end_sample = -1;
    a->loop_end = -1;
    int32_t first_offset = 0;
    int fact_ext = 0;
    for (uint32_t i = 12; i + 8 <= len; ) {
        const uint8_t *c = h + i + 8;
        uint32_t size = le32(h + i + 4);
        if (!memcmp(h + i, "data", 4)) {
            a->data_off = i + 8;
            data_size = size;
            break;
        }
        if (i + 8 + size > len) return -1;
        if (!memcmp(h + i, "fmt ", 4) && size >= 14) {
            uint32_t codec = c[0] | (c[1] << 8);
            if (codec == 0x0270)      a->frame_samples = 1024;      /* ATRAC3 */
            else if (codec == 0xFFFE) a->frame_samples = 2048;      /* ATRAC3plus */
            else return -1;
            a->plus = codec == 0xFFFE;
            a->channels = c[2] | (c[3] << 8);
            a->rate = (int)le32(c + 4);
            a->frame_bytes = c[12] | (c[13] << 8);
            /* Plain ATRAC3 carries its decoder setup after WAVEFORMATEX. */
            if (!a->plus && size >= 18 + 14) { memcpy(a->extra, c + 18, 14); a->extra_len = 14; }
        } else if (!memcmp(h + i, "fact", 4) && size >= 4) {
            a->end_sample = (int32_t)le32(c);
            if (size >= 8) first_offset = (int32_t)le32(c + 4);
            if (size >= 12) fact_ext = 1;      /* PES2011's extended fact: first + 184 samples */
        } else if (!memcmp(h + i, "smpl", 4) && size >= 36 + 24 && le32(c + 28) > 0) {
            a->loop_start = (int32_t)le32(c + 36 + 8);
            a->loop_end   = (int32_t)le32(c + 36 + 12);
        }
        i += 8 + size + (size & 1);
    }
    if (!a->data_off || !a->frame_bytes || !a->frame_samples) return -1;
    if (a->file_size < a->data_off + data_size) a->file_size = a->data_off + data_size;
    if (a->file_size > MAX_FILE_SIZE) return -1;
    if (a->end_sample < 0)
        a->end_sample = (int32_t)(data_size / a->frame_bytes * a->frame_samples);
    /* The decoder's output starts with the encoder's and its own delay: the song begins `first`
     * samples in, and the loop points count from there too. PES2011's WAVE headers carry an
     * extended fact chunk (12 bytes): firstSampleOffset is at +4 and the ATRAC3plus extra 0xb8
     * samples come off before adding the decoder's delay. */
    if (!first_offset) first_offset = a->plus ? 0x800 : 0x400;
    if (fact_ext && a->plus) {
        first_offset -= 0xb8;
        if (a->loop_end >= 0) { a->loop_start -= 0xb8; a->loop_end -= 0xb8; }
    }
    a->first = first_offset + decoder_delay(a);
    if (a->loop_end >= 0) {
        a->loop_start += decoder_delay(a);
        a->loop_end += decoder_delay(a);
    }
    a->cur = a->first;
    a->preroll = a->first / (int32_t)a->frame_samples;
    a->voice = a->plus && a->channels == 1 && a->rate == 44100 && a->frame_bytes == 192;
    return 0;
}

/* int sceAtracSetDataAndGetID(void *buf, u32 size) */
static void hle_SetDataAndGetID(void) {
    const uint32_t buf = psp_arg(0), size = psp_arg(1);
    int id = 0;
    while (id < MAX_ATRAC && g_atrac[id].used) id++;
    if (id == MAX_ATRAC) { psp_ret(ERROR_NO_ATRACID); return; }

    atrac *a = &g_atrac[id];
    memset(a, 0, sizeof *a);
    uint8_t head[1024];
    const uint32_t n = size < sizeof head ? size : (uint32_t)sizeof head;
    guest_read(head, buf, n);
    if (parse_header(a, head, n) != 0 || !(a->file = (uint8_t *)calloc(1, a->file_size + 64))) {
        psp_ret(ERROR_UNKNOWN_FORMAT);
        return;
    }
    a->buf = buf;
    a->buf_size = size;
    a->all_loaded = size >= a->file_size;
    a->fed = size < a->file_size ? size : a->file_size;
    guest_read(a->file, buf, a->fed);
    if (a->voice) {
        a->vhash = atrac_hash(a);
        voice_log(a, "inicio");
    }
    a->dec = pes11_at3_open(a->plus, a->channels, a->rate, (int)a->frame_bytes,
                           a->extra_len ? a->extra : NULL, a->extra_len);
    a->used = 1;
    ALOG("SetData id %d: %u bytes, file %u, %d samples, loop %d..%d", id, size, a->file_size, a->end_sample,
         a->loop_start, a->loop_end);
    psp_ret((uint32_t)id);
}

static void hle_ReleaseAtracID(void) {
    atrac *a = id_arg();
    if (!a) { psp_ret(ERROR_BAD_ATRACID); return; }
    ALOG("Release id %d at sample %d/%d", (int)psp_arg(0), a->cur, a->end_sample);
    voice_log(a, "libera");
    pes11_at3_close(a->dec);
    free(a->file);
    memset(a, 0, sizeof *a);
    psp_ret(0);
}

/* A second buffer holds the tail after a loop's end. With the whole stream
 * kept host-side there is never a need for one. */
static void hle_GetSecondBufferInfo(void) {
    psp_ret(id_arg() ? ERROR_SECOND_BUFFER_NOT_NEEDED : ERROR_BAD_ATRACID);
}
static void hle_SetSecondBuffer(void) { psp_ret(id_arg() ? 0 : ERROR_BAD_ATRACID); }

/* int sceAtracSetLoopNum(int id, int loops)   (-1 = forever) */
static void hle_SetLoopNum(void) {
    atrac *a = id_arg();
    if (!a) { psp_ret(ERROR_BAD_ATRACID); return; }
    if (a->loop_end < 0) { psp_ret(ERROR_NO_LOOP_INFORMATION); return; }
    a->loop_num = (int32_t)psp_arg(1);
    ALOG("SetLoopNum id %d: %d", (int)psp_arg(0), a->loop_num);
    psp_ret(0);
}

static void hle_GetRemainFrame(void) {
    atrac *a = id_arg();
    if (!a) { psp_ret(ERROR_BAD_ATRACID); return; }
    psp_write32(psp_arg(1), (uint32_t)remain_frames(a));
    static int n; if (++n % 200 == 0) ALOG("GetRemainFrame -> %d (x200)", remain_frames(a));
    psp_ret(0);
}

/* int sceAtracGetStreamDataInfo(int id, u8 **write, u32 *writable, u32 *file_offset) */
static void hle_GetStreamDataInfo(void) {
    atrac *a = id_arg();
    if (!a) { psp_ret(ERROR_BAD_ATRACID); return; }
    const uint32_t left = a->all_loaded ? 0 : a->file_size - a->fed;
    const uint32_t writable = left < a->buf_size ? left : a->buf_size;
    psp_write32(psp_arg(1), a->buf);
    psp_write32(psp_arg(2), writable);
    psp_write32(psp_arg(3), writable ? a->fed : 0);
    ALOG("GetStreamDataInfo: write %u bytes at file offset %u (cur %d)", writable, writable ? a->fed : 0, a->cur);
    psp_ret(0);
}

/* int sceAtracAddStreamData(int id, u32 bytes) -- the game has read `bytes`
 * to the address GetStreamDataInfo gave it. */
static void hle_AddStreamData(void) {
    atrac *a = id_arg();
    if (!a) { psp_ret(ERROR_BAD_ATRACID); return; }
    if (a->all_loaded) { psp_ret(ERROR_ALL_DATA_LOADED); return; }
    uint32_t n = psp_arg(1);
    if (n > a->file_size - a->fed) n = a->file_size - a->fed;
    if (n > a->buf_size) n = a->buf_size;
    guest_read(a->file + a->fed, a->buf, n);
    a->fed += n;
    if (a->voice) {
        a->vhash = atrac_hash(a);
        voice_log(a, "carga");
    }
    ALOG("AddStreamData %u -> fed %u/%u", n, a->fed, a->file_size);
    psp_ret(0);
}

/* int sceAtracDecodeData(int id, s16 *out, int *samples, int *finished, int *remain)
 * One frame of stereo 16-bit PCM per call. */
static void hle_DecodeData(void) {
    atrac *a = id_arg();
    const uint32_t out = psp_arg(1), samples_ptr = psp_arg(2), finish_ptr = psp_arg(3),
                   remain_ptr = psp_arg(4);
    if (!a) { psp_ret(ERROR_BAD_ATRACID); return; }

    /* PES2011: with the whole file fed, a frame past its end can never arrive (the last samples of
     * a short stream fall in the decoder's delay): the stream is over, not starved. */
    if (a->cur >= a->first + a->end_sample ||
        (a->fed >= a->file_size && frame_offset(a) + a->frame_bytes > a->file_size)) {
        ALOG("Decode: all decoded");
        psp_write32(samples_ptr, 0);
        psp_write32(finish_ptr, 1);
        psp_write32(remain_ptr, (uint32_t)remain_frames(a));
        psp_ret(ERROR_ALL_DATA_DECODED);
        return;
    }
    if (frame_offset(a) + a->frame_bytes > a->fed) { ALOG("Decode: buffer empty at cur %d", a->cur); psp_ret(ERROR_BUFFER_IS_EMPTY); return; }

    static int16_t pcm[2048 * 2];
    if (a->voice) a->vcalls++;
    /* One frame per call, as the firmware does it: from the current sample to the end of its frame
     * (or of the song), so the calls after the start and after a loop return fewer samples. The loop
     * is taken once the frame holding its end has played out. */
    const int32_t fs = (int32_t)a->frame_samples, mask = fs - 1;
    for (; a->preroll > 0; a->preroll--) {       /* prime the decoder's overlap, output dropped */
        const int32_t f = a->cur / fs - a->preroll;
        if (f >= 0) pes11_at3_decode(a->dec, a->file + a->data_off + (uint32_t)f * a->frame_bytes,
                                    (int)a->frame_bytes, pcm, 2048);
    }
    const int32_t last = a->first + a->end_sample - 1;
    const int32_t skip = a->cur & mask, over = (a->cur | mask) > last ? (a->cur | mask) - last : 0;
    const uint32_t n = (uint32_t)(fs - skip - over);
    int got = pes11_at3_decode(a->dec, a->file + frame_offset(a), (int)a->frame_bytes, pcm, 2048);
    if (got <= 0) got = 0;
    if (got < fs) memset(pcm + got * 2, 0, (size_t)(fs - got) * 4);     /* silence */
    int16_t *const chunk = pcm + skip * 2;
    if (psp_mem_write_block(out, chunk, n * 4) != 0)
        for (uint32_t i = 0; i < n * 2; i++) psp_write16(out + i * 2, (uint16_t)chunk[i]);

    const int finished = a->cur + (int32_t)n > last && a->loop_num == 0;
    if (a->voice) a->vdec += n;
    a->cur += (int32_t)n;
    if (a->loop_end >= 0 && a->loop_num != 0 && a->cur > a->loop_end) {
        a->cur = a->loop_start;
        a->preroll = (a->loop_start & mask) < decoder_delay(a) ? 2 : 1;
        if (a->loop_num > 0) a->loop_num--;
    }
    if (a->voice && finished && !a->vfin) { a->vfin = 1; voice_log(a, "fin"); }
    psp_write32(samples_ptr, n);
    psp_write32(finish_ptr, (uint32_t)finished);
    psp_write32(remain_ptr, (uint32_t)remain_frames(a));
    psp_ret(0);
}

/* Samples the next DecodeData will return. */
static void hle_GetNextSample(void) {
    atrac *a = id_arg();
    if (!a) { psp_ret(ERROR_BAD_ATRACID); return; }
    uint32_t n = 0;
    if (a->cur < a->first + a->end_sample) {
        const int32_t fs = (int32_t)a->frame_samples, mask = fs - 1, last = a->first + a->end_sample - 1;
        const int32_t skip = a->cur & mask, over = (a->cur | mask) > last ? (a->cur | mask) - last : 0;
        n = (uint32_t)(fs - skip - over);
    }
    psp_write32(psp_arg(1), n);
    psp_ret(0);
}

/* (id, int *end, int *loopStart, int *loopEnd), in samples of the song. */
static void hle_GetSoundSample(void) {
    atrac *a = id_arg();
    if (!a) { psp_ret(ERROR_BAD_ATRACID); return; }
    psp_write32(psp_arg(1), (uint32_t)(a->end_sample - 1));
    psp_write32(psp_arg(2), (uint32_t)(a->loop_end >= 0 ? a->loop_start - a->first : -1));
    psp_write32(psp_arg(3), (uint32_t)(a->loop_end >= 0 ? a->loop_end - a->first : -1));
    psp_ret(0);
}

static void hle_GetBitrate(void) {
    atrac *a = id_arg();
    if (!a) { psp_ret(ERROR_BAD_ATRACID); return; }
    psp_write32(psp_arg(1), (a->frame_bytes * 352800u / 1000u) >> (a->plus ? 11 : 10));
    psp_ret(0);
}

static void hle_GetChannel(void) {
    atrac *a = id_arg();
    if (!a) { psp_ret(ERROR_BAD_ATRACID); return; }
    psp_write32(psp_arg(1), (uint32_t)a->channels);
    psp_ret(0);
}

static void hle_GetLoopStatus(void) {
    atrac *a = id_arg();
    if (!a) { psp_ret(ERROR_BAD_ATRACID); return; }
    psp_write32(psp_arg(1), (uint32_t)a->loop_num);
    psp_write32(psp_arg(2), a->loop_end >= 0);
    psp_ret(0);
}

/* (id, sample, info): where the game must put more data before ResetPlayPosition. The stream is
 * kept host-side, so it only ever continues from what has already been fed. */
static void hle_GetBufferInfoForResetting(void) {
    atrac *a = id_arg();
    if (!a) { psp_ret(ERROR_BAD_ATRACID); return; }
    const uint32_t info = psp_arg(2), left = a->file_size - a->fed;
    const uint32_t at = a->data_off + ((uint32_t)a->first + psp_arg(1)) / a->frame_samples * a->frame_bytes + a->frame_bytes;
    const uint32_t writable = left < a->buf_size ? left : a->buf_size;
    const uint32_t need = at > a->fed ? at - a->fed : 0;
    psp_write32(info, a->buf);
    psp_write32(info + 4, writable);
    psp_write32(info + 8, need < writable ? need : writable);
    psp_write32(info + 12, a->fed);
    for (int i = 16; i < 32; i += 4) psp_write32(info + (uint32_t)i, 0);
    psp_ret(0);
}

/* (id, sample, bytesWrittenFirst, bytesWrittenSecond) */
static void hle_ResetPlayPosition(void) {
    atrac *a = id_arg();
    if (!a) { psp_ret(ERROR_BAD_ATRACID); return; }
    uint32_t n = psp_arg(2);
    if (n > a->file_size - a->fed) n = a->file_size - a->fed;
    if (n > a->buf_size) n = a->buf_size;
    guest_read(a->file + a->fed, a->buf, n);
    a->fed += n;
    a->cur = a->first + (int32_t)psp_arg(1);
    a->preroll = a->cur / (int32_t)a->frame_samples;
    if (a->preroll > 2) a->preroll = 2;
    if (a->voice) { a->vfin = 0; voice_log(a, "reset"); }
    psp_ret(0);
}

static void hle_GetInternalErrorInfo(void) {
    if (!id_arg()) { psp_ret(ERROR_BAD_ATRACID); return; }
    psp_write32(psp_arg(1), 0);
    psp_ret(0);
}

void pes11_atrac_init(void) {
    psp_hle_register(0x36FAABFB, "sceAtrac3plus", "sceAtracGetNextSample", hle_GetNextSample);
    psp_hle_register(0xA2BBA8BE, "sceAtrac3plus", "sceAtracGetSoundSample", hle_GetSoundSample);
    psp_hle_register(0xA554A158, "sceAtrac3plus", "sceAtracGetBitrate", hle_GetBitrate);
    psp_hle_register(0x31668BAA, "sceAtrac3plus", "sceAtracGetChannel", hle_GetChannel);
    psp_hle_register(0xFAA4F89B, "sceAtrac3plus", "sceAtracGetLoopStatus", hle_GetLoopStatus);
    psp_hle_register(0x2DD3E298, "sceAtrac3plus", "sceAtracGetBufferInfoForResetting", hle_GetBufferInfoForResetting);
    psp_hle_register(0x644E5607, "sceAtrac3plus", "sceAtracResetPlayPosition", hle_ResetPlayPosition);
    psp_hle_register(0x7A20E7AF, "sceAtrac3plus", "sceAtracSetDataAndGetID", hle_SetDataAndGetID);
    psp_hle_register(0x61EB33F5, "sceAtrac3plus", "sceAtracReleaseAtracID", hle_ReleaseAtracID);
    psp_hle_register(0x83E85EA0, "sceAtrac3plus", "sceAtracGetSecondBufferInfo", hle_GetSecondBufferInfo);
    psp_hle_register(0x83BF7AFD, "sceAtrac3plus", "sceAtracSetSecondBuffer", hle_SetSecondBuffer);
    psp_hle_register(0x868120B5, "sceAtrac3plus", "sceAtracSetLoopNum", hle_SetLoopNum);
    psp_hle_register(0x9AE849A7, "sceAtrac3plus", "sceAtracGetRemainFrame", hle_GetRemainFrame);
    psp_hle_register(0x5D268707, "sceAtrac3plus", "sceAtracGetStreamDataInfo", hle_GetStreamDataInfo);
    psp_hle_register(0x7DB31251, "sceAtrac3plus", "sceAtracAddStreamData", hle_AddStreamData);
    psp_hle_register(0x6A8C3CD5, "sceAtrac3plus", "sceAtracDecodeData", hle_DecodeData);
    psp_hle_register(0xE88F759B, "sceAtrac3plus", "sceAtracGetInternalErrorInfo", hle_GetInternalErrorInfo);
}

