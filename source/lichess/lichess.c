#include "lichess.h"

#include <nds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "net/conn.h"
#include "net/http.h"
#include "platform.h"

char li_user_id[32];
char li_username[32];
LiChallenge li_challenges[LI_MAX_CHALLENGES];
int li_num_challenges;
char li_last_declined[16];

static char auth_header[192];
static Conn api;
static bool started;
static LiStream *events;

// --- Synchronous API ------------------------------------------------------------------

int li_api(const char *method, const char *path, const char *form, char **body,
           char *err, size_t errlen)
{
    return li_api_ct(method, path, NULL, form, body, err, errlen);
}

int li_api_ct(const char *method, const char *path, const char *content_type,
              const char *form, char **body, char *err, size_t errlen)
{
    if (body)
        *body = NULL;
    for (int attempt = 0; attempt < 2; attempt++) {
        bool reused = api.open;
        if (!api.open && !conn_open(&api, LICHESS_HOST, "443", err, errlen))
            return -1;
        int r = http_send(&api.stream, method, LICHESS_HOST, path, auth_header, content_type, form,
                          form ? strlen(form) : 0);
        int status = r < 0 ? r : http_read_headers(&api.resp, &api.stream, 30000);
        if (status < 0) {
            conn_close(&api);
            if (reused)
                continue; // the server probably closed the idle connection
            snprintf(err, errlen, "No response from lichess.");
            return -1;
        }
        char *b = NULL;
        long n = http_read_all(&api.resp, &b, 512 * 1024, 30000);
        if (n < 0) {
            conn_close(&api);
            snprintf(err, errlen, "Connection lost while reading the response.");
            return -1;
        }
        if (api.resp.conn_close)
            conn_close(&api);
        if (body)
            *body = b;
        else
            free(b);
        return status;
    }
    snprintf(err, errlen, "Connection to lichess failed.");
    return -1;
}

void li_error_text(int status, const char *body, char *out, size_t outlen)
{
    if (body && body[0] == '{') {
        JTok t[64];
        Json j;
        if (json_parse(&j, body, strlen(body), t, 64) > 0) {
            char msg[160];
            if (json_get_str(&j, 0, "error", msg, sizeof(msg)) ||
                json_get_str(&j, 0, "message", msg, sizeof(msg))) {
                snprintf(out, outlen, "%s", msg);
                return;
            }
            // Validation errors look like {"error":{"field":["msg"]}}
            int e = json_get(&j, 0, "error");
            if (e >= 0) {
                int key = json_child(&j, e, 0);
                int arr = key >= 0 ? j.t[key].next : -1;
                if (json_get_str(&j, arr, "0", msg, sizeof(msg)) ||
                    json_str(&j, arr, msg, sizeof(msg))) {
                    snprintf(out, outlen, "%s", msg);
                    return;
                }
            }
        }
    }
    switch (status) {
        case 401: snprintf(out, outlen, "Token rejected (401). Check the token in config.ini."); break;
        case 403: snprintf(out, outlen, "Not allowed (403). The token may be missing a scope."); break;
        case 404: snprintf(out, outlen, "Not found (404)."); break;
        case 429: snprintf(out, outlen, "Too many requests (429). Wait a minute."); break;
        default: snprintf(out, outlen, "lichess returned HTTP %d.", status); break;
    }
}

// --- Streams ------------------------------------------------------------------------------

#define QSIZE 32
#define LINE_CAP (24 * 1024)

struct LiStream {
    char method[8];
    char path[160];
    char *form;
    bool reconnect;
    volatile bool cancel;
    volatile int state;
    char err[160];
    char *q[QSIZE];
    int qhead, qtail;
    Conn conn;
    char *line;
};

static void push_line(LiStream *s, const char *line)
{
    int next = (s->qtail + 1) % QSIZE;
    if (next == s->qhead) {
        free(s->q[s->qhead]); // full: drop the oldest
        s->qhead = (s->qhead + 1) % QSIZE;
    }
    s->q[s->qtail] = strdup(line);
    s->qtail = next;
}

