/* The Pareto report of one target.
 * usage: motech_pareto measure NAME GUEST WIDTH HEIGHT FPS CPU_MS|- MIN_PASSES < samples
 *        motech_pareto blocked NAME GUEST REASON
 * It writes one line of JSON. It ends with 0 for a measured or a blocked line that it wrote, with 1
 * when the samples are refused and it wrote the line as blocked, and with 2 for a wrong command
 * line.
 */
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "pareto.h"

/* The most bytes of samples of one window. */
enum { SAMPLE_BYTES = 256 * 1024 };

/* Reads a whole argument as a number above 0. */
static bool above_zero(const char *text, double *out) {
    if (text[0] < '0' || text[0] > '9')
        return false;
    char *end = nullptr;
    errno = 0;
    *out = strtod(text, &end);
    return errno == 0 && *end == '\0' && *out > 0 && *out <= 1e6;
}

/* Reads the arguments of a measure. */
static bool read_target(char **argv, ParetoTarget *target) {
    double width = 0, height = 0;
    target->name = argv[2];
    target->guest = argv[3];
    if (!above_zero(argv[4], &width) || !above_zero(argv[5], &height) ||
        !above_zero(argv[6], &target->fps) || !above_zero(argv[8], &target->min_passes))
        return false;
    target->width = (unsigned)width;
    target->height = (unsigned)height;
    return strcmp(argv[7], "-") == 0 || above_zero(argv[7], &target->cpu_budget_ms);
}

/* Reads the samples and writes the report line. */
static int measure(const ParetoTarget *target) {
    static char samples[SAMPLE_BYTES];
    const size_t got = fread(samples, 1, sizeof samples, stdin);
    ParetoWindow window = {0};
    const char *refused = nullptr;
    if (ferror(stdin) || got == sizeof samples)
        refused = "the samples cannot be read whole";
    else {
        samples[got] = '\0';
        refused = Pareto_Sum(samples, target->min_passes, &window);
    }
    const bool written = refused != nullptr
                             ? Pareto_Blocked(stdout, target->name, target->guest, refused)
                             : Pareto_Measured(stdout, target, &window);
    return written && fflush(stdout) == 0 && refused == nullptr ? 0 : 1;
}

int main(int argc, char **argv) {
    if (argc == 5 && strcmp(argv[1], "blocked") == 0)
        return Pareto_Blocked(stdout, argv[2], argv[3], argv[4]) && fflush(stdout) == 0 ? 0 : 1;
    ParetoTarget target = {0};
    if (argc == 9 && strcmp(argv[1], "measure") == 0 && read_target(argv, &target))
        return measure(&target);
    (void)fputs("usage: motech_pareto measure NAME GUEST WIDTH HEIGHT FPS CPU_MS|- MIN_PASSES\n"
                "       motech_pareto blocked NAME GUEST REASON\n",
                stderr);
    return 2;
}
