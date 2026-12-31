/*
 * types.h
 *
 * Created: 3/16/2021 3:53:46 PM
 *  Author: Sofian
 */ 


#ifndef TYPES_H_
#define TYPES_H_

#include <stdint.h>

/****************** CONTROL *******************/
typedef enum
{
    command_OFF                 =   1   ,
    command_STANDBY             =   2   ,
    command_ON                  =   3   ,   // STANDBY -> ON: the CM7 voltage loop runs (was TRIGON, from AGPS)
    command_INTERLOCK           =   4   ,
    command_RESET               =   5   ,
    command_START_LOGGER        =   6   ,
    command_STOP_LOGGER         =   7   ,
    command_LOAD_PARAMETERS     =   8   ,   // load the selected parameter set (PARAMS_SET) and make it the active set
    command_SAVE_PARAMETERS     =   9   ,   // save the live parameters into the selected parameter set
    command_CALIBRATE_ADC       =   10  ,
    command_CALIBRATE_ADC_FIRMWARE = 11,
    command_CONTROL_REMOTE      =   12  ,
    command_CONTROL_LOCAL       =   13  ,
    command_OSCILLOSCOPE_ENABLE =   14  ,
    command_OSCILLOSCOPE_ARM    =   15  ,
    command_OSCILLOSCOPE_STOP   =   16  ,
    command_OSCILLOSCOPE_DISABLE=   17  ,
    command_ADC_CONFIGURE       =   18  ,   // program the AD7606C from the AD7606_* parameters
    command_ADC_RESTORE_DEFAULTS=   19  ,   // AD7606_* parameters back to the compiled defaults
    command_FIRMWARE_APPLY      =   20  ,   // install the staged firmware image: copy into the inactive bank, swap, reset (OFF or INTERLOCK)
    command_FIRMWARE_ROLLBACK   =   21  ,   // swap back to the image in the inactive bank, reset (OFF or INTERLOCK)
    command_SET_TIME            =   22  ,   // copy RTC_SET_TIME (UTC, UNIX s) into the RTC (all states)
    command_RESET_FIRMWARE      =   255
}sys_command_t;

// Why a command is refused. The reply to a system command has this number in its value
// field, with the status SYS_COMMAND_ERROR. machine_refusal_text() gives the text.
// Clients use the numbers: do not change them, add new ones at the end.
typedef enum
{
    refusal_NONE            = 0 ,   // the command is accepted
    refusal_STATE           = 1 ,   // not permitted in this machine state
    refusal_INTERLOCK       = 2 ,   // an interlock is active
    refusal_ANA_BOARD       = 3 ,   // the ANA board does not answer, or is not set up
    refusal_ADC_WORK        = 4 ,   // an ADC calibration or an ADC setup runs
    refusal_PS              = 5 ,   // the PS task does not permit it: PS_STATUS gives the reason
    refusal_LOAD            = 6 ,   // a Load of the parameters runs
    refusal_UPDATE          = 7 ,   // a firmware download or installation runs
    refusal_PARAMETERS      = 8 ,   // the parameters do not permit it (ADC settings, ADC rate)
    refusal_STORE_BUSY      = 9 ,   // the parameter store does other work
    refusal_STORE_OFFLINE   = 10,   // the parameter flash does not answer
    refusal_NO_IMAGE        = 11,   // no firmware image to install or to go back to
    refusal_CLOCK           = 12,   // the time is not valid, or the clock does not run
    refusal_NO_PLACE        = 13,   // the queue of a task is full: try again
    refusal_NOT_AVAILABLE   = 14,   // this firmware does not have the command
    refusal_NO_ANSWER       = 15    // the Machine task did not answer in time: it can do the command later
} refusal_t;

