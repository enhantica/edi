""": edi surfaces crysta's sequential loop and owns no CSV writer."""

from __future__ import annotations

import ast
import re
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
WRITER_METHODS = {
    'open',
    'to_csv',
    'write',
    'write_bytes',
    'write_text',
    'writer',
    'writerow',
    'writerows',
}


def _production_sources() -> tuple[Path, ...]:
    python = (ROOT / 'lib' / 'edi').rglob('*.py')
    cpp = (ROOT / 'core' / 'src').rglob('*.cpp')
    headers = (ROOT / 'core' / 'include').rglob('*.hpp')
    sources = tuple(sorted((*python, *cpp, *headers)))
    assert sources, ' writer inventory must derive at least one edi production source'
    return sources


def _analysis_fit_node() -> ast.FunctionDef:
    source = ROOT / 'lib' / 'edi' / '__init__.py'
    tree = ast.parse(source.read_text(encoding='utf-8'))
    matches = [
        item
        for node in tree.body
        if isinstance(node, ast.ClassDef) and node.name == 'Analysis'
        for item in node.body
        if isinstance(item, ast.FunctionDef) and item.name == 'fit'
    ]
    assert len(matches) == 1, (
        ' requires exactly one edi.Analysis.fit definition in the production AST'
    )
    return matches[0]


def _python_module_owns_results_writer(text: str) -> bool:
    if 'results.csv' not in text and 'fit_result.reduced_chi_square' not in text:
        return False
    tree = ast.parse(text)
    nodes = tuple(ast.walk(tree))
    documents = {
        id(node.body[0].value)
        for node in nodes
        if isinstance(node, (ast.Module, ast.ClassDef, ast.FunctionDef, ast.AsyncFunctionDef))
        and node.body
        and isinstance(node.body[0], ast.Expr)
        and isinstance(node.body[0].value, ast.Constant)
        and isinstance(node.body[0].value.value, str)
    }
    reads_documents = any(
        (isinstance(node, ast.Attribute) and node.attr in {'__doc__', 'getdoc'})
        or (isinstance(node, ast.Constant) and node.value == '__doc__')
        for node in nodes
    )
    literals = {
        node.value
        for node in nodes
        if isinstance(node, ast.Constant)
        and isinstance(node.value, str)
        and ('results.csv' in node.value or 'fit_result.reduced_chi_square' in node.value)
        and (reads_documents or id(node) not in documents)
    }
    return bool(literals) and any(
        isinstance(node, ast.Call)
        and isinstance(node.func, ast.Attribute)
        and node.func.attr in WRITER_METHODS
        for node in nodes
    )


@pytest.mark.parametrize(
    'doc_access',
    [None, 'routine.__doc__', "getattr(routine, '__doc__')", 'inspect.getdoc(routine)'],
)
def test_writer_inventory_distinguishes_documentation_from_executable_contracts(doc_access):
    text = '''
def routine():
    """The native fit writes results.csv; this facade delegates."""
    return native.fit()
def save_html(path, html):
    path.write_text(html)
'''
    if doc_access is not None:
        text += 'filename = ' + doc_access + '\n'
    assert _python_module_owns_results_writer(text) == (doc_access is not None), (
        'Documentation of the native CSV delegate cannot turn an unrelated HTML writer into '
        'a second CSV writer, but reading that documentation as runtime data retains detection'
    )


def _assert_sequential_native_delegate(node: ast.FunctionDef) -> str:
    branches: list[str] = []
    for candidate in ast.walk(node):
        if not isinstance(candidate, ast.If):
            continue
        comparisons = [
            comparison
            for comparison in ast.walk(candidate.test)
            if isinstance(comparison, ast.Compare)
            and len(comparison.ops) == 1
            and isinstance(comparison.ops[0], ast.Eq)
            and any(
                isinstance(child, ast.Attribute)
                and child.attr == 'fitting_mode'
                and isinstance(child.value, ast.Attribute)
                and child.value.attr == '_project'
                and isinstance(child.value.value, ast.Name)
                and child.value.value.id == 'self'
                for child in ast.walk(comparison)
            )
            and any(
                isinstance(child, ast.Constant) and child.value == 'sequential'
                for child in ast.walk(comparison)
            )
        ]
        if len(comparisons) != 1:
            continue
        returns = [
            child
            for statement in candidate.body
            for child in ast.walk(statement)
            if isinstance(child, ast.Return)
        ]
        assert len(returns) == 1 and isinstance(returns[0].value, ast.Call), (
            ' requires the sequential fitting_mode branch to return exactly one '
            'crysta Project call'
        )
        callee = returns[0].value.func
        assert (
            isinstance(callee, ast.Attribute)
            and isinstance(callee.value, ast.Attribute)
            and isinstance(callee.value.value, ast.Name)
            and callee.value.value.id == 'self'
            and callee.value.attr == '_project'
        ), ' requires the sequential branch to delegate directly to the crysta Project'
        assert callee.attr not in {'fit', 'fit_joint'}, (
            ' requires a dedicated crysta sequential entry point, not an edi-side loop '
            'over the existing single/joint calls'
        )
        branches.append(callee.attr)
    assert len(branches) == 1, (
        ' requires exactly one fitting_mode == sequential delegation branch in Analysis.fit'
    )
    return branches[0]


