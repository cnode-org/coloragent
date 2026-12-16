---
date: 2026-08-12
status: accepted
basis: 0010, 0031, 0034, 0035
implementation: partial
amended: 2026-08-24
---

# ICC Profiles

This specification owns the module's ICC profile validation, identity,
ColorSpace, named-profile recognition, profile-directory, and native
library contracts.

It does not own container colour assumptions, named gamut-token semantics,
ColorDisk storage, or PICTx authoring semantics. Those remain with their
respective specifications.

## Terms

```text
encountered bytes
  bytes presented as an ICC payload by a container parser, caller, or profile
  directory

validated profile
  a conformant ICC payload validated by this contract, either unchanged or after
  deterministic structural normalization

ICC identity
  icc-<base58b12> over the exact normalized profile bytes

ColorSpace
  facts proved from profile structure and tags

named recognition
  a mapping from a validated profile to a canonical colour-space token

profile directory
  an explicitly supplied directory of distributed, named ICC payloads
```

Encountered bytes are evidence, not automatically an ICC identity. Only
normalized bytes receive an `icc-*` identity or may be published as ICC
material.

## ColorAgent ICC Boundary

The storage-independent native implementation lives inside `cpp/coloragent`.
Its public API must not depend on ColorDisk, Pinlib, a source container,
library rows, filesystem custody, or system profile discovery.

The intended dependency direction is:

```text
cpp/digest
  ↑
cpp/coloragent
  ↑
ColorDisk and other consumers
```

Source decoders extract opaque ICC bytes and container evidence. ColorAgent
parses, validates, repairs, identifies, characterizes, and recognizes profiles.
ColorAgent owns sample transformation once the caller supplies explicit source
and destination profile references. ColorDisk may persist normalized bytes and
compact facts, but storage is not part of the ColorAgent ICC contract.

## Resolved Program CarrierRealization

ColorAgent may realize or approximate a resolved ColorProgram as an ICC profile
when an ICC carrier can represent the program under an explicit sampling and
carrier policy. The ICC candidate is a carrier realization of the ColorProgram
and its bound parameter/context snapshots. It is not an authored operation
source and it must not contain producer-specific execution semantics outside
the resolved generic ColorAgent program.

A ColorAgent `CarrierRealization` records at least:

- the exact ICC identity;
- the ColorProgram semantic identity;
- the selected execution or sampling realization identity;
- the parameter snapshot identity;
- the context snapshot identity;
- the input and output color-space contracts;
- the carrier type, carrier policy, grid policy, range policy and
  interpolation policy;
- the measured exactness or approximation bound against the selected
  ColorAgent execution realization.

The ICC bytes carry the portable profile transform. They are not required to
carry all ColorAgent realization metadata in standard ICC tags. The
CarrierRealization report is the deterministic CBOR artifact that binds exact
ICC bytes to the ColorProgram, snapshots, selected execution realization,
sampling policy and conformance measurements. A revision derivative record may
reference a CarrierRealization, but publication, currentness and replacement
remain outside ColorAgent.

When a GPU or other backend realization has been accepted by caller or producer
policy as the numerical authority for a program, ICC conformance is measured
against that accepted realization. Until such an acceptance event exists,
strict scalar ColorProgram sampling may be used as a bootstrap implementation
route, but the resulting ICC remains identified as a scalar-sampled
CarrierRealization.

## Profile Validation API

The normative logical operations are:

```cpp
ParseResult parse(ByteSpan bytes, ParseLimits limits);
ValidationResult validate(const Profile& profile, ValidationPolicy policy);
ProfileValidationResult validateAndNormalize(ByteSpan bytes, ProfileValidationPolicy policy);
Identity identify(ByteSpan normalized_bytes);
Inspection inspect(const Profile& profile);
Recognition recognize(const Profile& profile, const Registry& registry);
```

Concrete C++ names may differ, but the data and failure semantics must not.

### Parse

Parsing is bounded. Limits cover at least payload size, tag count, tag extent,
nested element count, text size, and allocation. Arbitrary input must never
cause out-of-bounds access, integer overflow, unbounded work, or process
termination.

Parsing returns structured diagnostics with byte offsets and tag signatures
where available. It does not guess missing colour semantics.

