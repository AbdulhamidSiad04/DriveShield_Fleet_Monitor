#include "record_identity.h"

#include <stdio.h>
#include <string.h>

uint8_t RecordIdentity_Build(
    const BootIdentity_t *identity,
    uint32_t queueSequence,
    char *output,
    size_t capacity)
{
    /*
     * Validate the destination before writing anything.
     * A zero-sized buffer cannot even hold an empty string.
     */
    if (output == NULL || capacity == 0U)
    {
        return 0U;
    }

    /*
     * Leave an empty string on failure so the caller cannot accidentally
     * use an old key remaining in this buffer.
     */
    output[0] = '\0';

    /*
     * Your queue uses positive boot and queue-sequence numbers.
     * Zero therefore represents an identity that is not ready.
     */
    if (identity == NULL ||
        identity->Boot == 0U ||
        queueSequence == 0U)
    {
        return 0U;
    }

    /*
     * Match the lowercase hexadecimal representation already used
     * by RecordJson_Encode().
     *
     * Eight hexadecimal characters per installation word preserve
     * leading zeros and produce exactly 32 installation characters.
     */
    int written = snprintf(
        output,
        capacity,
        "%08lx%08lx%08lx%08lx#%lu#%lu",
        (unsigned long)identity->Installation[0],
        (unsigned long)identity->Installation[1],
        (unsigned long)identity->Installation[2],
        (unsigned long)identity->Installation[3],
        (unsigned long)identity->Boot,
        (unsigned long)queueSequence);

    /*
     * snprintf reports how many characters it needed, excluding '\0'.
     * A result equal to or greater than capacity means truncation.
     * Never accept a truncated identity.
     */
    if (written < 0 || (size_t)written >= capacity)
    {
        output[0] = '\0';
        return 0U;
    }

    return 1U;
}

uint8_t RecordIdentity_MatchesAck(
    const char *expectedKey,
    const uint8_t *payload,
    size_t payloadLength)
{
    /* A versioned prefix distinguishes storage ACKs from other messages. */
    static const char prefix[] = "DSACK1:";

    /* Exclude the C string terminator from the transmitted prefix. */
    const size_t prefixLength = sizeof(prefix) - 1U;

    if (expectedKey == NULL || payload == NULL)
    {
        return 0U;
    }

    /*
     * Bound the key scan so a missing terminator cannot cause an
     * unlimited read. Callers must provide a valid key buffer.
     */
    size_t keyLength = 0U;

    while (keyLength < RECORD_IDENTITY_CAPACITY &&
           expectedKey[keyLength] != '\0')
    {
        keyLength++;
    }

    /* Empty or unterminated keys are never eligible for acknowledgement. */
    if (keyLength == 0U ||
        keyLength == RECORD_IDENTITY_CAPACITY)
    {
        return 0U;
    }

    /*
     * Require the entire payload to match.
     * Reject extra bytes, partial keys, and trailing CR/LF characters.
     */
    if (payloadLength != prefixLength + keyLength)
    {
        return 0U;
    }

    /* Check the protocol prefix before comparing the record identity. */
    if (memcmp(payload, prefix, prefixLength) != 0)
    {
        return 0U;
    }

    /* Only the exact pending record may receive a successful match. */
    return (memcmp(payload + prefixLength,
                   expectedKey,
                   keyLength) == 0) ? 1U : 0U;
}