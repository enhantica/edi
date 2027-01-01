"""Display coverage uses font bytes as its oracle, never a recorded covered flag."""

import hashlib
import json
import re
from pathlib import Path

import pytest

from tests.integration.py.test_e04_t1_app_contract import GUI_ARCHIVE_SHA256
from tests.integration.py.test_scan_app_contract import block

ROOT = Path(__file__).resolve().parents[3]
REFERENCE = json.loads((ROOT / 'tests/fixtures/display_fonts/cmaps.json').read_text())
ICON_REFERENCE = json.loads((ROOT / 'tests/fixtures/icon_set/reference.json').read_text())
SUBSCRIPT_DIGITS = '₀₁₂₃₄₅₆₇₈₉'
SUPERSCRIPT_DIGITS = '⁰¹²³⁴⁵⁶⁷⁸⁹'
WYCKOFF_ALPHABET = '¼½¾⅓⅔⅙⅚⅛⅜⅝⅞\u2212'
# A lexer alternation consumes whole strings before comment markers inside them.
TOKENS = re.compile(
    r'//[^\n]*|/\*[\s\S]*?\*/|R"([^ ()\\]*)\([\s\S]*?\)\1"'
    r"|\b\d[\w.]*(?:'[\w.]+)+"  # a C++ number such as 30'000, whose marks open no literal
    r'|"(?:\\[\s\S]|[^"\\])*"|\'(?:\\[\s\S]|[^\'\\])*\'|`(?:\\[\s\S]|[^`\\])*`'
)
ESCAPES = re.compile(r'\\(?:u([\da-fA-F]{4})|U([\da-fA-F]{8})|x([\da-fA-F]+)|(.))')
NOTE_HEADINGS = {'"\u2795 Added"', '"\U0001f504 Changed"', '"\U0001f41e Fixed"'}


def cpp_literal_bytes(value):
    # C++ \x escapes denote bytes in an ordinary UTF-8 string, whereas
    # QML/JavaScript \x escapes denote Unicode code points.
    raw = bytearray()
    start = 0
    for escape in ESCAPES.finditer(value):
        raw.extend(value[start : escape.start()].encode('utf-8'))
        if escape.group(3):
            raw.append(int(escape.group(3), 16))
        elif escape.group(1) or escape.group(2):
            raw.extend(chr(int(escape.group(1) or escape.group(2), 16)).encode('utf-8'))
        else:
            raw.extend(escape.group(4).encode('utf-8'))
        start = escape.end()
    raw.extend(value[start:].encode('utf-8'))
    # A dynamic UTF-8 prefix is bytes, not an independently displayed glyph.
    return bytes(raw)


def decode_cpp_literal(value):
    return cpp_literal_bytes(value).decode('utf-8', errors='ignore')


def literals(text, *, cpp=False):
    tokens = list(TOKENS.finditer(text))
    index = 0
    while index < len(tokens):
        match = tokens[index]
        index += 1
        value = match.group()
        joined = None
        if cpp and value.startswith('"'):
            end = match.end()
            while index < len(tokens):
                following = index
                while following < len(tokens) and tokens[following].group().startswith((
                    '//',
                    '/*',
                )):
                    following += 1
                if following == len(tokens) or not tokens[following].group().startswith('"'):
                    break
                gap = re.sub(r'//[^\n]*|/\*[\s\S]*?\*/', '', text[end : tokens[following].start()])
                if gap.strip():
                    break
                # End each hexadecimal escape at its source token boundary, then
                # join bytes before decoding UTF-8 (a glyph can span literals).
                held = joined if joined is not None else cpp_literal_bytes(value)
                joined = held[:-1] + cpp_literal_bytes(tokens[following].group())[1:]
                end = tokens[following].end()
                index = following + 1
        if joined is not None:
            yield match.start(), joined.decode('utf-8', errors='ignore')
            continue
        if value.startswith(('//', '/*')) or value[0].isdigit():
            continue
        if cpp and value.startswith('R"'):
            yield match.start(), value
            continue
        # Consuming escaped backslashes prevents treating "\\\\u2153" as a fraction.
        if cpp:
            yield match.start(), decode_cpp_literal(value)
            continue
        decoded = ESCAPES.sub(
            lambda escape: (
                chr(int(next(g for g in escape.groups()[:3] if g), 16))
                if any(escape.groups()[:3])
                else escape.group(4)
            ),
            value,
        )
        yield match.start(), decoded


