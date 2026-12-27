/*
 * One planted bug per case, each of which the lint profile must refuse at compile time. Case 0
 * holds the corrected twin of every bug and must compile. The hand check of
 * docs/HandProofs.md compiles each case.
 */
#include <stddef.h>

#include "motech/safety.h"

#ifndef PROOF_CASE
#define PROOF_CASE 0
#endif

typedef struct MOTECH_LOCK_TYPE ProofLock {
    int held;
} ProofLock;

typedef struct ProofBox {
    ProofLock lock;
    int value MOTECH_GUARDED_BY(lock);
} ProofBox;

void proof_take(ProofLock *lock) MOTECH_TAKES_LOCK(*lock);
void proof_drop(ProofLock *lock) MOTECH_DROPS_LOCK(*lock);
MOTECH_NULLABLE(const int *) proof_find(int key);
int proof_read(MOTECH_NONNULL(const int *) value);
const int *proof_view(const int *value MOTECH_BORROWED);
int proof_block(int seed);
const int *proof_local(const int *kept);
int proof_null(int key);
void proof_write(ProofBox *box, int value);
void proof_leave(ProofBox *box, int value);

/* A pointer that outlives the block of its local. */
int proof_block(int seed) {
    int kept = seed;
    const int *view = &kept;
    {
        int inner = seed + 1;
        kept = inner;
#if PROOF_CASE == 1
        view = &inner;
#endif
    }
    return *view;
}

/* A pointer to a dead local that comes back through a borrowing function. */
const int *proof_local(const int *kept) {
#if PROOF_CASE == 2
    int local = *kept;
    const int *view = proof_view(&local);
#else
    const int *view = proof_view(kept);
#endif
    return view;
}

/* A pointer that may be null goes to a function that never tests it. */
int proof_null(int key) {
    MOTECH_NULLABLE(const int *) found = proof_find(key);
#if PROOF_CASE == 3
    return proof_read(found);
#else
    return found != nullptr ? proof_read((MOTECH_NONNULL(const int *))found) : 0;
#endif
}

/* A guarded field written without its lock. */
void proof_write(ProofBox *box, int value) {
#if PROOF_CASE == 4
    box->value = value;
#else
    proof_take(&box->lock);
    box->value = value;
    proof_drop(&box->lock);
#endif
}

/* A lock that one path never releases. */
void proof_leave(ProofBox *box, int value) {
    proof_take(&box->lock);
#if PROOF_CASE == 5
    if (value < 0) {
        return;
    }
#endif
    box->value = value;
    proof_drop(&box->lock);
}
