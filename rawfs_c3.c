#include "rawfs_c3.h"

#define INODES_PER_BLK (BLKDEV_SPI2_BLOCK_SIZE / sizeof(rawfs_c3_inode_t))
#define BITS_PER_BLK   (BLKDEV_SPI2_BLOCK_SIZE * 8u)

static uint32_t calc_inode_blocks(uint32_t max_inodes) {
    uint32_t per_blk = (uint32_t)INODES_PER_BLK;
    return (max_inodes + per_blk - 1u) / per_blk;
}

static uint32_t calc_bitmap_blocks(uint32_t total_blocks) {
    uint32_t per_blk = (uint32_t)BITS_PER_BLK;
    return (total_blocks + per_blk - 1u) / per_blk;
}

static int read_sb_raw(blkdev_spi2_t *dev, rawfs_c3_superblock_t *sb) {
    uint8_t blk[BLKDEV_SPI2_BLOCK_SIZE];
    if (blkdev_spi2_read_blocks(dev, 0u, 1u, blk) != 0) {
        return -1;
    }
    elib_memcpy(sb, blk, sizeof(*sb));
    return 0;
}

static int write_sb_raw(blkdev_spi2_t *dev, const rawfs_c3_superblock_t *sb) {
    uint8_t blk[BLKDEV_SPI2_BLOCK_SIZE];
    elib_memset(blk, 0, sizeof(blk));
    elib_memcpy(blk, sb, sizeof(*sb));
    return blkdev_spi2_write_blocks(dev, 0u, 1u, blk);
}

static int read_inode(rawfs_c3_t *fs, uint32_t idx, rawfs_c3_inode_t *ino) {
    uint32_t blk_off = idx / (uint32_t)INODES_PER_BLK;
    uint32_t slot    = idx % (uint32_t)INODES_PER_BLK;
    uint8_t blk[BLKDEV_SPI2_BLOCK_SIZE];

    if (idx >= fs->sb.max_inodes) {
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }
    if (blkdev_spi2_read_blocks(fs->dev, fs->sb.inode_start_lba + blk_off, 1u, blk) != 0) {
        return -1;
    }
    elib_memcpy(ino, blk + (slot * sizeof(rawfs_c3_inode_t)), sizeof(*ino));
    return 0;
}

static int write_inode(rawfs_c3_t *fs, uint32_t idx, const rawfs_c3_inode_t *ino) {
    uint32_t blk_off = idx / (uint32_t)INODES_PER_BLK;
    uint32_t slot    = idx % (uint32_t)INODES_PER_BLK;
    uint8_t blk[BLKDEV_SPI2_BLOCK_SIZE];

    if (idx >= fs->sb.max_inodes) {
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }
    if (blkdev_spi2_read_blocks(fs->dev, fs->sb.inode_start_lba + blk_off, 1u, blk) != 0) {
        return -1;
    }
    elib_memcpy(blk + (slot * sizeof(rawfs_c3_inode_t)), ino, sizeof(*ino));
    return blkdev_spi2_write_blocks(fs->dev, fs->sb.inode_start_lba + blk_off, 1u, blk);
}

static int bitmap_set_bit(rawfs_c3_t *fs, uint32_t lba, bool used) {
    uint32_t blk_off = lba / (uint32_t)BITS_PER_BLK;
    uint32_t in_blk  = lba % (uint32_t)BITS_PER_BLK;
    uint32_t byte_i  = in_blk / 8u;
    uint8_t  mask    = (uint8_t)(1u << (in_blk % 8u));
    uint8_t  blk[BLKDEV_SPI2_BLOCK_SIZE];

    if (blk_off >= fs->sb.bitmap_blocks || lba >= fs->sb.total_blocks) {
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }
    if (blkdev_spi2_read_blocks(fs->dev, fs->sb.bitmap_start_lba + blk_off, 1u, blk) != 0) {
        return -1;
    }
    if (used) {
        blk[byte_i] |= mask;
    } else {
        blk[byte_i] &= (uint8_t)(~mask);
    }
    return blkdev_spi2_write_blocks(fs->dev, fs->sb.bitmap_start_lba + blk_off, 1u, blk);
}

