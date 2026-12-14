# Flippr

Flippr is a cross-platform command-line image conversion tool.

## Build

```sh
cmake -S . -B build
cmake --build build
```

The executable is created at `build/flippr` (or `build/Debug/flippr.exe` on
Windows).

## Current status

The current conversion core supports PNG, JPEG, BMP, TGA, and HDR output.
Input support also includes formats provided by `stb_image`. Metadata and
animation are not preserved yet.

See [format support](docs/formats.md) for the complete matrix.

## Usage

```sh
flippr input.png output.jpg
flippr inspect input.png
flippr plan input.png output.jpg
flippr history output.jpg
flippr undo output.jpg
```

Run `flippr` without arguments for usage information.
