// /chessds/config.ini (written by the user on a PC) and
// /chessds/settings.ini (written by the app).
#ifndef CONFIG_H
#define CONFIG_H

#include <stdbool.h>

typedef struct {
    // config.ini
    char token[128];
    char ssid[33];
    char password[65];
    bool ignore_cert_dates;
    char friends[256];   // comma separated usernames
    bool file_found;

    // settings.ini
    int cpu_level;
    int cpu_color;       // 0 white, 1 black, 2 random
    int seek_preset;
    bool seek_rated;
    char last_opponent[32];
} Config;

extern Config cfg;

void config_load(void);
void settings_save(void);

#endif