static uint32_t alloc_data_block(rawfs_c3_t *fs) {
    uint8_t blk[BLKDEV_SPI2_BLOCK_SIZE];

    for (uint32_t b_off = 0u; b_off < fs->sb.bitmap_blocks; b_off++) {
        if (blkdev_spi2_read_blocks(fs->dev, fs->sb.bitmap_start_lba + b_off, 1u, blk) != 0) {
            return RAWFS_C3_INVALID_BLK;
        }
        for (uint32_t byte_i = 0u; byte_i < BLKDEV_SPI2_BLOCK_SIZE; byte_i++) {
            if (blk[byte_i] == 0xFFu) {
                continue;
            }
            for (uint32_t bit_i = 0u; bit_i < 8u; bit_i++) {
                uint8_t mask = (uint8_t)(1u << bit_i);
                if ((blk[byte_i] & mask) == 0u) {
                    uint32_t cand_lba = b_off * (uint32_t)BITS_PER_BLK + byte_i * 8u + bit_i;
                    if (cand_lba < fs->sb.data_start_lba || cand_lba >= fs->sb.total_blocks) {
                        elib_set_errno(ELIB_ENOSPC);
                        return RAWFS_C3_INVALID_BLK;
                    }
                    blk[byte_i] |= mask;
                    if (blkdev_spi2_write_blocks(fs->dev, fs->sb.bitmap_start_lba + b_off, 1u, blk) != 0) {
                        return RAWFS_C3_INVALID_BLK;
                    }
                    return cand_lba;
                }
            }
        }
    }
    elib_set_errno(ELIB_ENOSPC);
    return RAWFS_C3_INVALID_BLK;
}

static int free_data_block(rawfs_c3_t *fs, uint32_t lba) {
    if (lba == RAWFS_C3_INVALID_BLK || lba < fs->sb.data_start_lba || lba >= fs->sb.total_blocks) {
        return 0;
    }
    return bitmap_set_bit(fs, lba, false);
}

/* --- Direct + 1-level Indirect block mapping --- */

static uint32_t get_file_block_lba(rawfs_c3_t *fs, const rawfs_c3_inode_t *ino,
                                   uint32_t file_blk_idx, bool create_if_missing,
                                   rawfs_c3_inode_t *ino_mut) {
    if (file_blk_idx < RAWFS_C3_DIRECT_BLOCKS) {
        uint32_t lba = ino->blocks[file_blk_idx];
        if (lba == RAWFS_C3_INVALID_BLK && create_if_missing && ino_mut) {
            lba = alloc_data_block(fs);
            if (lba == RAWFS_C3_INVALID_BLK) {
                return RAWFS_C3_INVALID_BLK;
            }
            elib_memset(fs->sec_buf, 0, sizeof(fs->sec_buf));
            if (blkdev_spi2_write_blocks(fs->dev, lba, 1u, fs->sec_buf) != 0) {
                return RAWFS_C3_INVALID_BLK;
            }
            ino_mut->blocks[file_blk_idx] = lba;
        }
        return lba;
    }

    uint32_t ind_slot = file_blk_idx - RAWFS_C3_DIRECT_BLOCKS;
    if (ind_slot >= RAWFS_C3_INDIRECT_PTRS) {
        elib_set_errno(ELIB_ENOSPC);
        return RAWFS_C3_INVALID_BLK;
    }

    uint32_t ind_lba = ino->indirect_block;
    if (ind_lba == RAWFS_C3_INVALID_BLK) {
        if (!create_if_missing || !ino_mut) {
            return RAWFS_C3_INVALID_BLK;
        }
        ind_lba = alloc_data_block(fs);
        if (ind_lba == RAWFS_C3_INVALID_BLK) {
            return RAWFS_C3_INVALID_BLK;
        }
        elib_memset(fs->ind_buf, 0xFF, sizeof(fs->ind_buf));
        if (blkdev_spi2_write_blocks(fs->dev, ind_lba, 1u, fs->ind_buf) != 0) {
            return RAWFS_C3_INVALID_BLK;
        }
        ino_mut->indirect_block = ind_lba;
    }

    if (blkdev_spi2_read_blocks(fs->dev, ind_lba, 1u, fs->ind_buf) != 0) {
        return RAWFS_C3_INVALID_BLK;
    }

    uint32_t *ptrs = (uint32_t *)fs->ind_buf;
    uint32_t data_lba = ptrs[ind_slot];
    if (data_lba == RAWFS_C3_INVALID_BLK && create_if_missing) {
        uint8_t saved_ind[BLKDEV_SPI2_BLOCK_SIZE];
        elib_memcpy(saved_ind, fs->ind_buf, sizeof(saved_ind));
        uint32_t *saved_ptrs = (uint32_t *)saved_ind;

        data_lba = alloc_data_block(fs);
        if (data_lba == RAWFS_C3_INVALID_BLK) {
            return RAWFS_C3_INVALID_BLK;
        }
        elib_memset(fs->sec_buf, 0, sizeof(fs->sec_buf));
        if (blkdev_spi2_write_blocks(fs->dev, data_lba, 1u, fs->sec_buf) != 0) {
            return RAWFS_C3_INVALID_BLK;
        }
        saved_ptrs[ind_slot] = data_lba;
        if (blkdev_spi2_write_blocks(fs->dev, ind_lba, 1u, saved_ind) != 0) {
            return RAWFS_C3_INVALID_BLK;
        }
    }
    return data_lba;
}

