# Flippr

Flippr is a cross-platform command-line image conversion tool.

## Build

```sh
cmake -S . -B build
cmake --build build
```

The executable is created at `build/flippr` (or `build/Debug/flippr.exe` on
Windows).

CMake downloads libtiff 4.7.2 by default. To use an unpacked copy, add
`-DFETCHCONTENT_SOURCE_DIR_LIBTIFF=/path/to/tiff-4.7.2` to the configure
command. If the download fails, you can build without TIFF by adding
`-DFLIPPR_ENABLE_TIFF=OFF`. This also removes both TIFF extensions from
`--list-formats`.

## Current status

The current conversion core supports PNG, JPEG, BMP, TGA, HDR, WebP, and TIFF output.
Input support also includes formats provided by `stb_image`. Metadata and
animation are not preserved yet.

See [format support](docs/formats.md) for the complete matrix.

## Usage

```sh
flippr input.png output.jpg
flippr convert logo.png logo.webp --quality 80
flippr logo.webp preview.png
flippr logo.png logo.tif
flippr plan logo.tif preview.png
flippr inspect input.png
flippr plan input.png output.jpg
flippr history output.jpg
flippr undo output.jpg
```

Run `flippr` without arguments for usage information.

Flippr writes each image to a temporary file next to the output and moves it
into place once it is complete, so a failed conversion leaves an existing
output unchanged. If Flippr is stopped midway, a `.flippr-*.tmp` file may be
left behind and can be deleted.

Flippr reads static lossy and lossless WebP images. WebP output preserves
transparency and uses lossy compression even at quality 100. The default
quality is 90 and the accepted range is 1–100.

Flippr reads and writes single-page, 8-bit RGB and RGBA TIFF images
(`.tif` and `.tiff`). It rejects multi-page and higher bit-depth TIFFs
instead of silently dropping pages or reducing precision.

### HDR to 8-bit

Use the same options with `plan` to preview the settings and with `convert`
or its shorthand to write a PNG, JPEG, BMP, TGA, WebP, or TIFF:

```sh
flippr plan sunset.hdr sunset.png --exposure -1 --tone-map reinhard
flippr sunset.hdr sunset.png --exposure -1 --tone-map reinhard
```

1. `--exposure` accepts decimal values from -128 to 128 EV (default 0).
   Each extra stop doubles the RGB values, so -1 EV halves them.
2. `--tone-map clamp` (default) clips each channel to [0, 1], preserving
   the previous output. Use `--tone-map reinhard` to compress highlights
   instead. It maps each nonnegative channel `x` to `x / (1 + x)`.

Flippr rounds the result to the nearest 8-bit value. For example, at 0 EV,
brightness levels 1, 2 and 4 all become 255 with clamp, or 128, 170 and
204 with Reinhard. HDR options are rejected for other conversions.
