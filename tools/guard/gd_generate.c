#include <stdio.h>
#include <string.h>

#include "gd_docs.h"
#include "gd_host.h"

/** Removes the generated pages that no source unit or folder owns any more, naming each that stays.
 */
static bool gd_remove_leftovers(const GdCtx *ctx, const GdTree *expected, const char *root) {
    bool ok = true;
    for (size_t i = 0; i < ctx->tree->files.count; i++) {
        const GdFile *file = gd_tree_at(ctx->tree, i);
        if (gd_docs_is_owned(ctx, file->path) && gd_tree_find(expected, file->path) == nullptr &&
            !gd_host_remove_file(root, file->path)) {
            (void)fprintf(stderr, "guard: cannot remove %s\n", file->path);
            ok = false;
        }
    }
    return ok;
}

int gd_generate_docs(const GdCtx *ctx, const char *root) {
    GdTree expected = gd_tree_make();
    GdVec problems = gd_vec_make(sizeof(GdFinding));
    gd_docs_expected(ctx, &expected, &problems);
    int written = problems.count > 0 ? -1 : 0;
    for (size_t i = 0; i < problems.count; i++) {
        const GdFinding *item = gd_vec_at(&problems, i);
        (void)fprintf(stderr, "%s: %s: %s\n", item->path, item->rule, item->message);
    }
    if (written == 0 && !gd_remove_leftovers(ctx, &expected, root)) {
        written = -1;
    }
    for (size_t i = 0; written >= 0 && i < expected.files.count; i++) {
        const GdFile *want = gd_tree_at(&expected, i);
        const GdFile *have = gd_tree_find(ctx->tree, want->path);
        bool same = have != nullptr && have->len == want->len &&
                    memcmp(have->text, want->text, want->len) == 0;
        if (same) {
            continue;
        }
        if (gd_host_write_file(root, want->path, want->text, want->len)) {
            written++;
        } else {
            (void)fprintf(stderr, "guard: cannot write %s\n", want->path);
            written = -1;
        }
    }
    gd_vec_free(&problems);
    gd_tree_free(&expected);
    return written;
}
