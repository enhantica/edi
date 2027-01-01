#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Where the installer's buttons and list rows stand, page by page, in points.

It builds the wizard as the Qt Installer Framework does, with the real InstallerChrome.qss, and
prints where every visible button stands. It then draws the component list as the form
(AssistantForm.ui) and as the summary's text (component_list.qs) with the real Installer.qss and
prints its rows. Read from the pixels, each line also says how far the middle of its first
capital letter stands below (+) or above (-) the middle of its icon or box. It fails where two
buttons of a page differ in top or height or stand at different distances, where rows are not 32
apart, where a middle is more than 1 off, or where the two lists differ. It needs the Framework's
Qt (6.9.3) and no installer:

    pip install PySide6-Essentials==6.9.3
    python tools/installer/button_frames.py [--pictures FOLDER] [--sheet OTHER.qss] [--mac-room]
        [--font PIXELS]

--mac-room gives Linux or Windows the room macOS leaves around its own push buttons and its late
Cancel button. --font is a size in place of the one the style sheet sets.
"""

import argparse
import itertools
import json
import os
import sys
from pathlib import Path

import package
from PySide6.QtCore import QPoint, QRect, QSysInfo, QTimer, qVersion
from PySide6.QtGui import QColor, QFontMetricsF, QPalette
from PySide6.QtQml import QJSEngine
from PySide6.QtUiTools import QUiLoader
from PySide6.QtWidgets import (
    QApplication,
    QDialog,
    QLabel,
    QMessageBox,
    QProxyStyle,
    QPushButton,
    QStyle,
    QVBoxLayout,
    QWidget,
    QWizard,
    QWizardPage,
)

HERE = Path(__file__).resolve().parent
ICONS = ':/metadata/edi/'
ICON_FILES = (HERE / 'icons').as_posix() + '/'
B = QWizard.WizardButton
# Page: the visible buttons with their texts, the default one, the disabled ones.
PAGES = {
    'first page': ({B.NextButton: 'Next', B.CancelButton: 'Quit'}, B.NextButton, ()),
    'Change components': (
        {B.BackButton: 'Back', B.NextButton: 'Next'},
        B.NextButton,
        (),
    ),
    'install': (
        {B.BackButton: 'Back', B.NextButton: 'Install', B.CancelButton: 'Cancel'},
        B.NextButton,
        (),
    ),
    'Ready to apply': (
        {B.BackButton: 'Back', B.CommitButton: 'Apply'},
        B.CommitButton,
        (),
    ),
    'Ready to apply, Cancel': (
        {B.BackButton: 'Back', B.CommitButton: 'Uninstall', B.CancelButton: 'Cancel'},
        B.CommitButton,
        (),
    ),
    'running': (
        {B.BackButton: 'Back', B.CommitButton: 'Apply', B.CancelButton: 'Cancel'},
        None,
        (B.BackButton, B.CommitButton),
    ),
    'installed': ({B.FinishButton: 'Finish'}, B.FinishButton, ()),
    'changed': (
        {B.CommitButton: 'Make more changes', B.CancelButton: 'Finish'},
        B.CancelButton,
        (),
    ),
}


class MacRoom(QProxyStyle):
    """Any style with the room around a push button of Qt's macOS style, and its wizard."""

    def subElementRect(self, element, option, widget=None):  # noqa: ANN201, N802 - Qt's name
        if element == QStyle.SubElement.SE_PushButtonLayoutItem:
            return option.rect.adjusted(0, 4, 0, -8)
        return super().subElementRect(element, option, widget)

    def styleHint(self, hint, option=None, widget=None, data=None):  # noqa: ANN201, N802
        if hint == QStyle.StyleHint.SH_WizardStyle:
            return QWizard.WizardStyle.MacStyle.value
        return super().styleHint(hint, option, widget, data)


class Wizard(QWizard):
    """The Framework's window: its style, then the sheet, then its options."""

    def __init__(self, sheet: str) -> None:
        super().__init__()
        self.setWizardStyle(QWizard.WizardStyle.ModernStyle)
        QApplication.instance().setStyleSheet(sheet)
        self.setOption(QWizard.WizardOption.NoBackButtonOnStartPage)
        self.setOption(QWizard.WizardOption.NoBackButtonOnLastPage)
        self.setOption(QWizard.WizardOption.NoDefaultButton, False)
        for commit in (False, True, False):
            page = QWizardPage()
            page.setLayout(QVBoxLayout())
            page.layout().addWidget(QLabel('A page'))
            page.setCommitPage(commit)
            self.addPage(page)
        self.resize(640, 604)


