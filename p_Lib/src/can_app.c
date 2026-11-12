#include "stm32g0b1xx.h" 
#include "can_app.h"      
#include "obd2.h" 


#define CAN_REQUEST_GAP_MS       20U //Pause between finishing one request and selecting another
#define CAN_RESPONSE_TIMEOUT_MS 150U //Allowed time after a submission for expected response
#define CAN_SUBMIT_TIMEOUT_MS   250U //Allowed time to keep trying to place a request when its transmit buffer is busy

/*
App's current Stage
Select -> choose the next req
Submit -> attempt to put it into the CAN controller
Wait_response -> Check for its expected response or a timeout
Gap -> allow a short interval before next request
*/

typedef enum
{
    CAN_APP_SELECT,
    CAN_APP_SUBMIT,
    CAN_APP_WAIT_RESPONSE,
    CAN_APP_GAP
}CAN_AppState_t;

/*
Identify which obd request function we need to call
i.e., PID req use Mode 01 and requirec a PID value
Stored-DTC and clear requests use separted service modes.
*/
typedef enum
{
    REQUEST_PID,
    REQUEST_STORED_DTCS,
    REQUEST_CLEAR
} RequestKind_t;

typedef struct
{
    RequestKind_t Kind; //Which Requst function to use.
    uint8_t Pid; //Used only for REQUEST_PID
    OBD2_ResponseType_t Response; //Which response counter to watch
} CAN_Request_t;

//Routine Polling Sequence
// Made it private to this source file, and the app cant change its
static const CAN_Request_t pollRequests[] =
{
    {REQUEST_PID, 0x0D, OBD2_RESPONSE_SPEED},
    {REQUEST_PID, 0x0C, OBD2_RESPONSE_RPM},
    {REQUEST_PID, 0x04, OBD2_RESPONSE_LOAD},
    {REQUEST_PID, 0x05, OBD2_RESPONSE_COOLANT},
    {REQUEST_PID, 0x01, OBD2_RESPONSE_STATUS},
    {REQUEST_PID, 0x00, OBD2_RESPONSE_SUPPORTED_PIDS},
    {REQUEST_STORED_DTCS, 0x00, OBD2_RESPONSE_STORED_DTCS}
};

#define POLL_REQUEST_COUNT \
    (sizeof(pollRequests) / sizeof(pollRequests[0]))
//sizeof returns returns the total size in bytes not the number of elements
//therefore if let a single CAN_REQUEST_t struct takes up 12 bytes (example)
//sizeof(pollRequests) = 84 bytes
//sizeof(pollRequests[0]) = 12 bytes 
//84 /  12 == 7

volatile CAN_AppStats_t canAppStats = {0};

//These variables retain their values between Update() calls 
static CAN_AppState_t state; 
static CAN_Request_t currentRequest;

static uint32_t stateStartedMs; //Starting time for the current submission attempt

//Expected-response counter value captured before submission
//ex, before req speed, counter = 25
// after a valid speed reply, counter = 26
//Why? as a changed counter will tell us another response of that type was processed by the receive interrupt
static uint32_t responseBaseline; 

static uint8_t pollIndex; //Index of the next routine request in the pollRequests[]

//one pending clear-request flag
static uint8_t clearPending;


void CAN_App_Init(uint32_t nowMs)
{
    //Start by selecting a request on the next Update call
    state = CAN_APP_SELECT; 

    stateStartedMs = nowMs;
    responseBaseline = 0;

    //Begin at the first entry in the polling table
    pollIndex = 0;
    
    //No user requested diagnostic clear is pending
    clearPending = 0;

    //Reset App Stats 
    canAppStats.Submitted = 0;
    canAppStats.Completed = 0;
    canAppStats.ResponseTimeouts = 0;
    canAppStats.SubmitTimeouts = 0;
    canAppStats.ClearCompleted = 0;

}

void CAN_App_RequestClear(void)
{
    //Record the request and return immediately
    clearPending = 1U;
}

