/* Survive Royale - OpenSL ES sound effects (see audio.h). */
#include "audio/audio.h"

#if FEATURE_AUDIO

#include <SLES/OpenSLES.h>
#include <SLES/OpenSLES_Android.h>
#include <android/asset_manager.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include "platform/log.h"
#include "soundsfile.h"
#include "world/map.h"

#define Q          12                       /* gains, positions and rates: fixed point */
#define ONE        (1 << Q)
#define RING       64                       /* commands between two callbacks */

typedef struct Voice {
    const int16_t *pcm;
    uint32_t len;                           /* frames */
    uint32_t pos, step;                     /* Q12 */
    int32_t  gl, gr;                        /* Q12 */
} Voice;

typedef struct LoopCh {
    int32_t  want_snd, want_gl, want_gr, want_step;   /* written by the game (atomic) */
    int32_t  snd;                           /* mixer side */
    uint32_t pos;
    int32_t  gl, gr, step;
} LoopCh;

typedef struct Cmd { uint8_t op, snd; int16_t gl, gr; uint16_t step; } Cmd;
enum { OP_PLAY = 1, OP_STOP = 2 };

struct Audio {
    int              ready, playing;
    SLObjectItf      engine_obj, mix_obj, player_obj;
    SLEngineItf      engine;
    SLPlayItf        play;
    SLAndroidSimpleBufferQueueItf bq;
    AAsset          *asset;
    const int16_t   *pcm;
    uint32_t         first[SND_COUNT], frames[SND_COUNT];
    int16_t          out[2][AUDIO_FRAMES * 2];
    int              cur;
    Cmd              ring[RING];
    uint32_t         head, tail;            /* producer: head; consumer: tail */
    Voice            v[AUDIO_VOICES];
    LoopCh           loop[AUDIO_LOOPS];
    int32_t          master;                /* Q12, atomic */
    /* stats (mixer writes, game reads + resets) */
    int64_t          mix_ns, mix_max_ns;
    uint32_t         mixed_frames, callbacks, plays, dropped;
    int32_t          voices_max;
};

static Audio s_audio;                       /* reset by audio_init */

static int64_t thread_cpu_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return (int64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}

static int32_t q12(float x)
{
    if (x < 0.0f) x = 0.0f;
    if (x > 4.0f) x = 4.0f;
    return (int32_t)(x * (float)ONE + 0.5f);
}

/* ---- the mixer (audio thread) ---------------------------------------------- */

static void take_commands(Audio *a)
{
    const uint32_t h = __atomic_load_n(&a->head, __ATOMIC_ACQUIRE);
    uint32_t t = a->tail;
    for (; t != h; ++t) {
        const Cmd *c = &a->ring[t % RING];
        if (c->op == OP_STOP) {
            for (int i = 0; i < AUDIO_VOICES; ++i) a->v[i].pcm = NULL;
            continue;
        }
        int slot = -1;
        int32_t quiet = 0x7FFFFFFF;
        for (int i = 0; i < AUDIO_VOICES; ++i) {
            if (!a->v[i].pcm) { slot = i; break; }
            const int32_t g = a->v[i].gl + a->v[i].gr;               /* steal the quietest */
            if (g < quiet) { quiet = g; slot = i; }
        }
        Voice *v = &a->v[slot];
        v->pcm = a->pcm + a->first[c->snd];
        v->len = a->frames[c->snd];
        v->pos = 0;
        v->step = c->step;
        v->gl = c->gl;
        v->gr = c->gr;
    }
    __atomic_store_n(&a->tail, t, __ATOMIC_RELEASE);
}

static inline int32_t sample(const int16_t *pcm, uint32_t len, uint32_t pos, int wrap)
{
    const uint32_t i = pos >> Q, f = pos & (ONE - 1);
    const int32_t s0 = pcm[i];
    const int32_t s1 = i + 1 < len ? pcm[i + 1] : (wrap ? pcm[0] : 0);
    return s0 + (((s1 - s0) * (int32_t)f) >> Q);
}

