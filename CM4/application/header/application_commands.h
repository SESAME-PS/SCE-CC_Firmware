/*
 * application_commands.h
 *
 * Created: 11/8/2018 10:37:13 AM
 *  Author: Sofian.jafar
 */ 


#ifndef APPLICATION_COMMANDS_H_
#define APPLICATION_COMMANDS_H_

#include <stdbool.h>
#include "apptypes.h"

#include "datastream.h"

void vRegisterApplicationCLICommands( void );

bool processSysCommand(sys_command_t command, uint32_t value, reply_t *reply);

#endif /* APPLICATION_COMMANDS_H_ */
