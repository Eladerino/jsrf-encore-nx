/* backup_prune.h -- pruning for the removal backups (row 1020).
 *
 * REMOVE IMPORTED TAG (S3) and REMOVE CUSTOM TRACK each copy what
 * they are about to delete into files/save-backups/ first, under
 * <stamp>-remove and <stamp>-removetrack. Nothing pruned those
 * families: every removal kept its copy forever. They are pruned
 * here, in save_backup.h's launch-family shape: after a removal's
 * backup lands, the family's oldest folders past the keep count
 * are deleted, newest kept.
 *
 * A family name is the UTC stamp the wirings use (YYYYMMDD-HHMMSS),
 * the family's suffix, and nothing after it -- or the -2, -3...
 * collision form the wirings take when two backups land in the
 * same second. Only folders with exactly that shape are listed or
 * removed, and only ever inside the save-backups root the caller
 * names: the -launch and -setup families prune themselves
 * (save_backup.h, SaveGuard) and are never matched here, and a
 * folder that merely starts alike is not a family member.
 *
 * The remove never follows a symlink (lstat throughout; a link is
 * unlinked itself, its target untouched), in the Dec 22 shape.
 *
 * POSIX only, like the host tests that drive it
 * (tests/track_remove, tests/graffiti_import). On Windows the
 * prune is a no-op: the backups accumulate there rather than a
 * delete running untested. */
#ifndef BACKUP_PRUNE_H
#define BACKUP_PRUNE_H

#include <ctype.h>
#include <string.h>

#define BKPR_PATH_MAX 1200
#define BKPR_NAME_MAX 96
#define BKPR_MAX_NAMES 256

#if !defined(_WIN32)

#include <dirent.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>


/* The name is one family's: the stamp, the suffix, and nothing
 * else, or the stamp, the suffix and -<digits>. */
static int bkpr_is_family_name(const char *name, const char *suffix)
{
    size_t sl = strlen(suffix), total = strlen(name), i;
    if (total < 15 + sl) return 0;
    for (i = 0; i < 8; i++)
        if (!isdigit((unsigned char)name[i])) return 0;
    if (name[8] != '-') return 0;
    for (i = 9; i < 15; i++)
        if (!isdigit((unsigned char)name[i])) return 0;
    if (strncmp(name + 15, suffix, sl) != 0) return 0;
    if (total == 15 + sl) return 1;
    if (name[15 + sl] != '-') return 0;
    if (total == 16 + sl) return 0;
    for (i = 16 + sl; i < total; i++)
        if (!isdigit((unsigned char)name[i])) return 0;
    return 1;
}

/* Oldest first: the stamp, then the collision number as a number (the
 * plain name is the first of its second, and -10 comes after -9). Within
 * one stamp the suffix is the same, so the longer name has the larger
 * number. */
static int bkpr_cmp_names(const void *a, const void *b)
{
    const char *x = (const char *)a, *y = (const char *)b;
    int c = strncmp(x, y, 15);
    size_t lx, ly;
    if (c) return c;
    lx = strlen(x); ly = strlen(y);
    if (lx != ly) return lx < ly ? -1 : 1;
    return strcmp(x, y);
}

/* The family's folder names in root, oldest first (the UTC stamp
 * sorts chronologically). Returns the count, capped at max. Only
 * real folders count: a symlink wearing a family name is not one
 * (lstat sees the link itself). */
static int bkpr_list(const char *root, const char *suffix,
                     char (*names)[BKPR_NAME_MAX], int max)
{
    DIR *d = opendir(root);
    struct dirent *de;
    int count = 0;
    if (!d) return 0;
    while ((de = readdir(d)) != NULL) {
        char full[BKPR_PATH_MAX];
        struct stat st;
        if (!bkpr_is_family_name(de->d_name, suffix)) continue;
        snprintf(full, sizeof full, "%s/%s", root, de->d_name);
        if (lstat(full, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
        if (count < max) {
            snprintf(names[count], BKPR_NAME_MAX, "%s", de->d_name);
            count++;
        }
    }
    closedir(d);
    if (count > 1)
        qsort(names, (size_t)count, BKPR_NAME_MAX, bkpr_cmp_names);
    return count;
}

/* Removes a file or a folder tree below root. Only ever called on
 * family paths bkpr_list produced inside the caller's root. */
static void bkpr_remove_tree(const char *path)
{
    struct stat st;
    if (lstat(path, &st) != 0) return;
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        if (d) {
            struct dirent *de;
            while ((de = readdir(d)) != NULL) {
                char child[BKPR_PATH_MAX];
                if (!strcmp(de->d_name, ".") ||
                    !strcmp(de->d_name, "..")) continue;
                snprintf(child, sizeof child, "%s/%s", path, de->d_name);
                bkpr_remove_tree(child);
            }
            closedir(d);
        }
        rmdir(path);
    } else {
        remove(path);
    }
}

/* Deletes the family's oldest folders in root until keep remain.
 * The pruned folders' names are written into pruned (up to
 * max_pruned) so the caller can log them in its own style. The
 * return is how many names were written there, never more than
 * max_pruned, so the caller may loop on it as it stands (row 1967);
 * total, when given, gets how many folders went. keep < 0 prunes
 * nothing.
 * protect, when given, names the one folder this pass must not
 * take -- the backup the caller just wrote: with the clock
 * behind the older stamps it sorts oldest of all, and a prune
 * that took it would delete the copy the removal just made
 * (Review 3). It still counts toward keep. */
static int bkpr_prune(const char *root, const char *suffix, int keep,
                      char (*pruned)[BKPR_NAME_MAX], int max_pruned,
                      const char *protect, int *total)
{
    static char names[BKPR_MAX_NAMES][BKPR_NAME_MAX];
    int n, gone = 0;
    if (total) *total = 0;
    if (keep < 0) return 0;
    n = bkpr_list(root, suffix, names, BKPR_MAX_NAMES);
    while (n > keep) {
        char path[BKPR_PATH_MAX];
        int idx = -1, i;
        for (i = 0; i < n; i++)
            if (!protect || strcmp(names[i], protect) != 0) {
                idx = i;
                break;
            }
        if (idx < 0) break;     /* only the protected one is left */
        snprintf(path, sizeof path, "%s/%s", root, names[idx]);
        bkpr_remove_tree(path);
        if (pruned && gone < max_pruned)
            snprintf(pruned[gone], BKPR_NAME_MAX, "%s", names[idx]);
        gone++;
        n--;
        if (idx < n)
            memmove(names + idx, names + idx + 1,
                    (size_t)(n - idx) * BKPR_NAME_MAX);
    }
    if (total) *total = gone;
    if (!pruned || max_pruned < 0) return 0;
    return gone < max_pruned ? gone : max_pruned;
}

#else  /* _WIN32: no pruning (see the header note) */

static int bkpr_prune(const char *root, const char *suffix, int keep,
                      char (*pruned)[96], int max_pruned,
                      const char *protect, int *total)
{
    (void)root; (void)suffix; (void)keep; (void)pruned; (void)max_pruned;
    (void)protect;
    if (total) *total = 0;
    return 0;
}

#endif

#endif /* BACKUP_PRUNE_H */
