/* Checks the dashboard's experiment: every task runs once, on a worker of its
 * own run, and more workers finish sleeping tasks sooner.
 * Exit status is 0 only if every check passed. */
#include "strategies.h"
#include "sweep.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int failures;

#define CHECK(cond)                                                           \
    do {                                                                      \
        if (!(cond)) {                                                        \
            fprintf(stderr, "  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                       \
        }                                                                     \
    } while (0)

static double run_and_check(const sweep_config *c, int workers)
{
    sweep_task out[SWEEP_MAX_TASKS];
    double s = sweep_run(c, workers, out);
    CHECK(s > 0);
    for (int i = 0; i < c->tasks; i++) {
        CHECK(out[i].worker >= 0 && out[i].worker < workers);
        CHECK(out[i].start >= 0 && out[i].start < out[i].end && out[i].end <= s);
    }
    return s;
}

int main(void)
{
    iterations_per_us = 700; /* no need for a real calibration */

    sweep_config c = {.tasks = 8, .ms = 50, .cpu = 0, .nruns = 2, .workers = {1, 4}};
    CHECK(sweep_valid(&c));
    double one = run_and_check(&c, 1), four = run_and_check(&c, 4);
    CHECK(one >= 0.39);       /* 8 x 50 ms one after another */
    CHECK(four < one * 0.6); /* about 2 x 50 ms */
    c.cpu = 1;
    c.ms = 2;
    run_and_check(&c, 3);

    sweep_config bad = c;
    bad.workers[1] = 0;
    CHECK(!sweep_valid(&bad));
    bad = c;
    bad.tasks = 200;
    bad.ms = 100; /* 20 s of work: too much */
    CHECK(!sweep_valid(&bad));
    CHECK(sweep_start(bad) == -1);

    /* the background sweep, as the dashboard uses it */
    c.cpu = 0;
    c.ms = 10;
    CHECK(sweep_start(c) == 0);
    CHECK(sweep_start(c) == -1); /* one at a time */
    for (int i = 0; i < 5000 && sweep_running(); i++) {
        struct timespec ms = {0, 1000000};
        nanosleep(&ms, NULL);
    }
    CHECK(!sweep_running());
    char *json = sweep_json();
    CHECK(json && strstr(json, "\"running\":0,\"current\":2"));
    CHECK(json && strstr(json, "{\"workers\":4,\"done\":1"));
    free(json);

    printf("%s sweep, %d failed checks\n", failures ? "FAIL" : "ok  ", failures);
    return failures != 0;
}
