// Hardware glue: timing, frame pacing, entropy collection, file helpers.
#ifndef PLATFORM_H
#define PLATFORM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void platform_init(void);
// Lid handling: call once per VBlank from the main thread. When the lid stays
// closed it puts the console to sleep and returns after it is opened again.
void platform_lid_check(void);

uint32_t now_ms(void);          // milliseconds since boot (VBlank based)
void frame_wait(void);          // yield to other threads until next VBlank
void sleep_ms(uint32_t ms);     // yields while sleeping

// Mix unpredictable data (timer jitter, touch noise...) into the entropy pool.
void entropy_stir(void);
// Fill buf with bytes derived from the entropy pool. Used by Mbed TLS.
void entropy_get(uint8_t *buf, size_t len);
uint32_t random_u32(void);

bool fs_available(void);
// Reads a whole file into a malloc'd, NUL-terminated buffer. Tries the path
// as given and under sd:/ and fat:/.
char *file_read_all(const char *path, size_t *len_out);
bool file_write_all(const char *path, const void *data, size_t len);

bool is_dsi(void);

#endif
