---
date: 2026-08-26
status: accepted
implementation: partial
amended: 2026-09-06
---

# ColorAgent

ColorAgent is a modern colour-management module: a CMM for applications in
which scalar CPU, generated/native CPU, SIMD CPU, parallel CPU, and GPU
execution are equal targets of one color program. It owns ICC profile
validation and construction, ColorProgram construction, and colour transform
execution. It must operate without ColorSync or another host color management
system and must therefore remain usable on headless Linux, macOS, and Windows
hosts.

ColorAgent may absorb implementation knowledge and tests from LCMS, and may use
unmodified LCMS as a migration oracle while native coverage grows. Its public
contracts, failure semantics, named working-profile set, transform
representation, and normative execution behaviour belong to this module. A long-term
public "LCMS backend" is not the goal.

ColorAgent contracts are deliberately split by responsibility:

- [ICC](icc.md) owns validated-profile identity, inspection, recognition,
  repair, profile carriers and ICC serialization semantics;
- [ColorAgent Runtime](runtime.md) owns portable ColorProgram/runtime objects,
  execution and runtime report carriers;
- [ColorAgent Embedding And Callable Fragments](embedding.md) owns the
  compiler-linkage artifact used by an enclosing compiler such as PRISM;
- Deterministic CBOR owns the shared ColorAgent
  deterministic-CBOR byte profile used by these carriers.

There is no single ColorAgent "machine artifacts" umbrella contract. Each
artifact schema belongs to the subsystem that gives it meaning.

The native implementation lives at `cpp/coloragent`. It absorbs the former
top-level ICC module and the reusable profile/transform machinery from the
former generic color module. Those older modules are not ColorAgent
submodules or compatibility surfaces.

Phos source and target lowering are defined by the
Phos Compiler.

## Target Completion Model

Finished ColorAgent is a backend-independent compiled colour-program runtime
and CMM. It consumes explicit characterised colour programs, validates and
normalizes them, prepares scalar CPU, generated/native CPU, SIMD, parallel CPU
and GPU realizations, executes them over samples, images and arrays, and emits
deterministic machine-readable reports. It also produces ICC and other profile
carrier realizations through an explicit carrier-compilation lifecycle.

ColorAgent is complete only when these properties hold:

1. The public semantic program model has a versioned producer-independent
   compatibility contract. It describes typed colour/math topology,
   characterised domains, parameters, context, resources and numerical
   contracts without exposing scratch slots, backend buffer indices, C++ graph
   layout, PICTx terms, aPICT terms, editor controls or UI concepts.
2. ColorProgram and report carriers that use CBOR use the shared deterministic-
   CBOR profile. Human-readable output is derived inspection material, not a
   second authoritative program format.
3. The runtime lifecycle is coherent across execution backends:

   ```text
   Program
   -> Executable
   -> ParameterSnapshot / ContextSnapshot
   -> BufferView
   -> Execution
   -> ExecutionReport
   ```

4. Runtime parameter or runtime context changes rebind immutable snapshot data
   and update binding-state identities without changing the semantic Program or
   prepared Executable identity when topology, types and resource layout are
   unchanged. Producer-side resolution context may alter emitted topology or
   resources and therefore may produce a new ColorProgram.
5. Strict scalar execution is the semantic reference for ColorProgram operation
   semantics and lowering. Generated/native CPU execution, SIMD or parallel CPU
   execution and GPU execution are backend realizations that declare
   conformance to the same normalized ColorProgram.
6. Equivalence is a sealed contract, not an observation. A finished realization
   records the semantic program identity, physical/backend executable identity,
   parameter snapshot, context snapshot, source/output contracts, device or
   compiler facts and the accepted numerical tolerance or exactness claim.
   Photographic acceptance of a visual realization is selected by the caller or
   producer policy; ColorAgent records and measures the realization but does
   not decide that it is artistically authoritative.
7. ICC output is a CarrierRealization and conformance artifact for a resolved
   ColorProgram. It is not a separate authored implementation and does not
   decide which producer operations belong in a revision.
8. Gamut, profile inspection, proofing and transform services are queryable
   ColorAgent facilities with explicit source/display semantics, compact
   artifacts and stable metadata contracts.
9. The implementation remains usable without ColorSync, LCMS or another host
   CMM. External CMMs may be comparison or migration oracles, but they are not
   ColorAgent execution authority.
10. Public API surfaces are narrow and opaque. They expose Programs,
    Executables, snapshots, buffer views, reports and profile/gamut services,
    not internal ValueProgram instructions, generated source records, Metal
    resources or diagnostic graph nodes.

### Program Compatibility

The public ColorProgram contract is versioned by schema and capability set.

- Schema-major mismatches are rejected unless an explicit migration path is
  selected.
- Schema-minor changes are additive only where the schema declares extension
  fields or optional capability negotiation.
- Unknown operations are rejected unless the Program declares an optional
  primitive set that the reader explicitly supports.
- Unknown fields in semantic identity material are rejected. Unknown diagnostic
  or annotation fields may be ignored only where the schema permits them.
- Producers target a declared ColorAgent capability set. A runtime that lacks a
  required operation, domain, resource type, numeric mode or carrier policy
  reports an unsupported capability before execution.
- Canonical normalization rules that alter semantic identity require a new
  compiler/schema contract or an explicit migration record.
