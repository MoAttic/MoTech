#include "internal.h"

/*
 * The heap audit of C++ programs. The linker takes this unit only into a program that calls
 * operator new or delete, so a C program needs no C++ library. The names are those of the C++ ABI
 * on 64 bit Linux. Exceptions pass through, so the unit is built with -fexceptions.
 */

/* Wraps one form of operator new. The last argument of the macro names the arguments again. */
#define MP_WRAP_NEW(symbol, parameters, arguments)                                                 \
    extern void *__real_##symbol parameters;                                                       \
    extern void *__wrap_##symbol parameters;                                                       \
    void *__wrap_##symbol parameters {                                                             \
        void *block = __real_##symbol arguments;                                                   \
        mp_heap_take(block, bytes);                                                                \
        return block;                                                                              \
    }

/* Wraps one form of operator delete. */
#define MP_WRAP_DELETE(symbol, parameters, arguments)                                              \
    extern void __real_##symbol parameters;                                                        \
    extern void __wrap_##symbol parameters;                                                        \
    void __wrap_##symbol parameters {                                                              \
        mp_heap_give(block);                                                                       \
        __real_##symbol arguments;                                                                 \
    }

MP_WRAP_NEW(_Znwm, (size_t bytes), (bytes))
MP_WRAP_NEW(_Znam, (size_t bytes), (bytes))
MP_WRAP_NEW(_ZnwmRKSt9nothrow_t, (size_t bytes, const void *nothrow), (bytes, nothrow))
MP_WRAP_NEW(_ZnamRKSt9nothrow_t, (size_t bytes, const void *nothrow), (bytes, nothrow))
MP_WRAP_NEW(_ZnwmSt11align_val_t, (size_t bytes, size_t alignment), (bytes, alignment))
MP_WRAP_NEW(_ZnamSt11align_val_t, (size_t bytes, size_t alignment), (bytes, alignment))

MP_WRAP_DELETE(_ZdlPv, (void *block), (block))
MP_WRAP_DELETE(_ZdaPv, (void *block), (block))
MP_WRAP_DELETE(_ZdlPvm, (void *block, size_t bytes), (block, bytes))
MP_WRAP_DELETE(_ZdaPvm, (void *block, size_t bytes), (block, bytes))
MP_WRAP_DELETE(_ZdlPvSt11align_val_t, (void *block, size_t alignment), (block, alignment))
MP_WRAP_DELETE(_ZdaPvSt11align_val_t, (void *block, size_t alignment), (block, alignment))
MP_WRAP_DELETE(_ZdlPvmSt11align_val_t, (void *block, size_t bytes, size_t alignment),
               (block, bytes, alignment))
MP_WRAP_DELETE(_ZdaPvmSt11align_val_t, (void *block, size_t bytes, size_t alignment),
               (block, bytes, alignment))
