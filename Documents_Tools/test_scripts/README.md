# Test scripts

These scripts are the shared tests of the project, for the checks in [`../specs/REGRESSION.md`](../specs/REGRESSION.md) and for the specs. Use them first. If a spec needs more, improve the script here and keep its old use working. Put a test for one spec only in the spec folder.

Run a test from the spec folder: the scripts that keep records write them into `logs/` of the current folder. The board IP is `DS_BOARD_IP` (default `10.1.22.208`). The tools that the tests call are in [`../scripts`](../scripts/README.md).

| Script | Regression | Use |
|---|---|---|
| `stackrun.py run\|read\|probe\|table\|new` | B3 | Worst-case stack of each CM4 task (records in `logs/`). T3j switches the output ON and runs only when you name it |
| `netstress.py SECONDS [FLOOD_AT] [--usb]` | N5, N6 | Network load (TCP, UDP, ping) with `sys-stats`; survives a cable pull |
| `linkloss.py [--elf FILE] MODE` | N6, N7 | Ethernet link losses over the J-Link or the ST-LINK (PHY power-down, no halt; `boots` needs the J-Link): `pulls` (when the board sees each loss, the recovery of UDP, TCP and LED1; `--hand` for a cable pull), `quiet SECONDS` (false `link down` events), `boots N`, `state`. Do not run the test dashboard during a quiet test: it pings the board (records in `logs/`) |
| `tcptest.py MODE [N]` | N | Datastream TCP: reconnect, pipelines, lost clients |
| `tcpsrv_test.py MODE [PORT] [N]` | N | Application TCP servers: one client, refusal, welcome text |
| `panel_test.py show\|keys\|lost [N]\|stall\|fuzz SECONDS [SEED]\|values [N]\|states [--on] [--only STATE]\|entry [1\|2\|3]\|sets [--save SET]\|wave\|limits` | N | Control panel on port 22030: keys and telnet options, lost sessions, a client that does not read, random bytes (with `--control` also each state change), the screen values against the registers, and each control in each state against the system commands (`--on` switches the output ON), and the setpoint field (`entry`, only in OFF). The pages of the parameter sets, the waveform and the limits in each state (`sets`, `wave`, `limits`; `sets --save SET` **writes the flash**). `fuzz --control` changes the setpoint only with `--entry`, and opens these pages only with `--pages` (PC harness only). **`--control` lets random keys operate the controls: use it only with nothing connected to the outputs** |
| `control_test.py [--no-usb] TEST [ARG]` | N8 | Write control on datastream TCP and UDP, TCP CLI, USB and panel: `leave`, `cable`, `release`, `race SECONDS`, `owner N`, `dshub`, `old`, `usbtime`; `on WAY` needs the machine in ON or STANDBY, and `onall` switches ON for each way (start `watch.py` first) (records in `logs/`; no Save) |
| `watch.py SECONDS [test] [top V]` | N8 | Independent stop for tests in ON: it reads the output over UDP and sends OFF when the voltage, the setpoint or the waveform is wrong. `WATCH_V` is the setpoint (default 2.0 V). Run `watch.py 1 test` first |
| `check_control.py [FILE ...]` | N8 | No script sends the old take request (type 5 with value 0, now a release) (no rig) |
| `check_interfaces.py [IP]` | N10 | Each network interface gives its own type of reply on its port, and the old TCP numbers are refused (about 5 s, no write; records in `logs/`) |
| `check_ports.py [ROOT]` | — | The port numbers in the firmware headers, `Interfaces.txt`, `FEATURES.md`, the datasheet and the scripts agree (no rig) |
| `panel_host/` | C5 | PC harness of the control panel (no rig): `panel_host.sh OUT` builds the real `control_panel.c` and `tcp_server.c` into the file OUT (give an absolute path); then `panel_host_tp8.py`, `_t2.py`, `_t3.py`, `_p3c.py` and `_history.py` with OUT |
| `udpburst.py` | N | UDP request bursts on port 22011 |
| `name_test.py [COUNT] [NAME] [--no-reply \| --answers]` | N9 | Name questions (LLMNR) to the board, or name answers of other computers: answers, restart, free stack of the IP-task |
| `p2.py IP` | P2 | Bad values over the datastream (NaN, infinity, read-only registers) |
| `setpoint_limit.py off\|load\|wave ELF [SET]` | P6 | Range of the setpoint: writes outside it, a change of the range, and the reference that CM7 uses (J-Link or ST-LINK; `wave` needs the J-Link). `load SET` **writes the flash** (an empty set; it holds the values of the boot set at the end). `wave` needs the machine in ON with the test build of `ilk_test.patch` and nothing connected (records in `logs/`) |
| `pset.py save\|load [SET]` | P1, P3 | Parameter Save and Load with an empty set (default 7) |
| `pset_names.py STEP ...` | P4 | Names of the parameter sets: `list`, `names:SET`, `empty:SET`; with a test build also `dump`, `compare` (raw copies) and `cut:SET:rename\|save` (reset during a write) (records in `logs/`) |
| `ab_host_test.sh [before [COMMIT]]` | P5 | Host test of `ab_record.c` with a simulated flash and a power cut at each step (no rig); `before` tests an earlier version |
| `cm7tick.sh [SECONDS]` | B6 | CM7/CM4 HAL tick ratio over SWD, no halt (ratio 1.000 ± 0.001); `PROBE=jlink` for the J-Link |
| `t4_match.py [RUN_SECONDS]` | ST4 | The stream against the SDRAM ring, bit for bit, with a freeze and a rearm (records and the dump in `logs/`) |
| `fs2_flood.sh` | ST5 | ANA I2C errors and the stream under a UDP flood (`netstress.py`); log in `logs/` |
| `check_bit_names.py` | C3 | The interlock and warning names are the same in `apptypes.h`, the firmware table and the DSHub builder (no rig) |
| `state_text.py STEP ...` | C4 | Interlocks and warnings by name on the USB console, the TCP CLI and the info page, against the registers: `help`, `cmds`, `page[:S]`, `seq` (two interlocks and the Reset; no Save) (records in `logs/`) |
| `history_host_test.sh` | C6 | Host test of `event_history.c` (history of interlocks and warnings) with a simulated flash, a full ring and power cuts (no rig) |
| `history_test.py STEP ...` | C6 | History of interlocks and warnings (spec `fault_history`), limits live with no Save: `t1` (three interlocks and one warning, then the Reset), `restart`, `power` (a person cuts the power), `list`, `race[:N]` (Resets against other tasks), `cut[:N]` (restarts), `two[:N]` (two consoles), `download:FILE.fwu`, `save` (writes the parameters: ask first) |
| `history_panel.py` | C6 | The history page of the control panel against `STATE:HISTORY`, the time of a page change, and the free stacks (only Resets, no write) |
| `check_notify.py` | S1 | Each task notification uses the message type (no raw integers) |
| `check_machine_states.py [REF]` | S1 | No rig: the Machine task uses only states of tasks. It looks for measured values, limits and `INTERLOCKS_MASK` in `machine.c` and in the functions that it calls. `REF`: a git version |
| `t_range.py IP TEST [CODE]` | A2, A6 | ANA input ranges and switches; `ADC_INPUT=N` selects the hardware input with the source (default 7); `a_t7 CODE` runs calibration commands 10 and 11 and restores the trims (log in `logs/`) |
| `mt_test.py TEST [tcp\|udp]` | S2, S3 | Machine states and system commands: `state`, `t1`, `t3`, `sys N`. `t3` switches the loop on (records in `logs/`) |
| `mb_test.py TEST` | S4, S5, S6 | Interlocks and state gates: `mb3`, `mb4`, `mb6` switch the loop on; `lim` trips the V_PS and I_PS limits in OFF (live limits, no Save); `ana` tests the interlock of a missing ANA board (`ana supply-off`: a board with the ANA board whose power is disconnected), and `ana_end off\|on` checks the board after it (records in `logs/`). `DS_UDP=1`: use UDP 22011 when another client has TCP 22009 |
| `ilk_test.py PART [ARG]` | S7, S8 | `boots N ana`: no false trip on a board with the ANA board (release build). The other parts are for a board without it, only if no board with the ANA board is available: `boots N`, `v3`, `v4 ELF`, `time`, `hold SECONDS` (they switch the output on), `defaults` (records in `logs/`) |
| `ps_state.py show\|sim\|real` | S9 | States and status bits of the PS task. `show` only reads. `sim` **switches the output on**: test build of `ilk_test.patch`, a board without the ANA board, nothing connected. `real` **switches the output on, up to 95 % of the DC link**: release build and a board with the ANA board (records in `logs/`) |
| `a4_short.py check\|run ELF NAME` | A4 | Cycles of the ADC interrupt, separate for loop off, loop on, and regulation samples (ST-LINK). `run` **switches the output on** at 1.0 V for less than 10 s |
| `a4_prof.patch` | A4 | The profiling build for `a4_short.py`: `git apply`, build, `git apply -R`. Never commit it |
| `stop_test.py limits\|refuse\|range\|hold SEC\|stop ELF` | S8 | A board with the ANA board, real readings. **Switches the output on** at 1.0 V: each electrical interlock, the temperature and the soft interlock; SEC seconds in ON with no trip; the stop of the PS task, the Supervisor, CM4 and the CM7 main loop (records in `logs/`) |
| `stop_test.patch` | S8 | The test build for `stop_test.py stop`: `git apply`, build, `git apply -R`. Never commit it |
| `ilk_test.patch` | S8, S9 | Test code for `ilk_test.py`: simulated ADC readings at 1 kHz, a stop of the CM7 main loop, a start on default parameters. Never in the firmware |
| `s2_read.py [SECONDS] [RATE] [NAME,...]` | A5 | Regulation registers (or the named registers) over datastream TCP 22009, one CSV line for each sample (holds port 22009) |
| `test_make_image.py BIN` | — | `make_image.py` makes a good image and refuses bad ones (no rig) |
| `rtc_resets.py RESET ...` | RT3 | RTC time through a reset: `pin` (J-Link), `cmd255`, `fwreset`, `fwupdate` (bank swap), `powercut:SECONDS` (the operator cuts the supplies; it needs a cell on VBAT); offset against the host before and after, status, uptime (records in `logs/`) |
| `rtc_rate.py SECONDS [INTERVAL]` | RT4 | Rate of the RTC against the host clock (NTP) over the J-Link: SSR, TR and DR in one JLinkExe session, a straight-line fit (pass ±50 ppm; records in `logs/`) |
| `rtc_stamps.py STEP ...` | RT5–RT8 | RTC time stamps against the host clock: `regs` (time registers), `crash` (`FW:CRASH`), `fwstatus`, `dbglog[:S]` (prefix of the TCP 22020 lines), `interlock` (commands 4 and 5), `save` (Save into the active set), `anchor[:S]` (ADC anchor fit and stream index), `anchorabs[:S]` (ADC anchor against the RTC ms value) (records in `logs/`) |
