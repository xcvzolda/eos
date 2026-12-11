#include "elib.h"

typedef struct elib_fd_entry {
    bool                   used;
    uint32_t               flags;
    void                  *ctx;
    const elib_file_ops_t *ops;
} elib_fd_entry_t;

static int             g_errno = ELIB_OK;
static elib_fd_entry_t g_fds[ELIB_MAX_FDS];

int elib_errno(void) {
    return g_errno;
}

void elib_set_errno(int err) {
    g_errno = err;
}

/* --- Freestanding memory & string routines --- */

void *elib_memset(void *dst, int val, size_t n) {
    uint8_t *p = (uint8_t *)dst;
    uint8_t v = (uint8_t)val;
    for (size_t i = 0u; i < n; i++) {
        p[i] = v;
    }
    return dst;
}

void *elib_memcpy(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (size_t i = 0u; i < n; i++) {
        d[i] = s[i];
    }
    return dst;
}

void *elib_memmove(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    if (d == s || n == 0u) {
        return dst;
    }
    if (d < s) {
        for (size_t i = 0u; i < n; i++) {
            d[i] = s[i];
        }
    } else {
        for (size_t i = n; i > 0u; i--) {
            d[i - 1u] = s[i - 1u];
        }
    }
    return dst;
}

int elib_memcmp(const void *a, const void *b, size_t n) {
    const uint8_t *pa = (const uint8_t *)a;
    const uint8_t *pb = (const uint8_t *)b;
    for (size_t i = 0u; i < n; i++) {
        if (pa[i] != pb[i]) {
            return (int)pa[i] - (int)pb[i];
        }
    }
    return 0;
}

size_t elib_strlen(const char *s) {
    size_t len = 0u;
    while (s[len] != '\0') {
        len++;
    }
    return len;
}

size_t elib_strnlen(const char *s, size_t maxlen) {
    size_t len = 0u;
    while (len < maxlen && s[len] != '\0') {
        len++;
    }
    return len;
}

int elib_strcmp(const char *a, const char *b) {
    size_t i = 0u;
    while (a[i] != '\0' && a[i] == b[i]) {
        i++;
    }
    return (int)(uint8_t)a[i] - (int)(uint8_t)b[i];
}

int elib_strncmp(const char *a, const char *b, size_t n) {
    for (size_t i = 0u; i < n; i++) {
        if (a[i] != b[i]) {
            return (int)(uint8_t)a[i] - (int)(uint8_t)b[i];
        }
        if (a[i] == '\0') {
            return 0;
        }
    }
    return 0;
}

char *elib_strcpy(char *dst, const char *src) {
    size_t i = 0u;
    while ((dst[i] = src[i]) != '\0') {
        i++;
    }
    return dst;
}

char *elib_strncpy(char *dst, const char *src, size_t n) {
    size_t i = 0u;
    for (; i < n && src[i] != '\0'; i++) {
        dst[i] = src[i];
    }
    for (; i < n; i++) {
        dst[i] = '\0';
    }
    return dst;
}

char *elib_strchr(const char *s, int c) {
    char target = (char)c;
    for (size_t i = 0u;; i++) {
        if (s[i] == target) {
            return (char *)(s + i);
        }
        if (s[i] == '\0') {
            return 0;
        }
    }
}

/* --- Console backend (UART0 default, USB Serial/JTAG optional) --- */

static void console_hw_putc(char c) {
#ifdef ELIB_CONSOLE_USB_JTAG
    usb_jtag_c3_putc(c);
#else
    uart0_c3_putc(c);
#endif
}

static void console_hw_flush(void) {
#ifdef ELIB_CONSOLE_USB_JTAG
    usb_jtag_c3_flush();
#endif
}

static int console_hw_getc_nb(void) {
#ifdef ELIB_CONSOLE_USB_JTAG
    if (usb_jtag_c3_rx_available()) {
        return (int)(uint8_t)usb_jtag_c3_getc();
    }
    return -1;
#else
    if (uart0_c3_rx_available()) {
        return (int)(uint8_t)uart0_c3_getc();
    }
    return -1;
#endif
}

