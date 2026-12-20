/* Host test replacement for system/ipc_msg.h: only IPC_Busy is used by the XML part */
#ifndef __IPC_MSG_H
#define __IPC_MSG_H
#include <stdbool.h>
bool IPC_Busy ( void );
#endif
