# SCE2-CC Controller Firmware

## Features and Capabilities

**Firmware version:** 0.33 · **Release:** master `v0.33` · **Date:** 2027-01-01

The SCE2-CC controller firmware gives precise, safe and connected control of the SCE2-CC buck converter. Two processor cores work together: one core controls the power stage at full speed, and the other core connects the device to the operator and to the network. The result is fast regulation, strong protection and simple integration into your control system.

---

## Highlights

- **Dual-core design.** The Cortex-M7 core runs the power control in real time. The Cortex-M4 core runs the network, the parameters and the operator interfaces. Network load never disturbs the regulation.
- **Fine PWM resolution.** A high-resolution timer and a duty modulator give a duty resolution finer than one timer tick.
- **8-channel, 48 kHz measurement.** Every ADC reading of the last 2.5 seconds is kept in memory, together with the values of the voltage loop.
- **Configuration that stays.** 8 parameter sets in external flash, each with two copies. A power loss during a save loses no set.
- **Firmware update over Ethernet in about 25 seconds.** A power cut at any step leaves a bootable image, and a rollback takes one command.
- **Clear machine states.** OFF, STANDBY, ON and INTERLOCK. The voltage loop runs only in ON. OFF and the software interlock turn the outputs off in 0.2 ms, and a limit turns them off within 10 ms.
- **Safe stop on any software failure.** A failure on either core turns the PWM outputs off, writes a crash record and restarts the controller in OFF. The last 32 to 64 crash records stay in flash, also after a power loss.
- **Live data stream.** Every ADC reading and the voltage-loop values at that reading, 48 000 rows each second, stream to a host on UDP port 22012 with no loss, and the regulation is not disturbed.
- **UTC clock that survives a reset.** The real-time clock runs from an external 32.768 kHz oscillator, within 5 ppm in the test, and keeps its time through a reset and a firmware update.
- **Every event has its time.** Crash records on both cores, interlocks, parameter saves, firmware updates and the debug log carry the UTC time, within 1 s in the test.
- **A complete history of all events.** Each interlock, warning, Reset and start stays in flash with its time, about 2000 events, also after a Reset and a power loss.
- **A control panel in each text terminal.** The operator connects with `telnet`, PuTTY or `nc`, and controls the machine with the arrow keys. No other software is necessary.
- **Strong, tested networking.** Eight TCP and UDP services. All were tested with 30-minute stress tests, cable pulls and reconnects, with 0 errors.

---

## 1. Power Control

### High-resolution PWM
- The PWM comes from the STM32H7 high-resolution timer (HRTIM), with a 480 MHz timer clock.
- The operator sets the switching frequency with two parameters: the clock divider (`PWM_CLOCK_DIVIDER_POWER`) and the period (`PWM_PERIOD_COUNTS`).
- The **duty modulator** carries the rounding error from each PWM period into the next period. The average duty is the duty that the voltage loop commands, with a resolution finer than one timer tick.
- A **clamp margin** keeps every single pulse inside the duty limits, not only the average.
- The firmware counts each **modulator underrun**, so no missed period is invisible.

### Synchronized measurement
- The ADC convert pulse (CONVST) comes from the same timer as the PWM. Each sample occurs at the same point of the switching period, in the quiet zone between the switching edges.
- The ADC rate and the regulation rate are integer divisions of the PWM frequency (`ADC_FREQ_DIVIDER`, `REGULATION_FREQ_DIVIDER`).

### Regulation
- A PI voltage loop (`KP`, `KI`) with feed-forward (`FEEDFORWARD_GAIN`). A gain change is in force in less than 0.5 s, without a reboot.
- A configurable feedback filter (`FILTER_COEFFS`, `FEEDBACK_FILTER_DIVIDER`).
- A voltage setpoint (`V_PS_SETPOINT`) that the operator changes at run time. Each parameter set holds its own start setpoint.
- **A setpoint range** that the operator selects for the supply and the load (`V_PS_SETPOINT_MIN`, `V_PS_SETPOINT_MAX`). It applies to the setpoint, the waveform and a loaded set. A write outside it is refused, and the regulation core also limits the value.
- The regulator runs in the ADC interrupt on the Cortex-M7, with low and measured latency.

