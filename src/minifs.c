// src/minifs.c
#define _FILE_OFFSET_BITS 64
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>

#include "allocator.h"
#include <fcntl.h>

// ---- On-disk layout --------------------------------------------------
//
// [Superblock][Directory table of fixed size][Data region (append-only)]
//
// Superblock: basic metadata + current end of data region.
// Directory: fixed-size array of entries. Each entry records name, offset, size.
// Data: raw bytes of each stored file, written sequentially.
//
// NOTE: This is a simple demo FS (no free list, no compaction).
// Re-writing a file appends new data and updates the directory entry.
//
// ----------------------------------------------------------------------

#define MINIFS_MAGIC 0x4D494E49u /* 'MINI' */
#define MINIFS_VERSION 1u
#define MINIFS_NAME_MAX 64u

typedef struct __attribute__((packed)) {
    uint32_t magic;        // MINIFS_MAGIC
    uint32_t version;      // MINIFS_VERSION
    uint32_t max_files;    // number of directory entries
    uint64_t dir_offset;   // where directory begins (right after superblock)
    uint64_t dir_size;     // bytes reserved for directory
    uint64_t data_offset;  // where data region starts
    uint64_t data_end;     // current end of data (next write offset)
} mini_super_t;

typedef struct __attribute__((packed)) {
    uint8_t  used;                         // 0 = free, 1 = in use
    char     name[MINIFS_NAME_MAX];        // zero-terminated (if shorter)
    uint64_t offset;                       // absolute file offset in image
    uint64_t size;                         // bytes
} mini_dirent_t;

// ---- Helpers ----------------------------------------------------------

static int read_super(FILE *fp, mini_super_t *sb) {
    if (fseeko(fp, 0, SEEK_SET) != 0) return -1;
    if (fread(sb, sizeof(*sb), 1, fp) != 1) return -1;
    if (sb->magic != MINIFS_MAGIC || sb->version != MINIFS_VERSION) {
        errno = EINVAL;
        return -1;
    }
    return 0;
}

static int write_super(FILE *fp, const mini_super_t *sb) {
    if (fseeko(fp, 0, SEEK_SET) != 0) return -1;
    if (fwrite(sb, sizeof(*sb), 1, fp) != 1) return -1;
    return 0;
}

static int read_dir_table(FILE *fp, const mini_super_t *sb, mini_dirent_t *dir) {
    if (fseeko(fp, (off_t)sb->dir_offset, SEEK_SET) != 0) return -1;
    if (fread(dir, (size_t)sb->dir_size, 1, fp) != 1) return -1;
    return 0;
}

static int write_dir_table(FILE *fp, const mini_super_t *sb, const mini_dirent_t *dir) {
    if (fseeko(fp, (off_t)sb->dir_offset, SEEK_SET) != 0) return -1;
    if (fwrite(dir, (size_t)sb->dir_size, 1, fp) != 1) return -1;
    return 0;
}

static int name_equals(const char *a, const char *b) {
    return strncmp(a, b, MINIFS_NAME_MAX) == 0;
}

static int name_fits(const char *name) {
    return name && strlen(name) > 0 && strlen(name) < MINIFS_NAME_MAX;
}

// Find an entry by name, return index or -1.
static int find_entry(mini_dirent_t *dir, uint32_t max_files, const char *name) {
    for (uint32_t i = 0; i < max_files; ++i) {
        if (dir[i].used && name_equals(dir[i].name, name))
            return (int)i;
    }
    return -1;
}

// Find a free slot, return index or -1.
static int find_free(mini_dirent_t *dir, uint32_t max_files) {
    for (uint32_t i = 0; i < max_files; ++i) {
        if (!dir[i].used) return (int)i;
    }
    return -1;
}

// ---- Commands ---------------------------------------------------------

static int fs_mkfs(const char *img, uint32_t max_files) {
    if (max_files == 0) max_files = 128;

    FILE *fp = fopen(img, "wb+");
    if (!fp) { perror("[minifs] mkfs: open"); return 1; }

    mini_super_t sb = {0};
    sb.magic      = MINIFS_MAGIC;
    sb.version    = MINIFS_VERSION;
    sb.max_files  = max_files;
    sb.dir_offset = sizeof(mini_super_t);
    sb.dir_size   = (uint64_t)max_files * sizeof(mini_dirent_t);
    sb.data_offset= sb.dir_offset + sb.dir_size;
    sb.data_end   = sb.data_offset;

    // Initialize file to at least data_offset bytes so the directory exists.
    // Write superblock
    if (write_super(fp, &sb) != 0) { perror("[minifs] mkfs: write super"); fclose(fp); return 1; }

    // Zero out directory table
    mini_dirent_t *dir = (mini_dirent_t *)mini_malloc((size_t)sb.dir_size);
    if (!dir) { fprintf(stderr, "[minifs] mkfs: OOM\n"); fclose(fp); return 1; }
    memset(dir, 0, (size_t)sb.dir_size);

    if (write_dir_table(fp, &sb, dir) != 0) {
        perror("[minifs] mkfs: write dir");
        mini_free(dir);
        fclose(fp);
        return 1;
    }
    mini_free(dir);

    // Ensure file is extended to data_offset
    if (fseeko(fp, (off_t)sb.data_offset - 1, SEEK_SET) != 0) {
        perror("[minifs] mkfs: fseeko");
        fclose(fp);
        return 1;
    }
    if (fputc(0, fp) == EOF) {
        perror("[minifs] mkfs: extend");
        fclose(fp);
        return 1;
    }

    printf("[minifs] mkfs: created '%s' with %u slots\n", img, max_files);
    fclose(fp);
    return 0;
}

