// WiFi association and TLS connections (DS specific).
#ifndef CONN_H
#define CONN_H

#include <stdbool.h>
#include <stddef.h>

#include <mbedtls/ssl.h>

#include "http.h"

// --- WiFi ---------------------------------------------------------------------
typedef void (*ProgressFn)(const char *msg);
// Connects to ssid/password if given, otherwise to the access points saved
// in the console's WiFi settings (DSi: including WPA2 slots 4-6).
bool wifi_connect(const char *ssid, const char *password, ProgressFn progress,
                  char *err, size_t errlen);
bool wifi_is_connected(void);

// --- TLS ------------------------------------------------------------------------
typedef struct {
    int fd;
    bool open;
    mbedtls_ssl_context ssl;
    Stream stream;
    HttpResp resp;
    char host[64];
} Conn;

// Loads CA certificates and seeds the RNG. allow_bad_clock: accept
// certificates that look expired/not yet valid (for consoles with a wrong
// clock; the chain itself is still verified).
bool tls_init(bool allow_bad_clock, char *err, size_t errlen);
void conn_init(Conn *c);
bool conn_open(Conn *c, const char *host, const char *port, char *err, size_t errlen);
void conn_close(Conn *c);

#endif
