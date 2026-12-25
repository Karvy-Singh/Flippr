# Format support

## Output

| Format | Support | Notes |
|---|---|---|
| PNG | Yes | Alpha is preserved |
| JPEG/JPG | Yes | Lossy; alpha is discarded |
| BMP | Yes | Basic bitmap output |
| TGA | Yes | Basic TGA output |
| HDR | Yes | 32-bit floating-point conversion |
| WebP | Yes | Lossy RGB with lossless alpha, quality 1–100 (default 90) |

## Input

PNG, JPEG, BMP, TGA, HDR, GIF, PSD, PIC, and binary PNM files can be read
through the bundled image decoder.

Static WebP images (lossy or lossless) are decoded as RGB or RGBA by
libwebp. Animated WebP files are rejected.

GIF animation, PSD extra channels, image metadata, and color profiles are not
preserved.

TIFF is not currently supported.