- Preview artifacts may declare an experimental body schema. Such artifacts are
  valid only for the stated preview support window and must not be presented as
  the stable public instruction ABI.

Current implementation status:

- ICC validation, inspection, named-profile recognition, manifest verification,
  and external-profile fixture manifests live in `cpp/coloragent`.
- Generated matrix/TRC ICC profile writing, sampled RGB-to-D50 ICC profile
  writing, generated-profile self-validation, byte-level RGB-to-D50 ICC
  evaluation, ColorProgram/ValueProgram execution, generated CPU packages and
  generated GPU package foundations live in `cpp/coloragent`.
- PICTx supplies authored processing semantics as a D50-to-D50 sampler when it
  needs a sampled ICC carrier; it does not own ICC container serialization or
  ICC profile execution for this path.
- A first C ABI exists for ICC identity validation, matrix/TRC writer,
  sampled-profile writer, default sampling policies, RGB-to-D50 ICC evaluation,
  resource export, gamut mesh generation, profile information cards and
  selected generated-program metadata.
- Opaque agent/profile/transform handles, transform construction, buffer/image
  execution, profile inspection, and structural recognition are implemented.
- The C ABI and Rust wrapper expose an owner bridge from exact bounded ICC bytes
  to normalized ICC material identity/bytes plus ColorAgent-owned
  `ColorSpace` deterministic CBOR and identity. Callers do not build
  ColorSpace CBOR themselves and missing or invalid material has no profile
  name fallback.
- Matrix/TRC ICC transforms and RGB `3 -> 3` LUT ICC transforms can lower to
  ColorProgram and emit preview Metal `CallableColorFragment` artifacts through
  C++, C and Rust. Callable generation reports typed operation-specific
  outcomes rather than ICC profile errors. Fragment resources are symbolic,
  expose payloads through the public ABI, and carry no final Metal binding
  indices, threadgroup geometry, dispatch ownership or materialization policy.
  The descriptor now reports constructible parameter/context block byte sizes
  and alignments, and the Apple-only conformance test compiles and executes
  fragments acquired through C++ and C inside caller-owned Metal kernels.
- ICC LUT lowering distinguishes resolved external RGB domains from
  profile-local normalized/PCS-side triplet domains. TransformProgram stage
  roles carry stage semantics; diagnostic labels are not semantic authority.
- Explicit destination profile, destination transfer encoding, destination
  channel layout, destination sample storage, descriptor-shaped C/C++ types,
  descriptor execution and full ordered ColorProgram chains are present in the
  native contract.
- `ColourExecutionPlan` now provides a C++ owner planning surface for typed
  source, layer-content, physical-display and execution color spaces,
  backend/callable capabilities, semantically valid layer-content realization
  candidates, transform artifacts, callable artifact identities, profile
  material identities/bytes, numeric/representation requirements, fusion
  constraints and backend capability requirements. Owner transforms use exact
  validated profile material instead of name-equivalence reconstruction, and
  observed physical-display material is preserved as downstream provenance and
  adequacy evidence. Missing color space/material is rejected instead of
  defaulting to sRGB.
- `ColourSampleReadoutRequest`/`ColourSampleReadoutResult` provide a typed
  readout surface for publication-native layer-content RGB samples. Exact
  layer-content color space/profile material produces D50 PCS XYZ and Lab
  values with provenance preserved through the shared ColorAgent D50 XYZ-to-Lab
  primitive. Optional proof CMYK requires explicit proof color space,
  material, rendering intent and BPC; proof availability is reported separately
  from base readout success and currently executes only the bounded SWOP proof
  path.
- Bounded `BufferView` transform execution currently supports interleaved CPU
  RGB/Gray source rows to linear RGB f32/f64 destinations, RGB/RGBA source rows
  to matching RGB/RGBA destination layouts, and profile-encoded RGB/RGBA
  u8/u16le output for the built-in RGB destination profiles that expose an output
  transfer. It also supports RGB source rows to profile-encoded CMYK u8/u16le
  output through the U.S. Web Coated (SWOP) v2 B2A device transform. RGBA output copies alpha unchanged; RGB/RGBA channel addition or
  removal is rejected for callers such as ColorDisk to handle explicitly.
- The stable public ColorProgram runtime ABI, accepted/sealed GPU numerical
  realization, ICC conformance against an accepted realization, complete
  optimizer contract, cross-device backend conformance and deletion of
  temporary per-format execution wrappers remain planned.

## Boundaries

ColorAgent owns:

- bounded ICC parsing, validation, normalization, and exact `icc-*`
  identity;
- inspection and named-profile recognition;
- the verified ColorAgent working set of named profiles;
- deterministic ICC profile construction and serialization;
- immutable profile-chain and ColorProgram construction;
- canonical, inspectable, serializable ColorAgent program IR;
- ColorAgent-owned artifact schemas and identity material;
- rendering intent and black-point-compensation execution;
- proof transforms and gamut testing;
- explicit color and pixel-buffer conversion;
- deterministic, portable headless execution;
- scalar CPU reference execution;
- generated/native CPU, SIMD CPU, ColorAgent-owned parallel CPU, and GPU
  execution from the same ColorProgram;
- executor conformance and comparison.

ColorAgent does not own:

- the shared deterministic-CBOR encoding profile;
- source-container color evidence precedence or missing-profile assumptions;
- source ingress or working-space selection policy;
- channel topology collapse or source-shape rewriting;
- PICTx parameter meaning, lowering decisions, evaluation domains, or sampling
  policy;