### Machine states
The machine state controls the voltage loop. The operator changes it with system commands, from any interface in control.

| State | How to get there | Voltage loop |
|---|---|---|
| OFF | at start; command Off (1) from STANDBY or ON; Reset (5) from INTERLOCK | off |
| STANDBY | command Standby (2) from OFF, only with no interlock, no analog board fault and no calibration; or from ON | off (ready) |
| ON | command On (3) from STANDBY, only when the power supply is ready (`PS_STATE`) | on |
| INTERLOCK | any interlock, or the soft interlock (4) | off |

- **No lost command.** Each command goes through a message queue, and a stop always wins over an older start. Tested: 1739 commands in 10 minutes from four interfaces, none lost.
- **The reason for each refused command.** The reply has an error and the number of the reason, for example "an ADC calibration runs". The text consoles and the control panel show it as text. The device never stops on a command (before: a state command stopped the controller).
- Firmware install, parameter load and ADC configure are accepted only in OFF or INTERLOCK, and the ADC calibration only in OFF. Measured: they are refused while the loop runs, and the ADC ranges do not change.
- STANDBY and ON are refused while the ADC is configured or calibrated, while a parameter set loads, and during a firmware installation. Only one of these works runs at a time. Measured: 100 pairs of ADC configure and STANDBY in one network packet, in both sequences; only the first command was done each time.
- `MACHINE_STATE` shows the state of the machine. `PS_STATE` shows what the power supply does: NOT READY, READY, RUNNING or FAULT. `PS_STATUS` gives the details: at the setpoint, limited, the duty at a limit, and the cause of a fault.

### Analog outputs
- Four DAC outputs, with read-back of each DAC through the ADC.
- The current and voltage setpoint outputs are mapped to DAC channels by parameters.

---

## 2. Measurement and Data Acquisition

### AD7606C-18 ADC
- 8 channels, 18-bit, simultaneous sampling at 48 kHz.
- All chip settings are parameters, and the firmware programs them into the chip:
  - the input range of each channel;
  - the bandwidth, the oversampling ratio and the padding;
  - the gain, offset and phase trims of each channel;
  - the diagnostics, the open-circuit detection and the over/under-voltage monitors.
- One command programs the chip from the parameters. Another command restores the factory defaults.

### Single-ended and differential inputs
- Each channel has 12 input ranges: 8 single-ended ranges (±2.5 V to ±12.5 V, 0–5 V to 0–12.5 V) and 4 differential ranges (±5 V to ±20 V).
- One parameter for each channel sets the range and the input mode together. The firmware sets the analog board input switch from it, so the range and the switch always agree.
- The setting is kept in the parameter set and comes back at each boot.
- A mode change uses a safe sequence: the channel never has a single-ended range with a signal on its minus input. The switch follows the chip within 6 ms.
- The firmware marks each channel reading as not valid while its input changes (`ADC_INPUT_SETTLING`).
- After each boot, the channels measure their inputs at once, in the mode of the stored set.
- After a power loss of the analog board, the firmware programs the ADC again automatically.

### Calibration
- Automatic ADC calibration against a reference voltage (`ADC_CAL_REFERENCE`), in the chip and in the firmware.
- The calibration works in each range, single ended and differential. Each channel is calibrated in its own range. Example: a differential channel reads 5.047 V for a 5.048 V input after the calibration.
- A gain and an offset for each channel (`ADC_GAIN`, `ADC_OFFSET`).
- Configurable averaging of the live readings (`ADC_AVERAGE_SAMPLES`).

### ADC store in SDRAM
- Every reading of all 8 channels goes into a 7.5 MB ring in the external SDRAM: the **last 2.5 seconds at 48 kHz**.
- **The voltage loop is in the same store.** Each reading has the values of the loop beside it: the filtered input and output voltages, the setpoint, the proportional, integral and feed-forward terms, and the duty. No time alignment is necessary.
- **Flags in each reading** show if the loop ran on it, if the duty is at a limit, and where the setpoint came from: the fixed setpoint or a waveform.
- A DMA engine copies the readings in blocks of 250 samples. The block copy takes about 120 µs of each 5.2 ms period, and the processor does not wait.
- Each block has a header with a sequence number, the absolute sample number and the sample rate.
- One command freezes the store, so a capture stays in memory for analysis.
- Tested: 0 blocks lost in a 10-minute run of the voltage loop. The stored values agree bit for bit with the filter computed again from the ADC readings.
- The console command `ADC:STORE` shows the state of the store and checks its blocks. `ADC:STORE REG` prints the newest regulation samples.

