/*
 * save_queue.cpp - see save_queue.h
 */
#include "save_queue.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <direct.h>
#endif

#if defined(ESP_PLATFORM)
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <esp_heap_caps.h>
#define SAVE_QUEUE_ASYNC 1
#elif defined(_WIN32)
#define SAVE_QUEUE_WIN32_ASYNC 1
#endif

#if defined(ESP_PLATFORM) || defined(ARDUINO) || defined(ESP32)
#define SAVE_PATH_CAPACITY 192
#else
#define SAVE_PATH_CAPACITY 512
#endif

/* Write data to path + ".tmp", then move it over path. */
static int replace_file(const char* path, const void* data, size_t len)
{
    char tmp[SAVE_PATH_CAPACITY + 8];
    int n = snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    if (n <= 0 || n >= (int)sizeof(tmp)) {
        return 0;
    }
    FILE* f = fopen(tmp, "wb");
    if (!f) {
        return 0;
    }
    int ok = len == 0 || fwrite(data, 1, len, f) == len;
    if (fclose(f) != 0) {
        ok = 0;
    }
    if (!ok) {
        remove(tmp);
        return 0;
    }
#if defined(_WIN32)
    return MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING) != 0;
#else
    return rename(tmp, path) == 0;
#endif
}

#ifdef SAVE_QUEUE_ASYNC

struct SaveJob {
    char path[SAVE_PATH_CAPACITY];
    uint8_t* data;
    size_t len;
};

static QueueHandle_t g_jobs = 0;
static volatile int g_pending = 0;

