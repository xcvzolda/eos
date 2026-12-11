#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "network_c3.h"
#include "elib.h"
#include "sh_c3.h"

static bool hex_nibble(char c, uint8_t *out) {
    if (out == NULL) {
        return false;
    }
    if (c >= '0' && c <= '9') {
        *out = (uint8_t)(c - '0');
        return true;
    }
    if (c >= 'a' && c <= 'f') {
        *out = (uint8_t)(10 + (c - 'a'));
        return true;
    }
    if (c >= 'A' && c <= 'F') {
        *out = (uint8_t)(10 + (c - 'A'));
        return true;
    }
    return false;
}

static int parse_hex_bytes(const char *hex, uint8_t *dst, size_t max_len) {
    if (hex == NULL || dst == NULL) {
        return -1;
    }
    if (hex[0] == '0' && (hex[1] == 'x' || hex[1] == 'X')) {
        hex += 2;
    }

    size_t len = 0u;
    while (hex[0] != '\0' && hex[1] != '\0') {
        if (len >= max_len) {
            return -2;
        }
        uint8_t hi = 0u;
        uint8_t lo = 0u;
        if (!hex_nibble(hex[0], &hi) || !hex_nibble(hex[1], &lo)) {
            return -3;
        }
        dst[len++] = (uint8_t)((hi << 4) | lo);
        hex += 2;
    }

    if (hex[0] != '\0') {
        return -4;
    }
    return (int)len;
}

static bool parse_u16_hex(const char *s, uint16_t *out) {
    if (s == NULL || out == NULL || s[0] == '\0') {
        return false;
    }
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s += 2;
    }
    if (*s == '\0') {
        return false;
    }

    uint32_t val = 0u;
    while (*s != '\0') {
        uint8_t nib = 0u;
        if (!hex_nibble(*s, &nib)) {
            return false;
        }
        val = (val << 4) | (uint32_t)nib;
        if (val > 0xFFFFu) {
            return false;
        }
        s++;
    }
    *out = (uint16_t)val;
    return true;
}

static int do_blecmd(int argc, char **argv) {
    if (argc < 2) {
        elib_printf("usage: blecmd <opcode_hex> [hex_payload]\n");
        return -1;
    }

    uint16_t opcode = 0u;
    if (!parse_u16_hex(argv[1], &opcode)) {
        elib_printf("blecmd: invalid opcode '%s'\n", argv[1]);
        return -1;
    }

    uint8_t params[255];
    size_t param_len = 0u;
    if (argc >= 3) {
        int parsed = parse_hex_bytes(argv[2], params, sizeof(params));
        if (parsed < 0) {
            elib_printf("blecmd: invalid hex payload '%s'\n", argv[2]);
            return -1;
        }
        param_len = (size_t)parsed;
    }

    int rc = net_c3_ble_queue_cmd(opcode, (param_len > 0u) ? params : NULL, param_len);
    if (rc < 0) {
        elib_printf("blecmd: failed to queue cmd (rc=%d)\n", rc);
        return rc;
    }

    elib_printf("blecmd: queued opcode=0x%04x len=%u\n", (unsigned)opcode, (unsigned)param_len);
    return 0;
}

static int do_bleacl(int argc, char **argv) {
    if (argc < 3) {
        elib_printf("usage: bleacl <handle_hex> <hex_payload>\n");
        return -1;
    }

    uint16_t handle = 0u;
    if (!parse_u16_hex(argv[1], &handle)) {
        elib_printf("bleacl: invalid handle '%s'\n", argv[1]);
        return -1;
    }

    uint8_t payload[255];
    int parsed = parse_hex_bytes(argv[2], payload, sizeof(payload));
    if (parsed <= 0) {
        elib_printf("bleacl: invalid or empty payload '%s'\n", argv[2]);
        return -1;
    }

    int rc = net_c3_ble_queue_acl(handle, payload, (size_t)parsed);
    if (rc < 0) {
        elib_printf("bleacl: failed to queue acl (rc=%d)\n", rc);
        return rc;
    }

    elib_printf("bleacl: queued handle=0x%04x len=%d\n", (unsigned)handle, parsed);
    return 0;
}

static int do_blepoll(int argc, char **argv) {
    (void)argc;
    (void)argv;

    net_c3_poll(NULL, NULL);

    net_hci_frame_t evt;
    uint32_t count = 0u;
    while (net_c3_ble_pop_event(&evt)) {
        elib_printf("HCI evt pkt_type=0x%02x len=%u:",
                    (unsigned)evt.pkt_type,
                    (unsigned)evt.len);
        for (size_t i = 0u; i < (size_t)evt.len && i < sizeof(evt.payload); i++) {
            elib_printf(" %02x", (unsigned)evt.payload[i]);
        }
        elib_printf("\n");
        count++;
    }

    if (count == 0u) {
        elib_printf("blepoll: no pending HCI events\n");
    }
    return 0;
}

static int do_wifipwr(int argc, char **argv) {
    if (argc < 2) {
        elib_printf("usage: wifipwr <on|off|1|0>\n");
        return -1;
    }

    bool enable = false;
    if (argv[1][0] == '1' && argv[1][1] == '\0') {
        enable = true;
    } else if (argv[1][0] == '0' && argv[1][1] == '\0') {
        enable = false;
    } else if ((argv[1][0] == 'o' || argv[1][0] == 'O') &&
               (argv[1][1] == 'n' || argv[1][1] == 'N') &&
               argv[1][2] == '\0') {
        enable = true;
    } else if ((argv[1][0] == 'o' || argv[1][0] == 'O') &&
               (argv[1][1] == 'f' || argv[1][1] == 'F') &&
               (argv[1][2] == 'f' || argv[1][2] == 'F') &&
               argv[1][3] == '\0') {
        enable = false;
    } else {
        elib_printf("wifipwr: expected on|off\n");
        return -1;
    }

    net_c3_wifi_set_power(enable);
    elib_printf("wifipwr: %s\n", enable ? "on" : "off");
    return 0;
}

void cmd_net_extra_register(void) {
    sh_c3_register_cmd("blecmd", "Queue BLE HCI command", do_blecmd);
    sh_c3_register_cmd("bleacl", "Queue BLE HCI ACL packet", do_bleacl);
    sh_c3_register_cmd("blepoll", "Poll net stack and print BLE HCI events", do_blepoll);
    sh_c3_register_cmd("wifipwr", "Set Wi-Fi MAC power state", do_wifipwr);
}
