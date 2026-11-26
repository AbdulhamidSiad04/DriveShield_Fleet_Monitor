#ifndef DS_STORE_SD_H
#define DS_STORE_SD_H
#include "ds_store.h"

/**
 * @brief Returns callbacks connecting the record store to the mapped SD file.
 * BacklogPort_Prepare must already have succeeded. This does not mount FatFs.
 * The adapter uses the existing SystemTime_GetMs clock for transfer deadlines.
 */
const DS_BlockIO *DS_StoreSD_GetIO(void);
#endif
