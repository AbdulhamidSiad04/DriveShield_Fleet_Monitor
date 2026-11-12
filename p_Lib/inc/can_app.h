#ifndef CAN_APP_H
#define CAN_APP_H

#include <stdint.h>

//Stats for the purpose to observe CAN App
//These counters describe different stages of a request.
//*A submitted request is not necessarily a completed request.
typedef struct
{
  uint32_t Submitted; //Number of requests accepted into the CAN controller's transmit buffer
  uint32_t Completed; //The requests for which we observed a new valid response
  uint32_t ResponseTimeouts; //Requests were submitted, but the expected response was not observed within the response timeout.
  uint32_t SubmitTimeouts; //Requests not submitted within allowed time because transmit buffer remained busy.
  uint32_t ClearCompleted; //Diagnostic-clear requests that received a valid Mode 04 positive response.(these are also included in Completed)
}CAN_AppStats_t;

extern volatile CAN_AppStats_t canAppStats;

/**
 * @brief 
 * Initialize the application state and reset its counters.
 * 
 * Call it once during startup, before CAN_App_Update()
 * @param nowMs is the current SysTick millisecond count
 */
void CAN_App_Init(uint32_t nowMs);

/**
 * @brief 
 * Advance the CAN Application by one small step
 * 
 * Call repeadtedly from the main loop
 * 
 * @param nowMs is the current SysTick millisecond count
 */
void CAN_App_Update(uint32_t nowMs);

/**
 * @brief 
 * Record that the user wants to clear diagnostics.
 * This does not immediately transmit a CAN frame.
 * The FSM selects the clear request at its next selection
 * opportunity, ahead of the next routine polling request.
 * 
 * Call from main-loop code, not an interrupt handler.
 */
void CAN_App_RequestClear(void);
#endif