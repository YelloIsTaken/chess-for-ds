// Tiny JSON tokenizer (jsmn style) with lookup helpers. No allocations: the
// caller provides the token array; strings are referenced in the source text.
#ifndef JSON_H
#define JSON_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum { J_UNDEF = 0, J_OBJECT, J_ARRAY, J_STRING, J_PRIMITIVE } JType;

typedef struct {
    uint8_t type;
    int start, end;   // byte offsets in source (strings exclude the quotes)
    int size;         // number of children (object: keys)
    int next;         // index of the token after this one and its children
} JTok;

typedef struct {
    const char *src;
    JTok *t;
    int n;            // tokens used
} Json;

// Returns number of tokens, or -1 on error / not enough tokens.
int json_parse(Json *j, const char *src, size_t len, JTok *tokens, int max_tokens);

// Object member lookup. Returns token index or -1. "path" may use dots:
// "game.opponent.username" (array elements by number: "nowPlaying.0.gameId").
int json_get(const Json *j, int obj, const char *path);
// Child number i of an array/object (for objects, the key token)
int json_child(const Json *j, int tok, int i);

bool json_is_null(const Json *j, int tok);
// Copies a string value (unescaped) or a primitive's text. Returns false if
// the token is missing.
bool json_str(const Json *j, int tok, char *out, size_t outlen);
long long json_int(const Json *j, int tok, long long def);
bool json_bool(const Json *j, int tok, bool def);
bool json_eq(const Json *j, int tok, const char *s);

// Convenience: lookup + copy
bool json_get_str(const Json *j, int obj, const char *path, char *out, size_t outlen);
long long json_get_int(const Json *j, int obj, const char *path, long long def);
bool json_get_bool(const Json *j, int obj, const char *path, bool def);

#endif
