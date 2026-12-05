#include "mqtt_app.h"
#include "mqtt_config.h"
#include "record_json.h"
#include "esp32_at.h"
#include "gpio.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "ack_rx.h"
#include "record_identity.h"
#include "archive_app.h"

/* Fixed storage, retained while an operation spans many main-loop passes. */
static char command[256], payload[2048], line[256];
static char ssid[65], password[129]; /* AT-escaped credential strings. */
static const char *txData;
static size_t txLength, txOffset, payloadLength, lineLength;
static uint32_t lastCommandMs; // bench test: when the last command started
static uint32_t startedMs, timeoutMs, lastRxErrors, lastRxDrops, lastByteMs;
static uint8_t gotOK, gotError, gotPrompt, gotPublished, gotPublishFail, linkLost;
volatile MQTT_Stats_t mqttStats;
static uint8_t timeUpdated;
static uint8_t versionSeen, probeFast, rawWaitPrompt;
static uint32_t updateTime;
#if DS_ESP_RESET_PC12
static unsigned probeTimeouts;
#endif
static void StartProbe(uint32_t now, uint8_t fast);
static AckRx_t ackReceiver; 
static char pendingAckKey[RECORD_IDENTITY_CAPACITY]; //Identity of the record currenty being published
static uint8_t gotStorageAck; //Latch a matching ack untill the state machine handles it.because an ack may arrive before the esp32 reports +MQTTPUB:OK
#if DS_ESP_RESET_PC12
/* Recovery clears only the modem. The archive cursor stays on its leased ID. */
static void ResetModem(uint32_t now)
{
    Archive_App_ReleaseUpload();
    gotStorageAck = 0;
    pendingAckKey[0] = 0;
    mqttStats.ActiveSequence = 0;
    mqttStats.BrokerConnected = mqttStats.WifiHasIp = 0;
    mqttStats.State = MQTT_RESET_HOLD;
    ++mqttStats.EspResets;
    probeTimeouts = 0;
    txLength = txOffset = lineLength = 0;
    AckRx_Init(&ackReceiver);
    startedMs = now;
    ESP32_ResetAssert();
}
#endif
/* Accept a complete framed ACK only for the current archive upload transaction. */
static void OnAckPayload(const uint8_t *bytes, size_t length)
{
    mqttStats.AckMessagesReceived++;
    uint8_t awaitingAck = 
        (mqttStats.State == MQTT_WAIT_ACK ||
        (mqttStats.State == MQTT_PUBLISH && txOffset == txLength)) ? 1 :0;                     
    
    if(awaitingAck != 0 && gotStorageAck ==0 &&
      pendingAckKey[0] != '\0' &&
      RecordIdentity_MatchesAck(pendingAckKey, bytes, length) != 0)
    {
        gotStorageAck = 1U;
    }  
    else
    {
        // includes malformd, unrelated, late or duplicate acks
        mqttStats.AcksIgnored++;
    }
}

/* A protocol fault retains the archived record and stops new USART1 transmissions. */
static void Fault(MQTT_Fault_t reason)
{
    Archive_App_ReleaseUpload();
    pendingAckKey[0] = '\0';
    gotStorageAck = 0U;
    mqttStats.ActiveSequence = 0U;

    MQTT_State_t failedState = mqttStats.State;
    if (reason != MQTT_FAULT_CONFIG && reason != MQTT_FAULT_PAYLOAD && reason != MQTT_FAULT_QUEUE) {
        if (failedState == MQTT_PROMPT || failedState == MQTT_PUBLISH || failedState == MQTT_RAW_WAIT) {
            /* RX corruption invalidates the old lease. Stay silent until terminal
             * evidence; never send a new record into an unknown payload window. */
#if DS_ESP_RESET_PC12
            ResetModem(updateTime);
            return;
#endif
            rawWaitPrompt = 0;
            mqttStats.State = MQTT_RAW_WAIT;
            lineLength = 0;
            AckRx_Init(&ackReceiver);
            return;
        }
        StartProbe(updateTime, probeFast);
        return;
    }
    mqttStats.Fault = reason;
    mqttStats.State = MQTT_FAULT;
    txLength = txOffset = 0U;
}