class Picture:
    """A widget's pixels, read in points from a chosen background."""

    def __init__(self, widget: QWidget) -> None:
        grab = widget.grab()
        self.image = grab.toImage()
        self.scale = grab.devicePixelRatio()

    def runs(self, area: QRect, *, across: bool, least: int = 40) -> list[tuple[float, float]]:
        """Return the stretches of columns (or of rows) in `area` that hold something drawn."""
        scale = self.scale
        left, top = round(area.x() * scale), round(area.y() * scale)
        wide, high = round(area.width() * scale), round(area.height() * scale)
        ground = self.image.pixelColor(left, top)

        def drawn(x: int, y: int) -> bool:
            colour = self.image.pixelColor(left + x, top + y)
            return (
                sum(abs(a - b) for a, b in zip(colour.getRgb(), ground.getRgb(), strict=True))
                > least
            )

        outer, inner = (wide, high) if across else (high, wide)
        found, start = [], None
        for i in range(outer + 1):
            full = i < outer and any(drawn(i, j) if across else drawn(j, i) for j in range(inner))
            if full and start is None:
                start = i
            elif not full and start is not None:
                found.append((start / scale, i / scale))
                start = None
        return found

    def middle(self, area: QRect, columns: tuple[float, float], least: int = 40) -> float:
        """The middle line of what is drawn in `columns` of `area`, from the area's top."""
        part = QRect(area)
        part.setLeft(area.x() + int(columns[0]) - 1)
        part.setWidth(int(columns[1] - columns[0]) + 2)
        rows = self.runs(part, across=False, least=least)
        return (rows[0][0] + rows[-1][1]) / 2


def capital(picture: Picture, widget: QWidget, area: QRect, column: float) -> float:
    """The middle of the capital starting at `column` of `area`, from the area's top."""
    height = QFontMetricsF(widget.font()).capHeight()
    letter = QRect(area)
    letter.setLeft(area.x() + int(column) - 1)
    letter.setWidth(max(6, round(height * 0.65)))  # up to the tip of an A
    # From its top, as the tail of a Q or a letter touching it reaches lower than a capital does.
    top = picture.runs(letter, across=False, least=15)[0][0]
    return top + height / 2


def button_middle(picture: Picture, button: QPushButton, rect: QRect) -> float | None:
    """How far a button's capital stands below its icon's middle; None without an icon."""
    inside = rect.adjusted(4, 4, -4, -4)
    drawn = picture.runs(inside, across=True, least=15)
    # The icon and the text stand further apart than two letters do.
    apart = [i for i in range(1, len(drawn)) if drawn[i][0] - drawn[i - 1][1] >= 4]
    if not apart:
        return None
    icon = (drawn[0][0], drawn[apart[0] - 1][1])
    return capital(picture, button, inside, drawn[apart[0]][0]) - picture.middle(inside, icon, 15)


def frames(title: str, window: QWidget, buttons: list[QPushButton]) -> bool:
    """Print the buttons from left to right; whether they stand in one line."""
    seen, picture = [], Picture(window)
    for button in sorted(buttons, key=lambda one: one.x()):
        if button.isEnabled() or button.width() > 1:
            rect = button.geometry()
            place = QRect(button.mapTo(window, QPoint(0, 0)), rect.size())
            seen.append((
                button.text().replace('&', ''),
                rect,
                button_middle(picture, button, place),
            ))
    gaps = [
        right.x() - left.x() - left.width()
        for (_, left, _), (_, right, _) in itertools.pairwise(seen)
    ]
    level = (
        len({(rect.y(), rect.height()) for _, rect, _ in seen}) < 2
        and len(set(gaps)) < 2
        and all(middle is None or abs(middle) <= 1 for *_, middle in seen)
    )
    print(f'{title}: {"in line" if level else "NOT IN LINE"}, gaps {gaps}')
    for text, rect, middle in seen:
        said = 'no icon' if middle is None else f'text to icon {middle:+.1f}'
        print(
            f'    {text:<18} x {rect.x():>4} y {rect.y():>4}'
            f' w {rect.width():>4} h {rect.height():>3}  {said}'
        )
    return level


