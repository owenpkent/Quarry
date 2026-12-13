# Building ONNX Runtime ourselves

Investigation only, 2026-12-12. Nothing here has been built or tested. Anything marked
*unconfirmed* was not found in a source or was inferred.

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
- **Build time and disk use:** no source states them. The first trial build answers it.

## The work

1. **Trial build, outside the repo.** Clone `microsoft/onnxruntime` at the `v1.32.0` tag, convert
   the model, build at half the cores, merge the libraries. Pass or fail, this settles most of the
   unknowns below.
2. **Link Quarry against it.** Swap `ThirdParty/onnxruntime` for the trial output. `Features.cpp`
   uses a small, old part of the C++ API (`Env`, `SessionOptions`, `Session` from memory,
   `MemoryInfo`, `Value::CreateTensor`, `Run`), so few or no source changes are expected
   (*unconfirmed*).
3. **Prove it.** `py run.py --tests` (the features test compares the transform against the Python
   reference in `Tests`), then the bench in `docs/BENCH.md`, then the standalone and the VST3.
4. **Make it a script.** One checked-in script that pins the ONNX Runtime commit and the Python
   packages by hash and packs the archive in the layout the current one has (`include/`,
   `lib/onnxruntime.lib`, `model.with_runtime_opt.ort`).
5. **Publish and repoint.** Host the archive in a release Owen controls, then change the version,
   URL and SHA-256 in `run.py`, `build.bat`, `build.sh` and the kit's
   `cmake/OKStudioBasicPitch.cmake`. `tools/release/release.py` and CI read theirs from `run.py`.
6. **Revisit LTO.** A library built without `/GL` links with any MSVC, so `-DLTO=OFF` can go.

Rough size, as an estimate and not a measurement: step 1 is an afternoon if the build goes
through; the whole list is one to two days.

## Unknowns

- Whether the 1.32.0 minimal build with `--disable_exceptions` compiles cleanly on MSVC 19.44.
- Whether the transform's output stays inside the features test's tolerance.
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
