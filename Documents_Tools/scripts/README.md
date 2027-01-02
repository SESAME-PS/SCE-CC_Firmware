# Scripts for operators and specs

These scripts are the shared tools of the project. Operators use them, and each spec uses them. Do not copy a script into a spec folder to change it: improve it here, and keep its old use working.

## Settings

| Variable | Default | Use |
|---|---|---|
| `DS_BOARD_IP` | `10.1.22.208` | Board IP for all network scripts |
| `DS_OLD_PORTS` | not set | `1`: use the port numbers of firmware 0.3 and older. `fw_update.py` does not need it: it tries both |
| `DS_CONSOLE` | the SCE2-CC USB serial port (`/dev/serial/by-id/...`) | USB console port for `con.py` |
| `STM32_PROG` | `/opt/stm32cubeprog/...`, then the CubeIDE plugin | `STM32_Programmer_CLI` for the SWD scripts |

## Board access

| Script | Use |
|---|---|
| `dsreg.py [udp] ARG ...` | Datastream. I is a number or a name from the headers (`r:V_PS_MEAS`, `r:ADC[3]`): `ctl` take the write control and `rel` release it (the firmware also releases it when the TCP connection closes, so put `ctl` and the writes in one command), `sys:N` system command, `r:I` / `rf:I` read a register (raw / float), `w:I=V` write (V: integer, `0x` hex, or float such as `1.0`); `p:I` read and `wp:I=V` write a parameter (live, no Save) |
| `con.py [-t S] [LINE ...]` | USB console: send lines, print the reply; log in `$TMPDIR/sce_console.log`. It sends one character at a time, because firmware 0.33 and older loses the rest of a USB packet |
| `board_ports.py` | The port table for all scripts, read from `application_config.h` and `ds_app_config.h`. Do not write a port number in a script: use this module. Run it to print the table |
| `quiet.sh` | Stop the 1 s info page of the USB console |
| `stats.py [CMD ...]` | TCP console (port 22008); default `sys-stats` and `task-stats` |
| `ds_stream.py BOARD CMD ...` | Data stream (UDP 22012): `describe [SRC]`, `status`, `probe SRC`, `lease SRC [MS]`, `stream SRC [--mask M] [--decimation N] [--mode pick\|mean] [--seconds S] [--csv F [--eng]] [--require-clean]`. Runs the client of the datastream library (`tools/test_stream.py`) |

## Test dashboard

`testdash.py LOGDIR [PORT]` is the local test dashboard of all specs (user rule, 2026-12-23). Start it from the spec folder before the rig tests, and open `http://127.0.0.1:8765` in the browser pane:

```bash
TMPDIR=$TMPDIR setsid nohup python3 ../../scripts/testdash.py logs 8765 >/dev/null 2>&1 &
```

- **Step line:** write one line for each test step into `logs/dash_status.txt`. The dashboard shows the last line.
- **Rig flag:** the board is polled (TCP console `sys-stats` and `task-stats` every 10 s) only while the step line contains `[rig]`. Write `[rig]` when the orchestrator gives you the rig. Remove it, or stop the dashboard, when you release the rig.
- **Quiet flag:** add `[nopoll]` for measurements that must be quiet (ISR profile, heap baseline). The poll also pauses during a flash, `netstress.py`, `stackrun.py` and `pset.py`.
- **Shown:** board uptime (it restarts after a flash or a ping loss of 3 s or more), the System and Tasks tables (free stack against the sizes in `heap_section.py`), charts of ping, heap, network buffers and stream rows and gaps, the newest logs and the live `$TMPDIR/*.out` output.

## Firmware

| Script | Use |
|---|---|
| `build.sh [clean]` | Build CM7, then CM4, with the `Makefile` at the top of the repository; print the warnings. No IDE is necessary. Products: `CM?/Release_Combined/`. For a new source file, add one line to `CM7/sources.list` or `CM4/sources.list`, in the sequence of CubeIDE: by folder, then by file name |
| `build_flash_stlink.sh` | `build.sh`, then `flash_stlink.sh` |
| `build_flash_jlink.sh` | Build, flash with the J-Link, reset |
| `flash_stlink.sh [HEX]` | Flash the combined CM4 hex (it holds CM7) with the ST-LINK, verify, reset |
| `make_image.py BIN` / `--check FWU` | Make or check the update image `.fwu` |
| `fw_update.py IP FWU [--apply]` / `--rollback` | Firmware update over Ethernet (port 22025). It reads the update state from `FW:STATUS` (port 22008), so it works between firmwares with different register numbers |

## Checks with no board

`check_all.sh [--slow] [--ide] [NAME ...]` runs the checks that need no board. Run it before each commit that changes the firmware, a script or a document with port numbers. It shows one line for each check, and returns an error if one fails.

| Call | Checks | Time |
|---|---|---|
| `check_all.sh` | 4 host tests and 7 check scripts of [`../test_scripts`](../test_scripts/README.md) | about 3 s |
| `check_all.sh --slow` | also the waveform, duty and control panel tests | about 80 s |
| `check_all.sh --ide` | also `check_ide.py`: build a copy with STM32CubeIDE, and compare source files, options, link sequence and images with the `Makefile`. Run it after a change of `.cproject`, the `Makefile` or a `sources.list` | about 2 minutes |
| `check_all.sh NAME ...` | only these checks, for example `panel_t2` | |

It needs `gcc`, `python3` and the datastream submodule. The panel tests use fixed TCP ports of this computer (2105 to 2142), so do not run `--slow` two times at the same time. `feedback_filter_test` is not in the script (misc_issues M38).

## Diagnostics

| Script | Use |
|---|---|
| `swdstate.sh CM4\|CM7 [ELF]` | Core state over SWD: DHCSR, PC, LR, fault registers, HRTIM outputs (halts the core) |
| `swd_probe.py` | Module for the test scripts: read and write the memory with no halt, over the J-Link or the ST-LINK. `swd_probe.py sim on\|off`: the simulated ANA board of a test build with `ilk_test.patch`, only on a board with no power stage. Then start the test scripts with `SIM_BOARD=1` |
| `rtcstate.sh` | RTC, backup domain and VBAT state over SWD (ST-LINK, no halt): `RCC_BDCR` (LSE, bypass, CSS, RTC clock), `RCC_CSR`, the reset flags, `PWR_CR1/CR2/CR3`, and the RTC time, prescalers and `BKP0R` |
| `clk7.sh [ELF]` | CM7 `SystemCoreClock`, `SystemD2Clock`, TIM5 prescaler and the real clocks from RCC, over SWD (no halt) |
| `read_prof.py CM7.elf` | CM7 ISR profile over SWD (profiling build) |
| `pcapsum.py FILE [FROM] [TO]` | List the packets of a tcpdump capture |

Tests for the regression lists are in [`../test_scripts`](../test_scripts/README.md).
