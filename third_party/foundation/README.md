# Native support libraries

ColorAgent currently uses two small native support libraries for stable byte
identity and deterministic resource framing. They are included here to make
this repository buildable as an independent checkout.

Their headers are implementation dependencies of the native build, not part of
the ColorAgent public API. They can be replaced by separately versioned
packages once those interfaces are published independently.
