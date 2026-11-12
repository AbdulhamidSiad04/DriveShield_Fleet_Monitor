#ifndef DEBUG_OUTPUT_H
#define DEBUG_OUTPUT_H

#include <stdint.h>

/**
 * @brief 
 * Prepare the periodic debug output
 * Call after UART initialization
 * @param nowMs 
 */
void DebugOutput_Init(uint32_t nowMs);

/**
 * @brief 
 * Send at most one byte if UART is ready
 * Prepare a new report approximately once per second.
 * 
 * Call repeatedly from main, never from an interrupt.
 * @param nowMs 
 */
void DebugOutput_Update(uint32_t nowMs);

void PrintDiagnostics(void);

#endif