#include "sh_c3.h"
#include "nano_c3.h"

static uint32_t parse_u32_dec(const char *s) {
    uint32_t v = 0u;
    if (!s) {
        return 0u;
    }
    for (size_t i = 0u; s[i] >= '0' && s[i] <= '9'; i++) {
        v = v * 10u + (uint32_t)(s[i] - '0');
    }
    return v;
}

static uint8_t parse_hex_u8(const char *s) {
    uint8_t val = 0u;
    size_t i = 0u;
    if (!s) {
        return 0u;
    }
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        i = 2u;
    }
    for (; s[i] != '\0'; i++) {
        char c = s[i];
        uint8_t nib = 0u;
        if (c >= '0' && c <= '9') nib = (uint8_t)(c - '0');
        else if (c >= 'a' && c <= 'f') nib = (uint8_t)(10 + c - 'a');
        else if (c >= 'A' && c <= 'F') nib = (uint8_t)(10 + c - 'A');
        else break;
        val = (uint8_t)((val << 4) | nib);
    }
    return val;
}

void sh_c3_resolve_path(const sh_c3_state_t *sh, const char *rel_or_abs,
                        char *out, size_t out_size) {
    if (!out || out_size == 0u) {
        return;
    }
    out[0] = '\0';

    if (!sh) {
        return;
    }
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

/* --- Built-in commands --- */

static int builtin_help(sh_c3_state_t *sh, int argc, char **argv) {
    (void)argc;
    (void)argv;
    elib_puts("Available commands:\n");
    for (size_t i = 0u; i < sh->cmd_count; i++) {
        elib_printf("  %-12s %s\n",
                    sh->cmds[i].name ? sh->cmds[i].name : "",
                    sh->cmds[i].summary ? sh->cmds[i].summary : "");
    }
    return 0;
}

static int builtin_pwd(sh_c3_state_t *sh, int argc, char **argv) {
    (void)argc;
    (void)argv;
    elib_printf("%s\n", sh->cwd);
    return 0;
}

static int builtin_cd(sh_c3_state_t *sh, int argc, char **argv) {
    char cand[SH_C3_PATH_MAX];
    rawfs_c3_dir_entry_t dummy;
    size_t cnt = 0u;

    sh_c3_resolve_path(sh, (argc > 1) ? argv[1] : "/", cand, sizeof(cand));
    canonicalize_cwd(cand, sizeof(cand));
    if (rawfs_c3_ls(sh->fs, cand, &dummy, 0u, &cnt) != 0) {
        elib_printf("cd: %s: errno=%d\n", cand, elib_errno());
        return -1;
    }
    elib_strcpy(sh->cwd, cand);
    return 0;
}

static int builtin_ls(sh_c3_state_t *sh, int argc, char **argv) {
    char target[SH_C3_PATH_MAX];
    rawfs_c3_dir_entry_t ents[24];
    size_t count = 0u;

    sh_c3_resolve_path(sh, (argc > 1) ? argv[1] : sh->cwd, target, sizeof(target));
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

static int builtin_mkdir(sh_c3_state_t *sh, int argc, char **argv) {
    char target[SH_C3_PATH_MAX];
    if (argc < 2) {
        elib_puts("usage: mkdir <dir>\n");
        return -1;
    }
    sh_c3_resolve_path(sh, argv[1], target, sizeof(target));
    if (rawfs_c3_mkdir(sh->fs, target) != 0) {
        elib_printf("mkdir: %s: errno=%d\n", target, elib_errno());
        return -1;
    }
    return 0;
}

static int builtin_cat(sh_c3_state_t *sh, int argc, char **argv) {
    char target[SH_C3_PATH_MAX];
    rawfs_c3_file_t f;
    char buf[128];

    if (argc < 2) {
        elib_puts("usage: cat <path>\n");
        return -1;
    }
    sh_c3_resolve_path(sh, argv[1], target, sizeof(target));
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

static int builtin_write(sh_c3_state_t *sh, int argc, char **argv) {
    int arg_i = 1;
    uint32_t flags = ELIB_O_CREAT | ELIB_O_WRONLY | ELIB_O_TRUNC;
    char target[SH_C3_PATH_MAX];
    rawfs_c3_file_t f;

    if (argc > 1 && elib_strcmp(argv[1], "-a") == 0) {
        flags = ELIB_O_CREAT | ELIB_O_WRONLY | ELIB_O_APPEND;
        arg_i++;
    }
    if (argc <= arg_i + 1) {
        elib_puts("usage: write [-a] <path> <text...>\n");
        return -1;
    }
    sh_c3_resolve_path(sh, argv[arg_i], target, sizeof(target));
    int fd = rawfs_c3_open(sh->fs, &f, target, flags);
    if (fd < 0) {
        elib_printf("write: %s: errno=%d\n", target, elib_errno());
        return -1;
    }
    for (int i = arg_i + 1; i < argc; i++) {
        if (i > arg_i + 1) {
            (void)elib_write(fd, " ", 1u);
        }
        (void)elib_write(fd, argv[i], elib_strlen(argv[i]));
    }
    (void)elib_write(fd, "\n", 1u);
    (void)elib_close(fd);
    return 0;
}

static int builtin_rm(sh_c3_state_t *sh, int argc, char **argv) {
    char target[SH_C3_PATH_MAX];
    if (argc < 2) {
        elib_puts("usage: rm <file>\n");
        return -1;
    }
    sh_c3_resolve_path(sh, argv[1], target, sizeof(target));
    if (rawfs_c3_unlink(sh->fs, target) != 0) {
        elib_printf("rm: %s: errno=%d\n", target, elib_errno());
        return -1;
    }
    return 0;
}

static int builtin_rmdir(sh_c3_state_t *sh, int argc, char **argv) {
    char target[SH_C3_PATH_MAX];
    if (argc < 2) {
        elib_puts("usage: rmdir <dir>\n");
        return -1;
    }
    sh_c3_resolve_path(sh, argv[1], target, sizeof(target));
    if (rawfs_c3_rmdir(sh->fs, target) != 0) {
        elib_printf("rmdir: %s: errno=%d\n", target, elib_errno());
        return -1;
    }
    return 0;
}

static int builtin_hexdump(sh_c3_state_t *sh, int argc, char **argv) {
    char target[SH_C3_PATH_MAX];
    rawfs_c3_file_t f;
    uint8_t row[16];
    uint32_t offset = 0u;

    if (argc < 2) {
        elib_puts("usage: hexdump <path>\n");
        return -1;
    }
    sh_c3_resolve_path(sh, argv[1], target, sizeof(target));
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

static int builtin_nano(sh_c3_state_t *sh, int argc, char **argv) {
    char target[SH_C3_PATH_MAX];
    if (argc < 2) {
        elib_puts("usage: nano <file>\n");
        return -1;
    }
    sh_c3_resolve_path(sh, argv[1], target, sizeof(target));
    return nano_c3_edit_file(sh->fs, target);
}

static int builtin_wifi(sh_c3_state_t *sh, int argc, char **argv) {
    (void)sh;
    if (argc < 2 || elib_strcmp(argv[1], "status") == 0) {
        netstack_print_status();
        return 0;
    }
    if (elib_strcmp(argv[1], "connect") == 0) {
        if (argc < 3) {
            elib_puts("usage: wifi connect <ssid> [password] [channel]\n");
            return -1;
        }
        const char *psk = (argc >= 4) ? argv[3] : "";
        uint8_t ch = (argc >= 5) ? (uint8_t)parse_u32_dec(argv[4]) : 1u;
        if (netstack_wifi_connect(argv[2], psk, ch) == 0) {
            elib_printf("wifi: connected to %s\n", argv[2]);
            return 0;
        }
        elib_printf("wifi: connect failed (errno=%d)\n", elib_errno());
        return -1;
    }
    if (elib_strcmp(argv[1], "disconnect") == 0) {
        (void)netstack_wifi_disconnect();
        elib_puts("wifi: disconnected\n");
        return 0;
    }
    elib_puts("usage: wifi [status | connect <ssid> [psk] [ch] | disconnect]\n");
    return -1;
}

static int builtin_ifconfig(sh_c3_state_t *sh, int argc, char **argv) {
    (void)sh;
    (void)argc;
    (void)argv;
    netstack_print_status();
    return 0;
}

static int builtin_ping(sh_c3_state_t *sh, int argc, char **argv) {
    (void)sh;
    int n = (argc >= 3) ? (int)parse_u32_dec(argv[2]) : 3;
    if (argc < 2 || n <= 0) {
        elib_puts("usage: ping <host|ip> [count]\n");
        return -1;
    }
    return netstack_ping_host(argv[1], n);
}

static int builtin_nslookup(sh_c3_state_t *sh, int argc, char **argv) {
    (void)sh;
    uint32_t ip = 0u;
    char s[NETSTACK_IP_STR];
    if (argc < 2) {
        elib_puts("usage: nslookup <host>\n");
        return -1;
    }
    if (netstack_nslookup(argv[1], &ip) != 0) {
        elib_printf("nslookup: failed for %s\n", argv[1]);
        return -1;
    }
    netstack_fmt_ipv4(ip, s);
    elib_printf("%s -> %s\n", argv[1], s);
    return 0;
}

static int builtin_curl(sh_c3_state_t *sh, int argc, char **argv) {
    netstack_curl_opts_t opts;
    char out_abs[SH_C3_PATH_MAX];

    elib_memset(&opts, 0, sizeof(opts));
    opts.method = "GET";
    opts.timeout_ms = 3000u;

    for (int i = 1; i < argc; i++) {
        if (elib_strcmp(argv[i], "-X") == 0 && i + 1 < argc) {
            opts.method = argv[++i];
        } else if (elib_strcmp(argv[i], "-d") == 0 && i + 1 < argc) {
            opts.post_data = argv[++i];
        } else if (elib_strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            sh_c3_resolve_path(sh, argv[++i], out_abs, sizeof(out_abs));
            opts.out_file = out_abs;
        } else if (elib_strcmp(argv[i], "-k") == 0) {
            opts.insecure_tls = true;
        } else if (argv[i][0] != '-') {
            opts.url = argv[i];
        }
    }

    if (!opts.url) {
        elib_puts("usage: curl [-X METHOD] [-d BODY] [-o FILE] [-k] <http(s)://url>\n");
        return -1;
    }
    return netstack_curl(sh->fs, &opts);
}

static int builtin_uptime(sh_c3_state_t *sh, int argc, char **argv) {
    (void)sh;
    (void)argc;
    (void)argv;
    elib_printf("uptime: %u ms\n", (unsigned)elib_millis());
    return 0;
}

static int builtin_gpio(sh_c3_state_t *sh, int argc, char **argv) {
    (void)sh;
    if (argc < 3) {
        elib_puts("usage: gpio <pin> <0|1|toggle>\n");
        return -1;
    }
    uint32_t pin = parse_u32_dec(argv[1]);
    gpio_c3_config(pin, GPIO_MODE_OUTPUT, GPIO_PULL_NONE);
    if (elib_strcmp(argv[2], "0") == 0) gpio_c3_write(pin, false);
    else if (elib_strcmp(argv[2], "1") == 0) gpio_c3_write(pin, true);
    else if (elib_strcmp(argv[2], "toggle") == 0) gpio_c3_toggle(pin);
    else {
        elib_puts("usage: gpio <pin> <0|1|toggle>\n");
        return -1;
    }
    return 0;
}

static int builtin_i2cget(sh_c3_state_t *sh, int argc, char **argv) {
    (void)sh;
    uint8_t val = 0u;
    if (argc < 3) {
        elib_puts("usage: i2cget <addr_hex> <reg_hex>\n");
        return -1;
    }
    uint8_t addr = parse_hex_u8(argv[1]);
    uint8_t reg  = parse_hex_u8(argv[2]);
    if (elib_i2c0_reg_read(addr, reg, &val, 500000u) != 0) {
        elib_printf("i2cget: error on 0x%02x reg 0x%02x\n", (unsigned)addr, (unsigned)reg);
        return -1;
    }
    elib_printf("0x%02x\n", (unsigned)val);
    return 0;
}

int sh_c3_register_cmd(sh_c3_state_t *sh, const char *name,
                       const char *summary, sh_c3_cmd_fn_t fn) {
    if (!sh || !name || !fn) {
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }
    for (size_t i = 0u; i < sh->cmd_count; i++) {
        if (sh->cmds[i].name && elib_strcmp(sh->cmds[i].name, name) == 0) {
            sh->cmds[i].summary = summary;
            sh->cmds[i].fn      = fn;
            return 0;
        }
    }
    if (sh->cmd_count >= SH_C3_MAX_CMDS) {
        elib_set_errno(ELIB_ENOSPC);
        return -1;
    }
    sh->cmds[sh->cmd_count].name    = name;
    sh->cmds[sh->cmd_count].summary = summary;
    sh->cmds[sh->cmd_count].fn      = fn;
    sh->cmd_count++;
    return 0;
}

void sh_c3_init(sh_c3_state_t *sh, rawfs_c3_t *fs) {
    if (!sh) {
        return;
    }
    elib_memset(sh, 0, sizeof(*sh));
    sh->fs = fs;
    sh->cwd[0] = '/';
    sh->cwd[1] = '\0';
    sh->history_pos = -1;

    (void)sh_c3_register_cmd(sh, "help",     "list shell commands", builtin_help);
    (void)sh_c3_register_cmd(sh, "pwd",      "print current directory", builtin_pwd);
    (void)sh_c3_register_cmd(sh, "cd",       "change current directory", builtin_cd);
    (void)sh_c3_register_cmd(sh, "ls",       "list directory contents", builtin_ls);
    (void)sh_c3_register_cmd(sh, "mkdir",    "create a directory", builtin_mkdir);
    (void)sh_c3_register_cmd(sh, "cat",      "display file contents", builtin_cat);
    (void)sh_c3_register_cmd(sh, "write",    "write or append text to file", builtin_write);
    (void)sh_c3_register_cmd(sh, "rm",       "remove a file", builtin_rm);
    (void)sh_c3_register_cmd(sh, "rmdir",    "remove an empty directory", builtin_rmdir);
    (void)sh_c3_register_cmd(sh, "hexdump",  "hex and ASCII dump of file", builtin_hexdump);
    (void)sh_c3_register_cmd(sh, "nano",     "terminal text editor", builtin_nano);
    (void)sh_c3_register_cmd(sh, "wifi",     "Wi-Fi station status/connect/disconnect", builtin_wifi);
    (void)sh_c3_register_cmd(sh, "ifconfig", "show network interface status", builtin_ifconfig);
    (void)sh_c3_register_cmd(sh, "ping",     "ICMP echo probe to host or IP", builtin_ping);
    (void)sh_c3_register_cmd(sh, "nslookup", "resolve hostname to IPv4", builtin_nslookup);
    (void)sh_c3_register_cmd(sh, "curl",     "HTTP/HTTPS client request", builtin_curl);
    (void)sh_c3_register_cmd(sh, "uptime",   "print milliseconds since boot", builtin_uptime);
    (void)sh_c3_register_cmd(sh, "gpio",     "drive GPIO pin (0/1/toggle)", builtin_gpio);
    (void)sh_c3_register_cmd(sh, "i2cget",   "read 1 byte from I2C0 device register", builtin_i2cget);
}

static int dispatch_argv(sh_c3_state_t *sh) {
    if (!sh || sh->argc == 0) {
        return 0;
    }
    const char *cmd = sh->argv[0];
    for (size_t i = 0u; i < sh->cmd_count; i++) {
        if (sh->cmds[i].name && elib_strcmp(cmd, sh->cmds[i].name) == 0 && sh->cmds[i].fn) {
            return sh->cmds[i].fn(sh, sh->argc, sh->argv);
        }
    }
    elib_printf("%s: command not found (type 'help')\n", cmd);
    return -1;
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
    if (!sh) {
        return;
    }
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
        } else if (ch == 0x03) {
            elib_puts("^C\n");
            sh->line_len = 0u;
            sh->line[0] = '\0';
            sh->history_pos = -1;
            redraw_prompt_line(sh);
        } else if (ch == 0x08 || ch == 0x7F) {
            if (sh->line_len > 0u) {
                sh->line_len--;
                sh->line[sh->line_len] = '\0';
                elib_puts("\b \b");
            }
        } else if (ch == 0x1B) {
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
