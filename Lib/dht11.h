// dht11.h
#ifndef _DHT11_H
#define _DHT11_H

#include "stm32g031xx.h"
#include "gpio.h"

// DHT11 uses a single wire custom protocol, not I2C
// it sends 40 bits of data = 5 bytes in this order:
// Byte 0 = humidity integer
// Byte 1 = humidity decimal (always 0 on DHT11)
// Byte 2 = temperature integer
// Byte 3 = temperature decimal (always 0 on DHT11)
// Byte 4 = checksum = byte0+byte1+byte2+byte3, used to verify data is valid

typedef struct {
    uint8_t humidity;       // relative humidity in %
    uint8_t temperature;    // temperature in celsius
} DHT11_Data;

/// @brief Reads humidity and temperature from DHT11 sensor
/// @param port GPIO port the DHT11 data pin is connected to ex GPIOB
/// @param pin GPIO pin number ex 3 for PB3
/// @param data pointer to DHT11_Data struct to store results
/// @return 1 if read was successful, 0 if failed (timeout or bad checksum)
uint8_t DHT11_Read(GPIO_TypeDef* port, int pin, DHT11_Data* data);

#endif