static void wait_cancellable(LiStream *s, uint32_t ms)
{
    uint32_t end = now_ms() + ms;
    while (!s->cancel && (int32_t)(end - now_ms()) > 0)
        sleep_ms(100);
}

static int stream_main(void *arg)
{
    LiStream *s = arg;
    uint32_t backoff = 2000;
    bool fatal = false;

    while (!s->cancel && !fatal) {
        s->state = LS_CONNECTING;
        char err[160];
        if (!conn_open(&s->conn, LICHESS_HOST, "443", err, sizeof(err))) {
            snprintf(s->err, sizeof(s->err), "%s", err);
            goto retry;
        }
        if (s->cancel)
            break;
        if (http_send(&s->conn.stream, s->method, LICHESS_HOST, s->path, auth_header, NULL,
                      s->form, s->form ? strlen(s->form) : 0) < 0) {
            snprintf(s->err, sizeof(s->err), "Send failed.");
            goto retry;
        }
        int status;
        // Wait for headers in slices so cancellation is quick
        while (1) {
            int w = s->conn.stream.wait(s->conn.stream.ctx, 500);
            if (s->cancel)
                goto out;
            if (w != 0)
                break;
        }
        status = http_read_headers(&s->conn.resp, &s->conn.stream, 30000);
        if (status < 0) {
            snprintf(s->err, sizeof(s->err), "No response.");
            goto retry;
        }
        if (status != 200) {
            char *body = NULL;
            http_read_all(&s->conn.resp, &body, 16384, 10000);
            li_error_text(status, body, s->err, sizeof(s->err));
            free(body);
            if (status != 429 && status < 500)
                fatal = true;
            if (status == 429)
                backoff = 60000;
            goto retry;
        }
        s->state = LS_OPEN;
        s->err[0] = 0;
        backoff = 2000;
        http_set_line_buffer(&s->conn.resp, s->line, LINE_CAP);
        while (!s->cancel) {
            char *line;
            int n = http_read_line(&s->conn.resp, &line, 500);
            if (n == HTTP_TIMEOUT || n == 0)
                continue;
            if (n < 0) {
                if (n != HTTP_EOF)
                    snprintf(s->err, sizeof(s->err), "Connection lost.");
                break;
            }
            push_line(s, line);
        }
        conn_close(&s->conn);
        if (!s->reconnect)
            break;
    retry:
        conn_close(&s->conn);
        if (!s->reconnect && !fatal) {
            fatal = true;
            break;
        }
        if (!fatal)
            wait_cancellable(s, backoff);
        if (backoff < 30000)
            backoff *= 2;
    }
out:
    conn_close(&s->conn);
    s->state = fatal ? LS_ERROR : LS_DONE;
    if (s->cancel) {
        // Nobody owns the stream anymore: clean up
        for (int i = s->qhead; i != s->qtail; i = (i + 1) % QSIZE)
            free(s->q[i]);
        free(s->line);
        free(s->form);
        free(s);
    }
    return 0;
}

LiStream *li_stream_start(const char *method, const char *path, const char *form, bool reconnect)
{
    LiStream *s = calloc(1, sizeof(LiStream));
    if (!s)
        return NULL;
    s->line = malloc(LINE_CAP);
    if (!s->line) {
        free(s);
        return NULL;
    }
    snprintf(s->method, sizeof(s->method), "%s", method);
    snprintf(s->path, sizeof(s->path), "%s", path);
    s->form = form ? strdup(form) : NULL;
    s->reconnect = reconnect;
    conn_init(&s->conn);
    if (cothread_create(stream_main, s, 48 * 1024, COTHREAD_DETACHED) < 0) {
        free(s->line);
        free(s->form);
        free(s);
        return NULL;
    }
    return s;
}

void li_stream_stop(LiStream *s)
{
    if (!s)
        return;
    if (s->state == LS_DONE || s->state == LS_ERROR) {
        // Thread already finished and won't free it
        if (!s->cancel) {
            for (int i = s->qhead; i != s->qtail; i = (i + 1) % QSIZE)
                free(s->q[i]);
            free(s->line);
            free(s->form);
            free(s);
            return;
        }
    }
    s->cancel = true;
}

