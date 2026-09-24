#include "st7735.h"
#include "spi.h"
#include "gpio.h"
#include "timer.h"

/*
Pin‑by‑Pin Meaning (ST7735S SPI Module)
GND: Ground
VCC: Power Supply (3.3V)
SCL: Serial Clock (SPI CLK)
SDA: Serial Data (SPI MOSI)
RES: Reset (Active Low)
DC: Data/Command Control (High for Data, Low for Command)   
CS: Chip Select (Active Low)
BLK: Backlight Control (Optional - 3.3V PWM for brightness control)
*/

/***********Local functions Prototypes*******************/
void LCD_ST7735_Cmd(LCD_Driver_t* lcd, uint8_t c);  
void LCD_ST7735_CmdBuf(LCD_Driver_t* lcd, uint8_t *cmdBuf, uint8_t *rxDataBuf, uint32_t len);
void LCD_ST7735_Data(LCD_Driver_t* lcd, uint8_t d);
void LCD_ST7735_DataBuf(LCD_Driver_t* lcd, uint8_t *txDataBuf, uint8_t *rxDataBuf, uint32_t len);

//*************************************************************************************
// PUBLIC FUNCTION IMPLEMENTATIONS
//*************************************************************************************

void LCD_ST7735_HAL_Init(LCD_Driver_t* lcd, SPI_TypeDef* spi, 
                        GPIO_TypeDef* cs_Port, uint16_t cs_Pin,
                        GPIO_TypeDef* rst_Port, uint16_t rst_Pin,
                        GPIO_TypeDef* dc_Port, uint16_t dc_Pin)
{
    // 1. Assign the passed SPI and GPIO parameters to the 'lcd' struct members.
    lcd->spi = spi;
    lcd->csPort = cs_Port;
    lcd->csPin = cs_Pin;
    lcd->rstPort = rst_Port;
    lcd->rstPin = rst_Pin;
    lcd->dcPort = dc_Port;
    lcd->dcPin = dc_Pin;

    // 2. Initialize the CS, RST, and DC pins as Output pins using your GPIO driver.
    GPIO_InitOutput(lcd->csPort, lcd->csPin);
    GPIO_InitOutput(lcd->rstPort, lcd->rstPin);
    GPIO_InitOutput(lcd->dcPort, lcd->dcPin);

    // 3. Set CS High and RST High as their default 'idle' states.
    GPIO_Set(lcd->csPort, lcd->csPin);
    GPIO_Set(lcd->rstPort, lcd->rstPin);
}

void LCD_ST7735_Reset(LCD_Driver_t* lcd)
{
    // 1. Pull the RST pin LOW.
    GPIO_Clear(lcd->rstPort, lcd->rstPin);

    // 2. Delay for 10ms (Use your Timer_Delay_ms function / delay_ms).
    delay_ms(10);

    // 3. Pull the RST pin HIGH.
    GPIO_Set(lcd->rstPort, lcd->rstPin);
}

void LCD_ST7735_InitSequence(LCD_Driver_t* lcd, LCD_Rotation_t rot, TIM_TypeDef* _timer)
{
    // 1. Assign the timer to the lcd struct and initialize the ticker.
    lcd->timer = _timer;
    Timer_SetDelay_us(lcd->timer);

    // 2. Execute a Hardware Reset using LCD_ST7735_Reset().
    LCD_ST7735_Reset(lcd);

    // 3. Delay 120ms.
    delay_ms(120);

    // 4. Send Command 0x11 (Sleep Out).
    LCD_ST7735_Cmd(lcd, 0x11);

    // 5. Delay 120ms.
    delay_ms(120);

    // 6. Send Command 0x36 (Memory Data Access Control), then Data 'rot'.
    LCD_ST7735_Cmd(lcd, 0x36);
    LCD_ST7735_Data(lcd, (uint8_t)rot);

    // 7. Send Command 0x3A (Interface Pixel Format), then Data 0x05 (16-bit color).
    LCD_ST7735_Cmd(lcd, 0x3A);
    LCD_ST7735_Data(lcd, 0x05);

    // 8. Send Command 0x29 (Display ON).
    LCD_ST7735_Cmd(lcd, 0x29);
}

void LCD_ST7735_SetAddressWindow(LCD_Driver_t* lcd, uint8_t x0, uint8_t y0, uint8_t x1, uint8_t y1)
{
    uint8_t dataBuf[4];

    // 1. Send Command 0x2A (Column Address Set).
    LCD_ST7735_Cmd(lcd, 0x2A);

    // 2. Send 4 Data bytes: 0x00, x0, 0x00, x1.
    dataBuf[0] = 0x00;
    dataBuf[1] = x0;
    dataBuf[2] = 0x00;
    dataBuf[3] = x1;
    LCD_ST7735_DataBuf(lcd, dataBuf, 0, 4);

    // 3. Send Command 0x2B (Row Address Set).
    LCD_ST7735_Cmd(lcd, 0x2B);

    // 4. Send 4 Data bytes: 0x00, y0, 0x00, y1.
    dataBuf[0] = 0x00;
    dataBuf[1] = y0;
    dataBuf[2] = 0x00;
    dataBuf[3] = y1;
    LCD_ST7735_DataBuf(lcd, dataBuf, 0, 4);

    // 5. Send Command 0x2C (Memory Write) to prepare the LCD for pixel streaming.
    LCD_ST7735_Cmd(lcd, 0x2C);
}

