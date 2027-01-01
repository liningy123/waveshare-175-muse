/* Local TTS for voice-note replies (Waveshare 1.75). See header.
 *
 * LingTTS 0.5.0 community SDK: prebuilt engine (liblingtts.a), Mandarin
 * female-A model + frontend dictionary in their own data partitions
 * (lingtts_model / lingtts_fe), mmap'd only while speaking and read
 * straight from flash (zero PSRAM for resources). v30 embedded the
 * 2.38 MB model in the app image instead; on ESP32-S3 the flash-mapped
 * rodata window consumes PSRAM heap capacity byte for byte, so boot
 * free PSRAM fell from ~1.25 MB to ~11 KB and LVGL aborted on swipes.
 *
 * v34 memory layout (WorkBuddy's v33 field report: free PSRAM at reply
 * time is only ~296 KB with the chat session up, so v33's 448 KB guard
 * skipped every reply). The engine's PSRAM mode allocates the full
 * frontend arena (126,632 B, read out of liblingtts.a:
 * lingtts_fe_arena_size()) plus a full synthesizer arena (~127 KB),
 * ~254 KB before any PCM buffering. Its INTERNAL mode instead splits
 * the frontend (lingtts_fe_arena_size_split() = 21,976 B resident)
 * and time-shares one workspace between frontend and synthesizer
 * (lingtts_fe_shared_size() = 104,656 B; synthesizer shared use is
 * the larger side, INTERNAL total ~149 KB per the SDK header). v34
 * uses that split/shared layout through the low-level API, but puts
 * the arenas in PSRAM: fe split 22 KB + shared 136 KB + synthesizer
 * resident 16 KB = ~174 KB, plus a 3 s PCM ring (96 KB, 1.5 s when
 * memory is tight). Whole demand ~270 KB (222 KB tight), inside the
 * ~296 KB the session leaves, with the MP3 buffer's 128 KB also
 * returned (muse_chat_session.cpp does not allocate it in this
 * build). Arenas exist only for one reply, then everything is freed
 * and the partitions unmapped, so swipe/call memory is untouched.
 *
 * Synthesis runs on its own task filling the ring; a feeder task
 * pumps ring -> the chat session's 1 s reply stream buffer, starting
 * once 0.75 s is buffered (or synthesis finished, for short replies).
 * v32 wrote straight into the 1 s buffer and stuttered on long
 * replies; synthesis runs at RTF ~0.42, faster than playback, so
 * after the head start the ring only grows. The whole reply goes to
 * lingtts_fe_synth() in one call, as in v32 (the frontend splits
 * sentences itself); v33's outer sentence splitting is gone.
 */
#include "muse_lingtts175.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "sdkconfig.h"
#if CONFIG_MUSE_BAMBU175
#include "muse_ui.h"   /* 1.16: pre-TTS foreground release request */
#endif
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lingtts.h"
#include "muse_text.h"   /* 1.20: muse_text_strip_system (red line) */
#include "lingtts_frontend.h"

static const char *TAG = "muse_lingtts175";

/* liblingtts.a was built against newlib, whose ctype macros read the
 * _ctype_ table ((_ctype_ + 1)[c], flags _U=1 _L=2 _N=4 _S=8 _P=16 _C=32
 * _X=64 _B=128, entry 0 is EOF). ESP-IDF v6 defaults to picolibc, which
 * does not provide the symbol, so supply the table here. */
const char _ctype_[257] = {
    0,32,32,32,32,32,32,32,32,32,40,40,40,40,40,32,
    32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,
    32,136,16,16,16,16,16,16,16,16,16,16,16,16,16,16,
    16,68,68,68,68,68,68,68,68,68,68,16,16,16,16,16,
    16,16,65,65,65,65,65,65,1,1,1,1,1,1,1,1,
    1,1,1,1,1,1,1,1,1,1,1,1,16,16,16,16,
    16,16,66,66,66,66,66,66,2,2,2,2,2,2,2,2,
    2,2,2,2,2,2,2,2,2,2,2,2,16,16,16,16,
    32,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,
};