---

## 3. Protection and Diagnostics

### Interlocks
The firmware stops the voltage loop when an interlock trips, and the machine goes to INTERLOCK. Measured: the outputs are off 0.2 ms after the software interlock, and at most 10 ms after a voltage or temperature passes its limit (the limits are checked 100 times each second). Before: up to 15 ms. The interlocks are checked from the start. Each interlock can be enabled or disabled with a mask (`INTERLOCKS_MASK`). The limits and the mask are parameters: a change, or the load of a set, is in force at once, without a reboot.
- external interlock input (checked when the CC board pins are assigned);
- **lost measurement signal:** the regulation core compares the output voltage with the duty and the DC link. Measured with an open output voltage wire: the outputs are off after 2.9 ms at a setpoint of 1.7 V, and after 7.4 ms at 1.0 V (before: no stop and no warning);
- power supply voltage limit and current limit, each in both directions; the current limit works on a selectable ADC channel (`I_PS_ADC_CH`);
- analog board absent, I2C fault with no recovery for a set time (`ANA_FAULT_TIME`, default 3 s), or a power loss of the analog board;
- ADC readings stopped (the regulation core stops its outputs by itself), ADC setup failed, or a measurement that is not a number;
- DC link too low (in ON) or too high, and analog board temperature too high, each with its own warning limit;
- each core checks that the other one runs: if a core, the supervisor or the power supply task stops, the outputs go off in about 0.1 s; if the machine task stops, in about 0.3 s;
- the default parameters are in use after a start: one Reset accepts them;
- power stage fault input (checked when the CC board pins are assigned);
- software interlock (on command).

**CAUTION: no over-current protection without a current sensor.** The current limit works only when a current sensor is connected and `I_PS_ADC_CH` selects its channel. Until then, a short or an overload of the output does not stop the converter.

### Warnings
The firmware reports conditions that need the attention of the operator:
- an interlock is disabled by the mask;
- DC link or analog board temperature near its limit;
- the voltage loop does not follow its setpoint for a set time (`V_PS_LIMITED_TIME`);
- a setpoint outside its range after a load: the firmware uses the limit;
- parameter store events (a set was restored from its second copy, the defaults are in use, or a flash fault);
- analog board I2C fault, and a separate warning for its temperature sensor;
- PWM or ADC timing parameter refused, the default is in use;
- firmware update fault;
- a crash at the last run, and a memory allocation failure.

**In plain words.** `STATE:GENERAL:S` (USB console and TCP port 22008) and the USB information page show each active interlock and warning by name, the first and the second interlock with their UTC times, and the interlocks that the mask disables. The names are the same as in DSHub. `STATE:GENERAL` gives the same data as numbers, in one line for a script.

**Latched by design.** The firmware only sets a warning or an interlock bit. Only the operator Reset clears it, so no fault can go unseen.

### History of the interlocks and warnings
- **Nothing is lost at the Reset.** Each new interlock and warning, each operator Reset and each start of the board is one event with its number, its UTC time, and the states of the machine and the power supply. Before, only the first two interlocks had a time, and the Reset erased them.
- **It stays without power.** The external flash keeps the newest 1921 to 2048 events. Measured: after a power cut, 1986 of 1986 events were there.
- **Complete under load.** Measured: 1000 Resets while other tasks set warnings gave 6000 events, with none lost and none double.
- **Easy to read.** The console command `STATE:HISTORY` (USB and TCP), and the history page of the control panel (key H). If the clock is not set, an event shows the time since the start.
- **Written in the background.** A low-priority task writes the flash. If the flash has a fault, the Reset works, the newest 128 events stay in memory, and the display shows the fault.

### Analog board supervision
- The I2C bus to the analog board recovers automatically from a stuck bus, at boot and during operation.
- Status registers show the bus state, the error count and the recovery count.
- The board temperature (TMP117) is monitored.

