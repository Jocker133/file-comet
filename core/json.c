// core/json.c — mini-JSON maison (voir json.h). Parseur recursif descendant sur arene +
// writer string-builder. Aucune dependance hors libc (malloc/realloc pour le writer,
// l'arene pour le parsing). Tolerant : sur erreur de parsing, json_parse renvoie NULL et
// l'appelant retombe sur ses valeurs par defaut.

#include "json.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>

// =============================== § Parsing ====================================

typedef struct { const char *p, *end; Arena *a; int ok; } JP;

static void *jp_alloc(JP *j, size_t sz, size_t al) { return arena_push(j->a, sz, al); }

static void jp_skip_ws(JP *j) {
    while (j->p < j->end) {
        char c = *j->p;
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') j->p++;
        else break;
    }
}

static JsonValue *jp_value(JP *j);

// Lit une chaine JSON (le " ouvrant est en cours) -> chaine 0-terminee dans l'arene.
static const char *jp_string(JP *j) {
    if (j->p >= j->end || *j->p != '"') { j->ok = 0; return NULL; }
    j->p++;
    // 1re passe : longueur decodee (bornee par la taille brute -> on alloue large).
    const char *start = j->p;
    int cap = (int)(j->end - start) + 1;
    char *out = (char *)jp_alloc(j, (size_t)cap, 1);
    int n = 0;
    while (j->p < j->end) {
        char c = *j->p++;
        if (c == '"') { out[n] = 0; return out; }
        if (c == '\\') {
            if (j->p >= j->end) break;
            char e = *j->p++;
            switch (e) {
                case '"':  out[n++] = '"';  break;
                case '\\': out[n++] = '\\'; break;
                case '/':  out[n++] = '/';  break;
                case 'b':  out[n++] = '\b'; break;
                case 'f':  out[n++] = '\f'; break;
                case 'n':  out[n++] = '\n'; break;
                case 'r':  out[n++] = '\r'; break;
                case 't':  out[n++] = '\t'; break;
                case 'u': {
                    if (j->end - j->p < 4) { j->ok = 0; return NULL; }
                    unsigned cp = 0;
                    for (int k = 0; k < 4; k++) {
                        char h = *j->p++; cp <<= 4;
                        if      (h >= '0' && h <= '9') cp |= (unsigned)(h - '0');
                        else if (h >= 'a' && h <= 'f') cp |= (unsigned)(h - 'a' + 10);
                        else if (h >= 'A' && h <= 'F') cp |= (unsigned)(h - 'A' + 10);
                        else { j->ok = 0; return NULL; }
                    }
                    // Encodage UTF-8 (on ignore les paires de substitution : suffisant pour des chemins).
                    if (cp < 0x80) out[n++] = (char)cp;
                    else if (cp < 0x800) { out[n++] = (char)(0xC0 | (cp >> 6)); out[n++] = (char)(0x80 | (cp & 0x3F)); }
                    else { out[n++] = (char)(0xE0 | (cp >> 12)); out[n++] = (char)(0x80 | ((cp >> 6) & 0x3F)); out[n++] = (char)(0x80 | (cp & 0x3F)); }
                    break;
                }
                default: j->ok = 0; return NULL;
            }
        } else {
            out[n++] = c;
        }
    }
    j->ok = 0; return NULL;   // " jamais ferme
}

static JsonValue *jp_new(JP *j, JsonType t) {
    JsonValue *v = arena_push_struct(j->a, JsonValue);
    if (!v) { j->ok = 0; return NULL; }
    memset(v, 0, sizeof(*v));
    v->type = t;
    return v;
}

static JsonValue *jp_object(JP *j) {
    j->p++;   // consomme {
    JsonValue *v = jp_new(j, JSON_OBJ);
    // On collecte les membres dans une petite liste a croissance geometrique (dans l'arene :
    // on realloue en recopiant, l'ancien bloc est simplement abandonne dans l'arene).
    JsonMember *arr = NULL; int count = 0, cap = 0;
    jp_skip_ws(j);
    if (j->p < j->end && *j->p == '}') { j->p++; v->obj.members = NULL; v->obj.count = 0; return v; }
    for (;;) {
        jp_skip_ws(j);
        const char *key = jp_string(j);
        if (!j->ok) return NULL;
        jp_skip_ws(j);
        if (j->p >= j->end || *j->p != ':') { j->ok = 0; return NULL; }
        j->p++;
        JsonValue *val = jp_value(j);
        if (!j->ok) return NULL;
        if (count >= cap) {
            int ncap = cap ? cap * 2 : 8;
            JsonMember *na = arena_push_array(j->a, JsonMember, ncap);
            if (!na) { j->ok = 0; return NULL; }
            if (arr) memcpy(na, arr, sizeof(JsonMember) * (size_t)count);
            arr = na; cap = ncap;
        }
        arr[count].key = key; arr[count].val = val; count++;
        jp_skip_ws(j);
        if (j->p >= j->end) { j->ok = 0; return NULL; }
        if (*j->p == ',') { j->p++; continue; }
        if (*j->p == '}') { j->p++; break; }
        j->ok = 0; return NULL;
    }
    v->obj.members = arr; v->obj.count = count;
    return v;
}

