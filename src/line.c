#include "line.h"

// Compare function for qsort
int compare_lines(const void *a, const void *b) {
    const Line *la = (const Line *)a;
    const Line *lb = (const Line *)b;

    if (la->x0 != lb->x0) return (la->x0 > lb->x0) - (la->x0 < lb->x0);
    if (la->y0 != lb->y0) return (la->y0 > lb->y0) - (la->y0 < lb->y0);
    if (la->x1 != lb->x1) return (la->x1 > lb->x1) - (la->x1 < lb->x1);
    if (la->y1 != lb->y1) return (la->y1 > lb->y1) - (la->y1 < lb->y1);
    return 0;
}

int detect_passes(Line *lines, int count) {
    if (count == 0) return 0;

    // Create a copy and sort it
    Line *sorted = malloc(count * sizeof(Line));
    if (!sorted) {
        fprintf(stderr, "Memory allocation failed\n");
        return -1;
    }

    memcpy(sorted, lines, count * sizeof(Line));
    qsort(sorted, count, sizeof(Line), compare_lines);

    // Count minimum repetitions
    int min_passes = count;
    int current_count = 1;

    for (int i = 1; i < count; i++) {
        if (compare_lines(&sorted[i], &sorted[i-1]) == 0) {
            current_count++;
        } else {
            min_passes = (current_count < min_passes) ? current_count : min_passes;
            current_count = 1;
        }
    }
    min_passes = (current_count < min_passes) ? current_count : min_passes;

    free(sorted);
    return min_passes;
}

void remove_zero_lines(Line **lines, int *count) {
    Line *nozero = malloc(*count * sizeof(Line));
    if (!nozero) {
        fprintf(stderr, "Memory allocation failed\n");
        return;
    }

    int nozero_count = 0;

    for (int i = 0; i < *count; i++) {
        float dx = (*lines)[i].x1 - (*lines)[i].x0;
        float dy = (*lines)[i].y1 - (*lines)[i].y0;
        float llen = sqrt(dx*dx+dy*dy);
        if (llen > 1e-4) {
            //fprintf(stderr, "Line %d carried over with length %f\n", i, llen);
            nozero[nozero_count++] = (*lines)[i];
        }
    }

    free(*lines);
    *lines = nozero;
    *count = nozero_count;
}

void deduplicate_lines(Line **lines, int *count) {
    Line *dedup = malloc(*count * sizeof(Line));
    if (!dedup) {
        fprintf(stderr, "Memory allocation failed\n");
        return;
    }

    int dedup_count = 0;

    for (int i = 0; i < *count; i++) {
        int is_duplicate = 0;

        // Check if this line already exists in dedup array
        for (int j = 0; j < dedup_count; j++) {
            if (compare_lines(&(*lines)[i], &dedup[j]) == 0) {
                is_duplicate = 1;
                break;
            }
        }

        // Add if not duplicate
        if (!is_duplicate) {
            dedup[dedup_count++] = (*lines)[i];
        }
    }

    free(*lines);
    *lines = dedup;
    *count = dedup_count;
}

void print_line(Line *line, int index) {
    fprintf(stderr, "Line %d: (%.6f, %.6f) -> (%.6f, %.6f) S=%.2f F=%.2f\n",
            index, line->x0, line->y0, line->x1, line->y1, line->s, line->f);
}

static double orient(double px, double py, double qx, double qy, double rx, double ry) {
    return (qx - px) * (ry - py) - (qy - py) * (rx - px);
}

static int on_segment(double px, double py, double qx, double qy, double rx, double ry) {
    return rx <= fmax(px, qx) + 1e-7 && rx >= fmin(px, qx) - 1e-7 &&
           ry <= fmax(py, qy) + 1e-7 && ry >= fmin(py, qy) - 1e-7;
}

// Returns 1 if segments a and b share at least one point
int check_intersection(Line *a, Line *b) {
    double ax1 = a->x0, ay1 = a->y0, ax2 = a->x1, ay2 = a->y1;
    double bx1 = b->x0, by1 = b->y0, bx2 = b->x1, by2 = b->y1;

    if (fmin(ax1, ax2) > fmax(bx1, bx2) + 1e-7) return 0;
    if (fmin(bx1, bx2) > fmax(ax1, ax2) + 1e-7) return 0;
    if (fmin(ay1, ay2) > fmax(by1, by2) + 1e-7) return 0;
    if (fmin(by1, by2) > fmax(ay1, ay2) + 1e-7) return 0;

    double d1 = orient(ax1, ay1, ax2, ay2, bx1, by1);
    double d2 = orient(ax1, ay1, ax2, ay2, bx2, by2);
    double d3 = orient(bx1, by1, bx2, by2, ax1, ay1);
    double d4 = orient(bx1, by1, bx2, by2, ax2, ay2);

    if (((d1 > 1e-7 && d2 < -1e-7) || (d1 < -1e-7 && d2 > 1e-7)) &&
        ((d3 > 1e-7 && d4 < -1e-7) || (d3 < -1e-7 && d4 > 1e-7)))
        return 1;

    if (fabs(d1) <= 1e-7 && on_segment(ax1, ay1, ax2, ay2, bx1, by1)) return 1;
    if (fabs(d2) <= 1e-7 && on_segment(ax1, ay1, ax2, ay2, bx2, by2)) return 1;
    if (fabs(d3) <= 1e-7 && on_segment(bx1, by1, bx2, by2, ax1, ay1)) return 1;
    if (fabs(d4) <= 1e-7 && on_segment(bx1, by1, bx2, by2, ax2, ay2)) return 1;

    return 0;
}

