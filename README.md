# libcdbc · Developer preview

Load a different CAN definition and keep the same dashboard code. The C11 library turns DBC text and a signal map into a compact `.cdbc` schema. Every mapped reading has a numeric ID so the same gauge can display engine speed across different frame layouts.

**Have a recording?** Open [the offline signal form](examples/report.html) in a browser. Pair a single frame with an independent reading. You can [contribute an observation](CONTRIBUTING.md) without installing the toolchain.

## Two frames, one gauge

From the source root, use a C11 compiler, CMake 3.16 or newer and Make.

```sh
make test
make demo
```

The demo runs both commands below. Each returns `RPM [ID 1] = 3000 rpm` and checks the expected value.

```sh
./build/check-frame data/cdbc/bench.cdbc 0x321 E02E581B7B000100 RPM 3000 rpm 0
./build/check-frame data/cdbc/obd2.cdbc 0x7E8 04410C2EE0000000 RPM 3000 rpm 0
```

Omit the last four arguments to list the mapped readings in the frame. Spaces between bytes are optional inside quotes.

```sh
./build/check-frame data/cdbc/bench.cdbc 0x321 "E0 2E 58 1B 7B 00 01 00"
```

| Signal | Value | Interpretation |
|---|---:|---|
| RPM | 3000 rpm | Little-endian engine speed in quarter revolutions per minute |
| VehicleSpeed | 70 km/h | Speed with 0.01 km/h resolution |
| SteeringAngle | −12.3 deg | Magnitude and a separate direction bit |

The optional arguments are the signal name, reference value, exact unit string and absolute tolerance. A successful comparison exits with 0. A value or unit mismatch exits with 1. An unusable frame, schema or argument exits with 2. The checker accepts classic CAN, requires the declared length and shows mapped fields only. It reads a recorded frame from the command line and has no bus interface.

## Build a schema

```sh
./build/tools/cdbc-compile/cdbc-compile --data-dir data data/dbc/bench.dbc build/bench.cdbc
./build/tools/cdbc-compile/cdbc-compile --inspect build/bench.cdbc
./build/check-frame build/bench.cdbc 0x321 E02E581B7B000100 SteeringAngle -12.3 deg 0.01
```

Keep the source and mapping filenames aligned, such as `bench.dbc` and `bench.map`. The compiler reads `data/signals.json` and looks for the map under `data/mappings`. Use an independent data directory for vehicle-specific work. Set `SOURCE_DATE_EPOCH=1776443504` to reproduce the supplied examples with the same toolchain.

## What ships

- [Bench](data/dbc/bench.dbc) is a synthetic definition for testing byte order, scale and direction. It represents a fictional instrument cluster.
- [OBD-II](data/dbc/obd2.dbc) is a six-parameter example for single-frame Mode 01 replies at `0x7E8`. It covers RPM, speed, throttle, coolant temperature, intake manifold pressure and engine run time. Verify the mode byte and the expected reply length in your application. The library itself uses the PID byte for dispatch.
- The [C header](include/cdbc/cdbc.h), compiler, source bindings and tests are included. Run `python3 bindings/python/test_cdbc.py` after building for the Python smoke test, or `swift test` from the root for Swift. Kotlin/JNI sources are included for integration.

The core targets classic CAN with payloads up to eight bytes. The low-level decoder pads short frames and truncates long ones. Filter the data first. Numeric IDs identify signals, while source definitions determine units. An ID by itself cannot establish equivalence across vehicles. The decoder keeps vendor fields available with `CDBC_SIG_NONE` when there is no mapping. For exact unsigned 64-bit fields read the raw bit pattern.

Vehicle definitions belong in a separate, independently reviewed catalog. This preview includes only the two example schemas, their sources and maps.

[MIT license](LICENSE)
