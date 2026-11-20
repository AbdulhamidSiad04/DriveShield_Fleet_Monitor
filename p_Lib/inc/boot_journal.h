#ifndef BOOT_JOURNAL_H
#define BOOT_JOURNAL_H
#include <stdint.h>
#define BJ_SLOTS 256U /* 2 KB / 8-byte entry, per page */
typedef enum {
    BOOT_OK = 0, BOOT_ERR_CONFIG, BOOT_ERR_IO, BOOT_ERR_CORRUPT,
    BOOT_ERR_EXHAUSTED, BOOT_ERR_VERIFY, BOOT_ERR_TIMEOUT,
    BOOT_ERR_ECC, BOOT_ERR_NMI
} BootStatus_t;
/* The target adapter owns exactly two reserved flash pages. */
typedef struct {
    int (*read)(unsigned page, unsigned slot, uint32_t *n, uint32_t *inverse);
    int (*program)(unsigned page, unsigned slot, uint32_t n, uint32_t inverse);
    int (*erase)(unsigned page);
} BootJournalIO_t;
BootStatus_t BootJournal_Next(const BootJournalIO_t *io, uint32_t *out);
#endif