static void writer_task(void* param)
{
    (void)param;
    SaveJob job;
    for (;;) {
        if (xQueueReceive(g_jobs, &job, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        if (!replace_file(job.path, job.data, job.len)) {
            printf("[SAVE] writing %s failed\n", job.path);
        }
        heap_caps_free(job.data);
        __atomic_sub_fetch(&g_pending, 1, __ATOMIC_SEQ_CST);
    }
}

void save_queue_init(void)
{
    if (g_jobs) {
        return;
    }
    g_jobs = xQueueCreate(16, sizeof(SaveJob));
    if (g_jobs) {
        xTaskCreatePinnedToCore(writer_task, "save_writer", 4096, 0, 3, 0, 0);
    }
}

int save_queue_write(const char* path, const void* data, size_t len)
{
    if (!g_jobs || strlen(path) >= SAVE_PATH_CAPACITY) {
        return replace_file(path, data, len);
    }
    SaveJob job;
    snprintf(job.path, sizeof(job.path), "%s", path);
    job.len = len;
    job.data = (uint8_t*)heap_caps_malloc(len ? len : 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!job.data) {
        job.data = (uint8_t*)malloc(len ? len : 1);
    }
    if (!job.data) {
        return replace_file(path, data, len);
    }
    memcpy(job.data, data, len);
    __atomic_add_fetch(&g_pending, 1, __ATOMIC_SEQ_CST);
    if (xQueueSend(g_jobs, &job, 0) != pdTRUE) {
        /* queue full: fall back to a direct write rather than lose it */
        __atomic_sub_fetch(&g_pending, 1, __ATOMIC_SEQ_CST);
        int ok = replace_file(path, data, len);
        heap_caps_free(job.data);
        return ok;
    }
    return 1;
}

void save_queue_drain(void)
{
    while (g_pending > 0) {
        vTaskDelay(pdMS_TO_TICKS(2));
    }
}

int save_queue_pending(void)
{
    return g_pending;
}

int save_queue_copy_file(const char* src, const char* dst, int remove_if_missing)
{
    (void)src;
    (void)dst;
    (void)remove_if_missing;
    return -1;
}

int save_queue_copy_dir_ext(const char* src_dir, const char* dst_dir, const char* ext)
{
    (void)src_dir;
    (void)dst_dir;
    (void)ext;
    return -1;
}

#elif defined(SAVE_QUEUE_WIN32_ASYNC)

#define SAVE_WIN32_WORKERS 8
#define SAVE_WIN32_QCAP    512

struct WinSaveJob {
    uint8_t op; /* 0 = atomic write, 1 = copy, 2 = hardlink-or-copy, 3 = delete */
    char path[SAVE_PATH_CAPACITY];
    char src_path[SAVE_PATH_CAPACITY];
    uint8_t* data;
    size_t len;
};

struct WinSaveWorker {
    CRITICAL_SECTION cs;
    HANDLE sem;
    HANDLE thread;
    WinSaveJob* ring;
    int head;
    int tail;
    int count;
};

static WinSaveWorker    g_win_workers[SAVE_WIN32_WORKERS];
static CRITICAL_SECTION g_win_state_cs;
static HANDLE           g_win_empty_ev = 0;
static volatile LONG    g_win_pending = 0;
static int              g_win_inited = 0;

static unsigned win_hash_path(const char* s)
{
    uint32_t h = 2166136261u;
    if (s) {
        for (; *s; ++s) {
            h ^= (uint8_t)*s;
            h *= 16777619u;
        }
    }
    return (unsigned)(h ^ (h >> 16)) & (SAVE_WIN32_WORKERS - 1u);
}

static int replace_file_win32(const char* path, const void* data, size_t len)
{
    char tmp[SAVE_PATH_CAPACITY + 8];
    int n = snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    if (n <= 0 || n >= (int)sizeof(tmp)) {
        return 0;
    }
    HANDLE h = CreateFileA(tmp, GENERIC_WRITE, 0, 0, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, 0);
    if (h == INVALID_HANDLE_VALUE) {
        return 0;
    }
    int ok = 1;
    const uint8_t* p = (const uint8_t*)data;
    size_t rem = len;
    while (rem > 0) {
        DWORD chunk = rem > 0x100000u ? 0x100000u : (DWORD)rem;
        DWORD written = 0;
        if (!WriteFile(h, p, chunk, &written, 0) || written != chunk) {
            ok = 0;
            break;
        }
        p += written;
        rem -= (size_t)written;
    }
    if (!CloseHandle(h)) {
        ok = 0;
    }
    if (!ok) {
        DeleteFileA(tmp);
        return 0;
    }
    for (int attempt = 0; attempt < 4; ++attempt) {
        if (MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING) != 0) {
            return 1;
        }
        DWORD err = GetLastError();
        if (err != ERROR_SHARING_VIOLATION && err != ERROR_ACCESS_DENIED) {
            break;
        }
        Sleep(2);
    }
    DeleteFileA(tmp);
    return 0;
}

static DWORD WINAPI win_save_worker_proc(LPVOID param)
{
    WinSaveWorker* w = (WinSaveWorker*)param;
    for (;;) {
        WaitForSingleObject(w->sem, INFINITE);
        WinSaveJob job;
        int has_job = 0;
        EnterCriticalSection(&w->cs);
        if (w->count > 0) {
            job = w->ring[w->head];
            w->head = (w->head + 1) & (SAVE_WIN32_QCAP - 1);
            --w->count;
            has_job = 1;
        }
        LeaveCriticalSection(&w->cs);
        if (!has_job) continue;

        if (job.op == 3u) {
            DeleteFileA(job.path);
        } else if (job.op == 1u || job.op == 2u) {
            int linked = 0;
            if (job.op == 2u) {
                if (CreateHardLinkA(job.path, job.src_path, 0) != 0) {
                    linked = 1;
                }
            }
            if (!linked) {
                for (int attempt = 0; attempt < 4; ++attempt) {
                    if (CopyFileA(job.src_path, job.path, FALSE) != 0) {
                        break;
                    }
                    DWORD err = GetLastError();
                    if (err != ERROR_SHARING_VIOLATION && err != ERROR_ACCESS_DENIED) {
                        break;
                    }
                    Sleep(2);
                }
            }
        } else {
            if (!replace_file_win32(job.path, job.data, job.len)) {
                printf("[SAVE] writing %s failed\n", job.path);
            }
            if (job.data) {
                free(job.data);
            }
        }

        EnterCriticalSection(&g_win_state_cs);
        if (--g_win_pending == 0) {
            SetEvent(g_win_empty_ev);
        }
        LeaveCriticalSection(&g_win_state_cs);
    }
    return 0;
}

void save_queue_init(void)
{
    if (g_win_inited) return;
    InitializeCriticalSection(&g_win_state_cs);
    g_win_empty_ev = CreateEventA(0, TRUE, TRUE, 0);
    g_win_pending = 0;
    for (int i = 0; i < SAVE_WIN32_WORKERS; ++i) {
        WinSaveWorker* w = &g_win_workers[i];
        InitializeCriticalSection(&w->cs);
        w->sem = CreateSemaphoreA(0, 0, SAVE_WIN32_QCAP, 0);
        w->ring = (WinSaveJob*)calloc(SAVE_WIN32_QCAP, sizeof(WinSaveJob));
        w->head = 0;
        w->tail = 0;
        w->count = 0;
        w->thread = CreateThread(0, 0, win_save_worker_proc, w, 0, 0);
    }
    g_win_inited = 1;
}

static int win_enqueue_job(unsigned wi, const WinSaveJob* job)
{
    WinSaveWorker* w = &g_win_workers[wi];
    if (!w->ring || !w->sem || !w->thread) {
        return 0;
    }
    for (;;) {
        EnterCriticalSection(&w->cs);
        if (w->count < SAVE_WIN32_QCAP) {
            w->ring[w->tail] = *job;
            w->tail = (w->tail + 1) & (SAVE_WIN32_QCAP - 1);
            ++w->count;
            EnterCriticalSection(&g_win_state_cs);
            if (g_win_pending == 0) {
                ResetEvent(g_win_empty_ev);
            }
            ++g_win_pending;
            LeaveCriticalSection(&g_win_state_cs);
            LeaveCriticalSection(&w->cs);
            ReleaseSemaphore(w->sem, 1, 0);
            return 1;
        }
        LeaveCriticalSection(&w->cs);
        Sleep(1);
    }
}

int save_queue_write(const char* path, const void* data, size_t len)
{
    if (!path || strlen(path) >= SAVE_PATH_CAPACITY) {
        return replace_file(path, data, len);
    }
    if (!g_win_inited) {
        save_queue_init();
    }
    WinSaveJob job;
    memset(&job, 0, sizeof(job));
    job.op = 0u;
    snprintf(job.path, sizeof(job.path), "%s", path);
    job.len = len;
    job.data = (uint8_t*)malloc(len ? len : 1);
    if (!job.data) {
        save_queue_drain();
        return replace_file_win32(path, data, len);
    }
    if (len > 0 && data) {
        memcpy(job.data, data, len);
    }
    unsigned wi = win_hash_path(path);
    if (!win_enqueue_job(wi, &job)) {
        free(job.data);
        return replace_file_win32(path, data, len);
    }
    return 1;
}

void save_queue_drain(void)
{
    if (!g_win_inited || !g_win_empty_ev) return;
    WaitForSingleObject(g_win_empty_ev, INFINITE);
}

int save_queue_pending(void)
{
    return (int)g_win_pending;
}

int save_queue_copy_file(const char* src, const char* dst, int remove_if_missing)
{
    if (!src || !dst) return 0;
    if (CopyFileA(src, dst, FALSE) != 0) {
        return 1;
    }
    DWORD err = GetLastError();
    if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
        if (remove_if_missing) {
            DeleteFileA(dst);
        }
        return 0;
    }
    return -1;
}

