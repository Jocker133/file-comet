// fs/pullstream.c -- decodeur qui pousse, lu a la demande. Cf. pullstream.h.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include "pullstream.h"

#define PULL_CAP (1u << 20)   // tampon entre le producteur et le lecteur

struct PullStream {
    CRITICAL_SECTION   lock;
    CONDITION_VARIABLE not_empty, not_full;
    unsigned char     *ring;
    size_t             head, count;     // [head, head + count) modulo PULL_CAP
    int                done;            // le producteur a fini (resultat dans `result`)
    int                closing;         // le lecteur ferme : le producteur doit s'arreter
    int                result;
    PullProduce        produce;
    void              *ctx;
    HANDLE             thread;
};

static int pull_emit(void *ectx, const unsigned char *p, size_t n) {
    PullStream *ps = (PullStream *)ectx;
    EnterCriticalSection(&ps->lock);
    while (n) {
        while (ps->count == PULL_CAP && !ps->closing) SleepConditionVariableCS(&ps->not_full, &ps->lock, INFINITE);
        if (ps->closing) { LeaveCriticalSection(&ps->lock); return 0; }
        size_t tail = (ps->head + ps->count) % PULL_CAP;
        size_t room = PULL_CAP - ps->count, k = n;
        if (k > room) k = room;
        if (k > PULL_CAP - tail) k = PULL_CAP - tail;
        memcpy(ps->ring + tail, p, k);
        ps->count += k; p += k; n -= k;
        WakeConditionVariable(&ps->not_empty);
    }
    LeaveCriticalSection(&ps->lock);
    return 1;
}

static DWORD WINAPI pull_thread(LPVOID arg) {
    PullStream *ps = (PullStream *)arg;
    int r = ps->produce(ps->ctx, pull_emit, ps);
    EnterCriticalSection(&ps->lock);
    ps->result = r;
    ps->done = 1;
    WakeAllConditionVariable(&ps->not_empty);
    LeaveCriticalSection(&ps->lock);
    return 0;
}

PullStream *pull_open(PullProduce produce, void *ctx) {
    PullStream *ps = (PullStream *)calloc(1, sizeof(PullStream));
    if (!ps) return NULL;
    ps->ring = (unsigned char *)malloc(PULL_CAP);
    if (!ps->ring) { free(ps); return NULL; }
    InitializeCriticalSection(&ps->lock);
    InitializeConditionVariable(&ps->not_empty);
    InitializeConditionVariable(&ps->not_full);
    ps->produce = produce;
    ps->ctx = ctx;
    // Pile large : un decodeur LZMA garde quelques dizaines de Ko d'etat, inflate ses tables.
    ps->thread = CreateThread(NULL, 1u << 20, pull_thread, ps, 0, NULL);
    if (!ps->thread) { DeleteCriticalSection(&ps->lock); free(ps->ring); free(ps); return NULL; }
    return ps;
}

long long pull_read(PullStream *ps, void *buf, size_t n) {
    if (!ps || !n) return 0;
    EnterCriticalSection(&ps->lock);
    while (ps->count == 0 && !ps->done) SleepConditionVariableCS(&ps->not_empty, &ps->lock, INFINITE);
    if (ps->count == 0) { int r = ps->result; LeaveCriticalSection(&ps->lock); return r ? 0 : -1; }
    size_t got = 0;
    while (got < n && ps->count) {
        size_t k = n - got;
        if (k > ps->count) k = ps->count;
        if (k > PULL_CAP - ps->head) k = PULL_CAP - ps->head;
        memcpy((unsigned char *)buf + got, ps->ring + ps->head, k);
        ps->head = (ps->head + k) % PULL_CAP;
        ps->count -= k; got += k;
    }
    WakeConditionVariable(&ps->not_full);
    LeaveCriticalSection(&ps->lock);
    return (long long)got;
}

int pull_skip(PullStream *ps, unsigned long long n) {
    static __declspec(thread) unsigned char sink[65536];
    while (n) {
        long long r = pull_read(ps, sink, n < sizeof(sink) ? (size_t)n : sizeof(sink));
        if (r <= 0) return 0;
        n -= (unsigned long long)r;
    }
    return 1;
}

int pull_close(PullStream *ps) {
    if (!ps) return 0;
    EnterCriticalSection(&ps->lock);
    ps->closing = 1;
    WakeAllConditionVariable(&ps->not_full);
    LeaveCriticalSection(&ps->lock);
    WaitForSingleObject(ps->thread, INFINITE);
    CloseHandle(ps->thread);
    int r = ps->done ? ps->result : 0;
    DeleteCriticalSection(&ps->lock);
    free(ps->ring);
    free(ps);
    return r;
}
