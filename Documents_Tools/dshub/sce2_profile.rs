//! Builds the SCE2-CC Profile: maps read straight from the SCE2-CC firmware
//! headers, entry metadata, application commands and four dashboards.
//!
//! Lives in the SCE2-CC firmware repository (Documents_Tools/dshub/) next to
//! the profile it generates; DSHub's own repository is only built against.
//!
//! Run from the DSHub repository root (copy this file to examples/ first):
//!   cargo run --example sce2_profile -- FIRMWARE_DIR OUT.dshub-profile
//! FIRMWARE_DIR is the SCE-CC_Firmware project folder, for example
//!   ~/UserWorkspace/STM32CubeIDE/workspace_SCE-CC_Firmware/SCE-CC_Firmware
use dshub::dashboard_kit::*;
use dshub::model::*;
use std::collections::BTreeMap;

const WIDTH: f32 = 1200.;

// ---------------------------------------------------------------- metadata

fn vl(pairs: &[(u32, &str)]) -> Vec<ValueLabel> {
    pairs
        .iter()
        .map(|(v, l)| ValueLabel {
            value: v.to_string(),
            label: (*l).into(),
        })
        .collect()
}
fn bits(pairs: &[(u8, &str)]) -> Vec<BitLabel> {
    pairs
        .iter()
        .map(|(bit, l)| BitLabel {
            bit: *bit,
            label: (*l).into(),
        })
        .collect()
}
fn meta(unit: &str, description: &str) -> Metadata {
    Metadata {
        unit: unit.into(),
        description: description.into(),
        ..Default::default()
    }
}

// Machine states (spec machine_task): STANDBY is ready with the loop off;
// only ON runs the CM7 voltage loop.
const MACHINE: &[(u32, &str, Role)] = &[
    (0, "OFF", Role::Idle),
    (3, "STANDBY", Role::Info),
    (4, "ON", Role::Ok),
    (20, "INTERLOCK", Role::Error),
];
const PS: &[(u32, &str, Role)] = &[
    (0, "NOT READY", Role::Idle),
    (1, "READY", Role::Info),
    (2, "ON", Role::Ok),
    (3, "FAULT", Role::Error),
];
const LOGGER: &[(u32, &str, Role)] = &[
    (0, "OFF", Role::Idle),
    (1, "LOGGING", Role::Ok),
    (2, "POST-MORTEM", Role::Warn),
    (3, "SCOPE IDLE", Role::Idle),
    (4, "SCOPE ARMED", Role::Info),
    (5, "SCOPE TRIGGERED", Role::Accent),
    (6, "SCOPE FINISHED", Role::Ok),
    (20, "INTERLOCK", Role::Warn),
    (999, "UNDEFINED", Role::Error),
];
const LOG_DUMP: &[(u32, &str, Role)] = &[
    (0, "WAITING", Role::Idle),
    (1, "CONNECTED", Role::Info),
    (2, "DUMPING", Role::Accent),
    (999, "UNDEFINED", Role::Error),
];
const SUPERVISOR: &[(u32, &str, Role)] = &[
    (1, "ON", Role::Ok),
    (20, "INTERLOCK", Role::Error),
    (999, "UNDEFINED", Role::Error),
];
const CONTROL: &[(u32, &str, Role)] = &[(0, "REMOTE", Role::Ok), (1, "LOCAL", Role::Warn)];

const INTERLOCK_BITS: &[(u8, &str)] = &[
    (0, "External"),
    (1, "I_PS over-current"),
    (2, "V_PS over-voltage"),
    (13, "PS fault"),
    (15, "Soft interlock"),
    (16, "ANA board"),
    (17, "ADC readings stopped"),
    (18, "ADC setup"),
    (19, "Measurement invalid"),
    (20, "DC link low"),
    (21, "DC link high"),
    (22, "ANA board temperature"),
    (23, "CM7 stopped"),
    (24, "CM4 stopped"),
    (25, "Default parameters"),
    (26, "V_PS signal"),
];
/// RTC_STATUS (rtc_time.h, spec rtc_enable).
const RTC_STATUS_BITS: &[(u8, &str)] = &[
    (0, "Running"),
    (1, "LSE clock"),
    (2, "Time valid"),
    (3, "LSE failure"),
];
const WARNING_BITS: &[(u8, &str)] = &[
    (5, "Params restored"),
    (6, "Params defaults"),
    (7, "Params store fault"),
    (8, "ANA board I2C"),
    (9, "Firmware install"),
    (10, "Crash at last run"),
    (11, "Malloc failed"),
    (12, "ANA temp sensor"),
    (13, "Timing refused"),
    (14, "Interlock disabled"),
    (15, "DC link low"),
    (16, "DC link high"),
    (17, "ANA temp high"),
    (18, "Control client lost"),
    (19, "Setpoint limited"),
    (20, "Regulation limited"),
];
const PS_STATUS_BITS: &[(u8, &str)] = &[
    (0, "Loop on"),
    (1, "Outputs on"),
    (2, "Measurement valid"),
    (3, "Starting"),
    (4, "At setpoint"),
    (5, "Limited"),
    (6, "Duty at minimum"),
    (7, "Duty at maximum"),
    (8, "Waveform"),
    (9, "DC link low"),
    (16, "Fault: over-voltage"),
    (17, "Fault: over-current"),
    (18, "Fault: invalid value"),
    (19, "Fault: DC link low"),
    (20, "Fault: DC link high"),
    (21, "Fault: V_PS signal"),
];
const DIG_IN_BITS: &[(u8, &str)] = &[
    (8, "PS fault"),
    (9, "PS interlock"),
    (10, "PS mains"),
    (11, "PS CC/CV"),
    (12, "PS on"),
    (16, "Vacuum ilk"),
];
const DIG_OUT_BITS: &[(u8, &str)] = &[
    (8, "PS off"),
    (9, "PS on"),
    (10, "PS inhibit"),
    (11, "PS remote"),
    (12, "PS interlock"),
    (16, "ADC cal"),
    (17, "ADC 3V/GND"),
];
/// ANA_GPIO_APPLIED, the ADC (ANA18b) board's TCA9555 outputs (ana_board.h).
/// Only the firmware sets them; the SE bits follow AD7606_RANGE.
const ANA_GPIO_BITS: &[(u8, &str)] = &[
    (0, "ADC reset"),
    (1, "ADC1 SE"),
    (2, "ADC2 SE"),
    (3, "ADC3 SE"),
    (4, "ADC4 SE"),
    (5, "ADC5 SE"),
    (6, "ADC6 SE"),
    (7, "ADC7 SE"),
    (8, "ADC8 SE"),
    (9, "Cal input GND"),
    (10, "ADC cal"),
    (11, "DAC reset"),
    (12, "DAC TC/SB"),
    (13, "DAC M/Z"),
];
/// ADC_CONFIG_STATUS (ad7606c_status_t in ad7606c_settings.h).
const ADC_CONFIG: &[(u32, &str, Role)] = &[
    (0, "NOT CONFIGURED", Role::Idle),
    (1, "OK", Role::Ok),
    (2, "SPI ERROR", Role::Error),
    (3, "ID MISMATCH", Role::Error),
    (4, "VERIFY FAILED", Role::Error),
    (5, "DEFAULTS APPLIED", Role::Warn),
    (6, "BUSY", Role::Info),
];
/// ADC_CAL_STATUS (adc_cal_status_t in ad7606c_settings.h).
const ADC_CAL: &[(u32, &str, Role)] = &[
    (0, "IDLE", Role::Idle),
    (1, "RUNNING", Role::Info),
    (2, "DONE", Role::Ok),
    (3, "DONE · LIMITS", Role::Warn),
    (4, "FAILED · CONFIGURE", Role::Error),
    (5, "FAILED · TIMEOUT", Role::Error),
    (6, "FAILED · I2C", Role::Error),
];
/// ANA_I2C_STATUS (ana_i2c_status_t in ana_board.h).
const ANA_I2C: &[(u32, &str, Role)] = &[
    (0, "OK", Role::Ok),
    (1, "EXPANDER", Role::Error),
    (2, "TMP117", Role::Warn),
    (3, "BUS STUCK", Role::Error),
    (4, "ADC SETUP PENDING", Role::Warn),
];
/// PARAMS_STORE_STATUS (flash_store_status_t in apptypes.h).
const PARAMS_STORE: &[(u32, &str, Role)] = &[
    (0, "IDLE", Role::Idle),
    (1, "BUSY", Role::Info),
    (2, "SAVED", Role::Ok),
    (3, "UNCHANGED", Role::Ok),
    (4, "LOADED", Role::Ok),
    (5, "RESTORED", Role::Warn),
    (6, "DEFAULTS", Role::Warn),
    (7, "REFUSED", Role::Warn),
    (8, "FAILED", Role::Error),
    (9, "OFFLINE", Role::Error),
];
/// FW_UPDATE_STATE and FW_LAST_RESULT (fw_state_t in fw_image.h).
const FW_STATE: &[(u32, &str, Role)] = &[
    (0, "IDLE", Role::Idle),
    (1, "STAGED", Role::Info),
    (2, "SWAPPING", Role::Info),
    (3, "INSTALL READY", Role::Warn),
    (4, "INSTALLED", Role::Ok),
    (5, "FAILED", Role::Error),
    (6, "DOWNLOADING", Role::Info),
    (7, "INSTALLING", Role::Info),
    (8, "ROLLED BACK", Role::Ok),
];
/// CRASH_CAUSE (crash_cause_t in crash_record.h).
const CRASH_CAUSE: &[(u32, &str, Role)] = &[
    (0, "NONE", Role::Ok),
    (1, "ASSERT", Role::Error),
    (2, "STACK OVERFLOW", Role::Error),
    (3, "HARDFAULT", Role::Error),
    (4, "MEMMANAGE", Role::Error),
    (5, "BUSFAULT", Role::Error),
    (6, "USAGEFAULT", Role::Error),
    (7, "ERROR HANDLER", Role::Error),
    (8, "CREATE CALL", Role::Error),
];
/// FW_UPDATE_ERROR (fw_error_t in fw_image.h).
const FW_ERROR: &[(u32, &str, Role)] = &[
    (0, "NONE", Role::Ok),
    (1, "BAD MAGIC", Role::Warn),
    (2, "BAD HEADER CRC", Role::Warn),
    (3, "BAD HEADER VERSION", Role::Warn),
    (4, "BAD BOARD", Role::Warn),
    (5, "BAD ADDRESS", Role::Warn),
    (6, "BAD LENGTH", Role::Warn),
    (7, "BAD VECTORS", Role::Warn),
    (8, "BAD CRC", Role::Warn),
    (9, "TOO MUCH DATA", Role::Warn),
    (10, "TIMEOUT", Role::Warn),
    (11, "CONNECTION LOST", Role::Warn),
    (12, "REPLACED", Role::Warn),
    (13, "QSPI", Role::Error),
    (14, "RECORD", Role::Error),
    (15, "BUSY", Role::Warn),
    (16, "NOT STAGED", Role::Warn),
    (17, "FLASH", Role::Error),
    (18, "VERIFY", Role::Error),
    (19, "STATE", Role::Warn),
    (20, "NO ROLLBACK", Role::Warn),
];
/// FW_ACTIVE_BANK: the physical flash bank that runs the firmware.
const FW_BANKS: &[(u32, &str, Role)] = &[(1, "Bank 1", Role::Info), (2, "Bank 2", Role::Info)];
/// Parameter sets 0..7, shown 1..8 (FLASH_STORE_SET_COUNT in application_config.h).
const PARAM_SETS: &[(u32, &str)] = &[
    (0, "Set 1"),
    (1, "Set 2"),
    (2, "Set 3"),
    (3, "Set 4"),
    (4, "Set 5"),
    (5, "Set 6"),
    (6, "Set 7"),
    (7, "Set 8"),
];
const PARAM_SET_BITS: &[(u8, &str)] = &[
    (0, "Set 1"),
    (1, "Set 2"),
    (2, "Set 3"),
    (3, "Set 4"),
    (4, "Set 5"),
    (5, "Set 6"),
    (6, "Set 7"),
    (7, "Set 8"),
];
/// AD7606C range codes (RANGE_CHx_CHy registers).
const ADC_RANGES: &[(u32, &str)] = &[
    (0, "SE ±2.5 V"),
    (1, "SE ±5 V"),
    (2, "SE ±6.25 V"),
    (3, "SE ±10 V"),
    (4, "SE ±12.5 V"),
    (5, "SE 0–5 V"),
    (6, "SE 0–10 V"),
    (7, "SE 0–12.5 V"),
    (8, "Diff ±5 V"),
    (9, "Diff ±10 V"),
    (10, "Diff ±12.5 V"),
    (11, "Diff ±20 V"),
];
/// AD7606C oversampling codes: ratio 2^code.
const ADC_OSR: &[(u32, &str)] = &[
    (0, "Off"),
    (1, "2×"),
    (2, "4×"),
    (3, "8×"),
    (4, "16×"),
    (5, "32×"),
    (6, "64×"),
    (7, "128×"),
    (8, "256×"),
];
const ADC_CH_BITS: &[(u8, &str)] = &[
    (0, "CH1"),
    (1, "CH2"),
    (2, "CH3"),
    (3, "CH4"),
    (4, "CH5"),
    (5, "CH6"),
    (6, "CH7"),
    (7, "CH8"),
];
/// AD7606C diagnostic multiplexer sources (DIAGNOSTIC_MUX_CHx).
const ADC_MUX: &[(u32, &str)] = &[
    (0, "Input"),
    (1, "Temp sensor"),
    (2, "VREF 4.096 V"),
    (3, "ALDO"),
    (4, "DLDO"),
    (5, "VDRIVE"),
    (6, "AGND"),
    (7, "AVCC"),
];
const OFF_ON: &[(u32, &str)] = &[(0, "Off"), (1, "On")];
const LOW_HIGH: &[(u32, &str)] = &[(0, "Low"), (1, "High")];
/// The AD7606C STATUS register.
const ADC_STATUS_BITS: &[(u8, &str)] = &[
    (3, "Under-volt"),
    (4, "Over-volt"),
    (5, "Open circuit"),
    (6, "Digital err"),
    (7, "Reset seen"),
];
/// The AD7606C DIGITAL_DIAG_ENABLE register.
const ADC_DIAG_BITS: &[(u8, &str)] = &[
    (0, "ROM CRC"),
    (1, "Memory CRC"),
    (2, "Interface CRC (refused)"),
    (3, "SPI write err"),
    (4, "SPI read err"),
    (5, "BUSY stuck"),
    (6, "Clock counters"),
    (7, "Interface check"),
];
const WAVEFORMS: &[(u32, &str)] = &[
    (0, "Off"),
    (1, "Sine"),
    (2, "Square"),
    (3, "Triangle"),
    (4, "Sawtooth up"),
    (5, "Sawtooth down"),
    (6, "Trapezoid"),
];