### Built-in diagnostics
- `sys-stats`: heap use, network buffers, network receive and transmit counters, network error counters, console time-outs, and the lowest free main stack (interrupt stack) since the boot.
- `task-stats`: the state, priority, free stack and CPU time of each task. The output is always safe: it never writes past its buffer.
- Stack overflow detection: an overflow of a task stack is a fatal failure (see below), with the name of the task in the crash record. Before, an overflow could damage other data without a report.
- Memory allocation failures are counted in `sys-stats`, with the task and the size of the last request, and set a warning. The controller continues; the network stack handles a buffer that it cannot get.
- Interrupt timing measurement for the Cortex-M7 (a build option).

### Safe stop and crash records
- **Each software failure has a defined reaction, on both cores:** a failed software check (assert), a stack overflow, the four processor fault types, a hardware set-up failure and a failed task or queue creation.
- **The power stage goes off first.** The failed core turns the PWM outputs off with a direct register write, before any other step. Measured: the outputs are off after a fault on either core (before: after a Cortex-M7 fault, the PWM continued with the last duty and no regulation).
- **Restart in OFF.** The controller then restarts automatically and starts in OFF, so the supply does not start again without an operator command. Before, the controller stayed dead until a power cycle. With a debugger connected, the core stops instead, for analysis.
- **Crash records that stay.** Each record holds the cause, the core, the task, the source file and line, the program counter and the fault registers. The record survives the restart in internal memory, and the controller then copies it to the external flash: the last 32 to 64 records stay after a power loss.
- **Reports at the next start:** the console command `FW:CRASH` (a list, the details of one record, or erase), a line in the debug log, the registers `CRASH_COUNT` and `CRASH_CAUSE`, and a warning bit.
- **The time of each crash.** A record holds the UTC second of the crash with the uptime. Records of an earlier firmware still read, as "time not known".
- **No crash loop.** After 3 crashes in a row with no record saved, the controller stops in a safe state instead of a restart.

---

## 4. Configuration, Parameters and Clock

- **8 parameter sets** in the external QSPI flash. The operator selects, saves and loads a set with one command.
- **A name for each set.** The operator gives a stored set a name of up to 31 characters, for example "Low ripple test". The console commands `PARS:LIST` and `PARS:NAME` show and change the names on USB and TCP. The set and its name are written together, so a reset during the write never mixes them.
- **Sets stay through firmware changes.** A set that has fewer parameters than the firmware still loads, and the new parameters get their defaults.
- **Power-loss safe.** Each set has two copies (A/B). A power loss during a save never destroys a set.
- If a stored set is damaged, the firmware uses the good copy and sets a warning.
- No writes to the internal code flash, so a save never stops the code.
- **Name in the network.** Computers in the same network find the board by its name, `SCE2-CC` (LLMNR). Tested with 1000 questions, all answered.
- The network settings are parameters: DHCP or a fixed IP address, the gateway, the DNS server, the net mask and the MAC address.
- Every parameter value is checked before the firmware accepts it.
- **One parameter source.** The gains, the feedback filter divider, the interlock limits and the interlock mask exist only as parameters. A parameter write or the load of a set is in force in less than 0.5 s. A tune is kept with one Save.

### Real-time clock (UTC)
- The real-time clock of the Cortex-M4 runs from the external 32.768 kHz oscillator of the module (LSE in bypass mode). Measured rate: +4.8 ppm against the 25 MHz main oscillator over 41 minutes.
- **The time stays through a reset.** A pin reset, a software reset, command 255 and a firmware update with a bank swap changed the time by 3 ms or less.
- **The time stays through a power cut** when a 3 V cell is connected to the coin-cell input of the module. Measured: cuts of 12 s and 16 s changed the time by 2 ms or less. Without a cell, the clock starts as "not set".
- **Set and read on every interface:** the registers `RTC_TIME` and `RTC_STATUS`, the register `RTC_SET_TIME` with system command 22, and the console commands `RTC:GET` and `RTC:SET`. A set needs the control interface; a value out of the range 2000–2099 is refused.
- **Clear state.** `RTC_STATUS` shows when the clock runs, when its source is the oscillator, when the time is valid, and when the oscillator failed. A lost time reads as "not set", never as a false date.
- **Time stamps everywhere (UTC):**
  - the first and the second interlock (`FIRST_INTERLOCK_TIME`, `SECOND_INTERLOCK_TIME`), cleared only by the operator Reset;
  - the last Save of the active parameter set (`PARAMS_SAVE_TIME`) and the last firmware update step (`FW_UPDATE_TIME`, `FW:STATUS`), stored with the record, so they stay after a power loss;
  - each debug log message (TCP 22020), in ms;
  - a UTC line on the USB info page.
