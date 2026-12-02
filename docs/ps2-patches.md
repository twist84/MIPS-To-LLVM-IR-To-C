# PS2 patch support — P1/P2

The initial fixture is the maintainer-supplied DE2DF62D PNACH, stored byte-for-byte under tests_r5900/fixtures/patches. It is not automatically installed or enabled. Only this revision is an initial regression target.

P1 is read-only. It discovers CRC-named PNACH files from runtime/patches, lists named groups and metadata and decodes selected EE extended type-2 writes. The timing field (0, 1 or 2) is retained, not executed. Unsupported directives, CPU targets, extended codes, unaligned/out-of-range writes and conflicting selected writes are refused. The original ELF and generated cache are never modified.

Windows CMD, from the repository root:

```bat
if not exist runtime\patches mkdir runtime\patches
copy /-Y tests_r5900\fixtures\patches\DE2DF62D.pnach runtime\patches\DE2DF62D.pnach
py -3.12 tools_r5900\inspect_ps2_patches.py PS2_GAME\SLUS_214.42
py -3.12 tools_r5900\inspect_ps2_patches.py PS2_GAME\SLUS_214.42 --group "Widescreen 16:9 (3D only)"
py -3.12 -W error tests_r5900\tools\test_ps2_patches.py
```

Without an explicit group selection no writes are selected. The JSON inspection includes the original ELF CRC and SHA-256, the patch SHA-256, group metadata, and decoded write addresses, values, source lines and timing. The applied flag is always false.

P2 implements static ELF-backed inspection and explicit offline projection. P3 will address patch-aware cache identity and discovery, P4/P5 injected routines and control flow, P6 continuous application and P7 presentation selection. The normal launcher remains unchanged until these mechanisms can safely handle compiled instructions. PNACH source comments are preserved but encoded words are authoritative.

## P2: offline projection

Inspect mappings without writing anything:

```bat
py -3.12 tools_r5900\project_ps2_patches.py PS2_GAME\SLUS_214.42 --group "Widescreen 16:9 (3D only)"
```

Create an isolated offline copy in a fresh directory:

```bat
py -3.12 tools_r5900\project_ps2_patches.py PS2_GAME\SLUS_214.42 --group "Widescreen 16:9 (3D only)" --static-projection --out runtime\SLUS_214.42_DE2DF62D\experiments\patch-p2-widescreen
```

Each row identifies file-backed mapping status, original and replacement words, ELF file offset, executable flag and original timing. Non-file-backed, unmapped, ambiguous and aliased writes or ELF-header modifications are refused. The output includes patched.elf and projection.json; it is not a launchable production cache. No original files are replaced. Do not upload or commit patched.elf (retail content). Return projection.json only.

The explicit static projection changes initial bytes, not continuous VSync scheduling. It is an inspection artifact, not an assertion of PNACH runtime equivalence. Do not boot the projected ELF or put it in the normal generated cache until P3 validates integration and P6 addresses timing.