fn states_meta(desc: &str, states: &[(u32, &str, Role)]) -> Metadata {
    let mut m = meta("", desc);
    m.value_list = vl(&states.iter().map(|(v, l, _)| (*v, *l)).collect::<Vec<_>>());
    m
}
fn bits_meta(desc: &str, b: &[(u8, &str)]) -> Metadata {
    let mut m = meta("", desc);
    m.bits = bits(b);
    m
}
fn ranged(mut m: Metadata, min: Option<f64>, max: Option<f64>) -> Metadata {
    m.min = min;
    m.max = max;
    m
}

fn register_metadata() -> BTreeMap<String, Metadata> {
    let mut m = BTreeMap::new();
    let mut put = |n: &str, md: Metadata| {
        m.insert(n.to_string(), md);
    };
    put("FIRMWARE_VERSION", meta("", "Firmware version number reported by the controller."));
    put("MACHINE_STATE", states_meta("Overall machine state.", MACHINE));
    put("PS_STATE", states_meta("What the power supply does, judged by the PS task. NOT READY: a start is not permitted. FAULT stays until the operator Reset.", PS));
    put("LOGGER_STATE", states_meta("Data logger / oscilloscope state.", LOGGER));
    put("LOG_DUMP_STATE", states_meta("State of the log-buffer dump connection.", LOG_DUMP));
    put("SUPERVISOR_STATE", states_meta("Supervisor (interlock monitor) state.", SUPERVISOR));
    put("CONTROL_MODE", states_meta("Remote or local control of the power supply.", CONTROL));
    put("INTERLOCKS", bits_meta("Latched interlocks. Nonzero means the supply is interlocked.", INTERLOCK_BITS));
    put("FIRST_INTERLOCK", bits_meta("Interlock(s) that tripped first: the root cause.", INTERLOCK_BITS));
    put("SECOND_INTERLOCK", bits_meta("Interlock(s) that tripped after the first.", INTERLOCK_BITS));
    put("WARNINGS", bits_meta("Latched warnings. Only Reset clears them; a warning whose cause is still present is set again.", WARNING_BITS));
    put("PS_STATUS", bits_meta("Details of PS_STATE. Bits 0–15: the present condition. Bits 16 and up: faults that stay until the operator Reset.", PS_STATUS_BITS));
    put("ERROR", meta("A", "Instantaneous regulation error (setpoint minus measurement)."));
    put("TRIGGER_COUNT", meta("", "Trigger events received since start-up."));
    put("DIG_INPUTS", bits_meta("Digital input pins.", DIG_IN_BITS));
    put("ADC", meta("V", "Measured voltage on ADC channel 0–7 after offset/gain calibration."));
    put("DAC_VALUE", meta("V", "Output voltage currently driven on DAC channel 0–3."));
    put("CC_TEMPERATURE", meta("°C", "Controller-card board temperature."));
    put("ANA_TEMPERATURE", meta("°C", "ADC (ANA18b) board temperature from its TMP117, refreshed once a second. NaN while the sensor is not answering."));
    put("V_PS_MEAS", meta("V", "Measured power-supply output voltage."));
    put("I_PS_MEAS", meta("A", "Measured power-supply output current."));
    put("V_DC_LINK", meta("V", "Measured DC-link (bus) voltage."));
    put("RESISTANCE", meta("Ω", "Load resistance, V_PS_MEAS / I_PS_MEAS."));
    put("PI_PROPORTIONAL", meta("", "Proportional term of the regulator."));
    put("PI_INTEGRAL", meta("", "Integral term of the regulator."));
    put("PI_FEEDFORWARD", meta("", "Feed-forward duty term: FEEDFORWARD_GAIN × ACTIVE_SETPOINT / V_DC_LINK."));
    put("PWM_DUTY", meta("", "Regulator output: PWM duty applied to the power stage."));
    put("PWM_FREQUENCY", meta("Hz", "Buck PWM switching frequency actually achieved."));
    put("ADC_FREQUENCY", meta("Hz", "ADC sample rate actually achieved: PWM_FREQUENCY / ADC_FREQ_DIVIDER."));
    put("REGULATION_FREQUENCY", meta("Hz", "Control-loop rate actually achieved: ADC_FREQUENCY / REGULATION_FREQ_DIVIDER."));
    put("ACTIVE_SETPOINT", meta("V", "Reference the regulator is tracking: the waveform generator output while WAVEFORM_MODE is set, otherwise V_PS_SETPOINT."));
    put("MODULATOR_UNDERRUNS", meta("", "PWM periods in which the duty modulator did not run, since the regulator was enabled. Expected to stay zero."));
    put("FEEDBACK_FILTER_FREQUENCY", meta("Hz", "Corner the feedback anti-alias filter is actually running at."));
    put("V_PS_SETPOINT", ranged(meta("V", "Live target power-supply output voltage. Starts at the V_PS_SETPOINT parameter at boot and at each Load Parameters; Save Parameters does not store it."), Some(0.), None));
    put("DIG_OUTPUTS", bits_meta("Digital output pins.", DIG_OUT_BITS));
    put("DAC_SETPOINT", meta("V", "Commanded output voltage for DAC channel 0–3."));
    let mut wf = ranged(meta("", "Setpoint waveform generator shape. While not Off it replaces V_PS_SETPOINT as the reference."), Some(0.), Some(6.));
    wf.value_list = vl(WAVEFORMS);
    put("WAVEFORM_MODE", wf);
    put("WAVEFORM_AMPLITUDE", meta("V", "Peak amplitude; the peak-to-peak swing is twice this."));
    put("WAVEFORM_OFFSET", meta("V", "DC level the waveform is centred on."));
    put("WAVEFORM_FREQUENCY", meta("Hz", "Waveform frequency, clamped to a quarter of REGULATION_FREQUENCY."));
    put("WAVEFORM_PHASE", ranged(meta("°", "Starting phase, latched when the generator starts."), Some(0.), Some(360.)));
    put("OSCILLOSCOPE_TRIG_CHANNEL", ranged(meta("", "ADC channel used as the oscilloscope trigger source."), Some(0.), Some(7.)));
    put("OSCILLOSCOPE_TRIG_LEVEL", meta("V", "Oscilloscope trigger threshold."));
    let mut dir = ranged(meta("", "Oscilloscope trigger edge."), Some(0.), Some(1.));
    dir.value_list = vl(&[(0, "Rising"), (1, "Falling")]);
    put("OSCILLOSCOPE_TRIG_DIR", dir);
    put("OSCILLOSCOPE_TRIG_POS", ranged(meta("%", "Pre-trigger position within the capture buffer."), Some(0.), Some(100.)));
    put("ADC_CONFIG_STATUS", states_meta("Result of the last AD7606C configuration pass; BUSY while a requested reconfigure is in progress. DEFAULTS APPLIED means a parameter was out of range at boot.", ADC_CONFIG));
    put("ADC_CONFIG_DETAIL", meta("", "Chip register address a VERIFY FAILED or DEFAULTS APPLIED result refers to; 0 otherwise."));
    put("ADC_ID", meta("", "AD7606C ID register: device ID in bits 7–4 (3 = AD7606C-18), silicon revision in bits 3–0."));
    put("ADC_CHIP_STATUS", bits_meta("AD7606C STATUS register, read at the end of the last configuration pass.", ADC_STATUS_BITS));
    put("ADC_DIAG_ERR", meta("", "AD7606C DIGITAL_DIAG_ERR register, read at the end of the last configuration pass."));
    put("ADC_OPEN_DETECTED", bits_meta("AD7606C open-circuit flags per channel, read at the end of the last configuration pass.", ADC_CH_BITS));
    put("ADC_OV_ERR", meta("", "AD7606C input over-voltage flags, read at the end of the last configuration pass."));
    put("ADC_UV_ERR", meta("", "AD7606C input under-voltage flags, read at the end of the last configuration pass."));
    let mut applied = meta("", "Range each ADC channel is actually converting at. ±10 V whenever configuring failed. Readings are scaled by this.");
    applied.value_list = vl(ADC_RANGES);
    put("ADC_RANGE_APPLIED", applied);
    put("ADC_CONFIG_COUNT", meta("", "Completed AD7606C configuration passes since boot; increments on every configure, successful or not."));
    put("PARAMS_STORE_STATUS", states_meta("Parameter sets in the QSPI flash. SAVED / UNCHANGED: the last Save Parameters or set name (console command PARS:NAME) was stored (or matched both stored copies). LOADED: the active set was loaded, at boot or by Load Parameters. RESTORED: the set's newest copy was damaged or rejected and its older good copy was loaded. DEFAULTS: at boot the active set was empty or unusable, or MEMORY_RESET was held. REFUSED: busy, wrong machine state for a load, or an empty set. FAILED: a flash write or read failed; the stored copies are intact. OFFLINE: the QSPI flash did not start.", PARAMS_STORE));
    let mut active = meta("", "The active parameter set: the last one loaded with Load Parameters, and the one loaded at boot.");
    active.value_list = vl(PARAM_SETS);
    put("PARAMS_SET_ACTIVE", active);
    put("PARAMS_SETS_VALID", bits_meta("Parameter sets holding a valid stored copy.", PARAM_SET_BITS));
    let mut selected = ranged(meta("", "Parameter set Save Parameters and Load Parameters act on. Selecting changes nothing else; boots at the active set."), Some(0.), Some(7.));
    selected.value_list = vl(PARAM_SETS);
    put("PARAMS_SET", selected);
    put("ADC_CAL_STATUS", states_meta("Last ADC calibration (ADC calibrate: AD7606C trims into AD7606_OFFSET_TRIM / AD7606_GAIN_TRIM; ADC fine calibrate: ADC_OFFSET / ADC_GAIN). DONE · LIMITS: some channel hit a limit, clipped, could not be measured or came out implausible, and kept its previous value; or the inputs had not settled. FAILED · I2C: the calibration switch did not reach the ADC board; nothing was changed.", ADC_CAL));
    put("ANA_I2C_STATUS", states_meta("ADC (ANA18b) board I2C. EXPANDER: the TCA9555 does not answer (board absent or unpowered). TMP117: the sensor does not answer. BUS STUCK: SDA or SCL stays low after a recovery. ADC SETUP PENDING: board power came back; the AD7606C is programmed again at the next OFF or INTERLOCK. Retried once a second.", ANA_I2C));
    put("ANA_I2C_ERRORS", meta("", "ADC board I2C transfers that failed since boot."));
    put("ANA_I2C_RECOVERIES", meta("", "ADC board I2C bus recoveries since boot: SCL pulses sent to free a stuck SDA."));
    put("ANA_GPIO_APPLIED", bits_meta("ADC (ANA18b) board TCA9555 outputs, as the expander accepted them. Only the firmware sets them: ADCx SE (1 = single ended, ADCx− on AGND) follows the channel range; ADC cal (all inputs on the calibration line) and Cal input GND (1 = 0 V, 0 = 2.5 V) follow the ADC calibration. Boots at 0x03FE. 0xFFFFFFFF while the expander does not answer.", ANA_GPIO_BITS));
    put("ADC_INPUT_SETTLING", bits_meta("ADC channels whose reading is not valid: for 100 ms after an input switch change, while the switch waits for a new differential range, and while the calibration line is on.", ADC_CH_BITS));
    put("FW_UPDATE_STATE", states_meta("Firmware update. STAGED: a checked image is in the QSPI and can be applied. DOWNLOADING: an image comes in on TCP port 22025. INSTALLING: the image is copied into the inactive flash bank. SWAPPING / INSTALL READY: the copy is checked; the bank swap is started or waits for OFF or INTERLOCK. INSTALLED: the new image runs. ROLLED BACK: the rollback swap was done. FAILED: the install failed and the old image runs.", FW_STATE));
    put("FW_UPDATE_PROGRESS", meta("B", "Bytes of the image staged in the QSPI during a download, or copied into the inactive bank during an install."));
    put("FW_UPDATE_ERROR", states_meta("Last firmware update error. BAD ...: the image or its header was refused; nothing was installed. TIMEOUT / CONNECTION LOST / REPLACED: the download stopped. QSPI / RECORD: a flash fault. BUSY: an install runs. NOT STAGED: apply without a checked image. FLASH / VERIFY: the copy into the inactive bank failed; the old image runs. STATE: apply or rollback outside OFF and INTERLOCK. NO ROLLBACK: the inactive bank has no known good image.", FW_ERROR));
    put("FW_ACTIVE_BANK", states_meta("Physical flash bank that runs the firmware. The update writes the other bank, then swaps the banks.", FW_BANKS));
    put("FW_STAGED_VERSION", meta("", "Version of the image staged in the QSPI; 0 = none."));
    put("FW_OTHER_VERSION", meta("", "Version of the image in the inactive flash bank (the rollback image); 0 = unknown."));
    put("FW_LAST_RESULT", states_meta("Result of the last install or rollback; IDLE = none since the record was made.", FW_STATE));
    put("CRASH_COUNT", meta("", "Records in the QSPI crash log: the sequence number of the newest one, the number of crashes since FW:CRASH CLR. FW:CRASH on the console shows them."));
    put("CRASH_CAUSE", states_meta("Cause of the newest crash record. A crash turns the PWM outputs off, writes the record and resets the board; it starts in OFF.", CRASH_CAUSE));
    put("RTC_TIME", meta("s", "RTC time, UTC, in UNIX seconds. 0 when the time is not valid (RTC_STATUS bit 2). It shows a new second within 10 ms."));
    put("RTC_STATUS", bits_meta("RTC state. Running: the RTC counts from the LSE (an external 32.768 kHz oscillator). Time valid: the time was set and was not lost since. LSE failure: the LSE did not start, or its clock security system saw it stop; the board runs without the RTC. A lost time is a state, not a warning.", RTC_STATUS_BITS));
    put("FIRST_INTERLOCK_TIME", meta("s", "UTC time (UNIX seconds) of the first interlock. 0 = none, or the RTC time was not valid. Only Reset (command 5) clears it."));
    put("SECOND_INTERLOCK_TIME", meta("s", "UTC time (UNIX seconds) of the second interlock. 0 = none, or the RTC time was not valid. Only Reset (command 5) clears it."));
    put("PARAMS_SAVE_TIME", meta("s", "UTC time (UNIX seconds) of the last Save of the active parameter set, from its record. 0 = not known (saved by an earlier firmware or with the RTC not set). A Save with the same values writes nothing, and the time does not change."));
    put("FW_UPDATE_TIME", meta("s", "UTC time (UNIX seconds) of the last write of the firmware update record: the last update step (download, install, rollback). 0 = not known."));
    put("ADC_ANCHOR_TIME", meta("s", "ADC time anchor: the UTC second (UNIX seconds) at which ADC_ANCHOR_SAMPLE starts. Updated each second. 0 = the RTC time is not valid or the ADC store is stopped."));
    put("ADC_ANCHOR_SAMPLE", meta("", "ADC time anchor: the low 32 bits of the absolute sample number (stream first_index, block first_sample) at the start of ADC_ANCHOR_TIME. Time of sample n = ADC_ANCHOR_TIME + (n - ADC_ANCHOR_SAMPLE) / ADC_FREQUENCY. Read both in one request."));
    put("RTC_SET_TIME", ranged(meta("s", "Time (UTC, UNIX seconds) that Set time (command 22) writes into the RTC. 946684800 to 4102444799 (years 2000 to 2099). Write it, then send Set time; both need the control interface."), Some(946684800.), Some(4102444799.)));
    m
}