/****************** MACHINE *******************/
// Messages to the task (task_message.h)
typedef enum
{
    // Commands of the interfaces: machine_command(). The value is the task that waits for the answer, or 0
    machine_message_GO_TO_STANDBY            ,
    machine_message_GO_TO_ON                 ,   // STANDBY -> ON: the voltage loop runs
    machine_message_GO_TO_OFF                ,
    machine_message_RESET                    ,   // operator Reset
    machine_message_SET_SOFT_INTERLOCK       ,   // the Supervisor sets the interlock
    machine_message_CALIBRATE_ADC_CHIP       ,   // command 10
    machine_message_CALIBRATE_ADC_FIRMWARE   ,   // command 11
    machine_message_CONFIGURE_ADC            ,   // command 18, and the ANA18b task after a power loss of the ANA board
    machine_message_LOAD_PARAMETERS          ,   // command 8: load the selected parameter set
    machine_message_INSTALL_FIRMWARE         ,   // command 20: install the staged firmware
    machine_message_ROLL_BACK_FIRMWARE       ,   // command 21: go back to the other firmware
    machine_message_COMMANDS                 ,   // the number of commands
    // Messages of the other tasks
    machine_message_SUPERVISOR_INTERLOCK_SET ,   // Supervisor: an interlock is set, the STOP_LOOP is sent
    machine_message_PS_START_REFUSED         ,   // PS task: the loop did not start
    machine_message_SUPERVISOR_RESET_DONE    ,   // Supervisor: its Reset is done, and no interlock is there
    machine_message_POLL                         // 10 Hz: a sign of life
} machine_message_t;

// state of task
typedef enum
{
    // Other numbers were states of AGPS. Do not use them again.
    machine_state_OFF       = 0     ,   // power supply is off
    machine_state_STANDBY   = 3     ,   // ready: no interlock, the voltage loop is off; ON starts it
    machine_state_ON        = 4     ,   // the CM7 voltage loop runs (was TRIGON, from AGPS; this is not a triggered system)
    machine_state_INTERLOCK = 20    ,   // an interlock is active, the loop is off
    machine_state_UNDEFINED = 999   ,   // for catching things that should not happen

    machine_state_dummy     = 0xFFFFFFFF // this is included to make sure enum is 32 bit instead of 8 bit 
} machine_state_t;

// state of control (remote / local)
typedef enum
{
    control_mode_REMOTE = 0,   
    control_mode_LOCAL  = 1,
    control_mode_dummy  = 0xFFFFFFFF        
} control_mode_t;

/****************** SUPERVISOR *******************/
// Messages to the task (task_message.h)
typedef enum
{
    supervisor_message_RESET              ,
    supervisor_message_SET_SOFT_INTERLOCK ,
    supervisor_message_POLL                   // 100 Hz: check the interlocks and the warnings
} supervisor_message_t;

// state of task
typedef enum
{
    supervisor_state_OK        = 1  ,
    supervisor_state_INTERLOCK = 20 ,

    supervisor_state_dummy     = 0xFFFFFFFF // this is included to make sure enum is 32 bit instead of 8 bit 
} supervisor_state_t;

