# Scripts for operators and specs

These scripts are the shared tools of the project. Operators use them, and each spec uses them. Do not copy a script into a spec folder to change it: improve it here, and keep its old use working.

## Settings

| Variable | Default | Use |
|---|---|---|
| `DS_BOARD_IP` | `10.1.22.208` | Board IP for all network scripts |
| `DS_CONSOLE` | the SCE2-CC USB serial port (`/dev/serial/by-id/...`) | USB console port for `con.py` |
| `STM32_PROG` | `/opt/stm32cubeprog/...`, then the CubeIDE plugin | `STM32_Programmer_CLI` for the SWD scripts |

## Board access

| Script | Use |
|---|---|
| `dsreg.py [udp] ARG ...` | Datastream: `ctl` take control, `sys:N` system command, `r:I` / `rf:I` read a register (raw / float), `w:I=V` write (V: integer, `0x` hex, or float such as `1.0`) |
| `con.py [-t S] [LINE ...]` | USB console: send lines, print the reply; log in `$TMPDIR/sce_console.log` |
| `quiet.sh` | Stop the 1 s info page of the USB console |
| `stats.py [CMD ...]` | TCP console (port 2008); default `sys-stats` and `task-stats` |

## Firmware

| Script | Use |
|---|---|
| `build.sh [clean]` | Build CM7, then CM4 (`Release_Combined`); print the warnings |
| `build_flash_stlink.sh` | `build.sh`, then `flash_stlink.sh` |
| `build_flash_jlink.sh` | Build, flash with the J-Link, reset |
| `flash_stlink.sh [HEX]` | Flash the combined CM4 hex (it holds CM7) with the ST-LINK, verify, reset |
| `make_image.py BIN` / `--check FWU` | Make or check the update image `.fwu` |
| `fw_update.py IP FWU [--apply]` / `--rollback` | Firmware update over Ethernet (port 2025) |

## Diagnostics

| Script | Use |
|---|---|
| `swdstate.sh CM4\|CM7 [ELF]` | Core state over SWD: DHCSR, PC, LR, fault registers, HRTIM outputs (halts the core) |
| `clk7.sh [ELF]` | CM7 `SystemCoreClock`, `SystemD2Clock`, TIM5 prescaler and the real clocks from RCC, over SWD (no halt) |
| `read_prof.py CM7.elf` | CM7 ISR profile over SWD (profiling build) |
| `pcapsum.py FILE [FROM] [TO]` | List the packets of a tcpdump capture |

Tests for the regression lists are in [`../test_scripts`](../test_scripts/README.md).
