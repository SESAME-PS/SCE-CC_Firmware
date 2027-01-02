#!/usr/bin/env python3
"""ds_stream.py BOARD [--port 22012] COMMAND ... : client for the data stream of the board (UDP port 22012).

A small wrapper: it runs the stream client of the datastream library,
CM4/Middlewares/Third_Party/datastream/tools/test_stream.py, so the code is in one place
(spec udp_streaming, decision D8). Commands: describe [SOURCE], status, probe SOURCE [MASK],
lease SOURCE [MS], stream SOURCE [--mask M] [--decimation N] [--mode pick|mean] [--seconds S]
[--csv FILE [--eng]] [--out FILE] [--require-clean].

The board has one source (1, "ADC") with 16 channels, one row of the ADC store each:
ADC0-ADC7 (raw counts; --eng gives volts), VIN, VOUT, VOUT_REF, P, I, FF, DUTY and FLAGS.
Examples:
  ds_stream.py 10.1.22.208 describe 1
  ds_stream.py 10.1.22.208 stream 1 --seconds 600 --require-clean
  ds_stream.py 10.1.22.208 stream 1 --mask 0x0300 --decimation 48 --mode mean --csv vout.csv --eng
"""
import os
import runpy
import sys
import board_ports  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
CLIENT = os.path.join(HERE, "..", "..", "CM4", "Middlewares", "Third_Party", "datastream", "tools", "test_stream.py")

if __name__ == "__main__":
    if not os.path.exists(CLIENT):
        sys.exit("stream client not found: %s (run git submodule update --init)" % CLIENT)
    sys.argv[0] = CLIENT
    if "--port" not in sys.argv:
        sys.argv[1:1] = ["--port", str(board_ports.STREAM)]
    runpy.run_path(CLIENT, run_name="__main__")
