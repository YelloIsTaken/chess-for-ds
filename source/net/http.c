#include "http.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int http_send(Stream *s, const char *method, const char *host, const char *path,
              const char *extra_headers, const char *content_type,
              const char *body, size_t body_len)
{
    char hdr[1024];
    int n = snprintf(hdr, sizeof(hdr),
                     "%s %s HTTP/1.1\r\n"
                     "Host: %s\r\n"
                     "User-Agent: ChessDS/1.0 (Nintendo DS homebrew)\r\n"
                     "Accept: application/json, application/x-ndjson\r\n"
                     "Connection: keep-alive\r\n"
                     "%s",
                     method, path, host, extra_headers ? extra_headers : "");
    if (n < 0 || n >= (int)sizeof(hdr) - 64)
        return HTTP_ERR;
    if (body) {
        n += snprintf(hdr + n, sizeof(hdr) - (size_t)n,
                      "Content-Type: %s\r\nContent-Length: %u\r\n",
                      content_type ? content_type : "application/x-www-form-urlencoded",
                      (unsigned)body_len);
    } else if (!strcmp(method, "POST")) {
        n += snprintf(hdr + n, sizeof(hdr) - (size_t)n, "Content-Length: 0\r\n");
    }
    n += snprintf(hdr + n, sizeof(hdr) - (size_t)n, "\r\n");
    if (s->write(s->ctx, (const uint8_t *)hdr, n) != n)
        return HTTP_ERR;
    if (body && body_len) {
        if (s->write(s->ctx, (const uint8_t *)body, (int)body_len) != (int)body_len)
            return HTTP_ERR;
    }
    return 0;
}

// Ensures at least one raw byte is buffered.
static int fill(HttpResp *r, int timeout_ms)
{
    if (r->pos < r->len)
        return 1;
    if (timeout_ms >= 0) {
        int w = r->s->wait(r->s->ctx, timeout_ms);
        if (w == 0)
            return HTTP_TIMEOUT;
        if (w < 0)
            return HTTP_ERR;
    }
    int n = r->s->read(r->s->ctx, r->raw, sizeof(r->raw));
    if (n == 0)
        return HTTP_EOF;
    if (n < 0)
        return HTTP_ERR;
    r->pos = 0;
    r->len = n;
    return 1;
}

static bool header_is(const char *line, const char *name, const char **value)
{
    size_t n = strlen(name);
    if (strncasecmp(line, name, n) || line[n] != ':')
        return false;
    const char *v = line + n + 1;
    while (*v == ' ')
        v++;
    *value = v;
    return true;
}

int http_read_headers(HttpResp *r, Stream *s, int timeout_ms)
{
    // Raw bytes already buffered (keep-alive) and the line buffer survive.
    if (r->s != s) {
        r->pos = r->len = 0;
    }
    r->s = s;
    r->status = 0;
    r->chunked = false;
    r->content_length = -1;
    r->conn_close = false;
    r->done = false;
    r->cstate = 0;
    r->remaining = 0;
    r->line_len = r->scan = r->consume = 0;
    r->content_type[0] = 0;

    char hdr[512];
    int hl = 0;
    bool first = true;
    while (1) {
        int f = fill(r, timeout_ms);
        if (f < 0)
            return f == HTTP_EOF ? HTTP_ERR : f;
        char c = (char)r->raw[r->pos++];
        if (c == '\r')
            continue;
        if (c != '\n') {
            if (hl < (int)sizeof(hdr) - 1)
                hdr[hl++] = c;
            continue;
        }
        hdr[hl] = 0;
        if (hl == 0) {
            if (first)
                continue; // stray blank line before the status line
            break;        // end of headers
        }
        const char *v;
        if (first) {
            // "HTTP/1.1 200 OK"
            const char *sp = strchr(hdr, ' ');
            if (strncmp(hdr, "HTTP/", 5) || !sp)
                return HTTP_ERR;
            r->status = atoi(sp + 1);
            if (strncmp(hdr, "HTTP/1.0", 8) == 0)
                r->conn_close = true;
            first = false;
        } else if (header_is(hdr, "Content-Length", &v)) {
            r->content_length = atol(v);
        } else if (header_is(hdr, "Transfer-Encoding", &v)) {
            if (strstr(v, "chunked"))
                r->chunked = true;
        } else if (header_is(hdr, "Connection", &v)) {
            if (!strncasecmp(v, "close", 5))
                r->conn_close = true;
            else if (!strncasecmp(v, "keep-alive", 10))
                r->conn_close = false;
        } else if (header_is(hdr, "Content-Type", &v)) {
            snprintf(r->content_type, sizeof(r->content_type), "%s", v);
        }
        hl = 0;
    }
    if (r->chunked)
        r->content_length = -1;
    r->remaining = r->content_length >= 0 ? (unsigned long)r->content_length : 0;
    if (!r->chunked && r->content_length == 0)
        r->done = true;
    if (r->status == 204 || r->status == 304)
        r->done = true;
    if (!r->chunked && r->content_length < 0)
        r->conn_close = true; // body ends when the connection closes
    return r->status;
}

