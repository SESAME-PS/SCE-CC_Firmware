/*
 * types.h
 *
 * Created: 3/16/2021 3:53:46 PM
 *  Author: Sofian
 */ 


#ifndef TYPES_H_
#define TYPES_H_

#include <stdint.h>

/****************** TCP Datastream *******************/
enum datastream_inputType
{
    SYS_COMMAND         = 0,
    READ_REGISTER       = 1,
    WRITE_REGISTER      = 2,
    READ_PARAMETER      = 3,
    WRITE_PARAMETER     = 4,
    CONTROL_INTERFACE   = 5
};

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

typedef enum
{
    control_UNDECIDED       = 0,
    control_TCP_CLI         = 1,
    control_TCP_DATASTREAM  = 2,
    control_UDP_DATASTREAM  = 3,
    control_USB             = 4
}control_interface_t;

/****************** MACHINE *******************/
// Messages that can be sent to the task using the notifications
typedef enum
{
    machine_message_STANDBY     ,   // set PS ON
    machine_message_ON          ,   // STANDBY -> ON: the voltage loop runs
    machine_message_OFF         ,   // set PS OFF
    machine_message_REMOTE      ,   // set PS in remote mode
    machine_message_LOCAL       ,   // set PS in local mode
    machine_message_INTERLOCK   ,   // set PS to Interlock state
    machine_message_RESET       ,   // reset the state to off
    machine_message_POLL            // poll inputs to check PS status
} machine_message_t;
// message size
#define xmachine_message_SIZE   ( sizeof(machine_Command_t) )

// state of task
typedef enum
{
    machine_state_OFF               ,   // power supply is off
    machine_state_RAMPINGUP         ,   // AGPS is transitioning from OFF to STANDBY and has not reached desired AG Current
    machine_state_RAMPINGDN         ,   // AGPS is transitioning to OFF and has not reached desired AG Current
    machine_state_STANDBY           ,   // ready: no interlock, the voltage loop is off; ON starts it
    machine_state_ON                ,   // the CM7 voltage loop runs (was TRIGON, from AGPS; this is not a triggered system)
    machine_state_RESET             ,   // a transient state between states
    machine_state_LOCAL             ,   // AGPS power supplies are being controller locally
    machine_state_TIMEOUT   = 10    ,   // time-out event after state transition, it means one of the power supplies is not responding
    machine_state_INTERLOCK = 20    ,   // AGPS interlocked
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
// Messages that can be sent to the task using the notifications
typedef enum
{
    supervisor_message_RESET            ,
    supervisor_message_SOFT_INTERLOCK   ,
    supervisor_message_POLL         // poll inputs to check PS status
} supervisor_message_t;
// message size
#define xsupervisor_message_SIZE   ( sizeof(supervisor_Command_t) )

// state of task
typedef enum
{
    supervisor_state_ON        = 1  ,
    supervisor_state_INTERLOCK = 20 ,
    supervisor_state_UNDEFINED = 999,   // for catching things that should not happen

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
// command size
#define xlogger_message_SIZE    ( sizeof(logger_message_t) )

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
// Messages that can be sent to the task using the notifications
typedef enum
{
    adc_cal_message_CHIP        ,   // AD7606C offset/gain trims (system command 10)
    adc_cal_message_FIRMWARE    ,   // firmware ADC_OFFSET/ADC_GAIN fine calibration (system command 11)
    adc_cal_message_ADC_SETUP       // program the AD7606C again after an ANA board power loss (no calibration)
} adc_cal_message_t;
// message size
#define xadc_cal_message_SIZE   ( sizeof(adc_cal_message_t) )

/****************** FIRMWARE UPDATE *******************/
// Messages that can be sent to the task using the notifications
typedef enum
{
    fw_update_message_APPLY     ,   // install the staged image (command 20); checks done by fw_update_request_apply()
    fw_update_message_ROLLBACK      // swap back to the inactive bank (command 21); checks done by fw_update_request_rollback()
} fw_update_message_t;
// message size
#define xfw_update_message_SIZE     ( sizeof(fw_update_message_t) )

/****************** PARAMETER STORE *******************/
// Messages that can be sent to the task using the notifications
typedef enum
{
    flash_store_message_SAVE    ,   // write the snapshot taken by flash_store_request_save() to the selected set
    flash_store_message_LOAD    ,   // load the selected set and make it the active set
    flash_store_message_FW      ,   // firmware update request (flash_store_fw_*): stage, read or record
    flash_store_message_HISTORY     // new events of the interlocks and warnings (event_history.c)
} flash_store_message_t;
// message size
#define xflash_store_message_SIZE   ( sizeof(flash_store_message_t) )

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
// Messages that can be sent to the task using the notifications
typedef enum
{
    ps_message_POLL             // 100 Hz: judge the power supply
} ps_message_t;

// state of task (spec ps_task, PT4); 0 is also the value before the task runs
typedef enum
{
    ps_state_NOT_READY  = 0 ,   // loop off, a start is not permitted: no valid readings, or the DC link is too low
    ps_state_READY      = 1 ,   // loop off, the power supply can start
    ps_state_ON         = 2 ,   // the voltage loop runs
    ps_state_FAULT      = 3 ,   // a measured value was outside a limit (PS_STATUS_FAULT_*); until the operator Reset

    ps_state_dummy      = 0xFFFFFFFF // this is included to make sure enum is 32 bit instead of 8 bit
} ps_state_t;

#endif /* TYPES_H_ */