- **ADC time anchor** (`ADC_ANCHOR_TIME`, `ADC_ANCHOR_SAMPLE`): the RTC time (UTC) of each stored or streamed ADC sample, within 3 ms of the RTC in the test.
- **Never a false date.** When the time is not set, each record shows "not set" (0, or the uptime in the log).
- **A failed oscillator does not stop the controller.** If the oscillator does not start within 5 s, or its clock security system sees it stop, the controller starts and runs without the clock, and the status shows the failure.

---

## 5. Connectivity

### Network services
| Service | Port | Use |
|---|---|---|
| Datastream over TCP | 22009 | Register read and write, high throughput |
| Datastream over UDP | 22011 | Register read and write, low latency; search for boards |
| Data stream over UDP | 22012 | Continuous ADC and voltage-loop data, 48 000 rows/s |
| Command console over TCP | 22008 | Text commands and diagnostics |
| Debug log over TCP | 22020 | Debug messages |
| Control panel over TCP | 22030 | Live screen and control in a text terminal |
| Firmware update over TCP | 22025 | Firmware download |
| Log dump over TCP | 22010 | Logger data as text |

All services are in one range, 22008 to 22030: one firewall rule is enough. Only the search for the board by its name uses the standard LLMNR port, UDP 5355. No number has a registered name of a different service. The build stops if two services have the same number.

### Datastream register interface
- A flat register table: 86 read-only status registers and 17 read/write control registers, read and written by index. No register copies a parameter.
- **Up to 134 000 reads per second** with pipelined TCP requests: up to 96 requests in one write, and all replies in one TCP segment.
- About 1 700 single reads per second, request by request.
- Control is given to one interface at a time (TCP console, TCP datastream, UDP datastream, USB or the control panel). Write commands from the other interfaces are refused. Each interface can release the control. The control does not stay when its TCP client leaves or is lost, and the USB console releases it after 15 minutes with no input.
- A second client is refused clearly within 50 ms, and a reconnect works on the first attempt.

### Data stream (UDP 22012)
- **Every reading, live.** One source with 16 channels: the 8 ADC channels (raw counts, with the scale and offset to volts) and the voltage-loop values of the same reading (input and output voltage, setpoint, proportional, integral and feedforward terms, duty, and the row flags).
- **No loss at the full rate.** Tested: 16 channels at 48 kHz for 10 minutes, 1 309 101 packets and 28.8 million rows, 0 lost; the streamed rows are equal, bit for bit, to the ADC store.
- **Choose what you need.** A channel mask, and a decimation of 1 to 32 767 that takes every Nth row or the mean of N rows.
- **Exact time and loss detection.** Each packet has a sequence number, the absolute sample number of its first row, and the number of rows that the device could not send. The host builds the time axis from the sample number.
- **Self-describing.** The host reads the channel names, units, types, scale and offset from the device; a range change or a calibration is marked in the data.
- **Safe for the control.** One host at a time, with a lease of 2 s. The stream reads only the newest data from fast internal RAM and runs below the other tasks: no PWM period is lost and the ADC interrupt moves by at most 0.15 µs, also with the voltage loop on. The register link keeps its speed. A live window of 36 ms absorbs network load: under a UDP flood of 180 s, 0 rows were skipped. If the device is late by more than that, it skips rows to protect the control, and the host sees each skipped row. The stream continues while the ADC store is frozen.
- **Host tool:** `ds_stream.py` (describe, status, stream with loss checks, CSV export in volts).

