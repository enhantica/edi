# Building the public site

`pixi run site-build` builds the public documentation site (`website/`) into `website/_build`, and
`pixi run site-serve` builds it and serves it at <http://127.0.0.1:8873/>. Both take the same options.

The Python tutorials' pages are made from the notebooks under `docs/user/tutorials/`, with their results when the
notebooks have been run (`pixi run notebooks-run`). Running them takes a while, so a local build has three ways to
treat them:

| Mode | Command | Tutorial pages |
| --- | --- | --- |
| Local, default | `pixi run site-build` | A run notebook shows its results; one that has not been run shows its code under a "Not run" note. |
| Quick | `pixi run site-serve --no-notebooks` | Each tutorial is a short placeholder page, so links and the menu stay valid. |
| Published | `pixi run site-build --require-outputs` | A notebook that has not been run stops the build. |

The repository keeps the notebooks without outputs: a run notebook can pass GitHub's 100 MB file limit, and
`pixi run notebook-outputs` (in CI's lint job) refuses a committed notebook with outputs. Strip a run notebook
with `pixi run notebook-strip` before committing it. The Pages workflow runs the notebooks with the release's Python extension, then builds with
`--require-outputs`. The two options `--require-outputs` and `--no-notebooks` exclude each other.

## Publishing a stable release

The release workflow dispatches `pages.yml` at the published tag. A release published directly on GitHub starts
the same workflow through the release event. The workflow renders the site's release notes and download links,
checks the contributor docs with strict MkDocs, and updates edi-sites' `deploy-docs` branch through the
`public-site` environment. It verifies the tag and commit served at <https://easydiffraction.org/docs-version.json>.

To retry publication, dispatch `pages.yml` with `component=docs` at the latest stable release tag.

For a release readiness check, run `python3 tools/ci/docs_release.py audit` with an authenticated
GitHub CLI. It reads the latest stable tag and commit from GitHub and checks the public host once.
A missing or mismatched version stamp returns a failure.

## Trying a web app during development

<https://enhantica.github.io/edi/webapp/> shows a web app build that is not released. Start the workflow "Development
web app" (`dev-webapp.yml`) by hand on `dev` or `main` with the number and the digest of a `pages-webapp` artifact of the
Docs site workflow. `gh api repos/enhantica/edi/actions/runs/<run>/artifacts` lists both. To try a change of the start
page alone, name its branch or commit as `page-files`; the app itself stays the one of the artifact.

On the development machine (2026-11-09, other jobs running alongside), the full build with every notebook run
took 53 s and the quick build 36 s; the time saved is converting the notebooks and their report views, and grows
with them.