static int free_inode_blocks(rawfs_c3_t *fs, rawfs_c3_inode_t *ino) {
    for (uint32_t i = 0u; i < RAWFS_C3_DIRECT_BLOCKS; i++) {
        if (ino->blocks[i] != RAWFS_C3_INVALID_BLK) {
            if (free_data_block(fs, ino->blocks[i]) != 0) {
                return -1;
            }
            ino->blocks[i] = RAWFS_C3_INVALID_BLK;
        }
    }

    if (ino->indirect_block != RAWFS_C3_INVALID_BLK) {
        uint8_t ind_copy[BLKDEV_SPI2_BLOCK_SIZE];
        if (blkdev_spi2_read_blocks(fs->dev, ino->indirect_block, 1u, ind_copy) != 0) {
            return -1;
        }
        const uint32_t *ptrs = (const uint32_t *)ind_copy;
        for (uint32_t j = 0u; j < RAWFS_C3_INDIRECT_PTRS; j++) {
            if (ptrs[j] != RAWFS_C3_INVALID_BLK) {
                if (free_data_block(fs, ptrs[j]) != 0) {
                    return -1;
                }
            }
        }
        if (free_data_block(fs, ino->indirect_block) != 0) {
            return -1;
        }
        ino->indirect_block = RAWFS_C3_INVALID_BLK;
    }

    ino->size = 0u;
    return 0;
}

/* --- Hierarchical path lookup --- */

static int find_child_in_dir(rawfs_c3_t *fs, uint32_t parent_idx, const char *comp, uint32_t *out_idx) {
    rawfs_c3_inode_t ino;
    for (uint32_t i = 0u; i < fs->sb.max_inodes; i++) {
        if (read_inode(fs, i, &ino) != 0) {
            return -1;
        }
        if (ino.type != RAWFS_C3_TYPE_FREE &&
            ino.parent_idx == parent_idx &&
            elib_strcmp(ino.name, comp) == 0) {
            if (out_idx) {
                *out_idx = i;
            }
            return 0;
        }
    }
    elib_set_errno(ELIB_ENOENT);
    return -1;
}

static int find_free_inode(rawfs_c3_t *fs, uint32_t *out_idx) {
    rawfs_c3_inode_t ino;
    for (uint32_t i = 0u; i < fs->sb.max_inodes; i++) {
        if (read_inode(fs, i, &ino) != 0) {
            return -1;
        }
        if (ino.type == RAWFS_C3_TYPE_FREE) {
            if (out_idx) {
                *out_idx = i;
            }
            return 0;
        }
    }
    elib_set_errno(ELIB_ENOSPC);
    return -1;
}

/*
 * Resolves `path` into:
 * - `*out_inode_idx`: resolved inode index (or RAWFS_C3_ROOT_INODE for "/")
 * - `*out_parent_idx`: parent dir inode index of final component
 * - `*out_base_name`: copy of final component name (empty if path is "/")
 * - `*out_found`: true if final component exists
 */
