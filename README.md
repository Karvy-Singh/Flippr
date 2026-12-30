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

### History

Flippr records every successful conversion and resize next to the output, in
`<output>.flippr-history`. `flippr history output.jpg` lists the latest
operation first:

```text
Latest: resize
  Time:     2026-12-29 18:05:40 UTC
  Input:    logo.png
  Output:   output.jpg
  Settings: width 100, height 75, quality 90
  Version:  0.1.0

Previous: convert
  ...
```

The file is JSON, with the oldest entry first:

```json
{
  "schema_version": 1,
  "entries": [
    {
      "operation": "resize",
      "time": "2026-12-29T18:05:40Z",
      "input": "logo.png",
      "output": "output.jpg",
      "parameters": { "width": 100, "height": 75, "quality": 90 },
      "flippr_version": "0.1.0"
    }
  ]
}
```

`parameters` lists only the settings that affect the output, so a PNG has no
`quality`.

Text history from earlier versions is kept. The next operation on the same
output moves each line into `entries` as `operation`, `local_time` and
`details`. Earlier versions can't use the new file.

If the history can't be saved, Flippr prints a warning and keeps the converted
image. It doesn't overwrite a history file it can't read; delete the file to
start a new history.

Commands that run at the same time take turns updating the history, so each one
is recorded.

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