- RIG or PRISM whole-scene execution;
- display, proof, or export profile selection;
- revisions, corpora, material storage, or custody;
- host profile discovery.

A platform adapter may discover a host or display profile and submit its bytes
to ColorAgent. Discovery does not grant those bytes named-profile authority.

The intended responsibility split is:

```text
caller policy
  chooses source, destination, proof, intent, BPC, and buffer contract

PICTx
  owns authored semantics, lowering, evaluation, and sampling

ColorAgent
  owns ICC mechanics, profile realization, ColorProgram construction, and execution

resource framing layer
  owns the shared deterministic-CBOR value encoding profile

ColorSync or another host service
  may supply profile bytes or act as an explicitly selected comparison oracle
```

No consumer may reproduce profile validation, ICC identity or ICC transform
policy independently of ColorAgent. Consumers of deterministic CBOR must use the
shared resource profile rather than fork their own encoding rules.

## Colour-Local Scope

ColorProgram is a characterised, colour-local mathematical program. It maps one
input colour value to one output colour value using declared parameters,
runtime context and generic colour resources. It does not describe image
coordinates, neighbourhoods, masks, cel order, blending, spatial passes,
threadgroup topology, tiling, halos or intermediate-image allocation.

ColorAgent may compile a ColorProgram as a standalone executable or produce a
callable target artifact for an enclosing compiler. In the RIG path, PRISM
Compiler links that artifact into its whole-scene Executable; ColorAgent does not
thereby acquire ownership of RIG semantics, whole-program physical planning or
final dispatch topology.

Phos is one producer of ColorPrograms. The Phos compiler, not PICTx or
ColorAgent, lowers typed Phos expressions into ColorProgram operations. PICTx
resolves the ordered photographic request supplied to that compiler. ColorAgent
owns the meaning, validation, normalization and execution of the emitted
ColorProgram.

## Normative ColorProgram Boundary

ColorProgram is ColorAgent's producer-independent mathematical execution
contract. It is not an authored-edit vocabulary and it is not a place for
consumer algorithms to acquire ColorAgent ownership.

The required compilation layers are:

```text
authored producer document
  -> producer resolution
  -> producer-selected source compiler/target lowering
  -> ColorAgent ColorProgram
```

A standalone ColorAgent caller may then prepare a ColorAgent execution backend.
An enclosing compiler such as PRISM may instead request a target-specific
callable artifact from the already-resolved ColorProgram while preparing its own
whole-program Executable.

For PICTx specifically:

```text
authored aPICT controls
  -> ResolvedPICTxCompilation
  -> Phos ColorAgent target lowering
  -> ColorProgram
```

PICTx owns the meaning and mathematical construction of its authored
photographic operations. ColorAgent owns the representation and execution of
producer-independent colour mathematics.

### Primitive admission

A ColorProgram operation is admissible only when all of the following are true:

1. Its complete behaviour can be specified without reference to PICTx, aPICT,
   RIG, an editor control, or another particular producer.
2. Its operands, parameter ranges, boundary behaviour, precision and failure
   behaviour have independently useful mathematical or colour meaning.
3. All producer-specific coefficients and resolved values arrive through
   explicit operands, parameter slots or generic resources.
4. An independent producer could reasonably use the operation without adopting
   PICTx semantics.
5. Every ColorAgent executor can implement it from this specification and the
   operation contract alone.

Suitable operation classes include matrices, transfer functions, arithmetic,
component-wise functions, comparisons, selection, interpolation, curves, LUTs,
colour-coordinate conversions, stable channel ordering and other completely
specified mathematical operations.

A ColorProgram operation MUST NOT encode the complete algorithm, control
convention, contextual model or fixed policy of a producer operation merely
under a generic name. In particular it MUST NOT:

- interpret PICTx slider units or ranges;
- understand a PICTx source-context structure or assign meaning to its indexed
  statistics;
- contain fixed constants, thresholds or positive/negative branches belonging
  to an aPICT;
- decide PICTx operation order or evaluation geometry;
- reconstruct an authored operation from diagnostic provenance;
- collapse a complete photographic tool into one opaque or compound IR
  operation.

An operation such as stable rank-three is admissible if its tie-breaking and
numeric semantics are completely specified. An operation that performs
PICTx's ranked saturation adjustment is not: PICTx must construct that
algorithm from general operations.

### Topology, parameters and resources

The producer owns the topology it emits. ColorAgent validates, normalizes and
may optimize that topology only when the optimization preserves the selected
numerical contract.

Parameter slots are typed executable inputs. They are not authored identities
and MUST NOT imply UI units. Generic resources may contain arrays, curves,
matrices, LUTs or other specified data. ColorAgent interprets each resource
only according to its ColorProgram type; it MUST NOT interpret producer
evidence or source-image statistics according to PICTx-specific conventions.

Diagnostic provenance MAY identify the producing subsystem and authored
operation. Provenance is non-executable and MUST NOT alter compilation or
execution.

### Finalization and physical programs

ColorAgent standalone compilation separates semantic topology from executable
physical layout:

```text
ColorProgram
  semantic operation list and parameter/resource declarations

FinalizedColorProgram
  validated immutable payload, semantic identity, scratch layout,
  operation-constant layout, and parameter-buffer layout

ColorProcessor
  execution-policy-specific physical program and resource plan
```