// Interlocks
// TODO: Fix the interlock order
#define NO_INTERLOCKS                   (uint32_t)0
// Bits 5-9 and 11 were interlocks that could never trip. Do not use them again:
// a stored INTERLOCKS_MASK can disable them (bit 9 by default).
#define EXTERNAL_INTERLOCK_BIT          (uint32_t)(1 << 0) // reserved: checked only with PS_PINS_ASSIGNED
#define I_PS_INTERLOCK_BIT              (uint32_t)(1 << 1)
#define V_PS_INTERLOCK_BIT              (uint32_t)(1 << 2)
#define PS_PS_FAULT_INTERLOCK_BIT       (uint32_t)(1 << 13) // reserved: checked only with PS_PINS_ASSIGNED, or by the PS task
#define SOFT_INTERLOCK_BIT              (uint32_t)(1 << 15)
// New interlocks use the bits above 15, so no old number gets a new meaning (spec interlock_review, IR10)
#define ANA_BOARD_INTERLOCK_BIT         (uint32_t)(1 << 16) // ANA board: no answer for the time ANA_FAULT_TIME, or it lost its power (ANA_I2C_STATUS)
#define ADC_STOPPED_INTERLOCK_BIT       (uint32_t)(1 << 17) // the ADC readings stopped, or CM7 stopped its outputs because of it
#define ADC_SETUP_INTERLOCK_BIT         (uint32_t)(1 << 18) // the ADC setup failed, or its settings are not valid (ADC_CONFIG_STATUS)
#define MEAS_INVALID_INTERLOCK_BIT      (uint32_t)(1 << 19) // V_PS_MEAS, V_DC_LINK or I_PS_MEAS is not a finite number
#define DC_LINK_LOW_INTERLOCK_BIT       (uint32_t)(1 << 20) // V_DC_LINK below DC_LINK_LOW_INTERLOCK_VAL in ON
#define DC_LINK_HIGH_INTERLOCK_BIT      (uint32_t)(1 << 21) // V_DC_LINK above DC_LINK_HIGH_INTERLOCK_VAL
#define ANA_TEMP_INTERLOCK_BIT          (uint32_t)(1 << 22) // ANA_TEMPERATURE above ANA_TEMP_INTERLOCK_VAL
#define CM7_STOPPED_INTERLOCK_BIT       (uint32_t)(1 << 23) // the CM7 main loop stopped, or CM7 did not turn its outputs off
#define CM4_STOPPED_INTERLOCK_BIT       (uint32_t)(1 << 24) // CM7 turned its outputs off because the Supervisor stopped for a time
#define DEFAULT_PARAMS_INTERLOCK_BIT    (uint32_t)(1 << 25) // the boot used the default parameters; one Reset accepts them
#define SIGNAL_INTERLOCK_BIT            (uint32_t)(1 << 26) // V_PS_MEAS did not agree with duty x V_DC_LINK: the V_PS or the DC link signal is lost

// The interlocks that this firmware checks: a mask that disables one of them
// gives a warning. Add each new interlock here.
#define CHECKED_INTERLOCKS              (I_PS_INTERLOCK_BIT | V_PS_INTERLOCK_BIT | SOFT_INTERLOCK_BIT | \
                                         ANA_BOARD_INTERLOCK_BIT | ADC_STOPPED_INTERLOCK_BIT | \
                                         ADC_SETUP_INTERLOCK_BIT | MEAS_INVALID_INTERLOCK_BIT | \
                                         DC_LINK_LOW_INTERLOCK_BIT | DC_LINK_HIGH_INTERLOCK_BIT | \
                                         ANA_TEMP_INTERLOCK_BIT | CM7_STOPPED_INTERLOCK_BIT | \
                                         CM4_STOPPED_INTERLOCK_BIT | DEFAULT_PARAMS_INTERLOCK_BIT | \
                                         SIGNAL_INTERLOCK_BIT)