def face_covers(face, char):
    return any(first <= ord(char) <= last for first, last in face['ranges'])


def covered(family, char):
    return all(face_covers(face, char) for face in REFERENCE['fonts'][family])


def displayed_characters():
    found = []
    for directory in ('app/qml', 'app/src', 'core/src', 'core/include'):
        for path in sorted((ROOT / directory).rglob('*')):
            if path.suffix not in {'.qml', '.js', '.cpp', '.hpp'}:
                continue
            # core/report.cpp builds terminal output; ReportViewModel composes
            # the app's separate rich text, which remains in this census.
            if path == ROOT / 'core/src/report.cpp':
                continue
            site = path.relative_to(ROOT).as_posix()
            text = path.read_text()
            for at, value in literals(text, cpp=path.suffix in {'.cpp', '.hpp'}):
                if site == 'app/src/desktop_updates.cpp' and value in NOTE_HEADINGS:
                    continue  # The dialog draws its own section icons.
                found.extend(
                    (site, text.count('\n', 0, at) + 1, char)
                    for char in set(value)
                    if ord(char) >= 128
                )
    # ParameterItem::label_text emits all decimal subscripts, including digits not
    # presently in a schema label. The formatter's declared digit domain is 0..9.
    formatter = (ROOT / 'app/src/parameter_item.cpp').read_text()
    if re.search(r'QChar\(\s*0x2080\s*\+\s*\w+\.digitValue\(\)\s*\)', formatter):
        found.extend(('app/src/parameter_item.cpp', 0, char) for char in SUBSCRIPT_DIGITS)
    for path in sorted((ROOT / 'app/src').glob('*.cpp')):
        text = path.read_text()
        # QChar constructed numerically is another emitted character, not a string.
        for match in re.finditer(r'QChar\(\s*(0x[\da-fA-F]+|\d+)\s*\)', text):
            code = int(match.group(1), 0)
            if code >= 128:
                found.append((
                    path.relative_to(ROOT).as_posix(),
                    text.count('\n', 0, match.start()) + 1,
                    chr(code),
                ))
    return found


def test_font_reference_is_bound_to_packaged_bytes_and_archive():
    cmake = (ROOT / 'cmake/EdiGuiBase.cmake').read_text()
    assert REFERENCE['archive_sha256'] == GUI_ARCHIVE_SHA256, (
        'Base-face cmaps must be frozen from the pinned gui-components archive'
    )
    assert GUI_ARCHIVE_SHA256 in cmake, (
        'Display cmap references must match the hash-verified gui-components archive'
    )
    assert {(face['weight'], face['italic']) for face in REFERENCE['fonts']['Edi Sans']} == {
        (400, False),
        (700, False),
        (400, True),
        (700, True),
    }, 'Edi Sans must provide physical Regular, Bold, Italic and Bold Italic faces'
    for faces in REFERENCE['fonts'].values():
        for face in faces:
            assert '"' + face['path'] + '"' in cmake or (
                '${PROJECT_SOURCE_DIR}/app/resources/fonts/' + face['path'] in cmake
            ), 'Every referenced rendering face must be included in the app resources'
            base = ROOT / (
                'build/app/_deps/gui_components-src/src/EasyApplication/Gui/Resources/Fonts'
                if face['origin'] == 'base'
                else 'app/resources/fonts'
            )
            path = base / face['path']
            if path.is_file():
                assert hashlib.sha256(path.read_bytes()).hexdigest() == face['sha256'], (
                    'Actual bundled font bytes must match their independent cmap reference'
                )
            else:
                assert face['origin'] == 'base', (
                    'Owned font resources must exist even before the app is configured'
                )


def generated_label_digit_is_bundled(path, char):
    if char not in SUBSCRIPT_DIGITS:
        return False
    formatter = (ROOT / path).read_text()
    domain = (
        path == 'app/src/parameter_item.cpp'
        and re.search(r'QChar\(\s*0x2080\s*\+\s*\w+\.digitValue\(\)\s*\)', formatter)
    ) or (
        path == 'core/include/edi/parameter_spec.hpp'
        and f'std::string("{SUBSCRIPT_DIGITS}").substr' in formatter
    )
    return bool(domain) and all(
        covered(family, char)
        for family in ('Edi Sans', 'Edi Mono', 'Edi Sans Light', 'Encode Sans')
    )