The ColorProgram identity is the semantic identity of the producer's lowered
mathematics. Diagnostic labels, producer vocabulary and parameter names are not
part of that identity. Operation order, operation kinds, domains, value kinds,
operands, constants, parameter slots and resources are part of it.

A FinalizedColorProgram is the object ColorAgent standalone executors consume.
It binds the canonical payload to the scratch layout and resource byte layout
that downstream CPU, SIMD and GPU implementations use. A processor must not
execute a mutable shadow copy of the program after compilation.

A standalone physical program is a target-specific realization of the same
ColorProgram. It has its own identity and may differ from the semantic operation
list only under the selected numerical contract. Reference scalar execution
preserves the semantic topology. Bounded execution may use a physical program
that removes or fuses operations, but reports both identities:

```text
semantic program identity  -> what mathematics was requested
physical program identity  -> what standalone executable topology ran
processor identity         -> semantic + physical + executor policy
resource plan identity     -> bound resource descriptors for that processor
```

These ColorAgent standalone physical identities are distinct from a PRISM
Executable identity when a callable artifact is linked into a larger scene.

Current physical specialization is deliberately conservative. It may remove
same-domain current-to-current identity matrices and may fuse adjacent
current-to-current matrices for bounded scalar processors. Encode/decode
cancellation is not admitted until the clamp and transfer-boundary contract is
specified well enough to prove that deletion is exact for the accepted domain.

### Reference and peer executors

The normalized ColorProgram is the common source for all ColorAgent execution
targets. CPU and GPU implementations MUST NOT independently reinterpret producer
operations.

ColorAgent distinguishes four authority roles:

```text
semantic reference
  strict scalar execution used to define ColorProgram operation semantics,
  validate lowering, and diagnose backend deviations

backend realization
  generated/native CPU, SIMD, parallel CPU, GPU or other ColorAgent execution
  of the same normalized ColorProgram under a declared numerical contract

accepted visual realization
  a realization selected by the enclosing caller/producer policy as
  authoritative for a resolved photographic or rendering state

carrier realization
  an ICC, LUT, profile or other carrier artifact derived from a resolved
  ColorProgram and measured against a selected ColorAgent realization
```

ColorAgent can record, seal and compare its realizations. It does not decide that
a photographic appearance is accepted; that decision belongs to the enclosing
caller or producer policy. In PRISM, the accepted whole-scene appearance belongs
to the PRISM realization/publication contract.

ColorAgent defines these conformance relationships:

| Comparison | Contract |
| --- | --- |
| Producer canonical evaluator to ColorAgent strict scalar semantic reference | Exact equality when the lowering declares exact strict-scalar semantics. |
| Strict scalar reference to generated/native CPU, SIMD or parallel CPU | The program's named numerical mode; exact where claimed, otherwise a declared bound. |
| Strict scalar reference to GPU | A declared CPU/GPU bound for the same normalized program, resources and parameter snapshot. |
| Accepted ColorAgent realization to carrier realization | A declared carrier policy, sampling policy and measured approximation bound. |

A displayed rounded metric is not a conformance result. Required gates compare
the unrounded values. Required fixture suites MUST fail when their fixtures are
unavailable and MUST use checks that remain active in release builds; an
optional developer suite may report a skip explicitly.

### Non-conforming semantic mega-operations

An implementation operation that embeds a producer's algorithm remains
non-conforming even if current fixtures show exact output equivalence. Such a
result proves duplication, not correct lowering. It MUST NOT be added to peer
executors or treated as stable ColorProgram IR. The algorithm must first be
returned to its producer lowerer and expressed using admissible operations.

## Explicit State

ColorAgent has no ambient working space, default source profile, default
destination profile, rendering intent, BPC setting, profile search path, or
process-global selected CMM.

Every transform request states its effective inputs. Explicit profile selection
does not require raw ICC bytes: a token from the named working-profile set is an
explicit reference to its verified manifest entry and exact validated payload.

## Profile References

Every ColorAgent operation that accepts a profile accepts one of:

```text
named token
  a token in the verified ColorAgent working-profile set

validated profile
  an immutable ColorAgent profile object

ICC payload
  encountered bytes which must pass the requested validation policy

ICC identity
  an icc-* whose exact normalized bytes are resolvable through an explicitly
  supplied registry
```

An `icc-*` is an identity, not a storage locator. ColorAgent must not search
ColorDisk, application state, platform profile directories, or arbitrary host
paths to resolve it.

## Named Working Profiles

The initial named working-profile set is:

```text
srgb
srgb@linear
adobe-rgb
adobe-rgb@linear
display-p3
display-p3@linear
dci-p3
dci-p3@linear
rec2020@linear
aces-ap1@linear
romm
romm@linear
```

The manifest and payload requirements are defined by the
[ICC profile contract](icc.md). Resolution is:

```text
token
  -> verified manifest entry
  -> exact validated ICC bytes
  -> exact icc-* identity
```

A named token selects the current platform realization of accepted named color
semantics. A durable transform record also records the resolved `icc-*`
identity when exact reproduction matters.

Multiple external ICC identities may structurally recognize as the same token.
Recognition does not replace their exact identities and does not make their
bytes the named working payload.

## Profile Contract

A validated profile is immutable and exposes at least:

