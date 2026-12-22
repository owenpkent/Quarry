# Building ONNX Runtime ourselves

Investigated and trial-built on 2026-12-12. The trial is described first; the rest is the
investigation it came from. Anything marked *unconfirmed* was not found in a source or was
inferred. Quarry itself still builds against the 1.14.1 archive: nothing in the build scripts has
changed.

## Trial build: it works

ONNX Runtime 1.32.0 (tag `v1.32.0`, commit `fab30a4`) was built from Microsoft's source with
MSVC 19.44, outside this repo, and Quarry's unit tests passed with it staged and no source
changes. Which model ran alongside it was not recorded, so the 1.32.0 column below is
unconfirmed until step 2 of "The work" is rerun with both files checked.

| | 1.14.1 prebuilt | 1.32.0 trial |
| --- | --- | --- |
| `onnxruntime.lib` | 2.9 GB, `/GL` objects | 435 MB, no `/GL` |
| `py run.py --tests` | passes | passes |
| Features test, errors over 578,688 values | 0 | 0 |
| Features test, largest error (limit 0.001) | 0.000828624 | 0.000828624 |
| Features time in the perf test, one run each | 0.035 s | 0.032 s |

- **Flags:** the 1.14.1 set, unchanged, plus `onnxruntime_BUILD_UNIT_TESTS=OFF`. ONNX Runtime's
  own unit tests do not compile with `--disable_exceptions` at this tag
  (`test/platform/env_test.cc` uses `gsl::narrow`); every runtime library does.
- **Time:** about 14 minutes for the first pass at 16 of 32 logical cores and below-normal
  priority, dependency downloads and the failing test target included. The trial folder is 4.4 GB.
- **Model:** regenerated from `Lib/ModelData/features_model.onnx` with `onnxruntime==1.32.0`
  and `onnx==1.23.2`. 24 operators, 176,488 bytes.
- **Merge:** 100 libraries into one with `lib.exe`: ONNX Runtime's ten, ONNX, protobuf-lite and
  its utf8_range, RE2, FlatBuffers, cpuinfo and Abseil. No test, protoc or full-protobuf libraries.
- **Dependencies** are fetched at configure time from the URLs in ONNX Runtime's
  `cmake/deps.txt`, each pinned there by SHA-1.

The trial became a repo the same day: `owenpkent/libonnxruntime-okstudio`, public, MIT. Its
`build.py` does every step from an empty folder, with the ONNX Runtime commit and the Python
wheels pinned by hash. A from-scratch run of it took 13 minutes and gave a 427 MB library in an
83 MB archive (`onnxruntime-v1.32.0-okstudio.1-windows-x86_64.tar.gz`); Quarry's unit tests pass
against that output as well, with the same largest error.

Not done yet: the standalone and the VST3 running on it, the bench in `docs/BENCH.md`, a build
with LTO back on, and publishing the archive as a release.

## Why it is worth doing

- **Nobody can reproduce the library we ship.** `onnxruntime.lib` is a binary from one person's
  GitHub release (`tiborvass/libonnxruntime-neuralnote v1.14.1-neuralnote.1`, March 2023), linked
  into every Quarry build. The SHA-256 pin proves it is the same file each time, not what is in it.
- **It is the only Windows source.** A cache or a mirror keeps the file; it does not let us change it.
- **It pins the compiler.** The library carries `/GL` objects from MSVC 19.35, which is why every
  build here configures with `-DLTO=OFF`.
- **It is ONNX Runtime 1.14.1.** The current release is 1.32.0 (2026-11-13).

Security is the weakest of these reasons, not the strongest. See "Exposure" below.

## What Quarry uses it for

One CPU `Ort::Session`, created from the model embedded in the binary
(`Lib/Model/Features.cpp:16`, `BinaryData::features_model_ort`). It computes the harmonic
constant-Q transform and nothing else. No file a user supplies reaches the runtime. That is the
only `Ort::Session` in `Lib`, `Quarry` and `Tests`.

## How the current library was made

From `build-win.bat` and `convert-model-to-ort.bat` in the upstream repo:

- ONNX Runtime at commit `c57cf37` (the 1.14.1 version bump), built `MinSizeRel` with
  `--minimal_build --disable_ml_ops --disable_exceptions --disable_rtti --include_ops_by_config
  <config> --enable_reduced_operator_type_support --enable_msvc_static_runtime --skip_tests`.
- About 25 component `.lib` files merged into one with `lib.exe`, including test support
  libraries (`onnxruntime_test_utils`, `onnx_test_runner_common`, `onnx_test_data_proto`) that
  Quarry does not need. Part of the 2.9 GB is plausibly those and the `/GL` objects (*unconfirmed*).
- The model is converted with `python -m onnxruntime.tools.convert_onnx_models_to_ort model.onnx
  --enable_type_reduction`, using `onnxruntime==1.14.1` and `onnx==1.13.1`. That step also writes
  the operator config the build consumes.
- No `--enable_lto` is passed, so where the `/GL` comes from is *unconfirmed*.

## What 1.32.0 needs, and what this machine has

