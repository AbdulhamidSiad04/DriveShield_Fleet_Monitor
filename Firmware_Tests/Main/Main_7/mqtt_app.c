#include "mqtt_app.h"
#include "mqtt_config.h"
#include "record_queue.h"
#include "record_json.h"
#include "esp32_at.h"
#include "gpio.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "ack_rx.h"
#include "record_identity.h"
#include "backlog_app.h"

/* Fixed storage, retained while an operation spans many main-loop passes. */
static char command[256], payload[2048], line[256];
static char ssid[65], password[129]; /* AT-escaped credential strings. */
static const char *txData;
static size_t txLength, txOffset, payloadLength, lineLength;
static uint32_t startedMs, timeoutMs, lastRxErrors, lastRxDrops, lastByteMs;
static uint8_t gotOK, gotError, gotPrompt, gotPublished, gotPublishFail, linkLost;
volatile MQTT_Stats_t mqttStats;
static uint8_t timeUpdated;
static AckRx_t ackReceiver; 
static char pendingAckKey[RECORD_IDENTITY_CAPACITY]; //Identity of the record currenty being published
static uint8_t gotStorageAck; //Latch a matching ack untill the state machine handles it.because an ack may arrive before the esp32 reports +MQTTPUB:OK
static uint8_t activeFromBacklog; //Tracj which owner reveives an AWS ACK, SD replay never commits the RAM front
static uint8_t preferBacklog; //Alternate opportunities when both sources have work, live ram goes first
/**
 * @brief Offers the RAM fron to SD only after MQTT relinquieshes its transaction
 * Already attempted records retain the original publication bytes and ACK key.
 * A rejected save leaves RAM untouched, allowing normal MQTT retry when online
 */
static void RequestFallback(void)
{
    const OutgoingRecord_t *record = RecordQueue_Peek();
    if(!record || Backlog_App_OwnsFront()) return;

    if(!activeFromBacklog &&
        record->QueueSequence == mqttStats.ActiveSequence &&
        pendingAckKey[0] != '\0' && payloadLength !=0)
    {
        (void)Backlog_App_SaveFront(record, payload, payloadLength, pendingAckKey);
    }
    else
    {
        /*This front has no retained publication, encode its captured snapshot */
        (void)Backlog_App_SaveFront(record, NULL, 0, NULL);
    }
}
/*
 * Called only after a complete, bounded ACK-topic payload arrives.
 * For this batch, observe reception without changing queue ownership.
 * The next batch will match these bytes against the active record.
 */
