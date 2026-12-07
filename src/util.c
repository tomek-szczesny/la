#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include "util.h"

float parse_float_arg(int argc, char *argv[], const char *flag, float default_val) {
    for (int i = 1; i < argc - 1; i++) {
        if (strcmp(argv[i], flag) == 0) {
            return atof(argv[i + 1]);
        }
    }
    return default_val;
}

int parse_int_arg(int argc, char *argv[], const char *flag, int default_val) {
    float result = parse_float_arg(argc, argv, flag, (float)default_val);
    return (int)roundf(result);
}

int has_flag(int argc, char *argv[], const char *flag) {
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], flag) == 0) {
            return 1;
        }
    }
    return 0;
}

void progress_init(Progress *p, const char *label, int total) {
    if (!p) return;
    p->label = label;
    p->total = total;
    p->current = 0;
    p->done = 0;
}

void progress_update(Progress *p, int current) {
    if (!p) return;
    p->current = current;
}

void progress_finish(Progress *p) {
    if (!p) return;
    p->current = p->total;
    p->done = 1;
}

int progress_all_done(const Progress *p, int n) {
    for (int i = 0; i < n; i++) {
        if (!p[i].done) return 0;
    }
    return 1;
}

void progress_fprint(FILE *out, const char *prefix, const Progress *p, int n) {
    if (!out || !p || n <= 0) return;
    fprintf(out, "%s", prefix ? prefix : "[progress]");
    for (int i = 0; i < n; i++) {
        int total = p[i].total > 0 ? p[i].total : 1;
        int cur = (int)p[i].current;
        if (cur < 0) cur = 0;
        if (cur > p[i].total) cur = p[i].total;
        int pct = (int)((100.0 * cur) / total);
        const char *label = p[i].label ? p[i].label : "work";
        fprintf(out, "%s%s %3d%% (%d/%d)", (i == 0) ? " " : "\t| ", label, pct, cur, p[i].total);
    }
    fprintf(out, "\n");
}

void progress_sleep_ms(int ms) {
    if (ms <= 0) return;
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}
