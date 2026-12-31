# Format support

## Output

| Format | Support | Notes |
|---|---|---|
| PNG | Yes | Alpha is preserved |
| JPEG/JPG | Yes | Lossy; alpha is discarded; up to 65535 pixels per side |
| BMP | Yes | Alpha is preserved for colour images and discarded for grayscale |
| TGA | Yes | Alpha is preserved; up to 65535 pixels per side |
| HDR | Yes | 32-bit floating-point conversion; alpha is discarded; 8-bit values are rounded by up to 2 of 255 |
| WebP | Yes | Lossy RGB with lossless alpha, quality 1–100 (default 90); up to 16383 pixels per side |
| TIFF/TIF | With libtiff | Single page, uncompressed 8-bit RGB or RGBA with straight alpha |

## Input

PNG, JPEG, BMP, TGA, HDR, GIF, PSD, PIC, and binary PNM files can be read
through the bundled image decoder.

Static WebP images (lossy or lossless) are decoded as RGB or RGBA by
libwebp. Animated WebP files are rejected.

GIF animation, PSD extra channels, image metadata, color profiles, and the color
data of PNG files (gAMA, cHRM, sRGB and cICP) are not preserved. 16-bit PNG, PSD
and PNM files are read as 8-bit, and CMYK JPEGs are converted to RGB without
their profile. [`flippr plan`](../README.md#plan) shows what an image would lose.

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
