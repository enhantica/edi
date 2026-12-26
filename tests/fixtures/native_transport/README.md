# Recorded native transport

The existing independent download reference supplies collection bytes and digests.
This Linux fixture supplies libcurl's public C interface, declared by the installed
curl headers, with recorded replies only. It does not link or call real libcurl.
The data mirror remains `data.easydiffraction.org`; the separate installer mirror
is `download.easydiffraction.org`, singular.

A process-local loader shim substitutes the recorded library for any libcurl lookup,
or makes every such lookup fail. It also refuses Internet sockets, connections and
name resolution. A child preflight proves substitution and guard activation before
running any download command. No system library is hidden or changed. Missing-library
tests prove local downloads and help work, then require a clear libcurl installation
message for HTTPS. This is Linux loader evidence, not Windows or macOS qualification.

The test run builds the fixture once with the compiler of its environment and removes it at the end
(`tests/fixtures/compiled_fixture.py`). To use a build of your own, run `build.py DESTINATION
--curl-headers FOLDER` with the folder that holds `curl/curl.h`, and set `EDI_TRANSPORT_FIXTURE_DIR`
to it. The source hash receipt must match.