def _without_pattern_output(text: str, header: str) -> str:
    snapshot = (
        'const fs::path folder = fs::path(root) / "analysis";',
        'const std::string made = fresh_archive_directory("patterns");',
        'const fs::path into = fs::path(made) / "analysis";',
        'std::ifstream in(folder / name, std::ios::binary | std::ios::ate);',
        '!in.read(bytes.data(), static_cast<std::streamsize>(bytes.size()))',
    )
    if all(witness in text for witness in snapshot):
        text = text.replace('std::ofstream out(into / name, std::ios::binary);', '', 1)
        text = text.replace(
            'out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));', '', 1
        )

    pattern_files = (
        'names_ = pattern_file_names(listing.files, experiment_names_);',
        'names.push_back(name + ".csv");',
    )
    if 'kPatternsFolder = "analysis/patterns";' in header and all(
        witness in text for witness in pattern_files
    ):
        for call in (
            'write(patterns.names(place)[e], texts[e]);',
            'void FittedPatternFiles::write(const std::string& name, const std::string& text)',
            'write(names[e], texts[e]);',
            'write_pattern_file(root_, kPatternsFolder, name, text);',
            'void write_pattern_file(const std::string& root, const std::string& folder,',
            'crysta::output::replace_file(root, (fs::path(root) / folder / name).string(), text);',
        ):
            text = text.replace(call, '', 1)
    return text


def _cpp_owns_results_writer(text: str, *, pattern_export: bool = False) -> bool:
    # The number of decimals of a shown value is looked up by the same name. Only that call is left
    # out: a writer needs the name of the column for its header too.
    text = re.sub(r'\bdisplay_text\(\s*"fit_result\.reduced_chi_square"\s*,', '', text)
    # The unprefixed CSV column is distinct from a CIF item or a member reference.
    if 'results.csv' not in text and not re.search(
        r'(?<![.\w])fit_result\.reduced_chi_square(?!\w)', text
    ):
        return False
    operations = ('fwrite', 'write', 'rename', 'crysta::output::replace_file')
    if pattern_export:
        operations += ('replace_file', 'write_pattern_file')
    candidates = '|'.join(op for op in operations if op in text)
    tokens = [r'ofstream\b'] if 'ofstream' in text else []
    if candidates:
        tokens.append(rf'(?:{candidates})\s*\(')
    if not tokens:
        return False
    return any(
        match.start() == 0 or not re.fullmatch(r'\w', text[match.start() - 1])
        for match in re.finditer('|'.join(tokens), text)
    )


def _without_adapter_delegates(text: str) -> str:
    # The local callback is entirely a call to the existing native record boundary.
    delegate = (
        'const auto write = [](const Project& model, const crysta::FitResultBase& result) '
        '-> std::string {\n'
        '        try {\n'
        '            return write_settled_record(model, result, record_root(model))'
        '.value_or(std::string());\n'
        '        } catch (const std::exception& error) {\n'
        '            return error.what();\n'
        '        }\n'
        '    };'
    )
    if delegate in text:
        text = text.replace('return write(project, result);', '', 1)
        text = text.replace('return write(saved != nullptr ? *saved : *kept, told);', '', 1)
    # This generic forwarding definition chooses no destination of its own.
    forwarder = (
        'void replace_file(const std::string& root, const std::string& file, '
        'const std::string& text) {\n'
        '    crysta::output::replace_file(root, file, text);\n'
        '}'
    )
    return text.replace(forwarder, '', 1)