static JsonValue *jp_array(JP *j) {
    j->p++;   // consomme [
    JsonValue *v = jp_new(j, JSON_ARR);
    JsonValue **arr = NULL; int count = 0, cap = 0;
    jp_skip_ws(j);
    if (j->p < j->end && *j->p == ']') { j->p++; v->arr.items = NULL; v->arr.count = 0; return v; }
    for (;;) {
        JsonValue *el = jp_value(j);
        if (!j->ok) return NULL;
        if (count >= cap) {
            int ncap = cap ? cap * 2 : 8;
            JsonValue **na = arena_push_array(j->a, JsonValue *, ncap);
            if (!na) { j->ok = 0; return NULL; }
            if (arr) memcpy(na, arr, sizeof(JsonValue *) * (size_t)count);
            arr = na; cap = ncap;
        }
        arr[count++] = el;
        jp_skip_ws(j);
        if (j->p >= j->end) { j->ok = 0; return NULL; }
        if (*j->p == ',') { j->p++; continue; }
        if (*j->p == ']') { j->p++; break; }
        j->ok = 0; return NULL;
    }
    v->arr.items = arr; v->arr.count = count;
    return v;
}

static int jp_lit(JP *j, const char *lit) {
    size_t n = strlen(lit);
    if ((size_t)(j->end - j->p) < n || memcmp(j->p, lit, n) != 0) return 0;
    j->p += n; return 1;
}

static JsonValue *jp_value(JP *j) {
    jp_skip_ws(j);
    if (j->p >= j->end) { j->ok = 0; return NULL; }
    char c = *j->p;
    if (c == '{') return jp_object(j);
    if (c == '[') return jp_array(j);
    if (c == '"') { const char *s = jp_string(j); if (!j->ok) return NULL; JsonValue *v = jp_new(j, JSON_STR); if (v) v->str = s; return v; }
    if (c == 't') { if (!jp_lit(j, "true"))  { j->ok = 0; return NULL; } JsonValue *v = jp_new(j, JSON_BOOL); if (v) v->boolean = 1; return v; }
    if (c == 'f') { if (!jp_lit(j, "false")) { j->ok = 0; return NULL; } JsonValue *v = jp_new(j, JSON_BOOL); if (v) v->boolean = 0; return v; }
    if (c == 'n') { if (!jp_lit(j, "null"))  { j->ok = 0; return NULL; } return jp_new(j, JSON_NULL); }
    if (c == '-' || (c >= '0' && c <= '9')) {
        char *endp = NULL;
        double d = strtod(j->p, &endp);
        if (endp == j->p) { j->ok = 0; return NULL; }
        j->p = endp;
        JsonValue *v = jp_new(j, JSON_NUM); if (v) v->num = d; return v;
    }
    j->ok = 0; return NULL;
}

JsonValue *json_parse(Arena *a, const char *text, int len) {
    if (!text || len <= 0) return NULL;
    // Marque d'ordre des octets UTF-8 (EF BB BF) : des editeurs l'ajoutent en tete en
    // enregistrant. Elle ne fait pas partie du JSON ; la refuser rendait tout le fichier
    // illisible pour trois octets invisibles.
    if (len >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB &&
        (unsigned char)text[2] == 0xBF) { text += 3; len -= 3; }
    JP j = { text, text + len, a, 1 };
    JsonValue *root = jp_value(&j);
    if (!j.ok) return NULL;
    return root;
}

// =============================== § Accesseurs =================================

JsonValue *json_obj_get(const JsonValue *o, const char *key) {
    if (!o || o->type != JSON_OBJ) return NULL;
    for (int i = 0; i < o->obj.count; i++)
        if (strcmp(o->obj.members[i].key, key) == 0) return o->obj.members[i].val;
    return NULL;
}
const char *json_str(const JsonValue *v, const char *def) { return (v && v->type == JSON_STR) ? v->str : def; }
double json_num(const JsonValue *v, double def) { return (v && v->type == JSON_NUM) ? v->num : def; }
int    json_int(const JsonValue *v, int def)    { return (v && v->type == JSON_NUM) ? (int)(v->num + (v->num < 0 ? -0.5 : 0.5)) : def; }
int    json_bool(const JsonValue *v, int def)   { return (v && v->type == JSON_BOOL) ? v->boolean : def; }
int    json_arr_count(const JsonValue *v)       { return (v && v->type == JSON_ARR) ? v->arr.count : 0; }
JsonValue *json_arr_at(const JsonValue *v, int i) {
    if (!v || v->type != JSON_ARR || i < 0 || i >= v->arr.count) return NULL;
    return v->arr.items[i];
}
const char *json_get_str (const JsonValue *o, const char *key, const char *def) { return json_str (json_obj_get(o, key), def); }
int         json_get_int (const JsonValue *o, const char *key, int def)        { return json_int (json_obj_get(o, key), def); }
double      json_get_num (const JsonValue *o, const char *key, double def)      { return json_num (json_obj_get(o, key), def); }
int         json_get_bool(const JsonValue *o, const char *key, int def)         { return json_bool(json_obj_get(o, key), def); }