// Project point onto line direction, returns parameter t
float project_point(Line *line, float px, float py) {
    float dx = line->x1 - line->x0;
    float dy = line->y1 - line->y0;
    float len_sq = dx * dx + dy * dy;

    if (len_sq < 1e-4) {
        fprintf(stderr, "ERROR: Zero length line detected in project_point(). This should not have happened!\n");
        exit(1);  // Degenerate line
    }

    float dpx = px - line->x0;
    float dpy = py - line->y0;
    return (dpx * dx + dpy * dy) / len_sq;
}

float calculate_travel_distance(Line *lines, int count) {
    float total = 0.0;
    float current_x = 0.0, current_y = 0.0;

    for (int i = 0; i < count; i++) {
        // Travel from current position to start of cut
        float dx = lines[i].x0 - current_x;
        float dy = lines[i].y0 - current_y;
        total += sqrtf(dx * dx + dy * dy);

        // Update position to end of cut
        current_x = lines[i].x1;
        current_y = lines[i].y1;
    }

    // Travel back to origin at the end
    float dx = 0.0 - current_x;
    float dy = 0.0 - current_y;
    total += sqrtf(dx * dx + dy * dy);

    return total;
}

float calculate_cut_distance(Line *lines, int count) {
    float total = 0.0;

    for (int i = 0; i < count; i++) {
        float dx = lines[i].x1 - lines[i].x0;
        float dy = lines[i].y1 - lines[i].y0;
        total += sqrtf(dx * dx + dy * dy);
    }

    return total;
}

Line bounding_box(Line *lines, int count) {
    if (count <= 0) {
        Line empty = {0, 0, 0, 0, 0, 0};
        return empty;
    }

    Line bbox = {lines[0].x0, lines[0].y0, lines[0].x0, lines[0].y0, 0, 0};
    
    for (int i = 0; i < count; i++) {
        if (lines[i].x0 < bbox.x0) bbox.x0 = lines[i].x0;
        if (lines[i].y0 < bbox.y0) bbox.y0 = lines[i].y0;
        if (lines[i].x1 < bbox.x0) bbox.x0 = lines[i].x1;
        if (lines[i].y1 < bbox.y0) bbox.y0 = lines[i].y1;
        if (lines[i].x0 > bbox.x1) bbox.x1 = lines[i].x0;
        if (lines[i].y0 > bbox.y1) bbox.y1 = lines[i].y0;
        if (lines[i].x1 > bbox.x1) bbox.x1 = lines[i].x1;
        if (lines[i].y1 > bbox.y1) bbox.y1 = lines[i].y1;
    }
    
    return bbox;
}

// Transform related code below // 

void transform_line(Line *line, Matrix m) {
    float x0 = line->x0, y0 = line->y0;
    float x1 = line->x1, y1 = line->y1;
    
    line->x0 = m.a * x0 + m.c * y0 + m.e;
    line->y0 = m.b * x0 + m.d * y0 + m.f;
    line->x1 = m.a * x1 + m.c * y1 + m.e;
    line->y1 = m.b * x1 + m.d * y1 + m.f;
}

void transform_lines(Line *lines, int count, Matrix m) {
    for (int i = 0; i < count; i++) {
        transform_line(&lines[i], m);
    }
}

void translate_lines(Line *lines, int count, float tx, float ty) {
    Matrix m = {1, 0, 0, 1, tx, ty};
    transform_lines(lines, count, m);
}

// Rotate around the center of a bounding box
void rotate_lines(Line *lines, int count, float angle_deg) {
    Line bbox = bounding_box(lines, count);
    float cx = (bbox.x0 + bbox.x1) / 2;
    float cy = (bbox.y0 + bbox.y1) / 2;
    
    float rad = angle_deg * 3.14159265f / 180.0f;
    float c = cosf(rad);
    float s = sinf(rad);
    
    Matrix m = {c, s, -s, c, cx - cx*c + cy*s, cy - cx*s - cy*c};
    transform_lines(lines, count, m);
}

// Flip vertically around around the center of a bounding box
void flip_lines_v(Line *lines, int count) {
    Line bbox = bounding_box(lines, count);
    float cy = (bbox.y0 + bbox.y1) / 2;
    
    Matrix m = {1, 0, 0, -1, 0, 2*cy};
    transform_lines(lines, count, m);
}

void merge_lines(Line **dest, int *dest_count, Line *src, int src_count) {
    if (!src || src_count <= 0) {
        free(src);
        return;
    }

    Line *new_arr = realloc(*dest, (*dest_count + src_count) * sizeof(Line));
    if (!new_arr) {
        fprintf(stderr, "Memory allocation failed\n");
        free(src);
        return;
    }

    memcpy(new_arr + *dest_count, src, src_count * sizeof(Line));
    *dest = new_arr;
    *dest_count += src_count;
    free(src);
}