def test_display_census_includes_literals_escapes_and_formatter_domain():
    assert [value for _, value in literals(r'"\xe2\x82\xac \u00c5"', cpp=True)] == ['"€ Å"'], (
        'The C++ display observer decodes UTF-8 byte escapes '
        'and Unicode escapes as rendered glyphs'
    )
    assert [value for _, value in literals(r'"\xe2\x82" /* split */ "\xac"', cpp=True)] == [
        '"€"'
    ], 'Adjacent C++ string fragments form one rendered UTF-8 glyph even across a comment'
    assert [value for _, value in literals(r'"\xe2\x82"', cpp=True)] == ['""'], (
        'A dynamic byte prefix is never misreported as standalone Unicode display characters'
    )
    assert [value for _, value in literals(r'"\xe2\x82\xac"')] == ['"â\x82¬"'], (
        'The QML display observer retains JavaScript code-point escape semantics'
    )
    assert [value for _, value in literals(r'"\\u2153"', cpp=True)] == [r'"\u2153"'], (
        'An escaped backslash never turns a literal escape spelling into a displayed fraction'
    )
    assert [
        value for _, value in literals('int a = 30\'000;\n// today\'s §\nauto b = "Å";', cpp=True)
    ] == ['"Å"'], 'The digit mark of a C++ number opens no literal, so a comment stays undisplayed'
    census = json.loads((ROOT / 'data/display-glyphs.json').read_text())['characters']
    sites = {(site.rsplit(':', 1)[0], row['char']) for row in census for site in row['sites']}
    missing = sorted({
        (path, f'U+{ord(char):04X}')
        for path, _, char in displayed_characters()
        if (path, char) not in sites and not (generated_label_digit_is_bundled(path, char))
    })
    assert not missing, (
        'The displayed alphabet must include escaped literals, numeric QChar values '
        'and every generated digit must have independent bundled cmap coverage: ' + repr(missing)
    )


@pytest.mark.parametrize('family', sorted(REFERENCE['fonts']))
def test_each_recorded_display_site_has_a_real_glyph_in_its_rendering_face(family):
    assert [
        value for _, value in literals('int a = 30\'000;\n// today\'s §\nauto b = "Å";', cpp=True)
    ] == ['"Å"'], 'The digit mark of a C++ number opens no literal, so a comment stays undisplayed'
    census = json.loads((ROOT / 'data/display-glyphs.json').read_text())['characters']
    assert all(row['font'] in REFERENCE['fonts'] for row in census), (
        'Every display row must name a rendering face with independently proven bundled glyphs'
    )
    assert all(row['drawn_by'] == row['font'] for row in census), (
        'Every display row must draw directly from its selected family'
    )
    missing = [
        (row['code'], row['sites'])
        for row in census
        if row['font'] == family
        and (
            not any(face['weight'] == row['weight'] for face in REFERENCE['fonts'][family])
            or not covered(family, row['char'])
        )
    ]
    assert not missing, (
        'Each character must have a nonzero cmap glyph in every selected bundled face, '
        'without relying on a system substitute: ' + repr(missing)
    )


def test_wyckoff_fraction_font_selection_reaches_the_actual_delegate():
    atoms = (ROOT / 'app/qml/Pages/Structure/AtomSitesGroup.qml').read_text()
    combo = (ROOT / 'app/qml/Components/SearchableComboBox.qml').read_text()
    base = (ROOT / 'app/qml/Base/Gui/Elements/ComboBox.qml').read_text()
    fonts = (ROOT / 'app/qml/Base/Gui/Style/Fonts.qml').read_text()
    picker = block(atoms, 'id: wyckoffCell')
    assert re.search(r'SearchableComboBox\s*\{', picker) and re.search(
        r'model:\s*group\.sites\s*\?\s*group\.sites\.wyckoffLabels\b', picker
    ), 'The real Wyckoff list must consume the formatted positions'
    assert not re.search(r'\b(?:listFontFamily|font\.family)\s*:', picker), (
        'Wyckoff uses the same bundled family as the ordinary searchable list'
    )
    assert re.search(r'EaElements\.ComboBox\s*\{', combo) and re.search(
        r'property string listFontFamily:\s*font\.family\b', combo
    ), 'The searchable list must inherit its family from the base combo box'
    assert re.search(r'font\.family:\s*EaStyle\.Fonts\.fontFamily\b', base), (
        'The base combo box must use the design family'
    )
    assert 'fontFamily: ptSansRegular.name' in fonts and '"EdiSans-Regular.ttf"' in fonts, (
        'The design family must resolve to the packaged regular Edi Sans face'
    )
    delegate = block(combo, 'delegate: EaElements.MenuItem')
    assert re.search(r'font\.family:\s*control\.listFontFamily', delegate), (
        'The actual list delegate must apply the caller-selected fraction font'
    )
    assert all(covered('Edi Sans', char) for char in WYCKOFF_ALPHABET), (
        'The complete Wyckoff formatter alphabet must exist in the selected font'
    )


