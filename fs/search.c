// fs/search.c — pipeline de recherche recursive parallele (extrait de main.c).
// Code deplace VERBATIM ; voir search.h pour l'API et l'etat partage.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stddef.h>   // offsetof (table des arenes du panneau)
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <wchar.h>
#include "search.h"
#include "app.h"
#include "ntdll_dir.h"
#include "sizes.h"     // sizes_media_hdd : disque dur ou non
#include "arena.h"
#include "files.h"
#include "filter.h"
#include "search_match.h"
#include "query.h"
#include "pool.h"
#include "zipfmt.h"   // recherche DANS une archive .zip (index depuis le repertoire central)

// =============================== § Recherche parallele ========================
// === Recherche recursive PARALLELE (fork-join sur le threadpool) ===
//
// Le parcours est reparti sur plusieurs threads (fork-join). Etat PARTAGE par
// recherche (SearchShared) : requete, generation, panneau, compteur atomique de jobs en
// cours (`outstanding`), total de resultats. Chaque job (SearchJob) parcourt recursivement
// ; pour chaque sous-dossier, soit il le CONFIE a un nouveau job (si `outstanding` est sous
// un plafond -> le travail se repand sur les coeurs), soit il le traite EN LIGNE (sinon ->
// borne le nombre de jobs et la memoire). Le DERNIER job (outstanding -> 0) emet le "done".
// Resultats publies PAR LOTS dans g_search_queue (deja multi-producteurs). Superseding par
// generation : g_search_cur_gen[pane] ; chaque job le lit pour s'arreter tot.

#define SEARCH_FANOUT_CAP 256   // nb max de jobs de recherche en vol (borne jobs + memoire)
#define SEARCH_BATCH      16    // sous-dossiers groupes par tache threadpool (moins de soumissions)

// Etat local d'UN worker (un par thread du pool participant a la recherche). Vit dans
// le heap ; pointeur en TLS pour que chaque thread retrouve le sien entre les jobs. Tout
// ce que le worker scanne va dans SES propres arenes (zero contention avec les autres).
typedef struct WorkerLocal {
    int        gen;            // = sh->gen pour reconnaitre les WorkerLocal perimes
    int        worker_id;      // 0..K-1, attribue dans l'ordre d'apparition
    Arena      entries_arena;  // FileEntry[] (FileEntry pousses contigus)
    FileEntry *entries;        // base = premier push
    Arena      str_arena;      // noms + reldirs empaquetes (longueur variable)
    Arena      keys_arena;     // cles de tri LCMAP_SORTKEY len-prefixees
    Arena      reldirp_arena;  // char** vers strings dans str_arena
    char     **reldir;
    Arena      keyp_arena;     // unsigned char** vers cles dans keys_arena
    unsigned char **keyp;
    Arena      foldp_arena;    // char** vers noms PRE-REPLIES (dans str_arena)
    char     **foldn;
    Arena      bkeys_arena;    // uint32_t bkey[] : bucket-key precalculee (22 bits) par entree
    uint32_t  *bkeys;          // base = premier push
    Arena      tails_arena;    // uint64_t tail[] : 8 octets de cle (des l'octet 2) big-endian
    uint64_t  *tails;          // base = premier push (pass4 cache-amical, cf. final_merge)
    Arena      scratch_arena;  // tampons NtQuery (64 Ko/recursion) -- pile-discipline
    int        entry_count;
    int        n_folders;
    int        n_files;
} WorkerLocal;

// TLS : le pointeur vers WorkerLocal du thread courant + la gen dont il fait partie.
// __declspec(thread) = chaque thread a sa propre copie de ces variables.
__declspec(thread) WorkerLocal *t_worker;
__declspec(thread) int          t_worker_gen;

struct SearchShared {
    int              gen;
    int              pane;
    volatile LONG    outstanding;   // jobs pas encore termines (fork-join) ; 0 => fin
    volatile LONG    total;         // total emis (pour le plafond)
    volatile LONG    done;          // 1 quand outstanding atteint 0 (signal UI)
    int              bg;            // racine sur disque dur : parcours en arriere-plan
    CRITICAL_SECTION lock;          // protege workers[]/worker_count
    WorkerLocal     *workers[64];   // jusqu'a 64 threads du pool participent
    int              worker_count;
};

// Un dossier a parcourir (wide + relatif). Groupes par LOT dans un SearchJob.
typedef struct SearchDir {
    size_t        wlen;             // longueur de wpath (sans backslash final)
    wchar_t       wpath[MAX_PATH];  // dossier (wide) a parcourir
    char          rel[SEARCH_REL_W];// sous-chemin UTF-8 relatif a la racine
} SearchDir;

// UNE tache threadpool = un LOT de <=SEARCH_BATCH dossiers (moins de
// CreateThreadpoolWork/Submit/Close que 1-dossier-par-job sur les gros arbres).
typedef struct SearchJob {
    SearchShared *sh;
    int           ndir;
    SearchDir     dirs[SEARCH_BATCH];
} SearchJob;

// Etat local d'UN job pendant son parcours (passe a search_walk/search_emit).
typedef struct SearchCtx {
    SearchShared *sh;
    WorkerLocal  *wl;        // pointeur direct vers t_worker (cache pour eviter le TLS lookup)
    int           aborted;
} SearchCtx;

static void CALLBACK search_job_run(PTP_CALLBACK_INSTANCE inst, void *ctx, PTP_WORK work);  // defini plus bas
static void search_flush_batch(SearchCtx *c, SearchJob **pbatch);                            // defini plus bas

// Recherche encore d'actualite ? (generation courante, plafond non atteint)
static int search_aborted(SearchCtx *c) {
    if (c->aborted) return 1;
    // Fermeture de l'application : un parcours de C:\ entier doit lacher tout de suite,
    // sinon l'attente d'arret du pool expire et on renonce a liberer proprement.
    if (pool_aborting()) { c->aborted = 1; return 1; }
    if (g_search_cur_gen[c->sh->pane] != (LONG)c->sh->gen || c->sh->total >= SEARCH_MAX) {
        c->aborted = 1;
        return 1;
    }
    return 0;
}