#define SPEAK_MAX_BYTES 1200   /* ~400 Chinese chars, about a minute of speech */
#define MAX_TOKENS 64          /* as v32/v33: bounded segment workspace */
/* Shared workspace: max(frontend shared 104,656 B, synthesizer
 * shared). The SDK puts INTERNAL total at ~149 KB including the
 * 21,976 B frontend resident and the synthesizer resident, which
 * bounds synthesizer shared use to ~122 KB; 136 KB covers it with
 * margin. lingtts_init() returns LINGTTS_ERR_ARENA if this is ever
 * short, and the stats log below records the real shared_used. */
#define SHARED_BYTES (136 * 1024)
/* Synthesizer resident arena (everything not in shared). The engine
 * probes with a 5,288 B temporary to size this; 16 KB is ample and
 * ERR_ARENA would say otherwise. */
#define TTS_ARENA_BYTES (16 * 1024)
/* PCM ring: 3 s normally, 1.5 s when free PSRAM is tight.
 * v35: feeding used to start at 0.75 s buffered; every v34 playback
 * then logged exactly one opening underrun. The frontend emits the
 * first segment, pauses to process the next, and 0.75 s (ring) + up
 * to 1 s (reply stream) was not always enough to cover that gap --
 * and the feeder queued its refill silence behind the buffered
 * audio, so the pause was audible even when audio remained. Now:
 * start at 1.5 s buffered (1.0 s on the small ring; synthesis runs
 * at RTF ~0.42, so the extra head start costs ~0.3 s of first-sound
 * delay), and a dry ring only inserts silence once the reply stream
 * itself is nearly empty. */
#define RING_BYTES (16000 * 2 * 3)
#define RING_SMALL_BYTES (16000 * 2 * 3 / 2)
#define PREBUFFER_BYTES (16000 * 2 * 3 / 2)        /* 1.5 s, full ring */
#define PREBUFFER_SMALL_BYTES (16000 * 2)          /* 1.0 s, small ring */
#define REFILL_BYTES (16000 * 2 * 3 / 4)           /* resume at 0.75 s */
/* 1.06: long replies occasionally stuttered (ning, 1.05 hardware
 * test: everything else fine). Synthesis averages RTF ~0.42, but
 * the frontend pauses between sentences/segments and the worker
 * shares core 1 with the UI at the same priority, so a long reply
 * can still drain the 3 s ring + 1 s reply stream during a slow
 * stretch; the feeder then inserts silence until 0.75 s refills,
 * which is the audible gap. Long text (> ~120 Chinese chars,
 * roughly 25 s+ of speech) therefore gets a 6 s ring and a 3 s
 * prebuffer head start when PSRAM allows (tiered fallback to the
 * old 3 s / 1.5 s rings, so tight memory behaves exactly as
 * 1.05), and resumes after a dry ring at 0.5 s instead of
 * 0.75 s so any remaining gap is shorter. Short replies keep
 * the 1.05 sizes and first-sound delay unchanged. Cost: ~96 KB
 * more PSRAM held only while a long reply speaks, and ~0.6 s
 * extra first-sound delay on long replies (3 s of audio at
 * RTF 0.42 synthesizes in ~1.3 s vs ~0.6 s for 1.5 s). */
#define LONG_TEXT_BYTES 360
#define RING_LONG_BYTES (16000 * 2 * 6)
#define PREBUFFER_LONG_BYTES (16000 * 2 * 3)       /* 3.0 s, long ring */
#define REFILL_LONG_BYTES (16000 * 2 / 2)          /* resume at 0.5 s */
#define OUT_LOW_BYTES (16000 * 2 / 4)              /* reply stream < 0.25 s */
/* Headroom left for LVGL caption drawing and the session while
 * speaking; below this the reply is captions only (and the screen
 * says so, muse_chat_session.cpp). */
#define MARGIN_BYTES (32 * 1024)