def test_edi_production_inventory_contains_no_results_csv_writer() -> None:
    offenders = []
    for path in _production_sources():
        text = path.read_text(encoding='utf-8')
        if path.suffix == '.py':
            if _python_module_owns_results_writer(text):
                offenders.append(str(path.relative_to(ROOT)))
        elif 'results.csv' in text or 'fit_result.reduced_chi_square' in text:
            uncommented = re.sub(r'//[^\n]*|/\*.*?\*/', '', text, flags=re.DOTALL)
            if path == ROOT / 'core/src/adapter.cpp':
                anchor = (
                    'const crysta::FitResultBase result = pooled_engine_result(project, outcome);'
                )
                extra_write = (
                    '\n    crysta::output::replace_file(record_root(project), '
                    '(std::filesystem::path(record_root(project)) / '
                    '"analysis/results.csv").string(), '
                    '"extra row");'
                )
                assert uncommented.count(anchor) == 1, (
                    'The extra write reaches the production independent-fit publication path'
                )
                with_extra = uncommented.replace(anchor, anchor + extra_write, 1)
                uncommented = _without_adapter_delegates(uncommented)
                scanned_extra = _without_adapter_delegates(with_extra)
                assert scanned_extra == uncommented.replace(anchor, anchor + extra_write, 1), (
                    'The extra write keeps the legitimate delegation and its exemption intact'
                )
                assert _cpp_owns_results_writer(scanned_extra), (
                    'An extra replace_file call beside the delegate is a second results writer'
                )
            pattern_export = path == ROOT / 'core/src/pattern_export.cpp'
            if pattern_export:
                header = (ROOT / 'core/include/edi/pattern_export.hpp').read_text(encoding='utf-8')
                direct_write = uncommented.replace('out(into / name', 'out(folder / name', 1)
                assert direct_write != uncommented and _cpp_owns_results_writer(
                    _without_pattern_output(direct_write, header), pattern_export=True
                ), 'Redirecting the private snapshot to the project results must remain forbidden'
                uncommented = _without_pattern_output(uncommented, header)
            if _cpp_owns_results_writer(uncommented, pattern_export=pattern_export):
                offenders.append(str(path.relative_to(ROOT)))
    assert not offenders, (
        ' requires the only results.csv implementation to live in crysta; the '
        f'structurally derived edi production inventory contains writer-contract tokens in '
        f'{offenders!r}'
    )
    assert not _cpp_owns_results_writer(
        'auto parsed = factor("_fit_result.reduced_chi_square"); '
        'write(project.fit_result.reduced_chi_square);'
    ), 'Reading a CIF item and writing a project value do not implement a CSV writer'
    assert _cpp_owns_results_writer(
        'auto header = "file_path,fit_result.reduced_chi_square"; write(header);'
    ), 'A bare CSV column without the filename still exposes a results writer'
    shown = 'hint(display_text("fit_result.reduced_chi_square", end)); json::write(result);'
    assert not _cpp_owns_results_writer(shown), (
        'Showing a chi-square in a sentence beside a JSON report does not implement a CSV writer'
    )
    for writes in (
        'out.write(header("fit_result.reduced_chi_square"));',
        'std::ofstream out(folder / "results.csv");',
    ):
        assert _cpp_owns_results_writer(shown + writes), (
            'A shown chi-square does not hide a results writer in the same file'
        )
    split_helpers = """
RESULT = 'results.csv'
COLUMNS = ('fit_result.reduced_chi_square',)
def hidden_writer(path, payload):
    path.write_text(payload)
"""
    assert _python_module_owns_results_writer(split_helpers), (
        ' writer ownership must remain detectable when contract literals and the '
        'writer-capable call are split across module-level helpers'
    )


def test_analysis_fit_routes_sequential_mode_to_one_native_entry_point() -> None:
    _assert_sequential_native_delegate(_analysis_fit_node())


def test_sequential_route_rejects_literal_only_and_single_fit_escape() -> None:
    literal_only = ast.parse(
        "def fit(self):\n    marker = 'sequential'\n    return self._project.fit()\n"
    ).body[0]
    assert isinstance(literal_only, ast.FunctionDef), (
        ' literal-only escape control must parse as a function definition'
    )
    with pytest.raises(AssertionError, match='delegation branch'):
        _assert_sequential_native_delegate(literal_only)

    single_fit = ast.parse(
        'def fit(self):\n'
        "    if self._project.fitting_mode == 'sequential':\n"
        '        return self._project.fit()\n'
    ).body[0]
    assert isinstance(single_fit, ast.FunctionDef), (
        ' single-fit escape control must parse as a function definition'
    )
    with pytest.raises(AssertionError, match='dedicated crysta sequential entry point'):
        _assert_sequential_native_delegate(single_fit)

    inverted = ast.parse(
        'def fit(self):\n'
        "    if self._project.fitting_mode != 'sequential':\n"
        '        return self._project.fit_sequential()\n'
    ).body[0]
    assert isinstance(inverted, ast.FunctionDef), (
        ' inverted-mode escape control must parse as a function definition'
    )
    with pytest.raises(AssertionError, match='delegation branch'):
        _assert_sequential_native_delegate(inverted)


def test_analysis_fit_body_has_no_python_csv_implementation() -> None:
    node = _analysis_fit_node()
    forbidden = {
        child.func.attr
        for child in ast.walk(node)
        if isinstance(child, ast.Call)
        and isinstance(child.func, ast.Attribute)
        and child.func.attr in {'open', 'write', 'writer', 'writerow', 'writerows', 'write_text'}
    }
    assert not forbidden, (
        ' requires the edi Analysis.fit facade to delegate rather than grow a second '
        f'CSV implementation; writer-capable calls={sorted(forbidden)!r}'
    )
