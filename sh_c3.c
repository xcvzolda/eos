#include "sh_c3.h"
#include "nano_c3.h"

static void build_abs_path(const sh_c3_state_t *sh, const char *rel_or_abs,
                           char *out, size_t out_size) {
    if (!out || out_size == 0u) {
        return;
    }
    out[0] = '\0';
    if (!rel_or_abs || rel_or_abs[0] == '\0') {
        elib_strncpy(out, sh->cwd, out_size - 1u);
        out[out_size - 1u] = '\0';
        return;
    }
    if (rel_or_abs[0] == '/') {
        elib_strncpy(out, rel_or_abs, out_size - 1u);
        out[out_size - 1u] = '\0';
        return;
    }
    size_t cwd_len = elib_strlen(sh->cwd);
    size_t pos = 0u;
    for (size_t i = 0u; i < cwd_len && pos + 1u < out_size; i++) {
        out[pos++] = sh->cwd[i];
    }
    if (pos == 0u || out[pos - 1u] != '/') {
        if (pos + 1u < out_size) {
            out[pos++] = '/';
        }
    }
    for (size_t i = 0u; rel_or_abs[i] != '\0' && pos + 1u < out_size; i++) {
        out[pos++] = rel_or_abs[i];
    }
    out[pos] = '\0';
}

static void canonicalize_cwd(char *path, size_t path_size) {
    char stack[8][RAWFS_C3_NAME_MAX];
    size_t depth = 0u;
    size_t i = 0u;

    while (path[i] != '\0') {
        while (path[i] == '/') {
            i++;
        }
        if (path[i] == '\0') {
            break;
        }
        char seg[RAWFS_C3_NAME_MAX];
        size_t slen = 0u;
        while (path[i] != '\0' && path[i] != '/') {
            if (slen + 1u < sizeof(seg)) {
                seg[slen] = path[i];
            }
            slen++;
            i++;
        }
        seg[(slen < sizeof(seg)) ? slen : (sizeof(seg) - 1u)] = '\0';
        if (elib_strcmp(seg, ".") == 0) {
            continue;
        }
        if (elib_strcmp(seg, "..") == 0) {
            if (depth > 0u) {
                depth--;
            }
            continue;
        }
        if (depth < 8u) {
            elib_strncpy(stack[depth], seg, RAWFS_C3_NAME_MAX - 1u);
            stack[depth][RAWFS_C3_NAME_MAX - 1u] = '\0';
            depth++;
        }
    }

    if (depth == 0u) {
        if (path_size > 1u) {
            path[0] = '/';
            path[1] = '\0';
        }
        return;
    }

    size_t pos = 0u;
    for (size_t d = 0u; d < depth; d++) {
        if (pos + 1u >= path_size) {
            break;
        }
        path[pos++] = '/';
        for (size_t k = 0u; stack[d][k] != '\0' && pos + 1u < path_size; k++) {
            path[pos++] = stack[d][k];
        }
    }
    path[pos] = '\0';
}

static int tokenize_line(sh_c3_state_t *sh, char *buf) {
    int argc = 0;
    size_t i = 0u;

    sh->argc = 0;
    while (buf[i] != '\0') {
        while (buf[i] == ' ' || buf[i] == '\t') {
            i++;
        }
        if (buf[i] == '\0') {
            break;
        }
        if (argc >= (int)SH_C3_MAX_ARGS - 1) {
            break;
        }
        if (buf[i] == '"') {
            i++;
            sh->argv[argc++] = &buf[i];
            while (buf[i] != '\0' && buf[i] != '"') {
                i++;
            }
            if (buf[i] == '"') {
                buf[i] = '\0';
                i++;
            }
        } else {
            sh->argv[argc++] = &buf[i];
            while (buf[i] != '\0' && buf[i] != ' ' && buf[i] != '\t') {
                i++;
            }
            if (buf[i] != '\0') {
                buf[i] = '\0';
                i++;
            }
        }
    }
    sh->argv[argc] = 0;
    sh->argc = argc;
    return argc;
}

