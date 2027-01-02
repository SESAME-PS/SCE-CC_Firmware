# Changelog

All firmware versions of the SCE2-CC controller, the newest first.

- **Version format:** `X.YZ`, from version 0.31. The last digit increases at each merge that changes the firmware (0.31, 0.32, and 0.40 after 0.39). A larger step is a decision of the user. A change of documents, scripts or specs only gives no new number.
- **One place:** `Common/header/fw_version.h`. Each version has a git tag, for example `v0.31`.

## 0.35 (2027-01-02)

- **A build without the IDE.** One command, `Documents_Tools/scripts/build.sh`, builds the firmware from a new clone. STM32CubeIDE makes the same image.
- **The same functions as 0.34.** No firmware code changed, only the version number. The linker puts the files in a different sequence, so many functions have a new address.

No change to registers, parameters, ports or stored sets. What a user must change:

- **Crash records:** use the files of the correct build (`.elf`, `.map`) to find an address. An address of 0.34 is not correct for 0.35.
- **A new source file** needs one line in `CM7/sources.list` or `CM4/sources.list`.

## 0.34 (2027-01-01)

- **Two consoles at the same time.** The USB and the TCP console no longer mix their commands and answers. One command runs at a time. If the other console is busy for more than 2 s, the reply is "Console busy. Send the line again."
- **Paste and scripts on the USB console.** The console reads all characters at full USB speed. Before, it kept only the first character of each USB packet. CR, LF and CR LF are each one line end.
- **Long lines are refused.** A line of more than 59 characters on the USB console gives "Line too long" and does not run. Before, the first 60 characters ran.
- **Ready at once.** The USB console answers 0.2 s after the USB port comes up (before: 4.9 s).
- **A client that does not read** no longer stops a console. After 2 s, the rest of that output is dropped. `sys-stats` counts these cases on the new line "Console".

No change to registers, parameters, ports or stored sets. What a user must change:

- **Scripts** that send a line of more than 59 characters to the USB console must send a shorter line.

## 0.33 (2027-01-01)

- **No lost command.** The board does all commands one after the other, and a stop always wins over an older start. Before, an ON directly after an OFF could cancel the OFF.
- **A faster stop.** OFF, STANDBY and the soft interlock turn the outputs off in 0.2 ms (before: 15 ms at most). A voltage or temperature limit turns them off within 10 ms.
- **The reason for a refused command.** The value field of the datastream reply has the number of the reason (1 to 15). The consoles and the control panel show it as text. The datasheet has the list.
- **Only one work at a time:** an ADC calibration, an ADC setup, a Load, an installation or a rollback. STANDBY and ON are refused until it ends.
- **New names:** `PS_STATE` 2 is RUNNING (before: ON), and `SUPERVISOR_STATE` 1 is OK (before: ON). The numbers are the same.
- A firmware installation starts at once, also when a silent client is connected to the update port.

Not tested yet with the final build: the stop times at a real output voltage. The stop times above are from the build before it.

No change to register numbers, parameter numbers or ports. What a user must change:

- **Scripts** that send STANDBY directly after a Load or an ADC setup must first wait for its end in the status register.
- **DSHub:** import the new profile to see the new state names. The old profile still works.

## 0.32 (2026-12-30)

- **History of all interlocks and warnings.** Each interlock, warning, Reset and start of the board stays in the flash with its time, also after a Reset and a power loss (about 2000 events). Read it with the console command `STATE:HISTORY`, or the key H of the control panel.
- The key line of the main page of the control panel no longer shows "Arrows move". The arrow keys work as before.

No change to registers, parameters or clients. A user must change nothing.

## 0.31 (2026-12-29)

- **All network ports have new numbers.** The old numbers are registered for other services. The new numbers are in one range, and none of them is registered.

| Service | Old | New |
|---|---|---|
| Text console | TCP 2008 | TCP 22008 |
| Datastream | TCP 2009 | TCP 22009 |
| Log dump | TCP 2011 | TCP 22010 |
| Datastream and search for boards | UDP 2011 | UDP 22011 |
| Data stream | UDP 2012 | UDP 22012 |
| Debug log | TCP 2020 | TCP 22020 |
| Firmware update | TCP 2025 | TCP 22025 |
| Control panel | TCP 2030 | TCP 22030 |

What a user must change:

- **Clients, scripts and firewall rules** must use the new numbers. The board refuses the old TCP numbers and does not answer on the old UDP numbers.
- **DSHub** must search on UDP 22011 and connect to the new numbers.
- **Firmware update:** use the new `fw_update.py`. It works with the old and the new numbers. An older one cannot update a board with this firmware.

## 0.3 (2026-12-29)

- **Corrected:** a computer that asked for the board by its name (for example `ping SCE2-CC`) could restart the Cortex-M4 and thus switch the output off. The board now answers these questions reliably.
- **IPv6 is off.** The board never had an IPv6 address.

A user must change nothing.

## 0.2 (2026-12-29)

The first version with a maintained number. It has all changes up to this date. The most recent changes are:

- **Power supply task:** one task judges the power supply and the regulation (`PS_STATE`, `PS_STATUS`). A lost output voltage signal stops the output (interlock 26). The setpoint has a range (`V_PS_SETPOINT_MIN`, `V_PS_SETPOINT_MAX`).
- **Write control:** a client can release the write control, and a lost client gives it back.
- **Version number:** the control panel, the USB statistics page, the debug log (port 2020), `FW:STATUS`, the discovery and the register `FIRMWARE_VERSION` show it.
- **Name:** the USB name of the board is `SCE2-CC` (before: `SCE2-bCC`). The network host name is `SCE2-CC` (before: `SCE2-tCC`).

What a user must change:

- **Register numbers:** `REGULATOR_STATE` is removed, so each register number above 3 is one lower. Import the DSHub profile again. Change each program that uses fixed register numbers.
- **`STATE:GENERAL`** gives four state numbers, not five.
- **USB port name:** a terminal session that uses the port name with `SCE2-bCC` must use the name with `SCE2-CC`.

Known limit: there is no over-current protection without a current sensor. A short or an overload of the output does not stop the converter.

## 0.1

All firmware before 2026-12-29. The number did not change in this time. The update registers show it as `0x0010`.
