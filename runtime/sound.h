/* Playing music files. Windows decodes them and mixes the sound; its libraries
 * are only loaded once something plays. One thread keeps a fifth of a second
 * ready and sleeps in between, and while paused it does not run at all. */
#ifndef _WIN32
#error "sound needs Windows for now"
#endif
#ifndef COBJMACROS
#define COBJMACROS
#endif
#include <initguid.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mmdeviceapi.h>
#include <audioclient.h>

static struct {
    SRWLOCK lock;
    HANDLE thread, wake, ready;
    wchar_t *path;
    bool quit, paused, ended, ok, moving;
    double seek, at, stamp, length;
    float gain, level;
} rvau = {.lock = SRWLOCK_INIT, .seek = -1, .gain = 1};

typedef struct {
    IMFSourceReader *reader;
    IMMDeviceEnumerator *all;
    IAudioClient *client;
    IAudioRenderClient *out;
    wchar_t *device;
    IMFMediaBuffer *part;
    float *data;
    uint32_t left, room, rate, skip;
    int channels;
    double head, target;
    bool done;
    float gain;
} rvau_play;

/* `rev inspect` plays nothing: there, time is simulated and so is the music. */
static bool rvau_quiet(void) {
    static int is = -1;
    if (is < 0) is = getenv("REV_INSPECT_STEPS") != NULL;
    return is;
}
static double rvau_now(void) {
#ifdef REV_SOUND_APP
    if (rvau_quiet()) return rev_app_time(0, 0);
#endif
    return GetTickCount64() / 1000.0;
}

