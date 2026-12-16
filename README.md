# EmuCap

EmuCap is a local emulator-assisted reverse-engineering toolkit for instruction tracing, memory inspection, recording and asset extraction. Its initial independent-core target is Game Boy Advance.

## Development status

The existing application uses an inherited emulator implementation. The independent core is experimental and must not be treated as a replacement until conformance and capture parity tests pass. Existing third-party copyright and license notices remain applicable.

## Build existing application

```sh
cmake -S . -B build
cmake --build build
```

## Independent core

See `independent/CMakeLists.txt` for the standalone core build. It is intentionally isolated from the existing application and third-party emulator code.