// Acquiert (ou cree) le WorkerLocal du thread courant pour la recherche `sh`. Si le
// thread n'a jamais participe a CETTE gen, on alloue un nouveau WorkerLocal et on
// l'enregistre dans sh->workers[]. Sinon on reutilise celui en TLS.
static WorkerLocal *acquire_worker_local(SearchShared *sh) {
    if (t_worker && t_worker_gen == sh->gen) return t_worker;
    WorkerLocal *wl = (WorkerLocal *)malloc(sizeof(WorkerLocal));
    if (!wl) return NULL;   // l'appelant renonce a sa part : la recherche rend moins, pas rien
    memset(wl, 0, sizeof(*wl));
    wl->gen = sh->gen;
    // Grosses reserves d'adressage (gratuit en 64 bits), commit lazy. Ces tailles sont
    // PAR WORKER -- avec ~16 threads, l'usage reel est ~entries_total/16 par worker.
    wl->entries_arena = arena_create(256 * 1024 * 1024);
    wl->str_arena     = arena_create(256 * 1024 * 1024);
    wl->keys_arena    = arena_create(256 * 1024 * 1024);
    wl->reldirp_arena = arena_create(64  * 1024 * 1024);
    wl->keyp_arena    = arena_create(64  * 1024 * 1024);
    wl->foldp_arena   = arena_create(64  * 1024 * 1024);
    // bkeys : 4 octets/entree, ~16 Mo pour 4M entrees -- precalcule en parallele dans
    // search_emit (les bytes hot dans le cache), permet a final_merge de faire un
    // counting-sort cache-friendly sans relire keys_arena.
    wl->bkeys_arena   = arena_create(64  * 1024 * 1024);
    wl->tails_arena   = arena_create(128 * 1024 * 1024);   // 8 octets/entree
    // scratch : 64 Ko x ~256 niveaux max de recursion = 16 Mo, on reserve 64 Mo pour
    // marge. Sans ca, buffer[65536] sur la pile + recursion in-line -> stack overflow
    // (la stack d'un thread du pool fait 1 Mo).
    wl->scratch_arena = arena_create(64  * 1024 * 1024);

    EnterCriticalSection(&sh->lock);
    if (sh->worker_count < 64) {
        wl->worker_id = sh->worker_count;
        sh->workers[sh->worker_count++] = wl;
    } else {
        // Ne DOIT jamais arriver (pool plafonne a 48 threads max, cf. core/pool.c) :
        // un worker non enregistre = ses resultats PERDUS au merge. On le crie.
        LOG("search: workers[] PLEIN (64) -- resultats du thread %lu PERDUS !",
            GetCurrentThreadId());
    }
    LeaveCriticalSection(&sh->lock);

    t_worker = wl;
    t_worker_gen = sh->gen;
    return wl;
}

// Ajoute une entree dans les arenes LOCALES du worker. Aucune queue, aucun lock global :
// chaque worker ecrit dans SON espace, c'est ca qui rend l'indexation parallele rapide.
static void search_emit(SearchCtx *c, const wchar_t *wname, const char *nameu8, const char *rel,
                        unsigned long long size, unsigned long long mtime, int is_dir) {
    WorkerLocal *wl = c->wl;

    // Empaquete le nom dans str_arena (longueur exacte).
    size_t nl = strlen(nameu8) + 1;
    char *nm = (char *)arena_push(&wl->str_arena, nl, 1);
    memcpy(nm, nameu8, nl);

    // Pousse l'entree (FileEntry contiguus dans entries_arena).
    FileEntry *e = arena_push_struct(&wl->entries_arena, FileEntry);
    if (wl->entry_count == 0) wl->entries = e;   // base = premier push
    memset(e, 0, sizeof(*e));
    e->name       = nm;
    e->size       = size;
    e->mtime      = mtime;
    e->is_dir     = is_dir;
    e->size_ready = is_dir ? 0 : 1;

    // Empaquete le reldir et son pointeur.
    size_t rl = strlen(rel) + 1;
    char *rd = (char *)arena_push(&wl->str_arena, rl, 1);
    memcpy(rd, rel, rl);
    char **rp = arena_push_struct(&wl->reldirp_arena, char *);
    if (wl->entry_count == 0) wl->reldir = rp;
    *rp = rd;

    // Nom PRE-REPLIE (minuscule + sans accents) calcule ICI, en parallele, depuis wname.
    // Empaquete dans str_arena (adoptee par final_merge -> reste vivante). La recherche
    // filtrera ensuite par un simple strstr, meme sur des noms non-ASCII, sans appel NLS.
    char foldbuf[1024];
    int fl = smatch_fold_w(wname, foldbuf, sizeof(foldbuf)) + 1;   // +1 pour le \0
    char *fd = (char *)arena_push(&wl->str_arena, (size_t)fl, 1);
    memcpy(fd, foldbuf, (size_t)fl);
    char **fp = arena_push_struct(&wl->foldp_arena, char *);
    if (wl->entry_count == 0) wl->foldn = fp;
    *fp = fd;

    // Cle de tri (LCMAP_SORTKEY) calculee ICI, dans le worker (parallele). UN SEUL appel
    // NLS dans le cas chaud (B3) : buffer SPECULATIF sur la pile, assez grand pour ~99 %
    // des noms ; si la cle deborde, repli sur le schema classique mesurer-puis-remplir.
    // NB : pour LCMAP_SORTKEY, cchDest est en OCTETS et la destination recoit des octets
    // (le prototype wchar_t* de l'API est historique).
    unsigned char kscratch[1024];
    int klen = LCMapStringW(LOCALE_USER_DEFAULT, LCMAP_SORTKEY | FILES_NAME_COLLATE, wname, -1,
                            (wchar_t *)kscratch, (int)sizeof(kscratch));
    unsigned char *kr;
    if (klen > 0) {          // cas chaud : la cle tient dans le scratch -> memcpy dans l'arene
        kr = (unsigned char *)arena_push(&wl->keys_arena, sizeof(int) + (size_t)klen, _Alignof(int));
        memcpy(kr, &klen, sizeof(int));
        memcpy(kr + sizeof(int), kscratch, (size_t)klen);
    } else {                 // deborde (ERROR_INSUFFICIENT_BUFFER) : mesurer puis remplir (rare)
        klen = LCMapStringW(LOCALE_USER_DEFAULT, LCMAP_SORTKEY | FILES_NAME_COLLATE, wname, -1, NULL, 0);
        if (klen <= 0) klen = 1;
        kr = (unsigned char *)arena_push(&wl->keys_arena, sizeof(int) + (size_t)klen, _Alignof(int));
        memcpy(kr, &klen, sizeof(int));
        kr[sizeof(int)] = 0;   // si le remplissage echoue aussi : cle d'un octet nul, deterministe
        LCMapStringW(LOCALE_USER_DEFAULT, LCMAP_SORTKEY | FILES_NAME_COLLATE, wname, -1,
                     (wchar_t *)(kr + sizeof(int)), klen);
    }
    unsigned char **kp = arena_push_struct(&wl->keyp_arena, unsigned char *);
    if (wl->entry_count == 0) wl->keyp = kp;
    *kp = kr;

    // Bucket-key precalculee (22 bits = 21 prefix + 1 !is_dir, dirs avant files au tri).
    // Les bytes lus sont HOT dans le cache : on vient de les ecrire ci-dessus.
    const unsigned char *kb = kr + sizeof(int);
    uint32_t b0 = (klen >= 1) ? kb[0] : 0;
    uint32_t b1 = (klen >= 2) ? kb[1] : 0;
    uint32_t b2 = (klen >= 3) ? kb[2] : 0;
    uint32_t bkey = (((b0 << 16) | (b1 << 8) | b2) >> 3) | (is_dir ? 0u : (1u << 21));
    uint32_t *bp = arena_push_struct(&wl->bkeys_arena, uint32_t);
    if (wl->entry_count == 0) wl->bkeys = bp;
    *bp = bkey;

    // Tail-key (B1) : 8 octets de la cle A PARTIR DE L'OCTET 2, packes big-endian ->
    // uint64 comparable directement (equivaut a memcmp). Cle plus courte = zero-pad :
    // les octets d'une sortkey sont non-nuls (sauf le terminateur), le pad trie donc
    // les cles courtes d'abord, comme le depart alen-blen du comparateur complet.
    uint64_t tail = 0;
    {
        int avail = klen - 2;
        if (avail > 8) avail = 8;
        for (int t2 = 0; t2 < avail; t2++) tail |= (uint64_t)kb[2 + t2] << (56 - 8 * t2);
    }
    uint64_t *tp2 = arena_push_struct(&wl->tails_arena, uint64_t);
    if (wl->entry_count == 0) wl->tails = tp2;
    *tp2 = tail;

    if (is_dir) wl->n_folders++;
    else        wl->n_files++;
    wl->entry_count++;
    InterlockedIncrement(&c->sh->total);
}

