# ColorAgent ICC Comparison Fixtures

This directory records reproducible ICC comparison cases for ColorAgent.

The fixture target is byte-level color behavior, not UI state. Each case should
eventually include:

- source-profile ICC bytes or a reference to a built-in ColorAgent profile;
- processor/profile artifact bytes, when the case is about a generated profile;
- source-domain RGB sample points;
- expected D50 PCS values and accepted error thresholds;
- display-domain preview samples when the failure only appears after display
  conversion.

Cases may start as metadata-only regression notes when source payloads cannot be
distributed. Metadata-only cases are not executable tests until their payload
references are populated.