```text
exact normalized bytes
icc-* identity
ICC header
tag directory
inspection facts
profile information card facts
execution support
diagnostics produced during validation
optional named recognition
```

Only normalized bytes produce a profile object or `icc-*` identity. A
structurally valid but currently unexecutable profile remains valid as
unsupported-profile-model ICC material.

Logical operations are:

```cpp
ProfileValidationResult validateAndNormalizeProfile(ByteSpan encountered, ProfileValidationPolicy policy);
Profile openValidatedProfile(ByteSpan normalized);
Inspection inspect(const Profile& profile);
Recognition recognize(const Profile& profile, const ProfileRegistry& registry);
```

Current validated C ABI profile handles expose stable scalar inspection facts:
ICC version, profile class, data color space, PCS, optional description,
RGB/gray shape flags, matrix RGB availability, shared RGB TRC availability,
chromatic-adaptation availability, and tag count. They also expose current
ColorAgent structural named-profile recognition as an optional token plus
recognition flags. Profile handles also expose a UI-oriented information card:
display name, class label, color-space label, PCS label, white-point label,
transfer summary, and native xy chromaticities for red, green, blue, and white
when those facts are provable from the ICC profile. Registry-backed
exact-manifest recognition remains native until agent configuration defines a
packaged registry source.

Opening normalized bytes must not silently apply another repair policy. Malformed,
unsupported, and absent profiles remain distinct states.

## Product ColorSpace Authority

ColorAgent owns the strongly typed ColorSpace vocabulary used
throughout the platform, as decided by
ADR 0042.
Source and destination profiles, ICC identities, named encodings, NCLX facts,
colour models, PCS and transfer semantics are native enums, variants or
validated identifiers. Other modules import these types rather than defining
parallel token vocabularies.

A ColorSpace is distinct from source evidence, canonical ICC material,
physical pixel representation and transform support. Named recognition is
optional classification of a valid ColorSpace. It never gates validity
and never returns an `unknown` token.

Profile class, data colour space, PCS, channel model and count, profile identity,
named metadata, transform pipeline stages and pixel-buffer packing are separate
types. The public ABI does not encode pixel format as one opaque packed word and
does not infer any of these facts from a general profile string.

The durable invariant is:

> `ColorSpace` describes what values mean. `PixelBufferFormat`
> describes how values are stored. `ContainerColourEvidence` describes what a
> file claimed. `TransformSupport` describes what a concrete operation can
> execute.

The optional 16-byte ICC header profile ID and the canonical `icc-*` identity
are distinct typed fields. ICC four-byte signatures are typed values. Neither
is represented as an unchecked general string.

Serialized variants have one required `type` discriminant. The C ABI expresses
the same closed variants with tagged structures and enums; Rust bindings expose
corresponding enums. Strings are accepted only by explicit parsers at textual or
wire boundaries.

A native variant has one payload type per alternative. ColorAgent must not model
it as a discriminator enum beside one structure containing every alternative's
fields, and must not preserve legacy carrier, evidence or resource structures
behind a typed façade. A C tagged union is a boundary representation of the same
variant, not a second domain model. Each migration moves the production path and
deletes the superseded representation.

## Transform Contract

A transform is compiled from an explicit ordered transform specification. The
minimum stage description contains:

```text
source profile
destination profile
destination transfer encoding
source pixel format
destination pixel format
direction
rendering intent
black-point compensation
```

Supported directions are:

```text
device to PCS
PCS to device
device link
```

The rendering intents are:

```text
perceptual
relative colorimetric
saturation
absolute colorimetric
```

An ordinary conversion is a source-to-PCS stage followed by a PCS-to-destination
stage. Abstract, device-link, and proof profiles use the same ordered-stage
model rather than unrelated special-case transform APIs.

The architectural centre is:

```text
ICC bytes or named profiles
  -> validated profile model
  -> ColorAgent ColorProgram
  -> resolved/composed ColorProgram for explicit external port contracts
  -> ColorAgent standalone execution or callable producer artifact
```

ColorProgram is the durable semantic object for profile-derived transforms as
well as producer-authored colour programs. A profile transform compiler may use
internal construction objects, including legacy `TransformProgram` objects, but
those objects are not a second public semantic centre. They either compile to a
ColorProgram or remain private implementation detail.

A profile-derived ColorProgram contains explicit curve evaluation, matrices,
chromatic adaptation, PCS conversions, CLUT stages, range operations, alpha
policy where applicable, and destination encoding. It must be inspectable,
serializable, fingerprintable, and independent of one device or executor.

Logical construction is:

```cpp
CompileResult compileTransform(
  const TransformSpec& specification,
  const CompilerOptions& options
);
```

A compiled transform is immutable, thread-safe, reusable, and retains its
complete effective specification. Compilation validates profile classes,
channel counts, PCS compatibility, direction, intent, BPC applicability,
transform topology, and executor support before any pixel execution begins.
The successful result reports the ColorProgram semantic identity, not a
separate transform-program identity.

No transform may silently substitute sRGB, a similarly named profile, a system
profile, another intent, or an executor default.

Current implementation supports a single ordinary source-to-destination
transform. The public compile contract is reset around explicit source and
destination profiles plus explicit destination output encoding, layout, and
storage. Source-container evidence, embedded-profile precedence, and
missing-profile assumptions belong to ColorDisk or another caller policy layer,
not to ColorAgent transform identity.

