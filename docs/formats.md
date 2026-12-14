# Format support

## Output

| Format | Support | Notes |
|---|---|---|
| PNG | Yes | Alpha is preserved |
| JPEG/JPG | Yes | Lossy; alpha is discarded |
| BMP | Yes | Basic bitmap output |
| TGA | Yes | Basic TGA output |
| HDR | Yes | 32-bit floating-point conversion |

## Input

PNG, JPEG, BMP, TGA, HDR, GIF, PSD, PIC, and binary PNM files can be read
through the bundled image decoder.

GIF animation, PSD extra channels, image metadata, and color profiles are not
preserved.

WebP and TIFF are planned backend additions and are not currently supported.
