/* Runs the radio code of gta_sa.exe with the plugin loaded, without starting the game.
 *
 *     test_radio_boost.exe <game folder> <plugin.asi> <output folder>
 *
 * We copy the sections of gta_sa.exe to the addresses they have in the game, load the plugin, and call the game's own
 * CAEStreamingChannel::PrepareStream, Service and CAERadioTrackManager::UpdateRadioVolumes. The sound buffer and the
 * decoder are stand-ins. The decoder plays songs from the game's radio files. */
#include <windows.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define IMAGE 0x400000
#define HALF 0x60000
#define CHECK(c, ...) do { printf("%s: ", (c) ? "ok  " : "FAIL"); printf(__VA_ARGS__); puts(""); if (!(c)) g_failed++; } while (0)
static int g_failed;

/* The sound buffer */
static uint8_t g_ring[2 * HALF];
static DWORD g_cursor, g_status = 1;
typedef struct { void **vt; } Obj;
static HRESULT WINAPI ds_nop1(Obj *o) { (void)o; return 0; }
static HRESULT WINAPI ds_nop2(Obj *o, DWORD a) { (void)o; (void)a; return 0; }
static HRESULT WINAPI ds_pos(Obj *o, DWORD *a, DWORD *b) { (void)o; if (a) *a = g_cursor; if (b) *b = g_cursor; return 0; }
static HRESULT WINAPI ds_status(Obj *o, DWORD *a) { (void)o; *a = g_status; return 0; }
static HRESULT WINAPI ds_lock(Obj *o, DWORD at, DWORD n, void **p, DWORD *pn, void **q, DWORD *qn, DWORD f) {
    (void)o; (void)q; (void)qn; if (f & 2) { at = 0; n = sizeof g_ring; } *p = g_ring + at; *pn = n; return 0; }
static HRESULT WINAPI ds_unlock(Obj *o, void *a, DWORD b, void *c, DWORD d) { (void)o;(void)a;(void)b;(void)c;(void)d; return 0; }
static HRESULT WINAPI ds_play(Obj *o, DWORD a, DWORD b, DWORD c) { (void)o;(void)a;(void)b;(void)c; return 0; }
static void *g_ds_vt[24];
static Obj g_ds = {g_ds_vt};

/* The decoder */
typedef struct { void **vt; const int16_t *pcm; uint32_t bytes, at; int id, rate; } Dec;
static int __fastcall d_init(Dec *d, void *u) { (void)d; (void)u; return 1; }
static uint32_t __fastcall d_fill(Dec *d, void *u, void *to, uint32_t n) { (void)u; if (n > d->bytes - d->at) n = d->bytes - d->at;
    memcpy(to, (const uint8_t *)d->pcm + d->at, n); d->at += n; return n; }
static long __fastcall d_len(Dec *d, void *u) { (void)d; (void)u; return 100000; }
static void __fastcall d_cursor(Dec *d, void *u, unsigned long p) { (void)u; (void)p; d->at = 0; }
static int __fastcall d_rate(Dec *d, void *u) { (void)u; return d->rate; }
static void *__fastcall d_del(Dec *d, void *u, int f) { (void)u; (void)f; return d; }
static int __fastcall d_id(Dec *d, void *u) { (void)u; return d->id; }
static void *g_dec_vt[] = {d_init, d_fill, d_len, d_len, d_cursor, d_rate, d_del, d_id};

/* Songs */
typedef struct { size_t (*r)(void *, size_t, size_t, void *); int (*s)(void *, int64_t, int); int (*c)(void *); long (*t)(void *); } Cb;
typedef struct { const uint8_t *p; long n, at; } Mem;
static size_t m_read(void *b, size_t s, size_t n, void *o) { Mem *m = o; size_t k = s * n; if ((long)k > m->n - m->at) k = m->n - m->at;
    memcpy(b, m->p + m->at, k); m->at += k; return k / s; }
static int m_seek(void *o, int64_t to, int w) { Mem *m = o; m->at = (long)(w == 0 ? to : w == 1 ? m->at + to : m->n + to); return 0; }
static int m_close(void *o) { (void)o; return 0; }
static long m_tell(void *o) { return ((Mem *)o)->at; }
typedef struct { int version, channels; long rate; } Info;

