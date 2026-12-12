# Object editing feasibility investigation (development only)

This directory is isolated from the application, scanner, colour replacement,
fix-ups, ICC pipeline, and TIFF export. Do not link these experiments into
production or present them as supported editing capabilities.

## M1 gate

The Phase 7 `ImageIdentityAdapter` supplies **image** paint attribution, not
path/text operator locators. Its `formPath` is a sequence of Form XObject xrefs,
not invocation ordinals: two invocations of the same Form on one page have the
same path. It also explicitly handles one operator generating zero or several
device callbacks; Type 3 runs on another processor. Consequently the existing
scanner `PageObject::id` alone is not safe for PDF editing.

The read-only M1 probe must collect page xref, stream identity, source operator
ordinal, Form invocation ordinal at each nesting level, paint channel and
corresponding scanner callback ids **during the same page run**. The page
contents may be an array of streams; a single flattened MuPDF processor event
ordinal is not a source-stream byte offset. Require a second verified source
location mapping before claiming a stream-specific locator.

Until such a prototype establishes unambiguous one-to-one / one-to-many
callback mapping and stale-document rejection across all supported path and
text cases, **M1 is not passed**; dependent targeted-edit spikes must stop for
those classes. Do not identify a paint by bounding box or colour.