static int resolve_path(rawfs_c3_t *fs, const char *path,
                        uint32_t *out_inode_idx, uint32_t *out_parent_idx,
                        char *out_base_name, bool *out_found) {
    const char *p = path;
    uint32_t cur_dir = RAWFS_C3_ROOT_INODE;
    char seg[RAWFS_C3_NAME_MAX];
    char last_seg[RAWFS_C3_NAME_MAX];
    bool last_exists = false;
    uint32_t last_inode = RAWFS_C3_ROOT_INODE;
    uint32_t last_parent = RAWFS_C3_ROOT_INODE;

    if (!p || p[0] == '\0') {
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }

    last_seg[0] = '\0';

    while (*p != '\0') {
        while (*p == '/') {
            p++;
        }
        if (*p == '\0') {
            break;
        }

        size_t slen = 0u;
        while (p[slen] != '\0' && p[slen] != '/') {
            if (slen + 1u >= RAWFS_C3_NAME_MAX) {
                elib_set_errno(ELIB_EINVAL);
                return -1;
            }
            seg[slen] = p[slen];
            slen++;
        }
        seg[slen] = '\0';
        p += slen;

        if (elib_strcmp(seg, ".") == 0) {
            last_exists = true;
            last_inode  = cur_dir;
            last_parent = cur_dir;
            last_seg[0] = '\0';
            continue;
        }
        if (elib_strcmp(seg, "..") == 0) {
            if (cur_dir != RAWFS_C3_ROOT_INODE) {
                rawfs_c3_inode_t d_ino;
                if (read_inode(fs, cur_dir, &d_ino) != 0) {
                    return -1;
                }
                cur_dir = d_ino.parent_idx;
            }
            last_exists = true;
            last_inode  = cur_dir;
            last_parent = cur_dir;
            last_seg[0] = '\0';
            continue;
        }

        uint32_t found_idx = 0u;
        bool exists = (find_child_in_dir(fs, cur_dir, seg, &found_idx) == 0);
        elib_strcpy(last_seg, seg);
        last_parent = cur_dir;
        last_exists = exists;
        last_inode  = exists ? found_idx : 0u;

        /* Advance cur_dir if more path segments follow */
        const char *look = p;
        while (*look == '/') {
            look++;
        }
        if (*look != '\0') {
            rawfs_c3_inode_t child_ino;
            if (!exists) {
                elib_set_errno(ELIB_ENOENT);
                return -1;
            }
            if (read_inode(fs, found_idx, &child_ino) != 0) {
                return -1;
            }
            if (child_ino.type != RAWFS_C3_TYPE_DIR) {
                elib_set_errno(ELIB_ENOTDIR);
                return -1;
            }
            cur_dir = found_idx;
        }
    }

    if (out_inode_idx) {
        *out_inode_idx = last_inode;
    }
    if (out_parent_idx) {
        *out_parent_idx = last_parent;
    }
    if (out_base_name) {
        elib_strcpy(out_base_name, last_seg);
    }
    if (out_found) {
        *out_found = last_exists;
    }
    return 0;
}

/* --- Format & Mount --- */

int rawfs_c3_format(blkdev_spi2_t *dev, uint32_t max_inodes) {
    rawfs_c3_superblock_t sb;
    uint8_t zero_blk[BLKDEV_SPI2_BLOCK_SIZE];

    if (!dev || !dev->initialized) {
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }
    if (max_inodes == 0u) {
        max_inodes = RAWFS_C3_MAX_INODES;
    }

    uint32_t ino_blks = calc_inode_blocks(max_inodes);
    uint32_t bm_blks  = calc_bitmap_blocks(dev->cfg.block_count);
    uint32_t meta_end = 1u + bm_blks + ino_blks;

    if (dev->cfg.block_count <= meta_end + 1u) {
        elib_set_errno(ELIB_ENOSPC);
        return -1;
    }

    elib_memset(&sb, 0, sizeof(sb));
    sb.magic            = RAWFS_C3_MAGIC;
    sb.version          = RAWFS_C3_VERSION;
    sb.total_blocks     = dev->cfg.block_count;
    sb.bitmap_start_lba = 1u;
    sb.bitmap_blocks    = bm_blks;
    sb.inode_start_lba  = 1u + bm_blks;
    sb.inode_blocks     = ino_blks;
    sb.data_start_lba   = meta_end;
    sb.max_inodes       = max_inodes;

    elib_memset(zero_blk, 0, sizeof(zero_blk));
    for (uint32_t lba = 1u; lba < sb.data_start_lba; lba++) {
        if (blkdev_spi2_write_blocks(dev, lba, 1u, zero_blk) != 0) {
            return -1;
        }
    }

    for (uint32_t lba = 0u; lba < sb.data_start_lba; lba++) {
        uint32_t blk_off = lba / (uint32_t)BITS_PER_BLK;
        uint32_t in_blk  = lba % (uint32_t)BITS_PER_BLK;
        uint8_t  blk[BLKDEV_SPI2_BLOCK_SIZE];

        if (blkdev_spi2_read_blocks(dev, sb.bitmap_start_lba + blk_off, 1u, blk) != 0) {
            return -1;
        }
        blk[in_blk / 8u] |= (uint8_t)(1u << (in_blk % 8u));
        if (blkdev_spi2_write_blocks(dev, sb.bitmap_start_lba + blk_off, 1u, blk) != 0) {
            return -1;
        }
    }

    if (write_sb_raw(dev, &sb) != 0) {
        return -1;
    }
    return blkdev_spi2_sync(dev);
}