static char g_game[MAX_PATH];
static int16_t *load_song(int track, uint32_t max_bytes, uint32_t *bytes, int *rate) {
    static const uint8_t key[] = {0xEA,0x3A,0xC4,0xA1,0x9A,0xA8,0x14,0xF3,0x48,0xB0,0xD7,0x23,0x9D,0xE8,0xFF,0xF1};
    char path[MAX_PATH]; uint32_t rec[3]; char pack[17] = {0};
    snprintf(path, sizeof path, "%s\\audio\\CONFIG\\TrakLkup.dat", g_game);
    FILE *f = fopen(path, "rb"); if (!f) return NULL;
    fseek(f, track * 12, SEEK_SET); fread(rec, 12, 1, f); fclose(f);
    snprintf(path, sizeof path, "%s\\audio\\CONFIG\\StrmPaks.dat", g_game);
    f = fopen(path, "rb"); fseek(f, (rec[0] & 255) * 16, SEEK_SET); fread(pack, 16, 1, f); fclose(f);
    snprintf(path, sizeof path, "%s\\audio\\streams\\%s", g_game, pack);
    f = fopen(path, "rb"); if (!f) return NULL;
    uint32_t total = rec[2] + 8068; uint8_t *raw = malloc(total);
    fseek(f, rec[1], SEEK_SET); total = fread(raw, 1, total, f); fclose(f);
    for (uint32_t i = 0; i < total; i++) raw[i] ^= key[(rec[1] + i) & 15];
    uint32_t start = 0; while (start + 4 < total && memcmp(raw + start, "OggS", 4)) start++;
    if (start + 4 >= total) return NULL;
    static HMODULE v; if (!v) { SetDllDirectoryA(g_game); snprintf(path, sizeof path, "%s\\vorbisHooked.dll", g_game); v = LoadLibraryA(path); }
    if (!v) { printf("no vorbis %lu\n", GetLastError()); return NULL; }
    int (*open)(void *, void *, char *, long, Cb) = (void *)GetProcAddress(v, "ov_open_callbacks");
    long (*rd)(void *, char *, int, int, int, int, int *) = (void *)GetProcAddress(v, "ov_read");
    Info *(*info)(void *, int) = (void *)GetProcAddress(v, "ov_info");
    static char vf[4096]; memset(vf, 0, sizeof vf);
    Mem m = {raw + start, (long)(total - start), 0}; Cb cb = {m_read, m_seek, m_close, m_tell};
    if (open(&m, vf, NULL, 0, cb)) return NULL;
    Info *in = info(vf, -1); *rate = in->rate; if (in->channels != 2) return NULL;
    char *out = malloc(max_bytes); uint32_t n = 0; int s;
    while (n < max_bytes) { long k = rd(vf, out + n, max_bytes - n > 4096 ? 4096 : max_bytes - n, 0, 2, 1, &s); if (k <= 0) break; n += k; }
    *bytes = n & ~3u; free(raw); return (int16_t *)out;
}

static uint8_t *g_channel;
static float g_ini_boost;
static void new_channel(void) { memset(g_channel, 0, 0x60098); *(Obj **)(g_channel + 8) = &g_ds; *(Obj **)(g_channel + 4) = &g_ds;
    *(void **)(g_channel + 0x68) = g_channel + 0x6C - 0x6C + 0x6C; *(int *)(g_channel + 0x60074) = -6; }

/* Play the decoder through the game's code and collect what the sound card would get. */
static uint32_t play(Dec *d, Dec *next, int16_t *out, uint32_t max) {
    new_channel(); *(Dec **)(g_channel + 0x60070) = next;
    g_cursor = 0;
    ((int(__thiscall *)(void *, void *, int, int))0x4F23D0)(g_channel, d, 0, 1);
    memcpy(out, g_ring, 2 * HALF); uint32_t n = 2 * HALF;
    *(int *)(g_channel + 0x60074) = -3;
    for (int slot = 1; n + HALF <= max; slot ^= 1) {
        g_cursor = slot * HALF + 64;
        ((void(__thiscall *)(void *))0x4F2550)(g_channel);
        if (*(int *)(g_channel + 0x60074) != -3) break;
        memcpy((uint8_t *)out + n, g_ring + (slot ^ 1) * HALF, HALF); n += HALF;
    }
    return n;
}
static double rms_db(const int16_t *p, uint32_t n) { double s = 0; for (uint32_t i = 0; i < n; i++) s += (double)p[i] * p[i]; return 10 * log10(s / n / 1073741824.0 + 1e-12); }
static int peak(const int16_t *p, uint32_t n) { int m = 0; for (uint32_t i = 0; i < n; i++) if (abs(p[i]) > m) m = abs(p[i]); return m; }
static void dump(const char *dir, const char *name, const int16_t *p, uint32_t bytes, int rate) {
    char path[MAX_PATH]; snprintf(path, sizeof path, "%s\\%s.wav", dir, name); FILE *f = fopen(path, "wb"); if (!f) return;
    uint32_t h[11] = {0x46464952, bytes + 36, 0x45564157, 0x20746d66, 16, 0x00020001, rate, rate * 4, 0x00100004, 0x61746164, bytes};
    fwrite(h, 44, 1, f); fwrite(p, bytes, 1, f); fclose(f); }

