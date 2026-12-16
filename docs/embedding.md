---
date: 2026-08-31
status: agent-draft
basis: 0035, 0036, 0040, 0042
implementation: partial
amended: 2026-09-11
---

# ColorAgent Embedding And Callable Fragments

ColorAgent compiles colour-local ColorPrograms for either standalone execution
or embedding within a larger executable. This contract defines the producer
artifact/linkage boundary used by a host compiler such as PRISM without exposing
ColorAgent's internal ValueProgram, scratch layout or compiler graph.

## Compilation Products

### StandaloneExecutable

A standalone executable owns complete buffer dispatch:

```text
resolved ColorProgram
+ Device
+ external buffer contracts
+ execution policy
-> StandaloneExecutable
```

It is invoked through the ColorAgent runtime lifecycle.

### CallableColorFragment

A callable colour fragment is a target-specific pure colour function intended
for an enclosing compiler such as PRISM:

```text
resolved ColorProgram
+ target contract
+ callable linkage contract
+ numeric policy
-> CallableColorFragment
```

The fragment does not own image dispatch, coordinates, masks, blending,
threadgroups, tiles or intermediate-image allocation.

For the initial Metal contract its logical call shape is:

```metal
float3 ocl_ca_fragment_<identity>(
    float3 input,
    constant ColorAgentFragmentParameters& parameters,
    constant ColorAgentFragmentContext& context,
    constant float* resource0,
    ...
);
```

The exact source-language spelling is target-specific. The semantic value ABI,
domains and symbolic binding layouts are explicit. The initial Metal source ABI
uses a fixed signature shape: parameters and runtime context are always present,
and symbolic resources follow them in descriptor order.

For the current Metal ABI:

- `ColorAgentFragmentParameters` has minimum byte length 4 and alignment 4. If
  there are no live parameters it contains `uint reserved`; otherwise it
  contains one `float` per described parameter in descriptor order.
- `ColorAgentFragmentContext` has byte length 4 and alignment 4, currently
  `uint reserved`.
- Every argument buffer a caller must construct is described by the fragment
  descriptor; callers must not inspect generated source to discover required
  storage sizes or alignments.
- Symbolic resource arguments appear after `input`, `parameters` and `context`
  in ascending `CallableColorFragmentResourceDescriptor::logicalIndex` /
  descriptor-vector order. ColorAgent gives each resource a fragment-local name
  such as `resource0`, but does not assign final Metal buffer indices.

Current implementation status: C++ can lower matrix/TRC and RGB 3D-LUT ICC
`TransformProgram`s to `ColorProgram`, compile them to a bounded scalar
`ColorProcessor`, and emit a Metal `CallableColorFragment`. The C and Rust
bindings expose owning fragment handles, descriptors, source text, symbolic
resource descriptors, resource payloads, block sizes/alignments and
target-capability strings. Callable generation has an operation-specific status
domain and does not report topology, target, source-generation or compilation
failures as ICC profile parsing/writing failures. An Apple-only conformance test
compiles matrix/TRC and RGB `3 -> 3` LUT fragments acquired through both the C++
API and the public C ABI inside caller-owned Metal kernels, then binds the
described resources without giving ColorAgent dispatch or final binding
ownership. The artifact remains a preview ABI until that test is run and kept
green on the Darwin CI lane.

## Fragment Contract

A callable fragment records at least:

```text
base and resolved ColorProgram identities
physical fragment identity
target/compiler contract identity
generated-source identity
callable symbol and value ABI
exact input/output characterised domains
parameter-block descriptor
runtime-context descriptor
generic resource descriptors
numeric/conformance policy
diagnostic-map identity
required target capabilities
```

The implemented preview descriptor records:

- target contract identity and target kind;
- base, physical, processor and value-program identities;
- generated source identity and callable symbol;
- input/output `ColorProgramDomain` and value kind;
- parameter-block and runtime-context descriptors;
- symbolic resource descriptors with fragment-local names and payload access;
- required target capabilities;
- numeric and conformance policy labels;
- diagnostic-map identity.

Callable-fragment generation failures are operation-scoped. The C ABI exposes
`ocl_coloragent_callable_generation_status`, C++ exposes
`CallableColorFragmentGenerationResult`, and Rust exposes
`CallableGenerationError`. Public bindings must distinguish at least:

- unsupported transform topology;
- invalid program;
- unsupported target or target capability;
- source-generation failure;
- target compilation failure.

These failures must not be reported as ICC profile writer failures.

The preview Metal callable lowerer deliberately supports only colour-triplet
matrix/curve programs and RGB `3 -> 3` LUT programs. Remaining unsupported ICC
callable topologies include PCS-to-device LUTs with non-triplet outputs such as
Lab/CMYK `3 -> 4`, generalized N-channel transforms, gray-only callable value
ABIs, alpha-bearing fragment ABIs and LUT stages requiring matrix-offset
semantics not yet normalized into `ColorProgram`.

A fragment is colour-local and MUST:

- map one input colour value to one output colour value;
- have no coordinate, neighbourhood, mask or canvas access;
- perform no undisclosed storage read or write;
- require no barrier, threadgroup shape or dispatch geometry;
- disclose every parameter, context and resource dependency;
- preserve the selected numerical contract;
- be safe to call, inline or fuse where the enclosing program's dependencies
  permit.

Alpha, masks and compositing are outside the initial fragment value ABI. A
future alpha-bearing ColorProgram port requires a separately versioned explicit
contract.

## Relocatable Bindings

Fragment bindings are local and symbolic. They are not final Metal buffer
indices, Vulkan descriptor bindings or PRISM Executable binding locations.

```text
fragment-local parameter/context/resource binding
  -> PRISM Compiler/linker relocation
  -> whole-program physical binding layout
```

The fragment identity is independent of where the enclosing Compiler finally
places those bindings. Runtime parameter/context values are likewise absent from
ColorProgram, fragment-source and fragment identity; they belong to immutable
runtime snapshots/binding state.

## PRISM Linking

RIG/PICTx resolution contributes backend-neutral colour computation semantics to
`InstrumentProgram`. `CallableColorFragment` is a downstream target artifact requested
while PRISM Compiler prepares an Executable for a particular target.

ColorAgent consumes its own typed `ColorProgram` and embedding contracts. It
does not parse authored PICTx carriers or Phos source, reconstruct aPICT order,
or infer producer meaning from labels. PICTx and Phos resolve those inputs before
ColorAgent target preparation.

Conceptually:

```text
PICTx authored state
  -> producer resolution
  -> backend-neutral colour computation in InstrumentProgram
  -> PRISM Compiler(target)
  -> CallableColorFragment
  -> whole-program linkage / fusion / physical binding allocation
  -> Executable
```

PRISM Compiler owns whole-program physical planning because it can see the
complete resolved computation, output contract and target capabilities. It may
inline or fuse callable fragments with surrounding lawful computation, or
materialize where dependency, locality, observation or physical constraints
require it.

A ColorAgent fragment never dictates a InstrumentProgram node boundary, fusion region,
materialization point, dispatch count, threadgroup shape or cache boundary.

The current generic Phos handoff into backend-neutral ColorAgent computation is:

```cpp
ocl::phos::LinkedProgram linked = ...;
ocl::phos::PhosColorComputationResult computation =
    ocl::phos::lowerLinkedProgramToColorComputation(linked);
```

The resulting `PhosColorComputation` carries the exact linked Phos program
identity, normalized executable identity, working-context identity, context
snapshot identity, method/module stages, a ColorAgent `ColorProgram`, and the
initial `ParameterBlock`. It is not a PICTx/aPICT result type. PICTx may produce
the ordered linked-program request, but ColorAgent target lowering consumes the
generic ColorProgram/processor artifact and remains independent of individual
aPICT identities such as Saturation, Exposure or Levels.

The canonical generic target-artifact handoff is ColorAgent-owned:

```cpp
ocl::coloragent::CallableTargetArtifactGenerationResult artifact =
    ocl::coloragent::compileCallableTargetArtifact(
        computation.computation.program,
        targetContract,
        computation.computation.identity);
```

Phos may provide an adapter that supplies its backend-neutral computation:

```cpp
ocl::coloragent::CallableTargetArtifactGenerationResult artifact =
    ocl::phos::compileColorComputationCallableArtifact(
        computation.computation,
        targetContract);
```

