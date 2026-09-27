#ifndef line_h
#define line_h

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <math.h>
#include "matrix.h"

typedef struct {
    float x, y;
} Point;

typedef struct {
    float x0, y0;  // start point (from previous line)
    float x1, y1;  // end point (current G1)
    float s;       // power (S parameter)
    float f;       // feed rate (F parameter)
} Line;

// Compare function for qsort
int compare_lines(const void *a, const void *b);

void remove_zero_lines(Line **lines, int *count);

void deduplicate_lines(Line **lines, int *count);

void print_line(Line *line, int index);

// Two segments share an infinite line when both endpoints of one lie on the
// line through the other, i.e. when both cross products vanish.
static inline int are_collinear(Line *line1, Line *line2) {
    // Vector from line1.start to line1.end
    double dx1 = (double)line1->x1 - (double)line1->x0;
    double dy1 = (double)line1->y1 - (double)line1->y0;

    // Vector from line1.start to line2.start
    double dx2 = (double)line2->x0 - (double)line1->x0;
    double dy2 = (double)line2->y0 - (double)line1->y0;

    // Cross product should be ~0
    double cross1 = dx1 * dy2 - dy1 * dx2;

    // Vector from line1.start to line2.end
    double dx3 = (double)line2->x1 - (double)line1->x0;
    double dy3 = (double)line2->y1 - (double)line1->y0;

    // Cross product should be ~0
    double cross2 = dx1 * dy3 - dy1 * dx3;

    // Use small epsilon for floating point comparison
    double epsilon = 1e-10;

    return fabs(cross1) < epsilon && fabs(cross2) < epsilon;
}

float project_point(Line *line, float px, float py);

float calculate_travel_distance(Line *lines, int count);

float calculate_cut_distance(Line *lines, int count);

Line bounding_box(Line *lines, int count);

void transform_line(Line *line, Matrix m);

void transform_lines(Line *lines, int count, Matrix m);

void translate_lines(Line *lines, int count, float tx, float ty);

void rotate_lines(Line *lines, int count, float angle_deg);
    
void flip_lines_v(Line *lines, int count);

int check_intersection(Line *a, Line *b);

void merge_lines(Line **dest, int *dest_count, Line *src, int src_count);

#endif