/* AT strings need escaping; reject control characters and oversized input. */
static uint8_t Escape(const char *src, char *dst, size_t cap, size_t maxInput)
{
    size_t used = 0U, n = 0U;
    while (*src)
    {
        unsigned char c = (unsigned char)*src++;
        if (++n > maxInput || c < 32U || c == 127U) return 0U;
        if (c == '\\' || c == '"' || c == ',')
        {
            if (used + 1U >= cap) return 0U;
            dst[used++] = '\\';
        }
        if (used + 1U >= cap) return 0U;
        dst[used++] = (char)c;
    }
    dst[used] = '\0';
    return 1U;
}

/* Restrict configured host/client/topic strings to this local-stage alphabet. */
static uint8_t Simple(const char *s)
{
    if (!*s) return 0U;
    while (*s)
    {
        char c = *s++;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '-' ||
              c == '_' || c == '/')) return 0U;
    }
    return 1U;
}

/* Begin one bounded transmission, retaining bytes until accepted by UART. */
static void Begin(MQTT_State_t state, const char *bytes, size_t length,
                  uint32_t now, uint32_t deadline)
{
    gotOK = gotError = gotPrompt = gotPublished = gotPublishFail = 0U;
    txData = bytes;
    txLength = length;
    txOffset = 0U;
    startedMs = now;
    lastCommandMs = now;
    timeoutMs = deadline;
    mqttStats.State = state;
}

/* Format an AT command, including CR/LF, and detect truncation before sending. */
static void Command(MQTT_State_t state, uint32_t now, uint32_t deadline,
                    const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(command, sizeof command, fmt, args);
    va_end(args);
    if (n <= 0 || (size_t)n >= sizeof command)
    {
        Fault(MQTT_FAULT_CONFIG);
        return;
    }
    Begin(state, command, (size_t)n, now, deadline);
}

/* No raw transaction is outstanding here. Demand both AT+GMR's version line
 * and OK before accepting this UART profile and rebuilding the MQTT session. */
static void StartProbe(uint32_t now, uint8_t fast)
{
    Archive_App_ReleaseUpload();
    gotStorageAck = 0;
    pendingAckKey[0] = 0;
    mqttStats.ActiveSequence = 0;
    mqttStats.WifiHasIp = mqttStats.BrokerConnected = 0;
    lineLength = 0;
    AckRx_Init(&ackReceiver);
    probeFast = fast;
    versionSeen = 0;
    ESP32_SetProbeProfile(fast);
    lastRxErrors = ESP32_RxStats.ErrorEvents;
    lastRxDrops = ESP32_RxStats.BufferDrops;
    linkLost = 0;
    Begin(MQTT_PROBE, "\r\nAT+GMR\r\n", 10, now, 2500U);
}

/* Retry only after a definite terminal response or an idle disconnect. */
static void Backoff(uint32_t now)
{
    Archive_App_ReleaseUpload();
    pendingAckKey[0] = '\0';
    gotStorageAck = 0U;
    mqttStats.ActiveSequence = 0U;

    mqttStats.BrokerConnected = 0U;
    mqttStats.State = MQTT_BACKOFF;
    mqttStats.Reconnects++;
    startedMs = now;
    txOffset = txLength = 0U;
}