static void history_push(sh_c3_state_t *sh, const char *cmdline) {
    if (!cmdline || cmdline[0] == '\0') {
        return;
    }
    if (sh->history_count > 0u &&
        elib_strcmp(sh->history[sh->history_count - 1u], cmdline) == 0) {
        return;
    }
    if (sh->history_count < SH_C3_HISTORY_MAX) {
        elib_strncpy(sh->history[sh->history_count], cmdline, SH_C3_LINE_MAX - 1u);
        sh->history[sh->history_count][SH_C3_LINE_MAX - 1u] = '\0';
        sh->history_count++;
    } else {
        for (size_t i = 1u; i < SH_C3_HISTORY_MAX; i++) {
            elib_strcpy(sh->history[i - 1u], sh->history[i]);
        }
        elib_strncpy(sh->history[SH_C3_HISTORY_MAX - 1u], cmdline, SH_C3_LINE_MAX - 1u);
        sh->history[SH_C3_HISTORY_MAX - 1u][SH_C3_LINE_MAX - 1u] = '\0';
    }
}

static int cmd_ls(sh_c3_state_t *sh) {
    char target[SH_C3_PATH_MAX];
    rawfs_c3_dir_entry_t ents[24];
    size_t count = 0u;

    build_abs_path(sh, (sh->argc > 1) ? sh->argv[1] : sh->cwd, target, sizeof(target));
    if (rawfs_c3_ls(sh->fs, target, ents, 24u, &count) != 0) {
        elib_printf("ls: %s: errno=%d\n", target, elib_errno());
        return -1;
    }
    size_t shown = (count < 24u) ? count : 24u;
    for (size_t i = 0u; i < shown; i++) {
        const char *kind = (ents[i].type == RAWFS_C3_TYPE_DIR) ? "DIR " : "FILE";
        elib_printf("%s  %6u B  %s\n", kind, (unsigned)ents[i].size, ents[i].name);
    }
    return 0;
}

static int cmd_cat(sh_c3_state_t *sh) {
    char target[SH_C3_PATH_MAX];
    rawfs_c3_file_t f;
    char buf[128];

    if (sh->argc < 2) {
        elib_puts("usage: cat <path>\n");
        return -1;
    }
    build_abs_path(sh, sh->argv[1], target, sizeof(target));
    int fd = rawfs_c3_open(sh->fs, &f, target, ELIB_O_RDONLY);
    if (fd < 0) {
        elib_printf("cat: %s: errno=%d\n", target, elib_errno());
        return -1;
    }
    for (;;) {
        elib_ssize_t n = elib_read(fd, buf, sizeof(buf) - 1u);
        if (n <= 0) {
            break;
        }
        buf[n] = '\0';
        elib_puts(buf);
    }
    elib_putc('\n');
    (void)elib_close(fd);
    return 0;
}

static int cmd_write(sh_c3_state_t *sh) {
    int arg_i = 1;
    uint32_t flags = ELIB_O_CREAT | ELIB_O_WRONLY | ELIB_O_TRUNC;
    char target[SH_C3_PATH_MAX];
    rawfs_c3_file_t f;

    if (sh->argc > 1 && elib_strcmp(sh->argv[1], "-a") == 0) {
        flags = ELIB_O_CREAT | ELIB_O_WRONLY | ELIB_O_APPEND;
        arg_i++;
    }
    if (sh->argc <= arg_i + 1) {
        elib_puts("usage: write [-a] <path> <text...>\n");
        return -1;
    }
    build_abs_path(sh, sh->argv[arg_i], target, sizeof(target));
    int fd = rawfs_c3_open(sh->fs, &f, target, flags);
    if (fd < 0) {
        elib_printf("write: %s: errno=%d\n", target, elib_errno());
        return -1;
    }
    for (int i = arg_i + 1; i < sh->argc; i++) {
        if (i > arg_i + 1) {
            (void)elib_write(fd, " ", 1u);
        }
        (void)elib_write(fd, sh->argv[i], elib_strlen(sh->argv[i]));
    }
    (void)elib_write(fd, "\n", 1u);
    (void)elib_close(fd);
    return 0;
}