### USB console
- A USB virtual serial port gives the same text commands as the TCP console, and a live information page with the interlocks and warnings by name.
- **Paste and script.** The console reads each character at full USB speed. Tested: 200 commands in one paste, 200 correct answers in sequence. A line of more than 59 characters is refused with a message, so a cut command never runs.
- **Two consoles at the same time.** The USB and the TCP console share the commands safely: one command runs at a time, and the other console waits or gives "Console busy" after 2 s. A client that is lost, or that does not read, does not stop the other console.
- **Ready at once.** The console answers about 0.2 s after the USB port comes up (before: 4.9 s).

### Control panel in a text terminal (TCP 22030)
- **No installation.** The firmware draws the screen (80 × 24). Each PC with `telnet`, PuTTY or `nc` is an operator station.
- **Live.** The machine state, the measured values with their limits, the interlocks and the warnings by name, 4 pictures each second.
- **Complete.** The state commands, the setpoint, the parameter sets with their names, the waveform generator, the interlock and warning limits, and the history of all events.
- **View only at the start.** A session changes nothing until the operator takes the control. If another interface has the control, the panel asks first.
- **Safe entry.** An entry field changes nothing before Enter. ON, Load, Save, a waveform start and each change of a limit ask first, and the default answer is "No".
- **Clear reasons.** A refused command shows why, and what to do next.
- **A lost connection cannot go unseen.** If a session with the control is lost in ON, the machine stays ON, the control is free, and a warning stays until the operator Reset. The TCP datastream and the TCP console do the same.

### DSHub operator interface
- A ready-made DSHub profile gives a graphical operator panel with all registers, parameters and commands.
- The profile is generated from one source file, so it always matches the firmware.

### Robust network stack
- FreeRTOS+TCP V4.4.2 with a reviewed and tested STM32H7 Ethernet driver.
- Recovers by itself from a cable pull, a DMA or MAC error, or a failed start, with no reset.
- Sees each link loss longer than 1.1 s (tested with 40 losses of 2 to 15 s). The network replies again 2 s (mean) after the link returns, and the LED shows the state of the link.
- Hardware address filters (no promiscuous mode) and strict IP checks.
- Tested: 30-minute stress test with 0 errors, 0 lost frames and 0 % ping loss.

---

## 6. Firmware Update

- **Update over Ethernet, with no programmer.** The host tool `fw_update.py` sends the image and starts the install: about **25 seconds** from the start of the download to the new firmware.
- **Two flash banks.** The new image goes into the bank that does not run. The running image is never written.
- **Checked before use.** The image has a header with a CRC-32. The firmware checks the download, the copy in flash and the vector table before it starts the new image.
- **Power-cut safe.** Tested with a reset at each of the 6 install steps, and with two real power cuts. The device always starts a good image.
- **One-command rollback.** The previous firmware stays in the other bank. A rollback is a bank swap, with no copy.
- **Safe operation.** The install and the rollback are accepted only from the interface in control, and only when the supply is off or in interlock.
- Status registers show the update state, the progress, the image version and the last result.
- Each firmware has a version number (`X.YZ`). The control panel, the USB page, the debug log, `FW:STATUS`, the discovery and the register `FIRMWARE_VERSION` show it. `CHANGELOG.md` lists the changes of each version.

---

## 7. Quality and Reliability

- Every change follows a written specification with tests before and after the change.
- Regression test lists for the base system, the network, the parameters, the console and the memory layout.
- A maintained memory map and heap budget: each task stack is sized from its measured worst case (all console commands, datastream writes, a firmware download, calibration, an I2C fault, a cable pull and the 30-minute network stress test), and keeps at least 25 % free. The main stack of each core keeps more than 40 % free.
- A repeatable worst-case stack test (`stackrun.py`) is part of the release checks.
- A 30-minute network stress test is part of each release check.

---

## In Development

These features are in the specifications, and they are not yet available in this release:
- **SD card time stamps:** the FAT file date and the logger file names and lines in UTC. In the firmware; the test on a board with an SD card is open.
- **Power supply control lines** (on/off, remote/local, external interlock and fault inputs) when the CC board pins are assigned.
- **Oscilloscope and post-mortem capture** from the 2.5-second ADC store, with trigger, pre-trigger and post-trigger data.
- **Multi-request UDP datagrams:** up to 184 register requests in one datagram.
- **Faster cable-loss detection** (today about 15 s).

---

*This document lists the features of the firmware release above. It is updated with each new feature.*