fn parameter_metadata() -> BTreeMap<String, Metadata> {
    let mut m = BTreeMap::new();
    let mut put = |n: &str, md: Metadata| {
        m.insert(n.to_string(), md);
    };
    put("I_PS_MAX", meta("A", "Maximum output current."));
    put("I_PS_MIN", meta("A", "Minimum output current."));
    put("V_PS_MAX", meta("V", "Maximum output voltage."));
    put("V_PS_MIN", meta("V", "Minimum output voltage."));
    put("I_PS_SETPOINT", meta("A", "Current setpoint. Not used by the firmware."));
    put("V_PS_SETPOINT", meta("V", "Start value of the V_PS_SETPOINT register, at boot and at each Load Parameters."));
    put("TRIG_PERIOD", meta("s", "Trigger period. Not used by the firmware."));
    put("DI_DT_MAX", meta("A/s", "Maximum current slew rate. Not used by the firmware."));
    put("FEEDFORWARD_GAIN", ranged(meta("", "Scales the feed-forward duty term. 1 = full ideal buck duty, 0 = pure PI. Clamped to 0–2. In force at once."), Some(0.), Some(2.)));
    put("KP", meta("", "Proportional gain of the regulator. In force at once."));
    put("KI", meta("", "Integral gain of the regulator. In force at once."));
    put("KD", meta("", "Derivative gain. Not used by the firmware."));
    put("I_PS_INTERLOCK_VAL", meta("A", "Over-current interlock threshold. In force at once."));
    put("V_PS_INTERLOCK_VAL", meta("V", "Over-voltage interlock threshold. In force at once."));
    put("RESISTANCE_HIGH_INTERLOCK_VAL", meta("Ω", "Reserved: the resistance interlock was removed."));
    put("RESISTANCE_LOW_INTERLOCK_VAL", meta("Ω", "Reserved: the resistance interlock was removed."));
    put("DC_LINK_LOW_WARNING_VAL", meta("V", "Warning when the DC link is below this value in ON. 0 = off. In force at once."));
    put("DC_LINK_LOW_INTERLOCK_VAL", meta("V", "Interlock when the DC link is below this value in ON; ON is also refused. 0 = off. In force at once."));
    put("DC_LINK_HIGH_WARNING_VAL", meta("V", "Warning when the DC link is above this value. 0 = off. In force at once."));
    put("DC_LINK_HIGH_INTERLOCK_VAL", meta("V", "Interlock when the DC link is above this value. 0 = off. In force at once."));
    put("ANA_TEMP_WARNING_VAL", meta("°C", "Warning when the ADC board temperature is above this value. 0 = off. In force at once."));
    put("ANA_TEMP_INTERLOCK_VAL", meta("°C", "Interlock when the ADC board temperature is above this value. 0 = off. In force at once."));
    put("ANA_FAULT_TIME", ranged(meta("s", "An ADC board I2C fault of this duration is an interlock. In force at once."), Some(0.5), Some(60.)));
    put("V_PS_SETPOINT_MAX", meta("V", "Highest permitted setpoint, also the upper limit of the waveform. A higher setpoint is refused. In force at once."));
    put("V_PS_SETPOINT_MIN", meta("V", "Lowest permitted setpoint, also the lower limit of the waveform. Below 0 only for a bipolar supply. In force at once."));
    put("V_PS_ERROR_LIMIT", meta("V", "Largest regulation error at the setpoint; above it the loop is starting or limited. 0 = off. In force at once."));
    put("V_PS_LIMITED_TIME", meta("s", "Warning when the loop does not follow its setpoint for this time. 0 = off. In force at once."));
    put("V_PS_SIGNAL_TOLERANCE", meta("V", "Largest difference between V_PS and duty × DC link; above it the outputs stop (interlock V_PS signal). 0 = off. In force at once."));
    put("INTERLOCKS_MASK", bits_meta("Enabled interlocks; a cleared bit ignores that interlock.", INTERLOCK_BITS));
    for (n, what) in [
        ("I_PS_ADC_CH", "power-supply current"),
        ("V_PS_ADC_CH", "power-supply voltage"),
        ("I_GUN_ADC_CH", "gun current"),
        ("DAC1_FB_ADC_CH", "DAC 1 feedback"),
        ("DAC2_FB_ADC_CH", "DAC 2 feedback"),
        ("DAC3_FB_ADC_CH", "DAC 3 feedback"),
        ("DAC4_FB_ADC_CH", "DAC 4 feedback"),
    ] {
        put(n, meta("", &format!("ADC channel that measures the {what}.")));
    }
    put("ADC_AVERAGE_SAMPLES", meta("", "ADC samples averaged per reading."));
    put("ADC_OFFSET", meta("V", "Firmware fine calibration for ADC channel 0–7, on top of the AD7606C trims: subtracted from the raw reading. Set by ADC fine calibrate; reset to 0 by ADC calibrate. Applies live."));
    put("ADC_GAIN", meta("", "Firmware fine calibration for ADC channel 0–7, on top of the AD7606C trims: multiplies the offset-corrected reading. Set by ADC fine calibrate; reset to 1 by ADC calibrate. Applies live."));
    put("I_PS_DAC_CH", meta("", "DAC channel that drives the current reference."));
    put("V_PS_DAC_CH", meta("", "DAC channel that drives the voltage reference."));
    let mut dhcp = ranged(meta("", "Obtain the network address by DHCP."), Some(0.), Some(1.));
    dhcp.value_list = vl(&[(0, "Static"), (1, "DHCP")]);
    put("USES_DHCP", dhcp);
    put("IP_ADDR", ranged(meta("", "Static IP address, one octet per element."), Some(0.), Some(255.)));
    put("GATEWAY_ADDR", ranged(meta("", "Gateway address, one octet per element."), Some(0.), Some(255.)));
    put("DNS_SERVER_ADDR", ranged(meta("", "DNS server address, one octet per element."), Some(0.), Some(255.)));
    put("NET_MASK", ranged(meta("", "Network mask, one octet per element."), Some(0.), Some(255.)));
    put("MAC_ADDR", ranged(meta("", "MAC address, one byte per element."), Some(0.), Some(255.)));
    put("DEVICE_ID", meta("", "Device identifier."));
    put("FILTER_COEFFS", meta("", "Feedback filter coefficients."));
    put("PWM_CLOCK_DIVIDER_POWER", meta("", "PWM count clock = CPU clock / 2^this. Applied at boot."));
    put("PWM_PERIOD_COUNTS", meta("", "PWM period in count-clock ticks. Applied at boot."));
    put("ADC_FREQ_DIVIDER", meta("", "ADC rate = PWM frequency / this. Applied at boot."));
    put("REGULATION_FREQ_DIVIDER", meta("", "Regulation rate = ADC rate / this. Applied at boot."));
    put("FEEDBACK_FILTER_DIVIDER", meta("", "Feedback anti-alias corner as a divisor of ADC_FREQUENCY (4–512); 0 = automatic. In force at once; read the applied corner in FEEDBACK_FILTER_FREQUENCY."));
    let mut range = ranged(meta("", "AD7606C input range per channel. SE ranges put ADCx− on AGND; Diff ranges put the ADCx− input on the ADC. The range and the input switch change together at ADC configure; the reading is not valid until ADC_INPUT_SETTLING clears."), Some(0.), Some(11.));
    range.value_list = vl(ADC_RANGES);
    put("AD7606_RANGE", range);
    put("AD7606_BANDWIDTH", ranged(bits_meta("AD7606C high analog bandwidth, bit per channel.", ADC_CH_BITS), Some(0.), Some(255.)));
    let mut osr = ranged(meta("", "AD7606C on-chip oversampling, ratio 2^code. Lengthens the conversion: keep it inside the ADC period."), Some(0.), Some(8.));
    osr.value_list = vl(ADC_OSR);
    put("AD7606_OSR", osr);
    put("AD7606_OS_PAD", ranged(meta("", "AD7606C oversampling padding, 0–15."), Some(0.), Some(15.)));
    put("AD7606_GAIN_TRIM", ranged(meta("", "AD7606C gain trim per channel, for an external series resistor (1024 Ω steps)."), Some(0.), Some(63.)));
    put("AD7606_OFFSET_TRIM", ranged(meta("×4 LSB", "AD7606C offset trim per channel: each step adds 4 LSB of the channel's selected range (±512 LSB in all); +1 raises the reading."), Some(-128.), Some(127.)));
    put("AD7606_PHASE_TRIM", ranged(meta("", "AD7606C sampling delay per channel in 1.25 µs steps. On a feedback channel it delays the loop."), Some(0.), Some(255.)));
    put("AD7606_DIAG_ENABLE", ranged(bits_meta("AD7606C DIGITAL_DIAG_ENABLE. Bit 2 (interface CRC) is refused by the firmware.", ADC_DIAG_BITS), Some(0.), Some(255.)));
    put("AD7606_OPEN_DETECT_ENABLE", ranged(bits_meta("AD7606C open-circuit detection, bit per channel.", ADC_CH_BITS), Some(0.), Some(255.)));
    put("AD7606_OPEN_DETECT_QUEUE", ranged(meta("", "AD7606C OPEN_DETECT_QUEUE register, raw value."), Some(0.), Some(255.)));
    put("AD7606_OV_UV_ENABLE", ranged(bits_meta("AD7606C input over/under-voltage detection, bit per channel.", ADC_CH_BITS), Some(0.), Some(255.)));
    let mut mux = ranged(meta("", "AD7606C diagnostic mux per channel. Anything but Input replaces the channel's signal with an internal source."), Some(0.), Some(7.));
    mux.value_list = vl(ADC_MUX);
    put("AD7606_DIAG_MUX", mux);
    put("ADC_CAL_REFERENCE", ranged(meta("V", "Voltage of the ADC board's calibration source, used by ADC calibrate and ADC fine calibrate. Enter the measured value for best gain accuracy."), Some(0.), Some(12.5)));
    m
}