int rawfs_c3_mount(rawfs_c3_t *fs, blkdev_spi2_t *dev) {
    if (!fs || !dev || !dev->initialized) {
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }
    elib_memset(fs, 0, sizeof(*fs));
    fs->dev = dev;

    if (read_sb_raw(dev, &fs->sb) != 0) {
        return -1;
    }
    if (fs->sb.magic != RAWFS_C3_MAGIC || fs->sb.version != RAWFS_C3_VERSION) {
        elib_set_errno(ELIB_EIO);
        return -1;
    }
    if (fs->sb.total_blocks > dev->cfg.block_count || fs->sb.max_inodes == 0u) {
        elib_set_errno(ELIB_EIO);
        return -1;
    }

    fs->mounted = true;
    return 0;
}

int rawfs_c3_unmount(rawfs_c3_t *fs) {
    if (!fs || !fs->mounted) {
        elib_set_errno(ELIB_EBADF);
        return -1;
    }
    int rc = blkdev_spi2_sync(fs->dev);
    fs->mounted = false;
    return rc;
}

/* --- File descriptor ops for elib_fd_alloc --- */

static elib_ssize_t rawfs_fd_read(void *ctx, void *buf, size_t count) {
    rawfs_c3_file_t *f = (rawfs_c3_file_t *)ctx;
    rawfs_c3_inode_t ino;
    uint8_t *out = (uint8_t *)buf;
    size_t total = 0u;

    if (!f || !f->in_use || !f->fs || !f->fs->mounted || !buf) {
        elib_set_errno(ELIB_EBADF);
        return -1;
    }
    if ((f->open_flags & ELIB_O_WRONLY) != 0u && (f->open_flags & ELIB_O_RDWR) == 0u) {
        elib_set_errno(ELIB_EACCES);
        return -1;
    }
    if (read_inode(f->fs, f->inode_idx, &ino) != 0 || ino.type != RAWFS_C3_TYPE_FILE) {
        elib_set_errno(ELIB_EBADF);
        return -1;
    }
    if (f->offset >= ino.size) {
        return 0;
    }

    uint32_t avail = ino.size - f->offset;
    size_t want = (count < (size_t)avail) ? count : (size_t)avail;

    while (total < want) {
        uint32_t b_idx = f->offset / BLKDEV_SPI2_BLOCK_SIZE;
        uint32_t b_off = f->offset % BLKDEV_SPI2_BLOCK_SIZE;
        uint32_t space = BLKDEV_SPI2_BLOCK_SIZE - b_off;
        size_t chunk = ((want - total) < (size_t)space) ? (want - total) : (size_t)space;

        uint32_t lba = get_file_block_lba(f->fs, &ino, b_idx, false, 0);
        if (lba == RAWFS_C3_INVALID_BLK) {
            break;
        }
        if (blkdev_spi2_read_blocks(f->fs->dev, lba, 1u, f->fs->sec_buf) != 0) {
            return (total > 0u) ? (elib_ssize_t)total : -1;
        }
        elib_memcpy(out + total, f->fs->sec_buf + b_off, chunk);
        total += chunk;
        f->offset += (uint32_t)chunk;
    }

    return (elib_ssize_t)total;
}