char *li_stream_pop(LiStream *s)
{
    if (!s || s->qhead == s->qtail)
        return NULL;
    char *l = s->q[s->qhead];
    s->qhead = (s->qhead + 1) % QSIZE;
    return l;
}

int li_stream_state(const LiStream *s)
{
    return s ? s->state : LS_ERROR;
}

const char *li_stream_error(const LiStream *s)
{
    return s && s->err[0] ? s->err : NULL;
}

// --- Session ------------------------------------------------------------------------------

bool li_is_started(void)
{
    return started;
}

bool li_start(const char *token, void (*progress)(const char *), char *err, size_t errlen)
{
    if (started)
        return true;
    if (!token || !*token) {
        snprintf(err, errlen,
                 "No lichess token. Create one at lichess.org/account/oauth/token "
                 "(scopes: board:play, challenge:read/write, puzzle:read/write) and put "
                 "token=... in /chessds/config.ini");
        return false;
    }
    snprintf(auth_header, sizeof(auth_header), "Authorization: Bearer %s\r\n", token);

    if (progress)
        progress("Connecting to lichess.org...\n(the first connection takes a few seconds)");
    char *body = NULL;
    int status = li_api("GET", "/api/account", NULL, &body, err, errlen);
    if (status < 0)
        return false;
    if (status != 200) {
        li_error_text(status, body, err, errlen);
        free(body);
        return false;
    }
    JTok t[256];
    Json j;
    if (!body || json_parse(&j, body, strlen(body), t, 256) < 0 ||
        !json_get_str(&j, 0, "id", li_user_id, sizeof(li_user_id))) {
        snprintf(err, errlen, "Unexpected reply from /api/account.");
        free(body);
        return false;
    }
    json_get_str(&j, 0, "username", li_username, sizeof(li_username));
    free(body);

    li_num_challenges = 0;
    events = li_stream_start("GET", "/api/stream/event", NULL, true);
    started = true;
    return true;
}

void li_stop(void)
{
    li_stream_stop(events);
    events = NULL;
    conn_close(&api);
    started = false;
}

const char *li_event_stream_status(void)
{
    if (!events)
        return "Not connected";
    if (events->state == LS_OPEN)
        return NULL;
    if (events->err[0])
        return events->err;
    return "Connecting event stream...";
}

static void remove_challenge(const char *id)
{
    for (int i = 0; i < li_num_challenges; i++) {
        if (!strcmp(li_challenges[i].id, id)) {
            memmove(&li_challenges[i], &li_challenges[i + 1],
                    sizeof(LiChallenge) * (size_t)(li_num_challenges - i - 1));
            li_num_challenges--;
            return;
        }
    }
}

static void parse_challenge(const Json *j, int c)
{
    LiChallenge ch;
    memset(&ch, 0, sizeof(ch));
    json_get_str(j, c, "id", ch.id, sizeof(ch.id));
    if (!ch.id[0])
        return;
    char status[16] = "";
    json_get_str(j, c, "status", status, sizeof(status));
    if (status[0] && strcmp(status, "created")) {
        remove_challenge(ch.id);
        return;
    }
    char challenger[32] = "", dest[32] = "";
    json_get_str(j, c, "challenger.id", challenger, sizeof(challenger));
    json_get_str(j, c, "destUser.id", dest, sizeof(dest));
    ch.incoming = strcmp(challenger, li_user_id) != 0;
    if (ch.incoming) {
        json_get_str(j, c, "challenger.name", ch.name, sizeof(ch.name));
        ch.rating = (int)json_get_int(j, c, "challenger.rating", 0);
    } else {
        if (!json_get_str(j, c, "destUser.name", ch.name, sizeof(ch.name)))
            snprintf(ch.name, sizeof(ch.name), "%s", dest[0] ? dest : "open challenge");
        ch.rating = (int)json_get_int(j, c, "destUser.rating", 0);
    }
    ch.rated = json_get_bool(j, c, "rated", false);
    json_get_str(j, c, "color", ch.color, sizeof(ch.color));
    char variant[24] = "standard";
    json_get_str(j, c, "variant.key", variant, sizeof(variant));
    ch.standard = !strcmp(variant, "standard") || !strcmp(variant, "fromPosition");

    char type[16] = "";
    json_get_str(j, c, "timeControl.type", type, sizeof(type));
    if (!strcmp(type, "clock")) {
        long limit = (long)json_get_int(j, c, "timeControl.limit", 0);
        long inc = (long)json_get_int(j, c, "timeControl.increment", 0);
        if (limit % 60 == 0)
            snprintf(ch.tc, sizeof(ch.tc), "%ld+%ld", limit / 60, inc);
        else
            snprintf(ch.tc, sizeof(ch.tc), "%ld:%02ld+%ld", limit / 60, limit % 60, inc);
    } else if (!strcmp(type, "correspondence")) {
        snprintf(ch.tc, sizeof(ch.tc), "%d days",
                 (int)json_get_int(j, c, "timeControl.daysPerTurn", 0));
    } else {
        snprintf(ch.tc, sizeof(ch.tc), "unlimited");
    }

    remove_challenge(ch.id);
    if (li_num_challenges < LI_MAX_CHALLENGES)
        li_challenges[li_num_challenges++] = ch;
}