static int cmd_hexdump(sh_c3_state_t *sh) {
    char target[SH_C3_PATH_MAX];
    rawfs_c3_file_t f;
    uint8_t row[16];
    uint32_t offset = 0u;

    if (sh->argc < 2) {
        elib_puts("usage: hexdump <path>\n");
        return -1;
    }
    build_abs_path(sh, sh->argv[1], target, sizeof(target));
    int fd = rawfs_c3_open(sh->fs, &f, target, ELIB_O_RDONLY);
    if (fd < 0) {
        elib_printf("hexdump: %s: errno=%d\n", target, elib_errno());
        return -1;
    }
    for (;;) {
        elib_ssize_t n = elib_read(fd, row, sizeof(row));
        if (n <= 0) {
            break;
        }
        elib_printf("%08x: ", (unsigned)offset);
        for (int i = 0; i < 16; i++) {
            if (i < n) {
                elib_printf("%02x ", (unsigned)row[i]);
            } else {
                elib_puts("   ");
            }
        }
        elib_puts(" |");
        for (int i = 0; i < n; i++) {
            char c = (row[i] >= 0x20u && row[i] < 0x7Fu) ? (char)row[i] : '.';
            elib_putc(c);
        }
        elib_puts("|\n");
        offset += (uint32_t)n;
    }
    (void)elib_close(fd);
    return 0;
}

static int cmd_wifi(sh_c3_state_t *sh) {
    if (sh->argc < 2 || elib_strcmp(sh->argv[1], "status") == 0) {
        netstack_print_status();
        return 0;
    }
    if (elib_strcmp(sh->argv[1], "connect") == 0) {
        if (sh->argc < 3) {
            elib_puts("usage: wifi connect <ssid> [password] [channel]\n");
            return -1;
        }
        const char *psk = (sh->argc >= 4) ? sh->argv[3] : "";
        uint8_t ch = (sh->argc >= 5) ? (uint8_t)(sh->argv[4][0] - '0') : 1u;
        if (netstack_wifi_connect(sh->argv[2], psk, ch) == 0) {
            elib_printf("wifi: connected to %s\n", sh->argv[2]);
            return 0;
        }
        elib_printf("wifi: connect failed (errno=%d)\n", elib_errno());
        return -1;
    }
    if (elib_strcmp(sh->argv[1], "disconnect") == 0) {
        (void)netstack_wifi_disconnect();
        elib_puts("wifi: disconnected\n");
        return 0;
    }
    elib_puts("usage: wifi [status | connect <ssid> [psk] [ch] | disconnect]\n");
    return -1;
}

static int cmd_curl(sh_c3_state_t *sh) {
    netstack_curl_opts_t opts;
    elib_memset(&opts, 0, sizeof(opts));
    opts.method = "GET";
    opts.timeout_ms = 3000u;

    char out_abs[SH_C3_PATH_MAX];
    for (int i = 1; i < sh->argc; i++) {
        if (elib_strcmp(sh->argv[i], "-X") == 0 && i + 1 < sh->argc) {
            opts.method = sh->argv[++i];
        } else if (elib_strcmp(sh->argv[i], "-d") == 0 && i + 1 < sh->argc) {
            opts.post_data = sh->argv[++i];
        } else if (elib_strcmp(sh->argv[i], "-o") == 0 && i + 1 < sh->argc) {
            build_abs_path(sh, sh->argv[++i], out_abs, sizeof(out_abs));
            opts.out_file = out_abs;
        } else if (elib_strcmp(sh->argv[i], "-k") == 0) {
            opts.insecure_tls = true;
        } else if (sh->argv[i][0] != '-') {
            opts.url = sh->argv[i];
        }
    }

    if (!opts.url) {
        elib_puts("usage: curl [-X METHOD] [-d BODY] [-o FILE] [-k] <http(s)://url>\n");
        return -1;
    }
    return netstack_curl(sh->fs, &opts);
}