static elib_ssize_t rawfs_fd_write(void *ctx, const void *buf, size_t count) {
    rawfs_c3_file_t *f = (rawfs_c3_file_t *)ctx;
    rawfs_c3_inode_t ino;
    const uint8_t *in = (const uint8_t *)buf;
    size_t total = 0u;

    if (!f || !f->in_use || !f->fs || !f->fs->mounted || !buf) {
        elib_set_errno(ELIB_EBADF);
        return -1;
    }
    if ((f->open_flags & (ELIB_O_WRONLY | ELIB_O_RDWR)) == 0u) {
        elib_set_errno(ELIB_EACCES);
        return -1;
    }
    if (read_inode(f->fs, f->inode_idx, &ino) != 0 || ino.type != RAWFS_C3_TYPE_FILE) {
        elib_set_errno(ELIB_EBADF);
        return -1;
    }
    if ((f->open_flags & ELIB_O_APPEND) != 0u) {
        f->offset = ino.size;
    }
    if (count == 0u) {
        return 0;
    }
    if (f->offset >= RAWFS_C3_MAX_FILE_BYTES) {
        elib_set_errno(ELIB_ENOSPC);
        return -1;
    }

    size_t max_writeable = (size_t)(RAWFS_C3_MAX_FILE_BYTES - f->offset);
    size_t want = (count < max_writeable) ? count : max_writeable;

    while (total < want) {
        uint32_t b_idx = f->offset / BLKDEV_SPI2_BLOCK_SIZE;
        uint32_t b_off = f->offset % BLKDEV_SPI2_BLOCK_SIZE;
        uint32_t space = BLKDEV_SPI2_BLOCK_SIZE - b_off;
        size_t chunk = ((want - total) < (size_t)space) ? (want - total) : (size_t)space;

        uint32_t lba = get_file_block_lba(f->fs, &ino, b_idx, true, &ino);
        if (lba == RAWFS_C3_INVALID_BLK) {
            (void)write_inode(f->fs, f->inode_idx, &ino);
            return (total > 0u) ? (elib_ssize_t)total : -1;
        }

        if (b_off == 0u && chunk == BLKDEV_SPI2_BLOCK_SIZE) {
            elib_memcpy(f->fs->sec_buf, in + total, BLKDEV_SPI2_BLOCK_SIZE);
        } else {
            if (blkdev_spi2_read_blocks(f->fs->dev, lba, 1u, f->fs->sec_buf) != 0) {
                return (total > 0u) ? (elib_ssize_t)total : -1;
            }
            elib_memcpy(f->fs->sec_buf + b_off, in + total, chunk);
        }

        if (blkdev_spi2_write_blocks(f->fs->dev, lba, 1u, f->fs->sec_buf) != 0) {
            return (total > 0u) ? (elib_ssize_t)total : -1;
        }

        total += chunk;
        f->offset += (uint32_t)chunk;
        if (f->offset > ino.size) {
            ino.size = f->offset;
        }
    }

    if (write_inode(f->fs, f->inode_idx, &ino) != 0) {
        return -1;
    }
    return (elib_ssize_t)total;
}

static elib_off_t rawfs_fd_lseek(void *ctx, elib_off_t offset, int whence) {
    rawfs_c3_file_t *f = (rawfs_c3_file_t *)ctx;
    rawfs_c3_inode_t ino;
    int64_t base;
    int64_t target;

    if (!f || !f->in_use || !f->fs || !f->fs->mounted) {
        elib_set_errno(ELIB_EBADF);
        return -1;
    }
    if (read_inode(f->fs, f->inode_idx, &ino) != 0 || ino.type != RAWFS_C3_TYPE_FILE) {
        elib_set_errno(ELIB_EBADF);
        return -1;
    }

    if (whence == ELIB_SEEK_SET) {
        base = 0;
    } else if (whence == ELIB_SEEK_CUR) {
        base = (int64_t)f->offset;
    } else if (whence == ELIB_SEEK_END) {
        base = (int64_t)ino.size;
    } else {
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }

    target = base + (int64_t)offset;
    if (target < 0 || target > (int64_t)RAWFS_C3_MAX_FILE_BYTES) {
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }

    f->offset = (uint32_t)target;
    return (elib_off_t)target;
}

static int rawfs_fd_close(void *ctx) {
    rawfs_c3_file_t *f = (rawfs_c3_file_t *)ctx;
    if (!f || !f->in_use) {
        return 0;
    }
    int rc = (f->fs && f->fs->mounted) ? blkdev_spi2_sync(f->fs->dev) : 0;
    f->in_use = false;
    return rc;
}

static int rawfs_fd_flush(void *ctx) {
    rawfs_c3_file_t *f = (rawfs_c3_file_t *)ctx;
    if (!f || !f->in_use || !f->fs || !f->fs->mounted) {
        elib_set_errno(ELIB_EBADF);
        return -1;
    }
    return blkdev_spi2_sync(f->fs->dev);
}

