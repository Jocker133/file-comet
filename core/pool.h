#ifndef POOL_H
#define POOL_H

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

// Soumet un travail au threadpool de Windows. `fn` sera appelee sur un thread
// du pool, avec `context`. `fn` doit terminer par CloseThreadpoolWork(work).
void pool_submit(PTP_WORK_CALLBACK fn, void *context);

#endif // POOL_H
