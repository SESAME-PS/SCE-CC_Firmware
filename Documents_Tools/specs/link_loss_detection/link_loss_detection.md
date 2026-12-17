# Spec: detection of a short Ethernet link loss

**Status:** draft 2026-12-05, from follow-up D3 of [dump_cable_stall](../Done/dump_cable_stall/dump_cable_stall.md) (section 8). Decision LL1 is open. No target has started.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it.

## 1. Problem
- **Seen:** with the cable out for 9–12 s, `eth-stats` showed `link 1` and `netup 1`. The stack never went to "network down", so the sockets did not learn about the loss.
- **Probable cause:** `xPhyCheckLinkStatus()` (`FreeRTOS-Plus-TCP/source/portable/NetworkInterface/Common/phyHandling.c`) reads the PHY BMSR only every `ipconfigPHY_LS_HIGH_CHECK_TIME_MS` while the link is up. The default is 15 000 ms; `FreeRTOSIPConfig.h` does not set it. When frames arrive, the driver starts the wait again. So a pull shorter than about 15 s can be missed.
- **Goal:** decide if a shorter check time is necessary, and measure its cost.

## 2. Requirements
| ID | Requirement |
|---|---|
| R1 | A link loss longer than the chosen limit (LL1) is always seen: `link_down` counts it and the stack goes to "network down". |
| R2 | The PHY reads do not change the network rates (REGRESSION.md network list) or the CPU load in a way that can be measured. |
| R3 | The change is a setting in `FreeRTOSIPConfig.h` if possible; no change in `phyHandling.c` without a decision. |

## 3. Decisions (open)
| ID | Subject | Options |
|---|---|---|
| LL1 | The check time while the link is up | (a) **1000 ms** (recommended: a loss of more than about 1 s is seen; one MDIO read each second costs very little). (b) 5000 ms. (c) Keep 15 000 ms and only record the limit. |

## 4. Tests
| ID | Test | Confirms the problem if | Passes after the fix if |
|---|---|---|---|
| T1 | Cable out for 3, 6, 10 and 14 s, with traffic (ping every 5 ms) and without traffic, 5 times each. Read `link_down` in `sys-stats` and `netup` in `eth-stats` (`stallwatch.py`). | a pull is not seen | each pull longer than the LL1 time is seen |
| T2 | Cost: the EMAC task CPU time (`task-stats`) idle and under `netstress.py 120`, before and after | — | no change larger than the run-to-run spread |
| T3 | REGRESSION.md Base and Network lists | — | pass |

## 5. Targets
- [ ] **L0 – Confirm.** Run T1 on master. Record which pull times are missed, with and without traffic.
- [ ] **L1 – Setting** (LL1): `ipconfigPHY_LS_HIGH_CHECK_TIME_MS` in `FreeRTOSIPConfig.h`, with a comment. *Accept:* T1 and T2 pass.
- [ ] **L2 – Record.** *Accept:* T3 passes; the results are in this spec.

## 6. Files
`CM4/application/header/FreeRTOSIPConfig.h`. Scripts: use `Documents_Tools/scripts/con.py` and `build_flash_jlink.sh`; copy `stallwatch.py` from `Done/dump_cable_stall`. Note: the network_driver_unified spec also changes the network driver. Do not run both at the same time.
