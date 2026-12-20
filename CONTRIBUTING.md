# Contributing to libcdbc

**The smallest useful contribution is one recorded frame and one independent reading.** A disagreement helps us find bad assumptions. You can submit a report without writing code.

## If you have a recording

1. Choose one signal that you can check against a separate instrument at the same instant. Start with a steady reading. If you have another frame at a different value, include it too.
2. Download and open [report.html](examples/report.html) locally. Select **Load example** to try a synthetic bench frame, then **Clear** before entering your own observation.
3. Enter a short vehicle or bench description, the CAN ID, one to eight data bytes, the reading, its unit and how you obtained it. Include the reference uncertainty or resolution if known.
4. Check the generated text. Share only data you have permission to share. Leave out VINs, registration numbers, account data, coordinates, precise timestamps, full logs and proprietary files.
5. Copy the report into a signal observation issue or save it for a maintainer. The page never sends it anywhere. If you prefer plain text, use the [issue template](.github/ISSUE_TEMPLATE/signal-observation.md).

Examples drawn from this package are synthetic. Mark generated examples clearly. A separate dashboard reading is more useful than a second calculation from the same DBC.

## If you can replay a frame

Build from the root with `make test`. Here is a deliberately wrong expectation.

```sh
./build/check-frame data/cdbc/bench.cdbc 0x321 E02E581B7B000100 RPM 12000 rpm 10
```

The tool should show 3000 rpm and return 1. Replace 12000 with 3000 to see a pass. A passing comparison establishes agreement for this sample only. For a new mapping, check several reference points. Test both directions for signed quantities. Record the units, exact model and bus variant, the source and the permitted use of any submitted definition.

## If you can help with the library

Good first contributions include a small failing test for byte order or multiplexing, an explanation of a confusing example, and a clean build report from another platform. For a decoder bug, reduce the input to a synthetic fixture whenever possible. Include the command, expected reading, actual reading and relevant tests in the change.

Keep vehicle-specific data separate from library logic. Do not add raw driving logs, manufacturer databases, derived vehicle binaries or unverified definitions to the core. A compiled file still needs a documented source and permission to distribute it.

## How we review an observation

| Stage | Evidence |
|---|---|
| Reported | A frame, reference reading and setup are documented. |
| Reproduced | A maintainer can repeat the calculation, with its unit and tolerance, from the supplied evidence. |
| Corroborated | An independent recording or contributor supports the same interpretation on the stated variant. |

Track evidence by signal, vehicle configuration and bus. Keep conflicting observations visible. Correctness of one channel says nothing about the remaining channels. Before a definition enters a separate catalog, document permission to distribute it and attach regression cases.
