# Spec: UDP request bursts on the datastream port (RX loss)

**Status:** draft 2026-12-05. Decision UB1 is answered: the clients space their requests; no firmware change now. Targets U1–U4 are open, for a later follow-up.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it.

## 1. Problem
- **Seen:** the 30-minute `netstress.py` run of the network_interface spec (N7, 2026-12-05): 266 216 RX frames lost with no free network buffer, and only 16 replies for each burst of 96 UDP requests.
- **Cause (confirmed by test, section 3):** `netstress.py` sends 96 read requests to the datastream UDP port 2011 (`DS_UDP_PORT`) with no gap. They arrive in about 0.6 ms. The datastream task reads them more slowly than they arrive.
- **Two limits:**
  - **The UDP socket queue** (`ipconfigUDP_MAX_RX_PACKETS` 16). The stack drops the requests after the first 16 or so. **Nothing counts these drops.**
  - **The network buffers** (64). From about 64 requests in one burst, the RX ring gets no new buffer, and the driver drops frames (`sys-stats`: "no buffer").
- **The protocol** reads only the first 8-byte request in a UDP packet. A packet with 96 requests gets one reply.

## 2. Decision
| ID | Subject | Answer |
|---|---|---|
| UB1 | Fix for the RX loss | **2026-12-05: the clients space their requests by at least 100 µs. No firmware change now.** Options not chosen yet: a larger socket queue (U3), and a protocol with many requests in one packet (U4). |

## 3. Test results (2026-12-05, normal build, `logs/2026-12-05_udpburst.log`)
Script: `udpburst.py` (20 bursts for each line, 0.3 s between bursts; loss counters from `sys-stats`).

| Test | Replies per burst | Lost, no buffer, per burst |
|---|---|---|
| 8 or 16 requests, no gap | all | 0 |
| 24 / 32 / 48 requests, no gap | 16.6 / 17.2 / 17.7 | 0 |
| 64 requests, no gap | 17.1 | 8.6 |
| 96 requests, no gap | 20.5 | 25.6 |
| 96 requests, 50 µs gap | 88.5 | 0 |
| 96 requests, 100 / 200 / 500 µs gap | 96 | 0 |
| 1 packet with 96 requests | 1 (8 B) | 0 |

## 4. Targets
- [ ] **U1 – Client rule.** Write the rule "at least 100 µs between UDP requests on port 2011, or a burst of at most 16" in the datastream library documentation (`USER_INTEGRATION_GUIDE.md`). Check how DSHub sends; change nothing in DSHub from this repository. *Accept:* the rule is in the guide; the DSHub send pattern is recorded here.
- [ ] **U2 – Test scripts.** Give `netstress.py` (all copies) a gap of 100 µs between its UDP requests. *Accept:* a 30-minute run with 96 of 96 UDP replies in each burst. Any frames that are still lost come only from the TCP and ping load.
- [ ] **U3 – Option: larger socket queue.** Set `ipconfigUDP_MAX_RX_PACKETS` to 32 or 48. Run `udpburst.py` again. *Accept:* bursts up to the new size get all replies, and the buffer loss does not start at a smaller burst size. Only if the user chooses it.
- [ ] **U4 – Option: requests in one packet.** A protocol change: many 8-byte requests in one UDP packet, and one reply with all values. The firmware, the datastream library and the clients must change. It needs its own decision. Only if the user chooses it.
- [ ] **U5 – Count the socket drops (optional).** Make the drops at the UDP socket queue visible in `sys-stats`, if FreeRTOS+TCP permits it without a library change.

## 5. Files
- `udpburst.py`: the burst test. Run it from this folder: `TMPDIR=<dir> python3 udpburst.py`.
- `con.py`: the USB console client (a copy of the one in `specs/Done/network_interface`).
- `logs/`: the test logs.