static SemaphoreHandle_t s_lock;     /* stop() vs teardown */
static TaskHandle_t s_task;          /* synthesis */
static TaskHandle_t s_feed_task;     /* ring -> reply stream */
static char *s_text;
static StreamBufferHandle_t s_out;   /* chat session reply stream (1 s) */
static StreamBufferHandle_t s_ring;  /* synth -> feeder PCM ring */
static size_t s_ring_bytes;
static atomic_bool s_busy;
static atomic_bool s_done = true;
static atomic_bool s_failed;
static atomic_bool s_stop;
static atomic_bool s_synth_done;
static atomic_uint s_frames;         /* real frames fed to s_out */
static atomic_uint s_synth_frames;
static atomic_uint s_underruns;
static atomic_uint s_min_level;      /* lowest ring level after start, bytes */
/* 1.08 duty-cycle yield stats (worker task only, reset per reply). */
static int64_t s_pcm_last_us;
static unsigned s_pcm_max_gap_ms;
static unsigned s_pcm_max_n;
static unsigned s_yields;

/* One reply's engine: arenas + partition mmaps, all freed after. */
typedef struct {
    void *fe_arena;
    void *tts_arena;
    void *shared;
    const void *model;
    const void *fe_blob;
    esp_partition_mmap_handle_t model_map;
    esp_partition_mmap_handle_t fe_map;
    lingtts_t *tts;
    lingtts_fe_t *fe;
} engine_t;

static engine_t s_engine;   /* valid only while speaking, under s_lock */

/* Mmap one LingTTS data partition and read its declared size from
 * the header (model "LTTS", size u32 at +12; frontend "LTFE", size
 * u32 at +8 -- the same fields the engine's own loader checks), so
 * init gets the file size, not the partition size. */
static bool map_partition(const char *name, const char *magic,
                          size_t size_off, const void **ptr, size_t *size,
                          esp_partition_mmap_handle_t *handle)
{
    const esp_partition_t *part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, name);
    if (!part) {
        ESP_LOGE(TAG, "partition %s missing (six-file flash?)", name);
        return false;
    }
    if (esp_partition_mmap(part, 0, part->size, ESP_PARTITION_MMAP_DATA,
                           ptr, handle) != ESP_OK) {
        ESP_LOGE(TAG, "mmap %s failed", name);
        return false;
    }
    uint32_t declared;
    memcpy(&declared, (const uint8_t *)*ptr + size_off, sizeof(declared));
    if (memcmp(*ptr, magic, 4) || !declared || declared > part->size) {
        ESP_LOGE(TAG, "%s: bad header (magic/size %u, partition %u)",
                 name, (unsigned)declared, (unsigned)part->size);
        esp_partition_munmap(*handle);
        *ptr = NULL;
        return false;
    }
    *size = declared;
    return true;
}

static void engine_teardown(engine_t *e)
{
    /* No destroy call in the low-level API: the objects live inside
     * their arenas, so freeing the arenas ends them. */
    heap_caps_free(e->fe_arena);
    heap_caps_free(e->tts_arena);
    heap_caps_free(e->shared);
    if (e->model) esp_partition_munmap(e->model_map);
    if (e->fe_blob) esp_partition_munmap(e->fe_map);
    memset(e, 0, sizeof(*e));
}

/* Allocate arenas + ring sized to the free PSRAM actually available
 * with the session up, instead of v33's fixed 448 KB guard that the
 * session made unreachable. False: captions only.
 * 1.20: admission also looks at the largest contiguous block, not
 * just the free total -- fragmentation left free looking ample
 * while the 136 KB shared arena (one contiguous allocation) had
 * nowhere to go. The ring tier must likewise leave a contiguous
 * block for itself next to shared; the small ring is still tried
 * on the free total alone, since it may fit a different block
 * than shared took. */