fn commands() -> Vec<SysCommand> {
    let c = |code: u16, name: &str, description: &str, critical: bool| SysCommand {
        code,
        name: name.into(),
        description: description.into(),
        critical,
    };
    vec![
        c(1, "Off", "Stop the voltage loop and go to OFF. Only from STANDBY or ON.", false),
        c(2, "Standby", "From OFF: go to STANDBY (ready, the voltage loop stays off); refused with an interlock or during a calibration. From ON: stop the voltage loop.", false),
        c(3, "On", "Start the CM7 voltage loop. Only from STANDBY.", false),
        c(4, "Soft interlock", "Raise the software interlock: the voltage loop stops at once and the machine goes to INTERLOCK.", false),
        c(5, "Reset", "Operator Reset, in any state: clears INTERLOCKS and WARNINGS (nothing else clears them). From INTERLOCK the machine goes to OFF.", false),
        c(6, "Start logger", "Refused: the logger task is not in this firmware.", false),
        c(7, "Stop logger", "Refused: the logger task is not in this firmware.", false),
        c(14, "Scope enable", "Refused: the logger task is not in this firmware.", false),
        c(15, "Scope arm", "Refused: the logger task is not in this firmware.", false),
        c(16, "Scope stop", "Refused: the logger task is not in this firmware.", false),
        c(17, "Scope disable", "Refused: the logger task is not in this firmware.", false),
        c(9, "Save Parameters", "Save the live parameters, with the board name, into the selected parameter set. Any machine state.", false),
        c(8, "Load Parameters", "Load the selected parameter set and make it the active set, loaded at every boot. Only from OFF or INTERLOCK, not during a calibration. Gains, filter divider and interlock limits are in force at once; the voltage setpoint starts at the loaded value. Timing and network take effect after Reset firmware; AD7606C settings after ADC configure.", false),
        c(10, "ADC calibrate", "Measure every ADC channel on the calibration source and set the AD7606C offset and gain trims. Only with the supply OFF and the voltage loop off; the firmware ADC_OFFSET/ADC_GAIN are reset to 0/1, so run ADC fine calibrate afterwards.", false),
        c(11, "ADC fine calibrate", "Measure every ADC channel on GND and the calibration reference with the chip trims as they are, and set the firmware ADC_OFFSET/ADC_GAIN parameters. Same conditions as ADC calibrate.", false),
        c(18, "ADC configure", "Program the AD7606C from the AD7606_* parameters. Only from OFF or INTERLOCK; the output drops for a few milliseconds while it runs.", false),
        c(19, "ADC defaults", "Set the AD7606_* parameters back to the firmware defaults. The chip is untouched until ADC configure.", false),
        c(20, "Apply firmware", "Install the staged firmware image: copy it into the inactive flash bank, check it, swap the banks and reset. Only from OFF or INTERLOCK, with an image STAGED (download it with fw_update.py). Takes about 20 s; the board then boots the new image.", true),
        c(22, "Set time", "Copy RTC_SET_TIME (UTC, UNIX seconds) into the RTC and mark the time valid. Any machine state; refused when the RTC does not run or the value is out of range. The console has RTC:GET and RTC:SET too.", false),
        c(21, "Firmware rollback", "Swap back to the firmware in the inactive flash bank and reset. Only from OFF or INTERLOCK, when that bank holds a known good image.", true),
    ]
}

// ---------------------------------------------------------------- widgets

fn bind(p: &Profile, kind: WidgetKind, space: Space, name: &str, label: &str) -> Widget {
    let entry = p
        .entries(space)
        .into_iter()
        .find(|e| e.name == name)
        .unwrap_or_else(|| panic!("{name} exists in the map"));
    let mut w = Widget::new(kind);
    w.label = label.into();
    w.binding = Some(Binding::new(space, &entry));
    if let Some(m) = p.metadata(space, name) {
        w.unit = m.unit.clone();
    }
    w
}
fn reg(p: &Profile, kind: WidgetKind, name: &str, label: &str) -> Widget {
    bind(p, kind, Space::Register, name, label)
}
fn par(p: &Profile, kind: WidgetKind, name: &str, label: &str) -> Widget {
    bind(p, kind, Space::Parameter, name, label)
}
fn par_dropdown(p: &Profile, name: &str, label: &str, options: &[(u32, &str)]) -> Widget {
    let mut w = par(p, WidgetKind::Dropdown, name, label);
    w.options = vl(options);
    w.confirm = false;
    w
}
/// A parameter dropdown that changes only the `mask` bits.
fn par_bit_dropdown(p: &Profile, name: &str, label: &str, mask: u32, options: &[(u32, &str)]) -> Widget {
    let mut w = par_dropdown(p, name, label, options);
    w.bit_mask = mask;
    w
}
fn par_write(p: &Profile, name: &str, label: &str, decimals: usize) -> Widget {
    let mut w = par(p, WidgetKind::ValueWrite, name, label);
    w.confirm = false;
    w.decimals = decimals;
    let base = name.split('[').next().unwrap();
    let m = p.metadata(Space::Parameter, base);
    w.min = m.and_then(|m| m.min).unwrap_or(-1e9);
    w.max = m.and_then(|m| m.max).unwrap_or(1e9);
    w
}
fn readout(p: &Profile, name: &str, label: &str, decimals: usize) -> Widget {
    let mut w = reg(p, WidgetKind::ValueRead, name, label);
    // Scaled (× 1) so the readout keeps a fixed number of decimals.
    w.scaled = true;
    w.factor = 1.;
    w.decimals = decimals;
    w
}
fn state(p: &Profile, name: &str, label: &str, states: &[(u32, &str, Role)]) -> Widget {
    let mut w = reg(p, WidgetKind::StateLed, name, label);
    w.thresholds = states
        .iter()
        .map(|(v, l, r)| Threshold::new(Comparator::Eq, *v as f64, *r, *l))
        .collect();
    w
}
fn matrix(p: &Profile, name: &str, label: &str, bits: u8, role: Role) -> Widget {
    let mut w = reg(p, WidgetKind::StatusMatrix, name, label);
    w.bit_count = bits;
    w.set_role = role;
    w
}
/// A named Status Matrix lays bits out four to a row.
fn matrix_block(w: Widget, width: f32) -> Block {
    let rows = (w.bit_count as f32 / 4.).ceil();
    Block::sized(w, width, 12. + 30. + rows * 28.)
}
fn button(code: u16, label: &str, _confirm: bool, style: ButtonStyle) -> Widget {
    let mut w = Widget::new(WidgetKind::Button);
    w.label = label.into();
    w.command = Some(code);
    // Commands are sent directly too.
    w.confirm = false;
    w.style = style;
    w
}
fn buttons(list: Vec<Widget>, width: f32, height: f32) -> Block {
    let n = list.len();
    row(
        list.into_iter()
            .map(|b| Block::sized(b, span(width, n, 1, GAP), height))
            .collect(),
        GAP,
    )
}
fn trend(p: &Profile, name: &str, label: &str, seconds: f64, decimals: usize) -> Widget {
    let mut w = reg(p, WidgetKind::MiniPlot, name, label);
    w.time_span = seconds;
    w.decimals = decimals;
    w
}
fn write(p: &Profile, name: &str, label: &str, decimals: usize) -> Widget {
    let mut w = reg(p, WidgetKind::ValueWrite, name, label);
    // Sent directly, as the operator asked; nothing in this Profile asks first.
    w.confirm = false;
    w.decimals = decimals;
    let m = p.metadata(Space::Register, name);
    w.min = m.and_then(|m| m.min).unwrap_or(-1e9);
    w.max = m.and_then(|m| m.max).unwrap_or(1e9);
    w
}
fn dropdown(p: &Profile, name: &str, label: &str, options: &[(u32, &str)]) -> Widget {
    let mut w = reg(p, WidgetKind::Dropdown, name, label);
    w.options = vl(options);
    // Sent directly, as the operator asked; nothing in this Profile asks first.
    w.confirm = false;
    w
}
fn table(p: &Profile, space: Space, label: &str, rows: &[(&str, &str)], width: f32) -> Block {
    table_dec(p, space, label, rows, width, 4)
}
/// A table showing `decimals` places, for values finer than the usual four.
fn table_dec(p: &Profile, space: Space, label: &str, rows: &[(&str, &str)], width: f32, decimals: usize) -> Block {
    let mut w = Widget::new(WidgetKind::DataTable);
    w.label = label.into();
    // Sent directly, as the operator asked; nothing in this Profile asks first.
    w.confirm = false;
    w.show_header = true;
    w.decimals = decimals;
    for (name, short) in rows {
        let entry = p
            .entries(space)
            .into_iter()
            .find(|e| e.name == *name)
            .unwrap_or_else(|| panic!("{name} exists in the map"));
        // Bitmasks read best in hexadecimal.
        let format = if entry.data_type == DataType::Hex {
            DisplayFormat::Hexadecimal
        } else {
            DisplayFormat::Decimal
        };
        w.rows.push(Binding::new(space, &entry));
        w.row_styles.insert(
            name.to_string(),
            RowStyle {
                label: (*short).into(),
                format,
                thresholds: vec![],
            },
        );
    }
    Block::fit(w, width)
}
fn note(text: &str) -> Widget {
    let mut w = Widget::new(WidgetKind::Label);
    w.label = text.into();
    w.tone = TextTone::Weak;
    w
}
fn indexed(base: &str, n: usize, label: &str) -> Vec<(String, String)> {
    (0..n)
        .map(|i| (format!("{base}[{i}]"), format!("{label} {i}")))
        .collect()
}
fn refs(v: &[(String, String)]) -> Vec<(&str, &str)> {
    v.iter().map(|(a, b)| (a.as_str(), b.as_str())).collect()
}