// Warnings
#define NO_WARNINGS                     (uint32_t)0
// Bits 0-4 were warnings of another product, never set. Do not use them again.
#define PARAMS_RESTORED_WARNING_BIT     (uint32_t)(1 << 5)  // a stored copy was damaged or rejected; an older good copy (or the defaults) was used
#define PARAMS_DEFAULTS_WARNING_BIT     (uint32_t)(1 << 6)  // no usable stored parameters; running on defaults
#define PARAMS_STORE_FAULT_WARNING_BIT  (uint32_t)(1 << 7)  // the QSPI flash failed (absent, wrong ID, write or verify error)
#define ANA_I2C_WARNING_BIT             (uint32_t)(1 << 8)  // ANA board I2C was not OK (ANA_I2C_STATUS 1, 3 or 4); latched: only Reset clears it
#define FW_UPDATE_WARNING_BIT           (uint32_t)(1 << 9)  // a firmware install failed (FW_UPDATE_ERROR); latched: only Reset clears it
#define CRASH_RECORD_WARNING_BIT        (uint32_t)(1 << 10) // the last run ended in a crash (FW:CRASH, crash_record.h); latched: only Reset clears it
#define MALLOC_FAILED_WARNING_BIT       (uint32_t)(1 << 11) // a pvPortMalloc() failed (sys-stats); latched: only Reset clears it
#define ANA_TEMP_WARNING_BIT            (uint32_t)(1 << 12) // only the ANA board temperature sensor does not answer (ANA_I2C_STATUS 2); latched: only Reset clears it
#define TIMING_REFUSED_WARNING_BIT      (uint32_t)(1 << 13) // CM7 refused a PWM or ADC timing parameter and uses the default; latched: only Reset clears it
#define INTERLOCK_OFF_WARNING_BIT       (uint32_t)(1 << 14) // INTERLOCKS_MASK disables an interlock; latched: only Reset clears it
#define DC_LINK_LOW_WARNING_BIT         (uint32_t)(1 << 15) // V_DC_LINK below DC_LINK_LOW_WARNING_VAL in ON; latched: only Reset clears it
#define DC_LINK_HIGH_WARNING_BIT        (uint32_t)(1 << 16) // V_DC_LINK above DC_LINK_HIGH_WARNING_VAL; latched: only Reset clears it
#define ANA_TEMP_HIGH_WARNING_BIT       (uint32_t)(1 << 17) // ANA_TEMPERATURE above ANA_TEMP_WARNING_VAL; latched: only Reset clears it
#define CONTROL_LOST_WARNING_BIT        (uint32_t)(1 << 18) // the client in control left or was lost in ON (the machine stayed ON); latched: only Reset clears it
#define SETPOINT_LIMITED_WARNING_BIT    (uint32_t)(1 << 19) // V_PS_SETPOINT was outside V_PS_SETPOINT_MIN to V_PS_SETPOINT_MAX (a Load, or a change of the range): the limit is used; latched: only Reset clears it
#define PS_LIMITED_WARNING_BIT          (uint32_t)(1 << 20) // the loop could not follow the setpoint for the time V_PS_LIMITED_TIME; latched: only Reset clears it

// Power supply status bits: PS_STATUS (spec ps_task). Bits 0-15 show the
// present condition, bits 16-31 are faults that stay until the operator Reset.
#define PS_STATUS_LOOP_ON_BIT           (uint32_t)(1 << 0)  // the voltage loop runs on CM7
#define PS_STATUS_OUTPUTS_ON_BIT        (uint32_t)(1 << 1)  // the power stage switches (HRTIM outputs enabled)
#define PS_STATUS_MEAS_VALID_BIT        (uint32_t)(1 << 2)  // readings arrive, are numbers, and show the real inputs
#define PS_STATUS_STARTING_BIT          (uint32_t)(1 << 3)  // the loop started and did not reach the setpoint yet
#define PS_STATUS_AT_SETPOINT_BIT       (uint32_t)(1 << 4)  // error below V_PS_ERROR_LIMIT and duty not at a limit
#define PS_STATUS_LIMITED_BIT           (uint32_t)(1 << 5)  // the loop runs, but it cannot follow the setpoint
#define PS_STATUS_DUTY_MIN_BIT          (uint32_t)(1 << 6)  // duty at its minimum
#define PS_STATUS_DUTY_MAX_BIT          (uint32_t)(1 << 7)  // duty at its maximum
#define PS_STATUS_WAVEFORM_BIT          (uint32_t)(1 << 8)  // a waveform runs: bits 3, 4 and 5 are not used
#define PS_STATUS_DC_LINK_LOW_BIT       (uint32_t)(1 << 9)  // V_DC_LINK below DC_LINK_LOW_INTERLOCK_VAL
#define PS_STATUS_FAULT_V_PS_BIT        (uint32_t)(1 << 16) // over-voltage, in one of the two directions
#define PS_STATUS_FAULT_I_PS_BIT        (uint32_t)(1 << 17) // over-current, in one of the two directions
#define PS_STATUS_FAULT_INVALID_BIT     (uint32_t)(1 << 18) // a measured value was not a number
#define PS_STATUS_FAULT_DC_LOW_BIT      (uint32_t)(1 << 19) // the DC link was too low in ON
#define PS_STATUS_FAULT_DC_HIGH_BIT     (uint32_t)(1 << 20) // the DC link was too high
#define PS_STATUS_FAULT_SIGNAL_BIT      (uint32_t)(1 << 21) // V_PS did not agree with duty x V_DC_LINK: lost signal

