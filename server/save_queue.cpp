/*
 * save_queue.cpp - see save_queue.h
 */
#include "save_queue.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(ESP_PLATFORM)
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <esp_heap_caps.h>
#define SAVE_QUEUE_ASYNC 1
#endif

#define SAVE_PATH_CAPACITY 160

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
    /* rename() does not replace an existing file on Windows */
    remove(path);
    return rename(tmp, path) == 0;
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

#endif