static int fs_ls(const char *img) {
    FILE *fp = fopen(img, "rb");
    if (!fp) { perror("[minifs] ls: open"); return 1; }

    mini_super_t sb;
    if (read_super(fp, &sb) != 0) { perror("[minifs] ls: super"); fclose(fp); return 1; }

    mini_dirent_t *dir = (mini_dirent_t *)mini_malloc((size_t)sb.dir_size);
    if (!dir) { fprintf(stderr, "[minifs] ls: OOM\n"); fclose(fp); return 1; }
    if (read_dir_table(fp, &sb, dir) != 0) { perror("[minifs] ls: dir"); mini_free(dir); fclose(fp); return 1; }

    printf("NAME%*sSIZE (bytes)\n", (int)(MINIFS_NAME_MAX - 4 + 2), ""); // pad
    printf("----%*s-----------\n", (int)(MINIFS_NAME_MAX - 4 + 2), "");
    for (uint32_t i = 0; i < sb.max_files; ++i) {
        if (dir[i].used) {
            printf("%-*s  %llu\n", (int)MINIFS_NAME_MAX, dir[i].name, (unsigned long long)dir[i].size);
        }
    }

    mini_free(dir);
    fclose(fp);
    return 0;
}

static int fs_cat(const char *img, const char *name) {
    if (!name_fits(name)) { fprintf(stderr, "[minifs] cat: invalid name\n"); return 1; }

    FILE *fp = fopen(img, "rb");
    if (!fp) { perror("[minifs] cat: open"); return 1; }

    mini_super_t sb;
    if (read_super(fp, &sb) != 0) { perror("[minifs] cat: super"); fclose(fp); return 1; }

    mini_dirent_t *dir = (mini_dirent_t *)mini_malloc((size_t)sb.dir_size);
    if (!dir) { fprintf(stderr, "[minifs] cat: OOM\n"); fclose(fp); return 1; }
    if (read_dir_table(fp, &sb, dir) != 0) { perror("[minifs] cat: dir"); mini_free(dir); fclose(fp); return 1; }

    int idx = find_entry(dir, sb.max_files, name);
    if (idx < 0) {
        fprintf(stderr, "[minifs] cat: '%s' not found\n", name);
        mini_free(dir);
        fclose(fp);
        return 1;
    }

    mini_dirent_t *e = &dir[idx];
    if (fseeko(fp, (off_t)e->offset, SEEK_SET) != 0) { perror("[minifs] cat: seek"); mini_free(dir); fclose(fp); return 1; }

    const size_t chunk = 64 * 1024;
    unsigned char *buf = (unsigned char *)mini_malloc(chunk);
    if (!buf) { fprintf(stderr, "[minifs] cat: OOM\n"); mini_free(dir); fclose(fp); return 1; }

    uint64_t remaining = e->size;
    while (remaining > 0) {
        size_t toread = (remaining > chunk) ? chunk : (size_t)remaining;
        size_t got = fread(buf, 1, toread, fp);
        if (got == 0) break;
        fwrite(buf, 1, got, stdout);
        remaining -= got;
    }

    mini_free(buf);
    mini_free(dir);
    fclose(fp);
    return 0;
}

