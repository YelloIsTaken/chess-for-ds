// Minimal HTTP/1.1 client over an abstract byte stream (TLS on the DS, a
// memory buffer in tests). Supports keep-alive, chunked transfer encoding and
// newline-delimited JSON streams with timeouts.
#ifndef HTTP_H
#define HTTP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define HTTP_ERR     (-1)
#define HTTP_TIMEOUT (-2)
#define HTTP_EOF     (-3)

typedef struct {
    // >0 bytes read, 0 = connection closed, <0 = error. May block.
    int (*read)(void *ctx, uint8_t *buf, int len);
    // Writes everything; returns len or <0 on error.
    int (*write)(void *ctx, const uint8_t *buf, int len);
    // >0 data available, 0 timeout, <0 error. timeout_ms < 0 = wait forever.
    int (*wait)(void *ctx, int timeout_ms);
    void *ctx;
} Stream;

typedef struct {
    Stream *s;
    uint8_t raw[2048];
    int pos, len;

    int status;
    bool chunked;
    long content_length;  // -1 if unknown
    bool conn_close;
    bool done;            // body fully read

    // chunked decoder state
    int cstate;
    unsigned long remaining;

    // line reader
    char *line;
    int line_cap, line_len, scan, consume;

    char content_type[64];
} HttpResp;

// Sends a request. extra_headers may be NULL or "Name: value\r\n..." lines.
int http_send(Stream *s, const char *method, const char *host, const char *path,
              const char *extra_headers, const char *content_type,
              const char *body, size_t body_len);

// Reads status line and headers. Returns the status code or <0.
int http_read_headers(HttpResp *r, Stream *s, int timeout_ms);

// Reads decoded body bytes. Returns >0, 0 at end of body, or HTTP_TIMEOUT/ERR.
int http_read_body(HttpResp *r, uint8_t *out, int max, int timeout_ms);

// Reads the whole body into a malloc'd NUL-terminated buffer (max bytes).
// Returns length or <0.
long http_read_all(HttpResp *r, char **out, size_t max, int timeout_ms);

// Line reader for ndjson streams. The caller supplies a buffer once with
// http_set_line_buffer(). Returns line length (line NUL-terminated in *out),
// HTTP_TIMEOUT, HTTP_EOF or HTTP_ERR.
void http_set_line_buffer(HttpResp *r, char *buf, int cap);
int http_read_line(HttpResp *r, char **out, int timeout_ms);

// Reads and discards the rest of the body so the connection can be reused.
bool http_drain(HttpResp *r, int timeout_ms);

// Appends "key=value&" with form URL encoding. Returns new length.
size_t form_add(char *buf, size_t cap, const char *key, const char *value);

#endif
