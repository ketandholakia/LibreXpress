# QR-5: TIFF Export Capability Matrix

**Branch:** `quality/core-print-remediation`  
**Implementation Commit:** `e6adf28`

| Colour Mode | Bit Depth | Compression | Classic / BigTIFF | Polarity | Status |
|---|---|---|---|---|---|
| `CompositeCmyk` | `Bits8` | `None`, `Lzw`, `LzwPredictor`, `Deflate`, `DeflatePredictor`, `PackBits` | Both | `Positive` | **Supported & qualified** |
| `CompositeCmyk` | `Bits1` | Any | — | Any | **Rejected** (`tiff.bitdepth`, `unsupported.one_bit`, UI reset to `Bits8`) |
| `CompositeRgb` | `Bits8` | `None`, `Lzw`, `LzwPredictor`, `Deflate`, `DeflatePredictor`, `PackBits` | Both | `Positive` | **Supported & qualified** |
| `CompositeRgb` | `Bits1` | Any | — | Any | **Rejected** (`tiff.bitdepth`, `unsupported.one_bit`, UI reset to `Bits8`) |
| `Gray` | `Bits8` | `None`, `Lzw`, `LzwPredictor`, `Deflate`, `DeflatePredictor`, `PackBits` | Both | `Positive` | **Supported & qualified** |
| `Gray` | `Bits1` | `CcittG4`, `None`, `Lzw`, `PackBits` | Both | `Positive` | **Supported & qualified (QR-5 M1)** |
| `Gray` | `Bits1` | `LzwPredictor`, `DeflatePredictor` | — | Any | **Rejected** (`tiff.predictor_bitdepth`) |
| `Gray` / Composite | Any | Any | — | `Negative` | **Rejected** (`unsupported.negative_composite`, UI hidden) |
| `Plates` | `Bits8` | `None`, `Lzw`, `LzwPredictor`, `Deflate`, `DeflatePredictor`, `PackBits` | Both | `Positive`, `Negative` | **Supported & qualified** |
| `Plates` | `Bits1` | `CcittG4`, `None`, `Lzw`, `PackBits` | Both | `Positive`, `Negative` | **Supported & qualified (QR-5 H12 & M2)** |
| Any | `Bits8` | `CcittG4` | — | Any | **Rejected** (`tiff.compression_bitdepth`, `unsupported.ccitt`) |
