<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/assets/banner-dark.svg">
  <img src="docs/assets/banner.svg" width="100%" alt="libcdbc — Compiled DBC for CAN signal decoding">
</picture>

<p align="center">
  <a href="https://github.com/Race-AI-Dev/libcdbc/releases/tag/v1.0.0-preview.1"><strong>Developer preview 1</strong></a> ·
  <a href="#two-frames-one-gauge">Quick start</a> ·
  <a href="#build-a-schema">Compiler</a> ·
  <a href="#decode-in-c">C example</a> ·
  <a href="CONTRIBUTING.md">Contribute</a>
</p>

**Write the gauge once.** The bench DBC puts engine speed in the first two bytes. An OBD-II reply puts it after the parameter ID, with the bytes in the opposite order. With libcdbc, the gauge looks for `CDBC_RPM` in both cases.

libcdbc is a C11 library for classic CAN. Its compiler combines a DBC file, a signal map and a registry of numeric IDs into a binary `.cdbc` schema. Load the schema once and the decoder writes readings into your buffer without allocating memory per frame.

The preview includes a synthetic instrument cluster and six OBD-II Mode 01 parameters. Vehicle-specific definitions belong in a separate, independently reviewed catalog.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/assets/libcdbc-flow-dark.svg">
  <img src="docs/assets/libcdbc-flow.svg" width="100%" alt="cdbc-compile combines bench.dbc, bench.map and signals.json into bench.cdbc. The runtime decoder looks up each CAN ID and returns scaled readings and labels.">
</picture>

## Two frames, one gauge

From the repository root, run these commands with a C11 compiler, CMake 3.16 or newer and Make. Both examples run offline with no CAN hardware.

```sh
make test
make demo
```

The demo checks two different frames against the same reference reading.

```sh
./build/check-frame data/cdbc/bench.cdbc 0x321 E02E581B7B000100 RPM 3000 rpm 0
./build/check-frame data/cdbc/obd2.cdbc 0x7E8 04410C2EE0000000 RPM 3000 rpm 0
```

| Schema | CAN ID | Payload in wire order | Result |
|---|---|---|---|
| [Bench](data/dbc/bench.dbc) | `0x321` | **`E0 2E`** `58 1B 7B 00 01 00` | `RPM [ID 1] = 3000 rpm` |
| [OBD-II](data/dbc/obd2.dbc) | `0x7E8` | `04 41 0C` **`2E E0`** `00 00 00` | `RPM [ID 1] = 3000 rpm` |

The two byte pairs, `E0 2E` and `2E E0`, both represent `0x2EE0`, or 12,000. The bench uses little-endian order (Intel) and the OBD-II reply uses big-endian order (Motorola). Both definitions apply a factor of 0.25.

Omit the comparison arguments to see every mapped reading. You can put spaces between the bytes inside quotes.

```sh
./build/check-frame data/cdbc/bench.cdbc 0x321 "E0 2E 58 1B 7B 00 01 00"
```

```text
RPM [ID 1] = 3000 rpm
VehicleSpeed [ID 2] = 70 km/h
SteeringAngle [ID 20] = -12.3 deg
```

To use [`check-frame`](examples/check_frame.c) in a test, append the signal name, reference value, exact unit string and absolute tolerance. It returns `0` for a match, `1` for a value or unit mismatch and `2` for invalid input or a missing reading.