### Validation

Validation classifies an encountered payload as one of:

```text
valid
normalized
invalid
unsupported-profile-model
```

`unsupported-profile-model` means the payload is structurally valid ICC material but a
requested higher-level operation cannot interpret its profile class, channel
model, PCS, or transform topology. It must not be collapsed into `invalid`.
ICC.1 major versions 2 and 4 are currently executable candidates. ICC.2 major
version 5 is a known profile family and may be validated as `unsupported-profile-model` when
its structure is otherwise valid; it must not be rejected merely because the
current transform executor is ICC.1-only.

### Validation And Normalization

Profile validation returns:

```text
status
  valid | normalized | invalid | unsupported-profile-model

diagnostics
repairs
normalized bytes, when valid or normalized
icc identity, when normalized bytes exist
inspection facts, when provable
```

A conformant profile is validated byte-for-byte unchanged. Repair is
deterministic: the same encountered bytes, policy version, and implementation
contract produce the same normalized bytes.

A structurally conformant profile may be validated and normalized even when ColorAgent
cannot execute its transform. An irreparable malformed payload receives no
`icc-*` identity and is never published as ICC material. Its original evidence
remains inside the source bytenode when source bytes are retained.

All validated profiles must first satisfy common ICC structural requirements,
including valid profile-description (`desc`), copyright (`cprt`), and media
white-point (`wtpt`) tags. `unsupported-profile-model` means valid but not
executable by the current transform executor; it does not validate profile
stubs that merely have a plausible header and tag table.

For the current ICC.1 executor, an RGB or Gray monitor profile in XYZ PCS is
accepted for execution only when it carries the transform-relevant facts that
the runtime can actually use. RGB matrix/TRC candidates also require valid `rXYZ`,
`gXYZ`, `bXYZ`, `rTRC`, `gTRC`, and `bTRC` tags. Gray TRC candidates also
require a valid `kTRC` tag. A profile stub that lacks these facts is not a
supported transform merely because its header says `RGB ` or `GRAY`.

Invalid embedded ICC and absent embedded ICC are distinct states. A caller must
not turn invalid ICC evidence into “profile absent” and then silently apply a
format default.

## Repair Policy

Initial permitted repairs are structural and unambiguous:

- remove bytes beyond the uniquely established ICC payload extent;
- correct a stale declared profile extent when the unique tag extent proves it;
- rebuild deterministic tag-table layout, alignment, and required padding
  without changing tag payload meaning;
- zero reserved fields required to be zero;
- recompute a stale ICC v4 Profile ID;
- repair descriptive text encoding only when the intended text is unambiguous.

Repair must never:

- invent or alter primaries, white point, transfer curves, LUTs, or
  multi-process elements;
- change profile class, data colour space, PCS, rendering behaviour, or channel
  count;
- substitute sRGB or another named profile;
- discard a transform merely because the runtime cannot execute it;
- use a display name or filename as semantic authority.

Every repair is recorded as machine-readable diagnostics. Validation policy and
repair version participate in reproducibility.

## Identity

ICC profile identity is:

```text
icc-<base58b12>
```

The suffix is Base58 encoding of the first 12 bytes of the BLAKE3 digest of the
exact validated ICC payload, following
ADR 0010.

The hash input includes every normalized profile byte and nothing else. It excludes
source offsets, paths, carrier padding, parser summaries, profile names, and
container metadata.

The 96-bit width is the accepted durable product identity budget. Full digests
may be retained for diagnostics or external verification but do not replace the
canonical `icc-*` identity.

A normalized profile therefore has the identity of its normalized conformant bytes,
not of the malformed encountered payload.

## Profile Inspection

Inspection reports proved facts without forcing every profile into a separable
gamut-plus-transfer model. Facts include, where present and valid:

- ICC version, profile class, data colour-space signature, channel count, and
  PCS;
- profile description and copyright text as non-authoritative metadata;
- media white point and chromatic adaptation;
- matrix colorants and channel transfer curves;
- rendering-intent and transform-tag availability;
- whether RGB or Gray behaviour is separable;
- whether transform behaviour is LUT, multi-process, device-link, abstract, or
  otherwise profile-defined.