static int dispatch_argv(sh_c3_state_t *sh) {
    if (sh->argc == 0) {
        return 0;
    }
    const char *cmd = sh->argv[0];

    if (elib_strcmp(cmd, "help") == 0) {
        elib_puts("Filesystem & Editor:\n"
                  "  pwd  cd [dir]  ls [dir]  mkdir <dir>  cat <file>\n"
                  "  write [-a] <file> <text>  rm <file>  rmdir <dir>\n"
                  "  hexdump <file>  nano <file>\n"
                  "Network & ESP Utils:\n"
                  "  wifi [status|connect|disconnect]  ifconfig  ping <host>\n"
                  "  nslookup <host>  curl [-X M] [-d BODY] [-o FILE] <url>\n"
                  "  uptime  gpio <pin> <0|1|toggle>  i2cget <addr> <reg>\n");
        return 0;
    }
    if (elib_strcmp(cmd, "pwd") == 0) {
        elib_printf("%s\n", sh->cwd);
        return 0;
    }
    if (elib_strcmp(cmd, "cd") == 0) {
        char cand[SH_C3_PATH_MAX];
        rawfs_c3_dir_entry_t dummy;
        size_t cnt = 0u;
        build_abs_path(sh, (sh->argc > 1) ? sh->argv[1] : "/", cand, sizeof(cand));
        canonicalize_cwd(cand, sizeof(cand));
        if (rawfs_c3_ls(sh->fs, cand, &dummy, 0u, &cnt) != 0) {
            elib_printf("cd: %s: errno=%d\n", cand, elib_errno());
            return -1;
        }
        elib_strcpy(sh->cwd, cand);
        return 0;
    }
    if (elib_strcmp(cmd, "ls") == 0)      return cmd_ls(sh);
    if (elib_strcmp(cmd, "cat") == 0)     return cmd_cat(sh);
    if (elib_strcmp(cmd, "write") == 0)   return cmd_write(sh);
    if (elib_strcmp(cmd, "hexdump") == 0) return cmd_hexdump(sh);
    if (elib_strcmp(cmd, "mkdir") == 0) {
        char target[SH_C3_PATH_MAX];
        if (sh->argc < 2) {
            elib_puts("usage: mkdir <dir>\n");
            return -1;
        }
        build_abs_path(sh, sh->argv[1], target, sizeof(target));
        if (rawfs_c3_mkdir(sh->fs, target) != 0) {
            elib_printf("mkdir: %s: errno=%d\n", target, elib_errno());
            return -1;
        }
        return 0;
    }
    if (elib_strcmp(cmd, "rm") == 0) {
        char target[SH_C3_PATH_MAX];
        if (sh->argc < 2) {
            elib_puts("usage: rm <file>\n");
            return -1;
        }
        build_abs_path(sh, sh->argv[1], target, sizeof(target));
        if (rawfs_c3_unlink(sh->fs, target) != 0) {
            elib_printf("rm: %s: errno=%d\n", target, elib_errno());
            return -1;
        }
        return 0;
    }
    if (elib_strcmp(cmd, "rmdir") == 0) {
        char target[SH_C3_PATH_MAX];
        if (sh->argc < 2) {
            elib_puts("usage: rmdir <dir>\n");
            return -1;
        }
        build_abs_path(sh, sh->argv[1], target, sizeof(target));
        if (rawfs_c3_rmdir(sh->fs, target) != 0) {
            elib_printf("rmdir: %s: errno=%d\n", target, elib_errno());
            return -1;
        }
        return 0;
    }
    if (elib_strcmp(cmd, "nano") == 0) {
        char target[SH_C3_PATH_MAX];
        if (sh->argc < 2) {
            elib_puts("usage: nano <file>\n");
            return -1;
        }
        build_abs_path(sh, sh->argv[1], target, sizeof(target));
        return nano_c3_edit_file(sh->fs, target);
    }
    if (elib_strcmp(cmd, "wifi") == 0)     return cmd_wifi(sh);
    if (elib_strcmp(cmd, "ifconfig") == 0) {
        netstack_print_status();
        return 0;
    }
    if (elib_strcmp(cmd, "ping") == 0) {
        int n = (sh->argc >= 3) ? (sh->argv[2][0] - '0') : 3;
        if (sh->argc < 2 || n <= 0) {
            elib_puts("usage: ping <host|ip> [count]\n");
            return -1;
        }
        return netstack_ping_host(sh->argv[1], n);
    }
    if (elib_strcmp(cmd, "nslookup") == 0) {
        uint32_t ip = 0u;
        char s[NETSTACK_IP_STR];
        if (sh->argc < 2) {
            elib_puts("usage: nslookup <host>\n");
            return -1;
        }
        if (netstack_nslookup(sh->argv[1], &ip) != 0) {
            elib_printf("nslookup: failed for %s\n", sh->argv[1]);
            return -1;
        }
        netstack_fmt_ipv4(ip, s);
        elib_printf("%s -> %s\n", sh->argv[1], s);
        return 0;
    }
    if (elib_strcmp(cmd, "curl") == 0) return cmd_curl(sh);
    if (elib_strcmp(cmd, "uptime") == 0) {
        uint64_t ms = elib_millis();
        elib_printf("uptime: %u ms\n", (unsigned)ms);
        return 0;
    }
    if (elib_strcmp(cmd, "gpio") == 0) {
        if (sh->argc < 3) {
            elib_puts("usage: gpio <pin> <0|1|toggle>\n");
            return -1;
        }
        uint32_t pin = (uint32_t)(sh->argv[1][0] - '0');
        if (sh->argv[1][1] >= '0' && sh->argv[1][1] <= '9') {
            pin = pin * 10u + (uint32_t)(sh->argv[1][1] - '0');
        }
        gpio_c3_config(pin, GPIO_MODE_OUTPUT, GPIO_PULL_NONE);
        if (elib_strcmp(sh->argv[2], "0") == 0) gpio_c3_write(pin, false);
        else if (elib_strcmp(sh->argv[2], "1") == 0) gpio_c3_write(pin, true);
        else if (elib_strcmp(sh->argv[2], "toggle") == 0) gpio_c3_toggle(pin);
        else {
            elib_puts("usage: gpio <pin> <0|1|toggle>\n");
            return -1;
        }
        return 0;
    }
    if (elib_strcmp(cmd, "i2cget") == 0) {
        uint8_t val = 0u;
        if (sh->argc < 3) {
            elib_puts("usage: i2cget <addr_hex> <reg_hex>\n");
            return -1;
        }
        /* Simple 2-digit hex helper */
        uint8_t addr = 0u, reg = 0u;
        for (int i = 0; sh->argv[1][i] != '\0'; i++) {
            char c = sh->argv[1][i];
            uint8_t v = (c >= '0' && c <= '9') ? (uint8_t)(c - '0') :
                        (c >= 'a' && c <= 'f') ? (uint8_t)(10 + c - 'a') :
                        (c >= 'A' && c <= 'F') ? (uint8_t)(10 + c - 'A') : 0u;
            addr = (uint8_t)(addr * 16u + v);
        }
        for (int i = 0; sh->argv[2][i] != '\0'; i++) {
            char c = sh->argv[2][i];
            uint8_t v = (c >= '0' && c <= '9') ? (uint8_t)(c - '0') :
                        (c >= 'a' && c <= 'f') ? (uint8_t)(10 + c - 'a') :
                        (c >= 'A' && c <= 'F') ? (uint8_t)(10 + c - 'A') : 0u;
            reg = (uint8_t)(reg * 16u + v);
        }
        if (elib_i2c0_reg_read(addr, reg, &val, 500000u) != 0) {
            elib_printf("i2cget: error on 0x%02x reg 0x%02x\n", (unsigned)addr, (unsigned)reg);
            return -1;
        }
        elib_printf("0x%02x\n", (unsigned)val);
        return 0;
    }

    elib_printf("%s: command not found (type 'help')\n", cmd);
    return -1;
}