# The parts as component_list.qs describes them: sizes in bytes, change 1 (added) or -1 (removed).
PARTS = [
    {'row': row, 'name': name, 'there': there, 'online': True, 'change': change}
    | {'download': 0 if there else download * 1e6, 'disk': disk * 1e6}
    for row, name, there, change, download, disk in (
        ('App', 'EasyDiffraction', True, 0, 95.4, 260.7),
        ('Maintenance', 'Maintenance Tool', True, 0, 14.9, 38.0),
        ('Assistant', 'AI assistant: ChatGPT', False, 1, 87.9, 377.3),
        ('Claude', 'AI assistant: Claude', False, 1, 109.0, 353.0),
        ('Copilot', 'AI assistant: GitHub Copilot', False, 1, 139.3, 214.4),
        ('Voice', 'Voice input for AI assistants', True, -1, 180.5, 191.0),
    )
]
# What the Framework gives the script: `installer`, and `gui`, whose labels are kept by name.
SCRIPT = """
var installer = {isInstaller: function () { return false; }}, systemInfo = {}, labels = {};
var gui = {findChild: function (page, name) {
    labels[name] = labels[name] || {};
    return labels[name];
}};
"""


def list_pages(theme: str, sheet: str) -> dict[str, QWidget]:
    """The list as Change components and as the summary draw it, each under its sums."""
    engine = QJSEngine()
    engine.globalObject().setProperty('dark', theme == 'dark')

    def run(source: str):
        result = engine.evaluate(source)
        if result.isError():
            raise RuntimeError(result.toString())
        return result

    run(SCRIPT)
    run((HERE / 'component_list.qs').read_text(encoding='utf-8'))
    minor = package.INSTALLER_THEMES[theme]['FOREGROUND_MINOR']
    run(f'var parts = {json.dumps(PARTS)}; fillList(null, parts, {json.dumps(minor)});')
    sums = run('listSums(parts, 42.6e9)').toString()

    form = QUiLoader().load(str(HERE / 'AssistantForm.ui'))
    for name in ('Folder', 'License', 'Shortcut', 'Notice'):
        for part in (f'{name}Box', f'{name}RowGap'):
            form.findChild(QWidget, part).hide()
    form.findChild(QWidget, 'SpaceRowGap').hide()
    form.findChild(QWidget, 'AppBox').show()
    form.findChild(QLabel, 'SpaceLabel').setText(sums)
    for name, label in run('labels').toVariant().items():
        for value, setter in (('text', 'setText'), ('styleSheet', 'setStyleSheet')):
            if value in label:
                getattr(form.findChild(QLabel, name), setter)(label[value])
    for name, ticked in (('Assistant', True), ('Claude', True), ('Copilot', True)):
        form.findChild(QWidget, f'{name}CheckBox').setChecked(ticked)

    table = run(f'listTable(parts, {json.dumps(minor)}, dark)').toString()
    text = QLabel(f'<p style="margin: 0 6px">{sums}</p>' + table.replace(ICONS, ICON_FILES))
    pages = {}
    for title, widget in (('Change components', form), ('Ready to apply', text)):
        page = QDialog()  # the sheet sets the font inside a dialog or wizard only
        page.setStyleSheet(sheet)
        page.setAutoFillBackground(True)
        page.setLayout(QVBoxLayout())
        page.layout().setContentsMargins(0, 0, 0, 0)
        page.layout().addWidget(widget)
        page.layout().addStretch(1)
        page.resize(618, 330)
        pages[title] = page
    return pages


def rows(title: str, page: QWidget) -> tuple[bool, list]:
    """Print the list's rows; whether they stand 32 apart, each on one middle line."""
    picture = Picture(page)
    boxes = picture.runs(QRect(6, 30, 17, 300), across=False, least=9)
    level, seen = True, []
    print(f'{title}: {len(boxes)} rows')
    for top, bottom in boxes:
        middle = 30 + (top + bottom) / 2
        band = QRect(0, round(middle) - 12, page.width(), 24)
        off = middle - band.y()
        name = picture.runs(QRect(27, band.y(), 300, 24), across=True)[0]
        size = picture.runs(QRect(500, band.y(), 118, 24), across=True)
        label = page.findChild(QLabel)
        text = capital(picture, label, QRect(27, band.y(), 300, 24), name[0]) - off
        unit = picture.middle(QRect(500, band.y(), 118, 24), (size[0][0], size[-1][1])) - off
        step = middle - seen[-1] if seen else 32
        level &= abs(step - 32) <= 0.5 and max(abs(text), abs(unit)) <= 1
        seen.append(middle)
        print(
            f'    box middle {middle:>6.1f} high {bottom - top:>4.1f} step {step:>4.1f}'
            f'  name to box {text:+.1f}  size to box {unit:+.1f}, ends at {500 + size[-1][1]:.1f}'
        )
    # The heads stand a row above the first box.
    above = round(seen[0]) - 48
    heads = picture.runs(QRect(400, above, 218, 32), across=False)
    seen.append(above + heads[0][0])
    print(f'    heads start at {seen[-1]:.1f}')
    return level and len(boxes) == 6, seen


