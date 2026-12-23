"""A production Qt fit warns before Save and again after opening the saved project."""

import json
from pathlib import Path

from tests.fixtures.surface_roughness.project import file_coefficient, specimen
from tests.system.app.test_edit_history import run_qt


def test_desktop_notices_the_fitted_and_reopened_coefficient(tmp_path):
    source, saved = tmp_path / 'smooth', tmp_path / 'saved'
    reference = specimen(source, 'smooth')
    signed = tmp_path / 'signed'
    signed_saved = tmp_path / 'signed-saved'
    specimen(signed, 'signed')
    paths = {'source': source, 'saved': saved, 'signed': signed, 'signedSaved': signed_saved}
    (tmp_path / 'input.json').write_text(
        json.dumps({name: path.as_uri() for name, path in paths.items()}), encoding='utf-8'
    )
    driver = tmp_path / 'tst_roughness_driver.qml'
    types = Path(__file__).parent.as_uri()
    imports = f'import "{types}" as Cases\n'
    component = 'Cases.RoughnessNoticeCase { mailbox: Qt.resolvedUrl(".") }\n'
    driver.write_text(imports + component, encoding='utf-8')
    run_qt(driver, 'RoughnessNotice::test_fit_and_reopen_warning', tmp_path)
    value = file_coefficient(saved)
    assert value < 0, 'The app persisted the independently expected negative coefficient'
    assert abs(value) <= reference['recovery']['a'], (
        'The saved coefficient is within four errors of the smooth specimen truth'
    )
