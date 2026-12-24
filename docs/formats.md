# Format support

## Output

| Format | Support | Notes |
|---|---|---|
| PNG | Yes | Alpha is preserved |
| JPEG/JPG | Yes | Lossy; alpha is discarded |
| BMP | Yes | Basic bitmap output |
| TGA | Yes | Basic TGA output |
| TIFF/TIF | With libtiff | 8-bit, LZW compressed; alpha is preserved |
| HDR | Yes | 32-bit floating-point conversion |

## Input

PNG, JPEG, BMP, TGA, HDR, GIF, PSD, PIC, and binary PNM files can be read
through the bundled image decoder.

GIF animation, PSD extra channels, image metadata, and color profiles are not
preserved.

WebP is a planned backend addition and is not currently supported.

### TIFF

TIFF is read and written with libtiff. Builds with `-DFLIPPR_TIFF=OFF` reject
it and leave it out of `flippr --list-formats`.

Flippr reads single-page RGB and grayscale files with 8-bit samples, with or
without alpha. These files are rejected with an error:

- files with more than one page, even if only the first one is needed
- 1-bit, 16-bit, floating-point, and other sample types
- palette, CMYK, YCbCr, and white-is-zero images
- tiled, rotated, or mirrored images
- separate color planes and extra channels other than alpha

The downloaded libtiff reads uncompressed, LZW, and PackBits files. An installed
libtiff can add others, such as Deflate.