static const elib_file_ops_t g_rawfs_file_ops = {
    .read  = rawfs_fd_read,
    .write = rawfs_fd_write,
    .lseek = rawfs_fd_lseek,
    .close = rawfs_fd_close,
    .flush = rawfs_fd_flush
};

/* --- Public directory & file API --- */

int rawfs_c3_mkdir(rawfs_c3_t *fs, const char *path) {
    uint32_t resolved = 0u;
    uint32_t parent_idx = RAWFS_C3_ROOT_INODE;
    char base_name[RAWFS_C3_NAME_MAX];
    bool found = false;
    uint32_t new_idx = 0u;
    rawfs_c3_inode_t ino;

    if (!fs || !fs->mounted || !path) {
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }
    if (resolve_path(fs, path, &resolved, &parent_idx, base_name, &found) != 0) {
        return -1;
    }
    if (base_name[0] == '\0') {
        elib_set_errno(ELIB_EEXIST);
        return -1;
    }
    if (found) {
        elib_set_errno(ELIB_EEXIST);
        return -1;
    }
    if (find_free_inode(fs, &new_idx) != 0) {
        return -1;
    }

    elib_memset(&ino, 0, sizeof(ino));
    ino.type = RAWFS_C3_TYPE_DIR;
    ino.parent_idx = parent_idx;
    ino.indirect_block = RAWFS_C3_INVALID_BLK;
    for (uint32_t i = 0u; i < RAWFS_C3_DIRECT_BLOCKS; i++) {
        ino.blocks[i] = RAWFS_C3_INVALID_BLK;
    }
    elib_strcpy(ino.name, base_name);

    if (write_inode(fs, new_idx, &ino) != 0) {
        return -1;
    }
    return blkdev_spi2_sync(fs->dev);
}

int rawfs_c3_open(rawfs_c3_t *fs, rawfs_c3_file_t *handle, const char *path, uint32_t flags) {
    uint32_t resolved = 0u;
    uint32_t parent_idx = RAWFS_C3_ROOT_INODE;
    char base_name[RAWFS_C3_NAME_MAX];
    bool found = false;
    uint32_t idx = 0u;
    rawfs_c3_inode_t ino;

    if (!fs || !fs->mounted || !handle || !path) {
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }
    if (resolve_path(fs, path, &resolved, &parent_idx, base_name, &found) != 0) {
        return -1;
    }
    if (base_name[0] == '\0') {
        elib_set_errno(ELIB_EISDIR);
        return -1;
    }

    if (found) {
        idx = resolved;
        if (read_inode(fs, idx, &ino) != 0) {
            return -1;
        }
        if (ino.type == RAWFS_C3_TYPE_DIR) {
            elib_set_errno(ELIB_EISDIR);
            return -1;
        }
        if ((flags & ELIB_O_TRUNC) != 0u) {
            if (free_inode_blocks(fs, &ino) != 0) {
                return -1;
            }
            if (write_inode(fs, idx, &ino) != 0) {
                return -1;
            }
        }
    } else {
        if ((flags & ELIB_O_CREAT) == 0u) {
            elib_set_errno(ELIB_ENOENT);
            return -1;
        }
        if (find_free_inode(fs, &idx) != 0) {
            return -1;
        }
        elib_memset(&ino, 0, sizeof(ino));
        ino.type = RAWFS_C3_TYPE_FILE;
        ino.parent_idx = parent_idx;
        ino.indirect_block = RAWFS_C3_INVALID_BLK;
        for (uint32_t i = 0u; i < RAWFS_C3_DIRECT_BLOCKS; i++) {
            ino.blocks[i] = RAWFS_C3_INVALID_BLK;
        }
        elib_strcpy(ino.name, base_name);
        if (write_inode(fs, idx, &ino) != 0) {
            return -1;
        }
    }

    elib_memset(handle, 0, sizeof(*handle));
    handle->fs         = fs;
    handle->inode_idx  = idx;
    handle->open_flags = flags;
    handle->offset     = ((flags & ELIB_O_APPEND) != 0u) ? ino.size : 0u;
    handle->in_use     = true;

    int fd = elib_fd_alloc(&g_rawfs_file_ops, handle, flags);
    if (fd < 0) {
        handle->in_use = false;
        return -1;
    }
    return fd;
}