static float radio_volume(void) {
    /* paused with the radio on in the menu: the branch that sets the plain -4 dB */
    static uint8_t manager[0x370]; memset(manager, 0, sizeof manager); manager[3] = 1;
    *(uint8_t *)0xB7CB49 = 1; *(int16_t *)(0xB5F8B8 + 0x90) = 1;
    ((void(__thiscall *)(void *))0x4EA010)(manager);
    return *(float *)(0xB5F8B8 + 0x110);
}

static int child(char **a) {
    setvbuf(stdout, NULL, _IONBF, 0);
    snprintf(g_game, sizeof g_game, "%s", a[2]);
    char path[MAX_PATH]; snprintf(path, sizeof path, "%s\\gta_sa.exe", g_game);
    FILE *f = fopen(path, "rb"); fseek(f, 0, SEEK_END); long n = ftell(f); rewind(f); uint8_t *exe = malloc(n); fread(exe, 1, n, f); fclose(f);
    IMAGE_NT_HEADERS32 *nt = (void *)(exe + *(int *)(exe + 60)); IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++) memcpy((void *)(IMAGE + s[i].VirtualAddress), exe + s[i].PointerToRawData, min(s[i].SizeOfRawData, nt->OptionalHeader.SizeOfImage - s[i].VirtualAddress));
    for (int i = 0; i < 24; i++) g_ds_vt[i] = ds_nop1;
    g_ds_vt[4] = ds_pos; g_ds_vt[9] = ds_status; g_ds_vt[11] = ds_lock; g_ds_vt[12] = ds_play; g_ds_vt[13] = ds_nop2;
    g_ds_vt[15] = ds_nop2; g_ds_vt[17] = ds_nop2; g_ds_vt[19] = ds_unlock;
    g_channel = malloc(0x60098);
    const uint32_t max = 60 * 48000 * 4;
    int16_t *before = malloc(max), *after = malloc(max);

    static const int kTracks[] = {29, 74, 280, 407, 619, 939, 1021, 1169, 1308, 1483, 1563, 1809, 1874};
    enum { N = sizeof kTracks / sizeof kTracks[0] };
    static Dec dec[N]; static double was[N]; int loaded = 0;
    for (int i = 0; i < N; i++) { Dec d = {g_dec_vt, 0, 0, 0, kTracks[i], 0};
        d.pcm = load_song(kTracks[i], 40 * 48000 * 4, &d.bytes, &d.rate); if (!d.pcm || d.bytes < 4 * HALF) continue;
        uint32_t got = play(&d, NULL, before, max); d.at = 0; got = min(got, d.bytes & ~(uint32_t)(HALF - 1)); 
        was[loaded] = rms_db(before, got / 2); dec[loaded++] = d; }
    CHECK(loaded >= 8, "read %d radio tracks from the game files", loaded);
    float v0 = radio_volume(); CHECK(v0 == -4.0f, "without the plugin the radio volume is %.1f dB", v0);

    HMODULE h = LoadLibraryA(a[3]); CHECK(h != NULL, "the plugin loads (error %lu)", h ? 0 : GetLastError()); if (!h) return 1;
    float v1 = radio_volume(); CHECK(v1 == 0.0f || g_ini_boost < 4, "with the plugin it is %.1f dB", v1);
    for (int i = 0; i < loaded; i++) { Dec *d = &dec[i];
        LARGE_INTEGER t0, t1, fr; QueryPerformanceFrequency(&fr); QueryPerformanceCounter(&t0);
        uint32_t got = play(d, NULL, after, max); QueryPerformanceCounter(&t1);
        uint32_t full = min(got, d->bytes & ~(uint32_t)(HALF - 1)); double now = rms_db(after, full / 2); int pk = peak(after, full / 2), was_pk = peak(d->pcm, full / 2);
        CHECK(now + v1 - v0 > was[i] + 5 && pk <= 31602, "track %4d: louder by %4.1f dB (samples %+.1f), peak %5d -> %5d, %.0f ms for %.0f s", d->id, now - was[i] + v1 - v0, now - was[i], was_pk, pk,
              1000.0 * (t1.QuadPart - t0.QuadPart) / fr.QuadPart, full / 4.0 / d->rate);
        char name[32]; snprintf(name, sizeof name, "%d-before", d->id); dump(a[4], name, d->pcm, full, d->rate); snprintf(name, sizeof name, "%d-after", d->id); dump(a[4], name, after, full, d->rate);
        d->at = 0; }
    static const int kOther[] = {135, 184, 626, 766, -1};
    for (int i = 0; i < 5; i++) { Dec d = dec[0]; d.id = kOther[i]; d.at = 0; uint32_t got = min(play(&d, NULL, after, max), d.bytes & ~(uint32_t)(HALF - 1)); int same = 1;
        for (uint32_t k = 0; k < got / 2; k++) if (after[k] != (int16_t)(d.pcm[k] | 1)) { same = 0; break; }
        CHECK(same, "track %d is not radio and stays unchanged", kOther[i]); }
    /* one song running into the next, as the radio does */
    Dec x = dec[0], y = dec[0]; int16_t *tone = malloc(6 * HALF); for (int i = 0; i < 6 * HALF / 4; i++) tone[2 * i] = tone[2 * i + 1] = (int16_t)(12000 * sin(i * 0.02));
    x.pcm = y.pcm = tone; x.bytes = (uint32_t)(3 * HALF + 8 * 314 * 0) - 1000 * 4; y.bytes = 6 * HALF; x.at = y.at = 0;
    for (int i = 0; i < 6 * HALF / 4 - (int)x.bytes / 4; i++) ; 
    int16_t *cont = malloc(6 * HALF); for (int i = 0; i < 6 * HALF / 4; i++) cont[2 * i] = cont[2 * i + 1] = (int16_t)(12000 * sin((i + (int)x.bytes / 4) * 0.02));
    y.pcm = cont; uint32_t got = play(&x, &y, after, 6 * HALF); int jump = 0; for (uint32_t i = 1000; i < got / 4; i++) jump = max(jump, abs(after[2 * i] - after[2 * i - 2]));
    CHECK(got >= 5 * HALF && jump < 800, "no click where one song runs into the next, or between buffers (largest step %d, %u bytes)", jump, (unsigned)got);
    /* the limiter with the harshest input */
    for (int i = 0; i < 6 * HALF / 4; i++) tone[2 * i] = tone[2 * i + 1] = (i / 20000) % 2 ? ((i / 50) % 2 ? 32767 : -32768) : 30;
    x.pcm = tone; x.bytes = 6 * HALF; x.at = 0; got = play(&x, NULL, after, 6 * HALF); CHECK(peak(after, got / 2) <= 31602, "full-scale bursts never go over the ceiling (peak %d)", peak(after, got / 2));
    printf(g_failed ? "%d FAILED\n" : "All checks passed\n", g_failed); return g_failed != 0;
}

