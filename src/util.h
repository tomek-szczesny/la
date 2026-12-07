#ifndef UTIL_H
#define UTIL_H

#include <signal.h>
#include <stdio.h>

typedef struct {
    const char *label;              /* e.g. "group 1/2" */
    int total;
    volatile sig_atomic_t current;  /* published by worker */
    volatile sig_atomic_t done;     /* 0 running, 1 done */
} Progress;

float parse_float_arg(int argc, char *argv[], const char *flag, float default_val);
int parse_int_arg(int argc, char *argv[], const char *flag, int default_val);
int has_flag(int argc, char *argv[], const char *flag);

void progress_init(Progress *p, const char *label, int total);
void progress_update(Progress *p, int current);
void progress_finish(Progress *p);
int  progress_all_done(const Progress *p, int n);
void progress_fprint(FILE *out, const char *prefix, const Progress *p, int n);
void progress_sleep_ms(int ms);

#endif
