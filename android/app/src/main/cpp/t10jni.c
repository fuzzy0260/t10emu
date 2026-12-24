/* t10jni - runs a t10session on its own thread: pacing, sound (AAudio), microphone, and the calls from Java (Native.java).
 * The emulator belongs to the thread; Java only queues button events and reads copies of the results. */
#include <aaudio/AAudio.h>
#include <android/log.h>
#include <dlfcn.h>
#include <jni.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>
#include "t10session.h"

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "t10emu", __VA_ARGS__)
#define TPS ((uint64_t)T10_TPS)
#define RING 65536u                                     /* frames, power of two */
#define MICRING 32768u
#define PIXELS (T10S_W * T10S_H)
enum { EV_BUTTON, EV_CYCLE, EV_VOLUME, EV_SELECT, EV_MEDIA };
enum { MEDIA_PLAY, MEDIA_PAUSE, MEDIA_NEXT, MEDIA_PREVIOUS };

typedef struct { int kind, a, b; } event;
static struct {
    pthread_t th; pthread_mutex_t mu; pthread_cond_t cv; int running, quit, visible, asleep;       /* mu guards everything up to 'track' */
    int frozen;                                         /* paused from outside while the player is in a menu: it stands still until it is used again */
    char *fw, *data, *user, *ui; char want[T10FW_NAME]; int32_t tz; int vol, resume; event ev[64]; int nev;
    uint32_t pix[PIXELS]; uint32_t serial; int st, rec, speed, held, lit; uint8_t light[7]; char note[160], now[T10FW_NAME]; int loaded; t10track track;
    t10s *s;                                            /* emulator thread only */
    int16_t ring[RING * 2]; atomic_uint wr, rd; atomic_int playing, broken, dry; uint32_t rate; AAudioStream *out; unsigned prefill;
    int16_t mic[MICRING]; atomic_uint mw, mr; atomic_int mic_ok; AAudioStream *in; uint32_t in_rate; double in_retry;
} G = { .mu = PTHREAD_MUTEX_INITIALIZER, .cv = PTHREAD_COND_INITIALIZER };

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

/* ---- sound out */
static aaudio_data_callback_result_t play(AAudioStream *st, void *ud, void *buf, int32_t n)
{
    int16_t *o = buf; unsigned r = atomic_load(&G.rd), have = atomic_load(&G.wr) - r; int32_t i = 0;
    (void)st; (void)ud;
    if (!atomic_load(&G.playing) && have >= G.prefill) atomic_store(&G.playing, 1);
    if (atomic_load(&G.playing)) for (; i < n && (unsigned)i < have; i++) { o[2 * i] = G.ring[((r + i) & (RING - 1)) * 2]; o[2 * i + 1] = G.ring[((r + i) & (RING - 1)) * 2 + 1]; }
    if (i < n) { if (atomic_exchange(&G.playing, 0)) atomic_fetch_add(&G.dry, 1); memset(o + 2 * i, 0, (size_t)(n - i) * 4); }        /* ran dry: refill before going on */
    atomic_store(&G.rd, r + (unsigned)i);
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}
static void gone(AAudioStream *st, void *ud, aaudio_result_t e) { (void)st; (void)ud; (void)e; atomic_store(&G.broken, 1); }     /* e.g. headphones unplugged */
static void close_out(void) { if (G.out) { AAudioStream_requestStop(G.out); AAudioStream_close(G.out); G.out = 0; } }
/* since Android 9; without them the phone takes the same usage by default */
static void hint(AAudioStreamBuilder *b, const char *fn, int32_t v)
{
    void (*f)(AAudioStreamBuilder *, int32_t); *(void **)&f = dlsym(RTLD_DEFAULT, fn);
    if (f) f(b, v);
}
static void open_out(uint32_t rate)
{
    AAudioStreamBuilder *b; aaudio_result_t r;
    close_out(); atomic_store(&G.rd, atomic_load(&G.wr)); atomic_store(&G.playing, 0); atomic_store(&G.broken, 0); G.rate = rate; G.prefill = rate / 4;         /* 0.25 s: covers the pause while the state is saved */
    if (AAudio_createStreamBuilder(&b)) return;
    AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_I16); AAudioStreamBuilder_setChannelCount(b, 2); AAudioStreamBuilder_setSampleRate(b, (int32_t)rate);
    hint(b, "AAudioStreamBuilder_setUsage", AAUDIO_USAGE_MEDIA); hint(b, "AAudioStreamBuilder_setContentType", AAUDIO_CONTENT_TYPE_MUSIC);
    AAudioStreamBuilder_setPerformanceMode(b, AAUDIO_PERFORMANCE_MODE_POWER_SAVING);
    AAudioStreamBuilder_setDataCallback(b, play, 0); AAudioStreamBuilder_setErrorCallback(b, gone, 0);
    r = AAudioStreamBuilder_openStream(b, &G.out); AAudioStreamBuilder_delete(b);
    if (r) { G.out = 0; LOG("audio output: %s", AAudio_convertResultToText(r)); return; }
    AAudioStream_requestStart(G.out); LOG("audio output %u Hz", rate);
}
static void s_audio(void *ud, const int16_t *p, uint32_t n, uint32_t rate)
{
    unsigned w = atomic_load(&G.wr), i; (void)ud;
    if (rate != G.rate || atomic_load(&G.broken)) open_out(rate);
    if (!G.out) return;
    for (i = 0; i < n && w - atomic_load(&G.rd) < RING; i++, w++) { G.ring[(w & (RING - 1)) * 2] = p[2 * i]; G.ring[(w & (RING - 1)) * 2 + 1] = p[2 * i + 1]; }
    atomic_store(&G.wr, w);
}

