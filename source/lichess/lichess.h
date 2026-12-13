// lichess.org Board API client.
//
// - One persistent keep-alive HTTPS connection for normal API calls, used
//   synchronously from the UI thread.
// - Long-lived ndjson streams (incoming events, game state, seeks) each run
//   in their own cooperative thread with their own connection and queue
//   lines for the UI thread.
#ifndef LICHESS_H
#define LICHESS_H

#include <stdbool.h>
#include <stddef.h>

#include "net/json.h"

#define LICHESS_HOST "lichess.org"

extern char li_user_id[32];
extern char li_username[32];

// Connects WiFi, checks the token (GET /api/account) and starts the event
// stream. progress() is called with status text while waiting.
bool li_start(const char *token, void (*progress)(const char *), char *err, size_t errlen);
void li_stop(void);
bool li_is_started(void);

// Synchronous API call on the shared connection. form may be NULL.
// *body receives a malloc'd response body (may be NULL). Returns the HTTP
// status or <0 on network failure (err filled).
int li_api(const char *method, const char *path, const char *form, char **body,
           char *err, size_t errlen);
// Same with an explicit Content-Type for the body (NULL = form encoded).
int li_api_ct(const char *method, const char *path, const char *content_type,
              const char *form, char **body, char *err, size_t errlen);
// Extracts {"error": "..."} (or a short body) into out.
void li_error_text(int status, const char *body, char *out, size_t outlen);

// --- Background streams -----------------------------------------------------------
typedef struct LiStream LiStream;

enum { LS_CONNECTING, LS_OPEN, LS_DONE, LS_ERROR };

// method "GET"/"POST"; reconnect = keep reconnecting after drops
LiStream *li_stream_start(const char *method, const char *path, const char *form, bool reconnect);
// Stops the stream (the thread cleans itself up). Pointer is invalid after.
void li_stream_stop(LiStream *s);
// Pops the next line (malloc'd, caller frees) or NULL
char *li_stream_pop(LiStream *s);
int li_stream_state(const LiStream *s);
const char *li_stream_error(const LiStream *s);

// --- Event stream (/api/stream/event) ------------------------------------------------
typedef struct {
    char id[16];
    char name[32];      // challenger (incoming) or opponent (outgoing)
    int rating;
    char tc[24];        // "10+5", "3 days", "unlimited"
    bool rated;
    char color[8];      // challenger's color choice
    bool incoming;
    bool standard;      // variant is standard chess
} LiChallenge;

#define LI_MAX_CHALLENGES 12
extern LiChallenge li_challenges[LI_MAX_CHALLENGES];
extern int li_num_challenges;
// id of the last challenge that was declined (by anyone)
extern char li_last_declined[16];

// Processes queued events. Returns true and the game id if a game started.
bool li_poll_events(char *game_id, size_t len);
const char *li_event_stream_status(void); // NULL if fine

// Ongoing games (GET /api/account/playing)
typedef struct {
    char id[16];
    char opponent[32];
    bool my_turn;
    char color[8];
    char speed[16];
    int seconds_left;
} LiOngoing;
int li_get_ongoing(LiOngoing *out, int max, char *err, size_t errlen);

#endif
