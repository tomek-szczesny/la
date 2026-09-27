#include "gcode.h"
#include "overlap.h"

// Undocumented: -d reports what the overlap pass did. It is the only way to tell
// a merge that was meant to happen from one that was not.
static int debug = 0;


int main(int argc, char *argv[]) {
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-d") == 0) debug = 1;
    }

    int count = 0;
    Line *lines = parse_gcode_file(&count);

    if (!lines) {
        fprintf(stderr, "[la_dedup] Failed to parse gcode file\n");
        return 1;
    }

    float cut_distance = calculate_cut_distance(lines, count);
    fprintf(stderr, "[la_dedup] Total cut distance: %.2f\n", cut_distance);

    deduplicate_lines(&lines, &count);

    OverlapStats stats;
    remove_overlapping_lines(&lines, &count, &stats);
    if (debug) {
        fprintf(stderr, "[la_dedup] Overlaps: %d -> %d lines, %d conflicts, "
                        "%d power boundaries\n",
                stats.lines_in, stats.lines_out, stats.conflicts, stats.boundaries);
    }

    float cut_distance_after = calculate_cut_distance(lines, count);
    fprintf(stderr, "[la_dedup] Total cut distance after deduplication: %.2f", cut_distance_after);
    fprintf(stderr, " (%.2f%% less)\n", 100*(1-(cut_distance_after/cut_distance)));

    export_gcode(lines, count);
    free(lines);
    return 0;
}