static void mix(Audio *a, int16_t *out)
{
    static int32_t acc[AUDIO_FRAMES * 2];  /* audio thread only */
    memset(acc, 0, sizeof acc);
    int active = 0;
    for (int k = 0; k < AUDIO_VOICES; ++k) {
        Voice *v = &a->v[k];
        if (!v->pcm) continue;
        ++active;
        /* frames left before pos passes the last sample pair: no bounds test in the loop */
        const uint32_t last = (v->len - 1) << Q, step = v->step;
        uint32_t pos = v->pos;
        if (pos >= last) { v->pcm = NULL; continue; }
        uint32_t n = (last - pos + step - 1) / step;
        int done = 0;
        if (n >= AUDIO_FRAMES) n = AUDIO_FRAMES; else done = 1;
        const int16_t *pcm = v->pcm;
        const int32_t gl = v->gl, gr = v->gr;
        int32_t *o = acc;
        if (step == ONE) {                               /* as baked: no interpolation */
            const int16_t *src = pcm + (pos >> Q);
            for (uint32_t i = 0; i < n; ++i, o += 2) {
                const int32_t x = src[i];
                o[0] += (x * gl) >> Q;
                o[1] += (x * gr) >> Q;
            }
            pos += n << Q;
        } else {
            for (uint32_t i = 0; i < n; ++i, o += 2) {
                const uint32_t j = pos >> Q;
                const int32_t s0 = pcm[j];
                const int32_t x = s0 + (((pcm[j + 1] - s0) * (int32_t)(pos & (ONE - 1))) >> Q);
                o[0] += (x * gl) >> Q;
                o[1] += (x * gr) >> Q;
                pos += step;
            }
        }
        v->pos = pos;
        if (done) v->pcm = NULL;
    }
    for (int k = 0; k < AUDIO_LOOPS; ++k) {
        LoopCh *l = &a->loop[k];
        const int32_t want = __atomic_load_n(&l->want_snd, __ATOMIC_RELAXED);
        int32_t tl = __atomic_load_n(&l->want_gl, __ATOMIC_RELAXED), tr = __atomic_load_n(&l->want_gr, __ATOMIC_RELAXED);
        const int32_t ts = __atomic_load_n(&l->want_step, __ATOMIC_RELAXED);
        if (want != l->snd) {               /* a different sound: fade out, then switch */
            tl = tr = 0;
            if (l->gl == 0 && l->gr == 0) { l->snd = want; l->pos = 0; }
        }
        if (l->snd < 0 || (l->gl == 0 && l->gr == 0 && tl == 0 && tr == 0)) continue;
        ++active;
        const int16_t *pcm = a->pcm + a->first[l->snd];
        const uint32_t len = a->frames[l->snd], end = len << Q;
        /* ramp the gains across the buffer (no zipper noise) */
        const int32_t gl0 = l->gl, gr0 = l->gr;
        int32_t dl = tl - gl0, dr = tr - gr0;
        const int32_t lim = ONE / 8;        /* at most 1/8 of full scale per buffer */
        if (dl > lim) dl = lim; else if (dl < -lim) dl = -lim;
        if (dr > lim) dr = lim; else if (dr < -lim) dr = -lim;
        l->step = ts > 0 ? ts : ONE;
        for (int i = 0; i < AUDIO_FRAMES; ++i) {
            const int32_t s = sample(pcm, len, l->pos, 1);
            const int32_t gl = gl0 + dl * i / AUDIO_FRAMES, gr = gr0 + dr * i / AUDIO_FRAMES;
            acc[2 * i] += (s * gl) >> Q;
            acc[2 * i + 1] += (s * gr) >> Q;
            l->pos += (uint32_t)l->step;
            if (l->pos >= end) l->pos -= end;
        }
        l->gl = gl0 + dl;
        l->gr = gr0 + dr;
    }
    const int32_t m = __atomic_load_n(&a->master, __ATOMIC_RELAXED);
    for (int i = 0; i < AUDIO_FRAMES * 2; ++i) {
        int32_t x = (acc[i] * m) >> Q;
        if (x > 24000) x = 24000 + ((x - 24000) >> 2);      /* soft knee before the hard limit */
        else if (x < -24000) x = -24000 + ((x + 24000) >> 2);
        out[i] = (int16_t)(x > 32767 ? 32767 : (x < -32768 ? -32768 : x));
    }
    if (active > a->voices_max) a->voices_max = active;
}

