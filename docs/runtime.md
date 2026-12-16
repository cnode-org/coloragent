---
date: 2026-08-30
status: draft
implementation: partial
amended: 2026-09-06
---

# ColorAgent Runtime

ColorAgent executes explicit, characterised colour programs over samples,
images and arrays. The runtime is independent of PICTx stack semantics and Phos
authored source. The Phos compiler may produce ColorAgent programs from a
producer-resolved request, but the public runtime consumes ColorProgram
artifacts and never Phos source or typed Phos IR.

## Ownership

- ColorAgent owns typed colour/math programs, validation, scalar and GPU
  execution, resource planning, its program/report artifact schemas,
  profile/gamut services and ICC serialization.
- resource framing layer owns the shared deterministic-CBOR encoding/decoding profile used
  by those artifact schemas.
- Phos owns authored source mathematics and typed method compilation.
- PICTx owns aPICT semantics, stack ordering, context interpretation, working
  domain policy and lowering into ColorAgent mathematics.
- ColorAgent public APIs and artifacts MUST NOT contain PICTx or aPICT
  vocabulary.
- UI/editor contracts remain outside ColorAgent execution semantics.

## Completion Contract

The public runtime is complete when scalar CPU, generated/native CPU, SIMD or
parallel CPU and GPU paths are all realizations of the same opaque execution
lifecycle. A caller loads or receives a portable ColorAgent `Program`, prepares
an `Executable` for a selected `Device`, binds immutable parameter and runtime
context snapshots, binds explicit `BufferView` objects, runs or submits an
`Execution`, and receives a deterministic `ExecutionReport`.

Backends may keep private physical programs, generated sources, compiled
pipelines and resident resources. Those objects are derived caches. They MUST
NOT replace the portable Program as semantic authority and MUST NOT require
callers to understand ValueProgram instructions, scratch layouts, Metal buffer
indices, generated MSL, generated CPU source or native pipeline handles.

Parameter edits and runtime context edits are binding changes. They MUST NOT
trigger program validation, graph normalization, source generation, native
compilation or pipeline creation unless the edit also changes topology, types,
resource layout or the selected backend policy. Producer resolution context is
separate: if a producer uses context to change emitted topology, constants or
resources, the result is a new or revised Program before runtime preparation.

ICC and other profile carriers use a sibling carrier-compilation lifecycle:

```text
Program
+ ParameterSnapshot / ContextSnapshot
+ input and output contracts
+ carrier policy
+ selected ColorAgent realization for conformance
-> CarrierRealization
```

A CarrierRealization shares ColorAgent identities and reports, but it is not a
Device, Executable or Execution.

## Standalone And Embedded Compilation

The runtime lifecycle prepares a complete `StandaloneExecutable` that owns
buffer dispatch. ColorAgent also provides a compiler-linkage product,
`CallableColorFragment`, for embedding a ColorProgram within a larger executable.

Both products derive from the same resolved ColorProgram. The callable fragment
is not an Execution: it declares a pure colour function, symbolic
parameter/context/resource bindings and target code for relocation by the host
compiler. It has no image coordinates, masks, blending, threadgroup policy or
dispatch ownership.

The callable ABI and relocation requirements are defined by
[ColorAgent Embedding And Callable Fragments](embedding.md). Generated source
and physical layouts remain private for ordinary runtime clients; the embedding
surface exposes only the target code and linkage facts required by a compiler
that must assemble a larger executable.

## Runtime Objects

### Runtime

A `Runtime` or `Agent` owns runtime-global configuration and cache roots. It may
also own devices discovered for a process. Older implementation notes may call
this object `Context`; the public API should avoid confusing it with
`ContextSnapshot` or producer resolution context. The initial scalar
implementation does not require process-global mutable state, but the API keeps
the concept for Metal, wgpu and future resident-resource caches.

### Device

A `Device` identifies the execution target. The preview runtime currently uses
contracts such as:

```text
backend: scalar-cpu
precision: strict
conformance: reference
memory: caller CPU pointers
```

Metal and other GPU devices are target adapters prepared from the same portable
program package. Generated/native CPU is also a backend realization with its
own compile target, schedule and source artifact identities. Backend-specific
generated sources and native pipelines are derived caches, not canonical
program state.

### Program

A `Program` is a validated portable ColorAgent program read from deterministic
CBOR using the shared
Deterministic CBOR profile. It represents
semantic executable topology, parameter declarations, resource schemas and exact
input/output port-domain requirements. It is not a generated MSL package and
does not contain native pipeline state.

The portable program identity is the semantic ColorProgram identity. The exact
CBOR package bytes may also have a package identity; the package identity MUST
NOT substitute for the semantic program identity.

### Executable

An `Executable` is a prepared realization of a resolved ColorProgram for one
`Device`, external port contract and execution policy. For scalar CPU this
currently wraps a finalized `ColorProcessor`. For Metal it references a backend
executable identity, generated-source/package identity and native pipeline
identity.

