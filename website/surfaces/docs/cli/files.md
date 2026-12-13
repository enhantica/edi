# :ed-project: Files and output

The same complete project is used by the application, Python and Command line. Commands make their output destination explicit so you can retain an initial model and its result separately.

## Accepted project inputs

The standalone executable has `fit`; the Python package has `fit` and `calc`. They accept:

=== "Standalone executable"

    ```console
    edi fit path/to/project
    edi fit path/to/project/project.edi
    edi fit project.zip --output fitted-project
    edi fit project.h5 --output fitted-project
    edi fit input.pcr --output fitted-project
    ```

=== "Python package"

    ```console
    python -m edi fit path/to/project
    python -m edi fit path/to/project/project.edi
    python -m edi fit project.zip --output fitted-project
    python -m edi fit project.h5 --output fitted-project
    python -m edi fit input.pcr --output fitted-project
    python -m edi calc project.h5 --dry
    ```

A folder holds `project.edi`, `structures/`, `experiments/`, `analysis/` and `reports/`. Its entry file opens that complete folder. A zip packages the project files together, and a `.h5` file holds the whole project as one NeXus (HDF5) file, as the apps and Python save it. Give a `.h5` project `--output DIR` or `--dry`: the standalone `edi fit` then runs dry when neither is given, as for a zip, but `python -m edi fit` saves a successful fit back into the `.h5` file itself, and `python -m edi calc` of a powder project needs one of the two options. A cryspy `.rcif`, FullProf `.pcr` or GSAS-II `.gpx` file is imported first, as the desktop app's import does, into a project that is not saved anywhere yet; give it `--output DIR` to keep the result. The standalone `edi fit` also takes `--dry` for a trial, and runs dry when neither option is given. `python -m edi` needs `--output DIR`: for a dry run, convert the file once with `--output` and run `--dry` on that folder. See [projects from other programs](../user-guide/data-formats.md#other-programs).

`structures/` and `experiments/` can hold CIF files as well as `.edi` ones. When both `lbco.edi` and `lbco.cif` are there, the `.edi` file is read and the `.cif` one is named in a warning on stderr. Items a CIF gives that EasyDiffraction does not read are reported the same way. Writing results back saves every member as `.edi`. See [CIF files](../user-guide/data-formats.md#cif-files).

## Where results are written

| Input and options | `fit` / `calc` behavior |
| --- | --- |
| Folder or `project.edi`, no output flag | Writes a successful result back to that folder. |
| `--output DIR` | Works from an output folder and keeps its results there. |
| `--dry` | Runs the computation without writing project changes. |
| Zip, no `--output` | Keeps the archive unchanged; warns that results are not written back. |
| `.h5`, no `--output` or `--dry` | Standalone `edi fit`: runs dry and warns. `python -m edi fit`: saves a successful fit back into the `.h5`. `python -m edi calc`: a powder project needs `--output DIR` or `--dry`; a single-crystal-only project is calculated and saved back into the `.h5`. |
| Zip or `.h5` with `--output DIR` | Keeps the input file unchanged and retains results in the folder. |
| `.rcif`, `.pcr` or `.gpx`, no `--output` or `--dry` | Standalone `edi fit`: runs dry and warns. `python -m edi`: has nowhere to save the imported project, so give `--output DIR`; its `--dry` also needs a saved project. |

The standalone `edi fit` refuses `--dry` together with `--output`; `python -m edi` accepts both and runs dry, writing nothing. For scans `--dry` also prevents retaining progress files.

The zip rule differs from Python: `Project.save()` can rewrite an archive opened in Python, whereas the commands do not overwrite an input `.zip`. A `.h5` input is overwritten by a successful `python -m edi fit`, and by `python -m edi calc` of a single-crystal-only project, when neither `--output` nor `--dry` is given; give one of them to keep the file as it was.

## Export a project archive

=== "Standalone executable"

    The standalone executable has no `export`; use the Python package.

=== "Python package"

    ```console
    python -m edi export path/to/project --output shared-project.zip
    ```

The short spelling is `-o`. Export packages the project folder as last saved; it is not a fit or a substitute for saving in-memory Python edits. The archive can be opened by another edi interface.

## Keep logs separate from project output

=== "Standalone executable"

    ```console
    edi fit path/to/project --report machine > fit.txt 2> fit-errors.txt
    ```

=== "Python package"

    ```console
    python -m edi fit path/to/project --report machine > fit.txt 2> fit-errors.txt
    ```

The report channel goes to stdout. Warnings and errors go to stderr. Redirecting text output does not change where the project itself is saved.

## Output precision

Saving rounds values to the persisted precision, then recalculates the model from the saved values. Compare a reopened project with that saved model, rather than assuming every in-memory floating-point digit is written unchanged.