enum { CH_SIZE, CH_EXT, CH_SIZE_LF, CH_DATA, CH_DATA_CR, CH_DATA_LF, CH_TRAIL_START, CH_TRAIL_LINE,
       CH_TRAIL_LF };

int http_read_body(HttpResp *r, uint8_t *out, int max, int timeout_ms)
{
    while (1) {
        if (r->done)
            return 0;
        int f;
        if (!r->chunked) {
            f = fill(r, timeout_ms);
            if (f == HTTP_EOF && r->content_length < 0) {
                r->done = true;
                return 0;
            }
            if (f < 0)
                return f == HTTP_EOF ? HTTP_ERR : f;
            int n = r->len - r->pos;
            if (n > max)
                n = max;
            if (r->content_length >= 0 && (unsigned long)n > r->remaining)
                n = (int)r->remaining;
            memcpy(out, r->raw + r->pos, (size_t)n);
            r->pos += n;
            if (r->content_length >= 0) {
                r->remaining -= (unsigned long)n;
                if (r->remaining == 0)
                    r->done = true;
            }
            return n;
        }

        f = fill(r, timeout_ms);
        if (f < 0)
            return f == HTTP_EOF ? HTTP_ERR : f;

        if (r->cstate == CH_DATA) {
            int n = r->len - r->pos;
            if (n > max)
                n = max;
            if ((unsigned long)n > r->remaining)
                n = (int)r->remaining;
            memcpy(out, r->raw + r->pos, (size_t)n);
            r->pos += n;
            r->remaining -= (unsigned long)n;
            if (r->remaining == 0)
                r->cstate = CH_DATA_CR;
            return n;
        }

        char c = (char)r->raw[r->pos++];
        switch (r->cstate) {
            case CH_SIZE:
                if (isxdigit((unsigned char)c)) {
                    int v = isdigit((unsigned char)c) ? c - '0' : (tolower((unsigned char)c) - 'a' + 10);
                    r->remaining = r->remaining * 16 + (unsigned long)v;
                    break;
                }
                if (c == ';' || c == ' ') {
                    r->cstate = CH_EXT;
                    break;
                }
                __attribute__((fallthrough));
            case CH_EXT:
                if (c == '\r') {
                    r->cstate = CH_SIZE_LF;
                    break;
                }
                if (c != '\n')
                    break;
                __attribute__((fallthrough));
            case CH_SIZE_LF:
                if (c != '\n')
                    return HTTP_ERR;
                if (r->remaining == 0)
                    r->cstate = CH_TRAIL_START;
                else
                    r->cstate = CH_DATA;
                break;
            case CH_DATA_CR:
                if (c == '\r') {
                    r->cstate = CH_DATA_LF;
                    break;
                }
                __attribute__((fallthrough)); // tolerate a bare \n
            case CH_DATA_LF:
                if (c != '\n')
                    return HTTP_ERR;
                r->cstate = CH_SIZE;
                r->remaining = 0;
                break;
            case CH_TRAIL_START:
                if (c == '\r') {
                    r->cstate = CH_TRAIL_LF;
                } else if (c == '\n') {
                    r->done = true;
                } else {
                    r->cstate = CH_TRAIL_LINE;
                }
                break;
            case CH_TRAIL_LINE:
                if (c == '\n')
                    r->cstate = CH_TRAIL_START;
                break;
            case CH_TRAIL_LF:
                if (c == '\n')
                    r->done = true;
                else
                    r->cstate = CH_TRAIL_LINE;
                break;
        }
    }
}