def test_default_label_formatter_alphabet_has_no_missing_glyphs():
    # Dictionary labels and scientific exponents can reach the default face.
    paths = {
        'app/src/parameter_item.cpp',
        'app/src/pattern_chart_controller.cpp',
        'core/include/edi/parameter_spec.hpp',
        'core/src/display.cpp',
    }
    alphabet = set(SUBSCRIPT_DIGITS + SUPERSCRIPT_DIGITS + '⁺⁻') | {
        char for path, _, char in displayed_characters() if path in paths
    }
    missing = sorted(f'U+{ord(char):04X}' for char in alphabet if not covered('Edi Sans', char))
    assert all(
        covered(family, char)
        for family in ('Edi Sans', 'Edi Mono', 'Edi Sans Light', 'Encode Sans')
        for char in SUBSCRIPT_DIGITS
    ), 'Every decimal subscript must have bundled cmap coverage across the text and metric faces'
    assert not missing, (
        'Default label formatter outputs must have real glyphs in each bundled Edi Sans style: '
        + repr(missing)
    )


def test_legend_marks_are_geometry_not_displayed_characters():
    # Pattern series are drawn shapes; elements use the bundled atom icon.
    # Unicode line and circle substitutes are forbidden even with a font mapping.
    files = [
        'app/src/pattern_chart_controller.cpp',
        'app/src/structure_view_controller.cpp',
        'app/qml/Components/ChartLegend.qml',
    ]
    offenders = [
        (path, char)
        for path in files
        for _, value in literals((ROOT / path).read_text())
        for char in value
        if char in '\u2500\u2501\u2502\u25cf'
    ]
    assert not offenders, (
        'Legend marks must be drawn shapes with the same appearance on desktop and web: '
        + repr(offenders)
    )
    legend = (ROOT / 'app/qml/Components/ChartLegend.qml').read_text()
    assert not re.search(r'["\']?text["\']?\s*:\s*entry\.mark', legend), (
        'The real legend delegate must never send its mark through a text glyph pipeline'
    )


def test_structure_legend_uses_the_atom_table_icon_pipeline():
    controller = (ROOT / 'app/src/structure_view_controller.cpp').read_text()
    legend = (ROOT / 'app/qml/Components/ChartLegend.qml').read_text()
    table = (ROOT / 'app/qml/Pages/Structure/AtomSitesGroup.qml').read_text()
    colors = (ROOT / 'app/qml/Style/AppColors.qml').read_text()
    assert 'QStringLiteral("atom")' in controller, (
        'Every structure legend element must carry the atom icon instead of a circle'
    )
    native = (ROOT / 'app/src/app_info.cpp').read_text()
    assert 'segments: ApplicationInfo.legendSegments()' in legend, (
        'The actual legend delegate must consume its native segment producer'
    )
    segments = block(native, 'QJSValue ApplicationInfo::legendSegments(')
    mark = block(native, 'QJSValue ApplicationInfo::legendMarkPiece(')
    assert 'panelUsageMemberCall(f, legend, "markPiece", {kind, width, color})' in segments, (
        'The native legend segment producer must forward the actual entry mark and colour'
    )
    assert (
        'return ApplicationInfo.legendMarkPiece(mark, width, color);' in legend
        and 'mark.strictlyEquals(QJSValue(QStringLiteral("atom")))' in mark
        and 'panelUsageWrite(f, record.value, "icon", QJSValue(QStringLiteral("ed:atom-sites")))'
        in mark
    ), 'The actual atom branch must produce the same icon segment consumed by the atom table'
    cell = block(block(table, 'delegate: TableRow {'), 'TypeLine {')
    assert (
        re.search(r'^\s*type: row\.typeSymbol$', cell, re.MULTILINE)
        and 'icon: row.fractX ? ParameterNames.categoryIcon(row.fractX.category, '
        'row.fractX.categoryIcon) : ""'
        in cell
    ), 'The type cell must be given its own row type and the atom icon of that row'
    line = block(block(table, 'component TypeLine: Row {'), 'IconLine {')
    assert re.search(
        r'"icon": typeLine\.icon,\s*"color": AppColors\.element\(typeLine\.type\)\s*\},'
        r'\s*\{\s*"text": typeLine\.type\s*\}',
        line,
    ), 'The type cell must draw the icon it is given in the element colour of the type it writes'
    assert 'structureViewOptions.colorScheme' in colors, (
        'The table element colour must follow the selected structure-view scheme'
    )


