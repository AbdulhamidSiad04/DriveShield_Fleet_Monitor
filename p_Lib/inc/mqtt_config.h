#ifndef MQTT_CONFIG_H
#define MQTT_CONFIG_H

/* Fill these locally. Do not commit your Wi-Fi password to a public repo. */
// #define DS_WIFI_SSID "YOUR_WIFI_SSID"
// #define DS_WIFI_PASSWORD "YOUR_WIFI_PASSWORD"
#define DS_WIFI_SSID "YOUR_WIFI_SSID"
#define DS_WIFI_PASSWORD "YOUR_WIFI_PASSWORD"
#define DS_MQTT_HOST "REDACTED-ats.iot.ca-central-1.amazonaws.com"
#define DS_MQTT_PORT 8883U
#define DS_MQTT_CLIENT_ID "driveshield-001"
#define DS_TELEMETRY_TOPIC "driveshield/driveshield-001/telemetry"
#define DS_EVENT_TOPIC "driveshield/driveshield-001/events"
/* Cloud confirms that this device's record was stored. */
#define DS_ACK_TOPIC "driveshield/driveshield-001/ack"

/* Initial timeout;*/
#define DS_ACK_TIMEOUT_MS 15000U
#endif