// ---------------------------------------------------------------- dashboards

fn operator(p: &Profile) -> Vec<Widget> {
    let third = span(WIDTH, 3, 1, SECTION);
    let two_thirds = span(WIDTH, 3, 2, SECTION);

    // Machine: the state, the task states beneath it, and the commands.
    let left = 300.;
    let mut machine = state(p, "MACHINE_STATE", "Machine state", MACHINE);
    machine.text_size = 1.3;
    let half = span(left, 2, 1, GAP);
    let tasks = grid(
        vec![
            Block::fit(state(p, "SUPERVISOR_STATE", "Supervisor", SUPERVISOR), half),
            Block::fit(state(p, "CONTROL_MODE", "Control", CONTROL), half),
        ],
        2,
        GAP,
    );
    let supply = Block::fit(state(p, "PS_STATE", "Power supply", PS), left);
    let status = column(vec![Block::fit(machine, left), supply, tasks], GAP);
    let cw = inner(two_thirds) - left - GAP;
    let h = (status.height - GAP * 2.) / 3.;
    let commands = column(
        vec![
            buttons(
                vec![
                    button(2, "Standby", true, ButtonStyle::Action),
                    button(3, "On", true, ButtonStyle::Action),
                ],
                cw,
                h,
            ),
            buttons(
                vec![
                    button(1, "Off", false, ButtonStyle::Neutral),
                    button(5, "Reset", true, ButtonStyle::Action),
                ],
                cw,
                h,
            ),
            Block::sized(button(4, "SOFT INTERLOCK", true, ButtonStyle::Danger), cw, h),
        ],
        GAP,
    );
    let machine = group("Machine", row(vec![status, commands], GAP));

    // Interlocks and warnings by name.
    let iw = inner(third);
    let interlocks = group(
        "Interlocks",
        column(
            vec![
                matrix_block(matrix(p, "INTERLOCKS", "Active", 32, Role::Error), iw),
                matrix_block(matrix(p, "WARNINGS", "Warnings", 24, Role::Warn), iw),
            ],
            GAP,
        ),
    );

    // Output: measured current and voltage, the setpoints and load.
    let quarter = span(WIDTH, 4, 1, SECTION);
    let gw = inner(quarter);
    let mut i = reg(p, WidgetKind::Gauge, "I_PS_MEAS", "");
    i.max = 10.;
    i.decimals = 3;
    let mut v = reg(p, WidgetKind::Gauge, "V_PS_MEAS", "");
    v.max = 8.;
    v.decimals = 3;
    let current = group(
        "Current",
        column(
            vec![
                Block::fit(i, gw),
                Block::sized(trend(p, "I_PS_MEAS", "", 60., 3), gw, 80.),
            ],
            GAP,
        ),
    );
    let voltage = group(
        "Voltage",
        column(
            vec![
                Block::fit(v, gw),
                Block::sized(trend(p, "V_PS_MEAS", "", 60., 3), gw, 80.),
                Block::fit(write(p, "V_PS_SETPOINT", "Setpoint", 3), gw),
            ],
            GAP,
        ),
    );
    let half = span(gw, 2, 1, GAP);
    let small = |name: &str, label: &str, decimals: usize| {
        let mut w = readout(p, name, label, decimals);
        w.text_size = 0.75;
        w
    };
    let load = group(
        "Load",
        column(
            vec![
                Block::fit(small("ACTIVE_SETPOINT", "Active setpoint", 3), gw),
                Block::fit(small("ERROR", "Regulation error", 4), gw),
                Block::fit(small("RESISTANCE", "Resistance", 3), gw),
                Block::fit(small("V_DC_LINK", "DC link", 2), gw),
                row(
                    vec![
                        Block::fit(small("CC_TEMPERATURE", "Controller °C", 1), half),
                        Block::fit(small("ANA_TEMPERATURE", "ADC board °C", 1), half),
                    ],
                    GAP,
                ),
            ],
            GAP,
        ),
    );

    // One list of everything that needs attention.
    let mut alarms = Widget::new(WidgetKind::AlarmList);
    alarms.label = String::new();
    alarms.show_inactive = true;
    let alarm = |w: &mut Widget, name: &str, label: &str, rules: Vec<Threshold>| {
        let e = p
            .entries(Space::Register)
            .into_iter()
            .find(|e| e.name == name)
            .unwrap();
        w.rows.push(Binding::new(Space::Register, &e));
        w.row_styles.insert(
            name.into(),
            RowStyle {
                label: label.into(),
                format: DisplayFormat::default(),
                thresholds: rules,
            },
        );
    };
    let t = Threshold::new;
    alarm(&mut alarms, "INTERLOCKS", "Interlocks", vec![
        t(Comparator::Ne, 0., Role::Error, "Interlocked"),
        t(Comparator::Eq, 0., Role::Ok, "Clear"),
    ]);
    alarm(&mut alarms, "MACHINE_STATE", "Machine", vec![
        t(Comparator::Eq, 20., Role::Error, "Interlock"),
        t(Comparator::Ge, 0., Role::Ok, "Normal"),
    ]);
    alarm(&mut alarms, "PS_STATE", "Power supply", vec![
        t(Comparator::Eq, 3., Role::Error, "Fault"),
        t(Comparator::Ge, 0., Role::Ok, "Normal"),
    ]);
    alarm(&mut alarms, "WARNINGS", "Warnings", vec![
        t(Comparator::Ne, 0., Role::Warn, "Active"),
        t(Comparator::Eq, 0., Role::Ok, "None"),
    ]);
    alarm(&mut alarms, "ADC_CONFIG_STATUS", "ADC", vec![
        t(Comparator::Eq, 1., Role::Ok, "OK"),
        t(Comparator::Eq, 6., Role::Info, "Busy"),
        t(Comparator::Eq, 5., Role::Warn, "Defaults applied"),
        t(Comparator::Eq, 0., Role::Warn, "Not configured"),
        t(Comparator::Ge, 2., Role::Error, "Fault"),
    ]);
    alarm(&mut alarms, "ANA_I2C_STATUS", "ADC board I2C", vec![
        t(Comparator::Eq, 0., Role::Ok, "OK"),
        t(Comparator::Eq, 2., Role::Warn, "TMP117"),
        t(Comparator::Eq, 4., Role::Warn, "ADC setup pending"),
        t(Comparator::Ge, 1., Role::Error, "Fault"),
    ]);
    alarm(&mut alarms, "ADC_CAL_STATUS", "ADC calibration", vec![
        t(Comparator::Eq, 1., Role::Info, "Running"),
        t(Comparator::Eq, 3., Role::Warn, "Limits"),
        t(Comparator::Ge, 4., Role::Error, "Failed"),
        t(Comparator::Ge, 0., Role::Ok, "OK"),
    ]);
    alarm(&mut alarms, "PARAMS_STORE_STATUS", "Parameters", vec![
        t(Comparator::Eq, 1., Role::Info, "Busy"),
        t(Comparator::Eq, 5., Role::Warn, "Restored"),
        t(Comparator::Eq, 6., Role::Warn, "Defaults"),
        t(Comparator::Eq, 7., Role::Warn, "Refused"),
        t(Comparator::Ge, 8., Role::Error, "Failed"),
        t(Comparator::Ge, 0., Role::Ok, "OK"),
    ]);
    alarm(&mut alarms, "FW_UPDATE_STATE", "Firmware update", vec![
        t(Comparator::Eq, 5., Role::Error, "Failed"),
        t(Comparator::Eq, 3., Role::Warn, "Install ready"),
        t(Comparator::Ge, 6., Role::Info, "Busy"),
        t(Comparator::Eq, 1., Role::Info, "Staged"),
        t(Comparator::Ge, 0., Role::Ok, "OK"),
    ]);
    alarm(&mut alarms, "MODULATOR_UNDERRUNS", "Modulator", vec![
        t(Comparator::Gt, 0., Role::Warn, "Underruns"),
        t(Comparator::Eq, 0., Role::Ok, "OK"),
    ]);
    let alarms = group("Alarms", Block::fit(alarms, gw));

    column(
        vec![
            row(vec![machine, interlocks], SECTION),
            row(vec![current, voltage, load, alarms], SECTION),
        ],
        SECTION,
    )
    .into_widgets()
}

fn regulation(p: &Profile) -> Vec<Widget> {
    let plots_width = span(WIDTH, 3, 2, SECTION);
    let pw = span(plots_width, 2, 1, SECTION);
    let plots = grid(
        [
            ("I_PS_MEAS", "Current", 3),
            ("V_PS_MEAS", "Voltage", 3),
            ("ACTIVE_SETPOINT", "Active setpoint", 3),
            ("ERROR", "Regulation error", 4),
            ("PWM_DUTY", "PWM duty", 4),
            ("PI_INTEGRAL", "Integral term", 4),
        ]
        .into_iter()
        .map(|(n, l, d)| Block::sized(trend(p, n, l, 30., d), pw, 200.))
        .collect(),
        2,
        SECTION,
    );
    let side = inner(WIDTH - plots_width - SECTION);
    let terms = table(
        p,
        Space::Register,
        "Loop terms",
        &[
            ("PI_PROPORTIONAL", "Proportional"),
            ("PI_INTEGRAL", "Integral"),
            ("PI_FEEDFORWARD", "Feed-forward"),
            ("PWM_DUTY", "PWM duty"),
        ],
        side,
    );
    // Parameters: a write is in force at once; Save Parameters keeps it.
    let gains = table(
        p,
        Space::Parameter,
        "Gains",
        &[
            ("KP", "Kp"),
            ("KI", "Ki"),
            ("FEEDFORWARD_GAIN", "Feed-forward gain"),
            ("FEEDBACK_FILTER_DIVIDER", "Filter divider"),
        ],
        side,
    );
    let rates = table(
        p,
        Space::Register,
        "Rates",
        &[
            ("PWM_FREQUENCY", "PWM"),
            ("ADC_FREQUENCY", "ADC"),
            ("REGULATION_FREQUENCY", "Regulation"),
            ("FEEDBACK_FILTER_FREQUENCY", "Feedback filter"),
            ("TRIGGER_COUNT", "Triggers"),
            ("MODULATOR_UNDERRUNS", "Underruns"),
        ],
        side,
    );
    // The machine state drives the loop (commands 2 and 3); PS_STATE shows
    // what the power supply does.
    let loop_state = Block::fit(state(p, "PS_STATE", "Power supply", PS), side);
    let side_col = group("Regulator", column(vec![loop_state, terms, gains, rates], GAP));

    // Waveform generator across the bottom.
    let fifth = span(inner(WIDTH), 5, 1, GAP);
    let generator = group(
        "Waveform generator",
        column(
            vec![
                row(
                    vec![
                        Block::fit(dropdown(p, "WAVEFORM_MODE", "Shape", WAVEFORMS), fifth),
                        Block::fit(write(p, "WAVEFORM_AMPLITUDE", "Amplitude", 3), fifth),
                        Block::fit(write(p, "WAVEFORM_OFFSET", "Offset", 3), fifth),
                        Block::fit(write(p, "WAVEFORM_FREQUENCY", "Frequency", 2), fifth),
                        Block::fit(write(p, "WAVEFORM_PHASE", "Phase", 1), fifth),
                    ],
                    GAP,
                ),
                Block::fit(
                    note("While Shape is not Off the generator replaces V_PS_SETPOINT. \
                          Keep the frequency near a tenth of the regulation rate for clean \
                          edges; phase applies the next time Shape leaves Off."),
                    inner(WIDTH),
                ),
            ],
            GAP,
        ),
    );
    column(
        vec![row(vec![plots, side_col], SECTION), generator],
        SECTION,
    )
    .into_widgets()
}