// Parcours recursif d'un dossier via NtQueryDirectoryFile (API native NTDLL). Au lieu
// d'appeler FindNextFileW (une entree par syscall), on remplit un buffer de 64 Ko avec
// plusieurs centaines d'entrees par appel -- ~1,5-2x plus rapide sur les gros volumes.
// Le buffer est sur la PILE : OK car search_walk est appele depuis un job du pool, et
// la stack d'un thread du pool fait 1 Mo par defaut.
// Indexe une archive .zip : UNE passe sur le repertoire central (deja en memoire), chaque
// entree part dans search_emit comme si elle venait du disque (cles de tri, nom replie,
// bucket-key : tout le pipeline aval est identique). Pas de recursion, pas de sous-jobs.
static void search_walk_zip(SearchCtx *c, const char *zippath, const char *inner, const char *rel_base) {
    ZipArchive za;
    if (!zip_open(zippath, &za)) return;
    size_t il = strlen(inner);
    for (int i = 0; i < za.count; i++) {
        if (search_aborted(c)) break;
        ZipEntry *e = &za.entries[i];
        const char *nm = e->name;
        if (il) {                                    // sous-arbre demande uniquement
            if (_strnicmp(nm, inner, il) != 0 || nm[il] != '/') continue;
            nm += il + 1;
        }
        if (!nm[0]) continue;
        const char *slash = strrchr(nm, '/');
        const char *leaf = slash ? slash + 1 : nm;
        if (!leaf[0]) continue;
        char rel[1024];
        if (slash) {                                 // Emplacement relatif, separateurs '\'
            size_t dl = (size_t)(slash - nm);
            char sub[1024];
            if (dl >= sizeof(sub)) continue;
            memcpy(sub, nm, dl);
            sub[dl] = 0;
            for (char *q = sub; *q; q++) if (*q == '/') *q = '\\';
            if (rel_base[0]) snprintf(rel, sizeof(rel), "%s\\%s", rel_base, sub);
            else             snprintf(rel, sizeof(rel), "%s", sub);
        } else {
            snprintf(rel, sizeof(rel), "%s", rel_base);
        }
        wchar_t wname[520];
        if (MultiByteToWideChar(CP_UTF8, 0, leaf, -1, wname, 520) <= 0) continue;
        search_emit(c, wname, leaf, rel, e->usize, e->mtime, e->is_dir);
    }
    zip_close(&za);
}