/* ---- microphone: opened when the player records, closed soon after */
static aaudio_data_callback_result_t hear(AAudioStream *st, void *ud, void *buf, int32_t n)
{
    const int16_t *p = buf; unsigned w = atomic_load(&G.mw); int32_t i; (void)st; (void)ud;
    for (i = 0; i < n && w - atomic_load(&G.mr) < MICRING; i++, w++) G.mic[w & (MICRING - 1)] = p[i];
    atomic_store(&G.mw, w); return AAUDIO_CALLBACK_RESULT_CONTINUE;
}
static void close_in(void) { if (G.in) { AAudioStream_requestStop(G.in); AAudioStream_close(G.in); G.in = 0; } }
static void s_mic(void *ud, int16_t *p, uint32_t n, uint32_t rate)
{
    unsigned r, i; (void)ud; rate = (rate + 12) / 25 * 25;
    if ((!G.in || rate != G.in_rate) && atomic_load(&G.mic_ok) && now() > G.in_retry) {
        AAudioStreamBuilder *b; close_in(); G.in_rate = rate; G.in_retry = now() + 1; atomic_store(&G.mr, atomic_load(&G.mw));
        if (!AAudio_createStreamBuilder(&b)) {
            AAudioStreamBuilder_setDirection(b, AAUDIO_DIRECTION_INPUT); AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_I16); AAudioStreamBuilder_setChannelCount(b, 1);
            AAudioStreamBuilder_setSampleRate(b, (int32_t)rate); hint(b, "AAudioStreamBuilder_setInputPreset", AAUDIO_INPUT_PRESET_VOICE_RECOGNITION); AAudioStreamBuilder_setDataCallback(b, hear, 0);
            if (AAudioStreamBuilder_openStream(b, &G.in)) G.in = 0; else AAudioStream_requestStart(G.in);
            AAudioStreamBuilder_delete(b);
        }
    }
    r = atomic_load(&G.mr);
    if (atomic_load(&G.mw) - r > MICRING / 2) r = atomic_load(&G.mw) - n;                    /* never far behind */
    for (i = 0; i < n && r != atomic_load(&G.mw); i++, r++) p[2 * i] = p[2 * i + 1] = G.mic[r & (MICRING - 1)];
    atomic_store(&G.mr, r);
}
static void s_log(void *ud, const char *m) { (void)ud; LOG("%s", m); }

