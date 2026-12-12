#include "json.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *s;
    size_t len, pos;
    JTok *t;
    int max, n;
} Parser;

static void skip_ws(Parser *p)
{
    while (p->pos < p->len && (p->s[p->pos] == ' ' || p->s[p->pos] == '\t' ||
                               p->s[p->pos] == '\n' || p->s[p->pos] == '\r'))
        p->pos++;
}

static int new_tok(Parser *p, JType type, int start)
{
    if (p->n >= p->max)
        return -1;
    JTok *t = &p->t[p->n];
    t->type = (uint8_t)type;
    t->start = start;
    t->end = start;
    t->size = 0;
    t->next = p->n + 1;
    return p->n++;
}

static int parse_value(Parser *p, int depth);

static int parse_string(Parser *p)
{
    p->pos++; // opening quote
    int idx = new_tok(p, J_STRING, (int)p->pos);
    if (idx < 0)
        return -1;
    while (p->pos < p->len) {
        char c = p->s[p->pos];
        if (c == '"') {
            p->t[idx].end = (int)p->pos;
            p->pos++;
            return idx;
        }
        if (c == '\\') {
            p->pos++;
            if (p->pos >= p->len)
                return -1;
        }
        p->pos++;
    }
    return -1;
}

static int parse_value(Parser *p, int depth)
{
    if (depth > 32)
        return -1;
    skip_ws(p);
    if (p->pos >= p->len)
        return -1;
    char c = p->s[p->pos];
    if (c == '"')
        return parse_string(p);
    if (c == '{' || c == '[') {
        bool obj = c == '{';
        int idx = new_tok(p, obj ? J_OBJECT : J_ARRAY, (int)p->pos);
        if (idx < 0)
            return -1;
        p->pos++;
        skip_ws(p);
        char close = obj ? '}' : ']';
        if (p->pos < p->len && p->s[p->pos] == close) {
            p->pos++;
            p->t[idx].end = (int)p->pos;
            p->t[idx].next = p->n;
            return idx;
        }
        while (1) {
            skip_ws(p);
            if (obj) {
                if (p->pos >= p->len || p->s[p->pos] != '"')
                    return -1;
                int k = parse_string(p);
                if (k < 0)
                    return -1;
                p->t[k].next = p->n;
                skip_ws(p);
                if (p->pos >= p->len || p->s[p->pos] != ':')
                    return -1;
                p->pos++;
            }
            if (parse_value(p, depth + 1) < 0)
                return -1;
            p->t[idx].size++;
            skip_ws(p);
            if (p->pos >= p->len)
                return -1;
            if (p->s[p->pos] == ',') {
                p->pos++;
                continue;
            }
            if (p->s[p->pos] == close) {
                p->pos++;
                p->t[idx].end = (int)p->pos;
                p->t[idx].next = p->n;
                return idx;
            }
            return -1;
        }
    }
    // primitive: number, true, false, null
    int idx = new_tok(p, J_PRIMITIVE, (int)p->pos);
    if (idx < 0)
        return -1;
    while (p->pos < p->len) {
        c = p->s[p->pos];
        if (c == ',' || c == '}' || c == ']' || c == ' ' || c == '\n' || c == '\r' || c == '\t')
            break;
        p->pos++;
    }
    p->t[idx].end = (int)p->pos;
    if (p->t[idx].end == p->t[idx].start)
        return -1;
    return idx;
}

int json_parse(Json *j, const char *src, size_t len, JTok *tokens, int max_tokens)
{
    Parser p = { src, len, 0, tokens, max_tokens, 0 };
    j->src = src;
    j->t = tokens;
    j->n = 0;
    if (parse_value(&p, 0) < 0)
        return -1;
    j->n = p.n;
    return p.n;
}

int json_child(const Json *j, int tok, int i)
{
    if (tok < 0 || tok >= j->n)
        return -1;
    const JTok *t = &j->t[tok];
    if (t->type != J_OBJECT && t->type != J_ARRAY)
        return -1;
    if (i < 0 || i >= t->size)
        return -1;
    int c = tok + 1;
    for (int k = 0; k < i; k++) {
        if (t->type == J_OBJECT)
            c = j->t[c].next; // skip key -> value
        c = j->t[c].next;
    }
    return c;
}

