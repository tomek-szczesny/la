#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <limits.h>

#include "gcode.h"
#include "line.h"

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

static char *read_file(const char *path, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;

    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    long size = ftell(f);
    if (size < 0) {
        fclose(f);
        return NULL;
    }
    rewind(f);

    char *buf = (char *)malloc((size_t)size + 1);
    if (!buf) {
        fclose(f);
        return NULL;
    }

    size_t n = fread(buf, 1, (size_t)size, f);
    fclose(f);
    buf[n] = '\0';
    if (out_len) *out_len = n;
    return buf;
}

static char *str_replace_all(const char *src, const char *needle, const char *repl) {
    size_t src_len = strlen(src);
    size_t needle_len = strlen(needle);
    size_t repl_len = strlen(repl);

    if (needle_len == 0) {
        char *copy = (char *)malloc(src_len + 1);
        if (!copy) return NULL;
        memcpy(copy, src, src_len + 1);
        return copy;
    }

    size_t count = 0;
    const char *p = src;
    while ((p = strstr(p, needle)) != NULL) {
        count++;
        p += needle_len;
    }

    size_t out_len = src_len + count * (repl_len - needle_len);
    char *out = (char *)malloc(out_len + 1);
    if (!out) return NULL;

    const char *in = src;
    char *dst = out;
    while ((p = strstr(in, needle)) != NULL) {
        size_t chunk = (size_t)(p - in);
        memcpy(dst, in, chunk);
        dst += chunk;
        memcpy(dst, repl, repl_len);
        dst += repl_len;
        in = p + needle_len;
    }
    strcpy(dst, in);
    return out;
}

static char *replace_tag(char *src, const char *tag, const char *value) {
    char *out = str_replace_all(src, tag, value);
    free(src);
    return out;
}

static const char *find_template(void) {
    static char path[PATH_MAX];
    const char *candidates_fixed[] = {
        "./la_wrap_template",
        "./la-tools/la_wrap_template",
        NULL
    };

    for (int i = 0; candidates_fixed[i] != NULL; i++) {
        if (access(candidates_fixed[i], R_OK) == 0) {
            return candidates_fixed[i];
        }
    }

    const char *home = getenv("HOME");
    if (home && home[0] != '\0') {
        int n = snprintf(path, sizeof(path), "%s/.config/la-tools/la_wrap_template", home);
        if (n > 0 && (size_t)n < sizeof(path) && access(path, R_OK) == 0) {
            return path;
        }
    }

    if (access("/etc/la-tools/la_wrap_template", R_OK) == 0) {
        return "/etc/la-tools/la_wrap_template";
    }

    return NULL;
}

int main(void) {
    const char *template_path = find_template();
    if (!template_path) {
        fprintf(stderr,
                "[la_wrap] Template not found (looked in ./la_wrap_template, ./la-tools/la_wrap_template, $HOME/.config/la-tools/la_wrap_template, /etc/la-tools/la_wrap_template)\n");
        return 1;
    }

    fprintf(stderr, "[la_wrap] Using template: %s\n", template_path);

    size_t template_len = 0;
    char *tmpl = read_file(template_path, &template_len);
    if (!tmpl) {
        fprintf(stderr, "[la_wrap] Could not read template: %s\n", template_path);
        return 1;
    }

    int count = 0;
    Line *lines = parse_gcode_file(&count);
    if (!lines) {
        fprintf(stderr, "[la_wrap] Failed to parse gcode input\n");
        free(tmpl);
        return 1;
    }

    Line bb = bounding_box(lines, count);

    char *body = NULL;
    size_t body_len = 0;
    FILE *mem = open_memstream(&body, &body_len);
    if (!mem) {
        fprintf(stderr, "[la_wrap] Failed to allocate output buffer\n");
        free(lines);
        free(tmpl);
        return 1;
    }
    export_gcode_f(mem, lines, count);
    fclose(mem);

    /* Avoid a blank line when template puts {{body}} on its own line. */
    if (body_len > 0 && body[body_len - 1] == '\n') {
        body[body_len - 1] = '\0';
        body_len--;
        if (body_len > 0 && body[body_len - 1] == '\r') {
            body[body_len - 1] = '\0';
            body_len--;
        }
    }

    if (strstr(tmpl, "{{body}}") == NULL) {
        fprintf(stderr, "[la_wrap] Warning: template has no {{body}} placeholder: %s\n", template_path);
    }

    char num[64];
    char *out = tmpl;
    tmpl = NULL;

    snprintf(num, sizeof(num), "%.2f", bb.x0);
    out = replace_tag(out, "{{x0}}", num);
    if (!out) goto oom;

    snprintf(num, sizeof(num), "%.2f", bb.y0);
    out = replace_tag(out, "{{y0}}", num);
    if (!out) goto oom;

    snprintf(num, sizeof(num), "%.2f", bb.x1);
    out = replace_tag(out, "{{x1}}", num);
    if (!out) goto oom;

    snprintf(num, sizeof(num), "%.2f", bb.y1);
    out = replace_tag(out, "{{y1}}", num);
    if (!out) goto oom;

    out = replace_tag(out, "{{body}}", body ? body : "");
    if (!out) goto oom;

    fputs(out, stdout);

    fprintf(stderr, "[la_wrap] Wrapped %d lines (bounds: X%.2f Y%.2f to X%.2f Y%.2f)\n",
            count, bb.x0, bb.y0, bb.x1, bb.y1);

    free(out);
    free(body);
    free(lines);
    return 0;

oom:
    fprintf(stderr, "[la_wrap] Out of memory\n");
    free(out);
    free(body);
    free(lines);
    free(tmpl);
    return 1;
}