/* ---- the emulator thread */
static void publish(int track)
{
    static t10track t; uint32_t ser; uint8_t light[7]; const uint32_t *p = t10s_screen(G.s, &ser); int l = track ? t10s_track(G.s, &t) : 0;
    t10s_lights(G.s, light); pthread_mutex_lock(&G.mu);
    if (G.frozen) ser ^= 0x80000000u;                       /* standing still: a dark display, not a picture that seems to hang */
    if (ser != G.serial) { int i; if (G.frozen) for (i = 0; i < PIXELS; i++) G.pix[i] = 0xFF000000u; else memcpy(G.pix, p, sizeof G.pix); G.serial = ser; }
    G.st = t10s_state(G.s); G.rec = t10s_recording(G.s); G.held = t10s_held(G.s); G.lit = !G.frozen && t10s_lit(G.s); if (G.frozen) memset(light, 0, sizeof light); memcpy(G.light, light, sizeof light); strncpy(G.note, t10s_note(G.s), sizeof G.note - 1); strcpy(G.now, t10s_ui(G.s));
    if (track) { G.loaded = l; G.track = t; if (G.frozen && l) G.track.state = T10_PLAY_PAUSED; }
    pthread_mutex_unlock(&G.mu);
}
static void nap(double s)                               /* until an event or for s seconds; mu held */
{
    struct timespec t; clock_gettime(CLOCK_REALTIME, &t); t.tv_sec += (time_t)s; t.tv_nsec += (long)((s - (time_t)s) * 1e9);
    if (t.tv_nsec >= 1000000000) { t.tv_sec++; t.tv_nsec -= 1000000000; }
    pthread_cond_timedwait(&G.cv, &G.mu, &t);
}
static int sounding(void) { static t10track t; return t10s_track(G.s, &t) && t.state != T10_PLAY_STOPPED && t.state != T10_PLAY_PAUSED; }
static void media(int what)
{
    if (what == MEDIA_NEXT || what == MEDIA_PREVIOUS) { G.frozen = 0; t10s_media(G.s, what == MEDIA_NEXT ? T10_RIGHT : T10_LEFT); }
    else if (what == MEDIA_PLAY) { if (G.frozen) G.frozen = 0; else if (!sounding()) t10s_media(G.s, T10_OK); }
    else if (!G.frozen && sounding() && !t10s_media(G.s, T10_OK)) G.frozen = 1;
}
static void *run(void *arg)
{
    t10sconf c; double w0, saved, next = 0, quiet, mark, t, rep = now(), work = 0; unsigned low = RING; int late = 0; uint64_t v0, vm, v; int i, n, vis, st, busy; event ev[64]; (void)arg;
    setpriority(PRIO_PROCESS, (id_t)gettid(), -16);
    memset(&c, 0, sizeof c); c.sources_dir = G.fw; c.data_dir = G.data; c.user_dir = G.user; c.ui = G.ui; c.seconds_east = G.tz; c.start_volume = G.vol; c.resume = G.resume; c.log = s_log; c.audio = s_audio; c.audio_in = s_mic;
    G.s = t10s_open(&c);
    if (!G.s) { pthread_mutex_lock(&G.mu); G.st = T10S_FAILED; strcpy(G.note, "앱의 저장공간을 쓸 수 없습니다"); pthread_mutex_unlock(&G.mu); return 0; }
    w0 = saved = quiet = mark = now(); v0 = vm = t10s_time(G.s); publish(1);
    for (;;) {
        pthread_mutex_lock(&G.mu);
        n = G.nev; memcpy(ev, G.ev, (size_t)n * sizeof *ev); G.nev = 0; vis = G.visible; i = G.quit;
        pthread_mutex_unlock(&G.mu);
        if (i) break;
        for (i = 0; i < n; i++) {
            if (ev[i].kind == EV_MEDIA) { media(ev[i].a); continue; }
            if (ev[i].kind != EV_VOLUME) G.frozen = 0;
            if (ev[i].kind == EV_CYCLE) t10s_power_cycle(G.s);
            else if (ev[i].kind == EV_VOLUME) t10s_set_start_volume(G.s, ev[i].a);
            else if (ev[i].kind == EV_SELECT) { char w[T10FW_NAME]; pthread_mutex_lock(&G.mu); strcpy(w, G.want); pthread_mutex_unlock(&G.mu); t10s_select(G.s, w); }
            else t10s_button(G.s, ev[i].a, ev[i].b);
        }
        t = now(); st = t10s_state(G.s);
        busy = st == T10S_BOOTING || st == T10S_INSTALLING || t10s_recording(G.s) || (G.loaded && G.track.state != T10_PLAY_STOPPED && G.track.state != T10_PLAY_PAUSED);
        if (vis || busy || n) quiet = t;
        if (((st == T10S_OFF || st == T10S_FAILED) && !t10s_starting(G.s)) || G.frozen || t - quiet > 5) {       /* off, or out of sight and silent: sleep */
            close_out(); G.rate = 0; close_in();
            if (st == T10S_ON) { t10s_save(G.s, 1); LOG("sleeping"); }
            publish(1); pthread_mutex_lock(&G.mu); G.asleep = 1;
            while (!G.quit && !G.nev && !(st == T10S_ON && G.visible && !G.frozen)) nap(60);
            G.asleep = 0; pthread_mutex_unlock(&G.mu);
            w0 = saved = quiet = mark = now(); v0 = vm = t10s_time(G.s); continue;
        }
        v = t10s_time(G.s);
        {   /* the wall clock sets the pace; a little faster or slower keeps the sound buffer half a prefill above empty */
            double fill = G.out && atomic_load(&G.playing) ? (double)(atomic_load(&G.wr) - atomic_load(&G.rd)) / (G.prefill + 1.0) : 1.0, adj = (1.0 - fill) * 0.01;
            double due; if (adj > 0.005) adj = 0.005; if (adj < -0.005) adj = -0.005;
            due = (t - w0) * (1 + adj) * TPS - (double)(v - v0);
            if (due > (st == T10S_BOOTING ? TPS / 20 : TPS / 4)) { w0 = t; v0 = v; due = TPS / 100; late++; }          /* too late: do not catch up */
            if (t - w0 > 1) { w0 = t - due / TPS; v0 = v; }               /* rebase, so that adj acts on the last second only */
            if (due < TPS / 200) { pthread_mutex_lock(&G.mu); if (!G.nev && !G.quit) nap(0.005); pthread_mutex_unlock(&G.mu); continue; }
            { double a = now(); t10s_run(G.s, (uint64_t)(due > TPS / 50 ? TPS / 50 : due)); work += now() - a; }
            if (atomic_load(&G.playing)) { unsigned f = atomic_load(&G.wr) - atomic_load(&G.rd); if (f < low) low = f; }
            if (now() - rep >= 10) {
                LOG("[pace] speed %d%%, busy %.0f%%, sound buffer low %.0f ms, ran dry %d, late %d", G.speed, work / (now() - rep) * 100, low == RING ? -1.0 : low * 1000.0 / (G.rate ? G.rate : 44100), atomic_exchange(&G.dry, 0), late);
                rep = now(); work = 0; low = RING; late = 0;
            }
        }
        if (G.in && !t10s_recording(G.s)) close_in();
        t = now(); if (t - mark >= 1) { G.speed = (int)((double)(t10s_time(G.s) - vm) / TPS / (t - mark) * 100 + 0.5); mark = t; vm = t10s_time(G.s); }
        i = t >= next; if (i) next = t + 0.2;
        publish(i);
        if (t - saved > 120) { saved = t; if (t10s_state(G.s) == T10S_ON) t10s_save(G.s, 0); }
    }
    close_out(); G.rate = 0; close_in(); t10s_close(G.s); G.s = 0; LOG("stopped"); return 0;
}

