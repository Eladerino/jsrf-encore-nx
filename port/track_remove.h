/* track_remove.h -- REMOVE CUSTOM TRACK's pure sequence.
 *
 * A custom track is one .adx file in the app folder's custom_tracks
 * folder, plus the name file the phone's naming step may have put
 * beside it (<stem>.txt, the file xbox_song_name_file reads). Taking
 * a track back out is host work only, in the shape REMOVE IMPORTED
 * TAG's redo (S3, grfi_remove_tag in graffiti_import.h) settled
 * after the Dec 22 save loss:
 *
 *   1. the gate: the wiring says it is safe to run now (for tracks:
 *      the target is not the pick latched or playing -- there is no
 *      slot to restore for a song, so the live one is simply left
 *      alone and the removal refuses);
 *   2. verify: the leaf the menu listed is still in the folder, as
 *      a directory entry byte-equal to it and a regular file, not a
 *      link -- the name is checked, never trusted;
 *   3. backup first: the WHOLE custom_tracks folder is copied into
 *      save-backups/<stamp>-removetrack and every copied file
 *      verified against its source (track_remove_fs.h); a failed or
 *      unverifiable copy refuses the removal outright;
 *   4. a dry-run log line naming the full paths and their sizes,
 *      before anything is deleted;
 *   5. the delete itself: the track file, then its name file, each
 *      by its exact full host path through the host's remove().
 *      Never a guest delete API, never a bare name against a folder
 *      handle, never a walk that could follow "." or ".." out of
 *      the folder -- the paths are computed here from the one leaf,
 *      and trkrm_leaf_ok refuses any leaf that is not one plain
 *      .adx name before a path is built from it.
 *
 * Two neighbours are deliberately NOT touched, and the log and the
 * menu both say so:
 *   - titles.txt, Encore Studio's dictionary in the same folder, is
 *     Studio's alone to write (kernel_file.c's rule); an entry for
 *     a file that is gone is inert -- the label lookup only runs
 *     for files the scan lists -- and the dictionary's strict
 *     parser would void the whole table over a careless edit.
 *   - District assignments naming the leaf (the settings file's
 *     district_music_<MISSION>=C<leaf> lines) are kept, by that
 *     system's own design: the row shows DEFAULT and the game's
 *     music plays while the file is gone, and the assignment works
 *     again if the file comes back.
 *
 * The sequence here is pure and host-tested behind an ops table,
 * like grfi_remove_tag; the wiring (recomp_manual.c) supplies the
 * host side, and tests/track_remove drives it over synthetic trees.
 */
#ifndef TRACK_REMOVE_H
#define TRACK_REMOVE_H

#include <stddef.h>
#include <stdio.h>
#include <string.h>

/* A leaf the removal will touch: one path component and nothing
 * else. The scan's own bounds (a name over ".adx" and under
 * CUSTOM_NAME_MAX bytes), no separators, no colon, not a dot
 * handle, and the .adx tail folded the way the scan folds it. The
 * 0.2.22 walk escaped through exactly the names this refuses, so
 * they are refused here, before any path is built from the name. */
static int trkrm_leaf_ok(const char *leaf)
{
    size_t i, n;
    const char *e;
    if (!leaf) return 0;
    n = strlen(leaf);
    if (n <= 4 || n >= 96) return 0;
    if (strcmp(leaf, ".") == 0 || strcmp(leaf, "..") == 0) return 0;
    for (i = 0; i < n; i++) {
        char c = leaf[i];
        if (c == '/' || c == '\\' || c == ':') return 0;
    }
    e = leaf + n - 4;
    if (e[0] != '.') return 0;
    if (!((e[1] == 'a' || e[1] == 'A') && (e[2] == 'd' || e[2] == 'D') &&
          (e[3] == 'x' || e[3] == 'X')))
        return 0;
    return 1;
}

/* The name file for a leaf, by xbox_song_name_file's own rule: the
 * leaf with its last extension replaced by .txt ("My Song.adx" ->
 * "My Song.txt"). Returns 1 and writes the name, else 0. */
static int trkrm_name_leaf(const char *leaf, char *out, size_t cap)
{
    const char *dot = strrchr(leaf, '.');
    size_t stem;
    if (!dot || !out) return 0;
    stem = (size_t)(dot - leaf);
    if (stem + 5 > cap) return 0;   /* the stem, ".txt" and the NUL */
    memcpy(out, leaf, stem);
    memcpy(out + stem, ".txt", 5);
    return 1;
}