static int fs_write(const char *img, const char *name, const char *host_src) {
    if (!name_fits(name)) { fprintf(stderr, "[minifs] write: invalid name (1..63 chars)\n"); return 1; }

    // Open image read+write
    FILE *fp = fopen(img, "rb+");
    if (!fp) { perror("[minifs] write: open image"); return 1; }

    mini_super_t sb;
    if (read_super(fp, &sb) != 0) { perror("[minifs] write: super"); fclose(fp); return 1; }

    mini_dirent_t *dir = (mini_dirent_t *)mini_malloc((size_t)sb.dir_size);
    if (!dir) { fprintf(stderr, "[minifs] write: OOM\n"); fclose(fp); return 1; }
    if (read_dir_table(fp, &sb, dir) != 0) { perror("[minifs] write: dir"); mini_free(dir); fclose(fp); return 1; }

    // Read source file from host
    FILE *fsrc = fopen(host_src, "rb");
    if (!fsrc) { perror("[minifs] write: open src"); mini_free(dir); fclose(fp); return 1; }

    if (fseeko(fsrc, 0, SEEK_END) != 0) { perror("[minifs] write: seek src end"); fclose(fsrc); mini_free(dir); fclose(fp); return 1; }
    off_t src_size = ftello(fsrc);
    if (src_size < 0) { perror("[minifs] write: tell src"); fclose(fsrc); mini_free(dir); fclose(fp); return 1; }
    if (fseeko(fsrc, 0, SEEK_SET) != 0) { perror("[minifs] write: rewind src"); fclose(fsrc); mini_free(dir); fclose(fp); return 1; }

    // Ensure there is an entry (existing or new)
    int idx = find_entry(dir, sb.max_files, name);
    if (idx < 0) {
        idx = find_free(dir, sb.max_files);
        if (idx < 0) {
            fprintf(stderr, "[minifs] write: directory full\n");
            fclose(fsrc);
            mini_free(dir);
            fclose(fp);
            return 1;
        }
        dir[idx].used = 1;
        memset(dir[idx].name, 0, MINIFS_NAME_MAX);
        strncpy(dir[idx].name, name, MINIFS_NAME_MAX - 1);
    }

    // Append data at sb.data_end
    uint64_t write_off = sb.data_end;
    if (fseeko(fp, (off_t)write_off, SEEK_SET) != 0) {
        perror("[minifs] write: seek data");
        fclose(fsrc);
        mini_free(dir);
        fclose(fp);
        return 1;
    }

    // Copy file in chunks
    const size_t chunk = 64 * 1024;
    unsigned char *buf = (unsigned char *)mini_malloc(chunk);
    if (!buf) { fprintf(stderr, "[minifs] write: OOM\n"); fclose(fsrc); mini_free(dir); fclose(fp); return 1; }

    uint64_t total = 0;
    while (1) {
        size_t got = fread(buf, 1, chunk, fsrc);
        if (got == 0) break;
        if (fwrite(buf, 1, got, fp) != got) {
            perror("[minifs] write: write data");
            mini_free(buf);
            fclose(fsrc);
            mini_free(dir);
            fclose(fp);
            return 1;
        }
        total += got;
    }

    mini_free(buf);
    fclose(fsrc);

    // Update entry + superblock
    dir[idx].offset = write_off;
    dir[idx].size   = total;
    sb.data_end     = write_off + total;

    if (write_dir_table(fp, &sb, dir) != 0) { perror("[minifs] write: write dir"); mini_free(dir); fclose(fp); return 1; }
    if (write_super(fp, &sb) != 0) { perror("[minifs] write: write super"); mini_free(dir); fclose(fp); return 1; }

    printf("[minifs] write: '%s' (%llu bytes) → %s\n", name, (unsigned long long)total, img);

    mini_free(dir);
    fclose(fp);
    return 0;
}

// ---- Public entry point for the module --------------------------------
//
// Usage:
//   ./minios minifs mkfs <img> [maxfiles]
//   ./minios minifs ls <img>
//   ./minios minifs write <img> <name> <host_src_file>
//   ./minios minifs cat <img> <name>
//
int cmd_minifs(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr,
            "Usage:\n"
            "  minifs mkfs <img> [maxfiles=128]\n"
            "  minifs ls <img>\n"
            "  minifs write <img> <name> <host_src_file>\n"
            "  minifs cat <img> <name>\n");
        return 1;
    }

    const char *sub = argv[0]; // in your main dispatcher you'll pass args after 'minifs'
    // NOTE: depending on your main.c, you may pass (argc-1, argv+1) etc.
    // Here we assume cmd_minifs receives argv like: ["mkfs", "<img>", ...]
    if (strcmp(sub, "mkfs") == 0) {
        if (argc < 2) { fprintf(stderr, "minifs mkfs <img> [maxfiles]\n"); return 1; }
        const char *img = argv[1];
        uint32_t maxf = (argc >= 3) ? (uint32_t)strtoul(argv[2], NULL, 10) : 128u;
        return fs_mkfs(img, maxf);
    } else if (strcmp(sub, "ls") == 0) {
        if (argc < 2) { fprintf(stderr, "minifs ls <img>\n"); return 1; }
        return fs_ls(argv[1]);
    } else if (strcmp(sub, "write") == 0) {
        if (argc < 4) { fprintf(stderr, "minifs write <img> <name> <host_src_file>\n"); return 1; }
        return fs_write(argv[1], argv[2], argv[3]);
    } else if (strcmp(sub, "cat") == 0) {
        if (argc < 3) { fprintf(stderr, "minifs cat <img> <name>\n"); return 1; }
        return fs_cat(argv[1], argv[2]);
    }

    fprintf(stderr, "minifs: unknown subcommand '%s'\n", sub);
    return 1;
}