```text
ColorDisk IngressDecision
  evidence type
  assumption
  selected source profile
  warnings

ColorAgent TransformSpec
  source profile
  destination profile
  destination encoding
  source pixel format
  destination pixel format
  rendering intent
  black-point compensation
```

Two inputs that resolve to the same source profile and pixel format must be
able to reuse the same ColorAgent transform even if their ingress provenance
differs.

### ColorDisk pixel-access integration

ColorDisk may orchestrate a requested colour conversion as part of bounded pixel
access or recoding. ColorDisk resolves the opened image's ColourInterpretation,
decodes the container, and supplies explicit source and destination pixel
contracts. ColorAgent remains the authority for profile color space,
transform semantics, compilation, and execution.

This cooperation does not give ColorAgent image-codec, storage, Pinlib,
residency, alpha-adaptation, or image-encoding responsibilities. It does not
give ColorDisk authority to select an implicit destination colour encoding.

Preserve-colour pixel access does not execute a transform merely to normalize
the API. Convert-colour access always names its destination and transform
policy. ColorAgent accepts and produces bounded buffers under the enclosing
ColorDisk stream's backpressure contract; neither module requires a complete
image allocation.

Current development wrappers still expose per-format execution calls while
in-repo consumers move to descriptor execution. Those wrappers do not define
the long-term ABI.

## Transform Reproducibility

A transform description suitable for caching or durable provenance includes:

```text
ordered validated profile identities
stage directions
stage rendering intents
stage BPC settings
numeric execution policy
ColorProgram semantic identity
ColorAgent contract version
normative executor version where required
```

The description must distinguish semantic transform identity from a cache key
and from the identity of any resulting material.

An explicitly selected non-normative executor may produce
implementation-specific results. Such results record the executor identity and
must not be represented as normative ColorAgent output.

## Color And Pixel Buffers

ColorAgent supports both lists of colors and rectangular pixel buffers.

A buffer contract states at least:

```text
width and height, or color count
sample type
channel order
interleaved or planar storage
byte order where applicable
pixel, row, and plane strides
memory ownership
resource type
tile or region
synchronization ownership
in-place eligibility
alpha mode
extra-channel policy
```

Initial sample types are:

```text
u8
u16
f16
f32
f64
```

Alpha is not passed through an ICC color transform. Straight alpha is carried
independently. Premultiplied alpha requires an explicit unpremultiplication and
repremultiplication policy. Extra channels require an explicit copy, map, or
drop policy.

The buffer contract must not assume host-owned byte arrays. It must support
ordinary CPU memory, externally owned shared allocations, and platform resource
adapters such as Metal buffers/textures or Vulkan resources. Platform handles
belong to small adapter surfaces; the ColorProgram remains platform neutral.

Program ports define exact required characterised domains. External
`BufferView` contracts state storage and the color space of the supplied
or requested samples. If external buffer color space differs from a base
program port, ColorAgent must not hide an implicit conversion inside backend
preparation. The conversion is semantic mathematics and must be composed
explicitly:

```text
base ColorProgram
+ explicit external port contracts
+ explicit conversion policy
-> resolved/composed ColorProgram
-> Executable
```

Preparation may perform that composition, but it must return and report the
resolved ColorProgram identity. At run time, bound BufferViews must exactly
match the prepared external contracts.

Execution policy states at least:

```text
executor
  automatic | scalar-cpu | cpu | gpu

parallelism
  caller-owned | coloragent-owned

precision
  strict | balanced | fast

conformance
  reference | bounded | implementation-defined
```

Strict scalar CPU execution is the semantic reference for ColorProgram
operation semantics. Generated/native CPU, SIMD, parallel CPU, and GPU
executors consume the same ColorProgram and declare their conformance to that
reference or to an explicitly accepted backend realization.

The numeric contract defines:

- normalization of integer samples;
- rounding and quantization;
- clipping behaviour;
- treatment of negative and above-one floating-point values;
- treatment of NaN and infinity;
- safe in-place operation;
- overlap and alignment requirements.

Execution is logically:

```cpp
Status applyColors(
  const Transform& transform,
  const ConstColorBuffer& source,
  ColorBuffer& destination
);

Status apply(
  const Transform& transform,
  const ConstImageView& source,
  ImageView& destination
);
```

Source and destination channel models must agree with the terminal profiles.
Unsupported buffer layouts fail before partial execution.

Current C ABI buffer execution is an initial subset:

```text
source transform input: interleaved RGB, RGBA, or gray u8/u16le/f32/f64
source display input: linear RGB f64 or linear gray f64 with explicit source profile
destination: linear RGB/RGBA f32/f64 values, profile-encoded interleaved RGB/RGBA u8/u16le,
             or U.S. Web Coated (SWOP) v2 profile-encoded CMYK u8/u16le
flat views: explicit pixel stride on both source and destination
image views: width, height, pixel stride, and row stride
u16le source views: byte-addressed and little-endian
f32/f64 source views: strides and lengths are sample elements, not bytes
alpha: ignored by colour transform; RGBA direct output requires RGBA input and
       copies alpha unchanged with storage conversion only; RGB/gray to RGBA and
       RGBA to RGB are rejected because callers own alpha adaptation;
       display buffer projection may accept a separate straight alpha u8 channel
floating-point transform input: finite normalized source-profile values;
       NaN and infinity fail before any destination value is written
```

