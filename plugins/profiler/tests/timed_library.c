#include "timed_library.h"

int library_sum(int count) {
    int sum = 0;
    for (int i = 0; i < count; i++) {
        sum += library_leaf(i);
    }
    return sum;
}