fn diagnostics(p: &Profile) -> Vec<Widget> {
    let quarter = span(WIDTH, 4, 1, SECTION);
    let qw = inner(quarter);
    let trips = group(
        "Interlock history",
        column(
            vec![
                matrix_block(matrix(p, "FIRST_INTERLOCK", "First", 32, Role::Error), qw),
                matrix_block(matrix(p, "SECOND_INTERLOCK", "Second", 32, Role::Warn), qw),
                table_dec(
                    p,
                    Space::Register,
                    "",
                    &[
                        ("FIRST_INTERLOCK_TIME", "First at [UTC s]"),
                        ("SECOND_INTERLOCK_TIME", "Second at [UTC s]"),
                    ],
                    qw,
                    0,
                ),
            ],
            GAP,
        ),
    );
    let half_w = span(WIDTH - quarter - SECTION, 2, 1, SECTION);
    let hw = inner(half_w);
    let io = group(
        "Digital I/O",
        column(
            vec![
                matrix_block(matrix(p, "DIG_INPUTS", "Inputs", 32, Role::Info), hw),
                matrix_block(matrix(p, "PS_STATUS", "Power-supply status", 24, Role::Info), hw),
            ],
            GAP,
        ),
    );
    let outputs = group(
        "Outputs",
        column(
            vec![
                matrix_block(matrix(p, "DIG_OUTPUTS", "Digital outputs", 32, Role::Accent), hw),
                matrix_block(matrix(p, "ANA_GPIO_APPLIED", "ADC board lines", 16, Role::Accent), hw),
                table(
                    p,
                    Space::Register,
                    "",
                    &[
                        ("DIG_OUTPUTS", "Digital outputs"),
                        ("ANA_GPIO_APPLIED", "ADC board lines"),
                        ("DAC_SETPOINT[0]", "DAC 0 setpoint"),
                        ("DAC_SETPOINT[1]", "DAC 1 setpoint"),
                        ("DAC_SETPOINT[2]", "DAC 2 setpoint"),
                        ("DAC_SETPOINT[3]", "DAC 3 setpoint"),
                    ],
                    hw,
                ),
            ],
            GAP,
        ),
    );

    let adc = indexed("ADC", 8, "ADC");
    let dac = indexed("DAC_VALUE", 4, "DAC");
    let mut analog_rows = refs(&adc);
    analog_rows.extend(refs(&dac));
    let analog = group(
        "Analog",
        table(p, Space::Register, "", &analog_rows, qw),
    );
    // ADC (ANA18b) board: which inputs settle, and its temperature and I2C state.
    let qhalf = span(qw, 2, 1, GAP);
    let adc_board = group(
        "ADC board",
        column(
            vec![
                matrix_block(matrix(p, "ADC_INPUT_SETTLING", "Input settling", 8, Role::Warn), qw),
                row(
                    vec![
                        Block::fit(readout(p, "ANA_TEMPERATURE", "Board temperature", 1), qhalf),
                        Block::fit(readout(p, "CC_TEMPERATURE", "Controller", 1), qhalf),
                    ],
                    GAP,
                ),
                Block::sized(trend(p, "ANA_TEMPERATURE", "", 600., 1), qw, 80.),
                Block::fit(state(p, "ANA_I2C_STATUS", "Board I2C", ANA_I2C), qw),
                row(
                    vec![
                        Block::fit(readout(p, "ANA_I2C_ERRORS", "I2C errors", 0), qhalf),
                        Block::fit(readout(p, "ANA_I2C_RECOVERIES", "Recoveries", 0), qhalf),
                    ],
                    GAP,
                ),
            ],
            GAP,
        ),
    );
    let mut cal_rows = vec![];
    let off = indexed("ADC_OFFSET", 8, "Offset");
    let gain = indexed("ADC_GAIN", 8, "Gain");
    for i in 0..8 {
        cal_rows.push((off[i].0.as_str(), off[i].1.as_str()));
        cal_rows.push((gain[i].0.as_str(), gain[i].1.as_str()));
    }
    let calibration = group(
        "ADC fine calibration",
        table(p, Space::Parameter, "", &cal_rows, qw),
    );
    let limits = group(
        "Interlock limits",
        table(
            p,
            Space::Parameter,
            "",
            &[
                ("I_PS_INTERLOCK_VAL", "Over-current"),
                ("V_PS_INTERLOCK_VAL", "Over-voltage"),
                ("DC_LINK_LOW_WARNING_VAL", "DC link low, warning"),
                ("DC_LINK_LOW_INTERLOCK_VAL", "DC link low"),
                ("DC_LINK_HIGH_WARNING_VAL", "DC link high, warning"),
                ("DC_LINK_HIGH_INTERLOCK_VAL", "DC link high"),
                ("ANA_TEMP_WARNING_VAL", "ADC board temp., warning"),
                ("ANA_TEMP_INTERLOCK_VAL", "ADC board temperature"),
                ("ANA_FAULT_TIME", "ADC board fault time"),
                ("INTERLOCKS_MASK", "Enabled mask"),
            ],
            qw,
        ),
    );

    // Logger and oscilloscope.
    let half = span(qw, 2, 1, GAP);
    let logger = group(
        "Logger & oscilloscope",
        column(
            vec![
                Block::fit(state(p, "LOGGER_STATE", "Logger", LOGGER), qw),
                Block::fit(state(p, "LOG_DUMP_STATE", "Log dump", LOG_DUMP), qw),
                buttons(
                    vec![
                        button(6, "Start log", false, ButtonStyle::Action),
                        button(7, "Stop log", false, ButtonStyle::Neutral),
                    ],
                    qw,
                    32.,
                ),
                buttons(
                    vec![
                        button(14, "Scope on", false, ButtonStyle::Action),
                        button(17, "Scope off", false, ButtonStyle::Neutral),
                    ],
                    qw,
                    32.,
                ),
                buttons(
                    vec![
                        button(15, "Arm", false, ButtonStyle::Action),
                        button(16, "Stop", false, ButtonStyle::Neutral),
                    ],
                    qw,
                    32.,
                ),
                row(
                    vec![
                        Block::fit(
                            dropdown(
                                p,
                                "OSCILLOSCOPE_TRIG_CHANNEL",
                                "Trigger channel",
                                &(0..8).map(|i| (i, ["ADC 0", "ADC 1", "ADC 2", "ADC 3", "ADC 4", "ADC 5", "ADC 6", "ADC 7"][i as usize])).collect::<Vec<_>>(),
                            ),
                            half,
                        ),
                        Block::fit(
                            dropdown(p, "OSCILLOSCOPE_TRIG_DIR", "Edge", &[(0, "Rising"), (1, "Falling")]),
                            half,
                        ),
                    ],
                    GAP,
                ),
                row(
                    vec![
                        Block::fit(write(p, "OSCILLOSCOPE_TRIG_LEVEL", "Level", 3), half),
                        Block::fit(write(p, "OSCILLOSCOPE_TRIG_POS", "Pre-trigger", 0), half),
                    ],
                    GAP,
                ),
            ],
            GAP,
        ),
    );

    // Device and link.
    let mut link = Widget::new(WidgetKind::DataTable);
    link.label = String::new();
    link.show_header = true;
    link.decimals = 0;
    for (name, label) in [
        ("DS_PACKET_COUNT", "Packets"),
        ("DS_ERROR_COUNT", "Errors"),
        ("CONTROL_INTERFACE", "Control"),
        ("COUNTER_1HZ", "Uptime (s)"),
    ] {
        let e = p
            .entries(Space::SysRegister)
            .into_iter()
            .find(|e| e.name == name)
            .unwrap();
        link.rows.push(Binding::new(Space::SysRegister, &e));
        link.row_styles.insert(
            name.into(),
            RowStyle {
                label: label.into(),
                ..Default::default()
            },
        );
    }
    let mut info = Widget::new(WidgetKind::DeviceInfo);
    info.label = String::new();
    let device = group(
        "Device",
        column(
            vec![
                Block::fit(info, qw),
                Block::fit(readout(p, "FIRMWARE_VERSION", "Firmware", 2), qw),
                Block::fit(link, qw),
            ],
            GAP,
        ),
    );

    column(
        vec![
            row(vec![trips, io, outputs], SECTION),
            row(
                vec![
                    column(vec![adc_board, analog], SECTION),
                    column(vec![limits, calibration], SECTION),
                    logger,
                    device,
                ],
                SECTION,
            ),
        ],
        SECTION,
    )
    .into_widgets()
}

