// Host-side tests for the JSON tokenizer and the HTTP client using a fake
// stream that returns data in small, awkward pieces.
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "../source/net/json.h"
#include "../source/net/http.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

typedef struct { const char *data; size_t len, pos; int piece; int timeouts_left; } Fake;
static int f_read(void *c, uint8_t *b, int len)
{
    Fake *f = c;
    if (f->pos >= f->len) return 0;
    int n = f->piece; if (n > len) n = len;
    if ((size_t)n > f->len - f->pos) n = (int)(f->len - f->pos);
    memcpy(b, f->data + f->pos, (size_t)n); f->pos += (size_t)n; return n;
}
static int f_write(void *c, const uint8_t *b, int len) { (void)c; (void)b; return len; }
static int f_wait(void *c, int t) { Fake *f = c; (void)t; if (f->timeouts_left > 0) { f->timeouts_left--; return 0; } return 1; }

static void test_json(void)
{
    const char *src = "{\"type\":\"gameFull\",\"id\":\"abc\",\"white\":{\"id\":\"bob\",\"name\":\"Bob\",\"rating\":1500},"
                      "\"black\":{\"aiLevel\":3},\"clock\":null,\"initialFen\":\"startpos\","
                      "\"state\":{\"moves\":\"e2e4 e7e5\",\"wtime\":600000,\"wdraw\":false,\"bdraw\":true},"
                      "\"list\":[1,[2,3],{\"x\":\"y\\\"z\\u0041\"}],\"neg\":-5}";
    JTok t[128]; Json j;
    CHECK(json_parse(&j, src, strlen(src), t, 128) > 0);
    char buf[64];
    CHECK(json_get_str(&j, 0, "type", buf, sizeof buf) && !strcmp(buf, "gameFull"));
    CHECK(json_get_str(&j, 0, "white.name", buf, sizeof buf) && !strcmp(buf, "Bob"));
    CHECK(json_get_int(&j, 0, "white.rating", 0) == 1500);
    CHECK(json_get_int(&j, 0, "black.aiLevel", 0) == 3);
    CHECK(json_is_null(&j, json_get(&j, 0, "clock")));
    CHECK(json_get_str(&j, 0, "state.moves", buf, sizeof buf) && !strcmp(buf, "e2e4 e7e5"));
    CHECK(json_get_int(&j, 0, "state.wtime", 0) == 600000);
    CHECK(json_get_bool(&j, 0, "state.bdraw", false) == true);
    CHECK(json_get_bool(&j, 0, "state.wdraw", true) == false);
    CHECK(json_get_int(&j, 0, "list.1.1", 0) == 3);
    CHECK(json_get_str(&j, 0, "list.2.x", buf, sizeof buf) && !strcmp(buf, "y\"zA"));
    CHECK(json_get_int(&j, 0, "neg", 0) == -5);
    CHECK(json_get(&j, 0, "missing.thing") < 0);
    CHECK(json_parse(&j, "{\"a\":", 5, t, 128) < 0);
    CHECK(json_parse(&j, "[1,2,3]", 7, t, 2) < 0); // too few tokens
}

static void test_http_chunked_ndjson(void)
{
    const char *resp =
        "HTTP/1.1 200 OK\r\nContent-Type: application/x-ndjson\r\nTransfer-Encoding: chunked\r\n\r\n"
        "1\r\n\n\r\n"
        "1b\r\n{\"type\":\"gameState\",\"a\":1}\n\r\n"
        "5;ext=1\r\n{\"b\":\r\n"
        "3\r\n2}\n\r\n"
        "0\r\n\r\n";
    for (int piece = 1; piece <= 7; piece++) {
        Fake f = { resp, strlen(resp), 0, piece, 3 };
        Stream s = { f_read, f_write, f_wait, &f };
        HttpResp r; memset(&r, 0, sizeof r);
        char lb[256];
        r.line = lb; r.line_cap = sizeof lb;
        CHECK(http_read_headers(&r, &s, -1) == 200);
        CHECK(r.chunked);
        http_set_line_buffer(&r, lb, sizeof lb);
        char *line; int n;
        int timeouts = 0;
        while ((n = http_read_line(&r, &line, 10)) == HTTP_TIMEOUT) timeouts++;
        CHECK(n == 0); // keepalive empty line
        while ((n = http_read_line(&r, &line, 10)) == HTTP_TIMEOUT) timeouts++;
        CHECK(n > 0 && !strcmp(line, "{\"type\":\"gameState\",\"a\":1}"));
        while ((n = http_read_line(&r, &line, 10)) == HTTP_TIMEOUT) timeouts++;
        CHECK(n > 0 && !strcmp(line, "{\"b\":2}"));
        while ((n = http_read_line(&r, &line, 10)) == HTTP_TIMEOUT) timeouts++;
        CHECK(n == HTTP_EOF);
        CHECK(r.done);
    }
}

static void test_http_keepalive(void)
{
    const char *resp =
        "HTTP/1.1 200 OK\r\nContent-Length: 11\r\nConnection: keep-alive\r\n\r\n{\"ok\":true}"
        "HTTP/1.1 400 Bad Request\r\ncontent-length: 17\r\n\r\n{\"error\":\"nope\"}\n";
    Fake f = { resp, strlen(resp), 0, 13, 0 };
    Stream s = { f_read, f_write, f_wait, &f };
    HttpResp r; memset(&r, 0, sizeof r);
    CHECK(http_read_headers(&r, &s, -1) == 200);
    char *body; long n = http_read_all(&r, &body, 65536, -1);
    CHECK(n == 11 && !strcmp(body, "{\"ok\":true}"));
    free(body);
    CHECK(!r.conn_close);
    // Second response on the same connection (raw buffer carries over)
    CHECK(http_read_headers(&r, &s, -1) == 400);
    n = http_read_all(&r, &body, 65536, -1);
    CHECK(n == 17 && !strncmp(body, "{\"error\":\"nope\"}", 16));
    free(body);
    char form[128] = "";
    form_add(form, sizeof form, "rated", "true");
    form_add(form, sizeof form, "msg", "a b&c");
    CHECK(!strcmp(form, "rated=true&msg=a%20b%26c"));
}

int main(void)
{
    test_json();
    test_http_chunked_ndjson();
    test_http_keepalive();
    printf("%s (%d failures)\n", failures ? "FAILED" : "net: all ok", failures);
    return failures != 0;
}