void elib_putc(char c) {
    if (c == '\n') {
        console_hw_putc('\r');
    }
    console_hw_putc(c);
    console_hw_flush();
}

int elib_getc_nonblock(void) {
    return console_hw_getc_nb();
}

char elib_getc(void) {
    int ch = -1;
    while (ch < 0) {
        ch = console_hw_getc_nb();
        mwdt0_c3_feed();
        rtc_wdt_c3_feed();
    }
    return (char)ch;
}

void elib_puts(const char *s) {
    if (!s) {
        return;
    }
    while (*s != '\0') {
        elib_putc(*s++);
    }
}

/* Compact formatter supporting %s, %c, %d/%i, %u, %x/%X, %p, %% */
typedef struct fmt_sink {
    char  *buf;
    size_t size;
    size_t pos;
    bool   to_console;
} fmt_sink_t;

static void sink_put(fmt_sink_t *sink, char c) {
    if (sink->to_console) {
        elib_putc(c);
        sink->pos++;
        return;
    }
    if (sink->size > 0u && sink->pos + 1u < sink->size) {
        sink->buf[sink->pos] = c;
    }
    sink->pos++;
}

static void sink_put_str(fmt_sink_t *sink, const char *s) {
    if (!s) {
        s = "(null)";
    }
    while (*s != '\0') {
        sink_put(sink, *s++);
    }
}

static void sink_put_uint(fmt_sink_t *sink, uint64_t val, unsigned base, bool upper) {
    char tmp[24];
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    size_t idx = 0u;
    if (val == 0u) {
        sink_put(sink, '0');
        return;
    }
    while (val > 0u && idx < sizeof(tmp)) {
        tmp[idx++] = digits[(size_t)(val % base)];
        val /= base;
    }
    while (idx > 0u) {
        sink_put(sink, tmp[--idx]);
    }
}

static void sink_put_int(fmt_sink_t *sink, int64_t val) {
    if (val < 0) {
        sink_put(sink, '-');
        uint64_t mag = (uint64_t)(-(val + 1)) + 1u;
        sink_put_uint(sink, mag, 10u, false);
    } else {
        sink_put_uint(sink, (uint64_t)val, 10u, false);
    }
}

static int format_to_sink(fmt_sink_t *sink, const char *fmt, va_list ap) {
    if (!fmt) {
        return -1;
    }
    for (size_t i = 0u; fmt[i] != '\0'; i++) {
        if (fmt[i] != '%') {
            sink_put(sink, fmt[i]);
            continue;
        }
        i++;
        if (fmt[i] == '\0') {
            break;
        }
        switch (fmt[i]) {
            case '%':
                sink_put(sink, '%');
                break;
            case 'c':
                sink_put(sink, (char)va_arg(ap, int));
                break;
            case 's':
                sink_put_str(sink, va_arg(ap, const char *));
                break;
            case 'd':
            case 'i':
                sink_put_int(sink, (int64_t)va_arg(ap, int));
                break;
            case 'u':
                sink_put_uint(sink, (uint64_t)va_arg(ap, unsigned int), 10u, false);
                break;
            case 'x':
                sink_put_uint(sink, (uint64_t)va_arg(ap, unsigned int), 16u, false);
                break;
            case 'X':
                sink_put_uint(sink, (uint64_t)va_arg(ap, unsigned int), 16u, true);
                break;
            case 'p': {
                uintptr_t ptr = (uintptr_t)va_arg(ap, void *);
                sink_put_str(sink, "0x");
                sink_put_uint(sink, (uint64_t)ptr, 16u, false);
                break;
            }
            default:
                sink_put(sink, '%');
                sink_put(sink, fmt[i]);
                break;
        }
    }
    if (!sink->to_console && sink->size > 0u) {
        size_t term_idx = (sink->pos < sink->size) ? sink->pos : (sink->size - 1u);
        sink->buf[term_idx] = '\0';
    }
    return (int)sink->pos;
}