static bool key_eq(const Json *j, int tok, const char *key, size_t keylen)
{
    const JTok *t = &j->t[tok];
    return (size_t)(t->end - t->start) == keylen && !memcmp(j->src + t->start, key, keylen);
}

int json_get(const Json *j, int obj, const char *path)
{
    int cur = obj;
    while (*path) {
        if (cur < 0 || cur >= j->n)
            return -1;
        const char *dot = strchr(path, '.');
        size_t seglen = dot ? (size_t)(dot - path) : strlen(path);
        const JTok *t = &j->t[cur];
        int found = -1;
        if (t->type == J_OBJECT) {
            int c = cur + 1;
            for (int k = 0; k < t->size; k++) {
                int val = j->t[c].next;
                if (key_eq(j, c, path, seglen)) {
                    found = val;
                    break;
                }
                c = j->t[val].next;
            }
        } else if (t->type == J_ARRAY) {
            int idx = atoi(path);
            found = json_child(j, cur, idx);
        }
        if (found < 0)
            return -1;
        cur = found;
        path += seglen;
        if (*path == '.')
            path++;
    }
    return cur;
}

bool json_is_null(const Json *j, int tok)
{
    return tok < 0 || (j->t[tok].type == J_PRIMITIVE && j->src[j->t[tok].start] == 'n');
}

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return 0;
}

bool json_str(const Json *j, int tok, char *out, size_t outlen)
{
    if (outlen == 0)
        return false;
    out[0] = 0;
    if (tok < 0 || tok >= j->n || json_is_null(j, tok))
        return false;
    const JTok *t = &j->t[tok];
    size_t o = 0;
    for (int i = t->start; i < t->end && o + 1 < outlen; i++) {
        char c = j->src[i];
        if (c == '\\' && t->type == J_STRING && i + 1 < t->end) {
            c = j->src[++i];
            switch (c) {
                case 'n': c = '\n'; break;
                case 't': c = ' '; break;
                case 'r': continue;
                case 'b': case 'f': continue;
                case 'u': {
                    int cp = 0;
                    for (int k = 0; k < 4 && i + 1 < t->end; k++)
                        cp = cp * 16 + hexval(j->src[++i]);
                    c = cp < 0x80 ? (char)cp : '?';
                    break;
                }
                default: break; // \" \\ \/
            }
        }
        out[o++] = c;
    }
    out[o] = 0;
    return true;
}

long long json_int(const Json *j, int tok, long long def)
{
    if (tok < 0 || tok >= j->n || j->t[tok].type == J_OBJECT || j->t[tok].type == J_ARRAY)
        return def;
    char buf[32];
    json_str(j, tok, buf, sizeof(buf));
    if ((buf[0] < '0' || buf[0] > '9') && buf[0] != '-')
        return def;
    return strtoll(buf, NULL, 10);
}

bool json_bool(const Json *j, int tok, bool def)
{
    if (tok < 0 || tok >= j->n || j->t[tok].type != J_PRIMITIVE)
        return def;
    char c = j->src[j->t[tok].start];
    if (c == 't') return true;
    if (c == 'f') return false;
    return def;
}

bool json_eq(const Json *j, int tok, const char *s)
{
    if (tok < 0 || tok >= j->n)
        return false;
    return key_eq(j, tok, s, strlen(s));
}

bool json_get_str(const Json *j, int obj, const char *path, char *out, size_t outlen)
{
    return json_str(j, json_get(j, obj, path), out, outlen);
}

long long json_get_int(const Json *j, int obj, const char *path, long long def)
{
    return json_int(j, json_get(j, obj, path), def);
}

bool json_get_bool(const Json *j, int obj, const char *path, bool def)
{
    return json_bool(j, json_get(j, obj, path), def);
}