/* Interpret complete response lines; never accept substring matches for OK. */
static void OnLine(void)
{
    line[lineLength] = '\0';
    if (mqttStats.State == MQTT_PROBE) {
        if (!strncmp(line, "AT version:", 11)) versionSeen = 1;
        if (versionSeen && !strcmp(line, "OK") && txOffset == txLength) gotOK = 1;
        lineLength = 0;
        return;
    }
    if (mqttStats.State == MQTT_RAW_WAIT) {
        /* A framed result (or a reboot banner) ends raw-mode ambiguity. */
        if (!strcmp(line, "ERROR") || !strcmp(line, "+MQTTPUB:FAIL") ||
            !strcmp(line, "+MQTTPUB:OK") || !strcmp(line, "ready"))
            StartProbe(updateTime, probeFast);
        lineLength = 0;
        return;
    }
    /* This asynchronous notification confirms an SNTP time update. */
    if (!strcmp(line, "+TIME_UPDATED") ||
    !strcmp(line, "TIME_UPDATED"))
    {
        if (mqttStats.State == MQTT_SNTP_CONFIG ||
            mqttStats.State == MQTT_SNTP_WAIT)
        {
            timeUpdated = 1U;
        }

        lineLength = 0U;
        return;
    }
    if (!strcmp(line, "WIFI GOT IP")) mqttStats.WifiHasIp = 1U;
    else if (!strcmp(line, "WIFI DISCONNECT"))
    {
        mqttStats.WifiHasIp = mqttStats.BrokerConnected = 0U;
        linkLost = 1U;
    }
    else if (!strcmp(line, "+MQTTDISCONNECTED:0"))
    {
        mqttStats.BrokerConnected = 0U;
        linkLost = 1U;
    }
    else if (!strncmp(line, "+MQTTCONNECTED:0,", strlen("+MQTTCONNECTED:0,")))
        mqttStats.BrokerConnected = 1U;
    else if (!strcmp(line, "ready"))
    {
        /* An unexpected ESP restart invalidates the current transaction. */
        if (mqttStats.State != MQTT_BOOT) StartProbe(updateTime, probeFast);
    }
    else if (!strncmp(line, "+MQTTSUBRECV:", strlen("+MQTTSUBRECV:")))
    {
        /* Valid framed subscriptions are consumed by AckRx before OnLine.
         * Never interpret an unexpected line as a storage acknowledgement. */
        mqttStats.AcksIgnored++;
    }
    else if (!strcmp(line, "+MQTTPUB:OK") || !strcmp(line, "+MQTTPUB:FAIL"))
    {
        if (!strcmp(line, "+MQTTPUB:FAIL") &&
            (mqttStats.State == MQTT_PROMPT || mqttStats.State == MQTT_PUBLISH)) gotPublishFail = gotError = 1;
        else if (mqttStats.State != MQTT_PUBLISH || txOffset != txLength)
            Fault(MQTT_FAULT_PROTOCOL);
        else if (!strcmp(line, "+MQTTPUB:OK")) gotPublished = 1U;
        else gotPublishFail = 1U;
    }
    else if (!strcmp(line, "OK") || !strcmp(line, "ERROR"))
    {
        if ((mqttStats.State >= MQTT_ECHO &&
            mqttStats.State <= MQTT_CONNECT) ||
            mqttStats.State == MQTT_SUBSCRIBE ||
            mqttStats.State == MQTT_PING)
        {
            if (txOffset != txLength) Fault(MQTT_FAULT_PROTOCOL);
            else if (!strcmp(line, "OK")) gotOK = 1U;
            else gotError = 1U;
        }
        else if (mqttStats.State == MQTT_PROMPT)
        {
            if (txOffset != txLength) Fault(MQTT_FAULT_PROTOCOL);
            else if (!strcmp(line, "ERROR")) gotError = 1U;
            /* Initial OK only accepts MQTTPUBRAW; it does not confirm delivery. */
        }
        else if (mqttStats.State == MQTT_PUBLISH && !strcmp(line,"ERROR"))
            gotPublishFail = 1;
    }
    else if (!strncmp(line, "busy", 4U)) Fault(MQTT_FAULT_PROTOCOL);
    /* Other status/diagnostic lines are not command-completion evidence. */
    lineLength = 0U;
}

