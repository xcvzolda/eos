#ifndef RAWFS_C3_H
#define RAWFS_C3_H

#include "elib.h"
#include "blkdev_spi2.h"

#define RAWFS_C3_MAGIC          0x52415733u /* "RAW3" */
#define RAWFS_C3_VERSION        2u
#define RAWFS_C3_NAME_MAX       28u
#define RAWFS_C3_DIRECT_BLOCKS  6u
#define RAWFS_C3_INDIRECT_PTRS  (BLKDEV_SPI2_BLOCK_SIZE / sizeof(uint32_t)) /* 128 */
#define RAWFS_C3_MAX_FILE_BLKS  (RAWFS_C3_DIRECT_BLOCKS + RAWFS_C3_INDIRECT_PTRS) /* 134 */
#define RAWFS_C3_MAX_FILE_BYTES (RAWFS_C3_MAX_FILE_BLKS * BLKDEV_SPI2_BLOCK_SIZE) /* 68608 */
#define RAWFS_C3_MAX_INODES     64u
#define RAWFS_C3_INVALID_BLK    0xFFFFFFFFu
#define RAWFS_C3_ROOT_INODE     0xFFFFFFFEu
#define RAWFS_C3_NO_PARENT      0xFFFFFFFFu

typedef enum rawfs_c3_inode_type {
    RAWFS_C3_TYPE_FREE = 0,
    RAWFS_C3_TYPE_FILE = 1,
    RAWFS_C3_TYPE_DIR  = 2
} rawfs_c3_inode_type_t;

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

/* 64-byte inode: 1 + 3 + 4 + 4 + 4 + (6*4) + 4 + 28 = 76? Let's keep exact 64-byte alignment */
typedef struct rawfs_c3_inode {
    uint8_t  type;                                 /* rawfs_c3_inode_type_t */
    uint8_t  reserved[3];
    uint32_t size;                                 /* File byte size */
    uint32_t parent_idx;                           /* Parent dir inode idx, or RAWFS_C3_ROOT_INODE */
    uint32_t indirect_block;                       /* LBA of 512B block of 128 uint32_t LBAs */
    uint32_t blocks[RAWFS_C3_DIRECT_BLOCKS];       /* 6 direct 512B data block LBAs */
    char     name[RAWFS_C3_NAME_MAX];              /* Base component name */
} rawfs_c3_inode_t;

typedef struct rawfs_c3_dir_entry {
    uint32_t inode_idx;
    uint8_t  type;                                 /* RAWFS_C3_TYPE_FILE or RAWFS_C3_TYPE_DIR */
    uint32_t size;
    char     name[RAWFS_C3_NAME_MAX];
} rawfs_c3_dir_entry_t;

typedef struct rawfs_c3 {
    blkdev_spi2_t        *dev;
    bool                  mounted;
    rawfs_c3_superblock_t sb;
    uint8_t               sec_buf[BLKDEV_SPI2_BLOCK_SIZE];
    uint8_t               ind_buf[BLKDEV_SPI2_BLOCK_SIZE];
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
int rawfs_c3_mkdir(rawfs_c3_t *fs, const char *path);
int rawfs_c3_open(rawfs_c3_t *fs, rawfs_c3_file_t *handle, const char *path, uint32_t flags);
int rawfs_c3_unlink(rawfs_c3_t *fs, const char *path);
int rawfs_c3_rmdir(rawfs_c3_t *fs, const char *path);
int rawfs_c3_ls(rawfs_c3_t *fs, const char *dir_path, rawfs_c3_dir_entry_t *entries,
                size_t max_entries, size_t *out_count);

#endif /* RAWFS_C3_H */