`PhosColorComputation::identity` is a topology/program identity. It excludes
live runtime parameter values. Runtime values belong to the initial or current
ColorAgent `ParameterBlock`; replacing those values updates the bound argument
buffer, not the target source. The context snapshot identity is explicit and
separate from the working-context identity.

`CallableTargetArtifact` is a reusable ColorAgent compiler product. It carries
the source, callable symbol, value ABI, parameter/context block descriptors,
symbolic resources, target capabilities and diagnostic identities returned by
`CallableColorFragment`. It is installable in a PRISM Executable, but it is not
semantic InstrumentProgram state and it does not assign final Metal resource indices,
threadgroup geometry, dispatch policy, fusion boundaries or materialization
points. Phos does not own target contracts or Metal artifact semantics.

Generated source, a callable function and `CallableTargetArtifact` are inputs to
whole-program linkage. None is itself a PRISM `Executable`.

## Compilation Versus Binding

```text
topology, type, resource-layout, specialization or target-policy change
  -> compile or relink as required

runtime parameter/context value change
  -> bind a newer snapshot
```

A runtime edit MUST NOT regenerate fragment source or recreate target machinery
unless it changes a declared dependency of that machinery.

Topology/specialization inputs and runtime values are distinct declarations. A
value used to change generated structure or resource layout is not an ordinary
live parameter.

## Fragment Package

The current preview carrier uses deterministic CBOR and schema:

```text
opencolorlab.coloragent.callable-fragment.v0
```

It carries the fragment's semantic/physical identities, target facts, generated
code bytes, callable records, symbolic binding descriptors, numeric policy and
diagnostic identity. It excludes live values, final host binding locations,
native handles and RIG/PICTx authored semantics.

The carrier uses the shared
Deterministic CBOR profile. This draft does
not make the current preview body shape a permanent public ABI; the schema must
be versioned deliberately when the callable ABI is frozen.

No generic ColorAgent "machine artifact" umbrella owns this carrier. This
specification owns the callable-fragment contract.

## ICC-Derived Domains

ICC transform lowering must not infer RGB or linear-light semantics merely from
three-component cardinality.

For RGB AToB LUT profiles, ColorAgent currently uses profile-local triplet
domains inside the lowered `ColorProgram`:

```text
resolved encoded RGB input
  -> ICC A curves
  -> profile-normalized triplet
  -> optional CLUT input matrix
  -> profile-normalized triplet
  -> 3D triplet CLUT
  -> profile PCS-side triplet
  -> optional M curves / M matrix
  -> profile PCS-side triplet
  -> B curves
  -> characterized D50 XYZ
  -> destination RGB color space
```

`profile-normalized triplet` and `profile PCS-side triplet` are ColorAgent
internal value domains. They describe profile-local ICC pipeline values, not a
public RGB colour space. The fragment exposes only the properly characterized
external input and output domains.

TransformProgram stage roles, such as `iccAtoBInputCurves`,
`iccAtoBClut`, `iccAtoBMiddleCurves`, `iccAtoBMatrix` and
`iccAtoBOutputCurves`, are operation semantics. Human labels are diagnostics
and provenance only; they must not be used to infer program meaning.

The current CLUT primitive is deliberately `3 -> 3`. PCS-to-device `3 -> 4`
LUT lowering remains rejected until ColorProgram grows an explicit
N-channel/value-domain contract.

## Required Conformance

Before this ABI becomes stable, tests must prove:

1. A producer-independent ColorProgram compiles standalone and as a fragment.
2. Standalone execution equals equivalent one-cel PRISM embedding under the
   declared numerical contract.
3. Compatible adjacent colour computations may be linked/fused without changing
   the accepted result.
4. Runtime parameter rebinding changes snapshots/output without changing
   fragment source or fragment identity when its structural dependencies are
   unchanged.
5. Relocating one fragment changes enclosing physical linkage/layout identity,
   not the fragment's semantic identity.
6. Fragment execution remains conformant across lawful fused and materialized
   realizations.
7. ColorAgent rejects spatial/RIG/PRISM semantics at the ColorProgram boundary.