static void rvau_drop(rvau_play *p) {
    if (p->part) { IMFMediaBuffer_Unlock(p->part); IMFMediaBuffer_Release(p->part); }
    p->part = NULL;
    p->left = 0;
}
static void rvau_close_device(rvau_play *p) {
    if (p->client) IAudioClient_Stop(p->client);
    if (p->out) IAudioRenderClient_Release(p->out);
    if (p->client) IAudioClient_Release(p->client);
    CoTaskMemFree(p->device);
    p->out = NULL; p->client = NULL; p->device = NULL;
}
static wchar_t *rvau_default(rvau_play *p, IMMDevice **dev) {
    wchar_t *id = NULL;
    *dev = NULL;
    if (IMMDeviceEnumerator_GetDefaultAudioEndpoint(p->all, eRender, eConsole, dev) != S_OK) return NULL;
    if (IMMDevice_GetId(*dev, &id) != S_OK) id = NULL;
    return id;
}
static bool rvau_open_device(rvau_play *p) {
    static const GUID floats = {3, 0, 0x10, {0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71}};
    IMMDevice *dev;
    rvau_close_device(p);
    p->device = rvau_default(p, &dev);
    if (!dev) return false;
    WAVEFORMATEXTENSIBLE f = {0};
    int c = p->channels;
    f.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE; f.Format.nChannels = (WORD)c; f.Format.nSamplesPerSec = p->rate; f.Format.wBitsPerSample = 32;
    f.Format.nBlockAlign = (WORD)(c * 4); f.Format.nAvgBytesPerSec = p->rate * (DWORD)c * 4; f.Format.cbSize = sizeof f - sizeof f.Format;
    f.Samples.wValidBitsPerSample = 32; f.SubFormat = floats;
    f.dwChannelMask = c == 1 ? 4 : c == 2 ? 3 : c == 4 ? 0x33 : c == 6 ? 0x3f : c == 8 ? 0x63f : 0;
    bool ok = IMMDevice_Activate(dev, &IID_IAudioClient, CLSCTX_ALL, NULL, (void **)&p->client) == S_OK &&
        SUCCEEDED(IAudioClient_Initialize(p->client, AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY, 2000000, 0, &f.Format, NULL)) &&
        IAudioClient_GetBufferSize(p->client, &p->room) == S_OK && IAudioClient_GetService(p->client, &IID_IAudioRenderClient, (void **)&p->out) == S_OK;
    IMMDevice_Release(dev);
    if (!ok) rvau_close_device(p);
    return ok;
}
static bool rvau_format(rvau_play *p) {
    IMFMediaType *t = NULL;
    UINT32 rate = 0, channels = 0;
    if (IMFSourceReader_GetCurrentMediaType(p->reader, MF_SOURCE_READER_FIRST_AUDIO_STREAM, &t) != S_OK) return false;
    IMFMediaType_GetUINT32(t, &MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate);
    IMFMediaType_GetUINT32(t, &MF_MT_AUDIO_NUM_CHANNELS, &channels);
    IMFMediaType_Release(t);
    if (!rate || !channels || channels > 8) return false;
    bool other = p->rate != rate || p->channels != (int)channels;
    p->rate = rate; p->channels = (int)channels;
    return !other || rvau_open_device(p);
}
static void rvau_go(rvau_play *p, double to) {
    PROPVARIANT v;
    memset(&v, 0, sizeof v);
    v.vt = VT_I8; v.hVal.QuadPart = (LONGLONG)(to * 1e7);
    rvau_drop(p);
    if (p->client) { IAudioClient_Stop(p->client); IAudioClient_Reset(p->client); }
    static const GUID time = {0};
    IMFSourceReader_SetCurrentPosition(p->reader, &time, &v);
    p->head = p->target = to;
    p->done = false;
}
/* Gets the next piece of sound. */
static bool rvau_more(rvau_play *p) {
    for (int tries = 0; !p->left && !p->done && tries < 200; tries++) {
        DWORD flags = 0, bytes = 0;
        LONGLONG when = 0;
        IMFSample *s = NULL;
        rvau_drop(p);
        HRESULT hr = IMFSourceReader_ReadSample(p->reader, MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, NULL, &flags, &when, &s);
        if (FAILED(hr) || (flags & (MF_SOURCE_READERF_ENDOFSTREAM | MF_SOURCE_READERF_ERROR))) p->done = true;
        if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) rvau_format(p);
        if (!s) continue;
        BYTE *d = NULL;
        if (IMFSample_ConvertToContiguousBuffer(s, &p->part) == S_OK && IMFMediaBuffer_Lock(p->part, &d, NULL, &bytes) != S_OK) { IMFMediaBuffer_Release(p->part); p->part = NULL; }
        IMFSample_Release(s);
        if (!p->part) continue;
        p->data = (float *)d;
        p->left = bytes / 4 / (uint32_t)p->channels;
        /* A jump lands on an earlier point that can be decoded: leave out what is before. */
        double early = (p->target - when / 1e7) * p->rate;
        if (p->target > 0 && early >= 1) {
            uint32_t n = early < p->left ? (uint32_t)early : p->left;
            p->data += n * (uint32_t)p->channels; p->left -= n;
        }
        if (p->left) p->target = 0;
    }
    return p->left > 0;
}
/* Fills what the device has room for. False if the device is gone. */
static bool rvau_fill(rvau_play *p, float gain, float *peak, uint32_t *waiting) {
    if (!p->client || IAudioClient_GetCurrentPadding(p->client, waiting) != S_OK) return false;
    uint32_t space = p->room - *waiting;
    while (space && rvau_more(p)) {
        uint32_t n = p->left < space ? p->left : space;
        BYTE *to;
        if (!p->client || IAudioRenderClient_GetBuffer(p->out, n, &to) != S_OK) return false;
        float *o = (float *)to, *in = p->data;
        for (uint32_t i = 0; i < n; i++) {
            /* Slowly, as a sudden step can be heard. */
            p->gain += (gain - p->gain) * .002f;
            for (int c = 0; c < p->channels; c++) { float x = *in++; *peak = fmaxf(*peak, fabsf(x)); *o++ = x * p->gain; }
        }
        IAudioRenderClient_ReleaseBuffer(p->out, n, 0);
        p->data = in; p->left -= n; p->head += (double)n / p->rate;
        space -= n; *waiting += n;
    }
    return true;
}
static DWORD WINAPI rvau_main(void *arg) {
    (void)arg;
    rvau_play p = {0};
    HRESULT(WINAPI *start)(ULONG, DWORD) = NULL;
    HRESULT(WINAPI *stop)(void) = NULL;
    HRESULT(WINAPI *type)(IMFMediaType **) = NULL;
    HRESULT(WINAPI *open)(LPCWSTR, IMFAttributes *, IMFSourceReader **) = NULL;
    HMODULE mf = LoadLibraryExW(L"mfplat.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32), rw = LoadLibraryExW(L"mfreadwrite.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (mf && rw) {
        start = (void *)GetProcAddress(mf, "MFStartup"); stop = (void *)GetProcAddress(mf, "MFShutdown");
        type = (void *)GetProcAddress(mf, "MFCreateMediaType"); open = (void *)GetProcAddress(rw, "MFCreateSourceReaderFromURL");
    }
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    bool began = start && stop && type && open && start(MF_VERSION, MFSTARTUP_LITE) == S_OK, ok = false;
    IMFMediaType *want = NULL;
    double length = 0;
    if (began && open(rvau.path, NULL, &p.reader) == S_OK && type(&want) == S_OK) {
        IMFMediaType_SetGUID(want, &MF_MT_MAJOR_TYPE, &MFMediaType_Audio);
        IMFMediaType_SetGUID(want, &MF_MT_SUBTYPE, &MFAudioFormat_Float);
        IMFSourceReader_SetStreamSelection(p.reader, MF_SOURCE_READER_ALL_STREAMS, FALSE);
        IMFSourceReader_SetStreamSelection(p.reader, MF_SOURCE_READER_FIRST_AUDIO_STREAM, TRUE);
        PROPVARIANT v;
        memset(&v, 0, sizeof v);
        if (IMFSourceReader_GetPresentationAttribute(p.reader, MF_SOURCE_READER_MEDIASOURCE, &MF_PD_DURATION, &v) == S_OK && v.vt == VT_UI8) length = v.uhVal.QuadPart / 1e7;
        ok = IMFSourceReader_SetCurrentMediaType(p.reader, MF_SOURCE_READER_FIRST_AUDIO_STREAM, NULL, want) == S_OK &&
            CoCreateInstance(&CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL, &IID_IMMDeviceEnumerator, (void **)&p.all) == S_OK && rvau_format(&p);
    }
    if (want) IMFMediaType_Release(want);
    AcquireSRWLockExclusive(&rvau.lock);
    rvau.ok = ok; rvau.length = length;
    ReleaseSRWLockExclusive(&rvau.lock);
    SetEvent(rvau.ready);
    bool running = false;
    double looked = rvau_now(), at = 0;
    while (ok) {
        AcquireSRWLockExclusive(&rvau.lock);
        bool quit = rvau.quit, hold = rvau.paused || rvau.ended;
        double seek = rvau.seek;
        float gain = rvau.gain;
        rvau.seek = -1;
        ReleaseSRWLockExclusive(&rvau.lock);
        if (quit) break;
        if (seek >= 0) { rvau_go(&p, seek); at = seek; running = false; }
        float peak = 0;
        if (hold) {
            if (running && p.client) IAudioClient_Stop(p.client);
            running = false;
        } else {
            double now = rvau_now();
            uint32_t waiting = 0;
            if (now - looked > 1) {
                /* Follow the user to other headphones. */
                IMMDevice *dev;
                wchar_t *id = rvau_default(&p, &dev);
                if (dev) IMMDevice_Release(dev);
                if (id && (!p.device || wcscmp(id, p.device))) { rvau_open_device(&p); rvau_go(&p, at); running = false; }
                CoTaskMemFree(id);
                looked = now;
            }
            if (rvau_fill(&p, gain, &peak, &waiting)) {
                if (!running) running = IAudioClient_Start(p.client) == S_OK;
                at = fmax(0, p.head - (double)waiting / p.rate);
                if (p.done && !p.left && !waiting) {
                    IAudioClient_Stop(p.client);
                    running = false;
                    AcquireSRWLockExclusive(&rvau.lock);
                    if (rvau.seek < 0) { rvau.ended = true; at = fmax(at, rvau.length); }
                    ReleaseSRWLockExclusive(&rvau.lock);
                }
            } else {
                rvau_close_device(&p);
                running = false;
                if (now - looked > .3 && rvau_open_device(&p)) rvau_go(&p, at);
            }
        }
        AcquireSRWLockExclusive(&rvau.lock);
        if (rvau.seek < 0) { rvau.at = at; rvau.stamp = rvau_now(); }
        rvau.moving = running;
        if (peak > 0 || hold) rvau.level = peak;
        hold = rvau.paused || rvau.ended;
        ReleaseSRWLockExclusive(&rvau.lock);
        WaitForSingleObject(rvau.wake, hold ? INFINITE : 50);
    }
    rvau_drop(&p);
    rvau_close_device(&p);
    if (p.all) IMMDeviceEnumerator_Release(p.all);
    if (p.reader) IMFSourceReader_Release(p.reader);
    if (began) stop();
    CoUninitialize();
    return 0;
}

REV_API void rev_audio_stop(int line, int col) {
    (void)line; (void)col;
    if (rvau.thread) {
        AcquireSRWLockExclusive(&rvau.lock);
        rvau.quit = true;
        ReleaseSRWLockExclusive(&rvau.lock);
        SetEvent(rvau.wake);
        WaitForSingleObject(rvau.thread, INFINITE);
        CloseHandle(rvau.thread);
    }
    free(rvau.path);
    rvau.thread = NULL; rvau.path = NULL; rvau.quit = rvau.ended = rvau.ok = rvau.moving = false; rvau.paused = true;
    rvau.seek = -1; rvau.at = rvau.length = 0; rvau.level = 0;
}

typedef struct { rvm_tags tags; bool ok; } rvau_info;
/* What a file says about itself. Keeps the last answer, as its parts are asked for one by one. */
static rvau_info rvau_look(rev_str path) {
    static SRWLOCK lock = SRWLOCK_INIT;
    static rvau_info last;
    static wchar_t *name;
    static FILETIME time;
    rvau_info r = {0};
    wchar_t *w = rev_wide(path);
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!w || !GetFileAttributesExW(w, GetFileExInfoStandard, &a) || (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) { free(w); return r; }
    AcquireSRWLockExclusive(&lock);
    if (!name || wcscmp(name, w) || CompareFileTime(&time, &a.ftLastWriteTime)) {
        memset(&last, 0, sizeof last);
        HANDLE f = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        LARGE_INTEGER n;
        if (f != INVALID_HANDLE_VALUE) {
            HANDLE m = GetFileSizeEx(f, &n) && n.QuadPart > 0 ? CreateFileMappingW(f, NULL, PAGE_READONLY, 0, 0, NULL) : NULL;
            const uint8_t *d = m ? MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0) : NULL;
            if (d) { last.ok = rvm_read(d, (size_t)n.QuadPart, &last.tags); UnmapViewOfFile(d); }
            if (m) CloseHandle(m);
            CloseHandle(f);
        }
        free(name);
        name = w; w = NULL; time = a.ftLastWriteTime;
    }
    r = last;
    ReleaseSRWLockExclusive(&lock);
    free(w);
    return r;
}
REV_API rev_str rev_audio_info(rev_str path, rev_str what, int line, int col) {
    static const char *names[] = {"title", "artist", "album", "track", "seconds", "cover"};
    int k = 0;
    int64_t n = rev_str_len(what);
    while (k < 6 && ((int64_t)strlen(names[k]) != n || memcmp(names[k], rev_str_ptr(&what), (size_t)n))) k++;
    if (k == 6) rev_panic("audio_info knows title, artist, album, track, seconds and cover", line, col);
    rvau_info i = rvau_look(path);
    char num[32] = "";
    if (k == 3 && i.tags.track > 0) snprintf(num, sizeof num, "%lld", (long long)i.tags.track);
    if (k == 4 && i.tags.seconds > 0) snprintf(num, sizeof num, "%.0f", i.tags.seconds);
    if (k == 5 && i.tags.cover) return rev_copy("yes", 3);
    const char *s = k == 0 ? i.tags.title : k == 1 ? i.tags.artist : k == 2 ? i.tags.album : num;
    return rev_copy(s, (int64_t)strlen(s));
}

