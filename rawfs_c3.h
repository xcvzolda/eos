#ifndef RAWFS_C3_H
#define RAWFS_C3_H

#include "elib.h"
#include "blkdev_spi2.h"

#define RAWFS_C3_MAGIC         0x52415733u /* "RAW3" */
#define RAWFS_C3_VERSION       1u
#define RAWFS_C3_NAME_MAX      28u
#define RAWFS_C3_DIRECT_BLOCKS 7u
#define RAWFS_C3_MAX_INODES    32u
#define RAWFS_C3_INVALID_BLK   0xFFFFFFFFu

typedef struct rawfs_c3_superblock {
    uint32_t magic;
    uint32_t version;
    uint32_t total_blocks;
    uint32_t bitmap_start_lba;
    uint32_t bitmap_blocks;
    uint32_t inode_start_lba;
    uint32_t inode_blocks;
    uint32_t data_start_lba;
    uint32_t max_inodes;
    uint32_t reserved[7];
} rawfs_c3_superblock_t;

typedef struct rawfs_c3_inode {
    uint8_t  used;
    uint8_t  reserved[3];
    uint32_t size;
    uint32_t blocks[RAWFS_C3_DIRECT_BLOCKS];
    char     name[RAWFS_C3_NAME_MAX];
} rawfs_c3_inode_t;

typedef struct rawfs_c3_dir_entry {
    uint32_t inode_idx;
    uint32_t size;
    char     name[RAWFS_C3_NAME_MAX];
} rawfs_c3_dir_entry_t;

typedef struct rawfs_c3 {
    blkdev_spi2_t         *dev;
    bool                   mounted;
    rawfs_c3_superblock_t  sb;
    uint8_t                sec_buf[BLKDEV_SPI2_BLOCK_SIZE];
} rawfs_c3_t;

typedef struct rawfs_c3_file {
    rawfs_c3_t *fs;
    uint32_t    inode_idx;
    uint32_t    offset;
    uint32_t    open_flags;
    bool        in_use;
} rawfs_c3_file_t;

/* Format & mount */
int rawfs_c3_format(blkdev_spi2_t *dev, uint32_t max_inodes);
int rawfs_c3_mount(rawfs_c3_t *fs, blkdev_spi2_t *dev);
int rawfs_c3_unmount(rawfs_c3_t *fs);

/* File & directory operations */
int rawfs_c3_open(rawfs_c3_t *fs, rawfs_c3_file_t *handle, const char *path, uint32_t flags);
int rawfs_c3_unlink(rawfs_c3_t *fs, const char *path);
int rawfs_c3_ls(rawfs_c3_t *fs, rawfs_c3_dir_entry_t *entries, size_t max_entries, size_t *out_count);

#endif /* RAWFS_C3_H */