`TransferEncoding::profileEncoded` means samples are encoded according to the
destination profile's transfer contract. Profile-encoded output no longer
inserts a destination-to-display-sRGB matrix. sRGB output is obtained by
requesting the `srgb` destination profile; linear built-in profiles encode with
the linear transfer because that is their profile transfer. Other target
profiles fail before any destination bytes are written until their output
transfer contracts are executable.
The current CMYK path is explicit PCS-to-device LUT execution for the registered
U.S. Web Coated (SWOP) v2 profile; it is not a claim that arbitrary CMYK output
profiles are executable.

Linear working-buffer projection to Display sRGB RGBA `u8` currently accepts
`srgb@linear` / Rec.709-linear and `rec2020@linear` source profile tokens.
Unsupported source profile tokens fail before any destination bytes are written.

Wider buffer contracts, including planar layouts, arbitrary external resource
kinds, and arbitrary non-built-in profile-encoded output remain future work.

## Proofing And Gamut Testing

Soft proofing is an ordered transform containing an explicit source profile,
proof profile, and final display or output profile. ColorAgent does not select
any of them.

Gamut testing evaluates colors against an explicit proof transform and returns
either per-color results or a one-channel image mask. The result contract must
state whether a value means in gamut, out of gamut, or indeterminate.

Proof and gamut operations share ordinary transform construction, intent, BPC,
buffer, and failure contracts.

## ICC Writers

ColorAgent accepts ICC-level construction requests. It does not accept PICTx
documents, ResolvedPICTxCompilation artifacts or Phos source.

The initial construction forms are:

```text
matrix/TRC profile
sampled transform profile
```

A matrix/TRC request contains profile class, data color space, PCS, colorant
matrix, channel curves, media white point, optional chromatic adaptation, and
descriptive metadata.

A sampled-transform request contains profile class, input color space, PCS,
source matrix/TRC decoding contract, grid shape, sample encoding, a D50-to-D50
sampler callback or equivalent precomputed samples, optional shapers or output
curves, and descriptive metadata.

Writing is logically:

```cpp
WriteResult writeProfile(const MatrixTrcProfileSpec& specification);
WriteResult writeProfile(const SampledTransformSpec& specification);
```

A successful writer operation:

1. validates the complete construction request;
2. serializes deterministically;
3. validates and normalizes the resulting bytes through the ordinary profile validation contract;
4. verifies round-trip inspection facts;
5. returns an immutable profile, normalized bytes, and `icc-*` identity.

Tentative bytes that fail self-validation or round-trip verification are never
returned as a successful profile.

PICTx owns revision policy, lowering decisions, evaluation-domain choices and
authored photographic acceptance. ColorAgent owns source profile decoding, grid
traversal, sampled ICC construction, deterministic serialization,
self-validation, identity, byte-level ICC evaluation and measurement against a
selected ColorAgent realization.

## Agent And Executor Model

The embeddable API is scoped through an agent object rather than process-global
state:

```cpp
Result<Agent> createAgent(const AgentConfig& configuration);
```

An agent owns bounded resources, verified named-profile registries, executor
configuration, and ColorProgram caches. Profile and program objects remain
immutable and may outlive individual calls according to their language binding.

An agent may carry imported LCMS code during migration, and it may expose
explicit comparison oracles for conformance work. Those are not public semantic
backends. Public ColorAgent execution is defined by ColorPrograms and executor
conformance.

Execution modes may include:

```text
normative
  the selected ColorAgent output contract for a resolved ColorProgram

reference
  strict scalar execution of the ColorProgram semantic operations

bounded
  generated/native CPU, SIMD, parallel CPU, or GPU execution with declared
  tolerance against strict scalar or an accepted backend realization

comparison
  an explicitly selected external oracle such as unmodified LCMS or ColorSync
```

Executor selection is explicit configuration, never ambient host preference.
Portable normative operation must remain available without a platform CMM.

## C ABI

ColorAgent exposes a stable C ABI using opaque handles:

```c
typedef struct ocl_coloragent ocl_coloragent;
typedef struct ocl_coloragent_profile ocl_coloragent_profile;
typedef struct ocl_coloragent_transform ocl_coloragent_transform;
```

The ABI provides at least:

```text
agent creation and release
profile validation and release
profile bytes, identity, inspection, and recognition
named-profile resolution
transform compilation and release
color-list execution
pixel-buffer execution
matrix/TRC profile writing
sampled profile writing
diagnostic enumeration
contract, version, executor, and conformance reporting
```

Exceptions must not cross the C ABI. Returned handles have explicit ownership
and release functions. Rust, Go, Swift, and other bindings wrap these handles
rather than reproduce ICC logic.

Current implementation starts this ABI with agent, validated-profile, and
compiled-transform handles. Profile handles expose identity, normalized bytes,
inspection facts, ColorSync-like profile-card facts, native xy chromaticities,
and structural named-profile recognition. Transform
compilation receives an explicit source profile handle plus an options struct
containing target profile token, rendering intent, and black-point-compensation
policy. The
initial transform handle supports RGB sample execution plus interleaved
RGB/RGBA/gray `u8`, `u16le`, `f32`, and `f64` buffer and image execution to
linear RGB/RGBA `f32`/`f64`, profile-encoded RGB/RGBA `u8`/`u16le` where the
destination profile's output transfer is implemented, or U.S. Web Coated (SWOP)
v2 profile-encoded CMYK `u8`/`u16le`. RGBA output requires RGBA
input and copies alpha unchanged; channel addition/removal is rejected.
It reports its target profile, reason, availability flags, and stable transform
identity input. ColorAgent IR, executor selection/reporting, registry-backed
exact profile recognition, arbitrary profile-encoded output for non-built-in
destination profiles, ordered chains, proof transforms, and gamut testing remain
future ABI expansion points.

