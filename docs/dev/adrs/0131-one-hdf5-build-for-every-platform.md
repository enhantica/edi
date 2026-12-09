# 0131. One HDF5 build for every platform

- **Status:** Accepted
- **Date:** 2026-12-06
- **Implementation:** 🟡 Partially implemented — the pinned source build replaces the conda-forge library on Linux;
  macOS, Windows and the web build are next
- **Priority:** High
- **Forward constraint (binding on new features):** edi reads HDF5 only through the library this ADR pins, built from
  source in edi's own build on every platform; a feature never depends on a system or package-manager HDF5, an HDF5
  filter plugin loaded at run time, or a newer HDF5 than the pin.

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

## Consequences

- The desktop and the browser read HDF5 with the same code and version, and a NeXus test proves both.
- The packages no longer carry a shared libhdf5; the Python wheel and the installers link it statically.
- A cold build compiles HDF5 (about 450 C files) once per build tree; ccache makes later builds cheap.
- Moving to a newer HDF5 is a deliberate change of the pin and its checksum, with the full CI run.
- The licences of HDF5, HighFive and zlib ship with every package (DEPENDENCIES.md).

## Alternatives considered

| Alternative | Verdict (why rejected / deferred) |
|---|---|
| Keep conda-forge's libhdf5 on the desktop and add a browser build | Rejected: two HDF5 sources that can differ in version and options. |
| Commit HDF5's source under `core/third_party` like miniz | Rejected: about 40 MB and 2 000 files of vendored code in a public repository; a checksum pins it as firmly. |
| Point HDF5 at miniz's zlib-compatible functions | Rejected: miniz is built without zlib's names in edi, and HDF5's zlib detection expects zlib's own targets. |
| h5wasm or another JavaScript HDF5 reader in the browser | Rejected: a second reader with its own behaviour; the browser runs edi's C++ core. |
