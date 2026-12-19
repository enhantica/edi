# 0131. One HDF5 build for every platform

- **Status:** Accepted
- **Date:** 2026-12-06
- **Amended:** 2026-12-19 — decision 6: each pinned version is built once per platform and fetched by checksum
- **Implementation:** 🟡 Partially implemented — the pinned source build runs on every platform; the prebuilt
  archives of decision 6 are next
- **Priority:** High
- **Forward constraint (binding on new features):** edi reads HDF5 only through the library this ADR pins, built from
  source in edi's own build on every platform; a feature never depends on a system or package-manager HDF5, an HDF5
  filter plugin loaded at run time, or a newer HDF5 than the pin. Since decision 6 the library comes from that pinned
  source built once per platform, with the options below; the same holds for whisper.cpp (ADR-0107).

Amends [ADR-0130](0130-copy-or-link-online-data.md): the library source of its NeXus reading and `.h5` saving.

## Context

ADR-0130 reads NeXus files and saves `.h5` projects through libhdf5 and the HighFive C++ headers. The desktop builds
took both from conda-forge, and the web build had neither, so the browser could not open a NeXus file or a `.h5`
project. A second HDF5 for the browser alone would let the two readers drift apart. The owner asked for one solution
for the desktop platforms and the browser alike (decision of 2026-12-06).

## Decision

1. **One pinned source.** `cmake/EdiHdf5.cmake` fetches HDF5 2.2.0, HighFive 3.3.0 and zlib 1.3.2 with CMake's
   FetchContent, each from its release archive checked against a SHA-256 written in that file, the way
   `cmake/EdiWhisper.cmake` pins whisper.cpp. The archives are not committed: HDF5's source is about 40 MB. A build
   without network sets `FETCHCONTENT_SOURCE_DIR_<NAME>` to an unpacked copy.
2. **Built by edi's CMake, static, into the core.** HDF5 is built as a static C library with zlib (`ZLIB_USE_EXTERNAL`
   against the pinned zlib) and linked privately into `edi_core`, like miniz (ADR-0052). Its tools, tests, examples,
   high-level, C++, Fortran and Java libraries are off, as are szip, filter plugins and the parallel build. It is not
   thread-safe: every libhdf5 call already runs on edi's one HDF5 worker thread (ADR-0130 I6). HighFive is used as
   headers only, its own CMake not run.
3. **The same on every platform.** Linux, macOS, Windows and WebAssembly build the same source with the same options.
   The web build compiles HDF5 inside the app's own configure, so it takes the Qt kit's compiler flags, `-pthread`
   included in the threaded build, and file locking is off there, since the browser's file system has none.
4. **Compressed datasets.** zlib gives HDF5's deflate filter, which facility files use. szip and filters loaded as
   plugins (bitshuffle, LZ4) are not available: a file that needs one is refused by name when read.
5. **No package-manager HDF5.** The pixi environments no longer carry `hdf5` or `highfive`. `EDI_HDF5=OFF` builds a
   core that says it reads no HDF5 files, for a minimal build only.

6. **Built once per version and platform (owner, 2026-12-18).** Compiling HDF5 cost every cold build about 450 C
   files, and whisper.cpp the app build its ggml sources. `enhantica/third-party-builds` now builds each pinned
   version once per platform, as it does static Qt and the Qt Installer Framework: HDF5 with zlib for Linux x86-64,
   macOS arm64, Windows x64 and the browser, and whisper.cpp for the three desktop platforms.
   - Each build takes its source and SHA-256 from this repository's `cmake/EdiHdf5.cmake` and `cmake/EdiWhisper.cmake`
     at a named commit, and sets the options those files set. The desktop builds use the targets edi's packages
     use: the glibc 2.28 sysroot on Linux, macOS 13.4, and the MSVC runtime edi links on Windows.
   - The browser has two copies, with and without threads, built with the Emscripten version and compiler flags of
     the Qt kit (`tools/ci/wasm-env.sh`); a Qt or Emscripten change makes new copies before the pin moves.
   - Each copy is a release archive: the static libraries, their headers and licences, and a record of the source
     checksum, options and compiler it was built with. Its SHA-256 is written beside the source pin in the `.cmake`
     file.
   - edi's configure downloads the archive, checks its SHA-256 and imports the libraries under the target names the
     source build makes, so no edi build compiles HDF5, zlib or whisper.cpp. `EDI_THIRD_PARTY_FROM_SOURCE=ON` keeps
     the source build of decisions 1 to 3, for a platform with no archive yet and to check an archive against it.
   - Moving a version is two steps: the new archives first, then the source pin and their checksums in one edi change,
     with the full CI run.

## Consequences

- The desktop and the browser read HDF5 with the same code and version, and a NeXus test proves both.
- The packages no longer carry a shared libhdf5; the Python wheel and the installers link it statically.
- A cold build compiled HDF5 (about 450 C files) once per build tree. Since decision 6 it downloads one archive per
  library instead, and a build without network points the same option at a local copy.
- Moving to a newer HDF5 is a deliberate change of the pin and its checksum, with the full CI run.
- The licences of HDF5, HighFive and zlib ship with every package (DEPENDENCIES.md).

## Alternatives considered

| Alternative | Verdict (why rejected / deferred) |
|---|---|
| Keep conda-forge's libhdf5 on the desktop and add a browser build | Rejected: two HDF5 sources that can differ in version and options. |
| Commit HDF5's source under `core/third_party` like miniz | Rejected: about 40 MB and 2 000 files of vendored code in a public repository; a checksum pins it as firmly. |
| Point HDF5 at miniz's zlib-compatible functions | Rejected: miniz is built without zlib's names in edi, and HDF5's zlib detection expects zlib's own targets. |
| h5wasm or another JavaScript HDF5 reader in the browser | Rejected: a second reader with its own behaviour; the browser runs edi's C++ core. |
| conda-forge's HDF5 to save the compile (decision 6) | Rejected: decision 1's single source and options; conda-forge has no browser build. |
| Larger GitHub runners to shorten the compile | Rejected by the owner (2026-12-18). |
