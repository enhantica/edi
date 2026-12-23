# 0148. crysta is built in its own public repository

- **Status:** Accepted
- **Date:** 2026-12-18
- **Implementation:** 🟡 edi takes the releases and builds nothing of crysta. The public repository still has its working name.
- **Priority:** High
- **Supersedes:** points 1 to 3 and 5 of [ADR-0083](0083-edi-builds-crysta-in-its-own-ci.md), and the section "crysta is built and tested
  once per commit" of [ADR-0147](0147-ci-routes-and-required-steps.md)
- **Forward constraint (binding on new features):** edi neither builds nor tests crysta, nor starts such a run. It takes crysta's archives
  from the public crysta repository, found by its id.

## Context

crysta's source is private and edi is public. Under ADR-0083 edi's own CI built crysta for every platform, tested it and kept
the archives in its caches. ADR-0147 then moved all of that into one workflow per pinned commit. That workflow is still part of
edi: edi's runs carry crysta's jobs, edi needs a key that reads crysta's source, and a crysta commit is proven by an edi run.

The owner decided on 2026-12-15 to split this off. The private repository keeps the source and is renamed `crysta-private`.
A new public repository named `crysta` holds no source. It only builds, tests and publishes crysta's archives.

## Decision

1. **Two repositories.** `enhantica/crysta-private` holds the source. `enhantica/crysta` holds the workflows that build, test and
   publish, crysta's dated list of known reds, its required steps, a README and the licence. It is created under a working name
   and gets its final name last. edi finds it by its GitHub repository id, a constant in `tools/ci/crysta_archives.py`, so a
   rename never changes what edi reads. The source's name is the organization variable `CRYSTA_SOURCE`.
2. **One pin, a commit.** `CRYSTA_COMMIT` in `pixi.toml` stays the one pin, moved by `pixi run crysta-sdk-pin <sha>`. The public repository builds that
   commit with its `build.yml`, started by hand with the commit, the platform set and the edi commit whose shared tools it uses.
   That edi commit must be on `dev` or `main`.
3. **One form of an archive, the release.** After the whole qualification passed, one job publishes the release
   `build-<commit>` with `crysta-sdk-<commit>-<platform>.tar.gz` for `linux-64`, `osx-arm64`, `win-64`, `wasm32` and
   `linux-64-tsan`, their SHA-256, the producer records and `qualification.json`. The release is complete when published and
   immutable afterwards. Every route takes it: pull requests into `dev`, the nightly, the candidate, the installers, the Docs
   site and a desk. It is judged once, when it is published: if anything fails after that, the pin is not used and the next
   crysta merge publishes a new one.
4. **Fetching.** `tools/ci/crysta_archives.py take` is the one reader, in CI and at a desk. A pin without a release is refused
   at once, by name. So is one that can still be changed, lacks a file, or whose tag is not a commit of the public `main`.
   Each file must have the digest GitHub recorded for it. A desk build calls the reader when it has no archive yet.
   A build that failed or left no usable release runs again only when someone asks for it.
5. **Who proves crysta.** A crysta commit counts as proven only by a public run for exactly that commit and set. edi's runs
   prove that edi works with the archives.
6. **Credentials.** One GitHub App, `enhantica`, signs in everywhere. In the public repository its key is a secret of the environment
   `crysta-source`, which only `main` may use. Each job asks for a token of one repository and one right: reading the source,
   or publishing in its own repository. The source is neither stored nor printed, by the same filter and store check as
   in ADR-0083. Until edi stops reading the source, edi keeps the same key as its repository secret `CRYSTA_READ_KEY`;
   `tools/ci/ci_shape.py` refuses a job that reads the source outside the environments `crysta-source`, `codesign`,
   `public-site` and `testing-feed`. Every source read checks that GitHub answers with the private source's id, since an old
   name keeps answering after a rename.
7. **Retired in edi:** `crysta-pin.yml`, `crysta-sdk.yml`, `crysta.yml` and every other crysta build or test, through ADR-0147's
   two-step removal of required steps.

ADR-0083's rules on what a public log, artifact and archive may carry (its section "The source is neither stored nor printed"
and the header exception) stay in force and apply to the public crysta repository as well. Its points 4 and 6, the SDKs
attached to edi's release and the desk routes, stay too.

## Consequences

- An edi run carries no crysta job. A pin move costs one public run, once per commit.
- edi still needs read access to crysta's source where its own jobs read it (ADR-0083 point 3), under the new name.
- A desk installs a released crysta without a login. Before a commit's release exists it uses a crysta checkout or
  `CRYSTA_SDK_ARCHIVES`, as today.
- Releases of edi up to 26.20 keep their published files. Building them again from their own workflows is not supported after
  the rename.

## Alternatives considered

- **Keep building crysta in edi (ADR-0147):** edi's runs keep crysta's jobs and its proof stays tied to edi.
- **Publish from the private repository:** its releases need a login to download, as under ADR-0017.
- **Grow one release as platforms finish:** published files would change after edi used them.
- **Find the public repository by name:** the name changes once and the old one then answers for the private repository.
