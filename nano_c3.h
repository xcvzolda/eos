#ifndef NANO_C3_H
#define NANO_C3_H

#include "elib.h"
#include "rawfs_c3.h"

#define NANO_C3_BUF_MAX 3072u

int nano_c3_edit_file(rawfs_c3_t *fs, const char *path);

#endif /* NANO_C3_H */