static void search_walk(SearchCtx *c, wchar_t *wpath, size_t wlen, const char *rel) {
    if (search_aborted(c)) return;
    if (wlen == 0 || wlen + 1 >= MAX_PATH) return;
    {   // Dossier VIRTUEL (dans une archive .zip) : indexer depuis le repertoire central.
        char p8[1024];
        if (WideCharToMultiByte(CP_UTF8, 0, wpath, -1, p8, sizeof(p8), NULL, NULL) > 0) {
            char zp[1024], zi[1024];
            if (zip_split_path(p8, zp, sizeof(zp), zi, sizeof(zi))) {
                search_walk_zip(c, zp, zi, rel);
                return;
            }
        }
    }

    // Ouvre le dossier en lecture du contenu. FILE_FLAG_BACKUP_SEMANTICS est requis pour
    // ouvrir un dossier avec CreateFileW (sinon CreateFileW echoue sur les dossiers).
    // Cas particulier: une racine de lecteur "X:" doit etre passee comme "X:\\" -- sans
    // backslash, Windows interprete "X:" comme le CWD du lecteur X (et pas le root).
    const wchar_t *openpath = wpath;
    wchar_t rootbuf[4];
    if (wlen == 2 && wpath[1] == L':') {
        rootbuf[0] = wpath[0];
        rootbuf[1] = L':';
        rootbuf[2] = L'\\';
        rootbuf[3] = 0;
        openpath = rootbuf;
    }
    HANDLE h = CreateFileW(openpath, FILE_LIST_DIRECTORY,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (h == INVALID_HANDLE_VALUE) return;

    // Buffer NtQuery dans l'arene scratch du worker (pas la pile : 64 Ko x recursion
    // depasse la stack de 1 Mo des threads du pool). Pile-discipline via pop_to.
    WorkerLocal *wl_scratch = c->wl;
    size_t scratch_mark = wl_scratch->scratch_arena.pos;
    char *buffer = (char *)arena_push(&wl_scratch->scratch_arena, 65536, 16);
    IO_STATUS_BLOCK_LOCAL iosb;
    BOOLEAN restart = TRUE;
    SearchJob *batch = NULL;   // lot de sous-dossiers en cours d'accumulation

    for (;;) {
        NTSTATUS status = pNtQueryDirectoryFile(
            h, NULL, NULL, NULL, &iosb,
            buffer, 65536,
            FileDirectoryInformation,
            FALSE,    // ReturnSingleEntry : on veut REMPLIR le buffer
            NULL,     // pas de filtre nom
            restart); // TRUE au 1er appel, FALSE ensuite -- l'OS tient le curseur
        if (!NT_SUCCESS(status)) break;   // STATUS_NO_MORE_FILES ou erreur -> fin
        restart = FALSE;

        // Iteration sur les entrees concatenees dans le buffer (NextEntryOffset chaine).
        FILE_DIRECTORY_INFORMATION_LOCAL *fdi =
            (FILE_DIRECTORY_INFORMATION_LOCAL *)buffer;
        for (;;) {
            int name_chars = (int)(fdi->FileNameLength / sizeof(wchar_t));
            int skip = (name_chars == 1 && fdi->FileName[0] == L'.') ||
                       (name_chars == 2 && fdi->FileName[0] == L'.' && fdi->FileName[1] == L'.');
            if (!skip && name_chars > 0 && name_chars < 768) {
                wchar_t wname[768];
                memcpy(wname, fdi->FileName, (size_t)name_chars * sizeof(wchar_t));
                wname[name_chars] = 0;

                char nameu8[768];
                if (WideCharToMultiByte(CP_UTF8, 0, wname, -1,
                                        nameu8, sizeof(nameu8), NULL, NULL) != 0) {
                    int is_dir = (fdi->FileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
                    search_emit(c, wname, nameu8, rel,
                                is_dir ? 0 : (unsigned long long)fdi->EndOfFile.QuadPart,
                                (unsigned long long)fdi->LastWriteTime.QuadPart, is_dir);
                    if (search_aborted(c)) goto done;

                    if (is_dir && !(fdi->FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
                        && wlen + 1 + (size_t)name_chars < MAX_PATH) {
                        char childrel[SEARCH_REL_W];
                        size_t rlen = strlen(rel), add = strlen(nameu8);
                        int ok = 1;
                        if (rlen == 0) {
                            if (add >= SEARCH_REL_W) ok = 0;
                            else memcpy(childrel, nameu8, add + 1);
                        } else {
                            if (rlen + 1 + add >= SEARCH_REL_W) ok = 0;
                            else {
                                memcpy(childrel, rel, rlen);
                                childrel[rlen] = '\\';
                                memcpy(childrel + rlen + 1, nameu8, add + 1);
                            }
                        }
                        if (ok) {
                            wpath[wlen] = L'\\';
                            memcpy(wpath + wlen + 1, wname,
                                   ((size_t)name_chars + 1) * sizeof(wchar_t));
                            size_t childwlen = wlen + 1 + (size_t)name_chars;
                            if (batch == NULL) {                 // (re)ouvre un lot
                                batch = (SearchJob *)malloc(sizeof(SearchJob));
                                if (batch) { batch->sh = c->sh; batch->ndir = 0; }
                            }
                            if (batch) {                         // empile le sous-dossier dans le lot
                                SearchDir *d = &batch->dirs[batch->ndir++];
                                d->wlen = childwlen;
                                memcpy(d->wpath, wpath, (childwlen + 1) * sizeof(wchar_t));
                                snprintf(d->rel, sizeof(d->rel), "%s", childrel);
                                if (batch->ndir == SEARCH_BATCH) // lot plein -> soumettre (ou en ligne si cap atteint)
                                    search_flush_batch(c, &batch);
                            } else {
                                search_walk(c, wpath, childwlen, childrel);   // malloc KO : en ligne
                            }
                            wpath[wlen] = 0;
                            if (search_aborted(c)) goto done;
                        }
                    }
                }
            }
            if (fdi->NextEntryOffset == 0) break;
            fdi = (FILE_DIRECTORY_INFORMATION_LOCAL *)
                  ((char *)fdi + fdi->NextEntryOffset);
        }
    }
done:
    if (batch) search_flush_batch(c, &batch);   // reste du lot (partiel)
    CloseHandle(h);
    arena_pop_to(&wl_scratch->scratch_arena, scratch_mark);
}

// Soumet le lot au threadpool (1 tache pour <=SEARCH_BATCH dossiers) tant qu'on est sous
// le cap de jobs en vol ; sinon (ou si annule) traite le lot EN LIGNE, sans soumission.
static void search_flush_batch(SearchCtx *c, SearchJob **pbatch) {
    SearchJob *b = *pbatch; *pbatch = NULL;
    if (!b) return;
    if (b->ndir == 0) { free(b); return; }
    SearchShared *sh = c->sh;
    if (!search_aborted(c) && sh->outstanding < SEARCH_FANOUT_CAP) {
        InterlockedIncrement(&sh->outstanding);
        pool_submit(search_job_run, b);   // le job parcourra les b->ndir dossiers
    } else {
        for (int i = 0; i < b->ndir && !search_aborted(c); i++)
            search_walk(c, b->dirs[i].wpath, b->dirs[i].wlen, b->dirs[i].rel);
        free(b);
    }
}

// Un job du pool : acquiert le WorkerLocal du thread (TLS), parcourt son dossier (en
// confiant des sous-arbres a d'autres jobs), puis decremente outstanding. Le dernier a
// decrementer signale a UI qu'on peut faire le merge final (sh n'est PAS free ici --
// UI s'en occupe via final_merge).
static void CALLBACK search_job_run(PTP_CALLBACK_INSTANCE inst, void *ctx, PTP_WORK work) {
    (void)inst;
    SearchJob   *job = (SearchJob *)ctx;
    SearchShared *sh = job->sh;

    int aborted = (g_search_cur_gen[sh->pane] != (LONG)sh->gen);
    if (!aborted) {
        // Sans WorkerLocal, ce worker n'a nulle part ou ecrire : il abandonne SA part du
        // parcours. Le decompte `outstanding` plus bas reste juste, donc la recherche se
        // termine normalement -- avec moins de resultats, mais elle se termine.
        WorkerLocal *wl = acquire_worker_local(sh);
        if (wl) {
            SearchCtx c = {0};
            c.sh = sh;
            c.wl = wl;
            // DISQUE DUR : en arriere-plan, comme l'index de noms, les tailles et la recherche
            // dans le contenu. Sur un disque a tetes, chaque lecture du parcours eloigne les tetes
            // de ce que l'utilisateur ouvre pendant ce temps -- c'est la navigation qui ramait.
            // Pas sur SSD : la recherche y garde toute sa vitesse (choix du 2026-10-22).
            int bg = sh->bg && SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
            for (int i = 0; i < job->ndir; i++)
                search_walk(&c, job->dirs[i].wpath, job->dirs[i].wlen, job->dirs[i].rel);
            if (bg) SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_END);
        }
    }

    free(job);
    if (InterlockedDecrement(&sh->outstanding) == 0) {
        // Dernier worker fini. On signale UI ; sh sera libere par final_merge (ou par
        // cancel_search qui attend deja outstanding=0 avant de free).
        InterlockedExchange(&sh->done, 1);
        PostMessageA(g_hwnd, WM_APP, 0, 0);
    }
    CloseThreadpoolWork(work);
}

// Sur le thread UI : lance l'indexation recursive depuis pane->dir. Cree juste un
// SearchShared + un job racine ; les workers s'occupent du reste (allocation locale,
// scan, merge declenche a outstanding=0). Pas d'arenes a allouer sur le pane ici :
// elles seront crees par `final_merge` quand l'indexation est terminee.
void request_search(Pane *pane, int idx) {
    double _t0 = now_ms();
    LOG("request_search pane=%d dir=\"%s\"", idx, pane->dir);

    // Les deux seules etapes faillibles, faites AVANT de toucher au panneau : plus bas on
    // incremente la generation, on allume le voyant de recherche et on oublie les resultats
    // precedents. Echouer au milieu laisserait une recherche a moitie lancee que personne ne
    // viendrait terminer -- le voyant tournerait indefiniment.
    SearchShared *sh  = (SearchShared *)malloc(sizeof(SearchShared));
    SearchJob    *job = (SearchJob *)malloc(sizeof(SearchJob));
    if (!sh || !job) { free(job); free(sh); return; }

    pane->searching             = 1;
    pane->search_done           = 0;
    pane->search_gen++;
    InterlockedExchange(&g_search_cur_gen[idx], (LONG)pane->search_gen);
    pane->search_query[0]       = 0;
    snprintf(pane->search_root, sizeof(pane->search_root), "%s", pane->dir);
    pane->search_t0_ms          = GetTickCount64();
    pane->search_index_ms       = 0;
    pane->search_total_folders  = 0;
    pane->search_total_files    = 0;
    pane->search_match_folders  = 0;
    pane->search_match_files    = 0;
    pane->search_truncated      = 0;
    pane->search_files.entries  = NULL;
    pane->search_files.count    = 0;
    pane->search_reldir         = NULL;
    pane->search_keyp           = NULL;
    pane->search_bkeys          = NULL;
    pane->search_sorted         = NULL;
    pane->search_sorted_count   = 0;
    pane->search_filtered       = NULL;
    pane->search_filtered_count = 0;
    pane->selected = -1; pane->anchor = -1; pane->scroll_y = 0;

    memset(sh, 0, sizeof(*sh));
    sh->gen         = pane->search_gen;
    sh->pane        = idx;
    sh->bg          = sizes_media_hdd(pane->dir);
    sh->outstanding = 1;          // le job racine compte pour 1
    InitializeCriticalSection(&sh->lock);
    pane->search_shared = sh;

    job->sh = sh;
    job->ndir = 1;
    job->dirs[0].rel[0] = 0;
    size_t wl = 0;
    if (MultiByteToWideChar(CP_UTF8, 0, pane->dir, -1, job->dirs[0].wpath, MAX_PATH) > 0) {
        wl = wcslen(job->dirs[0].wpath);
        while (wl > 0 && job->dirs[0].wpath[wl - 1] == L'\\') job->dirs[0].wpath[--wl] = 0;
    }
    job->dirs[0].wlen = wl;
    pool_submit(search_job_run, job);
    LOG("request_search done in %.1f ms (gen=%d)", now_ms() - _t0, pane->search_gen);
}

// Les arenes que le PANNEAU garde d'une recherche a l'autre. Une seule table, parcourue par
// la creation, la remise a zero et la liberation. Les enumerer a la main aux trois endroits a
// deja coute une fuite : search_arena_t etait creee et reinitialisee, jamais rendue -- chaque
// recherche en abandonnait donc une entiere, soit 8 octets par entree indexee.
typedef struct { size_t off; size_t elem; } PaneArena;
static const PaneArena PANE_ARENAS[] = {
    { offsetof(Pane, search_arena_e),      sizeof(FileEntry)       },
    { offsetof(Pane, search_arena_r),      sizeof(char *)          },
    { offsetof(Pane, search_arena_kp),     sizeof(unsigned char *) },
    { offsetof(Pane, search_arena_b),      sizeof(uint32_t)        },
    { offsetof(Pane, search_arena_sorted), sizeof(int)             },
    { offsetof(Pane, search_arena_f),      sizeof(int)             },
    { offsetof(Pane, search_arena_fp),     sizeof(char *)          },
    { offsetof(Pane, search_arena_t),      sizeof(uint64_t)        },
};
#define PANE_ARENA_N ((int)(sizeof(PANE_ARENAS) / sizeof(PANE_ARENAS[0])))

static Arena *pane_arena(Pane *pn, int i) {
    return (Arena *)((char *)pn + PANE_ARENAS[i].off);
}
static void pane_arenas_free(Pane *pn) {
    for (int i = 0; i < PANE_ARENA_N; i++) {
        Arena *a = pane_arena(pn, i);
        if (a->base) arena_destroy(a);
    }
}

// Rend un WorkerLocal et TOUTES ses arenes. Une arene deja ADOPTEE par le panneau a sa base
// mise a NULL par l'adoption : c'est ce marquage, et lui seul, qui distingue "donnee au
// panneau, encore lue" de "a rendre maintenant".
//
// Point unique de demontage, et il doit le rester. Il a existe deux listes ecrites a la main
// -- une pour la fin normale, une pour l'annulation -- et elles avaient DIVERGE : la premiere
// oubliait scratch_arena et le bloc lui-meme, la seconde oubliait tails_arena. Chaque
// recherche laissait donc derriere elle une quarantaine de mega-octets par indexation d'un
// gros volume, sans que rien ne le signale. Ajouter une arene a la structure sans l'ajouter
// ici reste possible, mais il n'y a plus qu'un seul endroit ou y penser.
static void worker_local_free(WorkerLocal *wl) {
    if (!wl) return;
    if (wl->entries_arena.base) arena_destroy(&wl->entries_arena);
    if (wl->str_arena.base)     arena_destroy(&wl->str_arena);
    if (wl->keys_arena.base)    arena_destroy(&wl->keys_arena);
    if (wl->reldirp_arena.base) arena_destroy(&wl->reldirp_arena);
    if (wl->keyp_arena.base)    arena_destroy(&wl->keyp_arena);
    if (wl->foldp_arena.base)   arena_destroy(&wl->foldp_arena);
    if (wl->bkeys_arena.base)   arena_destroy(&wl->bkeys_arena);
    if (wl->tails_arena.base)   arena_destroy(&wl->tails_arena);
    if (wl->scratch_arena.base) arena_destroy(&wl->scratch_arena);
    free(wl);
}

// Libere un SearchShared + tous ses WorkerLocal. A appeler quand outstanding == 0.
static void search_shared_free(SearchShared *sh) {
    for (int w = 0; w < sh->worker_count; w++) worker_local_free(sh->workers[w]);
    DeleteCriticalSection(&sh->lock);
    free(sh);
}

// Attend synchronement que tous les workers en vol se finissent (ils abortent vite via
// `g_search_cur_gen` mismatch), puis libere. Utilisable depuis tab_free / cancel_search
// sans connaitre les internes de SearchShared.
void search_shared_wait_then_free(SearchShared *sh) {
    while (sh->outstanding > 0) Sleep(1);
    search_shared_free(sh);
}

// Sur le thread UI : sort du mode recherche, rend la memoire. Attend synchronement que
// les workers se finissent (ils abortent vite via `g_search_cur_gen` mismatch) avant de
// liberer le SearchShared, sinon on aurait un use-after-free.
void cancel_search(Pane *pane, int idx) {
    if (!pane->searching) return;
    LOG("cancel_search pane=%d gen=%d", idx, pane->search_gen);
    pane->search_gen++;
    InterlockedExchange(&g_search_cur_gen[idx], (LONG)pane->search_gen);

    if (pane->search_shared) {
        search_shared_wait_then_free(pane->search_shared);  // workers abortent au prochain check
        pane->search_shared = NULL;
    }

    // Liberer les arenes du pane si un merge precedent les avait remplies.
    pane_arenas_free(pane);

    // Liberer les arenes str/keys ADOPTEES des workers du merge precedent.
    for (int i = 0; i < pane->search_worker_arenas_count; i++) {
        if (pane->search_worker_arenas[i].base)
            arena_destroy(&pane->search_worker_arenas[i]);
    }
    pane->search_worker_arenas_count = 0;

    pane->searching             = 0;
    pane->search_done           = 0;
    pane->search_truncated      = 0;
    pane->search_query[0]       = 0;
    pane->search_files.entries  = NULL;
    pane->search_files.count    = 0;
    pane->search_reldir         = NULL;
    pane->search_keyp           = NULL;
    pane->search_bkeys          = NULL;
    pane->search_sorted         = NULL;
    pane->search_sorted_count   = 0;
    pane->search_filtered       = NULL;
    pane->search_filtered_count = 0;
    pane->search_t0_ms          = 0;
    pane->search_index_ms       = 0;
    pane->search_total_folders  = 0;
    pane->search_total_files    = 0;
    pane->search_match_folders  = 0;
    pane->search_match_files    = 0;
    pane->selected = -1; pane->anchor = -1; pane->scroll_y = 0;
}

// Pass 4 : comparaison par cle COMPLETE (fallback des egalites de tail-key).
static int pass4_full(unsigned char **keyp, int ia, int ib) {
    const unsigned char *ar = keyp[ia];
    const unsigned char *br = keyp[ib];
    int alen, blen;
    memcpy(&alen, ar, sizeof(int));
    memcpy(&blen, br, sizeof(int));
    int m = alen < blen ? alen : blen;
    int c = memcmp(ar + sizeof(int), br + sizeof(int), (size_t)m);
    if (c == 0) c = alen - blen;
    return c;
}

// Comparator pour qsort_s utilise en pass 4 (gros buckets ou les sortkeys partagent le
// prefixe -- ex. amd64_microsoft-windows-* dans C:\Windows\WinSxS). B1 : on compare
// d'abord les TAIL-KEYS (tableau uint64 contigu, ~1 cache miss leger) et on ne suit
// keyp vers l'arene des cles (60 Mo, acces aleatoires) qu'en cas d'egalite (rare).
typedef struct { const uint64_t *tails; unsigned char **keyp; } Pass4Ctx;
static int pass4_cmp(void *ctx, const void *a, const void *b) {
    const Pass4Ctx *cx = (const Pass4Ctx *)ctx;
    int ia = *(const int *)a;
    int ib = *(const int *)b;
    uint64_t ta = cx->tails[ia], tb = cx->tails[ib];
    if (ta != tb) return (ta < tb) ? -1 : 1;
    return pass4_full(cx->keyp, ia, ib);
}

// =============================== § Recherche : merge ==========================
// === Le merge final ===
// Appele par UI quand sh->done = 1. Concatene les entries de tous les workers dans les
// arenes du pane, bucket-trie le tout, produit search_sorted (l'ordre canonique) + un
// search_filtered initial (tout, filtre vide). ADOPTE les str/keys arenas des workers
// (sinon les pointeurs name/keyp dans search_files seraient pendulants).
static void final_merge(Pane *pn) {
    SearchShared *sh = pn->search_shared;
    if (!sh) return;
    double _t0 = now_ms();

    // 1. Totaux et stats
    int wcount = sh->worker_count;   // capture (sh est libere avant le LOG final)
    int total_entries = 0, total_folders = 0, total_files = 0;
    for (int w = 0; w < sh->worker_count; w++) {
        WorkerLocal *wl = sh->workers[w];
        total_entries += wl->entry_count;
        total_folders += wl->n_folders;
        total_files   += wl->n_files;
    }
    int truncated = 0;
    if (total_entries > SEARCH_MAX) { total_entries = SEARCH_MAX; truncated = 1; }
    pn->search_total_folders = total_folders;
    pn->search_total_files   = total_files;
    pn->search_truncated     = truncated;

    // 2. Allouer les arenes du pane (1ere fois) ou les reset (recherche suivante).
    if (!pn->search_arena_e.base) {
        for (int i = 0; i < PANE_ARENA_N; i++)
            *pane_arena(pn, i) = arena_create((size_t)SEARCH_MAX * PANE_ARENAS[i].elem);
    } else {
        for (int i = 0; i < PANE_ARENA_N; i++) arena_reset(pane_arena(pn, i));
        // Liberer les arenes adoptees du merge precedent.
        for (int i = 0; i < pn->search_worker_arenas_count; i++) {
            if (pn->search_worker_arenas[i].base)
                arena_destroy(&pn->search_worker_arenas[i]);
        }
        pn->search_worker_arenas_count = 0;
    }
    pn->search_files.entries = (FileEntry *)pn->search_arena_e.base;
    pn->search_reldir        = (char **)pn->search_arena_r.base;
    pn->search_foldn         = (char **)pn->search_arena_fp.base;
    pn->search_keyp          = (unsigned char **)pn->search_arena_kp.base;
    pn->search_bkeys         = (uint32_t *)pn->search_arena_b.base;
    pn->search_tails         = (uint64_t *)pn->search_arena_t.base;
    pn->search_sorted        = (int *)pn->search_arena_sorted.base;
    pn->search_filtered      = (int *)pn->search_arena_f.base;

    // 3. Concat des workers (entries / reldir / keyp / bkeys) + ADOPTION des str/keys
    //    arenas (entries.name et keyp[i] pointent dedans, faut les garder vivantes).
    int global_idx = 0;
    for (int w = 0; w < sh->worker_count; w++) {
        WorkerLocal *wl = sh->workers[w];
        int n = wl->entry_count;
        if (global_idx + n > total_entries) n = total_entries - global_idx;
        if (n <= 0) {
            // Au-dela du plafond : ce worker ne donne rien au panneau, tout lui revient.
            worker_local_free(wl);
            sh->workers[w] = NULL;
            continue;
        }
        FileEntry *e_dst = arena_push_array(&pn->search_arena_e, FileEntry, n);
        memcpy(e_dst, wl->entries, (size_t)n * sizeof(FileEntry));
        char **r_dst = arena_push_array(&pn->search_arena_r, char *, n);
        memcpy(r_dst, wl->reldir, (size_t)n * sizeof(char *));
        char **fn_dst = arena_push_array(&pn->search_arena_fp, char *, n);
        memcpy(fn_dst, wl->foldn, (size_t)n * sizeof(char *));
        unsigned char **k_dst = arena_push_array(&pn->search_arena_kp, unsigned char *, n);
        memcpy(k_dst, wl->keyp, (size_t)n * sizeof(unsigned char *));
        uint32_t *bk_dst = arena_push_array(&pn->search_arena_b, uint32_t, n);
        memcpy(bk_dst, wl->bkeys, (size_t)n * sizeof(uint32_t));
        uint64_t *t_dst = arena_push_array(&pn->search_arena_t, uint64_t, n);
        memcpy(t_dst, wl->tails, (size_t)n * sizeof(uint64_t));
        global_idx += n;

        // Adopter str + keys (les pointeurs name/keyp y pointent).
        if (pn->search_worker_arenas_count + 2 <= 128) {
            pn->search_worker_arenas[pn->search_worker_arenas_count++] = wl->str_arena;
            pn->search_worker_arenas[pn->search_worker_arenas_count++] = wl->keys_arena;
            wl->str_arena.base = NULL;     // marque adoptee (ne pas re-detruire)
            wl->keys_arena.base = NULL;
        }
        // Tout ce qui n'a pas ete adopte juste au-dessus revient au worker.
        worker_local_free(wl);
        sh->workers[w] = NULL;
    }
    pn->search_files.count = global_idx;

    // 4. Counting sort sur les bucket-keys precalculees (4M buckets = 22 bits).
    //    On utilise UN SEUL tableau `counts[NB+1]` qui sert successivement de :
    //    (a) compteur par bucket  (b) prefix-sum -> position de debut de chaque bucket
    //    (c) curseur d'ecriture pendant le placement  (d) bornes pour le tri intra-bucket.
    //    Memoire temp : 16 Mo (16 Mo + 1 int). Zero malloc, zero realloc.
    int N = pn->search_files.count;
    const uint32_t NB = 1u << 22;
    Arena work = arena_create(((size_t)NB + 1) * sizeof(int));
    int *counts = arena_push_array(&work, int, NB + 1);
    memset(counts, 0, ((size_t)NB + 1) * sizeof(int));

    // Pass 1 : compter. Lecture sequentielle de search_bkeys -> ecriture random dans
    // counts (16 Mo, deborde L3 mais l'acces a forte localite : les prefixes de tri
    // se ressemblent par paquets).  NB : on shifte vers `counts[b+1]++` pour que le
    // prefix-sum donne directement counts[b] = debut du bucket b.
    for (int i = 0; i < N; i++) counts[pn->search_bkeys[i] + 1]++;

    // Pass 2 : prefix-sum in-place. counts[b] = somme(counts[0..b-1]) = debut du bucket b.
    //          counts[NB] = N (total).
    for (uint32_t b = 1; b <= NB; b++) counts[b] += counts[b - 1];

    // Pass 3 : placement. counts[b] joue le role de curseur ; apres ecriture il avance.
    //          Apres ce passage, counts[b] vaut la FIN du bucket b (= debut du bucket b+1).
    int *sorted = arena_push_array(&pn->search_arena_sorted, int, N);
    for (int i = 0; i < N; i++) sorted[counts[pn->search_bkeys[i]]++] = i;

    // Pass 4 : tri intra-bucket. Avec 4M buckets, AVG = 0.35 entree/bucket -- mais
    //          la distribution est tres inegale (ex. C:\Windows\WinSxS : 100k+ fichiers
    //          amd64_microsoft-windows-* partagent le meme prefixe 3 octets de sortkey,
    //          donc tombent dans le meme bucket). Hybride : insertion-sort pour les
    //          petits buckets (cache-amical, peu de comparaisons), qsort_s pour les gros
    //          (O(n log n) au lieu de O(n^2)).
    int prev_end = 0;
    for (uint32_t b = 0; b < NB; b++) {
        int end = counts[b];
        int n = end - prev_end;
        if (n > 1) {
            int *base = sorted + prev_end;
            if (n <= 32) {
                for (int j = 1; j < n; j++) {   // B1 : tails d'abord, cle complete si egalite
                    int x = base[j];
                    uint64_t xt = pn->search_tails[x];
                    int k = j;
                    while (k > 0) {
                        int y = base[k - 1];
                        uint64_t yt = pn->search_tails[y];
                        int c = (xt != yt) ? ((xt < yt) ? -1 : 1)
                                           : pass4_full(pn->search_keyp, x, y);
                        if (c >= 0) break;
                        base[k] = base[k - 1];
                        k--;
                    }
                    base[k] = x;
                }
            } else {
                Pass4Ctx cx = { pn->search_tails, pn->search_keyp };
                qsort_s(base, (size_t)n, sizeof(int), pass4_cmp, &cx);
            }
        }
        prev_end = end;
    }
    pn->search_sorted_count = N;

    arena_destroy(&work);

    // 5. Filtre initial. Requete vide = VUE A PLAT : on regarde le contenu d'une arborescence,
    // pas des resultats, et les dossiers en sont retires (cf. drop_dirs dans
    // apply_search_filter -- meme regle, appliquee ici parce que ce chemin-la ne passe pas par
    // le filtre : sans requete, il n'a rien a filtrer).
    int *f_dst = arena_push_array(&pn->search_arena_f, int, N);
    int fw = 0;
    if (pn->search_query[0]) {
        memcpy(f_dst, pn->search_sorted, (size_t)N * sizeof(int));
        fw = N;
        pn->search_match_folders = total_folders;
        pn->search_match_files   = total_files;
    } else {
        for (int i = 0; i < N; i++) {
            int idx = pn->search_sorted[i];
            if (pn->search_files.entries[idx].is_dir) continue;
            f_dst[fw++] = idx;
        }
        pn->search_match_folders = 0;
        pn->search_match_files   = fw;
    }
    pn->search_filtered_count = fw;

    // 8. Liberer le SearchShared (workers deja vides, juste l'enveloppe).
    DeleteCriticalSection(&sh->lock);
    free(sh);
    pn->search_shared = NULL;

    pn->search_done = 1;
    pn->search_index_ms = GetTickCount64() - pn->search_t0_ms;
    LOG("final_merge %d files in %.1f ms (%d sorted, %d workers, index total %llu ms)",
        pn->search_files.count, now_ms() - _t0, pn->search_sorted_count, wcount,
        (unsigned long long)pn->search_index_ms);
}

// Sur le thread UI : applique un nouveau filtre au tri global deja calcule. Pas de buckets,
// pas de re-walk disque : juste un filter_match sur search_sorted (ou sur search_filtered
// en mode extension, gain ~2x sur la frappe progressive).
// Etiquettes d'un resultat : il faut son chemin complet, racine + dossier relatif + nom. Fabrique
// seulement quand la requete porte des "tag:".
static int result_tags_ok(Pane *pane, const Query *q, int idx) {
    char dir[1024], path[1024];
    const char *rel = pane->search_reldir ? pane->search_reldir[idx] : NULL;
    if (rel && rel[0]) files_path_join(dir, sizeof(dir), pane->search_root, rel);
    else               snprintf(dir, sizeof(dir), "%s", pane->search_root);
    files_path_join(path, sizeof(path), dir, pane->search_files.entries[idx].name);
    return query_tags_ok(q, path);
}

static void apply_filter_impl(Pane *pane, const char *newq, int force_full) {
    if (!pane->search_sorted) return;
    if (!force_full && strcmp(pane->search_query, newq) == 0) return;
    double _t0 = now_ms();
    FilterRelation rel = force_full ? FILTER_DISJOINT : filter_relation(pane->search_query, newq);
    // Le RETRECISSEMENT en place (FILTER_EXTENSION) suppose qu'ajouter des caracteres ne peut
    // que retirer des resultats. Vrai pour des termes de nom -- un terme exige de plus ne fait
    // qu'enlever. FAUX des qu'un mot-cle entre en jeu : en tapant "type:ima" puis "type:image",
    // le jeton passe de terme litteral (qui ne matche rien) a filtre reconnu, et le resultat
    // doit s'ELARGIR. Partir d'un jeu deja vide le garderait vide.
    // On s'interdit donc le raccourci des qu'un ':' ou un '-' apparait d'un cote ou de l'autre :
    // ce sont les deux caracteres qui peuvent changer la NATURE d'un jeton.
    if (rel == FILTER_EXTENSION &&
        (strchr(pane->search_query, ':') || strchr(newq, ':') ||
         strchr(pane->search_query, '-') || strchr(newq, '-')))
        rel = FILTER_DISJOINT;
    int w = 0, mf = 0, mfi = 0;
    LOG("apply_search_filter old=\"%s\" new=\"%s\"", pane->search_query, newq);

    // Requete analysee UNE fois ; on matche ensuite sur les noms PRE-REPLIES (search_foldn)
    // -> zero appel systeme par entree, meme sur des millions de noms accentues. Le nom BRUT
    // reste passe a cote : c'est lui qui porte l'extension.
    Query q; query_parse(&q, newq);
    int tags = query_has_tags(&q);
    // VUE A PLAT : requete vide, donc on regarde le CONTENU d'une arborescence, pas des
    // resultats. Un dossier n'y est plus une destination -- ce qu'il contient est deja dans la
    // liste, juste en dessous. Le garder ferait doublon a l'ecran et mentirait sur le compte
    // ("31 fichiers et 6 dossiers dont le contenu est deja compte").
    //
    // Des qu'une requete existe, ils reviennent : chercher un DOSSIER par son nom est legitime,
    // et la pastille "type:dossier" doit pouvoir les ramener. Le comportement suit donc la
    // question posee, sans reglage a decouvrir.
    int drop_dirs = !newq[0];

    if (rel == FILTER_EXTENSION) {
        // newq etend oldq : on tightening en place sur search_filtered.
        int prev = pane->search_filtered_count;
        for (int i = 0; i < prev; i++) {
            int idx = pane->search_filtered[i];
            if (!(drop_dirs && pane->search_files.entries[idx].is_dir) &&
                query_match_folded(&q, pane->search_files.entries[idx].name,
                                   pane->search_foldn[idx],
                                   pane->search_files.entries[idx].is_dir) &&
                (!tags || result_tags_ok(pane, &q, idx))) {
                pane->search_filtered[w++] = idx;
                if (pane->search_files.entries[idx].is_dir) mf++; else mfi++;
            }
        }
    } else {
        // Reduction ou disjoint : on re-walk le tri global.
        arena_reset(&pane->search_arena_f);
        int *f_dst = arena_push_array(&pane->search_arena_f, int, pane->search_sorted_count);
        pane->search_filtered = f_dst;
        for (int i = 0; i < pane->search_sorted_count; i++) {
            int idx = pane->search_sorted[i];
            const FileEntry *fe = &pane->search_files.entries[idx];
            // Un resultat DISPARU (supprime depuis, d'ici ou d'ailleurs) ne revient pas parce
            // qu'on change le filtre.
            int ok = !fe->is_missing && !(drop_dirs && fe->is_dir) &&
                     query_match_folded(&q, fe->name, pane->search_foldn[idx], fe->is_dir) &&
                     (!tags || result_tags_ok(pane, &q, idx));
            if (ok) {
                f_dst[w++] = idx;
                if (pane->search_files.entries[idx].is_dir) mf++; else mfi++;
            }
        }
    }
    pane->search_filtered_count = w;
    pane->search_match_folders  = mf;
    pane->search_match_files    = mfi;
    pane->scroll_y = 0;
    pane->selected = -1;
    pane->anchor   = -1;
    snprintf(pane->search_query, sizeof(pane->search_query), "%s", newq);
    LOG("apply_search_filter done -> %d matched in %.1f ms", w, now_ms() - _t0);
}

void apply_search_filter(Pane *pane, const char *newq) { apply_filter_impl(pane, newq, 0); }

void search_refilter(Pane *pane) {
    char q[128];
    snprintf(q, sizeof(q), "%s", pane->search_query);
    apply_filter_impl(pane, q, 1);
}

// Sur le thread UI : verifie si une recherche est arrivee a outstanding=0 (workers tous
// finis). Si oui, declenche final_merge qui produit la vue triee. Aussi : rafraichit les
// compteurs (total_folders / total_files) pour la barre de statut pendant l'indexation.
void consume_search_results(void) {
    for (int i = 0; i < MAX_TABS; i++) {
        if (!g_tab_used[i]) continue;
        Pane *pn = &g_tabs[i];
        SearchShared *sh = pn->search_shared;
        if (!sh) continue;
        if (sh->done) {
            final_merge(pn);
        } else {
            // Pendant l'indexation : on lit les compteurs des workers pour la barre de
            // statut. Lecture non synchronisee : les workers ecrivent concurremment des
            // ++ sur ces ints, c'est non-atomique au sens strict mais les valeurs lues
            // sont juste "approximatives" -- aucun crash possible sur int, c'est suffisant
            // pour l'affichage.
            int tf = 0, tfi = 0;
            int wc = sh->worker_count;
            for (int w = 0; w < wc; w++) {
                tf  += sh->workers[w]->n_folders;
                tfi += sh->workers[w]->n_files;
            }
            pn->search_total_folders = tf;
            pn->search_total_files   = tfi;
            // Pendant l'indexation, aucun filtre n'est encore applique, donc tous les
            // resultats "matchent" (au sens de la barre de statut "match/total").
            pn->search_match_folders = tf;
            pn->search_match_files   = tfi;
        }
    }
}

// Accesseur : jobs encore en vol (pour le heartbeat de debug de main.c). SearchShared etant
// prive a ce module, main.c passe par ici plutot que de dereferencer le pointeur opaque.
long search_outstanding(const SearchShared *sh) { return sh ? sh->outstanding : 0; }

