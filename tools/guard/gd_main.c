#include "gd_cli.h"

/** Starts the guard with one config file argument and an optional mode flag. */
int main(int argc, char **argv) {
    const GdStreams io = {.out = stdout, .err = stderr};
    return gd_cli(argc, argv, &io);
}