REV_API bool rev_audio_play(rev_str path, int line, int col) {
    wchar_t *w = rev_wide(path);
    rev_audio_stop(line, col);
    DWORD a = w ? GetFileAttributesW(w) : INVALID_FILE_ATTRIBUTES;
    /* Only files: Windows would also open web addresses. */
    if (a == INVALID_FILE_ATTRIBUTES || (a & FILE_ATTRIBUTE_DIRECTORY)) { free(w); return false; }
    rvau.path = w;
    rvau.paused = false;
    rvau.stamp = rvau_now();
    if (rvau_quiet()) {
        rvau_info i = rvau_look(path);
        rvau.length = i.tags.seconds; rvau.ok = i.ok; rvau.moving = i.ok;
        if (!i.ok) rev_audio_stop(line, col);
        return i.ok;
    }
    if (!rvau.wake) { rvau.wake = CreateEventW(NULL, FALSE, FALSE, NULL); rvau.ready = CreateEventW(NULL, FALSE, FALSE, NULL); }
    rvau.thread = CreateThread(NULL, 0, rvau_main, NULL, 0, NULL);
    if (rvau.thread) WaitForSingleObject(rvau.ready, INFINITE);
    if (rvau.ok) return true;
    rev_audio_stop(line, col);
    return false;
}
/* Call with the lock held. */
static double rvau_at(void) {
    double at = rvau.seek >= 0 ? rvau.seek : rvau.at;
    if (rvau.moving && !rvau.paused && !rvau.ended && rvau.seek < 0) at += rvau_now() - rvau.stamp;
    if (rvau.length > 0 && at >= rvau.length) { at = rvau.length; if (rvau_quiet()) { rvau.ended = true; rvau.at = at; } }
    return at;
}
REV_API double rev_audio_position(int line, int col) {
    (void)line; (void)col;
    AcquireSRWLockExclusive(&rvau.lock);
    double at = rvau_at();
    ReleaseSRWLockExclusive(&rvau.lock);
    return at;
}
REV_API double rev_audio_length(int line, int col) { (void)line; (void)col; return rvau.length; }
REV_API double rev_audio_level(int line, int col) {
    (void)line; (void)col;
    AcquireSRWLockExclusive(&rvau.lock);
    double v = rvau.level > 1 ? 1 : rvau.level;
    ReleaseSRWLockExclusive(&rvau.lock);
    return v;
}
REV_API bool rev_audio_ended(int line, int col) {
    rev_audio_position(line, col);
    AcquireSRWLockExclusive(&rvau.lock);
    bool v = rvau.ended;
    ReleaseSRWLockExclusive(&rvau.lock);
    return v;
}
REV_API bool rev_audio_playing(int line, int col) {
    rev_audio_position(line, col);
    AcquireSRWLockExclusive(&rvau.lock);
    bool v = rvau.ok && !rvau.paused && !rvau.ended;
    ReleaseSRWLockExclusive(&rvau.lock);
    return v;
}
REV_API void rev_audio_seek(double to, int line, int col) {
    (void)line; (void)col;
    if (!rvau.ok) return;
    if (!(to > 0)) to = 0;
    AcquireSRWLockExclusive(&rvau.lock);
    if (rvau.length > 0 && to > rvau.length) to = rvau.length;
    if (rvau_quiet()) { rvau.at = to; rvau.stamp = rvau_now(); } else rvau.seek = to;
    rvau.ended = false;
    ReleaseSRWLockExclusive(&rvau.lock);
    if (rvau.thread) SetEvent(rvau.wake);
}
REV_API void rev_audio_pause(int line, int col) {
    (void)line; (void)col;
    AcquireSRWLockExclusive(&rvau.lock);
    double at = rvau_at();
    if (rvau_quiet()) rvau.at = at;
    rvau.paused = true;
    ReleaseSRWLockExclusive(&rvau.lock);
    if (rvau.thread) SetEvent(rvau.wake);
}
REV_API void rev_audio_resume(int line, int col) {
    (void)line; (void)col;
    if (!rvau.ok) return;
    AcquireSRWLockExclusive(&rvau.lock);
    if (rvau.ended) { rvau.ended = false; rvau.at = 0; if (!rvau_quiet()) rvau.seek = 0; }
    if (rvau.paused || rvau_quiet()) rvau.stamp = rvau_now();
    rvau.paused = false;
    ReleaseSRWLockExclusive(&rvau.lock);
    if (rvau.thread) SetEvent(rvau.wake);
}
REV_API void rev_audio_volume(int64_t pct, int line, int col) {
    (void)line; (void)col;
    float g = (pct < 0 ? 0 : pct > 100 ? 100 : (float)pct) / 100;
    AcquireSRWLockExclusive(&rvau.lock);
    /* Loudness is not heard in a straight line. */
    rvau.gain = g * g;
    ReleaseSRWLockExclusive(&rvau.lock);
}