static void OnAckPayload(const uint8_t *bytes, size_t length)
{
    /* Explicitly unused until record matching is connected. */
    (void)bytes;
    (void)length;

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

/* A protocol fault keeps the queue intact and stops new USART1 transmissions. */
static void Fault(MQTT_Fault_t reason)
{
    Backlog_App_ReleaseReplay();
    activeFromBacklog = 0;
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

/* Retry only after a definite terminal response or an idle disconnect. */
static void Backoff(uint32_t now)
{
    Backlog_App_ReleaseReplay();
    activeFromBacklog = 0;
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
        if (mqttStats.State != MQTT_BOOT) Fault(MQTT_FAULT_PROTOCOL);
    }
    else if (!strncmp(line, "+MQTTSUBRECV:", strlen("+MQTTSUBRECV:")))
    {
        /*
        * Reception test only.
        * No payload is trusted and no queue entry is removed here.
        * The next change will validate framing and record identity.
        */
        mqttStats.AcksIgnored++;
    }
    else if (!strcmp(line, "+MQTTPUB:OK") || !strcmp(line, "+MQTTPUB:FAIL"))
    {
        if (mqttStats.State != MQTT_PUBLISH || txOffset != txLength)
            Fault(MQTT_FAULT_PROTOCOL);
        else if (!strcmp(line, "+MQTTPUB:OK")) gotPublished = 1U;
        else gotPublishFail = 1U;
    }
    else if (!strcmp(line, "OK") || !strcmp(line, "ERROR"))
    {
        if ((mqttStats.State >= MQTT_ECHO &&
            mqttStats.State <= MQTT_CONNECT) ||
            mqttStats.State == MQTT_SUBSCRIBE)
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
        else if (mqttStats.State == MQTT_PUBLISH)
            Fault(MQTT_FAULT_PROTOCOL);
    }
    else if (!strncmp(line, "busy", 4U)) Fault(MQTT_FAULT_PROTOCOL);
    /* Other status/diagnostic lines are not command-completion evidence. */
    lineLength = 0U;
}

void MQTT_App_Init(uint32_t nowMs)
{
    /* Initialization is startup-only, with no transaction pending. */
    MQTT_Stats_t empty = {0};
    activeFromBacklog = 0;
    preferBacklog = 0;
    AckRx_Init(&ackReceiver);
    pendingAckKey[0] = '\0';
    gotStorageAck = 0;
    timeUpdated = 0;
    mqttStats = empty;
    txOffset = txLength = lineLength = payloadLength = 0U;
    gotOK = gotError = gotPrompt = gotPublished = gotPublishFail = linkLost = 0U;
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

void MQTT_App_Update(uint32_t nowMs)
{
    uint8_t byte, drained = 0U;
    /* Drain a bounded amount each pass; do not print from the receive path. */
    for (uint32_t i = 0U; i < 128U; ++i)
    {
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
    /* Data loss invalidates response matching; never commit on a damaged stream. */
    if (ESP32_RxStats.ErrorEvents != lastRxErrors ||
        ESP32_RxStats.BufferDrops != lastRxDrops) Fault(MQTT_FAULT_RX_LOSS);
    
    /*Setup/backup/fault states do now own an active RAM delivery transcation 
    PROMP and PUBLISH must finish their raw exchange; WAIT_ACK gives AWS its acknowledgement window
    WE never let SD remove their queue fornt midway
    */
    if (mqttStats.State != MQTT_ONLINE &&
        mqttStats.State != MQTT_PROMPT &&
        mqttStats.State != MQTT_PUBLISH &&
        mqttStats.State != MQTT_WAIT_ACK)
    {
        RequestFallback();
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
                            state == MQTT_SUBSCRIBE ||
                            state == MQTT_PROMPT ||
                            state == MQTT_PUBLISH
                        );
    if (active && (uint32_t)(nowMs - startedMs) >= timeoutMs)
    {
        /* No terminal reply: the ESP may still be expecting raw payload bytes. */
        Fault(MQTT_FAULT_TIMEOUT);
        return;
    }
    /* At most 32 submissions per pass, stopping immediately if UART is full. */
    for (uint32_t i = 0U; active && i < 32U && txOffset < txLength; ++i)
    {
        if (!UART_TryTxByte(USART1, (uint8_t)txData[txOffset])) break;
        txOffset++;
    }
    /* Drain old responses fully before starting the next transaction. */
    if (!drained || lineLength != 0U || ackReceiver.State != 0U)
    { 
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

        /* IF SD is still saving the front when the broker reconnects then we let it complete */
        if(Backlog_App_OwnsFront()) return;
        
        const OutgoingRecord_t *record = RecordQueue_Peek();
        const DS_Packet *saved = NULL;
        const char *topic;

        /*Reading SD is asyn. Live RAM can publish while that read runs
        With both ready, alternate publications, with RAM empty, drain SD*/
        if(!record || preferBacklog)
        {
            saved = Backlog_App_TakeReplay();
        }
        if(saved!= NULL)
        {
            //Check for exact bytes
            if(!DS_PacketValid(saved) || saved->length >= sizeof payload ||
                strlen(saved->key) >= sizeof pendingAckKey)
            {
                Fault(MQTT_FAULT_PAYLOAD);
                return;
            }

            memcpy(payload, saved->json, saved->length);
            payload[saved->length] = '\0';
            payloadLength = saved->length;
            strcpy(pendingAckKey, saved->key);
            activeFromBacklog = 1;
            mqttStats.ActiveSequence = 0; //Not a current ram entry
            topic = saved->kind == 0 ? DS_TELEMETRY_TOPIC : DS_EVENT_TOPIC;
            preferBacklog = 0; //Give waiting live RAM the next opportunity
        }

        else if(record != NULL)
        {
            //Normal online delivery retains the original RAM front untill ACK
            payloadLength = RecordJson_Encode(record, payload, sizeof payload);
            if (!payloadLength) { Fault(MQTT_FAULT_PAYLOAD); return; }
        
            //Derive the expected ACK from the ORIGINAL queued record.
            if (RecordIdentity_Build(
                &record->Identity,
                record->QueueSequence,
                pendingAckKey,
                sizeof pendingAckKey) == 0U)
            {
                Fault(MQTT_FAULT_PAYLOAD);
                return;
            }
            activeFromBacklog = 0;
            mqttStats.ActiveSequence = record->QueueSequence;
            topic = record->Type == RECORD_TYPE_TELEMETRY ?
                    DS_TELEMETRY_TOPIC : DS_EVENT_TOPIC;
            preferBacklog = 1;
        }
        else
        {
            return;//SD may still be reading, checkpointing, empty or unavailable
        }

        
        gotStorageAck = 0U;
        mqttStats.ActiveSequence = record->QueueSequence;
        Command(MQTT_PROMPT, nowMs, 10000U,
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
            //ount the publication, but retain the queue entry and its identity.
            mqttStats.Published++;
            startedMs = nowMs;
            mqttStats.State = MQTT_WAIT_ACK;
        }
        else if (gotPublishFail)
        {
            mqttStats.PublishFailures++;
            Backoff(nowMs); /* Same queued record will be retried. */
        }
        /* On disconnect, finish the raw transaction or time out; do not inject AT. */
        return;
    }

    if(state == MQTT_WAIT_ACK)
    {

        /*
        * A matching ACK confirms this record was accepted by our storage
        * acknowledgement protocol. Remove only the expected queue front.
        *
        * Handle a received ACK before checking disconnection: storage may
        * have succeeded immediately before the connection was lost.
        */
        
        if(gotStorageAck !=0)
        {
            if(activeFromBacklog)
            {
                //AWS stored it. Start checkpointing, SD Remains occupied until
                //the write and verification complete in BackLog_App_Update
                if(!Backlog_App_AcknowledgeReplay(pendingAckKey))
                {
                    Fault(MQTT_FAULT_QUEUE);
                    return;
                }
            }
            else if(!RecordQueue_Commit(mqttStats.ActiveSequence))
            {
                Fault(MQTT_FAULT_QUEUE);
                return;
            }
            
            mqttStats.StorageAcknowledged++;
            mqttStats.ActiveSequence = 0;
            activeFromBacklog = 0;
            pendingAckKey[0] = '\0';
            gotStorageAck = 0;

            if(linkLost || !mqttStats.BrokerConnected)
            {
                Backoff(nowMs);
            }
            else
            {
                mqttStats.State = MQTT_ONLINE;
            }
        }
        else if (linkLost || !mqttStats.BrokerConnected)
        {
            //Retain the record during reconnection
            //Once subscribed again, MQTT_ONLINE will publish that same front.
            Backoff(nowMs);
        }
        else if ((uint32_t)(nowMs - startedMs) >= DS_ACK_TIMEOUT_MS)
        {
            mqttStats.AckTimeouts++;

            //No acknowledgement: retain the front and retry on the next pass.
            /* The raw published finished, but storage confirmation did not arrive.
            Save its exact bytes to SD, IF SD cannot accept it, RAM is retained and existing online path 
            retries on the next pass.
             */
            RequestFallback();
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

                /* Subscribe before sending queued records. */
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
