#include "cmd_net_extra.h"

static uint16_t parse_u16_hex(const char *s) {
    uint16_t v = 0u;
    size_t i = 0u;
    if (!s) {
        return 0u;
    }
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        i = 2u;
    }
    for (; s[i] != '\0'; i++) {
        char c = s[i];
        uint16_t nib = 0u;
        if (c >= '0' && c <= '9') nib = (uint16_t)(c - '0');
        else if (c >= 'a' && c <= 'f') nib = (uint16_t)(10 + c - 'a');
        else if (c >= 'A' && c <= 'F') nib = (uint16_t)(10 + c - 'A');
        else break;
        v = (uint16_t)((v << 4) | nib);
    }
    return v;
}

static uint8_t parse_byte_hex(const char *s) {
    return (uint8_t)(parse_u16_hex(s) & 0xFFu);
}

static void derive_filename_from_url(const char *url, char *out, size_t out_sz) {
    const char *slash = 0;
    const char *p = url;

    if (!out || out_sz == 0u) {
        return;
    }
    out[0] = '\0';
    if (!url) {
        elib_strncpy(out, "/download.bin", out_sz - 1u);
        return;
    }

    while (*p != '\0') {
        if (*p == '/') {
            slash = p;
        }
        p++;
    }

    if (slash && slash[1] != '\0' && elib_strncmp(slash - 1, "//", 2u) != 0) {
        size_t pos = 0u;
        out[pos++] = '/';
        for (size_t i = 1u; slash[i] != '\0' && slash[i] != '?' && pos + 1u < out_sz; i++) {
            out[pos++] = slash[i];
        }
        out[pos] = '\0';
    } else {
        elib_strncpy(out, "/index.html", out_sz - 1u);
        out[out_sz - 1u] = '\0';
    }
}

static int do_blecmd(sh_c3_state_t *sh, int argc, char **argv) {
    (void)sh;
    uint8_t payload[64];
    uint8_t plen = 0u;

    if (argc < 2) {
        elib_puts("usage: blecmd <opcode_hex> [param_byte_hex...]\n");
        return -1;
    }

    uint16_t opcode = parse_u16_hex(argv[1]);
    for (int i = 2; i < argc && plen < (uint8_t)sizeof(payload); i++) {
        payload[plen++] = parse_byte_hex(argv[i]);
    }

    int rc = net_c3_ble_queue_cmd(opcode, (plen > 0u) ? payload : 0, plen);
    if (rc < 0) {
        elib_printf("blecmd: queue failed (rc=%d)\n", rc);
        return -1;
    }
    netstack_c3_tick();
    elib_printf("blecmd: queued opcode 0x%04x (%u param bytes)\n",
                (unsigned)opcode, (unsigned)plen);
    return 0;
}

static int do_blepoll(sh_c3_state_t *sh, int argc, char **argv) {
    (void)sh;
    (void)argc;
    (void)argv;
    net_hci_frame_t evt;
    size_t drained = 0u;

    netstack_c3_tick();
    while (net_c3_ble_pop_event(&evt)) {
        elib_printf("HCI evt type=0x%02x len=%u:", (unsigned)evt.type, (unsigned)evt.len);
        for (uint16_t i = 0u; i < evt.len && i < 32u; i++) {
            elib_printf(" %02x", (unsigned)evt.data[i]);
        }
        elib_putc('\n');
        drained++;
    }
    if (drained == 0u) {
        elib_puts("blepoll: no pending HCI events\n");
    }
    return 0;
}

static int do_wget(sh_c3_state_t *sh, int argc, char **argv) {
    netstack_curl_opts_t opts;
    char out_path[SH_C3_PATH_MAX];
    bool auto_name = false;

    elib_memset(&opts, 0, sizeof(opts));
    opts.method = "GET";
    opts.timeout_ms = 4000u;

    for (int i = 1; i < argc; i++) {
        if (elib_strcmp(argv[i], "-O") == 0 && i + 1 < argc) {
            sh_c3_resolve_path(sh, argv[++i], out_path, sizeof(out_path));
            opts.out_file = out_path;
        } else if (elib_strcmp(argv[i], "-k") == 0) {
            opts.insecure_tls = true;
        } else if (elib_strcmp(argv[i], "--auto") == 0) {
            auto_name = true;
        } else if (argv[i][0] != '-') {
            opts.url = argv[i];
        }
    }

    if (!opts.url) {
        elib_puts("usage: wget [-O file | --auto] [-k] <http(s)://url>\n");
        return -1;
    }

    if (!opts.out_file && auto_name) {
        derive_filename_from_url(opts.url, out_path, sizeof(out_path));
        opts.out_file = out_path;
    }

    return netstack_curl(sh->fs, &opts);
}

void cmd_net_extra_register(sh_c3_state_t *sh) {
    (void)sh_c3_register_cmd(sh, "blecmd",  "queue a raw BLE HCI command by hex opcode", do_blecmd);
    (void)sh_c3_register_cmd(sh, "blepoll", "pop and print queued BLE HCI events", do_blepoll);
    (void)sh_c3_register_cmd(sh, "wget",    "download URL via HTTP/HTTPS to console or rawfs", do_wget);
}
