#ifndef ELIB_H
#define ELIB_H

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifndef ELIB_AUTOBUNDLE_DRIVERS
#define ELIB_AUTOBUNDLE_DRIVERS 1
#endif

#if ELIB_AUTOBUNDLE_DRIVERS
#include "openespc3/wdt_c3.h"
#include "openespc3/gpio_c3.h"
#include "openespc3/timer_c3.h"
#include "openespc3/pin_mux_c3.h"
#include "openespc3/uart0_c3.h"
#include "openespc3/usb_jtag_c3.h"
#include "openespc3/spi2_c3.h"
#include "openespc3/i2c0_c3.h"
#include "openespc3/network_c3.h"
#endif

/* POSIX-style status / errno codes */
#define ELIB_OK       0
#define ELIB_EPERM    1
#define ELIB_ENOENT   2
#define ELIB_EIO      5
#define ELIB_EBADF    9
#define ELIB_ENOMEM   12
#define ELIB_EACCES   13
#define ELIB_EEXIST   17
#define ELIB_ENOTDIR  20
#define ELIB_EISDIR   21
#define ELIB_EINVAL   22
#define ELIB_ENOSPC   28
#define ELIB_ESPIPE   29

/* Standard file descriptors */
#define ELIB_STDIN_FILENO   0
#define ELIB_STDOUT_FILENO  1
#define ELIB_STDERR_FILENO  2
#define ELIB_MAX_FDS        16

/* File open flags */
#define ELIB_O_RDONLY   0x0001u
#define ELIB_O_WRONLY   0x0002u
#define ELIB_O_RDWR     0x0003u
#define ELIB_O_CREAT    0x0040u
#define ELIB_O_TRUNC    0x0200u
#define ELIB_O_APPEND   0x0400u

/* Seek whence */
#define ELIB_SEEK_SET   0
#define ELIB_SEEK_CUR   1
#define ELIB_SEEK_END   2

typedef int32_t elib_ssize_t;
typedef int32_t elib_off_t;

typedef struct elib_file_ops {
    elib_ssize_t (*read)(void *ctx, void *buf, size_t count);
    elib_ssize_t (*write)(void *ctx, const void *buf, size_t count);
    elib_off_t   (*lseek)(void *ctx, elib_off_t offset, int whence);
    int          (*close)(void *ctx);
    int          (*flush)(void *ctx);
} elib_file_ops_t;

/* Core runtime & driver bring-up */
void elib_sys_init(uint32_t cpu_hz, uint32_t baud);
int  elib_errno(void);
void elib_set_errno(int err);

/* Console I/O */
void elib_putc(char c);
int  elib_getc_nonblock(void);
char elib_getc(void);
void elib_puts(const char *s);
int  elib_vsnprintf(char *buf, size_t size, const char *fmt, va_list ap);
int  elib_snprintf(char *buf, size_t size, const char *fmt, ...);
int  elib_printf(const char *fmt, ...);

/* Freestanding memory & string helpers */
void  *elib_memset(void *dst, int val, size_t n);
void  *elib_memcpy(void *dst, const void *src, size_t n);
void  *elib_memmove(void *dst, const void *src, size_t n);
int    elib_memcmp(const void *a, const void *b, size_t n);
size_t elib_strlen(const char *s);
size_t elib_strnlen(const char *s, size_t maxlen);
int    elib_strcmp(const char *a, const char *b);
int    elib_strncmp(const char *a, const char *b, size_t n);
char  *elib_strcpy(char *dst, const char *src);
char  *elib_strncpy(char *dst, const char *src, size_t n);
char  *elib_strchr(const char *s, int c);

/* POSIX-style FD table (0, 1, 2 pre-wired to console; VFS/drivers register 3+) */
int          elib_fd_alloc(const elib_file_ops_t *ops, void *ctx, uint32_t flags);
int          elib_fd_set(int fd, const elib_file_ops_t *ops, void *ctx, uint32_t flags);
elib_ssize_t elib_read(int fd, void *buf, size_t count);
elib_ssize_t elib_write(int fd, const void *buf, size_t count);
elib_off_t   elib_lseek(int fd, elib_off_t offset, int whence);
int          elib_close(int fd);
int          elib_fsync(int fd);

/* Direct driver convenience wrappers */
void     elib_delay_ms(uint32_t ms);
uint64_t elib_micros(void);
uint64_t elib_millis(void);
int      elib_spi2_xfer(uint8_t cs_pin, const uint8_t *tx, uint8_t *rx, size_t len);
int      elib_i2c0_reg_read(uint8_t addr, uint8_t reg, uint8_t *val, uint32_t timeout_us);
int      elib_i2c0_reg_write(uint8_t addr, uint8_t reg, uint8_t val, uint32_t timeout_us);

#endif /* ELIB_H */