static void on_buffer(SLAndroidSimpleBufferQueueItf bq, void *ctx)
{
    Audio *a = (Audio *)ctx;
    const int64_t t0 = thread_cpu_ns();
    take_commands(a);
    int16_t *out = a->out[a->cur];
    mix(a, out);
    (*bq)->Enqueue(bq, out, sizeof a->out[0]);
    a->cur ^= 1;
    const int64_t dt = thread_cpu_ns() - t0;
    __atomic_add_fetch(&a->mix_ns, dt, __ATOMIC_RELAXED);
    if (dt > a->mix_max_ns) a->mix_max_ns = dt;
    __atomic_add_fetch(&a->mixed_frames, AUDIO_FRAMES, __ATOMIC_RELAXED);
    __atomic_add_fetch(&a->callbacks, 1, __ATOMIC_RELAXED);
}

/* ---- setup ------------------------------------------------------------------ */

static int load_sounds(Audio *a, AAssetManager *am)
{
    a->asset = AAssetManager_open(am, "sounds.bin", AASSET_MODE_BUFFER);
    if (!a->asset) { LOGW("audio: sounds.bin not found (silent)"); return 0; }
    const uint8_t *d = (const uint8_t *)AAsset_getBuffer(a->asset);
    const uint32_t len = (uint32_t)AAsset_getLength(a->asset);
    const char *err = container_validate(d, len, SOUNDSFILE_MAGIC, SOUNDSFILE_VERSION);
    uint32_t to = 0, tsz = 0, tc = 0, ts = 0, po = 0, psz = 0, pc = 0, ps = 0;
    if (!err && (!container_find_section(d, SNDSEC_TABLE, &to, &tsz, &tc, &ts) || tc != SND_COUNT || ts != SND_REC_BYTES ||
                 !container_find_section(d, SNDSEC_PCM, &po, &psz, &pc, &ps) || ps != 2 || (po & 1u)))
        err = "sections bad";
    for (int i = 0; !err && i < SND_COUNT; ++i) {
        const uint8_t *r = d + to + (uint32_t)i * SND_REC_BYTES;
        memcpy(&a->first[i], r, 4);
        memcpy(&a->frames[i], r + 4, 4);
        if (a->frames[i] < 2 || a->first[i] + a->frames[i] > pc || a->frames[i] > (1u << (31 - Q))) err = "sound out of range";
    }
    if (err) { LOGE("audio: sounds.bin %s (silent)", err); AAsset_close(a->asset); a->asset = NULL; return 0; }
    a->pcm = (const int16_t *)(d + po);
    /* Validating read every page. The file is mapped straight from the APK (stored uncompressed), so its
     * pages are clean copies of the page cache: give them back, and only the sounds that are played map
     * in again (minor faults from the cache, microseconds). Never on a heap copy (it would be zeroed). */
    if (!AAsset_isAllocated(a->asset)) {
        const uintptr_t pg = (uintptr_t)sysconf(_SC_PAGESIZE);
        const uintptr_t b = ((uintptr_t)d + pg - 1) & ~(pg - 1), e = ((uintptr_t)d + len) & ~(pg - 1);
        if (e > b && madvise((void *)b, e - b, MADV_DONTNEED) == 0)
            LOGI("audio: sounds.bin %u KB validated, pages released until played", len / 1024u);
    }
    return 1;
}

