/*
 * taskstats.h
 *
 * Created: 3/22/2021 1:14:26 PM
 *  Author: Sofian
 */ 


#ifndef TASKSTATS_H_
#define TASKSTATS_H_

#include <stddef.h>

/* Write the task table. Never writes more than xBufferLen bytes (end byte
 * included). A full buffer ends with a "..." line. */
void taskStats( char * pcWriteBuffer, size_t xBufferLen );

/* Write the system statistics. Same length rule as taskStats(). */
void systemStats( char * pcWriteBuffer, size_t xBufferLen );

void vRegisterTaskStats_CLICommands( void );

#endif /* TASKSTATS_H_ */