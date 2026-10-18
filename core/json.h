#ifndef JSON_H
#define JSON_H

// Mini-JSON maison, zero dependance : un PARSEUR recursif sur ARENE (l'arbre vit dans une
// arene temporaire qu'on reset apres extraction) + un WRITER (string builder heap avec
// echappement + indentation). Couvre objets / tableaux / strings / nombres / bool / null --
// le strict necessaire pour un fichier de reglages de quelques Ko. Voir core/json.c.

#include "arena.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { JSON_NULL, JSON_BOOL, JSON_NUM, JSON_STR, JSON_ARR, JSON_OBJ } JsonType;

typedef struct JsonValue  JsonValue;
typedef struct JsonMember JsonMember;

struct JsonValue {
    JsonType type;
    union {
        int    boolean;                                  // JSON_BOOL
        double num;                                      // JSON_NUM
        const char *str;                                 // JSON_STR (null-terminee, dans l'arene)
        struct { JsonValue **items; int count; } arr;    // JSON_ARR
        struct { JsonMember *members; int count; } obj;  // JSON_OBJ
    };
};
struct JsonMember { const char *key; JsonValue *val; };

// --- Parsing : tout est alloue dans `a`. Renvoie la racine, ou NULL si invalide/vide. ---
JsonValue *json_parse(Arena *a, const char *text, int len);

// --- Accesseurs (tous surs si v == NULL : renvoient la valeur par defaut). ---
JsonValue  *json_obj_get(const JsonValue *o, const char *key);   // membre d'objet, ou NULL
const char *json_str (const JsonValue *v, const char *def);
double      json_num (const JsonValue *v, double def);
int         json_int (const JsonValue *v, int def);
int         json_bool(const JsonValue *v, int def);
int         json_arr_count(const JsonValue *v);
JsonValue  *json_arr_at(const JsonValue *v, int i);

// Raccourcis "membre d'objet -> valeur typee".
const char *json_get_str (const JsonValue *o, const char *key, const char *def);
int         json_get_int (const JsonValue *o, const char *key, int def);
double      json_get_num (const JsonValue *o, const char *key, double def);
int         json_get_bool(const JsonValue *o, const char *key, int def);

// --- Writer : buffer heap qui grossit ; gere les virgules + l'indentation tout seul. ---
typedef struct {
    char *buf;
    int   len, cap;
    int   depth;       // niveau d'indentation courant
    int   need_comma;  // une virgule est-elle requise avant le prochain element ?
    int   after_key;   // la derniere ecriture etait une cle -> la valeur suit sans virgule/saut
    int   failed;      // un agrandissement a ete refuse : le texte est INCOMPLET, ne pas l'ecrire
} JsonW;

void  json_w_init(JsonW *w);
void  json_w_free(JsonW *w);
const char *json_w_cstr(JsonW *w);   // chaine terminee par 0 (valide jusqu'au prochain append)

void json_w_obj_begin(JsonW *w);   void json_w_obj_end(JsonW *w);
void json_w_arr_begin(JsonW *w);   void json_w_arr_end(JsonW *w);
void json_w_key(JsonW *w, const char *key);   // pose "key": avant une valeur (dans un objet)

// Valeurs (a appeler apres json_w_key dans un objet, ou directement dans un tableau).
void json_w_str (JsonW *w, const char *s);
void json_w_int (JsonW *w, long v);
void json_w_num (JsonW *w, double v);
void json_w_bool(JsonW *w, int v);

// Raccourcis "cle: valeur" dans un objet.
void json_w_kv_str (JsonW *w, const char *key, const char *s);
void json_w_kv_int (JsonW *w, const char *key, long v);
void json_w_kv_num (JsonW *w, const char *key, double v);
void json_w_kv_bool(JsonW *w, const char *key, int v);

#ifdef __cplusplus
}
#endif

#endif // JSON_H