void CAN_App_Update(uint32_t nowMs)
{
    //Execute only the case matching our current state.
    //Changing "state" does not immediately run the next case.
    //the break exits the switch, the next Update()call handles the new state

    switch (state)
    {
        case CAN_APP_SELECT:
        {
            //A pending clear takes priority over selecting another routine polling request
            if(clearPending != 0)
            {
                currentRequest.Kind = REQUEST_CLEAR;
                currentRequest.Pid = 0U;
                currentRequest.Response = OBD2_RESPONSE_CLEAR;

                clearPending = 0;
            }
            else
            {
                //copy the next routine request from the table
                currentRequest = pollRequests[pollIndex];

                //Increase and wrap back after last
                pollIndex++;
                if(pollIndex >= POLL_REQUEST_COUNT)
                {
                    pollIndex = 0;
                }

                
            }
            //start the time allowence for submission attempts 
            stateStartedMs = nowMs;
            state = CAN_APP_SUBMIT;
            
            break;
        }
        case CAN_APP_SUBMIT:
        {
            uint8_t submitted;

            /*
            Briefly prevent interrupts from running between 
            reading the response counter and submitting

            This keeps those two software operations together.
            It does not prevent CAN hardware receiving frames.
            
            Save the previous mask so we restore the Original interrupt 
            state rather thatn always enabling IRQs

            We will keep this section short as it uses FDCAN_Transmit()
            which returns without waiting
                */
            uint32_t previousMask = __get_PRIMASK();
            __disable_irq();

            responseBaseline = OBD2_GetResponseCount(currentRequest.Response);
            
            //Build and Submit the selected kind of OBD request.
            switch (currentRequest.Kind)
            {
            case REQUEST_CLEAR:
                submitted = OBD2_RequestClearDiagnostics();
                break;
            
            case REQUEST_STORED_DTCS:
                submitted = OBD2_RequestStoredDTCs();
                break;
            
            default:
                submitted = OBD2_RequestPID(currentRequest.Pid);
                break;
            }
            __set_PRIMASK(previousMask);

            //Once interrupts are restored, a fast response may already
            //update its counter. That is fine: the baseline was captured before submission
            if(submitted != 0)
            {
                canAppStats.Submitted++;

                //start timing the response wait.
                stateStartedMs = nowMs;
                state = CAN_APP_WAIT_RESPONSE;

            }
            else if ((uint32_t)(nowMs - stateStartedMs) >= CAN_SUBMIT_TIMEOUT_MS)
            {
                //The buffer stayed busy for too long 
                //Record failure and move on
                canAppStats.SubmitTimeouts++;
                stateStartedMs = nowMs;
                state = CAN_APP_GAP;
            }

            //if submission failed but time remains, leave state unchanged, 
            //a Later Update() call tries again
            //No retry loop.

            break;
        }
        
         case CAN_APP_WAIT_RESPONSE:
        {
            //CAN receive interrupt update these counters only afte
            //the obd parser validates a response.

            uint32_t responseCount = OBD2_GetResponseCount(currentRequest.Response);

            if(responseCount != responseBaseline)
            {
                //A new response of the expected type arrived
                canAppStats.Completed++;

                if(currentRequest.Kind == REQUEST_CLEAR)
                {
                    canAppStats.ClearCompleted++;
                }

                //Begin interval before the next request
                stateStartedMs = nowMs;
                state = CAN_APP_GAP;
            }
            else if((uint32_t)(nowMs - stateStartedMs) >=
                     CAN_RESPONSE_TIMEOUT_MS)
            {
                //no expected response was observed in time
                canAppStats.ResponseTimeouts++;

                stateStartedMs = nowMs;
                state = CAN_APP_GAP;
            }

            break;
        }
        
        case CAN_APP_GAP:
        {
            //Unsigned subtraction measures elapsed time
            //and handles millisecond-counter rollover 
            //for intervals shorter than one complete counter wrap
            //CHECKS TIME
            if((uint32_t)(nowMs- stateStartedMs)>= CAN_REQUEST_GAP_MS)
            {
                state = CAN_APP_SELECT;
            }
            break;

            default:
            {
                //Defensive fallback for an unexpected state value.
                //Restart selection on the next Update() call
                //This resets applications flow only. it does not reset the CAN peripheral.

                stateStartedMs = nowMs;
                state = CAN_APP_SELECT;

                break;
            }

        }

       
    
    }
}