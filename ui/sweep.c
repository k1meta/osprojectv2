#include "sweep.h"
#include "strategies.h"
#include "threadpool.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* One mutex protects everything below. Tasks take it only to write down
 * their times, never while they work. */
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static double t0; /* start of the current run */
static int next_worker;
static sweep_config config;
static sweep_task records[SWEEP_MAX_RUNS][SWEEP_MAX_TASKS];
static double seconds[SWEEP_MAX_RUNS];
static int running, finished; /* finished: runs of config that are complete */

/* Set before the pool's threads start, read-only while it exists. */
static int work_cpu;
static long work_ms, work_iterations;

/* Each run uses a new pool, so every worker thread starts at -1. */
static _Thread_local int my_worker = -1;

static void task(void *arg)
{
    sweep_task *t = arg;

    pthread_mutex_lock(&lock);
    if (my_worker < 0)
        my_worker = next_worker++;
    t->worker = my_worker;
    t->start = now() - t0;
    pthread_mutex_unlock(&lock);

    if (work_cpu) {
        burn(work_iterations);
    } else {
        struct timespec ts = {work_ms / 1000, (work_ms % 1000) * 1000000L};
        nanosleep(&ts, NULL);
    }

    pthread_mutex_lock(&lock);
    t->end = now() - t0;
    pthread_mutex_unlock(&lock);
}

int sweep_valid(const sweep_config *c)
{
    if (c->tasks < 1 || c->tasks > SWEEP_MAX_TASKS || c->ms < 1 ||
        c->ms > SWEEP_MAX_MS || c->tasks * c->ms > SWEEP_MAX_WORK ||
        (c->cpu != 0 && c->cpu != 1) || c->nruns < 1 || c->nruns > SWEEP_MAX_RUNS)
        return 0;
    for (int i = 0; i < c->nruns; i++)
        if (c->workers[i] < 1 || c->workers[i] > SWEEP_MAX_WORKERS)
            return 0;
    return 1;
}

double sweep_run(const sweep_config *c, int workers, sweep_task *out)
{
    work_cpu = c->cpu;
    work_ms = c->ms;
    work_iterations = (long)(c->ms * 1000.0 * iterations_per_us);

    pthread_mutex_lock(&lock);
    for (int i = 0; i < c->tasks; i++)
        out[i] = (sweep_task){.worker = -1};
    next_worker = 0;
    t0 = now();
    pthread_mutex_unlock(&lock);

    /* The queue holds every task, so submitting never blocks. */
    threadpool *tp = tp_create((size_t)workers, (size_t)c->tasks);
    if (!tp)
        return -1;
    for (int i = 0; i < c->tasks; i++)
        tp_submit(tp, task, &out[i]);
    tp_destroy(tp); /* runs everything queued, then joins the workers */
    return now() - t0;
}

static void *sweep_main(void *arg)
{
    (void)arg;
    for (int i = 0; i < config.nruns; i++) {
        double s = sweep_run(&config, config.workers[i], records[i]);
        pthread_mutex_lock(&lock);
        seconds[i] = s;
        finished = i + 1;
        pthread_mutex_unlock(&lock);
    }
    pthread_mutex_lock(&lock);
    running = 0;
    pthread_mutex_unlock(&lock);
    return NULL;
}

int sweep_start(sweep_config c)
{
    if (!sweep_valid(&c))
        return -1;
    pthread_mutex_lock(&lock);
    int rc = -1;
    if (!running) {
        pthread_t t;
        config = c;
        finished = 0;
        for (int i = 0; i < SWEEP_MAX_RUNS; i++)
            for (int j = 0; j < SWEEP_MAX_TASKS; j++)
                records[i][j].worker = -1; /* hide the previous sweep */
        /* config is only written here, while no sweep runs */
        rc = pthread_create(&t, NULL, sweep_main, NULL) == 0 ? 0 : -1;
        if (rc == 0) {
            running = 1;
            pthread_detach(t);
        }
    }
    pthread_mutex_unlock(&lock);
    return rc;
}

int sweep_running(void)
{
    pthread_mutex_lock(&lock);
    int r = running;
    pthread_mutex_unlock(&lock);
    return r;
}

char *sweep_json(void)
{
    /* At most about 30 bytes per task. */
    size_t cap = 512 + SWEEP_MAX_RUNS * (128 + SWEEP_MAX_TASKS * 48), len = 0;
    char *s = malloc(cap);
    if (!s)
        return NULL;
#define PUT(...) (len += (size_t)snprintf(s + len, cap - len, __VA_ARGS__))

    pthread_mutex_lock(&lock);
    PUT("{\"running\":%d,\"current\":%d,\"elapsed\":%.3f,\"tasks\":%d,\"ms\":%d,"
        "\"cpu\":%d,\"runs\":[",
        running, finished, running ? (now() - t0) * 1000 : 0, config.tasks,
        config.ms, config.cpu);
    for (int i = 0; i < config.nruns; i++) {
        PUT("%s{\"workers\":%d,\"done\":%d,\"ms\":%.3f,\"tasks\":[", i ? "," : "",
            config.workers[i], i < finished, i < finished ? seconds[i] * 1000 : 0);
        int first = 1;
        if (i <= finished) /* the current run is shown as it fills */
            for (int j = 0; j < config.tasks; j++) {
                sweep_task *t = &records[i][j];
                if (t->worker < 0)
                    continue;
                PUT("%s[%d,%d,%.3f,%.3f]", first ? "" : ",", j, t->worker,
                    t->start * 1000, t->end * 1000);
                first = 0;
            }
        PUT("]}");
    }
    PUT("]}");
    pthread_mutex_unlock(&lock);
#undef PUT
    return s;
}