int rawfs_c3_unlink(rawfs_c3_t *fs, const char *path) {
    uint32_t idx = 0u;
    uint32_t parent_idx = RAWFS_C3_ROOT_INODE;
    char base_name[RAWFS_C3_NAME_MAX];
    bool found = false;
    rawfs_c3_inode_t ino;

    if (!fs || !fs->mounted || !path) {
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }
    if (resolve_path(fs, path, &idx, &parent_idx, base_name, &found) != 0) {
        return -1;
    }
    if (!found || base_name[0] == '\0') {
        elib_set_errno(ELIB_ENOENT);
        return -1;
    }
    if (read_inode(fs, idx, &ino) != 0) {
        return -1;
    }
    if (ino.type == RAWFS_C3_TYPE_DIR) {
        elib_set_errno(ELIB_EISDIR);
        return -1;
    }
    if (free_inode_blocks(fs, &ino) != 0) {
        return -1;
    }

    elib_memset(&ino, 0, sizeof(ino));
    if (write_inode(fs, idx, &ino) != 0) {
        return -1;
    }
    return blkdev_spi2_sync(fs->dev);
}

int rawfs_c3_rmdir(rawfs_c3_t *fs, const char *path) {
    uint32_t idx = 0u;
    uint32_t parent_idx = RAWFS_C3_ROOT_INODE;
    char base_name[RAWFS_C3_NAME_MAX];
    bool found = false;
    rawfs_c3_inode_t ino;
    rawfs_c3_inode_t scan;

    if (!fs || !fs->mounted || !path) {
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }
    if (resolve_path(fs, path, &idx, &parent_idx, base_name, &found) != 0) {
        return -1;
    }
    if (!found || base_name[0] == '\0') {
        elib_set_errno(ELIB_ENOENT);
        return -1;
    }
    if (read_inode(fs, idx, &ino) != 0) {
        return -1;
    }
    if (ino.type != RAWFS_C3_TYPE_DIR) {
        elib_set_errno(ELIB_ENOTDIR);
        return -1;
    }

    /* Ensure directory is empty */
    for (uint32_t i = 0u; i < fs->sb.max_inodes; i++) {
        if (read_inode(fs, i, &scan) != 0) {
            return -1;
        }
        if (scan.type != RAWFS_C3_TYPE_FREE && scan.parent_idx == idx) {
            elib_set_errno(ELIB_EEXIST);
            return -1;
        }
    }

    elib_memset(&ino, 0, sizeof(ino));
    if (write_inode(fs, idx, &ino) != 0) {
        return -1;
    }
    return blkdev_spi2_sync(fs->dev);
}

int rawfs_c3_ls(rawfs_c3_t *fs, const char *dir_path, rawfs_c3_dir_entry_t *entries,
                size_t max_entries, size_t *out_count) {
    uint32_t target_dir = RAWFS_C3_ROOT_INODE;
    uint32_t parent_idx = RAWFS_C3_ROOT_INODE;
    char base_name[RAWFS_C3_NAME_MAX];
    bool found = false;
    rawfs_c3_inode_t ino;
    size_t count = 0u;

    if (!fs || !fs->mounted) {
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }

    if (dir_path && dir_path[0] != '\0') {
        if (resolve_path(fs, dir_path, &target_dir, &parent_idx, base_name, &found) != 0) {
            return -1;
        }
        if (base_name[0] != '\0') {
            if (!found) {
                elib_set_errno(ELIB_ENOENT);
                return -1;
            }
            if (read_inode(fs, target_dir, &ino) != 0) {
                return -1;
            }
            if (ino.type != RAWFS_C3_TYPE_DIR) {
                elib_set_errno(ELIB_ENOTDIR);
                return -1;
            }
        }
    }

    for (uint32_t i = 0u; i < fs->sb.max_inodes; i++) {
        if (read_inode(fs, i, &ino) != 0) {
            return -1;
        }
        if (ino.type != RAWFS_C3_TYPE_FREE && ino.parent_idx == target_dir) {
            if (entries && count < max_entries) {
                entries[count].inode_idx = i;
                entries[count].type      = ino.type;
                entries[count].size      = ino.size;
                elib_strcpy(entries[count].name, ino.name);
            }
            count++;
        }
    }

    if (out_count) {
        *out_count = count;
    }
    return 0;
}
