#include "boot_journal.h"

BootStatus_t BootJournal_Next(const BootJournalIO_t *io, uint32_t *out)
{
    uint32_t highest = 0U, n, inv;
    unsigned count[2] = {0U, 0U}, newest = 0U;
    unsigned p, s, target, slot;
    if (!io || !out || !io->read || !io->program || !io->erase)
        return BOOT_ERR_CONFIG;
    *out = 0U;
    /* A malformed entry is never treated as an empty slot. In particular,
       do not retry programming a torn doubleword: its ECC bits may be used. */
    for (p = 0; p < 2U; ++p) {
        uint32_t previous = 0U;
        int sawEmpty = 0;
        for (s = 0; s < BJ_SLOTS; ++s) {
            if (!io->read(p, s, &n, &inv)) return BOOT_ERR_IO;
            if (n == UINT32_MAX && inv == UINT32_MAX) { sawEmpty = 1; continue; }
            if (sawEmpty || n == 0U || inv != ~n ||
                (s != 0U && (previous == UINT32_MAX || n != previous + 1U)))
                return BOOT_ERR_CORRUPT;
            previous = n;
            ++count[p];
            if (n > highest) { highest = n; newest = p; }
        }
    }
    if (highest == UINT32_MAX) return BOOT_ERR_EXHAUSTED;
    target = newest;
    slot = count[target];
    if (slot == BJ_SLOTS) {
        /* The newest durable entry stays in the other page while erasing. */
        target ^= 1U;
        if (!io->erase(target)) return BOOT_ERR_IO;
        for (s = 0; s < BJ_SLOTS; ++s) {
            if (!io->read(target, s, &n, &inv)) return BOOT_ERR_IO;
            if (n != UINT32_MAX || inv != UINT32_MAX) return BOOT_ERR_VERIFY;
        }
        slot = 0U;
    }
    n = highest + 1U;
    if (!io->program(target, slot, n, ~n)) return BOOT_ERR_IO;
    {
        uint32_t check, inverse;
        if (!io->read(target, slot, &check, &inverse)) return BOOT_ERR_IO;
        if (check != n || inverse != ~n) return BOOT_ERR_VERIFY;
    }
    /* Only a verified, durable entry may become an application identity. */
    *out = n;
    return BOOT_OK;
}
