
#include <stdio.h>
#include <stdint.h>
#include "stm32g0xx.h"
#include "gpio.h"
#include "esp32_at.h"
#include "timer.h"
#include "clock.h"


void Debug_PC_Init(void)
{
    RCC->IOPENR |= RCC_IOPENR_GPIOAEN;
    RCC->APBENR1 |= RCC_APBENR1_USART2EN;

    // PA2 = USART2_TX, PA3 = USART2_RX (AF1)
    GPIO_InitAlternateF(GPIOA, 2, 1);
    GPIO_InitAlternateF(GPIOA, 3, 1);

    UART_Init(USART2, 115200, 0);
}

int main(void)
{
    // Initialize STM32 clock at 64 MHz
    Clock_InitPll(PLL_64MHZ);

    // Initialize debugging connection
    Debug_PC_Init();

    // Initialize ESP32 USART1 at 115200
    ESP32_UART_Init();
    
    // Configure TIM3 for microsecond timing
    Timer_SetDelay_us(TIM3);

    UART_TxStr(USART2,
        "\r\n--- ESP32 Wi-Fi Station Mode Test ---\r\n");
    
    // Wait 2 seconds for ESP32 startup
    for (uint16_t i = 0; i < 40; i++)
    {
        Timer_Delay_us(TIM3, 50000);
    }
    
    uint8_t atOK = ESP32_SendCommandDebug("AT", 3000);

    UART_TxStr(USART2,
        atOK ? "\r\nAT TEST PASSED\r\n"
             : "\r\nAT TEST FAILED\r\n");
    // STEP 1: Verify communication at 115200
    if (!ESP32_TestAT())
    {
        UART_TxStr(USART2, "115200 FAILED\r\n");
        while (1);
    }

    UART_TxStr(USART2, "115200 OK\r\n");

    // STEP 2: Switch to 921600 baud
    ESP32_SetHighSpeedBaud();

    if (!ESP32_TestAT())
    {
        UART_TxStr(USART2, "921600 FAILED\r\n");
        while (1);
    }

    UART_TxStr(USART2, "921600 OK\r\n");

    // STEP 3: Enable hardware RTS/CTS flow control
    if (!ESP32_EnableFlowControl())
    {
        UART_TxStr(USART2, "RTS/CTS FAILED\r\n");
        while (1);
    }

    UART_TxStr(USART2, "RTS/CTS Enabled\r\n");

    // STEP 4: Configure ESP32 in Station Mode
    UART_TxStr(USART2,
        "\r\nConfiguring Wi-Fi Station Mode...\r\n");

    if (ESP32_SendCommand("AT+CWMODE=1,0", 2000))
    {
        UART_TxStr(USART2,
            "Wi-Fi Station Mode OK\r\n");

        UART_TxStr(USART2, "\r\nScanning for target Wi-Fi...\r\n");

        //CWLAP show available networks with all info
        //CWLAPOPT we can grab specifics from those 
        //CWJAP instructs esp to join an wifi access point
        //CIPSTA? retrieve the Station IP address, gateway, and subnet mask
        //HTTPCLIENT allows request to a website
        if(ESP32_SendCommandDebug(
                              "AT+CWLAP",
                              10000
                              ))
        {
         if(ESP32_SendCommandDebug(
                "AT+CWJAP=\"iPhoneX\",\"YOUR_WIFI_PASSWORD\"",
                20000))
          {
            if(ESP32_SendCommandDebug("AT+CIPSTA?", 2000))
            {
             //Lets start to test the Mqtt protocol here
             //Lets see the firmware compatibility before by AT+GMR 
             if(ESP32_SendCommandDebug("AT+GMR", 3000))
             {
              UART_TxStr(USART2, "Above is thefirmware, software version,");
              
              if(ESP32_SendCommandDebug("AT+SYSMFG?",  3000))
              {
              //  UART_TxStr(USART2, "Above was the response to AT+SYSMFG?");
                if(ESP32_SendCommandDebug("AT+SYSMFG=1,\"mqtt_ca\"",3000))
                {
                  if(ESP32_SendCommandDebug("AT+SYSMFG=1,\"mqtt_cert\"",3000))
                  {
                    ESP32_SendCommandDebug("AT+SYSMFG=1,\"mqtt_key\"",3000);

                  }
                }
              }
              //mqtt configuration test
              //if(ESP32_SendCommandDebug("AT+MQTTUSERCFG=0,1,\"DriveShield_DS001\",\"\",\"\",0,0,\"\"",3000))
              //{
              //  UART_TxStr(USART2,
              //                   "MQTT Client Configuration Accepted\r\n");
              //  //Now the Connection settings
              // if( ESP32_SendCommandDebug( "AT+MQTTCONNCFG=0,60,0,\"\",\"\",0,0",3000))
              // {
              //   UART_TxStr(USART2, "MQTT Connection Settings Configured\r\n");

              //   //Broker connection Test
              //   if (ESP32_SendCommandDebug(
              //        "AT+MQTTCONN=0,\"172.20.10.3\",1884,0",
              //        20000))
              //    {
              //        UART_TxStr(USART2,
              //            "MQTT Connection Command Accepted\r\n");

              //        if(ESP32_SendCommandDebug("AT+MQTTCONN?", 3000))
              //        {
              //          ESP32_SendCommandDebug(
              //                                    "AT+MQTTPUB=0,\"driveshield/DS001/events\",\"Hello from STM32\",1,0",
              //                                    5000
              //                                );
              //        }
              //    }
              //  else
              //  {
              //      UART_TxStr(USART2,
              //          "MQTT Connection Failed\r\n");

              //  }
              // }
              //}
              //else
              //{
              //  UART_TxStr(USART2, "MQTT Client Config Failed\r\n");
              //}
             }
             

            }
             
            }
          }
        }
  
    else
    {
        UART_TxStr(USART2,
            "Wi-Fi Station Mode FAILED\r\n");
    }

    // Keep receiving any remaining ESP32 messages
    while (1)
    {
        if (USART1->ISR & USART_ISR_RXNE_RXFNE)
        {
            (void)USART1->RDR;
        }

        if (USART1->ISR & (USART_ISR_ORE |
                           USART_ISR_FE  |
                           USART_ISR_NE  |
                           USART_ISR_PE))
        {
            USART1->ICR =
                USART_ICR_ORECF |
                USART_ICR_FECF  |
                USART_ICR_NECF  |
                USART_ICR_PECF;
        }
    }
}
