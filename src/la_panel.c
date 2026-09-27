#include "gcode.h"

static int parse_count_arg(int argc, char *argv[], const char *flag, int default_val) {
    for (int i = 1; i < argc - 1; i++) {
        if (strcmp(argv[i], flag) == 0) {
            char *end = NULL;
            long val = strtol(argv[i + 1], &end, 10);
            if (end == argv[i + 1] || *end != '\0') {
                fprintf(stderr, "[la_panel] Error: %s requires an integer argument\n", flag);
                return 0;
            }
            if (val < 1) {
                fprintf(stderr, "[la_panel] Error: %s must be >= 1\n", flag);
                return 0;
            }
            return (int)val;
        }
    }
    return default_val;
}

static float *sort_key;
static int cmp_by_sort_key(const void *a, const void *b) {
    int ia = *(const int *)a, ib = *(const int *)b;
    return (sort_key[ia] > sort_key[ib]) - (sort_key[ia] < sort_key[ib]);
}

float find_min_spacing(Line *lines, int count, int dim) {
    Line bbox = bounding_box(lines, count);
    float extent = (dim == 0) ? (bbox.x1 - bbox.x0) : (bbox.y1 - bbox.y0);

    // Precompute per-line bounding boxes and sort indices by the search axis
    // so the inner scan can break early once shifted boxes pass the line's box.
    float *bx0 = malloc(count * sizeof(float));
    float *bx1 = malloc(count * sizeof(float));
    float *by0 = malloc(count * sizeof(float));
    float *by1 = malloc(count * sizeof(float));
    int *order = malloc(count * sizeof(int));
    sort_key = malloc(count * sizeof(float));

    for (int i = 0; i < count; i++) {
        bx0[i] = fminf(lines[i].x0, lines[i].x1);
        bx1[i] = fmaxf(lines[i].x0, lines[i].x1);
        by0[i] = fminf(lines[i].y0, lines[i].y1);
        by1[i] = fmaxf(lines[i].y0, lines[i].y1);
        sort_key[i] = (dim == 0) ? bx0[i] : by0[i];
        order[i] = i;
    }
    qsort(order, count, sizeof(int), cmp_by_sort_key);

    float lo = 0.0f;
    float hi = extent + 1.0f;

    while (hi - lo > 1e-4f) {
        float mid = (lo + hi) / 2.0f;
        float ox = (dim == 0) ? mid : 0.0f;
        float oy = (dim == 1) ? mid : 0.0f;

        int feasible = 1;
        for (int a = 0; a < count && feasible; a++) {
            for (int k = 0; k < count; k++) {
                int b = order[k];
                if (bx0[b] + ox > bx1[a] + 1e-7) break;
                if (bx1[b] + ox < bx0[a] - 1e-7) continue;
                if (by0[b] + oy > by1[a] + 1e-7) continue;
                if (by1[b] + oy < by0[a] - 1e-7) continue;

                Line shifted = lines[b];
                shifted.x0 += ox; shifted.y0 += oy;
                shifted.x1 += ox; shifted.y1 += oy;
                if (check_intersection(&lines[a], &shifted)) {
                    feasible = 0;
                    break;
                }
            }
        }

        if (feasible) hi = mid;
        else lo = mid;
    }

    free(bx0); free(bx1); free(by0); free(by1); free(order); free(sort_key);
    return hi;
}

int main(int argc, char *argv[]) {
    int nx = parse_count_arg(argc, argv, "-x", 1);
    int ny = parse_count_arg(argc, argv, "-y", 1);
    if (nx == 0 || ny == 0) return 1;

    int count = 0;
    Line *lines = parse_gcode_file(&count);
    if (!lines) {
        fprintf(stderr, "[la_panel] Failed to parse gcode file\n");
        return 1;
    }

    if (count == 0) {
        fprintf(stderr, "[la_panel] Warning: empty design\n");
        export_gcode(lines, 0);
        free(lines);
        return 0;
    }

    Line bbox = bounding_box(lines, count);
    translate_lines(lines, count, -bbox.x0, -bbox.y0);

    Line *current = lines;
    int current_count = count;

    if (nx > 1) {
        float dx = find_min_spacing(current, current_count, 0);
        fprintf(stderr, "[la_panel] dx = %.4f\n", dx);

        Line *x_row = NULL;
        int x_row_count = 0;
        for (int i = 0; i < nx; i++) {
            Line *copy = malloc(current_count * sizeof(Line));
            memcpy(copy, current, current_count * sizeof(Line));
            translate_lines(copy, current_count, i * dx, 0);
            merge_lines(&x_row, &x_row_count, copy, current_count);
        }
        free(current);
        current = x_row;
        current_count = x_row_count;
    }

    if (ny > 1) {
        float dy = find_min_spacing(current, current_count, 1);
        fprintf(stderr, "[la_panel] dy = %.4f\n", dy);

        Line *panel = NULL;
        int panel_count = 0;
        for (int j = 0; j < ny; j++) {
            Line *copy = malloc(current_count * sizeof(Line));
            memcpy(copy, current, current_count * sizeof(Line));
            translate_lines(copy, current_count, 0, j * dy);
            merge_lines(&panel, &panel_count, copy, current_count);
        }
        free(current);
        current = panel;
        current_count = panel_count;
    }

    float cut_distance = calculate_cut_distance(current, current_count);
    fprintf(stderr, "[la_panel] Total cut distance: %.2f\n", cut_distance);

    export_gcode(current, current_count);
    free(current);
    return 0;
}