/* Initialize the existing ESP-AT connection FSM and framed ACK receiver. */
void MQTT_App_Init(uint32_t nowMs)
{
    /* Initialization is startup-only, with no transaction pending. */
    Archive_App_ReleaseUpload();
    MQTT_Stats_t empty = {0};

    AckRx_Init(&ackReceiver);
    pendingAckKey[0] = '\0';
    gotStorageAck = 0;
    timeUpdated = 0;
    mqttStats = empty;
    txOffset = txLength = lineLength = payloadLength = 0U;
    gotOK = gotError = gotPrompt = gotPublished = gotPublishFail = linkLost = 0U;
    probeFast = 1;
    startedMs = nowMs;
    lastByteMs = nowMs;
    lastRxErrors = ESP32_RxStats.ErrorEvents;
    lastRxDrops = ESP32_RxStats.BufferDrops;
    if (!strcmp(DS_WIFI_SSID, "YOUR_WIFI_SSID") ||
        !strcmp(DS_WIFI_PASSWORD, "YOUR_WIFI_PASSWORD") ||
        !Escape(DS_WIFI_SSID, ssid, sizeof ssid, 32U) ||
        !Escape(DS_WIFI_PASSWORD, password, sizeof password, 64U) ||
        !Simple(DS_MQTT_HOST) || !Simple(DS_MQTT_CLIENT_ID) ||
        !Simple(DS_TELEMETRY_TOPIC) || !Simple(DS_EVENT_TOPIC) ||
        !Simple(DS_ACK_TOPIC) || strlen(DS_ACK_TOPIC) > 128U ||
        strlen(DS_TELEMETRY_TOPIC) > 128U || strlen(DS_EVENT_TOPIC) > 128U ||
        DS_MQTT_PORT == 0U || DS_MQTT_PORT > 65535U)
        Fault(MQTT_FAULT_CONFIG);
    
   
}