int save_queue_copy_dir_ext(const char* src_dir, const char* dst_dir, const char* ext)
{
    if (!src_dir || !dst_dir || !ext) return 0;
    if (!g_win_inited) {
        save_queue_init();
    }
    save_queue_drain();
    _mkdir(dst_dir);

    /* Clear old files matching ext or .tmp in dst_dir in parallel */
    char pat[SAVE_PATH_CAPACITY];
    WIN32_FIND_DATAA fd;
    int cleared = 0;
    snprintf(pat, sizeof(pat), "%s/*", dst_dir);
    HANDLE fh = FindFirstFileA(pat, &fd);
    if (fh != INVALID_HANDLE_VALUE) {
        do {
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) continue;
            const char* dot = strrchr(fd.cFileName, '.');
            if (dot && (strcmp(dot, ext) == 0 || strcmp(dot, ".tmp") == 0)) {
                WinSaveJob djob;
                memset(&djob, 0, sizeof(djob));
                djob.op = 3u;
                int n = snprintf(djob.path, sizeof(djob.path), "%s/%s", dst_dir, fd.cFileName);
                if (n > 0 && n < (int)sizeof(djob.path)) {
                    win_enqueue_job(win_hash_path(djob.path), &djob);
                    ++cleared;
                }
            }
        } while (FindNextFileA(fh, &fd));
        FindClose(fh);
    }
    if (cleared > 0) {
        save_queue_drain();
    }

    /* .dat player/house/floor files are ALWAYS atomically replaced via .tmp + MoveFileExA
     * (copy-on-write, never modified in-place), so NTFS hardlinks are 100% crash-safe,
     * immutable, and ~50x faster than copying + Defender-scanning 1,000 new files! */
    uint8_t copy_op = (strcmp(ext, ".dat") == 0) ? 2u : 1u;
    int copied = 0;
    snprintf(pat, sizeof(pat), "%s/*%s", src_dir, ext);
    fh = FindFirstFileA(pat, &fd);
    if (fh != INVALID_HANDLE_VALUE) {
        do {
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) continue;
            const char* dot = strrchr(fd.cFileName, '.');
            if (!dot || strcmp(dot, ext) != 0) continue;
            WinSaveJob job;
            memset(&job, 0, sizeof(job));
            job.op = copy_op;
            int ns = snprintf(job.src_path, sizeof(job.src_path), "%s/%s", src_dir, fd.cFileName);
            int nd = snprintf(job.path, sizeof(job.path), "%s/%s", dst_dir, fd.cFileName);
            if (ns > 0 && ns < (int)sizeof(job.src_path) &&
                nd > 0 && nd < (int)sizeof(job.path)) {
                unsigned wi = win_hash_path(job.path);
                if (win_enqueue_job(wi, &job)) {
                    ++copied;
                }
            }
        } while (FindNextFileA(fh, &fd));
        FindClose(fh);
    }
    save_queue_drain();
    return copied;
}

#else

void save_queue_init(void)
{
}

int save_queue_write(const char* path, const void* data, size_t len)
{
    return replace_file(path, data, len);
}

void save_queue_drain(void)
{
}

int save_queue_pending(void)
{
    return 0;
}

int save_queue_copy_file(const char* src, const char* dst, int remove_if_missing)
{
    (void)src;
    (void)dst;
    (void)remove_if_missing;
    return -1;
}

int save_queue_copy_dir_ext(const char* src_dir, const char* dst_dir, const char* ext)
{
    (void)src_dir;
    (void)dst_dir;
    (void)ext;
    return -1;
}

#endif
