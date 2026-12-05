#ifndef MQTT_APP_H
#define MQTT_APP_H
#include <stdint.h>

typedef enum
{
    MQTT_BOOT = 0,
    MQTT_ECHO,
    MQTT_MODE,
    MQTT_JOIN,
    MQTT_SNTP_CONFIG,
    MQTT_CLEAN,
    MQTT_USER,
    MQTT_SETTINGS,
    MQTT_CONNECT,

    MQTT_ONLINE,
    MQTT_PROMPT,
    MQTT_PUBLISH,
    MQTT_BACKOFF,
    MQTT_FAULT,

    /*
     * Keep this outside MQTT_ECHO ... MQTT_CONNECT.
     * The existing code treats that range as active AT commands.
     */
    MQTT_SNTP_WAIT,

    /* Subscribe before publishing any records. */
    MQTT_SUBSCRIBE,
    /* Publish finished; wait for confirmation of database storage. */
    MQTT_WAIT_ACK,
    /* bench test: plain AT every 5 s while idle, to see if the esp stays awake */
    MQTT_PING,
    MQTT_PROBE, MQTT_RAW_WAIT, MQTT_RESET_HOLD, MQTT_RESET_BOOT
} MQTT_State_t;

typedef enum {
    MQTT_FAULT_NONE = 0, MQTT_FAULT_TIMEOUT, MQTT_FAULT_RX_LOSS,
    MQTT_FAULT_LINE, MQTT_FAULT_CONFIG, MQTT_FAULT_PAYLOAD,
    MQTT_FAULT_PROTOCOL, MQTT_FAULT_QUEUE
} MQTT_Fault_t;

typedef struct {
    MQTT_State_t State;
    MQTT_Fault_t Fault;
    uint32_t Connections, Published, PublishFailures, CommandErrors;
    uint32_t Reconnects, ActiveSequence;
    uint8_t WifiHasIp, BrokerConnected;
    uint32_t AckSubscriptions; // Counts completed subscriptions, including subscriptions after reconnects.
    uint32_t StorageAcknowledged; //Counts records retired after a matching storage ACK.
    uint32_t AckTimeouts; //Counts expired storage-ACK waits that require another delivery attempt.
    uint32_t AckMessagesReceived; //Counts complete ACK-topic payloads received by the MQTT parser.
    uint32_t AcksIgnored; //Counts received ACK payloads that do not match the pending record.
    uint32_t Pings; // bench test: idle AT pings the esp answered with OK
    uint32_t EspResets;
    uint32_t BlindSends; // bench test: payloads sent without seeing the ">" prompt
} MQTT_Stats_t;

extern volatile MQTT_Stats_t mqttStats;
/* Call once after ESP32_UART_Init and ESP32_RxStart. Owns USART1 thereafter. */
void MQTT_App_Init(uint32_t nowMs);
/* Main-loop only. No delays; consumes ESP32 RX and the outgoing record queue. */
void MQTT_App_Update(uint32_t nowMs);
#endif