A validated LUT, device, device-link, abstract, CMYK, or otherwise nonseparable
profile remains valid ICC material even when it has no meaningful ColorAgent
`gamut@transfer` ColorSpace.

## Named Profiles And Recognition

Canonical colour-space tokens and their transfer semantics are defined by
RGB gamut and transfer tokens. Canonical standard names are
metadata, for example:

```text
sRGB IEC61966-2.1
Adobe RGB (1998)
Rec. ITU-R BT.2020-1
ROMM RGB: ISO 22028-2:2013
```

The default named-profile work has three separate inventories:

```text
current named profile
  a token whose gamut and transfer semantics are accepted by specification

distributed profile
  exact ICC bytes checked in under cpp/coloragent/profiles/ for a current token

recognized external profile
  validated caller/profile-directory bytes that resolve to a current token by
  exact registry identity or structural inspection, while retaining their own
  icc-*
```

A token enters the distributed manifest only with exact pinned bytes,
provenance, redistribution terms, and conformance fixtures. Recognition of an
encountered profile does not imply that ColorAgent distributes those exact bytes.
Transfer variants remain distinct tokens even when they share primaries and
white point.

### Current Named Profiles

The current named profiles whose exact ColorAgent payloads are already pinned by their
owning gamut specifications are:

| Token | Canonical standard name | Built-in payload authority |
| --- | --- | --- |
| `srgb` | sRGB IEC61966-2.1 | sRGB gamut |
| `srgb@linear` | Linear sRGB / IEC61966-2.1 primaries | sRGB linear ICC appendix |
| `adobe-rgb` | Adobe RGB (1998) | Adobe RGB profiles |
| `adobe-rgb@linear` | Linear Adobe RGB (1998) primaries | Adobe RGB profiles |
| `display-p3` | Display P3 | Display P3 profiles |
| `display-p3@linear` | Linear Display P3 | Display P3 profiles |
| `dci-p3` | SMPTE RP 431-2 / theatrical DCI-P3 | DCI-P3 profiles |
| `dci-p3@linear` | Linear theatrical DCI-P3 | DCI-P3 profiles |
| `rec2020@linear` | Linear Rec. ITU-R BT.2020-1 | Rec.2020 gamut |
| `romm@linear` | Linear ROMM RGB / ISO 22028-2:2013 primaries | ROMM gamut |

The current named profiles that ColorAgent can recognize from caller-supplied
or embedded ICC bytes, without requiring an exact distributed ColorAgent payload, also
include:

| Token | Canonical standard name | Recognition authority |
| --- | --- | --- |
| `aces-ap1@linear` | ACEScg / linear AP1 | ACES AP1 gamut |
| `romm` | ROMM RGB / ProPhoto RGB, ISO 22028-2:2013 | ROMM gamut |

Each current named profile is recognized either by exact identity against the
distributed manifest or by structural equivalence under its owning
specification. Structural recognition requires the accepted colorants, white
point/adaptation facts, and transfer curve for the token; filenames and profile
descriptions are never recognition authority. Recognition of `romm` does not
imply that ColorAgent distributes a canonical non-linear ROMM ICC payload.

For matrix RGB profiles, structural recognition compares native gamut
chromaticities. ICC `rXYZ`, `gXYZ`, `bXYZ`, and `wtpt` values are PCS D50 facts;
when a valid `chad` chromatic adaptation matrix is present, recognition applies
the inverse matrix to recover the source-white/native colorants and white before
comparing registered `xy` primaries. The mere presence or shape of `chad` is not
authority. A D65 profile whose D50-adapted colorants are paired with an identity
`chad` must not recognize as a D65 named gamut.

The reserved review set tracks common profile families that are important for
source evidence and UI, but which must not be returned as named recognition
until their owning gamut and transfer contracts are accepted:

| Candidate token | Common profile names | Current status |
| --- | --- | --- |
| `rec2020@bt2020` | Rec. ITU-R BT.2020-1, ITU-2020 | transfer token reserved in Rec.2020 gamut |
| `rec2020@pq` | Rec. ITU-R BT.2100 PQ, HDR10 | transfer token not started |
| `rec2020@hlg` | Rec. ITU-R BT.2100 HLG | transfer token not started |
| `eci-rgb` | eciRGB v2 | gamut and transfer token not started |
| `aces-ap0@linear` | ACES, ACES2065-1 | gamut not started in RGB gamut and transfer tokens |
| `scrgb` | scRGB, extended linear sRGB | encoding not started in RGB gamut and transfer tokens |
| `rgb-other` | Generic RGB, camera RGB, vendor RGB | evidence bucket only; not a distributed named profile |

For these review candidates, ICC inspection may report proved colorants,
transfer facts, descriptions, and exact `icc-*` identity. It must not collapse
them to an ColorAgent token or material-address encoding until the relevant gamut
contract is accepted.

Profile descriptions are not unique identities. Similar names such as
`Display P3`, `Generic RGB Profile`, `ROMM RGB`, and `ProPhoto RGB` may
refer to distinct payloads or semantics.

Recognition order is:

1. exact validated identity against the distributed profile manifest;
2. structural equivalence under the owning gamut and transfer specifications;
3. no named recognition.

Structural recognition must never rely on filename, `desc`, `mluc`,
copyright, vendor, tag order, padding, or ICC Profile ID alone.

Multiple ICC identities may recognize as the same colour-space token. Named
recognition does not erase exact identity.

### Remaining Gaps

The accepted contract still has these implementation and asset gaps:

- no external fixture/provenance lane for host profiles used as recognition
  evidence;
- no accepted token contract for common non-linear Rec.2020, ECI RGB, ACES AP0,
  ACES log/proxy encodings, scRGB, camera, printer, display, or
  application-private profiles.

## Distributed Profile Directory

The canonical implementation directory is:

```text
cpp/coloragent/profiles/
```

It is a directory in this monorepo, not a separate repository or service.
Checked-in ICC bytes are authoritative named realizations distributed with the
product.

The default distributed working set includes generated, distributed payloads for
every current named profile:

```text
srgb.icc
srgb@linear.icc
adobe-rgb.icc
adobe-rgb@linear.icc
display-p3.icc
display-p3@linear.icc
dci-p3.icc
dci-p3@linear.icc
rec2020@linear.icc
romm@linear.icc
```

ColorAgent must not distribute Capture One, camera, printer, monitor, application
bundle, user, cache, or other host-discovered profiles by default. Third-party
profiles may be used as recognition fixtures or provenance evidence only when
their source and terms are recorded; that does not make their exact binary the
canonical ColorAgent distributed payload.

A versioned manifest beside the payloads records at least:

```text
filename
canonical token
canonical standard name
icc identity
byte length
profile class
data colour space
PCS
expected gamut and transfer color space, when separable
origin and redistribution licence
```

Directory loading is explicit. A caller supplies one or more paths; the library
does not implicitly scan ColorSync, application bundles, user profile folders,
or the host filesystem.

At load time every entry is validated, its identity and declared facts are
verified, and duplicate tokens or conflicting identities are hard errors.
Application-installed or embedded profiles remain caller-supplied bytes and do
not become canonical merely because they are present on a machine.

The native library may also expose generated built-ins, but a checked-in
manifest entry and a generated payload for the same token must be byte-identical
or fail verification.

Deterministic ColorAgent profile serialization belongs to `cpp/coloragent`. Colour
conversion libraries and storage libraries may request these bytes, but must
not carry an independent generated-profile writer or direct profile hash path.

## Container Assumptions

ColorAgent does not decide what missing container colour evidence means.
JPEG/JFIF, PNG, WebP, QOI, TIFF, HEIF, and other defaulting or precedence rules
belong to Source ingress formats.

Callers pass an explicit evidence state:

```text
embedded ICC
container sRGB
format-policy sRGB
no source evidence
```

Assumptions must be labelled as assumptions. They never masquerade as an
embedded profile and never repair invalid ICC bytes.

Current transform compilation records the evidence state in the compiled
transform identity input. A container declaration, a format-policy assumption,
and absence of source evidence are not interchangeable, even where the current
numeric default path is the same.

## ColorDisk Integration

ColorDisk may publish validated profiles as:

```text
univ:icc-<base58b12>
```

