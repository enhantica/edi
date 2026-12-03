# 0123. Publish documentation from the release tag

- **Status:** Accepted
- **Date:** 2026-12-02
- **Implementation:** 🟡 First production readback pending
- **Priority:** High

## Context

The public site used to rebuild from `main` when a stable release was published. The branch and the
release tag can point to different commits, and a successful build or branch push does not prove which
version the public host serves. Users need instructions, notebook results and downloads for the
version they install.

## Decision

1. A published stable release builds the public site from its Git tag. A release published directly on
   GitHub starts the Docs site workflow. The automated release publisher dispatches that workflow at
   the same tag because publishing with its workflow token does not start the release-triggered
   workflow. The build confirms that GitHub names this tag as the latest stable release and that the tag
   resolves to the checked-out commit.
2. Build the public site strictly from the tagged checkout. Generate the Application, Python and
   Command line lesson pages from the records in that checkout
   ([ADR-0119](0119-lesson-records.md)). Execute the lesson notebooks with the published wheel
   qualified for that commit and require their outputs. The notebook setup cells, installation instructions and
   download links use the published version. What's new uses GitHub's published release notes
   ([ADR-0072](0072-calendar-releases-and-application-updates.md)).
3. Check contributor documentation with strict MkDocs. Upload only the public Zensical output and
   stamp it with the release version, tag and commit in `docs-version.json`. The queued publisher
   checks that stamp and confirms the release is still current before updating
   `edi-sites/deploy-docs`. The source-publication checks cover both the documentation artifact
   and the assembled site. The publisher preserves the separate browser preview
   ([ADR-0065](0065-public-site-and-contributor-docs.md)).
4. After the branch push, read `https://easydiffraction.org/docs-version.json` until the host serves
   the matching version, tag and commit or the readback deadline expires. A mismatch or an
   unavailable stamp after that deadline fails the publication job. A retry builds the current
   stable tag again. The release readiness check can compare the live stamp with the latest stable
   GitHub release independently of the publication run.

## Consequences

The stable release and its documentation share one source commit. A branch preview can be built
separately. A production rollout is complete when the public host serves the release stamp.