// Digital Inputs
#define PS_FLT_MON_BIT                  (uint32_t)0x00000100
#define PS_INTERLOCK_MON_BIT            (uint32_t)0x00000200
#define PS_MAINS_MON_BIT                (uint32_t)0x00000400
#define PS_CC_CV_MON_BIT                (uint32_t)0x00000800
#define PS_ON_MON_BIT                   (uint32_t)0x00001000

#define VAC_INTERLOCK_BIT               (uint32_t)0x00010000

/****************** LOGGER *******************/
// Commands that can be sent to the task using the notifications
typedef enum
{
    logger_message_START                ,   // start log
    logger_message_STOP                 ,   // stop log
    logger_message_INTERLOCK            ,   // stop log after 1/4 of the log buffer
    logger_message_OSCILLOSCOPE_ENABLE  ,   // run the logger in oscilloscope mode
    logger_message_OSCILLOSCOPE_ARM     ,   // start logging in oscilloscope mode and wait for trigger even to occur
    logger_message_OSCILLOSCOPE_STOP    ,   // disable the the trigger waiting procedure
    logger_message_OSCILLOSCOPE_DISABLE ,   // disable the the trigger waiting procedure
    logger_message_RESET                ,
    logger_message_POLL                     // add reading
} logger_message_t;

// state of logger
typedef enum
{
    logger_state_OFF                    ,   // logger stopped and ready to start
    logger_state_ON                     ,   // logger running
    logger_state_POSTMORTEM             ,   // logger interlocked and will automatically go to IDLE after one quarter of the buffer
    logger_state_OSCILLOSCOPE_OFF       ,   // logger switched to oscilloscope mode
    logger_state_OSCILLOSCOPE_ON        ,   // logger running in oscilloscope mode waiting for trigger event to occur
    logger_state_OSCILLOSCOPE_TRIGERRED ,   // logger triggered while running in osciloscope mode
    logger_state_OSCILLOSCOPE_FINISHED  ,   // logger triggered while running in osciloscope mode
    logger_state_INTERLOCK  = 20        ,   // logger finished after interlock event
    logger_state_UNDEFINED  = 999       ,   // for catching things that should not happen

    logger_state_dummy      = 0xFFFFFFFF // this is included to make sure enum is 32 bit instead of 8 bit 
} logger_state_t;

// enum to define oscilloscope triggering direction
enum oscilloscope_trig_dir
{
    OSCILLOSCOPE_RISING_EDGE_TRIG   = 0,
    OSCILLOSCOPE_FALLING_EDGE_TRIG  = 1
};

/****************** LOG DUMP *******************/
// state of log dump task
typedef enum
{
    log_dump_WAITING_CONNECTION         ,   // logger stopped and ready to start
    log_dump_CONNECTED                  ,   // logger running
    log_dump_DUMPING                    ,   // logger interlocked and will automatically go to IDLE after one quarter of the buffer
    log_dump_UNDEFINED      = 999   ,   // for catching things that should not happen

    log_dump_dummy          = 0xFFFFFFFF // this is included to make sure enum is 32 bit instead of 8 bit 
} log_dump_state_t;

