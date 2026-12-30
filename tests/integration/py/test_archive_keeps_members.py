# SPDX-License-Identifier: BSD-3-Clause
"""Opening a one-file project must not make its measured data depend on temporary files."""

import shutil
from pathlib import Path
from zipfile import ZipFile

import edi
import pytest

ROOT = Path(__file__).resolve().parents[3]
TEMPLATE = ROOT / "tests/fixtures/excluded_display/cw-scan"
FRAMES = ("experiments/scan/0.xy", "experiments/scan/1.xy")
LINK = "data/observed.xy"
DESTINATIONS = ("save", "zip", "h5", "folder")


@pytest.fixture
def cleaner(tmp_path, monkeypatch):
    own = tmp_path / "temporary"
    own.mkdir()
    for key in ("TMPDIR", "TMP", "TEMP"):
        monkeypatch.setenv(key, str(own))
    return own.resolve()


def authored_project(parent, kind):
    folder = shutil.copytree(TEMPLATE, parent / "authored")
    experiment = folder / "experiments/pattern.edi"
    text = experiment.read_text(encoding="utf-8").replace("phase 1\n", "phase 1()\n", 1)
    analysis = folder / "analysis/analysis.edi"
    if kind == "linked":
        data = folder / LINK
        data.parent.mkdir()
        shutil.copyfile(folder / FRAMES[0], data)
        shutil.rmtree((folder / FRAMES[0]).parent)
        analysis.write_text(
            "_edi.schema_version 3\n_fitting_mode.type single\n", encoding="utf-8"
        )
        text, separator, _ = text.partition("loop_\n_data.two_theta\n")
        assert separator, (
            "The fixture has one inline measured table to replace with a file link"
        )
        text += f"_data_source.path {LINK}\n"
    if kind == "scan":
        second = folder / FRAMES[1]
        pattern = second.read_bytes()
        first_intensity = b"\n10 100 2\n"
        assert first_intensity in pattern, (
            "The fixture has a known authored scan observation"
        )
        second.write_bytes(pattern.replace(first_intensity, b"\n10 319 2\n", 1))
    analysis.write_text(
        analysis.read_text(encoding="utf-8") + "_minimizer.max_iterations 2\n",
        encoding="utf-8",
    )
    experiment.write_text(text, encoding="utf-8")
    return folder


def read_members(folder, paths):
    return {
        name: (folder / name).read_bytes()
        for name in paths
        if (folder / name).is_file()
    }


def unpacked_project(target, cleaner, before):
    if target.is_dir():
        return target.resolve()
    # The archive is the public location. Find the new working copy only in the case's own temp area.
    opened = {path.parent for path in cleaner.rglob("project.edi")} - before
    assert len(opened) == 1, (
        f"Opening {target.name} must create one working project, found {opened}"
    )
    return opened.pop().resolve()


def open_project(target, cleaner):
    before = {path.parent for path in cleaner.rglob("project.edi")}
    project = edi.Project.load(target)
    return project, unpacked_project(target, cleaner, before)


def opened_archive(tmp_path, cleaner, extension, kind, *, spare=False):
    authored = authored_project(tmp_path, kind)
    if spare:
        add_inline_experiment(authored / "experiments/standby.edi", "standby", "218")
    paths = FRAMES if kind == "scan" else (LINK,)
    expected = read_members(authored, paths)
    assert tuple(expected) == paths, (
        "The authored witness supplies every measured input"
    )
    place = tmp_path / "published"
    place.mkdir()
    original = place / f"source.{extension}"
    edi.Project.load(authored).save_as(original)
    project, working = open_project(original, cleaner)
    assert working.is_relative_to(cleaner) and working != original, (
        "A real archive opened into an isolated folder that the cleaner may remove"
    )
    assert read_members(working, paths) == expected, (
        "The opened archive actually contains the complete authored measured bytes"
    )
    return original, project, working, expected


def cleaned(working, names, loss):
    if loss == "folder":
        shutil.rmtree(working)
    elif loss == "all-files":
        for path in working.rglob("*"):
            if path.is_file():
                path.unlink()
    else:
        for name in names[:1] if loss == "one" else names:
            (working / name).unlink()
    left = tuple(name for name in names if (working / name).is_file())
    assert left == (names[1:] if loss == "one" else ()), (
        "The fixture removes exactly the requested measured members before saving"
    )
    assert working.exists() == (loss != "folder"), (
        "Only the whole-folder case removes the unpack directory itself"
    )


def destination(original, route):
    if route == "save":
        return original
    return original.parent / ("saved" if route == "folder" else f"saved.{route}")


def save(project, original, target, *, overwrite=False):
    if target == original:
        project.save(overwrite=overwrite)
    else:
        project.save_as(target)


def require_output(target, expected, title, cleaner):
    reopened, working = open_project(target, cleaner)
    if target.suffix == ".zip":
        with ZipFile(target) as archive:
            for name, saved in expected.items():
                assert archive.namelist().count(name) == 1, (
                    f"The ZIP must contain measured member {name} exactly once"
                )
                assert archive.read(name) == saved, (
                    f"The ZIP measured member {name} has changed"
                )
    for name, saved in expected.items():
        member = working / name
        assert member.is_file(), (
            f"The reopened project is missing measured member {name}"
        )
        assert member.read_bytes() == saved, (
            f"The reopened measured member {name} has changed"
        )
    assert reopened.metadata.title == title, (
        "The new publication holds the edit as well as the data"
    )
    if LINK in expected:
        assert list(reopened.experiments["pattern"].data.intensity_meas)[0] == 100, (
            "The reopened linked experiment reads the authored first intensity"
        )