If external source or destination color space does not match the base
Program ports, preparation must compose an explicit resolved ColorProgram before
creating the Executable:

```text
base Program
+ external port contracts
+ conversion policy
-> resolved/composed Program
-> Executable
```

The Executable reports both the base Program identity where applicable and the
resolved Program identity that it actually executes.

Changing parameters or runtime context values MUST NOT change `Program` or
`Executable` identity when topology, types and resource layout are unchanged.

### Colour Execution Plan

`ColourExecutionPlan` is the ColorAgent-owned planning carrier used when a
host compiler needs an end-to-end colour-local realization without taking colour
policy authority. The request uses ColorAgent types only:

- typed source ColorSpace and provenance;
- typed required layer-content ColorSpace and representation;
- typed observed physical-display ColorSpace and provenance;
- resolved `ColorProgram` plus typed domain/port ColorSpace bindings;
- exact validated ICC profile material or an owner-resolvable profile-material
  binding for each characterized colour boundary;
- rendering intent and black-point policy;
- generic backend/callable capability facts.

The layer-content color space is the Publication/CAMetalLayer content
contract. The physical-display color space is the observed final display
context used for adequacy/status and Color Info reporting. They are distinct
facts. ColorAgent MUST NOT collapse them, infer sRGB, or automatically bake the
physical monitor profile into layer texture bytes. Missing source, layer-content
or physical-display color space is a typed invalid/degraded planning result.
Missing or contradictory profile material is also a typed failure; arbitrary NCLX
without owner-resolvable profile material is not treated as executable ICC
material.

The plan records:

- stable plan identity and identity input;
- exact source, layer-content, physical-display and execution ColorSpace
  identities plus provenance and profile-material identities;
- resolved concrete execution domain/color space;
- source-to-execution transform artifacts plus per-candidate terminal artifacts
  where ColorAgent owns them, compiled from exact validated profile material;
- callable target/artifact identities;
- numeric and representation requirements;
- semantically valid realization candidates for producing characterized
  layer-content texture;
- the layer-content and physical-display color spaces/provenance that let
  the host identify the final display-system mapping boundary;
- fusion constraints and backend capability requirements;
- typed profile/color-space material that platform adapters may map to host
  colour-system objects.

Two layer-content realization modes are valid. A ColorAgent fused callable can
produce the characterized layer-content texture directly and may avoid an
intermediate texture/pass. A backend-managed destination render can produce the
same characterized layer-content texture when backend capability facts say that
path satisfies the contract. ColorAgent returns the semantically valid candidate
set and required capability/constraint facts; PRISM or another host chooses among
valid candidates using graph composition, pass count, materialization, cache and
device scheduling concerns. ColorAgent does not own scene composition,
publication, queues or dispatch policy.

When layer content and physical display differ, the plan explicitly records that
the backend/display system performs the layer-to-display mapping. Direct proof
or export output may instead request physical-display/proof-profile encoded
content; that request must be explicit so the plan identity prevents double
conversion.

For normal presentation, physical-display color space is downstream
observed monitor context. It participates in identity, provenance, Color Info and
adequacy/status, but ColorAgent does not require it to be a built-in transform
endpoint for the layer-content plan. The ColorAgent-owned terminal transform
targets the required characterized layer content; display-system mapping remains
an explicitly identified downstream boundary unless direct proof/output asks for
physical-display encoded content.

### Colour Sample Readout

`ColourSampleReadoutRequest` is the ColorAgent-owned conversion surface for
pixel readout from publication-native layer-content samples. The caller supplies
the sampled RGB values in the layer-content profile encoding, exact
layer-content `ColorSpace`, exact profile material bytes and
provenance. Missing color space or profile material is a typed failure;
ColorAgent never assumes sRGB for readout.

`ColourSampleReadoutResult` returns typed D50 PCS XYZ and D50 Lab values with the
sample, layer color space identity, layer profile-material identity and
layer provenance preserved. Overall readout success means the base
layer-content conversion succeeded. An optional proof-CMYK request must supply
explicit proof color space, exact proof profile material, rendering intent
and black-point-compensation policy. Proof outcome is representation-local:
unsupported or unavailable proof material records `proofStatus`/`proofReason`
without erasing the successful native/PCS readout. The current bounded
proof-CMYK execution path supports the registered U.S. Web Coated (SWOP) v2
profile and returns normalized `CmykF64` values; arbitrary proof ICC execution
and unsupported proof policy remain unavailable until ColorAgent owns the
corresponding exact-material CMYK destination path.

### ParameterSnapshot

A `ParameterSnapshot` is immutable parameter data bound to an execution. Its
identity is derived from the program parameter descriptor and parameter bytes or
canonical values. Caller-provided parameter identities are verification hints
only, never authoritative.

