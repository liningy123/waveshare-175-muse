/* Local TTS for voice-note replies (Waveshare 1.75): LingTTS 0.5.0
 * community SDK (prebuilt engine, Mandarin female-A model and frontend
 * dictionary in their own data partitions). The cloud reply text is
 * synthesized on-device to 16 kHz mono PCM and written into the chat
 * session's reply stream buffer, so captions and volume follow the
 * existing playback path. v34 uses the split/shared arena layout in
 * PSRAM so it fits beside the live chat session (see the .c file). */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/stream_buffer.h"

#ifdef __cplusplus
extern "C" {
#endif

/* v59/v60: create the worker/feeder tasks at boot (worker stack
 * internal RAM -- it mmaps partitions; feeder PSRAM; both sleeping
 * on notifications; arenas/ring stay lazy per reply). Call after voice
 * start, before Wi-Fi/BLE fragment the internal heap. Failure only
 * logs; speak retries lazily. */
void muse_lingtts175_prestart(void);

/* Queue text for synthesis into out (16 kHz int16 mono). Returns false if a
 * previous job is still running or the worker could not start; the caller
 * then falls back to silent caption pacing. Text is copied. */
bool muse_lingtts175_speak(const char *text, StreamBufferHandle_t out);

/* Frames handed to the stream buffer by the current/last job. */
uint32_t muse_lingtts175_frames(void);

/* True once the current job has finished (spoken, stopped or failed). */
bool muse_lingtts175_done(void);

/* True if the last job failed before producing any audio. */
bool muse_lingtts175_failed(void);

/* Stop synthesis/playback of the current job (tap/barge-in). Safe anytime. */
void muse_lingtts175_stop(void);

/* v33: true while a reply is being synthesized/played (UI throttles the
 * avatar redraw then, like in a live call). */
bool muse_lingtts175_speaking(void);

#ifdef __cplusplus
}
#endif
