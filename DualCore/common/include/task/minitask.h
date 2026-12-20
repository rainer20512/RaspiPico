/**
  ******************************************************************************
  * @file    "minitask.h" 
  * @author  Rainer
  * @brief   Definition of all used devices. 
  * 
  * The selection of all neccessary devices is done by #ifdef'ing or #undef'ing
  * specific entries. If defining one element, there may be subortinated
  * configuration itme, that have to be defined/undefined, too.
  * Check the corresponding ifdef-Block
  *
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef __MINITASK_H
#define __MINITASK_H

#include "config/config.h"

#ifdef __cplusplus
 extern "C" {
#endif

/* 
 * every bit in the task-variable specifies a specfic task to be performed
 * the enumeration should be don with decreasing priorities, ie. bit 0 has
 * the highest priority and will be handled first, whilst bit31 has the 
 * lowest priority and will be handled last
 */

#define TASK_TMR              0
#define TASK_IPC0             1
#define TASK_IPC1             2
#define TASK_RTC              4
#define TASK_FSM              5
#define TASK_PERIODIC         6
#define TASK_XML              7
/* COP***** 027 *****
 * debug input/output before LVGL: a long lv_timer_handler call must not
 * delay console response and debug output (the scheduler restarts with the
 * lowest task number after every task)
 */
//COP***** 027 *****
#define TASK_COM              8
//COP***** 027 *****
#define TASK_LOG              9
//COP***** 027 *****
#define TASK_LVGL0            10
//COP***** 027 *****
#define TASK_LVGL1            11

/* functtion prototypes of Init and Run functions of task */
/* both will be passed the task number as parameter       */
typedef bool ( *MiniTaskInitFn ) ( void );
typedef void ( *MiniTaskRunFn  ) ( uint32_t );

/* public functions ---------------------------------------------------------*/
bool TaskIsRunableTask  (void);

#if DEBUG_MODE > 0
    void TaskRegisterTask ( MiniTaskInitFn i, MiniTaskRunFn r, uint32_t num, int32_t profilerID, const char *Name );
    void TaskDumpList     (void);
    extern bool bAllowStop;         /* flag variable to inhibit stop by command ( only in debug mode ) */
#else
    void TaskRegisterTaskShort ( MiniTaskInitFn, MiniTaskRunFn, uint32_t num, int32_t PrID);
    #define TaskRegisterTask(i,r,n,d,a)     TaskRegisterTaskShort(i,r,n,d)
    #define TaskDumpList()
#endif
void TaskInitAll        ( void );
void TaskRunAll         ( void );
void TaskNotify         ( uint32_t num );


#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* __MINITASK_H */