def test_profile_background_and_absorption_fields_have_distinct_icons():
    names = (ROOT / 'app/qml/Globals/ParameterNames.qml').read_text()
    categories = block(names, 'readonly property var categoryIcons:')
    fields = block(names, 'readonly property var fieldIcons:')
    native = (ROOT / 'app/src/app_info.cpp').read_text()
    resolver = block(native, 'QJSValue ApplicationInfo::nameParameterIcon(')
    widths = block(resolver, 'static constexpr std::pair<const char*, const char*> icons[]')
    website_icons = json.loads((ROOT / 'website/icons.json').read_text())

    for category, group_icon, parameter_icon, parameters in (
        ('instrument_profile', 'peak-profile', 'peak-width', ('broad_gauss_', 'broad_lorentz_')),
        ('background', 'background', 'background-intensity', ('background.intensity',)),
        (
            'absorption',
            'absorption',
            'absorption-parameter',
            ('absorption.mu_r', 'absorption.abscor1'),
        ),
    ):
        for name in parameters:
            table = widths if category == 'instrument_profile' else fields
            assert re.search(rf'"{re.escape(name)}"[:,] "ed:{parameter_icon}"', table), (
                'Each parameter must reference its designated icon'
            )
        assert f'"{category}": "ed:{group_icon}"' in categories, (
            'Each parameter category must keep its designated group icon'
        )
        expected = ICON_REFERENCE['glyphs']
        group_codepoint = website_icons[group_icon]['codepoint']
        parameter_codepoint = website_icons[parameter_icon]['codepoint']
        assert (group_codepoint, parameter_codepoint) == (
            expected[group_icon],
            expected[parameter_icon],
        ), 'The synced website must keep the registered category and parameter codepoints'
        assert group_codepoint != parameter_codepoint, (
            'A parameter icon must have a different codepoint from its group icon'
        )


@pytest.mark.parametrize('family', ['ed-solid', 'ed-light', 'ed-tech'])
def test_chart_icons_use_the_pattern_axis_outline(family):
    filename = f'{family}.ttf'
    font = ROOT / 'app/resources/fonts/Icons' / filename
    assert hashlib.sha256(font.read_bytes()).hexdigest() == ICON_REFERENCE['sha256'][filename], (
        'The shipped font must be the pinned font whose contours were extracted'
    )
    contours = ICON_REFERENCE['chart_axes'][family]
    pattern = contours['pattern']
    assert pattern, 'The pinned Pattern glyph must have a visible axis contour'
    for chart in ('measured-data', 'meas-vs-calc', 'evolution', 'full-range', 'included-range'):
        contour = contours.get(chart)
        assert contour == pattern, 'Each chart axis outline must match Pattern in its style'


def test_cpp_adjacent_tokens_do_not_extend_hex_escapes_or_redecode_backslashes():
    assert list(literals(r'"\xC3\x97" "10"', cpp=True)) == [(0, '"\u00d710"')], (
        'Cpp adjacent tokens do not extend hex escapes or redecode backslashes.'
    )
    assert list(literals(r'"\\x41" /* boundary */ "42"', cpp=True)) == [(0, '"\\x4142"')], (
        'Cpp adjacent tokens do not extend hex escapes or redecode backslashes.'
    )