@pytest.mark.parametrize("extension", ["zip", "h5"])
@pytest.mark.parametrize("kind", ["scan", "linked"])
def test_save_keeps_measured_members_in_an_uncleaned_archive(
    tmp_path, cleaner, extension, kind
):
    original, project, _, expected = opened_archive(tmp_path, cleaner, extension, kind)
    project.metadata.title = "An ordinary save"
    project.save()
    require_output(original, expected, "An ordinary save", cleaner)


@pytest.mark.parametrize("extension", ["zip", "h5"])
@pytest.mark.parametrize("route", DESTINATIONS)
@pytest.mark.parametrize(
    ("kind", "loss"),
    [
        ("scan", "one"),
        ("scan", "all-measured"),
        ("scan", "all-files"),
        ("scan", "folder"),
        ("linked", "one"),
        ("linked", "all-files"),
        ("linked", "folder"),
    ],
)
@pytest.mark.parametrize("fit_first", [False, True], ids=["before-fit", "after-fit"])
def test_save_recovers_missing_measured_members(
    tmp_path, cleaner, extension, route, kind, loss, fit_first
):
    original, project, working, expected = opened_archive(
        tmp_path, cleaner, extension, kind
    )
    if fit_first:
        completed = []
        if kind == "scan":
            project.fit_sequential(on_file_complete=completed.append)
            assert [Path(row.file_name).name for row in completed] == [
                Path(name).name for name in FRAMES
            ] and all(row.converged and row.iterations > 0 for row in completed), (
                "The real fit converges for each authored scan point before cleanup"
            )
        else:
            outcome = project.fit(on_iteration=completed.append)
            assert completed and outcome.converged and outcome.iterations > 0, (
                "The fit of the linked measurements converges before cleanup"
            )
    clean_title = "Saved after the temporary directory was cleaned"
    project.metadata.title = clean_title
    original_bytes = original.read_bytes()
    cleaned(working, tuple(expected), loss)
    target = destination(original, route)
    save(project, original, target)
    require_output(target, expected, clean_title, cleaner)
    if target != original:
        assert original.read_bytes() == original_bytes, (
            "Save As never writes into the source archive"
        )


@pytest.mark.parametrize("extension", ["zip", "h5"])
@pytest.mark.parametrize("route", DESTINATIONS)
@pytest.mark.parametrize("kind", ["scan", "linked"])
def test_save_refuses_when_the_archive_no_longer_supplies_a_needed_file(
    tmp_path, cleaner, extension, route, kind
):
    original, project, working, expected = opened_archive(
        tmp_path, cleaner, extension, kind
    )
    absent = next(iter(expected))
    (working / absent).unlink()
    # The source was replaced by a whole EDI project whose archive contains no measured members.
    other = tmp_path / "another-project"
    other.mkdir()
    authored = authored_project(other, "linked")
    add_inline_experiment(authored / "experiments/pattern.edi", "unrelated", "318")
    (authored / LINK).unlink()
    replacement = tmp_path / f"replacement.{extension}"
    edi.Project.load(authored).save_as(replacement)
    replacement.replace(original)
    before = original.read_bytes()
    target = destination(original, route)
    # Overwrite answers the outside-change question only; it cannot authorize dropping measured data.
    with pytest.raises(edi.IoError) as refusal:
        save(project, original, target, overwrite=True)
    note = str(refusal.value).replace("\\", "/")
    assert len(note.splitlines()) == 1 and absent in note, (
        f"The refusal gives one message naming the unrecoverable member {absent}: {note}"
    )
    assert set(original.parent.iterdir()) == {original}, (
        "Refusal leaves no destination or draft"
    )
    assert original.read_bytes() == before, (
        "Refusal leaves the archive currently at the source byte for byte"
    )


def add_inline_experiment(path, name, intensity):
    source = (TEMPLATE / "experiments/pattern.edi").read_text(encoding="utf-8")
    assert "\n10 100 2\n" in source, "The fixture has a known authored observation"
    path.write_text(
        source.replace("data_pattern", f"data_{name}", 1).replace(
            "\n10 100 2\n", f"\n10 {intensity} 2\n"
        ),
        encoding="utf-8",
    )


@pytest.mark.parametrize("extension", ["zip", "h5"])
@pytest.mark.parametrize("route", ["save", "folder"])
@pytest.mark.parametrize("edit", ["delete", "replace"])
def test_save_does_not_restore_deliberately_removed_data(
    tmp_path, cleaner, extension, route, edit
):
    original, project, working, _ = opened_archive(
        tmp_path, cleaner, extension, "linked", spare=True
    )
    if edit == "delete":
        project.experiments.remove("pattern")
    else:
        project.experiments["pattern"].data = edi.PdCwlData(
            two_theta=[10.0, 10.5, 11.0],
            intensity_meas=[417.0, 418.0, 419.0],
            intensity_meas_su=[2.0, 2.0, 2.0],
        )
    (working / LINK).unlink()
    target = destination(original, route)
    save(project, original, target)
    reopened, final_folder = open_project(target, cleaner)
    assert not (final_folder / LINK).exists(), (
        "A previously archived member whose experiment no longer uses it must stay removed"
    )
    expected = {"standby", "pattern"} if edit == "replace" else {"standby"}
    assert set(reopened.experiments.keys()) == expected, (
        "The saved project retains exactly the intended experiments"
    )
    assert list(reopened.experiments["standby"].data.intensity_meas)[0] == 218, (
        "The unrelated experiment retains its authored measurement"
    )
    if edit == "replace":
        assert list(reopened.experiments["pattern"].data.intensity_meas) == [
            417.0,
            418.0,
            419.0,
        ], "The existing experiment reopens with the replacement measurements"