// =============================== § Writer =====================================

// Rend 1 si `extra` octets (et le 0 final) tiennent. Un refus marque le texte comme INCOMPLET
// (w->failed) : l'ancien tampon reste en place, mais il est trop petit -- y ecrire quand meme
// debordait du tas, et l'appelant enregistrait ensuite un fichier tronque.
static int jw_ensure(JsonW *w, int extra) {
    if (w->failed) return 0;
    if (w->len + extra + 1 <= w->cap) return 1;
    int ncap = w->cap ? w->cap * 2 : 1024;
    while (w->len + extra + 1 > ncap) ncap *= 2;
    char *nb = (char *)realloc(w->buf, (size_t)ncap);
    if (!nb) { w->failed = 1; return 0; }
    w->buf = nb; w->cap = ncap;
    return 1;
}
static void jw_raw(JsonW *w, const char *s, int n) { if (jw_ensure(w, n)) { memcpy(w->buf + w->len, s, (size_t)n); w->len += n; } }
static void jw_ch(JsonW *w, char c) { if (jw_ensure(w, 1)) w->buf[w->len++] = c; }
static void jw_indent(JsonW *w) { jw_ch(w, '\n'); for (int i = 0; i < w->depth; i++) jw_raw(w, "  ", 2); }

// Pose la virgule + l'indentation avant un nouvel element/membre -- SAUF si on vient d'ecrire
// une cle (la valeur suit alors immediatement, sur la meme ligne).
static void jw_pre(JsonW *w) {
    if (w->after_key) { w->after_key = 0; return; }
    if (w->need_comma) jw_ch(w, ',');
    jw_indent(w);
    w->need_comma = 0;
}

static void jw_esc(JsonW *w, const char *s) {
    jw_ch(w, '"');
    for (; s && *s; s++) {
        unsigned char c = (unsigned char)*s;
        switch (c) {
            case '"':  jw_raw(w, "\\\"", 2); break;
            case '\\': jw_raw(w, "\\\\", 2); break;
            case '\b': jw_raw(w, "\\b", 2);  break;
            case '\f': jw_raw(w, "\\f", 2);  break;
            case '\n': jw_raw(w, "\\n", 2);  break;
            case '\r': jw_raw(w, "\\r", 2);  break;
            case '\t': jw_raw(w, "\\t", 2);  break;
            default:
                if (c < 0x20) { char b[8]; int m = snprintf(b, sizeof(b), "\\u%04x", c); jw_raw(w, b, m); }
                else jw_ch(w, (char)c);   // UTF-8 passe tel quel
        }
    }
    jw_ch(w, '"');
}

void json_w_init(JsonW *w) { memset(w, 0, sizeof(*w)); }
void json_w_free(JsonW *w) { free(w->buf); memset(w, 0, sizeof(*w)); }
const char *json_w_cstr(JsonW *w) { if (w->buf) w->buf[w->len] = 0; return w->buf ? w->buf : ""; }

void json_w_obj_begin(JsonW *w) { jw_pre(w); jw_ch(w, '{'); w->depth++; w->need_comma = 0; }
void json_w_obj_end(JsonW *w)   { w->depth--; jw_indent(w); jw_ch(w, '}'); w->need_comma = 1; }
void json_w_arr_begin(JsonW *w) { jw_pre(w); jw_ch(w, '['); w->depth++; w->need_comma = 0; }
void json_w_arr_end(JsonW *w)   { w->depth--; jw_indent(w); jw_ch(w, ']'); w->need_comma = 1; }

void json_w_key(JsonW *w, const char *key) { jw_pre(w); jw_esc(w, key); jw_raw(w, ": ", 2); w->after_key = 1; }

void json_w_str(JsonW *w, const char *s) { jw_pre(w); jw_esc(w, s ? s : ""); w->need_comma = 1; }
void json_w_int(JsonW *w, long v)  { jw_pre(w); char b[32]; int n = snprintf(b, sizeof(b), "%ld", v); jw_raw(w, b, n); w->need_comma = 1; }
void json_w_bool(JsonW *w, int v)  { jw_pre(w); jw_raw(w, v ? "true" : "false", v ? 4 : 5); w->need_comma = 1; }
void json_w_num(JsonW *w, double v) {
    jw_pre(w);
    char b[64];
    int n;
    if (v == floor(v) && fabs(v) < 1e15) n = snprintf(b, sizeof(b), "%.0f", v);
    else                                 n = snprintf(b, sizeof(b), "%.6g", v);
    jw_raw(w, b, n); w->need_comma = 1;
}

void json_w_kv_str (JsonW *w, const char *key, const char *s) { json_w_key(w, key); json_w_str(w, s); }
void json_w_kv_int (JsonW *w, const char *key, long v)        { json_w_key(w, key); json_w_int(w, v); }
void json_w_kv_num (JsonW *w, const char *key, double v)      { json_w_key(w, key); json_w_num(w, v); }
void json_w_kv_bool(JsonW *w, const char *key, int v)         { json_w_key(w, key); json_w_bool(w, v); }