void LCD_ST7735_FillScreen(LCD_Driver_t* lcd, uint16_t color)
{
    uint32_t totalPixels = (uint32_t)ST7735_WIDTH * ST7735_HEIGHT;
    uint8_t colorBuf[2];

    // 1. Set the address window to the full size of the screen (0, 0, WIDTH-1, HEIGHT-1).
    LCD_ST7735_SetAddressWindow(lcd, 0, 0, ST7735_WIDTH - 1, ST7735_HEIGHT - 1);

    // 2. Prepare an 8-bit buffer with the 16-bit color (High byte first, then Low byte).
    colorBuf[0] = (uint8_t)(color >> 8);
    colorBuf[1] = (uint8_t)(color & 0xFF);

    // 3. Loop through every pixel (Total = WIDTH * HEIGHT).
    // 4. In each iteration, call LCD_ST7735_DataBuf to send your 2-byte color buffer.
    for (uint32_t i = 0; i < totalPixels; i++)
    {
        LCD_ST7735_DataBuf(lcd, colorBuf, 0, 2);
    }
}

void LCD_ST7735_DrawPixel(LCD_Driver_t* lcd, uint8_t x, uint8_t y, uint16_t color)
{
    uint8_t colorBuf[2];

    // 1. Set the address window to a single pixel at coordinates (x, y).
    LCD_ST7735_SetAddressWindow(lcd, x, y, x, y);

    // 2. Split the 16-bit color into a 2-byte buffer (High byte then Low byte).
    colorBuf[0] = (uint8_t)(color >> 8);
    colorBuf[1] = (uint8_t)(color & 0xFF);

    // 3. Send that 2-byte buffer using LCD_ST7735_DataBuf.
    LCD_ST7735_DataBuf(lcd, colorBuf, 0, 2);
}

void LCD_ST7735_DrawChar(LCD_Driver_t* lcd, uint8_t x, uint8_t y, char c, uint16_t color, uint16_t bg)
{
    // 1. BOUNDARY CHECK: Characters range from ASCII 32 (' ') to 127 ('~').
    if (c < 32 || c > 127)
    {
        c = '?';
    }

    // 2. GET THE FONT DATA:
    const uint8_t *bitmap = font5x7[c - 32];

    // 3. OUTER LOOP: Iterate through the 5 columns (Width)
    for (uint8_t col = 0; col < 5; col++)
    {
        uint8_t line = bitmap[col];

        // b. INNER LOOP: Iterate through the 8 bits of this column (Height)
        for (uint8_t row = 0; row < 8; row++)
        {
            // i. Check if the lowest bit is a 1
            if (line & 0x01)
            {
                LCD_ST7735_DrawPixel(lcd, x + col, y + row, color);
            }
            else
            {
                LCD_ST7735_DrawPixel(lcd, x + col, y + row, bg);
            }
            // ii. Shift the 'line' variable right by 1 bit
            line >>= 1;
        }
    }

    // 4. CHARACTER SPACING: Draw 1-pixel gap vertical line at x-coordinate (x + 5) using 'bg'.
    for (uint8_t row = 0; row < 8; row++)
    {
        LCD_ST7735_DrawPixel(lcd, x + 5, y + row, bg);
    }
}

void LCD_ST7735_DrawString(LCD_Driver_t* lcd, uint8_t x, uint8_t y, const char *str, uint16_t color, uint16_t bg)
{
    // 1. While the current character in the string is not the null terminator ('\0'):
    while (*str != '\0')
    {
        // 2. Call LCD_ST7735_DrawChar at the current (x, y).
        LCD_ST7735_DrawChar(lcd, x, y, *str, color, bg);

        // 3. Increment 'x' by 6 pixels (5 for char width + 1 for spacing).
        x += 6;

        // 4. Move to the next character pointer in the string.
        str++;
    }
}

/******************Private functions**********************/
void LCD_ST7735_Cmd(LCD_Driver_t* lcd, uint8_t c) 
{
    GPIO_Clear(lcd->dcPort, lcd->dcPin);
    GPIO_Clear(lcd->csPort, lcd->csPin);
    
    SPI_TxByte(lcd->spi, c); // Changed from SPI_TxRxByte
    
    GPIO_Set(lcd->csPort, lcd->csPin);
}

void LCD_ST7735_Data(LCD_Driver_t* lcd, uint8_t d) 
{
    GPIO_Set(lcd->dcPort, lcd->dcPin);
    GPIO_Clear(lcd->csPort, lcd->csPin);
    
    SPI_TxByte(lcd->spi, d); // Changed from SPI_TxRxByte
    
    GPIO_Set(lcd->csPort, lcd->csPin);
}

void LCD_ST7735_CmdBuf(LCD_Driver_t* lcd, uint8_t *cmdBuf, uint8_t *rxDataBuf, uint32_t len)
{
    GPIO_Clear(lcd->dcPort, lcd->dcPin);
    GPIO_Clear(lcd->csPort, lcd->csPin);
    
    for (uint32_t i = 0; i < len; i++)
    {
        SPI_TxByte(lcd->spi, cmdBuf[i]);
    }
    
    GPIO_Set(lcd->csPort, lcd->csPin);
}

void LCD_ST7735_DataBuf(LCD_Driver_t* lcd, uint8_t *txDataBuf, uint8_t *rxDataBuf, uint32_t len)
{
    GPIO_Set(lcd->dcPort, lcd->dcPin);
    GPIO_Clear(lcd->csPort, lcd->csPin);
    
    for (uint32_t i = 0; i < len; i++)
    {
        SPI_TxByte(lcd->spi, txDataBuf[i]);
    }
    
    GPIO_Set(lcd->csPort, lcd->csPin);
}