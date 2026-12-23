#ifndef COMMUTATION_LOG_H
#define COMMUTATION_LOG_H

#include <stdint.h>
extern volatile uint16_t g_commutationAngleRaw;

void CommutationLog_Record(uint16_t angle);
void CommutationLog_Finish(void);
/* Called only by the SPI1 owner, Net_Task. */
void CommutationLog_Poll(void);

#endif