long http_read_all(HttpResp *r, char **out, size_t max, int timeout_ms)
{
    size_t cap = 4096, len = 0;
    char *buf = malloc(cap);
    if (!buf)
        return HTTP_ERR;
    while (1) {
        if (len + 1024 + 1 > cap) {
            if (cap >= max) {
                free(buf);
                return HTTP_ERR;
            }
            cap *= 2;
            if (cap > max)
                cap = max;
            char *nb = realloc(buf, cap);
            if (!nb) {
                free(buf);
                return HTTP_ERR;
            }
            buf = nb;
        }
        int n = http_read_body(r, (uint8_t *)buf + len, (int)(cap - len - 1), timeout_ms);
        if (n == 0)
            break;
        if (n < 0) {
            free(buf);
            return n;
        }
        len += (size_t)n;
    }
    buf[len] = 0;
    *out = buf;
    return (long)len;
}

void http_set_line_buffer(HttpResp *r, char *buf, int cap)
{
    r->line = buf;
    r->line_cap = cap;
    r->line_len = r->scan = r->consume = 0;
}

int http_read_line(HttpResp *r, char **out, int timeout_ms)
{
    if (!r->line)
        return HTTP_ERR;
    if (r->consume) {
        memmove(r->line, r->line + r->consume, (size_t)(r->line_len - r->consume));
        r->line_len -= r->consume;
        r->consume = 0;
        r->scan = 0;
    }
    while (1) {
        for (; r->scan < r->line_len; r->scan++) {
            if (r->line[r->scan] == '\n') {
                int n = r->scan;
                r->line[n] = 0;
                r->consume = n + 1;
                if (n > 0 && r->line[n - 1] == '\r')
                    r->line[--n] = 0;
                *out = r->line;
                return n;
            }
        }
        if (r->line_len >= r->line_cap - 1) {
            // Line too long: drop it
            r->line_len = 0;
            r->scan = 0;
        }
        int n = http_read_body(r, (uint8_t *)r->line + r->line_len, r->line_cap - 1 - r->line_len,
                               timeout_ms);
        if (n > 0) {
            r->line_len += n;
            continue;
        }
        if (n == 0) {
            if (r->line_len > 0) {
                r->line[r->line_len] = 0;
                r->consume = r->line_len;
                *out = r->line;
                return r->line_len;
            }
            return HTTP_EOF;
        }
        return n;
    }
}

bool http_drain(HttpResp *r, int timeout_ms)
{
    uint8_t tmp[256];
    while (1) {
        int n = http_read_body(r, tmp, sizeof(tmp), timeout_ms);
        if (n == 0)
            return true;
        if (n < 0)
            return false;
    }
}

size_t form_add(char *buf, size_t cap, const char *key, const char *value)
{
    size_t len = strlen(buf);
    const char *parts[2] = { key, value };
    if (len && len < cap - 1)
        buf[len++] = '&';
    for (int p = 0; p < 2; p++) {
        for (const char *c = parts[p]; *c && len + 4 < cap; c++) {
            unsigned char ch = (unsigned char)*c;
            if (isalnum(ch) || ch == '-' || ch == '_' || ch == '.' || ch == '~') {
                buf[len++] = (char)ch;
            } else {
                static const char hex[] = "0123456789ABCDEF";
                buf[len++] = '%';
                buf[len++] = hex[ch >> 4];
                buf[len++] = hex[ch & 15];
            }
        }
        if (p == 0 && len < cap - 1)
            buf[len++] = '=';
    }
    buf[len] = 0;
    return len;
}
