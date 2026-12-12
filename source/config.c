#include "config.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform.h"

Config cfg;

static char *trim(char *s)
{
    while (isspace((unsigned char)*s))
        s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1]))
        *--e = 0;
    return s;
}

static void copy(char *dst, size_t n, const char *src)
{
    snprintf(dst, n, "%s", src);
}

static bool truthy(const char *v)
{
    return !strcmp(v, "1") || !strcasecmp(v, "true") || !strcasecmp(v, "yes") || !strcasecmp(v, "on");
}

static void parse(char *text, void (*cb)(const char *k, const char *v))
{
    char *save = NULL;
    for (char *line = strtok_r(text, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        char *l = trim(line);
        if (!*l || *l == '#' || *l == ';' || *l == '[')
            continue;
        char *eq = strchr(l, '=');
        if (!eq)
            continue;
        *eq = 0;
        cb(trim(l), trim(eq + 1));
    }
}

static void config_kv(const char *k, const char *v)
{
    if (!strcasecmp(k, "token"))
        copy(cfg.token, sizeof(cfg.token), v);
    else if (!strcasecmp(k, "ssid"))
        copy(cfg.ssid, sizeof(cfg.ssid), v);
    else if (!strcasecmp(k, "password") || !strcasecmp(k, "psk"))
        copy(cfg.password, sizeof(cfg.password), v);
    else if (!strcasecmp(k, "ignore_cert_dates"))
        cfg.ignore_cert_dates = truthy(v);
    else if (!strcasecmp(k, "friends"))
        copy(cfg.friends, sizeof(cfg.friends), v);
}

static void settings_kv(const char *k, const char *v)
{
    if (!strcmp(k, "cpu_level"))
        cfg.cpu_level = atoi(v);
    else if (!strcmp(k, "cpu_color"))
        cfg.cpu_color = atoi(v);
    else if (!strcmp(k, "seek_preset"))
        cfg.seek_preset = atoi(v);
    else if (!strcmp(k, "seek_rated"))
        cfg.seek_rated = truthy(v);
    else if (!strcmp(k, "last_opponent"))
        copy(cfg.last_opponent, sizeof(cfg.last_opponent), v);
}

void config_load(void)
{
    memset(&cfg, 0, sizeof(cfg));
    cfg.cpu_level = 3;
    cfg.cpu_color = 0;
    cfg.seek_preset = 0;

    char *text = file_read_all("/chessds/config.ini", NULL);
    if (text) {
        cfg.file_found = true;
        parse(text, config_kv);
        free(text);
    }
    text = file_read_all("/chessds/settings.ini", NULL);
    if (text) {
        parse(text, settings_kv);
        free(text);
    }
    if (cfg.cpu_level < 1 || cfg.cpu_level > 8)
        cfg.cpu_level = 3;
    if (cfg.cpu_color < 0 || cfg.cpu_color > 2)
        cfg.cpu_color = 0;
}

void settings_save(void)
{
    char buf[256];
    int n = snprintf(buf, sizeof(buf),
                     "# Written by ChessDS\n"
                     "cpu_level=%d\ncpu_color=%d\nseek_preset=%d\nseek_rated=%d\nlast_opponent=%s\n",
                     cfg.cpu_level, cfg.cpu_color, cfg.seek_preset, cfg.seek_rated ? 1 : 0,
                     cfg.last_opponent);
    file_write_all("/chessds/settings.ini", buf, (size_t)n);
}
