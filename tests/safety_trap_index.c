#include "safety_trap.h"

size_t trap_index(bool past) {
    return past ? TRAP_ROOM : TRAP_ROOM - 1;
}