**Have a recording?** [Download the offline report form](https://github.com/Race-AI-Dev/libcdbc/releases/download/v1.0.0-preview.1/libcdbc-signal-report.html) and pair one frame with a reading from a separate instrument. You can [contribute an observation](CONTRIBUTING.md) without building the library.

## Build a schema

| File | What it defines | Bench example |
|---|---|---|
| [`data/dbc/bench.dbc`](data/dbc/bench.dbc) | Message IDs, bit positions, byte order, signedness, scale and units | `ShaftSpeed` starts at bit 0 and occupies 16 bits |
| [`data/mappings/bench.map`](data/mappings/bench.map) | Source names and composite signals | `ShaftSpeed` maps to `RPM` |
| [`data/signals.json`](data/signals.json) | Numeric IDs shared by the application and compiler | `RPM` has ID `1` |
| [`data/cdbc/bench.cdbc`](data/cdbc/bench.cdbc) | Compiled schema ready to load | 336 bytes |

Keep the DBC and map filenames paired. With `--data-dir data`, the compiler reads `data/signals.json` and looks for `data/mappings/bench.map` when compiling `bench.dbc`.

```sh
compiler=./build/tools/cdbc-compile/cdbc-compile
"$compiler" --data-dir data data/dbc/bench.dbc build/bench.cdbc
"$compiler" --inspect build/bench.cdbc
./build/check-frame build/bench.cdbc 0x321 E02E581B7B000100 SteeringAngle -12.3 deg 0.01
```

### From a direction bit to a signed angle

The bench sends steering magnitude and direction separately. Its map tells the compiler how to combine them.

```json
{
  "ShaftSpeed": "RPM",
  "RoadSpeed": "VehicleSpeed",
  "WheelAngle": "SteeringAngle",
  "_composites": {
    "SteeringAngle": {
      "magnitude": "WheelAngle",
      "sign": "Left",
      "negate_when": 1
    }
  }
}
```

In the example, `7B 00` gives a magnitude of 123. The `Left` bit is set, so the decoder negates the raw value before applying `physical = offset + factor × raw`. Change just that bit and the reading flips from −12.3° to +12.3°.

```sh
./build/check-frame build/bench.cdbc 0x321 "E0 2E 58 1B 7B 00 00 00" SteeringAngle 12.3 deg 0.01
```

The registry identifies the quantity. The DBC supplies the scale and unit. Check both when switching schemas, since assigning the same ID does not convert between units.

### Six parameters on one CAN ID

In the [OBD-II example](data/dbc/obd2.dbc), the third byte selects which signal occupies the following bytes. The DBC marks the selector as `M` and each variant as `m` followed by its decimal selector value. For example, `0x0C` selects `m12` for RPM.

| PID | [Mapped signal](data/mappings/obd2.map) | ID | Example payload at `0x7E8` | Reading |
|---|---|---:|---|---:|
| `0x05` | `CoolantTemp` | 50 | `03 41 05 82 00 00 00 00` | 90 C |
| `0x0B` | `ManifoldPressure` | 110 | `03 41 0B 64 00 00 00 00` | 100 kPa |
| `0x0C` | `RPM` | 1 | `04 41 0C 2E E0 00 00 00` | 3000 rpm |
| `0x0D` | `VehicleSpeed` | 2 | `03 41 0D 46 00 00 00 00` | 70 km/h |
| `0x11` | `ThrottlePosition` | 3 | `03 41 11 66 00 00 00 00` | ≈40 % |
| `0x1F` | `EngineRunTime` | 152 | `04 41 1F 0E 10 00 00 00` | 3600 s |

These are single-frame Mode 01 replies. `check-frame` checks the CAN ID, payload length, reply byte (`0x41`) and the length in byte 0. When calling the C decoder directly, validate those fields yourself before decoding. The PID alone selects the variant.

## Decode in C

Generate the signal constants from the compiler’s built-in registry.

```sh
./build/tools/cdbc-compile/cdbc-compile --generate-header build/cdbc_signals.h c
```

Save this example as `build/rpm.c`. Both calls use the same loop to find engine speed, regardless of where the source puts it.

```c
#include <stdio.h>
#include <cdbc/cdbc.h>
#include "cdbc_signals.h"

static int show_rpm(const char *path, uint32_t can_id, const uint8_t frame[8]) {
    cdbc_schema_t *schema = cdbc_schema_load(path, true);
    if (!schema) return 1;

    cdbc_decoder_t *decoder = cdbc_decoder_create(schema);
    int status = 1;
    if (decoder) {
        cdbc_decoded_t readings[8];
        int count = cdbc_decode(decoder, can_id, frame, 8, readings, 8);
        for (int i = 0; i < count; ++i) {
            if (readings[i].signal_id == CDBC_RPM) {
                printf("%s -> %.0f rpm\n", path, readings[i].physical_value);
                status = 0;
                break;
            }
        }
        cdbc_decoder_free(decoder);
    }
    cdbc_schema_free(schema);
    return status;
}

int main(void) {
    const uint8_t bench[8] = {0xE0, 0x2E, 0x58, 0x1B, 0x7B, 0x00, 0x01, 0x00};
    const uint8_t obd[8]   = {0x04, 0x41, 0x0C, 0x2E, 0xE0, 0x00, 0x00, 0x00};

    if (cdbc_init("data/signals.json") != 0) return 1;
    int result = show_rpm("data/cdbc/bench.cdbc", 0x321, bench);
    result |= show_rpm("data/cdbc/obd2.cdbc", 0x7E8, obd);
    cdbc_shutdown();
    return result;
}
```

```sh
cc -std=c11 -Iinclude -Ibuild build/rpm.c build/libcdbc.a -lm -o build/rpm
./build/rpm
```

```text
data/cdbc/bench.cdbc -> 3000 rpm
data/cdbc/obd2.cdbc -> 3000 rpm
```

### Decoding a stream

For a stream, create the decoder once per schema and reuse it across frames. It builds a lookup table by CAN ID at creation time. An unknown CAN ID returns zero readings.

- **Frame length** — The core handles classic CAN payloads up to eight bytes. `cdbc_decode` zero-pads shorter inputs and truncates longer ones. Check the declared length before decoding and filter out CAN FD frames.
- **Result capacity** — Supply enough `cdbc_decoded_t` entries for the common signals and the largest active multiplexed variant. Decoding stops when the array fills.
- **Signal identity** — `signal_id` is the shared registry ID. Unmapped fields remain available as `CDBC_SIG_NONE`. Use `seq` to locate the field inside this schema, as the [frame checker](examples/check_frame.c) does for units.
- **Values** — Use `physical_value` for the scaled reading and `raw_value` for the integer. For an unsigned 64-bit field, cast `raw_value` to `uint64_t` to retain every bit. A DBC value table can also supply a text `label`.

<details>
<summary><strong>Memory ownership and threading</strong></summary>

| Resource | Lifetime |
|---|---|
| Registry | Call `cdbc_init` once before starting workers. Call `cdbc_shutdown` after they finish. |
| Schema | Load from a file or buffer. Keep it alive until every decoder that uses it has been freed. |
| Decoder | Create with `cdbc_decoder_create` and release with `cdbc_decoder_free`. |
| Results | The caller owns the output array. `display_name` and `label` point into the schema. Copy those strings if you need them after `cdbc_schema_free`. |

The decoder and schema are read-only after creation. Give each worker a separate output buffer. If you need a custom allocator, call `cdbc_set_allocator` before any other library call. See the [C header](include/cdbc/cdbc.h) for the full API.

</details>

## Bindings

| Language | Entry point | Try it |
|---|---|---|
| C11 | [Public header](include/cdbc/cdbc.h) | `make test` and `make demo` |
| Swift | [RaceAICDBC](bindings/swift/Sources/CDBC/CDBC.swift) | `swift test` from the repository root |
| Python | [ctypes module](bindings/python/cdbc.py) | `python3 bindings/python/test_cdbc.py` after building |
| Kotlin | [Kotlin wrapper](bindings/kotlin/CDBC.kt) and [JNI bridge](bindings/kotlin/cdbc_jni.c) | Build the native bridge for your target |

For Swift Package Manager, add this dependency and select the `RaceAICDBC` product. The [package](Package.swift) targets macOS 14 and iOS 17 or later. Bundle the registry and the schemas you want to use with your application.

```swift
.package(url: "https://github.com/Race-AI-Dev/libcdbc.git", exact: "1.0.0-preview.1")
```

## The .cdbc binary format

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/assets/libcdbc-format-dark.svg">
  <img src="docs/assets/libcdbc-format.svg" width="100%" alt="The file starts with a CDBC header and metadata. An index sorted by CAN ID points to each message definition. An optional section at the end stores the DBC and map.">
</picture>

The [serializer](src/cdbc_binary.c) writes a packed little-endian file. Each index entry pairs a 32-bit CAN ID with a 64-bit byte offset. The decoder can use the compiled definitions without parsing DBC text or reading a map at runtime.

Pass `true` to `cdbc_schema_load` to check the stored content hash. The calculation treats the digest field and compilation timestamp as zero. For a byte-for-byte rebuild of the two examples with the same toolchain, set `SOURCE_DATE_EPOCH` and run a batch compile.

```sh
compiler=./build/tools/cdbc-compile/cdbc-compile
SOURCE_DATE_EPOCH=1776443504 "$compiler" --data-dir data --batch data/dbc build/compiled
cmp data/cdbc/bench.cdbc build/compiled/bench.cdbc
cmp data/cdbc/obd2.cdbc build/compiled/obd2.cdbc
```

<details>
<summary><strong>Embedding source, stripping it and generating constants</strong></summary>

Use `--embed-source` when a schema should carry its DBC and matching map. By default, the compiler leaves out the source text. Stripping removes the embedded copies. Signal definitions and metadata remain in the compiled file.

```sh
compiler=./build/tools/cdbc-compile/cdbc-compile
"$compiler" --data-dir data --embed-source data/dbc/bench.dbc build/full.cdbc
"$compiler" --inspect build/full.cdbc
"$compiler" --strip build/full.cdbc build/stripped.cdbc
```

`--extract-data` writes the compiler’s built-in `signals.json` to a directory. `--generate-header` uses that same registry for each language.

```sh
compiler=./build/tools/cdbc-compile/cdbc-compile
"$compiler" --extract-data build/registry
"$compiler" --generate-header build/cdbc_signals.h c
"$compiler" --generate-header build/Signal.swift swift
"$compiler" --generate-header build/signals.py python
"$compiler" --generate-header build/Signal.kt kotlin
```

</details>

## Contributing

A useful first contribution can be a single observation. Record a steady reading from a separate instrument at the same time as a CAN frame. Include the unit, how you measured it and the uncertainty if known. A second reading at a different value helps check the scale.

Use the [offline form](https://github.com/Race-AI-Dev/libcdbc/releases/download/v1.0.0-preview.1/libcdbc-signal-report.html) or [open a signal observation](https://github.com/Race-AI-Dev/libcdbc/issues/new?template=signal-observation.md). Share only data you have permission to distribute. Leave out full logs, VINs, locations and proprietary databases.

The [contribution guide](CONTRIBUTING.md) explains how observations are reviewed and how to submit a decoder test or build report.

## [MIT License](LICENSE)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/assets/footer-dark.svg">
  <img src="docs/assets/footer.svg" width="100%" alt="Copyright 2026 Race-AI. Released under the MIT License.">
</picture>