The ICC material head may retain compact inspection facts. Those facts are not
identity or semantic authority. ColorDisk must not re-parse, repair, hash, or
recognize ICC payloads independently of the native ICC contract.

Source bytenodes retain the original container bytes. Repairing an extracted ICC
does not rewrite the source bytenode.

ColorDisk distinguishes a resolved ColourInterpretation from an IccProfile.
The interpretation describes what image or output samples mean and records the
evidence for that decision. The profile is exact identified ICC material. An
interpretation may be established by container signalling, format-defined
semantics, or an explicit product assumption without claiming that an ICC was
embedded.

ColorDisk may stream an admitted or generated ICC separately, embed it while
reconstructing or recoding an image stream, or do both when explicitly
requested. It must preserve the profile identity and origin reported by this
contract.

## PICTx And Generated Profiles

PICTx is authoritative authored colour state. A revision-effective ICC is a
compiled derivative and is validated and identified under this same ICC
contract. It does not replace the source ICC or the authored PICTx parameters.

The PICTx compiler owns transform composition, PCS choice, topology, precision,
sampling policy selection, and authored D50-to-D50 evaluation. ColorAgent owns
source profile decoding, sampled ICC construction, deterministic serialization,
validation, normalization, and identity of the resulting payload.

Writers must expose rendering intent and black-point compensation explicitly
where those concepts apply. They must not inherit ambient ColorSync, application,
or host defaults.

## Strongly Typed ColorSpace

ColorAgent owns the product-wide ColorSpace types defined by
ADR 0042.
ICC validation, canonical material production, named recognition and
operation-scoped transform support are separate operations.

A validation result identifies the canonical conformant ICC material and parsed
profile facts. It does not require its public ColorSpace value to own the
complete normalized bytes. When canonical ICC material must be published,
ColorAgent writes those bytes through a bounded output operation.

Source-carried ICC bytes remain evidence in the admitted source. An `icc-*`
identity names the canonical conformant ICC material produced by this contract;
it does not assert byte-for-byte identity with the encountered source segment.

Named recognition returns an optional validated named-profile identifier. No
named match is a normal result and does not invalidate the ICC. There is no
successful `unknown` recognition or ColorSpace. A valid profile without a
named equivalent remains an exact ICC ColorSpace.

Profile validity does not imply universal executability. Transform support is
reported for a concrete source, destination, operation and backend. A valid
profile unsupported by one operation remains valid ColorSpace and valid
canonical ICC material.

ColorAgent's ColorSpace vocabulary includes every colour model it can
characterize, including non-RGB models. Consumers must preserve these types and
must not narrow CMYK, Lab, XYZ or Gray ColorSpace to an RGB fallback.

Profile class, data colour space, PCS, channel model and count, canonical
identity, named metadata and transform support are separately typed facts. The
ICC vocabulary includes RGB, Gray, CMYK, CMY, XYZ, Lab, Luv, named colour and
supported multichannel forms. Profile metadata never substitutes for these
structural signatures.

Serialized ColorSpace variants use one required `type` field. Native APIs
use the corresponding enum or variant and never an open-ended string in its
place.

## Failure Invariants

The following failures are loud:

- malformed ICC cannot be repaired safely;
- a required profile class, channel model, PCS, or transform is unsupported;
- a named profile manifest entry fails identity or ColorSpace checks;
- a required colour interpretation cannot be established;
- an ICC transform cannot be built under the caller's explicit policy.

No path may silently substitute sRGB, Rec.2020, a system profile, a similarly
named profile, or a nominal colour space merely to continue processing.

## Confirmation

Future humans and agents should be able to answer:

- Does `icc-*` hash encountered malformed bytes? No; it hashes normalized
  conformant ICC bytes.
- Is `icc-*` still a 96-bit BLAKE3/Base58 identity? Yes.
- May a valid but unexecutable ICC be stored? Yes.
- Does ColorAgent choose missing-profile assumptions? No.
- May repair invent colour semantics or substitute sRGB? No.
- Are names identity? No.
- Is `cpp/coloragent/profiles` a separate repository? No; it is a distributed
  directory in this monorepo.
- Does ColorAgent depend on ColorDisk? No.