## CLI

The developer and operator command is:

```text
ocl-coloragent
```

Its command groups are:

```text
profiles
  list, show, export, and verify the named working-profile set

profile
  validate, normalize, inspect, recognize, repair, and write ICC profiles

transform
  construct and describe ordered profile transforms

convert
  transform explicit color lists or raw pixel buffers

proof
  construct and execute proof transforms

gamut
  evaluate colors or buffers against an explicit proof profile

compare
  compare ColorAgent with an explicitly selected external oracle

conformance
  verify named profiles, writers, transforms, executors, and oracle tolerances

host
  inspect optional platform profile discovery adapters

version
  report ColorAgent contract, implementation, and executor versions
```

Where a profile argument is accepted, the CLI accepts a named token, ICC path,
or explicitly resolvable `icc-*`.

Examples:

```bash
ocl-coloragent profiles list
ocl-coloragent profiles show srgb
ocl-coloragent profiles export rec2020@linear --output rec2020-linear.icc
ocl-coloragent profiles verify

ocl-coloragent profile validate encountered.icc
ocl-coloragent profile inspect encountered.icc --tags
ocl-coloragent profile recognize encountered.icc
ocl-coloragent profile normalize encountered.icc --output normalized.icc

ocl-coloragent transform describe \
  --from adobe-rgb \
  --to srgb \
  --intent relative \
  --bpc

ocl-coloragent convert color \
  --from srgb \
  --to rec2020@linear \
  --rgb 0.8,0.2,0.1

ocl-coloragent convert colors \
  --from srgb \
  --to display-p3 \
  --input colors.ndjson \
  --output converted.ndjson
```

Raw raster conversion requires explicit geometry and layout:

```bash
ocl-coloragent convert buffer \
  --from adobe-rgb \
  --to srgb \
  --size 6000x4000 \
  --input-layout rgb:u16le:interleaved \
  --output-layout rgb:u16le:interleaved \
  --input pixels.rgb16 \
  --output converted.rgb16
```

The CLI does not decode or encode JPEG, TIFF, HEIF, PNG, or other image
containers. Container evidence and assumption policy remain outside
ColorAgent.

Complex profile chains may be supplied as an explicit job document:

```bash
ocl-coloragent transform run --job transform.json
```

A host adapter may expose:

```bash
ocl-coloragent host profiles list
ocl-coloragent host display-profile
ocl-coloragent host display-profile --display 2 --export display.icc
```

These commands are unavailable when the relevant platform adapter is absent.
Discovered profiles enter the ordinary validation path and do not join the named
working-profile set automatically.

## Conformance

ColorAgent conformance covers at least:

- validation and invalid-profile fixtures;
- exact named-profile manifest verification;
- writer self-validation and byte determinism;
- profile-chain construction;
- rendering intents and BPC;
- matrix/TRC, LUT, abstract, device-link, Gray, RGB, CMYK, and supported
  multichannel execution;
- integer and floating-point buffer semantics;
- alpha and extra-channel handling;
- proof and gamut results;
- thread safety and transform reuse;
- hostile-input resource limits;
- comparison against pinned reference vectors.

Comparison oracles may include unmodified LCMS2, ColorSync, and Adobe CMM where
available. Comparison reports must identify the oracle, versions, sample
domain, error metric, maximum error, mean error, and worst-case input.

An external comparison oracle being unavailable is a reported capability state,
not a conformance failure of portable ColorAgent.

## Failure Contract

Failures are structured and distinguish at least:

```text
invalid argument
malformed profile
repair required or refused
unsupported ICC version
unsupported profile class
unsupported color space or channel model
unsupported transform topology
incompatible profile chain
unsupported pixel layout
transform compilation failure
transform execution failure
writer failure
resource limit exceeded
executor unavailable
comparison oracle unavailable
internal failure
```

Diagnostics carry byte offset, tag signature, transform-stage index, and
machine-readable code where applicable.

Malformed profiles, hostile dimensions, unsupported profiles, unavailable
executors, and unavailable comparison oracles are ordinary reported failures.
They must not terminate the process.

## Confirmation

Future humans and agents should be able to answer:

- Is ColorAgent a portable CMM? Yes.
- Does it require ColorSync? No.
- May it use ColorSync explicitly on a Mac host? Yes.
- Are named profile tokens explicit profile selections? Yes.
- Does a token replace exact ICC identity? No.
- Does ColorAgent choose working spaces or missing-profile assumptions? No.
- Does ColorAgent understand PICTx authoring semantics? No.
- Does PICTx serialize ICC independently? No.
- Does ColorAgent own ColorAgent's deterministic-CBOR byte profile? No; resource framing layer
  does, while ColorAgent owns its artifact schemas.
- May ColorAgent silently substitute a profile, intent, BPC setting, or
  executor? No.
- Does the CLI decode ordinary image containers? No.
