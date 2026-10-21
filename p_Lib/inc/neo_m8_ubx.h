#ifndef NEO_M8_UBX_H
#define NEO_M8_UBX_H

#include <stdint.h>
#include "stm32g0b1xx.h"


//Structure padding was required (refmanual, 32.3, p169)
#pragma pack(push, 1)

//The PVT provides a combined pos, vel, and time sol.
//The payload length is defined as 92 bytes.

typedef struct {
    uint32_t iTOW;         /* GPS time of week of the navigation epoch */
    uint16_t year;         /* UTC year */
    uint8_t  month;        /* UTC month */
    uint8_t  day;          /* UTC day */
    uint8_t  hour;         /* UTC hour */
    uint8_t  minute;       /* UTC minute */
    uint8_t  second;       /* UTC second */
    uint8_t  valid;        /* Validity flags */
    uint32_t tAcc;         /* Time accuracy estimate */
    int32_t  nano;         /* Fractional UTC time representing nanoseconds */
    uint8_t  fixType;      /* GNSS fix type (0: no fix, 3: 3D fix) */
    uint8_t  flags;        /* Fix status flags */
    uint8_t  flags2;       /* Additional flags */
    uint8_t  numSV;        /* Number of satellites used in the navigation solution */
    int32_t  lon;          /* Longitude, scaled by 1e-7 */
    int32_t  lat;          /* Latitude, scaled by 1e-7 */
    int32_t  height;       /* Height above ellipsoid */
    int32_t  hMSL;         /* Height above mean sea level */
    uint32_t hAcc;         /* Horizontal accuracy estimate */
    uint32_t vAcc;         /* Vertical accuracy estimate */
    int32_t  velN;         /* North velocity */
    int32_t  velE;         /* East velocity */
    int32_t  velD;         /* Down velocity */
    int32_t  gSpeed;       /* Ground speed (2D) */
    int32_t  headMot;      /* Heading of motion */
    uint32_t sAcc;         /* Speed accuracy estimate */
    uint32_t headAcc;      /* Heading accuracy estimate */
    uint16_t pDOP;         /* Position DOP */
    uint8_t  flags3;       /* Additional flags */
    uint8_t  reserved1[5]; /* Reserved bytes for payload alignment */
    int32_t  headVeh;      /* Heading of vehicle */
    int16_t  magDec;       /* Magnetic declination */
    uint16_t magAcc;       /* Magnetic declination accuracy */
} UBX_NAV_PVT_t;

#pragma pack(pop)

//The total UBX message size is 100 bytes (92 payload + 8 framing bytes)
#define UBX_PVT_FRAME_LEN 100

//Globals
extern uint8_t rx_buffer[];
extern UBX_NAV_PVT_t NEO_M8_PVT;

//Functions
void NEO_M8_Init(USART_TypeDef* uart);
uint8_t NEO_M8_Process(void);
void NEO_M8_Timeout_IRQHandler(void);

#endif 