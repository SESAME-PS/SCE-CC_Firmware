# Prompt for the DSHub repository (spec network_ports, C3)

Give this text to a session in the DSHub repository. This spec does not change DSHub.

---

The SCE2-CC firmware and the datastream library (0.5.1.0) have new default ports:

| Service | Old | New |
|---|---|---|
| Datastream TCP | 2009 | 22009 |
| Datastream UDP and discovery | UDP 2011 | UDP 22011 |
| Data stream | UDP 2012 | UDP 22012 |

The packets and the discovery reply do not change. Devices with the old numbers stay in use (firmware 0.3 and older, and ESP32 boards that set their own ports). Thus DSHub must work with both sets.

1. **Search on both ports.** `crates/core/src/backend/scanner.rs` sends one broadcast on each interface to `DISCOVERY_PORT` (`crates/core/src/backend/types.rs`). Send it to 22011 and to 2011. Use the same socket and the same time limit. A device that replies on both must show one time only.
2. **Use the ports of the reply** to connect, as now.
3. **Default ports for a typed address** (`DEFAULT_TCP_PORT`, `DEFAULT_UDP_PORT`): change them to 22009 and 22011. A port that the user types, or a stored connection, stays as it is.
4. **Stream port** (`DEFAULT_PORT` in `crates/core/src/backend/stream/protocol.rs`): the discovery reply does not give this port. If the connected device uses 2009 or 2011, use 2012. Otherwise use 22012. A typed `IP:port` stays as it is. The hint text in `src/ui/stream_pane.rs` must show the correct port.
5. Update the tests, the emulator, the example device and the documents with these numbers.

Done means:
- With an emulator on the old ports and one on the new ports, one search finds both, and each shows one time.
- Connect with TCP and with UDP works for both, and the stream starts for both with an empty address field.
- A stored connection with an old port still works.