int main(int argc, char **argv) {
    if (argc == 5 && !strcmp(argv[1], "--child")) return child(argv);
    if (argc != 4) { puts("test_radio_boost <game folder> <plugin.asi> <output folder>"); return 2; }
    char self[MAX_PATH], cmd[1200]; GetModuleFileNameA(NULL, self, sizeof self);
    snprintf(cmd, sizeof cmd, "\"%s\" --child \"%s\" \"%s\" \"%s\"", self, argv[1], argv[2], argv[3]);
    STARTUPINFOA si = {.cb = sizeof si}; PROCESS_INFORMATION pi;
    if (!CreateProcessA(NULL, cmd, NULL, NULL, TRUE, CREATE_SUSPENDED | BELOW_NORMAL_PRIORITY_CLASS, NULL, NULL, &si, &pi)) return 2;
    if (!VirtualAllocEx(pi.hProcess, (void *)IMAGE, 0x1200000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE)) { printf("the game's addresses are taken (%lu)\n", GetLastError()); TerminateProcess(pi.hProcess, 2); return 2; }
    ResumeThread(pi.hThread); WaitForSingleObject(pi.hProcess, 120000); DWORD code = 3; GetExitCodeProcess(pi.hProcess, &code);
    if (code) printf("exit code 0x%lX\n", code); return (int)code;
}