static bool engine_create(size_t *ring_bytes, bool long_text)
{
    size_t fe_bytes = lingtts_fe_arena_size_split();
    size_t need = fe_bytes + SHARED_BYTES + TTS_ARENA_BYTES;
    size_t free_psram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    if (largest < SHARED_BYTES) {
        ESP_LOGW(TAG, "skip TTS: largest PSRAM block %u < shared %u (free %u), captions only",
                 (unsigned)largest, (unsigned)SHARED_BYTES,
                 (unsigned)free_psram);
        return false;
    }
    if (long_text &&
        free_psram >= need + RING_LONG_BYTES + MARGIN_BYTES &&
        largest >= SHARED_BYTES + RING_LONG_BYTES) {
        *ring_bytes = RING_LONG_BYTES;
    } else if (free_psram >= need + RING_BYTES + MARGIN_BYTES &&
               largest >= SHARED_BYTES + RING_BYTES) {
        *ring_bytes = RING_BYTES;
    } else if (free_psram >= need + RING_SMALL_BYTES + MARGIN_BYTES) {
        *ring_bytes = RING_SMALL_BYTES;
    } else {
        ESP_LOGW(TAG, "skip TTS: free PSRAM %u (largest %u) < need %u + ring %u + margin %u, captions only",
                 (unsigned)free_psram, (unsigned)largest, (unsigned)need,
                 (unsigned)RING_SMALL_BYTES, (unsigned)MARGIN_BYTES);
        return false;
    }
    engine_t *e = &s_engine;
    memset(e, 0, sizeof(*e));
    const uint32_t caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    /* 1.20: largest first, so the small arenas cannot carve the
     * one block shared needs down below 136 KB. */
    e->shared = heap_caps_aligned_alloc(16, SHARED_BYTES, caps);
    e->fe_arena = heap_caps_aligned_alloc(16, fe_bytes, caps);
    e->tts_arena = heap_caps_aligned_alloc(16, TTS_ARENA_BYTES, caps);
    size_t model_size = 0, fe_size = 0;
    bool ok = e->fe_arena && e->tts_arena && e->shared &&
              map_partition("lingtts_model", "LTTS", 12, &e->model,
                            &model_size, &e->model_map) &&
              map_partition("lingtts_fe", "LTFE", 8, &e->fe_blob,
                            &fe_size, &e->fe_map);
    if (!ok) {
        ESP_LOGE(TAG, "arena/mmap failed: free PSRAM %u (largest %u)",
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
        engine_teardown(e);
        return false;
    }
    lingtts_cfg_t cfg;
    lingtts_default_cfg(&cfg);
    cfg.max_tokens = MAX_TOKENS;
    cfg.shared = e->shared;
    cfg.shared_size = SHARED_BYTES;
    int r = lingtts_init(&e->tts, e->model, model_size, e->tts_arena,
                         TTS_ARENA_BYTES, &cfg);
    if (r == LINGTTS_OK) {
        r = lingtts_fe_init_shared(&e->fe, e->fe_blob, fe_size,
                                   e->fe_arena, fe_bytes, e->shared,
                                   SHARED_BYTES);
    }
    if (r != LINGTTS_OK) {
        ESP_LOGE(TAG, "engine init failed: %d (arena/shared short?)", r);
        engine_teardown(e);
        return false;
    }
    ESP_LOGI(TAG, "LingTTS ready: fe %u + tts %u + shared %u, ring %u, free PSRAM %u (largest %u) -> %u",
             (unsigned)fe_bytes, (unsigned)TTS_ARENA_BYTES,
             (unsigned)SHARED_BYTES, (unsigned)*ring_bytes,
             (unsigned)free_psram, (unsigned)largest,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    return true;
}

static void engine_destroy(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_engine.tts) {
        lingtts_stats_t st;
        lingtts_get_stats(s_engine.tts, &st);
        ESP_LOGI(TAG, "LingTTS stats: arena_used %u, shared_used %u, scratch %u",
                 (unsigned)st.arena_used, (unsigned)st.shared_used,
                 (unsigned)st.scratch_bytes);
    }
    engine_teardown(&s_engine);
    xSemaphoreGive(s_lock);
    ESP_LOGI(TAG, "LingTTS released, free PSRAM %u",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}

/* Synthesis callback: PCM into the ring, backpressure when full.
 * Returning non-zero stops synthesis (tap/barge-in). */
static int on_pcm(const int16_t *pcm, size_t n, void *user)
{
    (void)user;
    /* 1.08: worker prio 6 (1.07, fixes long-sentence stutter) starved
     * LVGL prio 5 on core 1 for whole synthesis bursts -- the avatar
     * froze in segments then jumped. Average RTF is ~0.42, so while
     * the ring holds >= 1 s of audio, hand the UI ~3 ms every ~13 ms
     * (about 23% of core 1; effective RTF ~0.55, still ~2x margin).
     * Ring low: never yield, synthesis runs flat out -- the
     * long-sentence defence stays. Stats land in speak done so
     * hardware can show whether on_pcm granularity covers the
     * frontend pauses (max gap). */
    {
        int64_t now_us = esp_timer_get_time();
        if (s_pcm_last_us > 0) {
            unsigned gap_ms = (unsigned)((now_us - s_pcm_last_us) / 1000);
            if (gap_ms > s_pcm_max_gap_ms) s_pcm_max_gap_ms = gap_ms;
        }
        if ((unsigned)n > s_pcm_max_n) s_pcm_max_n = (unsigned)n;
        static int64_t s_last_yield_us;
        if (s_ring && xStreamBufferBytesAvailable(s_ring) >= 16000 * 2 &&
            now_us - s_last_yield_us >= 10000 &&
            !atomic_load(&s_stop)) {
            s_last_yield_us = now_us;
            s_yields++;
            vTaskDelay(pdMS_TO_TICKS(3));
        }
        s_pcm_last_us = esp_timer_get_time();
    }
    size_t bytes = n * sizeof(int16_t);
    const uint8_t *p = (const uint8_t *)pcm;
    while (bytes > 0) {
        if (atomic_load(&s_stop)) {
            return 1;
        }
        size_t sent = xStreamBufferSend(s_ring, p, bytes, pdMS_TO_TICKS(100));
        p += sent;
        bytes -= sent;
        atomic_fetch_add(&s_synth_frames, (unsigned)(sent / sizeof(int16_t)));
    }
    return atomic_load(&s_stop) ? 1 : 0;
}

/* Light markdown strip so the voice does not read markup aloud. */
static char *clean_text(const char *text)
{
    size_t len = strlen(text);
    if (len > SPEAK_MAX_BYTES) {
        len = SPEAK_MAX_BYTES;
        while (len > 0 && (text[len] & 0xC0) == 0x80) {
            len--;   /* do not split a UTF-8 sequence */
        }
    }
    char *out = heap_caps_malloc(len + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!out) {
        out = malloc(len + 1);
    }
    if (!out) {
        return NULL;
    }
    size_t o = 0;
    for (size_t i = 0; i < len; i++) {
        char c = text[i];
        if (c == '*' || c == '#' || c == '`' || c == '>') {
            continue;
        }
        out[o++] = c;
    }
    out[o] = '\0';
    /* 1.20 red line, second filter at the speech entrance itself:
     * whatever path the text took to get here, system English
     * segments are cut before synthesis; normal English stays. */
    muse_text_strip_system(out);
    return out;
}

static void worker(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        atomic_store(&s_done, false);
        atomic_store(&s_failed, false);
        atomic_store(&s_stop, false);
        atomic_store(&s_synth_done, false);
        atomic_store(&s_frames, 0);
        atomic_store(&s_synth_frames, 0);
        atomic_store(&s_underruns, 0);
        s_pcm_last_us = 0;
        s_pcm_max_gap_ms = 0;
        s_pcm_max_n = 0;
        s_yields = 0;
        size_t ring_bytes = RING_SMALL_BYTES;
        bool long_text = s_text && strlen(s_text) > LONG_TEXT_BYTES;
#if CONFIG_MUSE_BAMBU175
        /* 1.16 (ning: speech must not be squeezed out by background
         * residents): before allocating arenas, ask the LVGL task
         * to return the weather face's icon buffer / image cache /
         * asset mmap, and wait briefly for it (one 40 ms frame is
         * typical; 300 ms cap, then speak anyway -- engine_create's
         * own guard still decides). This worker must not free LVGL
         * objects itself: LVGL may be mid-draw on core 1. Nothing
         * here touches wake word, voice buffers or the network. */
        ESP_LOGI(TAG, "1.16 pre-TTS: free PSRAM %u largest %u",
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
        if (muse_ui_clock175_release_request()) {
            int waited_ms = 0;
            while (!muse_ui_clock175_release_done() && waited_ms < 800) {
                vTaskDelay(pdMS_TO_TICKS(5));
                waited_ms += 5;
            }
            ESP_LOGI(TAG, "1.16 pre-TTS foreground release %s after %d ms: free PSRAM %u largest %u",
                     muse_ui_clock175_release_done() ? "done" : "TIMED OUT",
                     waited_ms,
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                     (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
        }
#endif
        bool ok = engine_create(&ring_bytes, long_text);
        if (!ok) { /* 1.25: one delayed retry after background release */
            ESP_LOGW(TAG, "1.25 TTS retry after 800ms");
            vTaskDelay(pdMS_TO_TICKS(800));
#if CONFIG_MUSE_BAMBU175
            muse_ui_clock175_release_request();
            vTaskDelay(pdMS_TO_TICKS(200));
#endif
            ok = engine_create(&ring_bytes, long_text);
        }
        if (ok && long_text) {
            ESP_LOGI(TAG, "1.08 long reply (%u bytes): ring %u B, prebuffer %u B, worker prio %u",
                     (unsigned)strlen(s_text), (unsigned)ring_bytes,
                     (unsigned)(ring_bytes >= RING_LONG_BYTES
                                    ? PREBUFFER_LONG_BYTES
                                    : PREBUFFER_BYTES),
                     (unsigned)uxTaskPriorityGet(NULL));
        }
        s_ring_bytes = ring_bytes;
        atomic_store(&s_min_level, (unsigned)ring_bytes);
        s_ring = ok ? xStreamBufferCreateWithCaps(ring_bytes, 1,
                                                  MALLOC_CAP_SPIRAM)
                    : NULL;
        ok = ok && s_ring != NULL;
        if (ok && s_text && s_text[0]) {
            /* One call for the whole reply, as v32: the frontend
             * splits sentences and segments itself, synthesizing
             * segment by segment into the ring. */
            int r = lingtts_fe_synth(s_engine.fe, s_engine.tts,
                                     MAX_TOKENS, s_text, on_pcm, NULL);
            ESP_LOGI(TAG, "synth done: r=%d, %u frames", r,
                     atomic_load(&s_synth_frames));
            ok = r == LINGTTS_OK || r == LINGTTS_STOPPED;
        }
        if (!ok && atomic_load(&s_synth_frames) == 0) {
            atomic_store(&s_failed, true);
        }
        atomic_store(&s_synth_done, true);
        /* Feeder owns s_done: the job ends when playback drained. */
        while (!atomic_load(&s_done) && !atomic_load(&s_stop)) {
            vTaskDelay(pdMS_TO_TICKS(20));
        }
        engine_destroy();   /* arenas + partition mmaps back to the system */
        if (s_ring) {
            vStreamBufferDeleteWithCaps(s_ring);
            s_ring = NULL;
        }
        free(s_text);
        s_text = NULL;
        ESP_LOGI(TAG, "speak done: %u frames, %u underruns, min ring %u B, "
                      "1.08 yields %u pcm-max-gap %u ms pcm-max-n %u",
                 atomic_load(&s_frames), atomic_load(&s_underruns),
                 atomic_load(&s_min_level), s_yields,
                 s_pcm_max_gap_ms, s_pcm_max_n);
        atomic_store(&s_busy, false);
        atomic_store(&s_done, true);
    }
}

/* Pump ring -> reply stream. Waits for the prebuffer head start, then
 * feeds continuously; if the ring still runs dry mid-reply, inserts
 * short silence (counted + logged) instead of word-by-word stutter. */
static void feeder(void *arg)
{
    (void)arg;
    static uint8_t buf[4096];
    static const int16_t silence[320];   /* 20 ms */
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        /* Head start: 1.5 s buffered (1.0 s on the small ring),
         * synthesis done, or stopped. s_ring is created by the
         * synthesis task; wait for it. */
        while (!atomic_load(&s_stop) && !atomic_load(&s_synth_done)) {
            /* s_ring_bytes is set by the synthesis task with the ring. */
            size_t prebuffer = s_ring_bytes >= RING_LONG_BYTES
                                   ? PREBUFFER_LONG_BYTES
                               : s_ring_bytes >= RING_BYTES ? PREBUFFER_BYTES
                                                            : PREBUFFER_SMALL_BYTES;
            if (s_ring && xStreamBufferBytesAvailable(s_ring) >= prebuffer) {
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(10));
        }
        if (!s_ring) {
            atomic_store(&s_done, true);
            continue;
        }
        bool started = false;
        for (;;) {
            if (atomic_load(&s_stop)) break;
            size_t avail = xStreamBufferBytesAvailable(s_ring);
            if (started && avail < atomic_load(&s_min_level)) {
                atomic_store(&s_min_level, (unsigned)avail);
            }
            size_t got = xStreamBufferReceive(s_ring, buf, sizeof(buf),
                                              pdMS_TO_TICKS(50));
            if (got) {
                started = true;
                size_t off = 0;
                while (off < got && !atomic_load(&s_stop)) {
                    size_t sent = xStreamBufferSend(s_out, buf + off,
                                                    got - off,
                                                    pdMS_TO_TICKS(100));
                    off += sent;
                    atomic_fetch_add(&s_frames,
                                     (unsigned)(sent / sizeof(int16_t)));
                }
                continue;
            }
            if (atomic_load(&s_synth_done)) break;   /* drained */
            if (started) {
                /* Ring dry mid-reply (the frontend is processing the
                 * next segment). The reply stream still holds up to
                 * 1 s of audio: wait for the ring to refill to
                 * 0.75 s WITHOUT queueing silence behind that audio
                 * (v34 did, making the pause audible). Silence is
                 * inserted only if the reply stream itself runs
                 * nearly empty -- that is a real, counted underrun. */
                bool counted = false;
                size_t refill = s_ring_bytes >= RING_LONG_BYTES
                                    ? REFILL_LONG_BYTES
                                    : REFILL_BYTES;
                while (!atomic_load(&s_stop) &&
                       !atomic_load(&s_synth_done) &&
                       xStreamBufferBytesAvailable(s_ring) < refill) {
                    if (xStreamBufferBytesAvailable(s_out) < OUT_LOW_BYTES) {
                        if (!counted) {
                            counted = true;
                            atomic_fetch_add(&s_underruns, 1);
                            ESP_LOGW(TAG, "TTS underrun %u, refilling",
                                     atomic_load(&s_underruns));
                        }
                        xStreamBufferSend(s_out, silence, sizeof(silence),
                                          pdMS_TO_TICKS(100));
                    } else {
                        vTaskDelay(pdMS_TO_TICKS(10));
                    }
                }
            }
        }
        atomic_store(&s_done, true);
    }
}

/* Create the worker/feeder pair once. Synthesis is CPU-heavy; pinned
 * opposite the chat task (core 0) so network/captions keep their
 * core. Stack 16 KB is the example's main-task size. Feeder is light
 * I/O, priority above synthesis so playback never waits on it.
 * 1.08: worker priority 5 -> 6. 1.06's bigger ring/prebuffer did
 * not change ning's long-reply stutter at all, which points at
 * scheduling, not buffer size: the worker shared core 1 at
 * priority 5 with the LVGL/UI task (MUSE_UI_PRIORITY 5), so a UI
 * busy stretch (caption + character + rotation redraws while
 * speaking) time-sliced synthesis until the ring + reply stream
 * drained. Priority 6 puts synthesis above UI but level with the
 * feeder and voice tasks, which mostly block on stream/I2S I/O;
 * when the ring fills, on_pcm blocks and UI gets the core back,
 * so this only wins CPU while actually synthesizing. The task
 * sleeps on its notification when idle, so nothing else changes.
 * v58 moved both stacks to PSRAM (v57: worker create failed x3,
 * internal largest block 8K at first speak) and v59 added boot
 * prestart. v59 hardware test proved that fatal for the worker:
 * every reply engine_create()s via esp_partition_mmap(), mmap
 * freezes the cache, and ESP-IDF asserts the calling task's stack
 * is in internal RAM (PSRAM is unreachable while cache is frozen)
 * -- 3/3 first-speak panics, SP in 0x3c52xxxx. v60 (plan A):
 * worker stack back in internal RAM, claimed by the v59 prestart
 * before Wi-Fi/BLE fragment the internal heap (the original
 * WorkBuddy intent); the feeder never touches flash, so its 4 KB
 * stack stays in PSRAM and internal RAM keeps the change.
 * Only the tasks are created early -- arenas/ring stay lazy per
 * reply, so no ~180 KB of PSRAM is held from boot. A partial
 * creation is rolled back so a later retry starts clean. */
static bool ensure_tasks(void)
{
    if (!s_lock) {
        s_lock = xSemaphoreCreateMutex();
        if (!s_lock) {
            return false;
        }
    }
    if (s_task && s_feed_task) {
        return true;
    }
    if (!s_task &&
        xTaskCreatePinnedToCoreWithCaps(worker, "lingtts175", 16384, NULL, 6,
                                &s_task, 1, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) != pdPASS) {
        ESP_LOGE(TAG, "worker task create failed");
        return false;
    }
    if (!s_feed_task &&
        xTaskCreatePinnedToCoreWithCaps(feeder, "lingtts_feed", 4096, NULL, 6,
                                &s_feed_task, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        ESP_LOGE(TAG, "feeder task create failed");
        vTaskDelete(s_task);   /* roll back: retry must start clean */
        s_task = NULL;
        return false;
    }
    return true;
}

/* v59/v60: boot-time prestart (muse_app_run, after voice, before
 * muse_hatch_start/Wi-Fi/BLE). The tasks sleep on their notifications
 * and cost no CPU; failure only logs -- first speak retries lazily
 * through the same ensure_tasks path. */
void muse_lingtts175_prestart(void)
{
    if (ensure_tasks()) {
        ESP_LOGI(TAG, "1.08 TTS tasks prestarted (worker internal stack, feeder psram stack)");
    } else {
        ESP_LOGW(TAG, "1.08 TTS prestart failed; will retry at first speak");
    }
}

bool muse_lingtts175_speak(const char *text, StreamBufferHandle_t out)
{
    if (!text || !text[0] || !out || atomic_load(&s_busy)) {
        return false;
    }
    if (!ensure_tasks()) {   /* lazy fallback if prestart failed */
        return false;
    }
    char *copy = clean_text(text);
    if (!copy || !copy[0]) {
        free(copy);
        return false;
    }
    s_text = copy;
    s_out = out;
    s_ring = NULL;
    atomic_store(&s_synth_done, false);
    atomic_store(&s_stop, false);
    atomic_store(&s_done, false);
    atomic_store(&s_busy, true);
    xTaskNotifyGive(s_task);
    xTaskNotifyGive(s_feed_task);
    return true;
}

uint32_t muse_lingtts175_frames(void)
{
    return atomic_load(&s_frames);
}

bool muse_lingtts175_done(void)
{
    return atomic_load(&s_done);
}

bool muse_lingtts175_failed(void)
{
    return atomic_load(&s_failed);
}

bool muse_lingtts175_speaking(void)
{
    return atomic_load(&s_busy);
}

void muse_lingtts175_stop(void)
{
    /* on_pcm sees s_stop within 100 ms and returns non-zero, which
     * stops synthesis; the feeder checks it too. No engine call is
     * needed (or safe) from here. */
    atomic_store(&s_stop, true);
}