| Requirement | Needed | Here |
| --- | --- | --- |
| CMake | 3.28 or newer | 3.31.6 (VS 2022 Build Tools) |
| Python | 3.10 or newer, 64-bit | 3.13.5 |
| Compiler | Visual Studio 2022 | MSVC 19.44 |

- Every flag above still exists in 1.32.0 (`tools/ci_build/build_args.py`), and the documented
  minimal build is the same flag set.
- **Model format.** 1.14.1 writes ORT format v5; 1.32.0 reads v5 and v6. The existing `.ort`
  should load (*unconfirmed*, read from source, not tested). Regenerate it anyway from
  `Lib/ModelData/features_model.onnx` with the 1.32.0 converter, because the operator config has
  to come from the same version as the build.
- **No single static library is produced.** There is still no official merge step, so the
  `lib.exe` merge stays, minus the test libraries.
- **Build time and disk use:** no source states them. Measured in the trial above.

## The work

1. **Trial build, outside the repo. Done.** Clone `microsoft/onnxruntime` at the `v1.32.0` tag, convert
   the model, build at half the cores, merge the libraries. Pass or fail, this settles most of the
   unknowns below.
2. **Link Quarry against it. Done for the unit tests, with no source changes.** `Features.cpp`
   uses a small, old part of the C++ API (`Env`, `SessionOptions`, `Session` from memory,
   `MemoryInfo`, `Value::CreateTensor`, `Run`), and none of it needed a change.
   To repeat the test, use a disposable checkout and stage the library **and** the model there:
   - make a fresh clone of Quarry for the trial alone (never the main checkout, and never one
     that releases are built from), with its own build directory; delete it when done;
   - copy the trial `include/` and `lib/` into its `ThirdParty/onnxruntime/`;
   - copy the trial `model.with_runtime_opt.ort` to `Lib/ModelData/features_model.ort`;
   - run `py run.py --tests`;
   - then compare both staged files with the builder's output (`certutil -hashfile <file> SHA256`
     on each side).

   Both copies matter, and so does the last check. `run.py` calls `ensure_onnxruntime` before
   every build. If the model is missing it extracts the pinned 1.14.1 archive over the trial
   library; if a 1.14.1 model is already there it passes the presence check and runs paired with
   the trial library. The tests pass either way, so a pass alone does not say which pair ran.
   The 2026-12-12 runs did not record that comparison: until the steps above are rerun, read
   the 1.32.0 column in the table at the top as unconfirmed.

   Why a separate checkout: both staged paths are git-ignored, so the trial leaves `git status`
   clean, and the same presence check then accepts the trial pair on every later build, release
   builds included (`tools/release/release.py`, run from the main checkout per `PACKAGING.md`).
   The release's dependency manifest would still report the pinned 1.14.1 archive and its
   hash, so it would ship one runtime and credit another. A throwaway clone avoids that without
   a restore step that a failed run could skip.
3. **Prove it. Unit tests done; the rest is open.** `py run.py --tests` (the features test compares the transform against the Python
   reference in `Tests`), then the bench in `docs/BENCH.md`, then the standalone and the VST3.
4. **Make it a script. Done, in `owenpkent/libonnxruntime-okstudio`.** One checked-in script that pins the ONNX Runtime commit and the Python
   packages by hash and packs the archive in the layout the current one has (`include/`,
   `lib/onnxruntime.lib`, `model.with_runtime_opt.ort`).
5. **Publish and repoint.** Host the archive in a release Owen controls, then change the version,
   URL and SHA-256 in `run.py`, `build.bat`, `build.sh` and the kit's
   `cmake/OKStudioBasicPitch.cmake`. `tools/release/release.py` and Windows CI read theirs from
   `run.py`. The Linux compile job in `.github/workflows/ci.yml` does not: it hardcodes the macOS
   `.2` archive, URL and digest for headers and the model, and would keep compiling against
   1.14.1. Either repoint it too or note there that it stays on 1.14.1 headers on purpose.
   `NOTICE` lists what is inside the 1.14.1 library and has to be redone for the new one: the
   versions all move, and cpuinfo and utf8_range are new.
6. **Revisit LTO.** A library built without `/GL` links with any MSVC, so `-DLTO=OFF` can go.

Steps 1 and 2 took under an hour on 2026-12-12. The rest is an estimate, not a measurement:
about a day.

## Unknowns

- Whether transcription scores move on the bench. The unit tests say the transform does not.
- Whether Quarry links with LTO on once the library has no `/GL` objects.
- macOS. `build.sh` takes a different upstream archive there (`.2`). Quarry ships on Windows only,
  so it is out of scope here.

## Exposure

- No GitHub security advisory is published for ONNX Runtime itself since 1.14.1. That is not
  proof there are no CVEs.
- The bundled `onnx` dependency has several (for example CVE-2024-27318, CVE-2024-27319,
  CVE-2024-7776, and a 2026 group fixed in onnx 1.22.0). Nearly all are in the Python package or
  need an attacker's model or external data file.
- A minimal build loads ORT format only, and Quarry loads one model it ships. The remaining parser
  an attacker could reach is the ORT format loader, and only by replacing the model inside the
  binary.