/* Advance bounded UART/parser work, then at most one transport state transition. */
void MQTT_App_Update(uint32_t nowMs)
{
    updateTime = nowMs;
    uint8_t byte, drained = 0U;
#if DS_ESP_RESET_PC12
    if (mqttStats.State == MQTT_RESET_HOLD || mqttStats.State == MQTT_RESET_BOOT) {
        for (unsigned i = 0; i < 128 && ESP32_RxPop(&byte); ++i) {}
        if (mqttStats.State == MQTT_RESET_HOLD && nowMs - startedMs >= 20U) {
            ESP32_SetProbeProfile(0);
            ESP32_ResetRelease();
            mqttStats.State = MQTT_RESET_BOOT;
            startedMs = nowMs;
        } else if (mqttStats.State == MQTT_RESET_BOOT && nowMs - startedMs >= 2000U) {
            StartProbe(nowMs, 0);
        }
        return;
    }
#endif
    /* Drain a bounded amount each pass; do not print from the receive path. */
    for (uint32_t i = 0U; i < 128U; ++i)
    {
        if (mqttStats.State == MQTT_RESET_HOLD || mqttStats.State == MQTT_RESET_BOOT) return;
        if (!ESP32_RxPop(&byte)) { drained = 1U; break; }
        lastByteMs = nowMs;
        if (mqttStats.State == MQTT_FAULT) continue;
        int receiveResult = AckRx_Feed(
                            &ackReceiver, byte, DS_ACK_TOPIC, OnAckPayload);
        if (receiveResult < 0)
        {
            /* Framing is uncertain: stop rather than accept a false AT reply. */
            Fault(MQTT_FAULT_PROTOCOL);
            continue;
        }
        if (receiveResult > 0)
        {
            /* This byte belongs to an MQTT header or payload, not an AT line. */
            continue;
        }
        if (mqttStats.State == MQTT_RAW_WAIT && rawWaitPrompt && byte == '>' && !lineLength) {
            /* Late positive prompt. Finish the existing frozen record exactly once. */
            Begin(MQTT_PUBLISH, payload, payloadLength, nowMs, 45000U);
            continue;
        }
        if (byte == '>' && lineLength == 0U && mqttStats.State == MQTT_PROMPT)
        {
            if (txOffset != txLength) Fault(MQTT_FAULT_PROTOCOL);
            else gotPrompt = 1U;
        }
        else if (gotPrompt && byte == ' ' && lineLength == 0U)
        { /* Tolerate an optional space after the raw-data prompt. */ }
        else if (byte == '\r') { /* CR/LF is handled at LF. */ }
        else if (byte == '\n') OnLine();
        else if (lineLength + 1U < sizeof line && byte != 0U)
        {
            line[lineLength++] = (char)byte;
            static const char receivePrefix[] = "+MQTTSUBRECV:";
            if (lineLength == sizeof receivePrefix - 1U &&
                memcmp(line, receivePrefix, sizeof receivePrefix - 1U) == 0)
            {
                lineLength = 0U;
                AckRx_Start(&ackReceiver);
            }
        }
        else Fault(MQTT_FAULT_LINE);
    }
    if (mqttStats.State == MQTT_RESET_HOLD || mqttStats.State == MQTT_RESET_BOOT) return;
    /* Data loss invalidates response matching; never commit on a damaged stream. */
    if (ESP32_RxStats.ErrorEvents != lastRxErrors || ESP32_RxStats.BufferDrops != lastRxDrops) {
        lastRxErrors = ESP32_RxStats.ErrorEvents;
        lastRxDrops = ESP32_RxStats.BufferDrops;
        if (mqttStats.State != MQTT_FAULT && mqttStats.State != MQTT_PROBE && mqttStats.State != MQTT_RAW_WAIT)
            Fault(MQTT_FAULT_RX_LOSS);
        else versionSeen = gotOK = 0;
    }
    
    if (mqttStats.State == MQTT_FAULT) return;
    
    if ((lineLength != 0U || ackReceiver.State != 0U) &&
        (uint32_t)(nowMs - lastByteMs) >= 5000U)
    { 
        Fault(MQTT_FAULT_LINE); 
        return; 
    }
    
    MQTT_State_t state = mqttStats.State;
    uint8_t active = (uint8_t)(
                            (state >= MQTT_ECHO && state <= MQTT_CONNECT) ||
                            state == MQTT_SUBSCRIBE || state == MQTT_PROBE ||
                            state == MQTT_PING ||
                            state == MQTT_PROMPT ||
                            state == MQTT_PUBLISH
                        );
    if (active && (uint32_t)(nowMs - startedMs) >= timeoutMs)
    {
        if (state == MQTT_PROBE) {
#if DS_ESP_RESET_PC12
            if (++probeTimeouts >= 4U) { ResetModem(nowMs); return; }
#endif
            StartProbe(nowMs, !probeFast);
            return;
        }
        if ((state == MQTT_PROMPT && !gotPrompt && !gotError) ||
            (state == MQTT_PUBLISH && !gotPublished && !gotPublishFail)) {
#if DS_ESP_RESET_PC12
            ResetModem(nowMs);
            return;
#endif
            if (txOffset == txLength && state == MQTT_PUBLISH) {
                /* All advertised bytes submitted; wait for the hardware to finish before probing. */
                if (!ESP32_TxComplete()) return;
                StartProbe(nowMs, probeFast);
            } else if (txOffset == txLength) {
                rawWaitPrompt = 1;
                mqttStats.State = MQTT_RAW_WAIT;
            } else {
                /* CTS may be holding a partial command or payload. Preserve its
                 * offset and resume only those bytes when transmission is possible. */
                startedMs = nowMs;
            }
            return;
        }
        if ((state == MQTT_PROMPT && (gotPrompt || gotError)) ||
            (state == MQTT_PUBLISH && (gotPublished || gotPublishFail))) {
            startedMs = nowMs;
        } else {
            Fault(MQTT_FAULT_TIMEOUT);
            return;
        }
    }
    /* At most 32 submissions per pass, stopping immediately if UART is full. */
    for (uint32_t i = 0U; active && !gotError && !gotPublishFail && i < 32U && txOffset < txLength; ++i)
    {
        if (!UART_TryTxByte(USART1, (uint8_t)txData[txOffset])) break;
        txOffset++;
    }
    /* Drain old responses fully before starting the next transaction. */
    if (!drained || lineLength != 0U || ackReceiver.State != 0U)
    { 
        return;
    }

    if (state == MQTT_RAW_WAIT) return;
    if (state == MQTT_PROBE) {
        if (versionSeen && gotOK) {
#if DS_ESP_RESET_PC12
            probeTimeouts = 0;
#endif
            mqttStats.Fault = MQTT_FAULT_NONE;
            Command(MQTT_ECHO, nowMs, 5000U, "ATE0\r\n");
        }
        return;
    }
    if (state == MQTT_BOOT)
    {
        if ((uint32_t)(nowMs - startedMs) >= 2000U)
            Command(MQTT_ECHO, nowMs, 5000U, "ATE0\r\n");
        return;
    }
    if (state == MQTT_BACKOFF)
    {
        if ((uint32_t)(nowMs - startedMs) >= 5000U)
            Command(MQTT_MODE, nowMs, 5000U, "AT+CWMODE=1,0\r\n");
        return;
    }
    if (state == MQTT_SNTP_WAIT)
    {
        if (linkLost || !mqttStats.WifiHasIp)
        {
            Backoff(nowMs);
        }
        else if (timeUpdated)
        {
            Command(
                MQTT_CLEAN,
                nowMs,
                10000U,
                "AT+MQTTCLEAN=0\r\n"
            );
        }
        else if ((uint32_t)(nowMs - startedMs) >= 30000U)
        {
            /*
             * The SNTP configuration command already finished.
             * No raw payload is pending, so a retry is safe.
             */
            Backoff(nowMs);
        }

        return;
    }
    if (state == MQTT_ONLINE)
    {
        if (linkLost || !mqttStats.BrokerConnected)
        {
            Backoff(nowMs);
            return;
        }
        /* Only committed SD records are eligible. The RAM queue belongs solely
         * to the archive writer, so network delays cannot hold its front entry. */
        const OutgoingRecord_t *record = Archive_App_TakeUpload();
        if (!record)
        {
            // bench test: keep the esp talking while we wait for the sd card
            if ((uint32_t)(nowMs - lastCommandMs) >= 5000U)
                Command(MQTT_PING, nowMs, 5000U, "AT\r\n");
            return;
        }
        payloadLength = RecordJson_Encode(record, payload, sizeof payload);
        if (!payloadLength || !RecordIdentity_Build(
                &record->Identity, record->QueueSequence,
                pendingAckKey, sizeof pendingAckKey))
        {
            Fault(MQTT_FAULT_PAYLOAD);
            return;
        }
        mqttStats.ActiveSequence = record->QueueSequence;
        const char *topic = record->Type == RECORD_TYPE_TELEMETRY ?
                            DS_TELEMETRY_TOPIC : DS_EVENT_TOPIC;
        gotStorageAck = 0U;
        Command(MQTT_PROMPT, nowMs, 3000U,
                "AT+MQTTPUBRAW=0,\"%s\",%lu,1,0\r\n",
                topic, (unsigned long)payloadLength);
        return;
    }
    if (state == MQTT_PROMPT)
    {
        if (gotError && gotPrompt) { Fault(MQTT_FAULT_PROTOCOL); return; }
        if (gotError)
        {
            mqttStats.PublishFailures++;
            Backoff(nowMs);
        }
        else if (gotPrompt)
        {
            /* Send exactly the advertised bytes, without NUL or extra CR/LF. */
            Begin(MQTT_PUBLISH, payload, payloadLength, nowMs, 45000U);
        }
        return;
    }
    if (state == MQTT_PUBLISH)
    {
        if (gotPublished && gotPublishFail) { Fault(MQTT_FAULT_PROTOCOL); return; }
        if (gotPublished)
        {
            //MQTT publication success does not prove DynamoDB storage succeeded.
            // Count transport completion; retain the archived record and its identity.
            mqttStats.Published++;
            startedMs = nowMs;
            mqttStats.State = MQTT_WAIT_ACK;
        }
        else if (gotPublishFail)
        {
            mqttStats.PublishFailures++;
            Backoff(nowMs); /* The same archived record will be retried. */
        }
        /* On disconnect, finish the raw transaction or time out; do not inject AT. */
        return;
    }

    if (state == MQTT_WAIT_ACK)
    {
        /* Storage ACK wins over a simultaneous disconnect. It advances the
         * archive upload cursor, never the acquisition RAM queue. */
        if (gotStorageAck)
        {
            if (!Archive_App_Acknowledge(pendingAckKey))
            {
                Fault(MQTT_FAULT_QUEUE);
                return;
            }
            ++mqttStats.StorageAcknowledged;
            mqttStats.ActiveSequence = 0U;
            pendingAckKey[0] = '\0';
            gotStorageAck = 0U;
            if (linkLost || !mqttStats.BrokerConnected) Backoff(nowMs);
            else mqttStats.State = MQTT_ONLINE;
        }
        else if (linkLost || !mqttStats.BrokerConnected)
        {
            Backoff(nowMs);
        }
        else if ((uint32_t)(nowMs - startedMs) >= DS_ACK_TIMEOUT_MS)
        {
            ++mqttStats.AckTimeouts;
            Archive_App_ReleaseUpload();
            pendingAckKey[0] = '\0';
            mqttStats.ActiveSequence = 0U;
            /* The next lease returns the SAME archived record and identity. */
            mqttStats.State = MQTT_ONLINE;
        }
        return;
    }
    if (gotOK && gotError) { Fault(MQTT_FAULT_PROTOCOL); return; }
    if (gotError)
    {
        mqttStats.CommandErrors++;
        /* CLEAN may report ERROR when there was no configured MQTT client. */
        if (state != MQTT_CLEAN) { Backoff(nowMs); return; }
    }
    else if (!gotOK) return;

    /* One successful terminal response advances exactly one setup step. */
    switch (state)
    {
        case MQTT_PING:
            mqttStats.Pings++;
            mqttStats.State = MQTT_ONLINE;
            break;
        case MQTT_ECHO:
            Command(MQTT_MODE, nowMs, 5000U, "AT+CWMODE=1,0\r\n"); break;
        case MQTT_MODE:
            Command(MQTT_JOIN, nowMs, 45000U,
                    "AT+CWJAP=\"%s\",\"%s\"\r\n", ssid, password); break;
        case MQTT_JOIN:
            mqttStats.WifiHasIp = 1U;

            /* Start a fresh time-synchronization attempt. */
            linkLost = 0U;
            timeUpdated = 0U;

            Command(
                MQTT_SNTP_CONFIG,
                nowMs,
                5000U,
                "AT+CIPSNTPCFG=1,0,\"pool.ntp.org\","
                "\"time.google.com\"\r\n"
            );
            break;

        case MQTT_SNTP_CONFIG:
            /*
             * OK confirms configuration only.
             * Wait separately for TIME_UPDATED.
             */
            mqttStats.State = MQTT_SNTP_WAIT;
            startedMs = nowMs;
            break;

        case MQTT_CLEAN:
            mqttStats.BrokerConnected = 0U;

            Command(
                MQTT_USER,
                nowMs,
                5000U,
                "AT+MQTTUSERCFG=0,5,\"%s\",\"\",\"\",0,0,\"\"\r\n",
                DS_MQTT_CLIENT_ID
            );
             break;
        case MQTT_USER:
            Command(MQTT_SETTINGS, nowMs, 5000U,
                    "AT+MQTTCONNCFG=0,60,0,\"\",\"\",0,0\r\n"); break;
        case MQTT_SETTINGS:
            linkLost = 0U;
            Command(MQTT_CONNECT, nowMs, 60000U,
                    "AT+MQTTCONN=0,\"%s\",%u,0\r\n",
                    DS_MQTT_HOST, (unsigned)DS_MQTT_PORT); break;
        case MQTT_CONNECT:
            if (!mqttStats.BrokerConnected || linkLost)
            {
                Backoff(nowMs);
            }
            else
            {
                mqttStats.Connections++;

                /* Subscribe before publishing archived records. */
                Command(
                    MQTT_SUBSCRIBE,
                    nowMs,
                    20000U,
                    "AT+MQTTSUB=0,\"%s\",1\r\n",
                    DS_ACK_TOPIC
                );
            }
            break;

        case MQTT_SUBSCRIBE:
            //Reaching this case means the existing command-response handling
            //accepted OK. ERROR already sends the state machine to backoff.
            if (!mqttStats.BrokerConnected || linkLost)
            {
                Backoff(nowMs);
            }
            else
            {
                mqttStats.AckSubscriptions++;
                /* Subscription succeeded; normal publishing can begin. */
                mqttStats.State = MQTT_ONLINE;
            }
            break;
        default: Fault(MQTT_FAULT_PROTOCOL); break;
    }
}