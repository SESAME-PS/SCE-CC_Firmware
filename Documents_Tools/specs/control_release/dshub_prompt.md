# Prompt for the DSHub repository: release of the write control

Copy the text below into a session of the DSHub repository.

---

The datastream library v0.5.0.0 and the SCE-CC firmware can now release the write control. Change DSHub to use it. Write a plan first.

**The protocol change (type 5, `CONTROL_INTERFACE`)**

- The value has a meaning now: 0 releases the control, each other value takes it. DSHub sends 1 or 2 today, so its take continues to work. Do not send 0 to take the control.
- Each registered interface can release the control, also of a different interface.
- Reply 5 = done. Reply −6 = nobody had the control (release), or the interface is not registered.
- CAUTION: a library before v0.5.0.0 ignores the value. There, a release **takes** the control. After a release, read `CONTROL_INTERFACE` (type 6, address 2). If it shows the interface of DSHub, the firmware is old: tell the user that it has no release.
- The library releases the control when the TCP client leaves or is lost. After a new connection, DSHub must take the control again. On UDP there is no automatic release, and all UDP clients share one control.
- On SCE-CC, a TCP client that is lost in ON with the control sets warning 18 "Control client lost". A release by request sets no warning.

**Changes**

1. Add a "Release control" action next to "Take control" (`take_control()` in `crates/core/src/backend/commands.rs`, `Action::Control` in `crates/core/src/session.rs`).
2. After a type 5 reply, do not show the sent value as the owner (`crates/core/src/backend/communicator.rs`, near line 416). Show the result of a read of `CONTROL_INTERFACE`.
3. The message "Control was taken by {}" (`session.rs`, near line 930) is wrong when the value is 0. Use a different text: the control was released.
4. Give value 103 a name ("Control panel") in `control_interface_name()`.
5. On disconnect, release the control if DSHub has it. This is necessary on UDP. On TCP it also prevents warning 18 in ON.
6. On UDP, do not claim that this DSHub has the control only because the owner is "UDP": a second UDP client can have taken it.
7. Update the "Control" section of the protocol document, the request table (type 5) and the emulator.

**Tests:** take, release, and take again on TCP and UDP; a release when a different interface has the control; a new TCP connection after a take; an old firmware.
