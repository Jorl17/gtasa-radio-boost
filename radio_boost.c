/* AppRecipes.RadioBoost.asi: makes the radio of GTA San Andreas 1.0 US louder than the game's own maximum.
 *
 * The game plays the radio 4 dB below full volume even with the radio slider at its maximum. We use those 4 dB
 * first, by raising the volume in CAERadioTrackManager::UpdateRadioVolumes, where the game sets it every frame. That
 * changes no samples and is heard at once. The game still lowers the radio for dialogue and cutscenes as before.
 *
 * For any boost above that, we amplify the decoded samples and pass them through a look-ahead limiter, so loud parts
 * are turned down smoothly instead of clipping. The game decodes about two seconds at a time into a buffer of about
 * four seconds, so a change of this part is heard with that delay.
 *
 * The same stream channel also plays ambience, beats and cutscene audio. We tell them apart by their track number and
 * leave them alone. */

#include <windows.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define FILL_BUFFER 0x4F1E20        /* CAEStreamingChannel::FillBuffer(void *, uint32), thiscall */
#define PREPARE_FILL_CALL 0x4F2483  /* its call in CAEStreamingChannel::PrepareStream, at the start of a stream */
#define SERVICE_FILL_CALL 0x4F27CD  /* its call in CAEStreamingChannel::Service, while a stream plays */
#define SET_CHANNEL_VOLUME 0x4D8870 /* CAEAudioHardware::SetChannelVolume(int16, uint16, float, uint8), thiscall */
#define RADIO_VOLUME_CALL 0x4EA258  /* its call in CAERadioTrackManager::UpdateRadioVolumes, every frame */
#define SET_HELP_MESSAGE 0x588BE0   /* CHud::SetHelpMessage(const char *, bool, bool, bool), cdecl */
#define GAME_STATE 0xC8D4C0         /* gGameState */
#define GAME_STATE_PLAYING 9
#define CHANNEL_DECODER 0x6006C     /* CAEStreamingChannel::m_pStreamingDecoder */
#define DECODER_GET_STREAM_ID 7     /* index of CAEStreamingDecoder::GetStreamID in the virtual table */

/* Track numbers of audio/CONFIG/TrakLkup.dat that are not radio. */
#define AMBIENCE_AND_BEATS_FIRST 135
#define AMBIENCE_AND_BEATS_LAST 184
#define CUTSCENE_FIRST 626
#define CUTSCENE_LAST 766

#define VOLUME_HEADROOM_DB 4.0f /* what the game leaves unused at the radio slider's maximum */
#define MAX_BOOST_DB 20.0f
#define KEY_STEP_DB 2.0f
#define CEILING 31600.0f        /* the limiter's highest sample, about 0.3 dB below full scale */
#define LOOK_AHEAD 256          /* frames, about 5 ms at 48 kHz */
#define RELEASE_FRAMES 9600.0f  /* how slowly the limiter lets go, about 0.2 s at 48 kHz */
#define GAIN_RAMP_FRAMES 2400.0f

typedef uint32_t(__thiscall *FillBuffer)(void *channel, int16_t *samples, uint32_t bytes);
typedef void(__thiscall *SetChannelVolume)(void *hardware, int channel, int index, float volume, int unused);
typedef int32_t(__thiscall *GetStreamId)(void *decoder);

/* The functions the calls we take over went to: the game's, or another mod's that took the call before us. */
static FillBuffer g_prepare_fill;
static FillBuffer g_service_fill;
static SetChannelVolume g_set_volume;

static volatile float g_boost_db = 8.0f;
static int g_louder_key = VK_OEM_PLUS;
static int g_quieter_key = VK_OEM_MINUS;
static char g_ini[MAX_PATH];
static char g_log[MAX_PATH];

