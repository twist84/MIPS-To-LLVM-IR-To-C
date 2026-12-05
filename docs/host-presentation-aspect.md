# Host presentation aspect ratio

The standalone and embedded WebGPU windows use the same display-aspect
calculation as the final blit and display screenshot. The supported modes
are `4:3`, `16:9`, `21:9`, `32:9`, `native` and `1:1`.

The launcher writes the existing `EE_WEBGPU_ASPECT_FILE` session file.
Invalid or temporarily unavailable values preserve the previous valid mode.
Native uses the active GS scanout dimensions, with 4:3 as the initial
fallback before the guest configures a display.

Standalone windows use a nominal initial client height of 720, limited
by the monitor work area. Manual window resizing preserves the chosen
aspect; fullscreen uses the fitted presentation viewport. The embedded
child HWND is centred within its existing launcher parent.

The existing `--gs-webgpu-snapshot=FILE` writes the original raw PPM
unchanged and additionally writes a sibling with `-display` appended
to its filename stem. For example, `gs-webgpu.ppm` remains the raw
validation artifact and `gs-webgpu-display.ppm` is the aspect-corrected
host diagnostic. The display image retains the raw height and uses
deterministic nearest-neighbour horizontal resampling; it does not
include host overlays or temporal deinterlacing. Raw framebuffer hashes
must continue to use the original PPM, not the display image.

No guest IR, GS rasterization, patch execution or timing policy is changed.
Validate all six modes, live changes, standalone resizing, embedded
launcher resizing and fullscreen transitions on Windows; compare raw
framebuffer and replay identities against a matched post-patch baseline.
