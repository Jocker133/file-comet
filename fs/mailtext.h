#ifndef MAILTEXT_H
#define MAILTEXT_H

#include <stddef.h>
#include <wchar.h>

// UN MAIL ENREGISTRE, LISIBLE. Deux formats :
//   .eml : le message tel qu'il circule (texte MIME). La plupart des clients l'enregistrent ainsi.
//   .msg : le format d'Outlook, un fichier compose OLE -- un petit systeme de fichiers dont chaque
//          propriete du message (objet, expediteur, corps...) est un flux.
// On en tire ce qu'un lecteur regarde : qui, a qui, quand, quoi, le corps en texte, et la liste
// des pieces jointes. Pas de rendu HTML : un corps qui n'existe qu'en HTML est reduit a son texte.

typedef struct MailAttach { char *name; unsigned long long size; } MailAttach;

typedef struct MailDoc {
    char *from, *to, *cc, *date, *subject;   // UTF-8 (malloc), NULL si absent
    unsigned long long date_ft;              // date en FILETIME UTC, 0 si illisible (`date` brute)
    char *body;                              // corps en texte UTF-8, NULL si aucun
    int   body_from_html;                    // le corps venait d'un HTML (reduit a son texte)
    MailAttach *att;
    int   natt;
} MailDoc;

// Le nom est-il celui d'un mail qu'on sait lire ? (.eml, .msg ; casse ignoree)
int  mailtext_is_name(const char *name);

// Lit le fichier (eml ou msg, reconnu au CONTENU). 1 si c'est un mail ; sinon 0 et `d` vide.
int  mailtext_load(const wchar_t *path, MailDoc *d);

// Les memes, sur un tampon (purs a l'appel : rien d'autre que le tampon n'est lu).
int  mailtext_parse_eml(const char *raw, size_t n, MailDoc *d);
int  mailtext_parse_msg(const void *raw, size_t n, MailDoc *d);

void mailtext_free(MailDoc *d);

// Mise en page texte : une ligne par en-tete present (libelle + valeur), la liste des pieces
// jointes, une ligne vide, le corps. Les libelles portent leur ponctuation ("De :", "From:").
// malloc, termine par 0 ; ni \r ni tabulation ni caractere de controle autre que \n.
enum { MAIL_LAB_FROM, MAIL_LAB_TO, MAIL_LAB_CC, MAIL_LAB_DATE, MAIL_LAB_SUBJECT, MAIL_LAB_ATTACH,
       MAIL_LAB_COUNT };
char *mailtext_format(const MailDoc *d, const char *const lab[MAIL_LAB_COUNT], size_t *out_len);

// Purs, exposes pour les tests.
// En-tete RFC 2047 ("=?utf-8?Q?caf=C3=A9?=") vers UTF-8. malloc.
char *mailtext_decode_header(const char *s, size_t n);
// Un HTML reduit a son texte : balises otees, blocs en lignes, entites resolues. NULL si vide.
char *mailtext_html_to_text(const char *html, size_t n, size_t *out_len);
// Date RFC 5322 ("Tue, 11 Nov 2026 10:00:00 +0100") -> FILETIME UTC ; 0 si illisible.
unsigned long long mailtext_parse_date(const char *s);

#endif // MAILTEXT_H