fn configuration(p: &Profile) -> Vec<Widget> {
    let third = span(WIDTH, 3, 1, SECTION);
    let tw = third;
    let t = |label: &str, rows: &[(&str, &str)]| table(p, Space::Parameter, label, rows, tw);
    let output = t(
        "Output",
        &[
            ("I_PS_MAX", "I max"),
            ("I_PS_MIN", "I min"),
            ("V_PS_MAX", "V max"),
            ("V_PS_MIN", "V min"),
            ("I_PS_SETPOINT", "I setpoint (not used)"),
            ("V_PS_SETPOINT", "V setpoint at boot / load"),
            ("V_PS_SETPOINT_MAX", "V setpoint, highest"),
            ("V_PS_SETPOINT_MIN", "V setpoint, lowest"),
            ("TRIG_PERIOD", "Trigger period (not used)"),
            ("DI_DT_MAX", "dI/dt max (not used)"),
        ],
    );
    let filt = indexed("FILTER_COEFFS", 5, "Filter coeff.");
    let mut reg_rows = vec![
        ("FEEDFORWARD_GAIN", "Feed-forward gain"),
        ("KP", "Kp"),
        ("KI", "Ki"),
        ("KD", "Kd (not used)"),
        ("FEEDBACK_FILTER_DIVIDER", "Filter divider"),
        ("V_PS_ERROR_LIMIT", "Error limit at setpoint"),
        ("V_PS_LIMITED_TIME", "Limited, warning time"),
        ("V_PS_SIGNAL_TOLERANCE", "Signal tolerance"),
    ];
    reg_rows.extend(refs(&filt));
    let regulation = t("Regulation", &reg_rows);
    let interlocks = t(
        "Interlocks",
        &[
            ("I_PS_INTERLOCK_VAL", "Over-current"),
            ("V_PS_INTERLOCK_VAL", "Over-voltage"),
            ("DC_LINK_LOW_WARNING_VAL", "DC link low, warning"),
            ("DC_LINK_LOW_INTERLOCK_VAL", "DC link low"),
            ("DC_LINK_HIGH_WARNING_VAL", "DC link high, warning"),
            ("DC_LINK_HIGH_INTERLOCK_VAL", "DC link high"),
            ("ANA_TEMP_WARNING_VAL", "ADC board temp., warning"),
            ("ANA_TEMP_INTERLOCK_VAL", "ADC board temperature"),
            ("ANA_FAULT_TIME", "ADC board fault time"),
            ("INTERLOCKS_MASK", "Enabled mask"),
            ("RESISTANCE_HIGH_INTERLOCK_VAL", "Resistance high (reserved)"),
            ("RESISTANCE_LOW_INTERLOCK_VAL", "Resistance low (reserved)"),
        ],
    );
    let channels = t(
        "Channels",
        &[
            ("I_PS_ADC_CH", "I_PS ADC"),
            ("V_PS_ADC_CH", "V_PS ADC"),
            ("I_GUN_ADC_CH", "I_GUN ADC"),
            ("DAC1_FB_ADC_CH", "DAC 1 feedback ADC"),
            ("DAC2_FB_ADC_CH", "DAC 2 feedback ADC"),
            ("DAC3_FB_ADC_CH", "DAC 3 feedback ADC"),
            ("DAC4_FB_ADC_CH", "DAC 4 feedback ADC"),
            ("I_PS_DAC_CH", "I_PS DAC"),
            ("V_PS_DAC_CH", "V_PS DAC"),
            ("ADC_AVERAGE_SAMPLES", "ADC averaging"),
        ],
    );
    let timing = t(
        "Timing (applied at boot)",
        &[
            ("PWM_CLOCK_DIVIDER_POWER", "PWM clock divider 2^n"),
            ("PWM_PERIOD_COUNTS", "PWM period counts"),
            ("ADC_FREQ_DIVIDER", "ADC divider"),
            ("REGULATION_FREQ_DIVIDER", "Regulation divider"),
        ],
    );
    let off = indexed("ADC_OFFSET", 8, "Offset");
    let gain = indexed("ADC_GAIN", 8, "Gain");
    let mut cal = vec![];
    for i in 0..8 {
        cal.push((off[i].0.as_str(), off[i].1.as_str()));
        cal.push((gain[i].0.as_str(), gain[i].1.as_str()));
    }
    let calibration = t("ADC calibration", &cal);
    let ip = indexed("IP_ADDR", 4, "IP");
    let gw = indexed("GATEWAY_ADDR", 4, "Gateway");
    let dns = indexed("DNS_SERVER_ADDR", 4, "DNS");
    let mask = indexed("NET_MASK", 4, "Mask");
    let mac = indexed("MAC_ADDR", 6, "MAC");
    let mut net = vec![("USES_DHCP", "DHCP"), ("DEVICE_ID", "Device ID")];
    for v in [&ip, &mask, &gw, &dns, &mac] {
        net.extend(refs(v));
    }
    let network = t("Network", &net);

    let half = span(inner(tw), 2, 1, GAP);
    let active = {
        let mut w = reg(p, WidgetKind::StateLed, "PARAMS_SET_ACTIVE", "Active set");
        w.thresholds = PARAM_SETS
            .iter()
            .map(|(v, l)| Threshold::new(Comparator::Eq, *v as f64, Role::Info, *l))
            .collect();
        w
    };
    let flash = group(
        "Parameter sets",
        column(
            vec![
                row(
                    vec![
                        Block::fit(dropdown(p, "PARAMS_SET", "Selected set", PARAM_SETS), half),
                        Block::fit(active, half),
                    ],
                    GAP,
                ),
                buttons(
                    vec![
                        button(9, "Save Parameters", true, ButtonStyle::Action),
                        button(8, "Load Parameters", true, ButtonStyle::Neutral),
                    ],
                    inner(tw),
                    32.,
                ),
                Block::fit(state(p, "PARAMS_STORE_STATUS", "Store", PARAMS_STORE), inner(tw)),
                matrix_block(matrix(p, "PARAMS_SETS_VALID", "Saved sets", 8, Role::Ok), inner(tw)),
                table_dec(p, Space::Register, "", &[("PARAMS_SAVE_TIME", "Active set saved [UTC s]")], inner(tw), 0),
                Block::sized(button(65002, "Reset firmware", true, ButtonStyle::Danger), inner(tw), 32.),
                Block::fit(
                    note("Parameter writes change the live configuration only. Save \
                          Parameters stores them, with the board name, in the selected set. \
                          Load Parameters (OFF or INTERLOCK) loads the selected set into the \
                          parameters and makes it the active set, loaded at every boot. \
                          Selecting alone changes nothing. The names of the sets are on the text consoles \
                          (PARS:LIST, PARS:NAME). Gains, filter divider and interlock \
                          limits are in force at once; the voltage setpoint starts at the loaded \
                          value. Timing, channel and network parameters take effect after Reset \
                          firmware; AD7606C settings after ADC configure."),
                    inner(tw),
                ),
            ],
            GAP,
        ),
    );
    // Firmware update: the download fills the QSPI slot (fw_update.py); Apply
    // installs it into the inactive bank and swaps; Rollback swaps back.
    let fw_update = group(
        "Firmware update",
        column(
            vec![
                Block::fit(state(p, "FW_UPDATE_STATE", "Update", FW_STATE), inner(tw)),
                Block::fit(state(p, "FW_UPDATE_ERROR", "Last error", FW_ERROR), inner(tw)),
                row(
                    vec![
                        Block::fit(readout(p, "FW_UPDATE_PROGRESS", "Progress", 0), half),
                        Block::fit(state(p, "FW_ACTIVE_BANK", "Running bank", FW_BANKS), half),
                    ],
                    GAP,
                ),
                buttons(
                    vec![
                        button(20, "Apply firmware", true, ButtonStyle::Danger),
                        button(21, "Firmware rollback", true, ButtonStyle::Neutral),
                    ],
                    inner(tw),
                    32.,
                ),
                table(
                    p,
                    Space::Register,
                    "",
                    &[
                        ("FW_STAGED_VERSION", "Staged version"),
                        ("FW_OTHER_VERSION", "Other bank version"),
                        ("FW_LAST_RESULT", "Last result"),
                        ("FW_UPDATE_TIME", "Last update step [UTC s]"),
                    ],
                    inner(tw),
                ),
                row(
                    vec![
                        Block::fit(state(p, "CRASH_CAUSE", "Last crash", CRASH_CAUSE), half),
                        Block::fit(readout(p, "CRASH_COUNT", "Crash records", 0), half),
                    ],
                    GAP,
                ),
            ],
            GAP,
        ),
    );
    // RTC (spec rtc_enable): the time in UNIX seconds, its state, and the set.
    let clock = group(
        "Clock (RTC)",
        column(
            vec![
                matrix_block(matrix(p, "RTC_STATUS", "RTC", 4, Role::Info), inner(tw)),
                row(
                    vec![
                        Block::fit(readout(p, "RTC_TIME", "UTC time [s]", 0), half),
                        Block::fit(write(p, "RTC_SET_TIME", "Set to [s]", 0), half),
                    ],
                    GAP,
                ),
                buttons(vec![button(22, "Set time", false, ButtonStyle::Neutral)], inner(tw), 32.),
                // ADC time anchor (spec rtc_timestamps): sample number at a UTC second
                row(
                    vec![
                        Block::fit(readout(p, "ADC_ANCHOR_TIME", "Anchor second [s]", 0), half),
                        Block::fit(readout(p, "ADC_ANCHOR_SAMPLE", "Anchor sample", 0), half),
                    ],
                    GAP,
                ),
            ],
            GAP,
        ),
    );
    row(
        vec![
            column(vec![output, interlocks, timing, flash, fw_update], SECTION),
            column(vec![regulation, channels], SECTION),
            column(vec![calibration, network, clock], SECTION),
        ],
        SECTION,
    )
    .into_widgets()
}

fn adc(p: &Profile) -> Vec<Widget> {
    let quarter = span(WIDTH, 4, 1, SECTION);
    let half = span(WIDTH, 4, 2, SECTION);
    let qw = inner(quarter);
    let hw = inner(half);
    let qhalf = span(qw, 2, 1, GAP);
    let ch = |base: &str| -> Vec<(String, String)> {
        (0..8).map(|i| (format!("{base}[{i}]"), format!("CH{}", i + 1))).collect()
    };

    // The chip: what it is doing, the two commands, and what it reported.
    let mut status = state(p, "ADC_CONFIG_STATUS", "Configuration", ADC_CONFIG);
    status.text_size = 1.2;
    let chip = group(
        "AD7606C",
        column(
            vec![
                Block::fit(status, qw),
                buttons(
                    vec![
                        button(18, "Apply to ADC", true, ButtonStyle::Action),
                        button(19, "Defaults", true, ButtonStyle::Neutral),
                    ],
                    qw,
                    32.,
                ),
                Block::fit(state(p, "ADC_CAL_STATUS", "Calibration", ADC_CAL), qw),
                buttons(
                    vec![
                        button(10, "Calibrate chip", true, ButtonStyle::Action),
                        button(11, "Fine calibrate", true, ButtonStyle::Action),
                    ],
                    qw,
                    32.,
                ),
            ],
            GAP,
        ),
    );

    // Chip-wide conversion settings and the status bits.
    let conversion = group(
        "Conversion",
        column(
            vec![
                Block::fit(par_dropdown(p, "AD7606_OSR", "Oversampling", ADC_OSR), qw),
                row(
                    vec![
                        Block::fit(par_write(p, "AD7606_OS_PAD", "Padding", 0), qhalf),
                        Block::fit(par_write(p, "AD7606_OPEN_DETECT_QUEUE", "Open-det. queue", 0), qhalf),
                    ],
                    GAP,
                ),
                row(
                    vec![
                        Block::fit(readout(p, "ADC_CONFIG_COUNT", "Passes", 0), qhalf),
                        Block::fit(par_write(p, "ADC_CAL_REFERENCE", "Cal reference", 4), qhalf),
                    ],
                    GAP,
                ),
            ],
            GAP,
        ),
    );

    // Digital diagnostics, one switch per check. Interface CRC (bit 2) is
    // left out: the firmware refuses it because it sends no CRC bytes.
    let fourth = span(hw, 4, 1, GAP);
    let diag_bits: &[(u32, &str)] = &[
        (0, "ROM CRC"),
        (1, "Memory CRC"),
        (3, "SPI write err"),
        (4, "SPI read err"),
        (5, "BUSY stuck"),
        (6, "Clock counters"),
        (7, "Interface check"),
    ];
    let mut switches: Vec<Block> = diag_bits
        .iter()
        .map(|(bit, label)| Block::fit(par_bit_dropdown(p, "AD7606_DIAG_ENABLE", label, 1 << bit, OFF_ON), fourth))
        .collect();
    switches.push(Block::fit(readout(p, "ADC_DIAG_ERR", "Errors", 0), fourth));
    let diagnostics = group(
        "Digital diagnostics",
        column(
            vec![
                grid(switches, 4, GAP),
                row(
                    vec![
                        matrix_block(matrix(p, "ADC_CHIP_STATUS", "Chip status", 8, Role::Warn), span(hw, 2, 1, GAP)),
                        matrix_block(matrix(p, "ADC_OPEN_DETECTED", "Open circuit found", 8, Role::Warn), span(hw, 2, 1, GAP)),
                    ],
                    GAP,
                ),
                Block::fit(
                    note("Settings take effect with Apply to ADC (supply OFF or INTERLOCK). \
                          Calibrate chip, then Fine calibrate; both need the supply OFF and the voltage loop off."),
                    hw,
                ),
            ],
            GAP,
        ),
    );

    // One panel per channel: everything the chip lets you set for it.
    let cw = span(qw, 2, 1, GAP);
    let channel = |i: usize| -> Block {
        let bit = 1u32 << i;
        group(
            &format!("CH{}", i + 1),
            column(
                vec![
                    row(
                        vec![
                            Block::fit(par_dropdown(p, &format!("AD7606_RANGE[{i}]"), "Range", ADC_RANGES), cw),
                            Block::fit(par_bit_dropdown(p, "AD7606_BANDWIDTH", "Bandwidth", bit, LOW_HIGH), cw),
                        ],
                        GAP,
                    ),
                    row(
                        vec![
                            Block::fit(par_bit_dropdown(p, "AD7606_OPEN_DETECT_ENABLE", "Open detect", bit, OFF_ON), cw),
                            Block::fit(par_bit_dropdown(p, "AD7606_OV_UV_ENABLE", "OV/UV detect", bit, OFF_ON), cw),
                        ],
                        GAP,
                    ),
                    Block::fit(par_dropdown(p, &format!("AD7606_DIAG_MUX[{i}]"), "Source", ADC_MUX), qw),
                    row(
                        vec![
                            Block::fit(reg(p, WidgetKind::ValueRead, &format!("ADC_RANGE_APPLIED[{i}]"), "Running at"), cw),
                            Block::fit(readout(p, &format!("ADC[{i}]"), "Volts", 4), cw),
                        ],
                        GAP,
                    ),
                ],
                GAP,
            ),
        )
    };
    let channels = column(
        vec![
            row((0..4).map(channel).collect(), SECTION),
            row((4..8).map(channel).collect(), SECTION),
        ],
        SECTION,
    );

    // The numeric trims - the chip's, then the firmware fine calibration on
    // top of them - and, at the right, what the chip reported.
    let tw = inner(span(WIDTH, 4, 3, SECTION));
    let fifth = span(tw, 5, 1, GAP);
    let trims = group(
        "Channel trims",
        row(
            vec![
                table(p, Space::Parameter, "Gain (0–63)", &refs(&ch("AD7606_GAIN_TRIM")), fifth),
                table(p, Space::Parameter, "Offset (×4 LSB)", &refs(&ch("AD7606_OFFSET_TRIM")), fifth),
                table(p, Space::Parameter, "Phase ×1.25 µs", &refs(&ch("AD7606_PHASE_TRIM")), fifth),
                table_dec(p, Space::Parameter, "Fine offset (V)", &refs(&ch("ADC_OFFSET")), fifth, 6),
                table_dec(p, Space::Parameter, "Fine gain", &refs(&ch("ADC_GAIN")), fifth, 6),
            ],
            GAP,
        ),
    );
    let report = group(
        "Chip report",
        table(
            p,
            Space::Register,
            "",
            &[
                ("ADC_ID", "ID"),
                ("ADC_CONFIG_DETAIL", "Detail register"),
                ("ADC_CHIP_STATUS", "Status"),
                ("ADC_OPEN_DETECTED", "Open circuit"),
                ("ADC_DIAG_ERR", "Digital diag err"),
                ("ADC_OV_ERR", "Over-voltage"),
                ("ADC_UV_ERR", "Under-voltage"),
            ],
            qw,
        ),
    );
    column(
        vec![
            row(vec![chip, conversion, diagnostics], SECTION),
            channels,
            row(vec![trims, report], SECTION),
        ],
        SECTION,
    )
    .into_widgets()
}

