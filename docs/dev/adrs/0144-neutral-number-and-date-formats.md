# 0144. Numbers and dates without the user's language

- **Status:** Accepted
- **Date:** 2026-12-17
- **Implementation:** ✅ Implemented
- **Priority:** Highest
- **Forward constraint (binding on new features):** a program that makes a Qt application object calls
  `edi_app::use_neutral_formats()` right after it, and fixed words are compared with `edi/ascii_text.hpp`.

## Context

Making the Qt application object calls `setlocale(LC_ALL, "")` on Linux, and on macOS when the app is started from a
terminal. The C library then reads and writes numbers and dates as the user's system does. edi's core and crysta use
that library and expect a decimal point and English month names. In a German session a save wrote "16 Dez 2026" and
refused its own file, a table showed 28385.86 as 2,840000, and crysta read every magnetic form factor as zero, so the
magnetic peaks disappeared without a message.

## Decision

1. `app/src/neutral_formats.hpp` sets `LC_NUMERIC` and `LC_TIME` back to "C". Every program that makes an application
   object calls it right after: the app, its helper programs, the tools, the test programs and the fixtures that use
   edi's code. Qt's manual asks for the same.
2. `LC_CTYPE` stays the user's, so texts and file names are still UTF-8.
3. File suffixes, format names, CIF names and element symbols change case with `edi/ascii_text.hpp`, which knows A to Z
   only. `std::tolower` follows `LC_CTYPE`, and in a Turkish session leaves `I` as it is, so `.IRF` was not recognised.
   Letters, digits and spaces of a file are told apart there too: `std::isalpha` takes the first byte of `ü` for a
   letter in some languages' character sets, and a name was cut in the middle of that character.
4. `tests/test_neutral_formats.py` finds the programs and fails for one without the call, and for a call of
   `<cctype>` in edi's sources.

What the app shows through `QLocale` does not change: Qt reads the user's formats from the system itself.

## Consequences

The command line makes no application object, and Python starts the C library with "C". A Python script that calls
`locale.setlocale`, or opens a Qt window of its own (matplotlib's Qt backend does), still changes how the core and
crysta read numbers. That needs the calls in both libraries to stop depending on the C library's language, which is
separate work. crysta still folds suffixes with `std::tolower`: in a Turkish session a project's `phase.EDI` or `phase.CIF`
is left out without a message until crysta changes.