static struct {
    int running;                /* 0: start afresh with the next samples */
    float gain;                 /* the amplification, on its way to the wanted one */
    float held;                 /* limiter gain after hold and release */
    float sum;                  /* sum of `smooth` */
    float smooth[LOOK_AHEAD];   /* the last limiter gains, which we average */
    float delay[LOOK_AHEAD][2]; /* amplified frames waiting for output */
    float need[LOOK_AHEAD];     /* limiter gain each of the last frames needs */
    unsigned lowest[LOOK_AHEAD]; /* queue of frame numbers with increasing `need`, for the sliding minimum */
    unsigned head, tail;        /* of that queue */
    unsigned frame;             /* number of the current frame; wraps around */
} g_limiter;

static void log_line(const char *format, ...) {
    FILE *f = fopen(g_log, "a");
    if (!f) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    fprintf(f, "%04d-%02d-%02d %02d:%02d:%02d ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    va_list args;
    va_start(args, format);
    vfprintf(f, format, args);
    va_end(args);
    fputc('\n', f);
    fclose(f);
}

static float volume_part_db(void) { return fminf(g_boost_db, VOLUME_HEADROOM_DB); }
static float sample_part_db(void) { return g_boost_db - volume_part_db(); }

static void reset_limiter(void) {
    memset(&g_limiter, 0, sizeof g_limiter);
    g_limiter.running = 1;
    g_limiter.gain = powf(10.0f, sample_part_db() / 20.0f);
    g_limiter.held = 1.0f;
    g_limiter.sum = LOOK_AHEAD;
    for (int i = 0; i < LOOK_AHEAD; i++) g_limiter.smooth[i] = g_limiter.need[i] = 1.0f;
}

/* Amplify 16-bit stereo frames in place. The output is LOOK_AHEAD - 1 frames late. The limiter gain of an output
 * frame is the average of the last LOOK_AHEAD held gains, and each of those is at most what that frame needs, so no
 * output frame goes over CEILING. */
static void amplify(int16_t *samples, uint32_t frames) {
    const float wanted = powf(10.0f, sample_part_db() / 20.0f);
    const float ramp = 1.0f / GAIN_RAMP_FRAMES, release = 1.0f / RELEASE_FRAMES;
    for (uint32_t i = 0; i < frames; i++, samples += 2) {
        const unsigned frame = g_limiter.frame++, slot = frame % LOOK_AHEAD;
        g_limiter.gain += (wanted - g_limiter.gain) * ramp;
        const float left = samples[0] * g_limiter.gain, right = samples[1] * g_limiter.gain;
        const float peak = fmaxf(fabsf(left), fabsf(right));
        const float need = peak > CEILING ? CEILING / peak : 1.0f;
        g_limiter.delay[slot][0] = left;
        g_limiter.delay[slot][1] = right;
        g_limiter.need[slot] = need;

        if (g_limiter.head != g_limiter.tail && frame - g_limiter.lowest[g_limiter.head % LOOK_AHEAD] >= LOOK_AHEAD)
            g_limiter.head++;
        while (g_limiter.head != g_limiter.tail &&
               g_limiter.need[g_limiter.lowest[(g_limiter.tail - 1) % LOOK_AHEAD] % LOOK_AHEAD] >= need)
            g_limiter.tail--;
        g_limiter.lowest[g_limiter.tail++ % LOOK_AHEAD] = frame;
        const float lowest = g_limiter.need[g_limiter.lowest[g_limiter.head % LOOK_AHEAD] % LOOK_AHEAD];

        g_limiter.held = fminf(lowest, g_limiter.held + (1.0f - g_limiter.held) * release);
        g_limiter.sum += g_limiter.held - g_limiter.smooth[slot];
        g_limiter.smooth[slot] = g_limiter.held;
        if (slot == LOOK_AHEAD - 1) { /* add up again now and then, so rounding errors do not build up */
            g_limiter.sum = 0.0f;
            for (int k = 0; k < LOOK_AHEAD; k++) g_limiter.sum += g_limiter.smooth[k];
        }

        const float limit = g_limiter.sum / LOOK_AHEAD;
        const float *out = g_limiter.delay[(slot + 1) % LOOK_AHEAD];
        samples[0] = (int16_t)lrintf(fmaxf(-32768.0f, fminf(32767.0f, out[0] * limit)));
        samples[1] = (int16_t)lrintf(fmaxf(-32768.0f, fminf(32767.0f, out[1] * limit)));
    }
}

static int is_radio(void *channel) {
    void *decoder = *(void **)((uint8_t *)channel + CHANNEL_DECODER);
    if (!decoder) return 0;
    const int32_t track = ((GetStreamId)(*(void ***)decoder)[DECODER_GET_STREAM_ID])(decoder);
    if (track < 0) return 0;
    if (track >= AMBIENCE_AND_BEATS_FIRST && track <= AMBIENCE_AND_BEATS_LAST) return 0;
    return track < CUTSCENE_FIRST || track > CUTSCENE_LAST;
}

/* Both fill hooks run on the game's stream thread. */
static void process(void *channel, int16_t *samples, uint32_t bytes) {
    if (!is_radio(channel)) {
        g_limiter.running = 0;
        return;
    }
    if (!g_limiter.running) reset_limiter();
    amplify(samples, bytes / 4);
}

static uint32_t __fastcall prepare_fill_hook(void *channel, void *unused, int16_t *samples, uint32_t bytes) {
    (void)unused;
    const uint32_t filled = g_prepare_fill(channel, samples, bytes);
    g_limiter.running = 0;
    process(channel, samples, filled);
    return filled;
}

static uint32_t __fastcall service_fill_hook(void *channel, void *unused, int16_t *samples, uint32_t bytes) {
    (void)unused;
    const uint32_t filled = g_service_fill(channel, samples, bytes);
    process(channel, samples, filled);
    return filled;
}

/* Show a message in the game's help box while the player is in the game. */
static void show(const char *text) {
    static const uint8_t kStart[] = {0xa0, 0xc0, 0xae, 0xba, 0x00, 0x84, 0xc0};
    static char message[96];
    if (*(volatile int *)GAME_STATE != GAME_STATE_PLAYING) return;
    if (memcmp((const void *)SET_HELP_MESSAGE, kStart, sizeof kStart) != 0) return;
    snprintf(message, sizeof message, "%s", text);
    ((void(__cdecl *)(const char *, _Bool, _Bool, _Bool))SET_HELP_MESSAGE)(message, 1, 0, 0);
}

static int game_has_focus(void) {
    DWORD process_id = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &process_id);
    return process_id == GetCurrentProcessId();
}

