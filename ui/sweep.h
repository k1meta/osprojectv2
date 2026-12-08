/*
 * sweep: the dashboard's experiment. The same batch of tasks runs on a fresh
 * thread pool once per worker count, and every task records which worker ran
 * it and when, so the runs can be compared side by side.
 *
 * All functions are thread-safe.
 */
#ifndef SWEEP_H
#define SWEEP_H

enum {
    SWEEP_MAX_TASKS = 200,
    SWEEP_MAX_MS = 2000,      /* length of one task */
    SWEEP_MAX_WORK = 10000,   /* tasks * ms: one worker takes about 10 s */
    SWEEP_MAX_RUNS = 6,
    SWEEP_MAX_WORKERS = 64
};

typedef struct {
    int tasks, ms;
    int cpu; /* 1: arithmetic, 0: sleep (simulated I/O) */
    int nruns, workers[SWEEP_MAX_RUNS];
} sweep_config;

typedef struct {
    int worker;        /* -1 until a worker takes it */
    double start, end; /* seconds since the run began; end is 0 while running */
} sweep_task;

/* 1 if every value is in range. */
int sweep_valid(const sweep_config *c);

/* Run c->tasks tasks on a new pool of `workers` and fill out[0 .. c->tasks-1].
 * Returns the elapsed seconds, including creating and destroying the pool, or
 * -1 if the pool cannot be created. One run at a time. */
double sweep_run(const sweep_config *c, int workers, sweep_task *out);

/* Run every worker count of c in order on a background thread. Returns 0, or
 * -1 if c is not valid or a sweep is already running. */
int sweep_start(sweep_config c);
int sweep_running(void);

/* Configuration, results so far and progress. malloc'd; NULL if no memory. */
char *sweep_json(void);

#endif
