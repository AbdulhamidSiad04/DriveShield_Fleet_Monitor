#include "ack_rx.h"

#include <string.h>

void AckRx_Init(AckRx_t *receiver)
{
    /* Clear counters, flags, and buffers before processing a new stream. */
    memset(receiver, 0, sizeof *receiver);
}

void AckRx_Start(AckRx_t *receiver)
{
    /* A recognized receive prefix starts a fresh header. */
    AckRx_Init(receiver);
    receiver->State = 1U;
}

int AckRx_Feed(
    AckRx_t *receiver,
    uint8_t byte,
    const char *ackTopic,
    AckRxCallback_t callback)
{
    /* Ordinary AT bytes remain owned by the existing line parser. */
    if (receiver->State == 0U)
    {
        return 0;
    }

    if (receiver->State == 2U)
    {
        /*
         * Consume all advertised payload bytes, including CR/LF and NUL.
         * Oversized or unwanted payloads are discarded without allowing
         * their contents to enter the AT response parser.
         */
        if (receiver->Wanted != 0U &&
            receiver->Oversized == 0U)
        {
            receiver->Payload[receiver->PayloadUsed++] = byte;
        }

        receiver->Remaining--;

        if (receiver->Remaining == 0U)
        {
            /* Return to idle only after the complete payload is consumed. */
            receiver->State = 0U;

            if (receiver->Wanted != 0U &&
                receiver->Oversized == 0U)
            {
                callback(receiver->Payload, receiver->PayloadUsed);
            }
        }

        return 1;
    }

    /*
     * The header is bounded text. Reject incomplete/invalid framing
     * rather than guessing where the payload begins.
     */
    if (receiver->HeaderUsed + 1U >= sizeof receiver->Header ||
        byte == '\r' || byte == '\n' || byte == 0U)
    {
        return -1;
    }

    receiver->Header[receiver->HeaderUsed++] = (char)byte;
    receiver->Header[receiver->HeaderUsed] = '\0';

    const char *header = receiver->Header;

    /* Wait until enough bytes exist to check the link-ID/topic opening. */
    if (receiver->HeaderUsed < 3U)
    {
        return 1;
    }

    /* This application uses MQTT link 0 and simple, unescaped topics. */
    if (header[0] != '0' ||
        header[1] != ',' ||
        header[2] != '"')
    {
        return -1;
    }

    /* The closing quote separates the topic from the length field. */
    const char *topicEnd = strchr(header + 3, '"');

    if (topicEnd == NULL || topicEnd[1] == '\0')
    {
        return 1;
    }

    if (topicEnd[1] != ',')
    {
        return -1;
    }

    const char *position = topicEnd + 2;
    uint32_t length = 0U;
    uint32_t digits = 0U;

    /*
     * Re-parse the bounded header as bytes arrive.
     * Limit the advertised payload to 65536 bytes to bound discarding.
     */
    while (*position != '\0' && *position != ',')
    {
        if (*position < '0' || *position > '9' || digits >= 5U)
        {
            return -1;
        }

        length = length * 10U + (uint32_t)(*position - '0');
        digits++;
        position++;

        if (length > 65536U)
        {
            return -1;
        }
    }

    /* No terminating comma yet: the length field is still arriving. */
    if (*position == '\0')
    {
        return 1;
    }

    if (digits == 0U)
    {
        return -1;
    }

    /* Compare the entire topic, not merely a matching prefix. */
    size_t topicLength = (size_t)(topicEnd - (header + 3));

    receiver->Wanted =
        (strlen(ackTopic) == topicLength &&
         memcmp(ackTopic, header + 3, topicLength) == 0) ? 1U : 0U;

    receiver->Remaining = length;
    receiver->PayloadUsed = 0U;
    receiver->Oversized =
        (length > sizeof receiver->Payload) ? 1U : 0U;

    /*
     * An empty MQTT message is complete immediately.
     * The callback may count/reject it, but it cannot be a valid ACK.
     */
    if (length == 0U)
    {
        receiver->State = 0U;

        if (receiver->Wanted != 0U)
        {
            callback(receiver->Payload, 0U);
        }
    }
    else
    {
        receiver->State = 2U;
    }

    return 1;
}