#define SL_OK(call, what) do { if ((call) != SL_RESULT_SUCCESS) { LOGE("audio: %s failed", what); audio_shutdown(a); return NULL; } } while (0)

Audio *audio_init(AAssetManager *am)
{
    Audio *a = &s_audio;
    memset(a, 0, sizeof *a);
    a->master = ONE;
    for (int k = 0; k < AUDIO_LOOPS; ++k) { a->loop[k].want_snd = -1; a->loop[k].snd = -1; }
    if (!am || !load_sounds(a, am)) return NULL;

    SL_OK(slCreateEngine(&a->engine_obj, 0, NULL, 0, NULL, NULL), "slCreateEngine");
    SL_OK((*a->engine_obj)->Realize(a->engine_obj, SL_BOOLEAN_FALSE), "engine Realize");
    SL_OK((*a->engine_obj)->GetInterface(a->engine_obj, SL_IID_ENGINE, &a->engine), "SL_IID_ENGINE");
    SL_OK((*a->engine)->CreateOutputMix(a->engine, &a->mix_obj, 0, NULL, NULL), "CreateOutputMix");
    SL_OK((*a->mix_obj)->Realize(a->mix_obj, SL_BOOLEAN_FALSE), "mix Realize");

    SLDataLocator_AndroidSimpleBufferQueue loc_bq = { SL_DATALOCATOR_ANDROIDSIMPLEBUFFERQUEUE, 2 };
    SLDataFormat_PCM fmt = { SL_DATAFORMAT_PCM, 2, SL_SAMPLINGRATE_22_05, SL_PCMSAMPLEFORMAT_FIXED_16,
                             SL_PCMSAMPLEFORMAT_FIXED_16, SL_SPEAKER_FRONT_LEFT | SL_SPEAKER_FRONT_RIGHT,
                             SL_BYTEORDER_LITTLEENDIAN };
    SLDataSource src = { &loc_bq, &fmt };
    SLDataLocator_OutputMix loc_out = { SL_DATALOCATOR_OUTPUTMIX, a->mix_obj };
    SLDataSink snk = { &loc_out, NULL };
    const SLInterfaceID ids[1] = { SL_IID_ANDROIDSIMPLEBUFFERQUEUE };
    const SLboolean req[1] = { SL_BOOLEAN_TRUE };
    SL_OK((*a->engine)->CreateAudioPlayer(a->engine, &a->player_obj, &src, &snk, 1, ids, req), "CreateAudioPlayer");
    SL_OK((*a->player_obj)->Realize(a->player_obj, SL_BOOLEAN_FALSE), "player Realize");
    SL_OK((*a->player_obj)->GetInterface(a->player_obj, SL_IID_PLAY, &a->play), "SL_IID_PLAY");
    SL_OK((*a->player_obj)->GetInterface(a->player_obj, SL_IID_ANDROIDSIMPLEBUFFERQUEUE, &a->bq), "SL_IID_BUFFERQUEUE");
    SL_OK((*a->bq)->RegisterCallback(a->bq, on_buffer, a), "RegisterCallback");
    /* two silent buffers queued; the player waits PAUSED until the game is resumed */
    SL_OK((*a->bq)->Enqueue(a->bq, a->out[0], sizeof a->out[0]), "Enqueue");
    SL_OK((*a->bq)->Enqueue(a->bq, a->out[1], sizeof a->out[1]), "Enqueue");
    SL_OK((*a->play)->SetPlayState(a->play, SL_PLAYSTATE_PAUSED), "SetPlayState");
    a->ready = 1;
    LOGI("audio: OpenSL ES ready, %d sounds, %d Hz stereo, %d-frame buffers x 2, %d voices + %d loops",
         SND_COUNT, SND_RATE, AUDIO_FRAMES, AUDIO_VOICES, AUDIO_LOOPS);
    return a;
}