### ContextSnapshot

A `ContextSnapshot` is immutable runtime contextual data bound for one
execution, occupying context slots already declared by the Program. Its identity
is derived from the context descriptor and canonical context values or packed
context bytes. Producer resolution context is not a runtime ContextSnapshot
when it changes topology, constants or resources. The preview scalar runtime
slice supports an explicit empty context snapshot.

### BufferView

A `BufferView` describes caller-owned or device-owned storage. It must state:

- shape: `N x C` samples or `H x W x C` image;
- dtype;
- channel model;
- input/output color space;
- contiguous or strided memory layout;
- ownership and synchronization.

The preview scalar runtime slice accepts caller-owned CPU memory for strided:

```text
N x 3 f32
H x W x 3 f32
```

The channel model and color space are explicit. The runtime MUST NOT infer
encoding or colour model from shape or channel count. At run time BufferViews
must match the external contracts prepared into the Executable. The runtime
MUST reject mismatched BufferViews rather than inserting implicit colour
conversion during execution.

### Execution

An `Execution` binds one executable, one parameter snapshot, one context
snapshot and input/output buffer views. It may run synchronously or be submitted
asynchronously by future backends. The preview scalar slice runs synchronously.

### ExecutionReport

An `ExecutionReport` records the execution facts needed to audit a run:

- status and unsupported reason when applicable;
- backend and device contract;
- semantic program identity;
- executable identity;
- parameter snapshot identity;
- context snapshot identity;
- input/output buffer shape, dtype, channel model and color space;
- timings split by available lifecycle phase;
- deterministic report identity.

Reports use the shared deterministic-CBOR profile. Human-readable inspection
forms may be derived from the report but are not authoritative.

## Lifecycle

```text
deterministic CBOR Program
-> read
-> validate
-> prepare for device/backend
-> bind parameter/context snapshots
-> bind input/output buffers
-> run or submit
-> wait
-> inspect/write report
```

## Identity Classes

The runtime keeps these identities distinct:

- ColorProgram semantic identity;
- physical or ValueProgram identity, internal or diagnostic;
- backend executable identity;
- generated-source identity;
- exact generated-package byte identity;
- parameter snapshot identity;
- context snapshot identity;
- resident binding-state identity;
- execution-contract identity;
- execution-occurrence identity;
- report byte identity.

Debug information, provenance, timings, source file paths and device-specific
caches MUST NOT affect semantic ColorProgram identity.

An execution-contract identity covers the Program, Executable, snapshots,
buffer contracts and selected policies. An execution-occurrence identity covers
one submitted run of that contract. A report byte identity covers the exact
deterministic-CBOR report bytes, including timings and observations that may
vary between repeated runs.

## Portable Program Package

The public `Program` input is a deterministic-CBOR ColorProgram package:

```cddl
color-program-package-v0 = {
  schema: "opencolorlab.coloragent.color-program.v0",
  color_program_identity: tstr,
  color_program: preview-compiler-color-program-v0
}
```

`preview-compiler-color-program-v0` is the current compiler ColorProgram graph
encoded for the preview runtime. It is experimental and not a stable public
instruction ABI. Public runtime APIs treat it as an opaque `Program`; callers
must not depend on operation records, temporary value layout, scratch value
counts or C++ graph structure. A narrower stable Program package can replace
this body without changing the runtime lifecycle.

Readers reject unknown fields, schema mismatches, malformed identity material
and invalid operations.

Backend resource-export and generated-GPU packages are not public authored
program packages. They are derived compiler/cache artifacts and do not require a
single umbrella machine-artifact schema.

## Preview Runtime Acceptance

The preview implementation proves or is converging on:

1. Deterministic-CBOR bytes load into an opaque Program.
2. Validation rejects unknown fields, malformed identity material and invalid
   operations.
3. Loaded semantic identity matches the originating ColorProgram identity.
4. Strict scalar preparation returns an opaque Executable.
5. One Executable accepts both `N x 3` and `H x W x 3` strided f32 views.
6. Parameter changes produce a new snapshot identity without changing Program
   or Executable identity.
7. Execution reports bind to exact Program, Executable, parameter snapshot,
   context snapshot and buffer color space facts.
8. Report serialization uses deterministic CBOR.
9. No public ABI exposes ValueProgram instructions, scratch slots, Metal buffer
   indices or C++ graph structures.

## Metal Runtime Slice

Generated Metal execution exists in the preview stack and must be routed
through the same public `Program -> Executable -> Execution` model:

- preparing once compiles or imports one cached Metal package;
- parameter updates rebind data and do not regenerate MSL or recreate the native
  pipeline;
- scalar and Metal execute the same portable Program package;
- reports distinguish semantic program, backend executable, generated package
  and binding identities;
- the Darwin lab becomes a conformance client rather than the owner of the
  runtime contract.
