/*
 * save_queue.h - crash-safe file replacement, off the game loop on ESP32.
 *
 * save_queue_write() copies the data and replaces <path> through
 * "<path>.tmp" + rename, so a power cut can never leave a half-written
 * character file. On the ESP32 the flash write itself runs in a background
 * task on core 0 (a LittleFS write takes 20-100 ms, long enough to stall
 * every player); elsewhere it happens immediately.
 */
#ifndef TIBIAESP_SAVE_QUEUE_H
#define TIBIAESP_SAVE_QUEUE_H

#include <stddef.h>

/* Start the background writer (ESP32 only; a no-op elsewhere). */
void save_queue_init(void);

/* Queue a complete new content for path. Returns 1 if it was accepted
 * (written, or queued for the writer task). */
int  save_queue_write(const char* path, const void* data, size_t len);

/* Block until every queued write has reached the file system. */
void save_queue_drain(void);

/* Number of writes still waiting for the background task. */
int  save_queue_pending(void);

/* Fast Win32 file/directory copy for world snapshots (returns -1 if unsupported). */
int  save_queue_copy_file(const char* src, const char* dst, int remove_if_missing);
int  save_queue_copy_dir_ext(const char* src_dir, const char* dst_dir, const char* ext);

#endif /* TIBIAESP_SAVE_QUEUE_H */