void sh_c3_init(sh_c3_state_t *sh, rawfs_c3_t *fs) {
    elib_memset(sh, 0, sizeof(*sh));
    sh->fs = fs;
    sh->cwd[0] = '/';
    sh->cwd[1] = '\0';
    sh->history_pos = -1;
}

int sh_c3_exec_line(sh_c3_state_t *sh, const char *cmdline) {
    char scratch[SH_C3_LINE_MAX];
    if (!sh || !cmdline) {
        return -1;
    }
    elib_strncpy(scratch, cmdline, sizeof(scratch) - 1u);
    scratch[sizeof(scratch) - 1u] = '\0';
    tokenize_line(sh, scratch);
    return dispatch_argv(sh);
}

static void redraw_prompt_line(sh_c3_state_t *sh) {
    elib_puts("\r\x1b[2K");
    elib_printf("c3:%s> %s", sh->cwd, sh->line);
}

void sh_c3_run(sh_c3_state_t *sh) {
    elib_puts("\nELIB-C3 Shell ready. Type 'help' for commands.\n");
    sh->line_len = 0u;
    sh->line[0] = '\0';
    sh->history_pos = -1;
    redraw_prompt_line(sh);

    for (;;) {
        netstack_c3_tick();
        int nb = elib_getc_nonblock();
        if (nb < 0) {
            elib_delay_ms(5u);
            continue;
        }
        char ch = (char)nb;

        if (ch == '\r' || ch == '\n') {
            elib_putc('\n');
            sh->line[sh->line_len] = '\0';
            if (sh->line_len > 0u) {
                history_push(sh, sh->line);
                (void)sh_c3_exec_line(sh, sh->line);
            }
            sh->line_len = 0u;
            sh->line[0] = '\0';
            sh->history_pos = -1;
            redraw_prompt_line(sh);
        } else if (ch == 0x03) { /* Ctrl+C */
            elib_puts("^C\n");
            sh->line_len = 0u;
            sh->line[0] = '\0';
            sh->history_pos = -1;
            redraw_prompt_line(sh);
        } else if (ch == 0x08 || ch == 0x7F) { /* Backspace */
            if (sh->line_len > 0u) {
                sh->line_len--;
                sh->line[sh->line_len] = '\0';
                elib_puts("\b \b");
            }
        } else if (ch == 0x1B) { /* ESC [ A / B history */
            int c1 = elib_getc_nonblock();
            if (c1 == '[') {
                int c2 = elib_getc_nonblock();
                if (c2 == 'A' && sh->history_count > 0u) {
                    if (sh->history_pos < 0) {
                        sh->history_pos = (int)sh->history_count - 1;
                    } else if (sh->history_pos > 0) {
                        sh->history_pos--;
                    }
                    elib_strcpy(sh->line, sh->history[sh->history_pos]);
                    sh->line_len = elib_strlen(sh->line);
                    redraw_prompt_line(sh);
                } else if (c2 == 'B' && sh->history_pos >= 0) {
                    sh->history_pos++;
                    if (sh->history_pos >= (int)sh->history_count) {
                        sh->history_pos = -1;
                        sh->line[0] = '\0';
                        sh->line_len = 0u;
                    } else {
                        elib_strcpy(sh->line, sh->history[sh->history_pos]);
                        sh->line_len = elib_strlen(sh->line);
                    }
                    redraw_prompt_line(sh);
                }
            }
        } else if ((uint8_t)ch >= 0x20u && (uint8_t)ch < 0x7Fu) {
            if (sh->line_len + 1u < SH_C3_LINE_MAX) {
                sh->line[sh->line_len++] = ch;
                sh->line[sh->line_len] = '\0';
                elib_putc(ch);
            }
        }
    }
}
