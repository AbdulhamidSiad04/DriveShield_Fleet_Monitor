#ifndef ACK_RX_H
#define ACK_RX_H

#include <stddef.h>
#include <stdint.h>

/*
 * Parser state persists across main-loop iterations because a complete
 * UART message may arrive through several separate receive calls.
 */
typedef struct
{
    char Header[192];       /* Link ID, quoted topic, and payload length. */
    uint8_t Payload[80];    /* Enough for our maximum 61-byte storage ACK. */

    size_t HeaderUsed;
    size_t PayloadUsed;
    uint32_t Remaining;

    uint8_t State;          /* 0 = idle, 1 = header, 2 = payload. */
    uint8_t Wanted;         /* Topic matches our configured ACK topic. */
    uint8_t Oversized;      /* Consume oversized data without accepting it. */
} AckRx_t;

/*
 * Called synchronously for a complete, bounded ACK-topic payload.
 * The callback must use/copy the bytes before the parser receives more data.
 * Payload bytes are not necessarily terminated by '\0'.
 */
typedef void (*AckRxCallback_t)(
    const uint8_t *payload,
    size_t length);

/* Clear the parser at application startup. */
void AckRx_Init(AckRx_t *receiver);

/* Start a frame AFTER the caller consumes "+MQTTSUBRECV:". */
void AckRx_Start(AckRx_t *receiver);

/*
 * Feed one UART byte:
 *   0 = parser idle; caller handles the byte as an AT response.
 *   1 = byte consumed by this parser.
 *  -1 = invalid framing; caller must stop normal response processing.
 */
int AckRx_Feed(
    AckRx_t *receiver,
    uint8_t byte,
    const char *ackTopic,
    AckRxCallback_t callback);

#endif /* ACK_RX_H */