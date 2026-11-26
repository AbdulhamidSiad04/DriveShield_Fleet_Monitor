#ifndef RECORD_IDENTITY_H
#define RECORD_IDENTITY_H

#include <stddef.h>
#include <stdint.h>
#include "boot_counter.h"

/*
 * A record key contains:
 *
 *   32 hexadecimal installation characters
 *   + '#'
 *   + up to 10 decimal boot-number characters
 *   + '#'
 *   + up to 10 decimal sequence-number characters
 *   + terminating '\0'
 *
 * Total buffer capacity: 55 bytes.
 *
 * Combining these three identifiers prevents a new record after reboot
 * from being confused with an older record awaiting acknowledgement.
 */
#define RECORD_IDENTITY_CAPACITY 55U

/*
 * Build the same identity from the values already stored in a record.
 *
 * Returns 1 on success or 0 on invalid input/insufficient capacity.
 *
 * Never obtain the CURRENT boot identity when replaying an old record:
 * its original identity must survive retries and SD storage.
 */
uint8_t RecordIdentity_Build(
    const BootIdentity_t *identity,
    uint32_t queueSequence,
    char *output,
    size_t capacity);

/*
 * Check a complete application ACK payload against an expected key.
 *
 * Expected wire format:
 *   DSACK1:<installation_id>#<boot_id>#<queue_seq>
 *
 * payloadLength is explicit because received UART/MQTT data might not
 * have a terminating '\0'.
 *
 * This function only compares bytes. It does not remove queue entries
 * or prove that the sender is authorized; AWS policies handle access.
 */
uint8_t RecordIdentity_MatchesAck(
    const char *expectedKey,
    const uint8_t *payload,
    size_t payloadLength);

#endif /* RECORD_IDENTITY_H */