void audio_shutdown(Audio *a)
{
    if (!a) return;
    if (a->player_obj) (*a->player_obj)->Destroy(a->player_obj);      /* waits for the callback */
    if (a->mix_obj) (*a->mix_obj)->Destroy(a->mix_obj);
    if (a->engine_obj) (*a->engine_obj)->Destroy(a->engine_obj);
    if (a->asset) AAsset_close(a->asset);
    memset(a, 0, sizeof *a);
}

void audio_set_active(Audio *a, int playing)
{
    if (!a || !a->ready || a->playing == playing) return;
    a->playing = playing;
    (*a->play)->SetPlayState(a->play, playing ? SL_PLAYSTATE_PLAYING : SL_PLAYSTATE_PAUSED);
}

void audio_set_master(Audio *a, float volume)
{
    if (a) __atomic_store_n(&a->master, q12(volume), __ATOMIC_RELAXED);
}

static void post(Audio *a, const Cmd *c)
{
    const uint32_t h = a->head, t = __atomic_load_n(&a->tail, __ATOMIC_ACQUIRE);
    if (h - t >= RING) { a->dropped++; return; }
    a->ring[h % RING] = *c;
    __atomic_store_n(&a->head, h + 1, __ATOMIC_RELEASE);
}

void audio_play(Audio *a, int sound, float gl, float gr, float rate)
{
    if (!a || !a->ready || !a->playing || sound < 0 || sound >= SND_COUNT) return;
    if (gl < 0.015f && gr < 0.015f) return;            /* inaudible under the rest: not worth a voice */
    if (rate < 0.25f) rate = 0.25f;
    if (rate > 4.0f) rate = 4.0f;
    const Cmd c = { OP_PLAY, (uint8_t)sound, (int16_t)q12(gl), (int16_t)q12(gr), (uint16_t)q12(rate) };
    post(a, &c);
    a->plays++;
}

void audio_loop(Audio *a, int slot, int sound, float gl, float gr, float rate)
{
    if (!a || !a->ready || slot < 0 || slot >= AUDIO_LOOPS || sound < 0 || sound >= SND_COUNT) return;
    LoopCh *l = &a->loop[slot];
    __atomic_store_n(&l->want_snd, sound, __ATOMIC_RELAXED);
    __atomic_store_n(&l->want_gl, q12(gl), __ATOMIC_RELAXED);
    __atomic_store_n(&l->want_gr, q12(gr), __ATOMIC_RELAXED);
    __atomic_store_n(&l->want_step, q12(rate), __ATOMIC_RELAXED);
}

void audio_stop_all(Audio *a)
{
    if (!a || !a->ready) return;
    const Cmd c = { OP_STOP, 0, 0, 0, 0 };
    post(a, &c);
}

void audio_stats(Audio *a, AudioStats *o)
{
    memset(o, 0, sizeof *o);
    if (!a || !a->ready) return;
    const int64_t ns = __atomic_exchange_n(&a->mix_ns, 0, __ATOMIC_RELAXED);
    const uint32_t fr = __atomic_exchange_n(&a->mixed_frames, 0, __ATOMIC_RELAXED);
    const float per_frame = (float)SND_RATE * 0.017415f;         /* audio frames in one display frame */
    o->mix_ms_per_frame = fr ? (float)ns / 1.0e6f / ((float)fr / per_frame) : 0.0f;
    o->mix_ms_max = (float)a->mix_max_ns / 1.0e6f / ((float)AUDIO_FRAMES / per_frame);
    a->mix_max_ns = 0;
    o->voices_max = a->voices_max;
    a->voices_max = 0;
    o->plays = a->plays;
    o->dropped = a->dropped;
    o->callbacks = a->callbacks;
}

#endif /* FEATURE_AUDIO */