// ---------------------------------------------------------------- checks

fn walk<'a>(ws: &'a [Widget], out: &mut Vec<&'a Widget>) {
    for w in ws {
        out.push(w);
        walk(&w.children, out);
    }
}
fn check(p: &Profile) {
    let mut all = vec![];
    for d in &p.dashboards {
        walk(&d.widgets, &mut all);
        check_layout(&d.widgets, WIDTH, &d.name);
    }
    let mut bound = std::collections::HashSet::new();
    let mut commands = std::collections::HashSet::new();
    for w in &all {
        for b in w.binding.iter().chain(w.rows.iter()) {
            assert!(b.matches(p), "{} binding {} does not match", w.label, b.name);
            bound.insert((b.space, b.name.clone()));
        }
        if let Some(c) = w.command {
            assert!(p.command(c).is_some(), "unknown command {c}");
            commands.insert(c);
        }
    }
    // DSHub's built-in Read/Write Flash (65000/65001) do what Load/Save
    // Parameters (8/9) do; the dashboard offers those instead.
    for c in p.commands().iter().filter(|c| c.code != 65000 && c.code != 65001) {
        assert!(commands.contains(&c.code), "command {} not on a dashboard", c.name);
    }
    for space in [Space::Register, Space::Parameter, Space::SysRegister] {
        for e in p.entries(space) {
            assert!(bound.contains(&(space, e.name.clone())), "{} not on a dashboard", e.name);
        }
    }
    assert!(
        all.iter().all(|w| !w.confirm),
        "every widget sends without asking"
    );
    let text = p.export().to_string();
    let back = Profile::import(&text).expect("export imports");
    assert_eq!(back.dashboards.len(), p.dashboards.len());
}
fn check_layout(ws: &[Widget], width: f32, name: &str) {
    let r: Vec<[f32; 4]> = ws
        .iter()
        .map(|w| {
            let [x, y] = w.position.unwrap();
            [x, y, x + w.width, y + w.height]
        })
        .collect();
    for (i, a) in r.iter().enumerate() {
        assert!(a[2] <= width + 0.5, "{name}: {} too wide ({} > {width})", ws[i].label, a[2]);
        for (j, b) in r.iter().enumerate().skip(i + 1) {
            let overlap = a[0] < b[2] && b[0] < a[2] && a[1] < b[3] && b[1] < a[3];
            assert!(!overlap, "{name}: {} overlaps {}", ws[i].label, ws[j].label);
        }
    }
    for w in ws {
        if w.kind == WidgetKind::Container {
            check_layout(&w.children, inner(w.width), name);
        }
    }
}

// ---------------------------------------------------------------- maps

/// Registers DSHub shows as bitmasks.
const HEX: &[&str] = &[
    "INTERLOCKS",
    "FIRST_INTERLOCK",
    "SECOND_INTERLOCK",
    "WARNINGS",
    "PS_STATUS",
    "DIG_INPUTS",
    "DIG_OUTPUTS",
    "INTERLOCKS_MASK",
    "ANA_GPIO_APPLIED",
    "ADC_INPUT_SETTLING",
    "FW_STAGED_VERSION",
    "FW_OTHER_VERSION",
    "RTC_STATUS",
    "ADC_ID",
    "ADC_CONFIG_DETAIL",
    "ADC_CHIP_STATUS",
    "ADC_DIAG_ERR",
    "ADC_OPEN_DETECTED",
    "ADC_OV_ERR",
    "ADC_UV_ERR",
    "AD7606_BANDWIDTH",
    "AD7606_DIAG_ENABLE",
    "AD7606_OPEN_DETECT_ENABLE",
    "AD7606_OV_UV_ENABLE",
];

/// The fields of the `typedef struct PACKED { … } <name>;` in a C header,
/// as (type, declarator) with comments removed, and how many elements each
/// declarator holds. `#if (NAME == N)` / `#if NAME` blocks are kept or
/// dropped by the value `config` gives NAME.
fn struct_fields(header: &str, name: &str, config: &dyn Fn(&str) -> i64) -> Vec<(String, String, usize)> {
    let mut text = String::new();
    let mut rest = header;
    // Drop comments first so their text cannot look like declarations.
    while !rest.is_empty() {
        if let Some(r) = rest.strip_prefix("/*") {
            rest = r.find("*/").map_or("", |i| &r[i + 2..]);
            text.push(' ');
        } else if let Some(r) = rest.strip_prefix("//") {
            rest = r.find('\n').map_or("", |i| &r[i..]);
        } else {
            let c = rest.chars().next().unwrap();
            text.push(c);
            rest = &rest[c.len_utf8()..];
        }
    }
    let end = text
        .find(&format!("}}{name};"))
        .or_else(|| text.find(&format!("}} {name};")))
        .unwrap_or_else(|| panic!("struct {name} in header"));
    let start = text[..end].rfind('{').expect("struct body") + 1;
    // Keep the lines whose enclosing #if blocks are all true.
    let mut kept = String::new();
    let mut stack: Vec<bool> = vec![];
    for line in text[start..end].lines() {
        let t = line.trim();
        if let Some(cond) = t.strip_prefix("#if") {
            let cond = cond.trim().trim_start_matches('(').trim_end_matches(')');
            let value = match cond.split_once("==") {
                Some((n, v)) => config(n.trim()) == v.trim().parse::<i64>().expect("#if value"),
                None => config(cond.trim()) != 0,
            };
            stack.push(value);
        } else if t.starts_with("#else") {
            let top = stack.last_mut().expect("#else inside #if");
            *top = !*top;
        } else if t.starts_with("#endif") {
            stack.pop().expect("#endif inside #if");
        } else if t.starts_with('#') {
            panic!("unsupported preprocessor line in {name}: {t}");
        } else if stack.iter().all(|&b| b) {
            kept.push_str(line);
            kept.push('\n');
        }
    }
    kept
        .split(';')
        .map(str::trim)
        .filter(|d| !d.is_empty())
        .map(|d| {
            let mut parts = d.split_whitespace();
            let ty = parts.next().unwrap().to_string();
            let decl: String = parts.collect();
            let count = decl
                .split_once('[')
                .map_or(1, |(_, n)| n.trim_end_matches(']').trim().parse().expect("array size"));
            (ty, decl, count)
        })
        .collect()
}
fn map_line(ty: &str, decl: &str) -> String {
    let base = decl.split('[').next().unwrap();
    let ty = if HEX.contains(&base) { "hex" } else { ty };
    format!("{ty:<12}{decl};\n")
}
fn try_define(header: &str, name: &str) -> Option<usize> {
    header.lines().find_map(|l| {
        let mut w = l.split_whitespace();
        (w.next() == Some("#define") && w.next() == Some(name)).then(|| w.next()?.parse().ok())?
    })
}
fn define(header: &str, name: &str) -> usize {
    try_define(header, name).unwrap_or_else(|| panic!("#define {name}"))
}
/// The three maps from the firmware project at `fw`.
fn firmware_maps(fw: &std::path::Path) -> (String, String, String) {
    let read = |f: &str| {
        std::fs::read_to_string(fw.join(f)).unwrap_or_else(|e| panic!("{}: {e}", fw.join(f).display()))
    };
    let registers_h = "CM4/application/header/ds_sce2_cc_registers.h";
    let parameters_h = "CM4/application/header/ds_sce2_cc_parameters.h";
    let system_h = "CM4/Middlewares/Third_Party/datastream/include/ds_system_register_names.h";

    // The application's datastream config wins over the library defaults.
    let app_config = read("CM4/application/header/ds_app_config.h");
    let default_config = read("CM4/Middlewares/Third_Party/datastream/include/ds_default_config.h");
    let config = |name: &str| -> i64 {
        [&app_config, &default_config]
            .into_iter()
            .find_map(|h| try_define(h, name))
            .unwrap_or_else(|| panic!("#define {name} in the datastream config"))
            as i64
    };

    let header = read(registers_h);
    let read_only = define(&header, "DS_REGISTERS_READ_ONLY_COUNT");
    let mut registers = format!(
        "// SCE2-CC user registers from the SCE2-CC firmware's {registers_h}.\n\
         // Bitmask registers are declared hex.\n\n/**** read only ****/\n"
    );
    let mut elements = 0;
    for (ty, decl, count) in struct_fields(&header, "ds_register_names_t", &config) {
        if elements == read_only {
            registers.push_str("\n/**** read/write ****/\n");
        }
        assert!(
            elements >= read_only || elements + count <= read_only,
            "{decl} straddles DS_REGISTERS_READ_ONLY_COUNT"
        );
        elements += count;
        registers.push_str(&map_line(&ty, &decl));
    }
    assert!(elements > read_only, "registers end before the read/write section");

    let mut parameters = format!(
        "// SCE2-CC parameters from the SCE2-CC firmware's {parameters_h}.\n\
         // Persistent configuration stored in flash.\n\n"
    );
    for (ty, decl, _) in struct_fields(&read(parameters_h), "ds_parameter_names_t", &config) {
        parameters.push_str(&map_line(&ty, &decl));
    }

    let mut system = format!(
        "// System registers are library-managed and read-only from the protocol.\n\
         // Read with command 6 (READ_SYSTEM_REGISTER). From {system_h}.\n\n"
    );
    for (ty, decl, _) in struct_fields(&read(system_h), "ds_system_register_names_t", &config) {
        system.push_str(&map_line(&ty, &decl));
    }
    (registers, parameters, system)
}

fn main() {
    let mut args = std::env::args().skip(1);
    let fw = std::path::PathBuf::from(args.next().expect("SCE-CC_Firmware project folder"));
    let out = args.next().expect("output file");
    let mut p = Profile::template();
    p.id = "sce2_cc".into();
    p.name = "SCE2-CC".into();
    (p.registers_map, p.parameters_map, p.system_registers_map) = firmware_maps(&fw);
    for (space, map) in [
        (Space::Register, &p.registers_map),
        (Space::Parameter, &p.parameters_map),
        (Space::SysRegister, &p.system_registers_map),
    ] {
        if let Err(errors) = parse_map(map, space) {
            panic!("{space:?} map does not parse: {errors:?}\n{map}");
        }
    }
    p.sys_commands.extend(commands());
    p.registers_metadata = register_metadata();
    p.parameters_metadata = parameter_metadata();
    for (s, m) in [(Space::Register, &p.registers_metadata), (Space::Parameter, &p.parameters_metadata)] {
        for name in m.keys() {
            assert!(
                p.entries(s).iter().any(|e| e.name.split('[').next() == Some(name)),
                "metadata for unknown {name}"
            );
        }
    }
    p.dashboards = vec![
        Dashboard { id: "sce2-operator".into(), name: "SCE2 · Operator".into(), widgets: operator(&p) },
        Dashboard { id: "sce2-regulation".into(), name: "SCE2 · Regulation".into(), widgets: regulation(&p) },
        Dashboard { id: "sce2-diagnostics".into(), name: "SCE2 · Diagnostics".into(), widgets: diagnostics(&p) },
        Dashboard { id: "sce2-configuration".into(), name: "SCE2 · Configuration".into(), widgets: configuration(&p) },
        Dashboard { id: "sce2-adc".into(), name: "SCE2 · ADC".into(), widgets: adc(&p) },
    ];
    check(&p);
    std::fs::write(&out, serde_json::to_string_pretty(&p.export()).unwrap()).unwrap();
    println!(
        "wrote {out}: {} registers, {} parameters, {} commands, {} dashboards",
        p.entries(Space::Register).len(),
        p.entries(Space::Parameter).len(),
        p.sys_commands.len(),
        p.dashboards.len()
    );
}
