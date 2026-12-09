# Documentation

## Using the library

| Document | Contents |
| --- | --- |
| [guide/overview.md](guide/overview.md) | Choosing a feature system, segmenting IPA, reading distances with coverage, vectors, abstract segments, and a cross-language table |
| [guide/installation.md](guide/installation.md) | Building, installing and linking the C library; data profiles |
| [guide/c-api.md](guide/c-api.md) | The C interface: ownership, lifetimes, concurrency, status codes, every public declaration |
| [../python/README.md](../python/README.md) | The Python package and the `merkmal` command line |
| [../r/README.md](../r/README.md) | The R package |
| [guide/webassembly.md](guide/webassembly.md) | The browser interface ([merkmal.tresoldi.org](https://merkmal.tresoldi.org)) and embedding WebAssembly |
| [guide/feature-queries.md](guide/feature-queries.md) | Finding the segments that match a set of feature values, and the values a set of segments share |
| [guide/custom-models.md](guide/custom-models.md) | Designing, validating and registering custom categorical and valued models |
| [guide/runtime-model-format.md](guide/runtime-model-format.md) | Formal specification of the runtime model text format |

## Method

| Document | Contents |
| --- | --- |
| [method/geometry.md](method/geometry.md) | The feature geometry and how distances are computed from it |
| [method/evaluation.md](method/evaluation.md) | Comparison with external references: alignment, coverage, robustness |
| [method/semantic-fingerprint.md](method/semantic-fingerprint.md) | Identifying the data and policies behind a result |
| [method/abstract-segments.md](method/abstract-segments.md) | Feature bundles with unspecified values |

## Development

| Document | Contents |
| --- | --- |
| [development/style.md](development/style.md) | Conventions of the C sources, and the checks CI runs |
| [development/release-policy.md](development/release-policy.md) | Versioning, data releases and validation before a release |
| [development/adr/](development/adr/) | Records of design decisions |

Contributors start with [../CONTRIBUTING.md](../CONTRIBUTING.md).