static int pressed(int key, int *was_down) {
    const int down = key > 0 && (GetAsyncKeyState(key) & 0x8000) != 0;
    const int result = down && !*was_down;
    *was_down = down;
    return result && game_has_focus();
}

static void check_keys(void) {
    static int louder_down, quieter_down;
    float step = 0.0f;
    if (pressed(g_louder_key, &louder_down)) step += KEY_STEP_DB;
    if (pressed(g_quieter_key, &quieter_down)) step -= KEY_STEP_DB;
    if (step == 0.0f) return;
    g_boost_db = fmaxf(0.0f, fminf(MAX_BOOST_DB, g_boost_db + step));
    char text[64];
    snprintf(text, sizeof text, "%.1f", g_boost_db);
    WritePrivateProfileStringA("RadioBoost", "BoostDb", text, g_ini);
    snprintf(text, sizeof text, "Radio boost: +%.0f dB", g_boost_db);
    show(text);
}

/* Runs on the game's main thread, every frame while the radio is on. */
static void __fastcall radio_volume_hook(void *hardware, void *unused, int channel, int index, float volume, int last) {
    (void)unused;
    check_keys();
    g_set_volume(hardware, channel, index, fminf(0.0f, volume + volume_part_db()), last);
}

typedef struct {
    uintptr_t site;
    uintptr_t game_function;
    void *hook;
    void **next;
} TakenCall;

