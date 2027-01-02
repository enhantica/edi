# 0153. Portable C++20

- **Status:** Accepted
- **Date:** 2026-12-21
- **Implementation:** ✅ Implemented — the standard, the constants, the lint and the pull-request compile jobs.
- **Priority:** High
- **Forward constraint (binding on new features):** new C++ is standard C++20 that GCC, Clang and MSVC all accept, and a mathematical constant is spelled from `std::numbers`.

## Context

Pull requests build on Linux only. Code that only the Linux compilers accept was therefore found by the installer
builds, one at a time: `M_PI`, which MSVC does not define, a pointer declared from a `std::array` iterator, and a
conditional expression that copies a type without a copy constructor. crysta and edi also differed: edi was C++17 at its top level and spelled π four ways.

## Decision

1. **The standard.** Every target is C++20, set once in the top-level `CMakeLists.txt`. GCC and Clang keep their GNU
   mode: in ISO mode GCC stops contracting multiply-add expressions, which would move computed numbers.
2. **The constants.** π, e, √2, ln 2 and the like are written `std::numbers::pi` and so on where they are used. They are
   not computed (`std::acos(-1.0)`, `std::sqrt(2.0)`), typed as digits or taken from the C library's macros. `core/include/edi/constants.hpp` names π and the two angle factors for code outside edi.
3. **Platform code.** A header or function of one system, processor or compiler, and any compiler extension, stands in
   a file named for its platform (`..._windows.cpp`, `..._avx2.cpp`, `web_...cpp`, `.mm`) or in a preprocessor branch on
   a predefined platform or compiler macro. The place has to be the right one: a POSIX header in the Windows branch, or
   a GCC builtin in a file that MSVC also compiles, is refused.
4. **The lint.** `tools/checks/cpp_portability.py` refuses what a pattern can catch: the constants above, compiler
   builtins and extensions, escapes the standard does not define, platform code outside its place, names that Windows
   headers define as macros (below), and in library code the calls that follow the host program's locale
   ([ADR-0144](0144-neutral-number-and-date-formats.md)). A site it must accept is one reviewed line, with its reason,
   in `tools/checks/cpp_portability_allowlist.txt`. crysta and edi hold the same lint, except for the Windows names,
   which only edi checks.

   `tools/checks/one_platform.py` reads each C++ file as Linux, macOS and Windows compile it and refuses a name that an
   `#if` declares for one of them and another uses, such as a function under `Q_OS_LINUX` called outside it.

   The Windows names are a list in the script (`small`, `near`, `IN`, `DELETE` and others), refused below a Windows
   header from its list that the same file includes. Includes and `#undef` lines are followed in the order of the file
   and only in branches Windows compiles. `ERROR` is free after `windows_sdk.hpp`, which undefines it. Three cases are
   left to the MSVC compile job: a Windows header that arrives through another header, as in `test_observer.cpp`, which
   uses none of the names; one that is not on the list, such as `minwindef.h`; and a name in capitals declared in
   Windows-only code, where the same word is usually the Windows constant itself. No source of edi has the last two.
5. **The compile jobs.** What no pattern can catch, such as a copy of a non-movable type or a narrowing conversion, is
   caught by a compiler: each pull request compiles what it changes with Clang and libc++ and with MSVC, warnings as
   errors. That is every
   changed source, every source that names a changed header, one source for each header that includes it in turn, and
   the sources whose compile command a CMake change moved. A new crysta pin compiles every source that reaches a crysta
   header, and a change to the compiling environment's lock compiles everything. A header no source includes compiles
   alone. A changed product file the compiler did not read fails the job, unless a CMake target lists it for another
   platform's build only; the log names it. That build, which a release needs (macOS, WebAssembly, crysta's Apple SDK),
   fails when the objects of the targets it built read no such file, header or source, by the compiler's own record. The same build, with
   the same flags, must also compile a standard sample and refuse samples only GCC accepts, each with its expected
   error. Each job stores what it did with the change from the base's crysta commit, or with the whole commit: compiled
   it, found nothing to compile, or skipped a commit older than the job. A new crysta pin takes an earlier qualification
   only with both jobs' records from that same run, uploaded by each job's latest execution, which passed, for the
   same change or the whole commit. The qualification itself counts the same way: by its job's latest execution.

## Consequences

- A construct only one compiler accepts fails in the pull request, not in an installer build.
- The double-precision values did not move: each constant from `std::numbers` equals the one it replaced to the last
  bit.
- A platform branch that needs code of another platform cannot be compiled by the pull request's jobs. The full builds
  of the release candidate still cover it.

## Alternatives considered

| Alternative | Verdict |
| --- | --- |
| Build everything on Windows and macOS in each pull request | Rejected: the hosted machines are few and slow, and the changed files are what can break. |
| `CMAKE_CXX_EXTENSIONS OFF` | Rejected: it changes GCC's floating-point contraction, so results would move. |
| The C library's macros with `_USE_MATH_DEFINES` | Rejected: a macro that depends on the order of the includes, for constants the standard library has. |
