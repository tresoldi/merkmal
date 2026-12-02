#include "merkmal.h"

#include "golden_support.h"
#include "profile.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef MERKMAL_SOURCE_DIR
#define MERKMAL_SOURCE_DIR "."
#endif

static int check_relations(mk_registry *registry, const char *relative_path)
{
    char path[1024];
    char line[4096];
    FILE *file;
    int failed = 0;
    int line_no = 0;
    int checked = 0;

    snprintf(path, sizeof(path), "%s/%s", MERKMAL_SOURCE_DIR, relative_path);
    file = fopen(path, "r");
    if (file == NULL) {
        fprintf(stderr, "failed to open %s\n", path);
        return 1;
    }

    while (fgets(line, sizeof(line), file) != NULL) {
        char *cursor = line;
        char system_name[64];
        char weights_text[64];
        char a[64];
        char b[64];
        char op[16];
        char c[64];
        char d[64];
        char note[256];
        const mk_system *system = NULL;
        const char *weights;
        double lhs = 0.0;
        double rhs = 0.0;
        mk_status status;
        int ok = 0;

        line_no++;
        if (line_no == 1 || line[0] == '#' || line[0] == '\n' || line[0] == '\r') {
            continue;
        }
        if (!mk_read_field(&cursor, system_name, sizeof(system_name)) ||
            !mk_read_field(&cursor, weights_text, sizeof(weights_text)) ||
            !mk_read_field(&cursor, a, sizeof(a)) ||
            !mk_read_field(&cursor, b, sizeof(b)) ||
            !mk_read_field(&cursor, op, sizeof(op)) ||
            !mk_read_field(&cursor, c, sizeof(c)) ||
            !mk_read_field(&cursor, d, sizeof(d)) ||
            !mk_read_field(&cursor, note, sizeof(note))) {
            fprintf(stderr, "%s:%d: malformed row\n", relative_path, line_no);
            failed = 1;
            continue;
        }
        if (profile_lacks_system(registry, system_name)) {
            continue;
        }
        if (mk_registry_get_system(registry, system_name, &system) != MK_OK) {
            fprintf(stderr, "%s:%d: unknown system %s\n", relative_path, line_no, system_name);
            failed = 1;
            continue;
        }
        weights = strcmp(weights_text, "-") == 0 ? NULL : weights_text;
        status = mk_system_segment_distance_with_weights(system, a, b, weights, &lhs);
        if (status != MK_OK) {
            fprintf(
                stderr,
                "%s:%d: d(%s, %s) in %s returned status %d (%s)\n",
                relative_path,
                line_no,
                a,
                b,
                system_name,
                status,
                note
            );
            failed = 1;
            continue;
        }
        if (strcmp(c, "0") == 0 && strcmp(d, "-") == 0) {
            rhs = 0.0;
        } else {
            status = mk_system_segment_distance_with_weights(system, c, d, weights, &rhs);
            if (status != MK_OK) {
                fprintf(
                    stderr,
                    "%s:%d: d(%s, %s) in %s returned status %d (%s)\n",
                    relative_path,
                    line_no,
                    c,
                    d,
                    system_name,
                    status,
                    note
                );
                failed = 1;
                continue;
            }
        }
        if (strcmp(op, "<") == 0) {
            ok = lhs < rhs;
        } else if (strcmp(op, ">") == 0) {
            ok = lhs > rhs;
        } else if (strcmp(op, "=") == 0) {
            ok = fabs(lhs - rhs) <= 1e-12;
        } else if (strcmp(op, "!=") == 0) {
            ok = fabs(lhs - rhs) > 1e-12;
        } else {
            fprintf(stderr, "%s:%d: unknown operator %s\n", relative_path, line_no, op);
            failed = 1;
            continue;
        }
        if (!ok) {
            fprintf(
                stderr,
                "%s:%d: FAIL [%s] d(%s, %s)=%.10f %s %.10f (%s)\n",
                relative_path,
                line_no,
                system_name,
                a,
                b,
                lhs,
                op,
                rhs,
                note
            );
            failed = 1;
        }
        checked++;
    }

    fclose(file);
    if (checked == 0) {
        fprintf(stderr, "%s: no relations checked\n", relative_path);
        return 1;
    }
    return failed;
}

int main(void)
{
    mk_registry *registry = NULL;
    int failed;

    if (mk_registry_new_builtin(&registry) != MK_OK) {
        fprintf(stderr, "failed to create builtin registry\n");
        return 1;
    }
    failed = check_relations(registry, "tests/golden/relations.tsv");
    mk_registry_free(registry);
    return failed;
}