static const TakenCall g_calls[] = {
    {PREPARE_FILL_CALL, FILL_BUFFER, (void *)prepare_fill_hook, (void **)&g_prepare_fill},
    {SERVICE_FILL_CALL, FILL_BUFFER, (void *)service_fill_hook, (void **)&g_service_fill},
    {RADIO_VOLUME_CALL, SET_CHANNEL_VOLUME, (void *)radio_volume_hook, (void **)&g_set_volume},
};
#define CALL_COUNT (sizeof g_calls / sizeof g_calls[0])

static int is_game_1_0_us(void) {
    static const uint8_t kFillStart[] = {0x53, 0x55, 0x8b, 0x6c, 0x24, 0x10, 0x56, 0x57};
    MEMORY_BASIC_INFORMATION info;
    for (size_t i = 0; i < CALL_COUNT; i++) {
        const uint8_t *site = (const uint8_t *)g_calls[i].site;
        if (!VirtualQuery(site, &info, sizeof info) || info.State != MEM_COMMIT || site[0] != 0xE8) return 0;
    }
    return memcmp((const void *)FILL_BUFFER, kFillStart, sizeof kFillStart) == 0;
}

static int install_hooks(void) {
    DWORD old[CALL_COUNT];
    for (size_t i = 0; i < CALL_COUNT; i++) {
        if (VirtualProtect((void *)g_calls[i].site, 5, PAGE_EXECUTE_READWRITE, &old[i])) continue;
        while (i-- > 0) VirtualProtect((void *)g_calls[i].site, 5, old[i], &old[i]);
        return 0;
    }
    for (size_t i = 0; i < CALL_COUNT; i++) {
        const TakenCall *call = &g_calls[i];
        int32_t offset;
        memcpy(&offset, (void *)(call->site + 1), 4);
        const uintptr_t target = call->site + 5 + offset;
        *call->next = (void *)target;
        if (target != call->game_function)
            log_line("Another mod already took the call at 0x%X. We call it first.", (unsigned)call->site);
        offset = (int32_t)((uintptr_t)call->hook - (call->site + 5));
        memcpy((void *)(call->site + 1), &offset, 4);
        VirtualProtect((void *)call->site, 5, old[i], &old[i]);
        FlushInstructionCache(GetCurrentProcess(), (void *)call->site, 5);
    }
    return 1;
}

static void install(HINSTANCE self) {
    char path[MAX_PATH], text[32];
    GetModuleFileNameA(self, path, sizeof path);
    char *dot = strrchr(path, '.');
    if (dot) *dot = 0;
    snprintf(g_ini, sizeof g_ini, "%s.ini", path);
    snprintf(g_log, sizeof g_log, "%s.log", path);
    DeleteFileA(g_log);
    if (!GetPrivateProfileIntA("RadioBoost", "Enabled", 1, g_ini)) {
        log_line("Off in the ini.");
        return;
    }
    GetPrivateProfileStringA("RadioBoost", "BoostDb", "8", text, sizeof text, g_ini);
    float boost = 8.0f;
    if (sscanf(text, "%f", &boost) != 1 || !isfinite(boost)) boost = 8.0f;
    g_boost_db = fmaxf(0.0f, fminf(MAX_BOOST_DB, boost));
    g_louder_key = GetPrivateProfileIntA("RadioBoost", "LouderKey", VK_OEM_PLUS, g_ini);
    g_quieter_key = GetPrivateProfileIntA("RadioBoost", "QuieterKey", VK_OEM_MINUS, g_ini);
    if (!is_game_1_0_us()) {
        log_line("Not GTA San Andreas 1.0 US, or its radio code is changed. Nothing was patched.");
        return;
    }
    if (install_hooks()) log_line("On, with a boost of %.1f dB.", g_boost_db);
    else log_line("Windows did not allow the patch. Nothing was patched.");
}

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(self);
        install(self);
    }
    return TRUE;
}
