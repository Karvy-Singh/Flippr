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
flippr resize photo.png photo-small.png --width 800 --filter bilinear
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

### Resize

Give `--width`, `--height` or both. With only one, the other follows the
image's proportions. `--filter` chooses how the new pixels are made:

- `nearest` (default) copies the closest source pixel. It keeps hard edges,
  which suits pixel art.
- `bilinear` blends the four closest source pixels, which gives photos
  smoother edges. Transparent pixels don't tint the visible ones next to them.

Both work on 8-bit and HDR images.

### History

Flippr records every successful conversion and resize next to the output, in
`<output>.flippr-history`. `flippr history output.jpg` lists the latest
operation first:

```text
Latest: resize
  Time:     2026-12-29 18:05:40 UTC
  Input:    logo.png
  Output:   output.jpg
  Settings: width 100, height 75, quality 90, filter nearest
  Version:  0.1.0

Previous: convert
  ...
```

The file is JSON, with the oldest entry first. This example omits the undo
fields described below:

```json
{
  "schema_version": 1,
  "entries": [
    {
      "operation": "resize",
      "time": "2026-12-29T18:05:40Z",
      "input": "logo.png",
      "output": "output.jpg",
      "parameters": {
        "width": 100,
        "height": 75,
        "quality": 90,
        "filter": "nearest"
      },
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

If the history can't be saved, Flippr warns and keeps the converted image.
An unreadable journal is left alone. A `<output>.flippr-gap` directory marks
an unrecorded write. The next recorded change starts a new undo chain.

### Undo

Run `flippr undo <output> [--force]` once per step. Each output has its own
history. For example, starting with no `preview.jpg`:

```sh
flippr convert photo.png preview.jpg
flippr resize preview.jpg preview.jpg --width 800 --force
flippr undo preview.jpg    # restore the full-size JPEG
flippr undo preview.jpg    # remove the JPEG created by the first command
```

- Flippr removes a file only when the journal says Flippr created it and
  its SHA-256 still matches. A missing backup never means "delete".
- Each overwrite keeps the previous bytes in `<output>.flippr-backup-<id>`.
  Flippr removes that backup only after a successful undo and journal update.
  There is no fixed limit. A gap or an edit between steps can leave older
  backups on disk even when Flippr can no longer undo those steps.
- If you edited the output, `--force` lets a verified backup replace your
  edits. It cannot delete an edited file, use a missing or changed backup,
  or skip a gap in history. Older entries without hashes remain viewable.
- For writes through a symbolic link, use the real destination
  for undo. Moving the output and journal to a new path disables old steps.

New entries include the resolved output path (`target`), `input_hash`,
`output_hash` and `created_output`. Overwrites also have a `backup_id` and
`previous_output_hash`. Undo records the one-based entry number in `undo_of`
and the hashes before and after undo. Deletion leaves a null output hash.

Commands in the same folder take turns reading and updating history.
Flippr also uses a `<output>.flippr-lock` directory while saving or undoing.
If another command is already writing that output, retry once it finishes.

An interrupted command can leave this lock behind. If no command is running,
preserve the image, journal and backups before recovery. A `pending_undo` in
the journal records both possible states. Compare the file with those hashes
before deciding which version to keep. If unsure, move the journal and lock
aside together and start a fresh history. Never reuse an uncertain history.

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

### Plan

`flippr plan` reads the input and reports what a conversion would change,
without writing the output. It fails if the output format can't store the
image, for example if it's too wide for WebP.

```text
$ flippr plan logo.png logo.jpg
Conversion analysis
logo.png -> logo.jpg
Resolution: preserved (512x512, 1:1)
Encoding: lossy, quality 90
Transparency: will be lost
Precision: 8 bits per channel
HDR: not present
Color: RGB, preserved
Color profile: none found
Metadata: 72 DPI will be dropped
Opens in: browsers and almost every image program
Warning: .jpg output drops the transparency
Alternative: .png keeps it (lossless)
Alternative: .webp keeps it (lossy)
Alternative: .tif keeps it (lossless, uncompressed)
```

Each warning is followed by ways around it, if there are any. Flippr only
suggests formats that your build supports and that can store the image.
`Encoding` is only about the output format. Losses before that have their own
lines, for example when a 16-bit PNG is read as 8-bit.

The report also covers palettes, CMYK, color profiles, HDR pixels that would
clip, animation frames, PSD layers, the EXIF rotation tag, GPS, IPTC and XMP.
Profiles and metadata are only checked in PNG, JPEG, GIF, WebP, PSD, BMP and
TIFF files.

Besides `--quality` and the HDR options, `plan` has these:

- `--width`, `--height` and `--filter` plan a `flippr resize` instead. The
  report warns if the image would be stretched or enlarged.
- `--for web`, `--for edit` or `--for archive` adds advice for that purpose.
- `--trial` encodes the image in a temporary folder, also in other formats and
  qualities, and compares the results:

```text
$ flippr plan screenshot.png screenshot.jpg --for web --trial
...
For the web: use .png, because .jpg blurs the edges of text and logos
Trial encodes (average / largest error, of 255):
  input: 30143 bytes
  .jpg, quality 90: 46086 bytes, all pixels 0.5 / 20, text and edges 2.0 / 20, gradients 0.5 / 5
  .jpg, quality 50: 25222 bytes, all pixels 1.9 / 69, text and edges 7.8 / 69, gradients 1.2 / 5
  .webp, quality 90: 22602 bytes, all pixels 0.3 / 18, text and edges 0.9 / 18, gradients 0.5 / 2
  .png: 34437 bytes, exact
```

The errors are listed for 8x8 blocks with sharp edges and with soft gradients
too, because that's where artifacts show first.