int elib_vsnprintf(char *buf, size_t size, const char *fmt, va_list ap) {
    fmt_sink_t sink = {
        .buf = buf,
        .size = size,
        .pos = 0u,
        .to_console = false
    };
    return format_to_sink(&sink, fmt, ap);
}

int elib_snprintf(char *buf, size_t size, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = elib_vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return n;
}

int elib_printf(const char *fmt, ...) {
    fmt_sink_t sink = {
        .buf = 0,
        .size = 0u,
        .pos = 0u,
        .to_console = true
    };
    va_list ap;
    va_start(ap, fmt);
    int n = format_to_sink(&sink, fmt, ap);
    va_end(ap);
    return n;
}

/* --- Console FD 0/1/2 ops --- */

static elib_ssize_t stdio_console_read(void *ctx, void *buf, size_t count) {
    (void)ctx;
    if (!buf || count == 0u) {
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }
    uint8_t *out = (uint8_t *)buf;
    size_t n = 0u;
    while (n < count) {
        int ch = console_hw_getc_nb();
        if (ch < 0) {
            if (n == 0u) {
                ch = (int)(uint8_t)elib_getc();
            } else {
                break;
            }
        }
        out[n++] = (uint8_t)ch;
        if (ch == '\r' || ch == '\n') {
            break;
        }
    }
    return (elib_ssize_t)n;
}

static elib_ssize_t stdio_console_write(void *ctx, const void *buf, size_t count) {
    (void)ctx;
    if (!buf) {
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }
    const char *p = (const char *)buf;
    for (size_t i = 0u; i < count; i++) {
        elib_putc(p[i]);
    }
    return (elib_ssize_t)count;
}

static elib_off_t stdio_console_lseek(void *ctx, elib_off_t offset, int whence) {
    (void)ctx;
    (void)offset;
    (void)whence;
    elib_set_errno(ELIB_ESPIPE);
    return -1;
}

static int stdio_console_close(void *ctx) {
    (void)ctx;
    return 0;
}

static int stdio_console_flush(void *ctx) {
    (void)ctx;
    console_hw_flush();
    return 0;
}

static const elib_file_ops_t g_console_ops = {
    .read  = stdio_console_read,
    .write = stdio_console_write,
    .lseek = stdio_console_lseek,
    .close = stdio_console_close,
    .flush = stdio_console_flush
};

static void init_stdio_fds(void) {
    for (int i = 0; i < ELIB_MAX_FDS; i++) {
        g_fds[i].used = false;
        g_fds[i].flags = 0u;
        g_fds[i].ctx = 0;
        g_fds[i].ops = 0;
    }
    (void)elib_fd_set(ELIB_STDIN_FILENO,  &g_console_ops, 0, ELIB_O_RDONLY);
    (void)elib_fd_set(ELIB_STDOUT_FILENO, &g_console_ops, 0, ELIB_O_WRONLY);
    (void)elib_fd_set(ELIB_STDERR_FILENO, &g_console_ops, 0, ELIB_O_WRONLY);
}

/* --- System bring-up & FD operations --- */

void elib_sys_init(uint32_t cpu_hz, uint32_t baud) {
    wdt_c3_disable_all();
    timer0_c3_init_us(cpu_hz);

#ifdef ELIB_CONSOLE_USB_JTAG
    usb_jtag_c3_init();
#else
    uart0_c3_init(cpu_hz, baud);
#endif

    init_stdio_fds();
    elib_set_errno(ELIB_OK);
}

int elib_fd_set(int fd, const elib_file_ops_t *ops, void *ctx, uint32_t flags) {
    if (fd < 0 || fd >= ELIB_MAX_FDS || !ops) {
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }
    g_fds[fd].used  = true;
    g_fds[fd].ops   = ops;
    g_fds[fd].ctx   = ctx;
    g_fds[fd].flags = flags;
    return fd;
}

int elib_fd_alloc(const elib_file_ops_t *ops, void *ctx, uint32_t flags) {
    if (!ops) {
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }
    for (int fd = 3; fd < ELIB_MAX_FDS; fd++) {
        if (!g_fds[fd].used) {
            return elib_fd_set(fd, ops, ctx, flags);
        }
    }
    elib_set_errno(ELIB_ENOMEM);
    return -1;
}