/****************** ADC CALIBRATION *******************/
// Only the Machine task sends these messages (spec task_messages, S6)
typedef enum
{
    ana18b_message_CALIBRATE_ADC_CHIP     ,   // AD7606C offset/gain trims (system command 10)
    ana18b_message_CALIBRATE_ADC_FIRMWARE ,   // firmware ADC_OFFSET/ADC_GAIN fine calibration (system command 11)
    ana18b_message_CONFIGURE_ADC              // program the AD7606C from the AD7606_* parameters (no calibration)
} ana18b_message_t;

/****************** FIRMWARE UPDATE *******************/
// Messages to the task (task_message.h)
typedef enum
{
    fw_update_message_INSTALL_FIRMWARE   ,   // install the staged image (command 20); the Machine checked the state
    fw_update_message_ROLL_BACK_FIRMWARE ,   // swap back to the inactive bank (command 21); the Machine checked the state
    fw_update_message_CLIENT_CONNECTED       // a client connected to the update port. Only one waits
} fw_update_message_t;

/****************** PARAMETER STORE *******************/
// Messages to the task (task_message.h)
typedef enum
{
    flash_store_message_SAVE_PARAMETERS     ,   // write the snapshot taken by flash_store_request_save() to the selected set
    flash_store_message_LOAD_PARAMETERS     ,   // load the selected set and make it the active set
    flash_store_message_DO_FIRMWARE_REQUEST ,   // firmware update request (flash_store_fw_*): stage, read or record
    flash_store_message_SAVE_HISTORY            // new events of the interlocks and warnings (event_history.c)
} flash_store_message_t;

// What the parameter store last did (PARAMS_STORE_STATUS register).
// Spec: Documents_Tools/specs/Done/parameter_sets_qspi/parameter_sets_qspi.md, section 3.8
typedef enum
{
    flash_store_status_IDLE         = 0,
    flash_store_status_BUSY         = 1,    // a save or load is in progress
    flash_store_status_SAVED        = 2,    // the last save was written and verified
    flash_store_status_UNCHANGED    = 3,    // the last save matched the stored set; nothing written
    flash_store_status_LOADED       = 4,    // the active set was loaded (boot or Load Parameters)
    flash_store_status_RESTORED     = 5,    // the set's newest copy was damaged or rejected; its older good copy was loaded
    flash_store_status_DEFAULTS     = 6,    // boot: the active set is empty or unusable (or factory reset); running on defaults
    flash_store_status_REFUSED      = 7,    // the last request was refused (busy, machine state, empty set)
    flash_store_status_FAILED       = 8,    // the last write or read failed; the previous copies are intact
    flash_store_status_OFFLINE      = 9,    // the QSPI flash did not initialise; nothing can be stored

    flash_store_status_dummy        = 0xFFFFFFFF
} flash_store_status_t;

/****************** Power Supply *******************/
// Messages to the task (task_message.h)
typedef enum
{
    ps_message_POLL          ,   // 100 Hz: judge the power supply
    ps_message_START_LOOP    ,   // start the voltage loop. If it does not start: PS_START_REFUSED to the Machine
    ps_message_STOP_LOOP     ,   // stop the voltage loop. Never refused
    ps_message_RESET         ,   // operator Reset: forget the faults, then check again
    ps_message_COPY_SETTINGS     // a setting changed: copy the settings for CM7. Only one waits
} ps_message_t;

// state of task (spec ps_task, PT4); 0 is also the value before the task runs
typedef enum
{
    ps_state_NOT_READY  = 0 ,   // loop off, a start is not permitted: no valid readings, or the DC link is too low
    ps_state_READY      = 1 ,   // loop off, the power supply can start
    ps_state_RUNNING         = 2 ,   // the voltage loop runs
    ps_state_FAULT      = 3 ,   // a measured value was outside a limit (PS_STATUS_FAULT_*); until the operator Reset

    ps_state_dummy      = 0xFFFFFFFF // this is included to make sure enum is 32 bit instead of 8 bit
} ps_state_t;

#endif /* TYPES_H_ */
