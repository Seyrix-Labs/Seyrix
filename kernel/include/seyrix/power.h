#ifndef SEYRIX_POWER_H
#define SEYRIX_POWER_H
#include <stdbool.h>
void power_status(void);
bool power_storage_sync(void);
void power_storage_status(void);
int power_request(bool shutdown,bool firmware);
#endif
