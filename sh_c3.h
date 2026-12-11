#ifndef SH_C3_H
#define SH_C3_H

#include "elib.h"
#include "rawfs_c3.h"
#include "netstack_c3.h"

#define SH_C3_LINE_MAX    192u
#define SH_C3_MAX_ARGS    16u
#define SH_C3_PATH_MAX    128u
#define SH_C3_HISTORY_MAX 8u

typedef struct sh_c3_state {
    rawfs_c3_t *fs;
    char        cwd[SH_C3_PATH_MAX];
    char        line[SH_C3_LINE_MAX];
    size_t      line_len;
    char        history[SH_C3_HISTORY_MAX][SH_C3_LINE_MAX];
    size_t      history_count;
    int         history_pos;
    char       *argv[SH_C3_MAX_ARGS];
    int         argc;
} sh_c3_state_t;

void sh_c3_init(sh_c3_state_t *sh, rawfs_c3_t *fs);
int  sh_c3_exec_line(sh_c3_state_t *sh, const char *cmdline);
void sh_c3_run(sh_c3_state_t *sh);

#endif /* SH_C3_H */