struct trkrm_ops {
    int  (*gate)(void *ctx);          /* 1 = safe to run now */
    /* The store really holds the leaf named by the two full paths:
     * a directory entry byte-equal to the leaf, a regular file and
     * not a link. Fills the track's size, and its name file's size
     * (-1 when there is no name file to remove). */
    int  (*verify_target)(void *ctx, const char *adx_path,
                          const char *txt_path,
                          long *adx_size, long *txt_size);
    /* The whole store copied into save-backups/<stamp>-removetrack
     * and verified. 1 = safe to go. */
    int  (*backup)(void *ctx);
    /* One full host path removed; 1 = the remove() landed. */
    int  (*remove_file)(void *ctx, const char *host_path);
    int  (*exists)(void *ctx, const char *host_path);
    void (*log)(void *ctx, const char *line);   /* one [TRACK] line */
    void *ctx;
};

/* Remove one custom track: leaf is the file name the menu's scan
 * listed, dir the custom_tracks folder it was listed from. Returns
 * 1 when the track is out (its file, and its name file when it had
 * one, deleted; the folder's copy sits verified in save-backups),
 * 0 when a check or step failed (nothing was deleted, or the
 * failure is named in the log and the track can be retried), and
 * -1 when the gate refused and nothing ran at all. */
static int trkrm_remove_track(const struct trkrm_ops *ops,
                              const char *dir, const char *leaf)
{
    char line[2600], name_leaf[128], adx_path[1200], txt_path[1200];
    long adx_size = -1, txt_size = -1;

    if (!ops->gate(ops->ctx)) return -1;
    if (!trkrm_leaf_ok(leaf)) {
        snprintf(line, sizeof line,
                 "[TRACK] remove: refused: \"%s\" is not one plain "
                 ".adx file name; nothing was deleted",
                 leaf ? leaf : "(null)");
        ops->log(ops->ctx, line);
        return 0;
    }
    if (!trkrm_name_leaf(leaf, name_leaf, sizeof name_leaf)) {
        snprintf(line, sizeof line,
                 "[TRACK] remove: %s refused: its name file's name "
                 "would not compute; nothing was deleted", leaf);
        ops->log(ops->ctx, line);
        return 0;
    }
    if (snprintf(adx_path, sizeof adx_path, "%s/%s", dir, leaf) >=
            (int)sizeof adx_path ||
        snprintf(txt_path, sizeof txt_path, "%s/%s", dir, name_leaf) >=
            (int)sizeof txt_path) {
        snprintf(line, sizeof line,
                 "[TRACK] remove: %s refused: the folder path is too "
                 "long to name it in full; nothing was deleted", leaf);
        ops->log(ops->ctx, line);
        return 0;
    }
    if (!ops->verify_target(ops->ctx, adx_path, txt_path,
                            &adx_size, &txt_size)) {
        snprintf(line, sizeof line,
                 "[TRACK] remove: %s refused: the folder does not "
                 "hold that exact name as a plain file; nothing "
                 "was deleted", leaf);
        ops->log(ops->ctx, line);
        return 0;
    }
    if (!ops->backup(ops->ctx)) {
        snprintf(line, sizeof line,
                 "[TRACK] remove: %s refused: the backup copy into "
                 "save-backups failed or would not verify; "
                 "nothing was deleted", leaf);
        ops->log(ops->ctx, line);
        return 0;
    }
    if (txt_size >= 0)
        snprintf(line, sizeof line,
                 "[TRACK] remove: dry run: %s (%ld bytes), %s "
                 "(%ld bytes) -- deleting now",
                 adx_path, adx_size, txt_path, txt_size);
    else
        snprintf(line, sizeof line,
                 "[TRACK] remove: dry run: %s (%ld bytes), no name "
                 "file -- deleting now", adx_path, adx_size);
    ops->log(ops->ctx, line);
    if (!ops->remove_file(ops->ctx, adx_path) &&
        ops->exists(ops->ctx, adx_path)) {
        snprintf(line, sizeof line,
                 "[TRACK] remove: %s would not delete; the track "
                 "stays in the list", adx_path);
        ops->log(ops->ctx, line);
        return 0;
    }
    if (txt_size >= 0 &&
        !ops->remove_file(ops->ctx, txt_path) &&
        ops->exists(ops->ctx, txt_path)) {
        /* The track itself is out; a name file that will not go is
         * an orphan -- nothing reads it without its track -- so it
         * is named in the log, not treated as the removal failing. */
        snprintf(line, sizeof line,
                 "[TRACK] remove: %s is out, but its name file %s "
                 "would not delete and stays behind, unused",
                 leaf, txt_path);
        ops->log(ops->ctx, line);
        return 1;
    }
    snprintf(line, sizeof line,
             "[TRACK] remove: %s removed; the folder it came from "
             "is copied in save-backups", leaf);
    ops->log(ops->ctx, line);
    return 1;
}

#endif /* TRACK_REMOVE_H */
