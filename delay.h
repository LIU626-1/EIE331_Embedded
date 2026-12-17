#ifndef DELAY_H_
#define DELAY_H_

#include <stdint.h>

void Delay_Init(uint32_t systemClockHz);
void Delay_Us(uint32_t microseconds);
void Delay_Ms(uint32_t milliseconds);

#endif
