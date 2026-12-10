#include "gcode.h"

gcode_token gcode_get_token(void) {
    gcode_token token = {0, 0, 0.0f};
    int ch;

    // Skip whitespace and handle comments
    while ((ch = getchar()) != EOF) {
        if (ch == ';') {
            // Comment detected - discard until LF
            while ((ch = getchar()) != EOF && ch != '\n');
            continue;
        }

        if (isupper(ch)) {
            // Found token letter
            token.c = ch;
            break;
        }

        // Skip anything else
    }

    if (token.c == 0) {
        return token;  // EOF reached
    }

    // Parse the number (integer or float)
    char num_buffer[32] = {0};
    int num_idx = 0;
    int has_dot = 0;

    while ((ch = getchar()) != EOF) {
        if (isdigit(ch)) {
            if (num_idx < 31) {
                num_buffer[num_idx++] = ch;
            }
        } else if (ch == '.' && !has_dot) {
            has_dot = 1;
            if (num_idx < 31) {
                num_buffer[num_idx++] = ch;
            }
        } else if (ch == '-' && num_idx == 0) {
            // Negative sign at start
            if (num_idx < 31) {
                num_buffer[num_idx++] = ch;
            }
        } else {
            // End of number - put character back
            ungetc(ch, stdin);
            break;
        }
    }

    if (num_idx > 0) {
        token.f = strtof(num_buffer, NULL);
        token.i = (int)token.f;
    }

    return token;
}

// Close the line opened by G1. Zero-length moves carry no cut and are
// discarded, which also covers coordinate-less G1 commands such as "G1 S0".
// Must be called before any word that ends the open line, so that a later
// S/F/X/Y cannot modify a line that is already complete.
static void commit_open_line(Line *lines, int *count, int *open) {
    if (!*open) return;

    Line *line = &lines[*count - 1];
    float dx = line->x1 - line->x0;
    float dy = line->y1 - line->y0;

    if (sqrtf(dx * dx + dy * dy) <= 1e-4f) {
        (*count)--;
    }
    *open = 0;
}

Line* parse_gcode_file(int *out_count) {
    Line *lines = malloc(sizeof(Line) * 1024);  // Initial capacity
    int capacity = 1024;
    int count = 0;
    
    gcode_token token;
    float current_x = 0.0f, current_y = 0.0f;
    float feed_rate = 0.0f, power = 0.0f;
    int absolute_mode = 1;  // G90 = absolute, G91 = relative
    int open = 0;           // 1 while lines[count-1] still accepts modifiers
    
    while (1) {
        token = gcode_get_token();
        
        if (token.c == 0) {
            // EOF reached
            commit_open_line(lines, &count, &open);
            break;
        }
        
        switch (token.c) {
            case 'G': {
                // G-code command
                switch (token.i) {
                    case 0:
                        // G0 - rapid move (no cutting)
                        commit_open_line(lines, &count, &open);
                        break;
                    
                    case 1: {
                        // G1 - linear move (cutting)
                        commit_open_line(lines, &count, &open);
                        
                        if (count >= capacity) {
                            capacity *= 2;
                            lines = realloc(lines, sizeof(Line) * capacity);
                        }
                        
                        lines[count].x0 = current_x;
                        lines[count].y0 = current_y;
                        lines[count].x1 = current_x;
                        lines[count].y1 = current_y;
                        lines[count].s = power;
                        lines[count].f = feed_rate;
                        
                        count++;
                        open = 1;
                        break;
                    }
                    
                    case 90:
                        // G90 - absolute positioning
                        commit_open_line(lines, &count, &open);
                        absolute_mode = 1;
                        break;
                    
                    case 91:
                        // G91 - relative positioning
                        commit_open_line(lines, &count, &open);
                        absolute_mode = 0;
                        break;
                    
                    default:
                        // Any other G-code (G2/G3 arcs, G4 dwell, ...)
                        // ends the open line but is otherwise ignored
                        commit_open_line(lines, &count, &open);
                        break;
                }
                break;
            }
            
            case 'X': {
                // X coordinate
                if (absolute_mode) {
                    current_x = token.f;
                } else {
                    current_x += token.f;
                }
                
                // Update the open line's end point
                if (open) {
                    lines[count - 1].x1 = current_x;
                }
                break;
            }
            
            case 'Y': {
                // Y coordinate
                if (absolute_mode) {
                    current_y = token.f;
                } else {
                    current_y += token.f;
                }
                
                // Update the open line's end point
                if (open) {
                    lines[count - 1].y1 = current_y;
                }
                break;
            }
            
            case 'S': {
                // Power/laser strength
                power = token.f;
                
                // Update the open line's power
                if (open) {
                    lines[count - 1].s = power;
                }
                break;
            }
            
            case 'F': {
                // Feed rate
                feed_rate = token.f;
                
                // Update the open line's feed rate
                if (open) {
                    lines[count - 1].f = feed_rate;
                }
                break;
            }
            
            default:
                // Any other word (M-codes, T-codes, ...) ends the open
                // line, so that later S/F values cannot alter it
                commit_open_line(lines, &count, &open);
                break;
        }
    }
    
    *out_count = count;
    return lines;
}

// Two points are the same place if they cannot be told apart at the resolution
// the output is printed at. The numeric test also folds -0.00 into 0.00, which
// print differently but are the same spot, so a rotation landing on the origin
// does not emit a move to where the machine already is.
static int same_place(float ax, float ay, float bx, float by) {
    if (roundf(ax * 100.0f) == roundf(bx * 100.0f) &&
        roundf(ay * 100.0f) == roundf(by * 100.0f))
        return 1;

    char a[64], b[64];
    snprintf(a, sizeof a, "X%.2f Y%.2f", ax, ay);
    snprintf(b, sizeof b, "X%.2f Y%.2f", bx, by);
    return strcmp(a, b) == 0;
}

void export_gcode_f(FILE *out, Line *lines, int count) {
    float last_s = -1, last_f = -1;
    // Where the machine is, per the last coordinates we printed.
    float cx = 0.0f, cy = 0.0f;
    int placed = 0;

    for (int i = 0; i < count; i++) {
        // Check if we need a G0 move
        if (!placed || !same_place(cx, cy, lines[i].x0, lines[i].y0)) {
            fprintf(out, "G0 X%.2f Y%.2f\n", lines[i].x0, lines[i].y0);
        }

        // Always print G1 with X1, Y1
        fprintf(out, "G1 X%.2f Y%.2f", lines[i].x1, lines[i].y1);

        // Add S if different from last
        if (lines[i].s != last_s) {
            fprintf(out, " S%.2f", lines[i].s);
            last_s = lines[i].s;
        }

        // Add F if different from last
        if (lines[i].f != last_f) {
            fprintf(out, " F%.0f", lines[i].f);
            last_f = lines[i].f;
        }

        fprintf(out, "\n");

        cx = lines[i].x1;
        cy = lines[i].y1;
        placed = 1;
    }
}

void export_gcode(Line *lines, int count) {
    export_gcode_f(stdout, lines, count);
}