def main() -> int:  # noqa: PLR0915 - one walk over every page
    parser = argparse.ArgumentParser(description=__doc__.split('\n', 1)[0])
    parser.add_argument('--pictures', type=Path)
    parser.add_argument('--sheet', type=Path, default=HERE / 'InstallerChrome.qss')
    parser.add_argument('--mac-room', action='store_true')
    parser.add_argument('--font', type=int)
    options = parser.parse_args()
    if sys.platform.startswith('linux'):
        os.environ.setdefault('QT_QPA_PLATFORM', 'offscreen')
    app = QApplication(sys.argv[:1])
    if sys.platform.startswith('linux'):
        app.setStyle('Fusion')  # as the Framework, which has no other there
    if options.font:
        font = app.font()
        font.setPixelSize(options.font)
        app.setFont(font)
    if options.mac_room:
        app.setStyle(MacRoom(app.style().objectName()))
    sheet = package.installer_stylesheet('light', options.sheet.resolve())
    sheet = sheet.replace(ICONS, ICON_FILES)
    if options.font:
        sheet = sheet.replace('font-size: 14px', f'font-size: {options.font}px')
    print(f'Qt {qVersion()}, {QSysInfo.prettyProductName()}, style {app.style().name()}')
    wizard = Wizard(sheet)
    level = []

    def look(theme: str):
        for title, (texts, default, disabled) in PAGES.items():
            commit = B.CommitButton in texts
            wizard.restart()
            if commit:
                wizard.next()
            wizard.setOption(QWizard.WizardOption.NoCancelButton, B.CancelButton not in texts)
            wizard.setButtonLayout([B.Stretch, *texts])
            for which, text in texts.items():
                wizard.setButtonText(which, text)
                button = wizard.button(which)
                button.setEnabled(which not in disabled)
                button.setVisible(True)
                button.setDefault(which == default)
            for _ in range(3):
                app.processEvents()
            level.append(
                frames(
                    f'{theme}, {title}',
                    wizard,
                    [wizard.button(which) for which in texts],
                )
            )
            save(wizard, f'{theme}-{title}')
        yes_no = QMessageBox.StandardButton.Yes | QMessageBox.StandardButton.No
        popup = QMessageBox(
            QMessageBox.Icon.Question, 'Quit', 'Do you want to quit?', yes_no, wizard
        )
        popup.show()
        for _ in range(3):
            app.processEvents()
        level.append(frames(f'{theme}, pop-up', popup, popup.buttons()))
        save(popup, f'{theme}-pop-up')
        popup.close()

        lists = []
        inner = package.installer_stylesheet(theme).replace(
            ICONS + 'CheckMark', (HERE / 'CheckMark').as_posix()
        )
        if options.font:
            inner = inner.replace('font-size: 14px', f'font-size: {options.font}px')
        for title, page in list_pages(theme, inner.replace(ICONS, ICON_FILES)).items():
            page.show()
            for _ in range(3):
                app.processEvents()
            save(page, f'{theme}-list-{title}')
            good, seen = rows(f'{theme}, list of {title}', page)
            level.append(good)
            lists.append(seen)
            page.close()
        apart = max(abs(a - b) for a, b in zip(*lists, strict=True))
        print(f'{theme}, the two lists: at most {apart:.1f} apart')
        level.append(apart <= 1)

    def save(widget, name: str):
        if options.pictures:
            options.pictures.mkdir(parents=True, exist_ok=True)
            widget.grab().save(
                str(options.pictures / f'{name.replace(" ", "-").replace(",", "")}.png')
            )

    def run():
        try:
            for theme, window, text in (
                ('light', '#ececec', '#262626'),
                ('dark', '#303030', '#eeeeee'),
            ):
                palette = app.palette()
                for role, colour in (
                    (QPalette.ColorRole.Window, window),
                    (QPalette.ColorRole.WindowText, text),
                ):
                    palette.setColor(role, QColor(colour))
                app.setPalette(palette)
                look(theme)
        except BaseException:
            level.append(False)  # Qt prints what a slot raises and goes on
            raise
        finally:
            app.quit()

    wizard.show()
    QTimer.singleShot(200, run)
    app.exec()
    print(f'{sum(level)} of {len(level)} in line')
    return 0 if level and all(level) else 1


if __name__ == '__main__':
    raise SystemExit(main())