bool li_poll_events(char *game_id, size_t len)
{
    char *line;
    bool started_game = false;
    while (!started_game && (line = li_stream_pop(events)) != NULL) {
        JTok *t = malloc(sizeof(JTok) * 512);
        Json j;
        if (t && json_parse(&j, line, strlen(line), t, 512) > 0) {
            char type[32] = "";
            json_get_str(&j, 0, "type", type, sizeof(type));
            if (!strcmp(type, "gameStart")) {
                if (json_get_str(&j, 0, "game.gameId", game_id, len) ||
                    json_get_str(&j, 0, "game.id", game_id, len))
                    started_game = true;
            } else if (!strcmp(type, "challenge")) {
                parse_challenge(&j, json_get(&j, 0, "challenge"));
            } else if (!strcmp(type, "challengeCanceled") || !strcmp(type, "challengeDeclined")) {
                char id[16];
                if (json_get_str(&j, 0, "challenge.id", id, sizeof(id))) {
                    remove_challenge(id);
                    if (!strcmp(type, "challengeDeclined"))
                        snprintf(li_last_declined, sizeof(li_last_declined), "%s", id);
                }
            }
        }
        free(t);
        free(line);
    }
    return started_game;
}

int li_get_ongoing(LiOngoing *out, int max, char *err, size_t errlen)
{
    char *body = NULL;
    int status = li_api("GET", "/api/account/playing?nb=20", NULL, &body, err, errlen);
    if (status < 0)
        return -1;
    if (status != 200) {
        li_error_text(status, body, err, errlen);
        free(body);
        return -1;
    }
    int n = 0;
    JTok *t = malloc(sizeof(JTok) * 2048);
    Json j;
    if (t && body && json_parse(&j, body, strlen(body), t, 2048) > 0) {
        int arr = json_get(&j, 0, "nowPlaying");
        int count = arr >= 0 ? j.t[arr].size : 0;
        for (int i = 0; i < count && n < max; i++) {
            int g = json_child(&j, arr, i);
            LiOngoing *o = &out[n];
            memset(o, 0, sizeof(*o));
            char variant[24] = "standard";
            json_get_str(&j, g, "variant.key", variant, sizeof(variant));
            if (strcmp(variant, "standard") && strcmp(variant, "fromPosition"))
                continue;
            json_get_str(&j, g, "gameId", o->id, sizeof(o->id));
            if (!json_get_str(&j, g, "opponent.username", o->opponent, sizeof(o->opponent)))
                snprintf(o->opponent, sizeof(o->opponent), "AI level %d",
                         (int)json_get_int(&j, g, "opponent.ai", 0));
            o->my_turn = json_get_bool(&j, g, "isMyTurn", false);
            json_get_str(&j, g, "color", o->color, sizeof(o->color));
            json_get_str(&j, g, "speed", o->speed, sizeof(o->speed));
            o->seconds_left = (int)json_get_int(&j, g, "secondsLeft", -1);
            n++;
        }
    } else {
        snprintf(err, errlen, "Could not read the games list.");
        n = -1;
    }
    free(t);
    free(body);
    return n;
}
