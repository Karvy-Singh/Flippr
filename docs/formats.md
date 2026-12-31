# Format support

## Output

| Format | Support | Notes |
|---|---|---|
| PNG | Yes | Alpha is preserved |
| JPEG/JPG | Yes | Lossy; alpha is discarded |
| BMP | Yes | Alpha is preserved for colour images and discarded for grayscale |
| TGA | Yes | Alpha is preserved |
| HDR | Yes | 32-bit floating-point conversion; alpha is discarded |
| WebP | Yes | Lossy RGB with lossless alpha, quality 1–100 (default 90) |
| TIFF/TIF | With libtiff | Single page, uncompressed 8-bit RGB or RGBA with straight alpha |

## Input

PNG, JPEG, BMP, TGA, HDR, GIF, PSD, PIC, and binary PNM files can be read
through the bundled image decoder.

Static WebP images (lossy or lossless) are decoded as RGB or RGBA by
libwebp. Animated WebP files are rejected.

GIF animation, PSD extra channels, image metadata, and color profiles are not
preserved.

### TIFF

Both `.tif` and `.tiff` require libtiff. Input must be a single page of
unsigned 8-bit RGB or RGBA pixels, stored in interleaved strips with the
origin at the top left. RGBA files must mark the alpha channel as
unassociated (straight). Input compression support depends on the codecs
built into libtiff.

Flippr rejects multi-page TIFFs, other bit depths, grayscale, premultiplied
alpha, tiled images and separate colour planes. Split or convert these
files before loading them. See the [build options](../README.md#build)
to disable TIFF support.
