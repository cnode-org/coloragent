# ColorAgent

ColorAgent is a portable colour-management runtime and CMM for applications
where scalar CPU, generated CPU, SIMD, parallel CPU and GPU execution are
different realizations of one characterized colour program.

It owns:

- bounded ICC profile parsing, validation and deterministic normalization;
- exact normalized-profile identity;
- named profile recognition and profile manifests;
- matrix/TRC and sampled ICC profile generation;
- characterized colour spaces and transform construction;
- typed ColorProgram construction and execution;
- opaque C ABI handles and runtime reports;
- generated CPU and GPU/callable target artifacts;
- gamut and colour-sample services.

It does not own source-container assumptions, image storage, library rows,
filesystem custody or UI policy. Callers provide explicit source and
destination colour contracts and exact profile material where required.

## Build

Requirements:

- CMake 3.20 or newer;
- a C++20 compiler;
- SQLite is not required;
- Apple Metal and Foundation frameworks for the optional callable-Metal test
  on macOS.

```sh
cmake -S . -B build
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

The command-line tools are built as:

```text
build/third_party/foundation/coloragent/ocl-coloragent
build/third_party/foundation/coloragent/ocl-coloragent-profile-program-export
```

## Architecture

```text
validated ICC/profile material
  -> characterized colour space
  -> ColorProgram
  -> Executable
  -> parameter/context snapshots
  -> bounded sample or image execution
  -> execution report
```

The semantic program is independent of generated source, backend resource
indices, dispatch geometry and physical allocation. A runtime realization
must retain the program identity, executable identity, snapshot identities and
the numerical/conformance contract that it claims.

ICC output is a carrier realization of a resolved ColorProgram. It is not a
second authored implementation.

## Repository layout

```text
include/ocl/coloragent/       public C++ and C interfaces
third_party/foundation/       digest and resource-frame support libraries
src/                            native implementation
profiles/                       distributed profile payloads and manifest
tests/                          ICC, transform and runtime conformance tests
tools/                          command-line inspection and export tools
docs/                           standalone module specifications
```

## Documentation

- [ColorAgent architecture](docs/coloragent.md)
- [ICC profile contract](docs/icc.md)
- [Runtime contract](docs/runtime.md)
- [Embedding and callable fragments](docs/embedding.md)

## Status

ColorAgent is an active native implementation. ICC validation, profile
recognition, matrix/TRC and LUT transforms, ColorProgram execution, C ABI
surfaces, generated CPU artifacts and initial callable target artifacts are
implemented and covered by conformance tests. The backend matrix and carrier
surface continue to grow.