/* ---- Java */
#define JF(ret, name) JNIEXPORT ret JNICALL Java_kr_pe_podo_t10emu_Native_##name
static char *str(JNIEnv *e, jbyteArray a) { jsize n = (*e)->GetArrayLength(e, a); char *s = calloc(1, (size_t)n + 1); if (s) (*e)->GetByteArrayRegion(e, a, 0, n, (jbyte *)s); return s; }
static jbyteArray bytes(JNIEnv *e, const char *s) { jsize n = (jsize)strlen(s); jbyteArray a = (*e)->NewByteArray(e, n); if (a) (*e)->SetByteArrayRegion(e, a, 0, n, (const jbyte *)s); return a; }

JF(void, start)(JNIEnv *e, jclass k, jbyteArray fw, jbyteArray data, jbyteArray user, jbyteArray ui, jint tz, jint vol, jboolean resume)
{
    int i; (void)k; if (G.running) return;
    free(G.fw); free(G.data); free(G.user); free(G.ui); G.fw = str(e, fw); G.data = str(e, data); G.user = str(e, user); G.ui = str(e, ui); G.tz = tz; G.vol = vol; G.resume = resume;
    G.quit = G.frozen = G.nev = G.loaded = G.rec = G.held = G.lit = 0; G.st = T10S_BOOTING; G.note[0] = G.now[0] = 0; G.serial = 0; memset(&G.track, 0, sizeof G.track); memset(G.light, 0, sizeof G.light);
    for (i = 0; i < PIXELS; i++) G.pix[i] = 0xFF000000u;
    G.running = !pthread_create(&G.th, 0, run, 0);
}
JF(void, stop)(JNIEnv *e, jclass k)                     /* saves; returns when everything is written */
{
    (void)e; (void)k; if (!G.running) return;
    pthread_mutex_lock(&G.mu); G.quit = 1; pthread_cond_signal(&G.cv); pthread_mutex_unlock(&G.mu); pthread_join(G.th, 0); G.running = 0;
}
static void post(int kind, int a, int b)
{
    pthread_mutex_lock(&G.mu); if (G.nev < 64) { G.ev[G.nev].kind = kind; G.ev[G.nev].a = a; G.ev[G.nev++].b = b; } pthread_cond_signal(&G.cv); pthread_mutex_unlock(&G.mu);
}
JF(void, button)(JNIEnv *e, jclass k, jint b, jboolean down) { (void)e; (void)k; post(EV_BUTTON, b, down); }
JF(void, media)(JNIEnv *e, jclass k, jint what) { (void)e; (void)k; post(EV_MEDIA, what, 0); }
JF(void, powerCycle)(JNIEnv *e, jclass k) { (void)e; (void)k; post(EV_CYCLE, 0, 0); }
JF(void, startVolume)(JNIEnv *e, jclass k, jint v) { (void)e; (void)k; post(EV_VOLUME, v, 0); }
JF(void, setVisible)(JNIEnv *e, jclass k, jboolean v) { (void)e; (void)k; pthread_mutex_lock(&G.mu); G.visible = v; pthread_cond_signal(&G.cv); pthread_mutex_unlock(&G.mu); }
JF(void, allowMic)(JNIEnv *e, jclass k, jboolean v) { (void)e; (void)k; atomic_store(&G.mic_ok, v); }
JF(void, select)(JNIEnv *e, jclass k, jbyteArray name)
{
    char *n = str(e, name); (void)k; if (!n) return;
    pthread_mutex_lock(&G.mu); strncpy(G.want, n, sizeof G.want - 1); pthread_mutex_unlock(&G.mu); free(n); post(EV_SELECT, 0, 0);
}
/* one line for each version: name, tab, 1 if installed. Reads only the archives' directories. */
JF(jbyteArray, versions)(JNIEnv *e, jclass k, jbyteArray fw, jbyteArray installed)
{
    char *a = str(e, fw), *b = str(e, installed), o[64 * (T10FW_NAME + 4)] = ""; t10fw l[64]; int i, n = a && b ? t10fw_list(a, b, l, 64) : 0; (void)k;
    for (i = 0; i < n; i++) sprintf(o + strlen(o), "%s\t%d\n", l[i].name, l[i].installed);
    free(a); free(b); return bytes(e, o);
}
/* copies the picture (ARGB) when it differs from 'serial'; returns the picture's serial */
JF(jint, screen)(JNIEnv *e, jclass k, jintArray out, jint serial)
{
    static jint px[PIXELS]; jint ser; (void)k;               /* only the UI thread calls this */
    pthread_mutex_lock(&G.mu); ser = (jint)G.serial; if (ser != serial) memcpy(px, G.pix, sizeof px); pthread_mutex_unlock(&G.mu);
    if (ser != serial) (*e)->SetIntArrayRegion(e, out, 0, PIXELS, px);
    return ser;
}
/* out: power state, recording, speed %, track loaded, play state, elapsed ms, total ms, index, count, hold, asleep, sample rate, kbit/s, display lit, light of each key (7) */
JF(void, status)(JNIEnv *e, jclass k, jintArray out)
{
    jint v[21]; int i; (void)k; pthread_mutex_lock(&G.mu);
    v[0] = G.st; v[1] = G.rec; v[2] = G.speed; v[3] = G.loaded; v[4] = (jint)G.track.state; v[5] = (jint)G.track.elapsed_ms; v[6] = (jint)G.track.total_ms; v[7] = (jint)G.track.index;
    v[8] = (jint)G.track.count; v[9] = G.held; v[10] = G.asleep; v[11] = (jint)G.track.rate; v[12] = (jint)G.track.kbps; v[13] = G.lit; for (i = 0; i < 7; i++) v[14 + i] = G.light[i];
    pthread_mutex_unlock(&G.mu); (*e)->SetIntArrayRegion(e, out, 0, 21, v);
}
/* 0 note, 1 file, 2 title, 3 artist, 4 album, 5 version in use */
JF(jbyteArray, text)(JNIEnv *e, jclass k, jint which)
{
    char b[800]; const char *s; (void)k; pthread_mutex_lock(&G.mu);
    s = which == 0 ? G.note : which == 1 ? G.track.file : which == 2 ? G.track.title : which == 3 ? G.track.artist : which == 4 ? G.track.album : G.now; strncpy(b, s, sizeof b - 1); b[sizeof b - 1] = 0;
    pthread_mutex_unlock(&G.mu); return bytes(e, b);
}