elib_ssize_t elib_read(int fd, void *buf, size_t count) {
    if (fd < 0 || fd >= ELIB_MAX_FDS || !g_fds[fd].used || !g_fds[fd].ops || !g_fds[fd].ops->read) {
        elib_set_errno(ELIB_EBADF);
        return -1;
    }
    return g_fds[fd].ops->read(g_fds[fd].ctx, buf, count);
}

elib_ssize_t elib_write(int fd, const void *buf, size_t count) {
    if (fd < 0 || fd >= ELIB_MAX_FDS || !g_fds[fd].used || !g_fds[fd].ops || !g_fds[fd].ops->write) {
        elib_set_errno(ELIB_EBADF);
        return -1;
    }
    return g_fds[fd].ops->write(g_fds[fd].ctx, buf, count);
}

elib_off_t elib_lseek(int fd, elib_off_t offset, int whence) {
    if (fd < 0 || fd >= ELIB_MAX_FDS || !g_fds[fd].used || !g_fds[fd].ops || !g_fds[fd].ops->lseek) {
        elib_set_errno(ELIB_EBADF);
        return -1;
    }
    return g_fds[fd].ops->lseek(g_fds[fd].ctx, offset, whence);
}

int elib_close(int fd) {
    if (fd < 0 || fd >= ELIB_MAX_FDS || !g_fds[fd].used) {
        elib_set_errno(ELIB_EBADF);
        return -1;
    }
    int rc = 0;
    if (g_fds[fd].ops && g_fds[fd].ops->close) {
        rc = g_fds[fd].ops->close(g_fds[fd].ctx);
    }
    if (fd >= 3) {
        g_fds[fd].used  = false;
        g_fds[fd].ops   = 0;
        g_fds[fd].ctx   = 0;
        g_fds[fd].flags = 0u;
    }
    return rc;
}

int elib_fsync(int fd) {
    if (fd < 0 || fd >= ELIB_MAX_FDS || !g_fds[fd].used || !g_fds[fd].ops) {
        elib_set_errno(ELIB_EBADF);
        return -1;
    }
    if (!g_fds[fd].ops->flush) {
        return 0;
    }
    return g_fds[fd].ops->flush(g_fds[fd].ctx);
}

/* --- Driver convenience helpers --- */

void elib_delay_ms(uint32_t ms) {
    uint32_t remaining = ms;
    while (remaining > 0u) {
        uint32_t chunk = (remaining > 50u) ? 50u : remaining;
        delay_ms(chunk);
        remaining -= chunk;
        mwdt0_c3_feed();
        rtc_wdt_c3_feed();
    }
}

uint64_t elib_micros(void) {
    return timer0_c3_micros();
}

uint64_t elib_millis(void) {
    return timer0_c3_millis();
}

int elib_spi2_xfer(uint8_t cs_pin, const uint8_t *tx, uint8_t *rx, size_t len) {
    if (cs_pin != PIN_MUX_C3_NONE) {
        gpio_c3_write((uint32_t)cs_pin, false);
    }
    spi2_c3_transfer(tx, rx, len);
    if (cs_pin != PIN_MUX_C3_NONE) {
        gpio_c3_write((uint32_t)cs_pin, true);
    }
    return 0;
}

int elib_i2c0_reg_read(uint8_t addr, uint8_t reg, uint8_t *val, uint32_t timeout_us) {
    if (!val) {
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }
    int rc = i2c0_c3_write_read(addr, &reg, 1u, val, 1u, timeout_us);
    if (rc != 0) {
        elib_set_errno(ELIB_EIO);
        return -1;
    }
    return 0;
}

int elib_i2c0_reg_write(uint8_t addr, uint8_t reg, uint8_t val, uint32_t timeout_us) {
    uint8_t payload[2] = { reg, val };
    int rc = i2c0_c3_write(addr, payload, sizeof(payload), timeout_us);
    if (rc != 0) {
        elib_set_errno(ELIB_EIO);
        return -1;
    }
    return 0;
}
