// SPDX-License-Identifier: BSD-3-Clause
pragma Singleton

import QtQuick

import edi.app

// The one rule for a number shown in the app (the owner, 2026-12-10; ADR-0017 §21): plain decimals, unless the same
// digits times a power of ten are strictly shorter as shown (`4680`, `10000`, but `1.25×10⁸`). A number below 0.0001
// always has its power of ten and one from there to 1 never, in any column and beside any mark (`0.00012`, `9×10⁻⁵`; the
// owner, 2026-12-30). A value without an uncertainty has no zeros at its end (`0.0005`, `5×10⁻⁷`; the owner, 2026-12-29).
// Outside 0.001 <= |x| < 1000 a value without an uncertainty has three significant digits in a table and up to six in a field
// (`entered`). A value with an uncertainty is rounded
// by the project's rule for standard uncertainties, and each of the two takes its own shorter form, never the other's
// power of ten (`4677.88`, `0.56`). The text never depends on the cell's width or on whether the parameter is free; a
// field being edited shows the value in plain digits (`full`). The displayed texts come from edi::table_number and
// edi::table_value_su, which the report uses too.
QtObject {
    // Why a derived value (|M|, an angle, a weight fraction) has no s.u. although the values under it were fitted.
    readonly property string noDerivedUncertainty: qsTr("No s.u.: the fit gave none that it could be calculated from")

    function renderedWidth(text, metrics) {
        return Math.max(metrics.advanceWidth(text), metrics.tightBoundingRect(text).width);
    }

    // The font size at which `text`, as it is, fits `room`: the popup's read-only fields, which are sized to their
    // number and shrink it only as a last resort. A table cell never shrinks its font (rowValue). `metrics` has the
    // full size.
    function fittedPixelSize(text, room, metrics) {
        const pixels = metrics.font.pixelSize;
        const width = renderedWidth(text, metrics);
        return room > 0 && width > room ? Math.max(1, Math.floor(pixels * room / (width + 1))) : pixels;
    }

    // `text` without its uncertainty: digits, with or without a point, in brackets directly behind a number, which may
    // have a power of ten behind them. Any other text, a title with its unit as `field (T)`, is returned as it is.
    function withoutUncertainty(text) {
        return text.replace(/^([-−+]?(?:[0-9]+\.?[0-9]*|\.[0-9]+))\((?:[0-9]+\.?[0-9]*|\.[0-9]+)\)(?=(?:×10⁻?[⁰¹²³⁴⁵⁶⁷⁸⁹]+|[eE][-+]?[0-9]+)?(?: ?[%°])?$)/, "$1");
    }

    // Whether `text` is a number as a cell shows it, with an s.u. in brackets, a power of ten or a degree or percent sign.
    function isNumber(text) {
        return /^[-−+]?[0-9]*\.?[0-9]+(×10⁻?[⁰¹²³⁴⁵⁶⁷⁸⁹]+|[eE][-+]?[0-9]+)?( ?[%°])?$/.test(withoutUncertainty(text));
    }

    // The one split of a cell's text into its number and the unit after it, the space before the unit with it: a degree or
    // percent sign, and any other unit (` K`, ` GPa`) only where the cell says that its numbers have one, `named`. Another
    // text has no unit.
    function split(text, named = false) {
        const unit = (named ? / ?[%°]$| [^\s\d()].*$/ : / ?[%°]$/).exec(text);
        const number = unit === null ? text : text.slice(0, unit.index);
        const found = unit !== null && /^[-−+]?[0-9]*\.?[0-9]+(×10⁻?[⁰¹²³⁴⁵⁶⁷⁸⁹]+|[eE][-+]?[0-9]+)?$/.test(withoutUncertainty(number));
        return {
            number: found ? number : text,
            unit: found ? unit[0] : ""
        };
    }

    // Whether `value` is written in scientific notation.
    function scientific(value) {
        return ApplicationInfo.numberPresentation(ApplicationInfo.NumberScientific, value, undefined, undefined, undefined);
    }

    // The exponent `value` is written with in scientific notation, after rounding (9999600 is 1.000e7).
    function scientificExponent(value) {
        return ApplicationInfo.numberPresentation(ApplicationInfo.NumberScientificExponent, value, undefined, undefined, undefined);
    }

    // The exponent of a number written by toExponential.
    function exponentOf(text) {
        return ApplicationInfo.numberPresentation(ApplicationInfo.NumberExponentOf, text, undefined, undefined, undefined);
    }

    // The value as typed into a field to edit it: every digit it has.
    function full(value) {
        return ApplicationInfo.numberPresentation(ApplicationInfo.NumberFull, value, undefined, undefined, undefined);
    }

    // Every digit `value` holds, written plainly, never with an exponent: what hovering a cell that shows the number
    // shorter or in scientific notation reveals (the owner, 2026-10-22). 8.3e-9 is `0.0000000083`.
    function plainFull(value) {
        return ApplicationInfo.numberPresentation(ApplicationInfo.NumberPlainFull, value, undefined, undefined, undefined);
    }

    // A parameter's `value` with its uncertainty `error` (0 or absent: none), by the rule above. `digits` caps the
    // significant digits of a value without an uncertainty inside the decimal range (6 by default).
    function parameter(value, error, digits) {
        return ApplicationInfo.numberPresentation(ApplicationInfo.NumberParameter, value, error, digits, undefined);
    }

    // A number as a field or cell shows it while it is not edited: from its value and its s.u. (edi::resting_number), never
    // as it was written. `value` is the number, or a text that holds one ("1e-4", "0.0000037(0.00000000809)"), whose s.u. then
    // follows in brackets; another text stays. The text as written is for editing, copying, hovering and the file. With
    // `named` the text may have a unit after its number, which stays.
    function resting(value, error, named = false) {
        if (named) {
            const parts = split(value, true);
            return resting(parts.number, error) + parts.unit;
        }
        return ApplicationInfo.numberPresentation(ApplicationInfo.NumberResting, value, error, undefined, undefined);
    }

    // A typed or pasted number in the form Number() reads, one copied from a report or a paper too ("6.52(84)×10⁻⁹" is
    // 6.52e-9); another text as it is.
    function typed(text) {
        return ApplicationInfo.numberPresentation(ApplicationInfo.NumberTyped, text, undefined, undefined, undefined);
    }

    // A parameter's value as a field shows it while it is not edited: as a table cell does, but up to six significant digits
    // at every size, where a table has three outside 0.001 to 1000. A calibration of 2401 reads 2401 (the owner,
    // 2026-12-10).
    function entered(item) {
        const text = shown(item, 6);
        if (item === null || item.hasUncertainty && item.uncertainty > 0 || !/[0-9]/.test(text) || text.indexOf("/") >= 0)
            return text;
        const size = Math.abs(item.value);
        // A table writes some items with fewer digits, a mode amplitude with five decimals; a field does not.
        if (size >= 0.001 && size < 1000)
            return hidesDigits(item, text) && significantDigitsOf(text) < 6 ? parameter(item.value, 0, 6) : text;
        return size === 0 || !isFinite(size) ? text : ApplicationInfo.numberPresentation(ApplicationInfo.NumberInput, item.value, undefined, undefined, undefined);
    }

    // A parameter's value in a row of fields or a table cell while it is not edited, by the owner's digits table
    // (2026-12-10 23:41; every table, 2026-12-16): the popup's text (`popup`) where it fits `room` at the cell's own
    // font, else fewer significant digits, one only where two would be cut, and never a digit before the decimal point
    // dropped (563 stays 563); a power of ten only where the plain form does not fit, and never for a number from 0.0001 to
    // 1, which would then read otherwise than its neighbours. The font never shrinks: the rows wrap before
    // that (AppSizes.fieldColumns), and the hover text keeps every digit.
    // `item` is the parameter the text stands for, or the number itself; a unit after the digits stays: °, %, and with
    // `named` any other (K, GPa). A number written with a power of ten (1.2345×10⁻⁶) loses digits in that form, at last down to one. A value with its
    // uncertainty in brackets first loses the brackets, its own digits being those the uncertainty leaves it.
    // The zeros a shorter form ends with go, unless its number has an uncertainty (`certain`, when `item` cannot say).
    function rowValue(item, popup, room, metrics, certain = false, named = false) {
        const value = item === null ? NaN : typeof item === "number" ? item : Number(item.value);
        // Zeros the text itself ends with were given by an uncertainty, or by a fixed number of decimals.
        const keepsZeros = certain || item !== null && typeof item === "object" && item.hasUncertainty === true && item.uncertainty > 0 || /\.[0-9]*0(×|$)/.test(popup);
        const shortened = text => keepsZeros ? text : withoutEndingZeros(text);
        const parts = split(popup, named);
        const sign = parts.unit;
        if (sign !== "") {
            const digits = parts.number;
            const withUnit = unit => rowValue(value, digits, room <= 0 ? 0 : Math.max(0.01, room - metrics.advanceWidth(unit)), metrics, keepsZeros) + unit;
            const spaced = withUnit(sign);
            // The space before a degree or percent sign goes before a digit is cut; that before a named unit stays.
            return !/[%°]$/.test(sign) || room <= 0 || metrics.advanceWidth(spaced) <= room + 0.01 ? spaced : withUnit(sign.trim());
        }
        // A sign written before the digits stays and takes its room: a fit's change is +3.4% or −78.6%, with a true minus.
        const lead = /^[+−]/.exec(popup);
        if (lead !== null)
            return lead[0] + rowValue(Math.abs(value), popup.slice(1), room <= 0 ? 0 : Math.max(0.01, room - metrics.advanceWidth(lead[0])), metrics, keepsZeros);
        const bare = withoutUncertainty(popup);
        if (bare !== popup)
            return room <= 0 || metrics.advanceWidth(popup) <= room + 0.01 ? popup : rowValue(value, bare, room, metrics, true);
        // A zero has no digit to round away: it loses decimals, at last down to 0.
        if (value === 0 && /^-?0*\.?0+$/.test(popup)) {
            const point = popup.indexOf(".");
            for (let decimals = point < 0 ? 0 : popup.length - point - 1; decimals > 0; --decimals) {
                const zeros = popup.slice(0, point + 1 + decimals);
                if (room <= 0 || metrics.advanceWidth(zeros) <= room + 0.01)
                    return zeros;
            }
            return "0";
        }
        const written = /^[-+]?[0-9]*\.?[0-9]+$/.test(popup);
        const exponential = /^[-+]?[0-9]*\.?[0-9]+(×10⁻?[⁰¹²³⁴⁵⁶⁷⁸⁹]+|[eE][-+]?[0-9]+)$/.test(popup);
        if (!isFinite(value) || value === 0 || !written && !exponential)
            return popup;
        // The width the text is laid out with: the ink's box is in whole pixels, up to one too wide. A hundredth of a
        // pixel for the rounding of the room, a width less its paddings.
        const fits = text => room <= 0 || metrics.advanceWidth(text) <= room + 0.01;
        if (fits(popup))
            return popup;
        const most = significantDigitsOf(popup);
        // A small number its s.u. leaves only zeros of (0.000) stays so, never with a digit its rule did not give.
        if (most === 0)
            return popup;
        const least = Math.min(most, Math.max(2, Math.floor(Math.log10(Math.abs(value))) + 1));
        if (written) {
            for (let digits = most - 1; digits >= least; --digits) {
                const shorter = shortened(plainDigits(value, digits));
                if (fits(shorter))
                    return shorter;
            }
        } else {
            // A number written with a power of ten keeps the form and loses digits, never its exponent.
            for (let digits = most - 1; digits > 2; --digits) {
                const shorter = shortened(roundedPower(value, digits));
                if (fits(shorter))
                    return shorter;
            }
        }
        // One significant digit is the last form of a small number written plainly: a power of ten is not for its size.
        if (written && staysPlain(popup)) {
            const last = shortened(plainDigits(value, 1));
            return renderedWidth(last, metrics) < renderedWidth(popup, metrics) ? last : popup;
        }
        // Then two significant digits times a power of ten, the one scientific form a cell shows.
        const powered = shortened(roundedPower(value, 2));
        if ((written || most > 2) && fits(powered))
            return powered;
        // One digit where two would be cut (4 for 3.8909): a number without its last characters is another number.
        const single = roundedPower(value, 1);
        const rounded = Math.abs(value) < 10 ? plainDigits(value, 1) : single;
        if (written && fits(rounded))
            return rounded;
        if (fits(single))
            return single;
        // A power of ten written with one or two digits has no shorter form: it stays as written, never with a digit
        // its rule did not give (9×10⁻⁹ is not 9.0×10⁻⁹).
        if (!written)
            return most > 2 ? powered : popup;
        const plain = shortened(plainDigits(value, least));
        if (renderedWidth(powered, metrics) < renderedWidth(plain, metrics))
            return powered;
        // No form is narrower: the number stays as it is written, never with other digits in the same room.
        return least < most ? plain : popup;
    }

    // Whether the plain number `text` is from 0.0001 to 1 in size, where no cell writes a power of ten.
    function staysPlain(text) {
        const size = Math.abs(Number(text));
        return size >= 1e-4 && size < 1;
    }

    // A number's text without the zeros that end its fraction, before a power of ten too.
    function withoutEndingZeros(text) {
        return text.replace(/(\.[0-9]*?)0+(?=×|$)/, "$1").replace(/\.(?=×|$)/, "");
    }

    // The width of the shortest form rowValue may give the number `text`, whole: as written, one digit times a power
    // of ten (not from 0.0001 to 1), or, written in plain decimals, one significant digit or the whole digits before the point. What a column
    // that narrows to its own numbers keeps room for (DataTable.numberNeeds).
    function shortestWidth(text, metrics) {
        return widestShortest([text], metrics);
    }
    // The widest shortestWidth of `texts`. A number with one form no wider than the widest so far cannot widen the
    // column, so its other forms are not made: a column of 200 numbers measures a few of them.
    function widestShortest(texts, metrics) {
        const widths = new Map();
        const widthOf = form => {
            let width = widths.get(form);
            if (width === undefined) {
                width = renderedWidth(form, metrics);
                widths.set(form, width);
            }
            return width;
        };
        let widest = 0;
        for (const text of texts) {
            const bare = withoutUncertainty(text);
            const number = numberOf(bare);
            const plain = /^[-+]?[0-9]*\.?[0-9]+$/.test(bare);
            // The text may itself be rounded, up to where one digit less turns: 0.095 may stand for 0.0949999, which a
            // cell shortens to 0.09, not to 0.1.
            for (const value of [number, number * (1 - 1e-9)]) {
                const short = value === 0 ? "0" : plain ? plainDigits(value, Math.max(1, Math.floor(Math.log10(Math.abs(value))) + 1)) : bare;
                if (widthOf(short) <= widest || widthOf(bare) <= widest)
                    continue;
                let least = Math.min(widthOf(short), widthOf(bare));
                if (value !== 0 && isFinite(value) && isNumber(bare) && !/[%°]$/.test(bare) && !(plain && staysPlain(bare)))
                    least = Math.min(least, widthOf(roundedPower(value, 1)));
                widest = Math.max(widest, least);
            }
        }
        return widest;
    }

    // A parameter's value beside its mark: fitted to the room the mark leaves, and where not even its shortest form fits
    // there, the mark gives way and the number takes the whole room (the owner, 2026-12-29). A number is never cut.
    function besideMark(item, popup, room, markWidth, metrics) {
        const beside = rowValue(item, popup, room, metrics);
        if (markWidth <= 0 || room > 0 && metrics.advanceWidth(beside) <= room + 0.01)
            return {
                text: beside,
                marked: true
            };
        return {
            text: rowValue(item, popup, room + markWidth, metrics),
            marked: room + markWidth <= 0
        };
    }

    // A measured point's number, or its position on the pattern's axis: `text`, its item's display format, except outside
    // 0.001 to 1000, where it keeps the six digits a field shows and not a table's three: 40094.5 and 40126.4 µs are two
    // points, not 40100 twice. A column of such numbers is as wide as they are, and they are never shortened to it.
    function measured(text, value) {
        const size = Math.abs(value);
        return text === "" || size === 0 || !isFinite(size) || size >= 0.001 && size < 1000 ? text : ApplicationInfo.numberPresentation(ApplicationInfo.NumberInput, value, undefined, undefined, undefined);
    }

    // A measured intensity and its s.u.: up to six significant digits, whatever its size; hovering shows them all. A
    // round number takes no zeros it does not need (1, not 1.00).
    function sixDigits(value) {
        const text = ApplicationInfo.numberPresentation(ApplicationInfo.NumberInput, value, undefined, undefined, undefined);
        const whole = plainFull(value);
        return text !== "" && numberOf(text) === value && whole.length < text.length ? whole : text;
    }

    // `value` with `digits` significant digits times a power of ten, unless it rounds to 0.0001 or more: the limit is that of
    // the number shown, 0.0001 and never 1×10⁻⁴.
    function roundedPower(value, digits) {
        return staysPlain(value.toPrecision(digits)) ? plainDigits(value, digits) : poweredDigits(value, digits);
    }

    // `value` with `digits` significant digits times a power of ten, as the app writes one (5.1×10⁻⁶).
    function poweredDigits(value, digits) {
        const text = exponent(value, digits);
        const parts = /^(.*)[eE]([-+]?)0*([0-9]+)$/.exec(text);
        if (parts === null)
            return text;
        // The mantissa keeps `digits` digits: 1.0×10⁴, never 1×10⁴, for a number asked for two.
        const shown = parts[1].replace(/[^0-9]/g, "").length;
        if (shown < digits)
            parts[1] += (parts[1].includes(".") ? "" : ".") + "0".repeat(digits - shown);
        const raised = parts[3].split("").map(digit => "⁰¹²³⁴⁵⁶⁷⁸⁹"[Number(digit)]).join("");
        return parts[1] + "×10" + (parts[2] === "-" ? "⁻" : "") + raised;
    }

    // `value` rounded to `digits` significant digits, in plain decimals.
    function plainDigits(value, digits) {
        const rounded = Number(value.toPrecision(digits));
        const place = Math.floor(Math.log10(Math.abs(rounded)));
        return rounded.toFixed(Math.min(100, Math.max(0, digits - 1 - place)));
    }

    // The number a shown text stands for: without its s.u. and its unit sign, its power of ten read.
    function numberOf(text, named = false) {
        const digits = "⁰¹²³⁴⁵⁶⁷⁸⁹";
        return Number(withoutUncertainty(split(String(text).trim(), named).number).replace(/−/g, "-").replace(/×10(⁻?)([⁰¹²³⁴⁵⁶⁷⁸⁹]+)$/, (all, sign, power) => "e" + (sign !== "" ? "-" : "") + Array.from(power, digit => digits.indexOf(digit)).join("")));
    }

    // A parameter's value as a table cell shows it while it is not edited (the owner, 2026-11-22 and
    // 2026-12-10): as the project file spells it, unless the file writes no s.u. to give its digits and more than
    // `digits` significant ones, as for a value tied to a fitted one; then rounded, by its s.u. where it has one. The popup, the hover text and the editor keep every digit.
    function shown(item, digits) {
        if (item === null)
            return "";
        const uncertainty = item.hasUncertainty ? item.uncertainty : 0;
        return item.fileValue !== "" && (item.fileSu !== "" && !item.suUndefined || significantDigitsOf(item.fileValue) <= digits) ? item.fileValue : parameter(item.value, uncertainty, digits);
    }

    // Whether `text`, what a cell or a field shows for `item`, is another number than the one stored. A fraction and a size
    // shown as ∞ stand for their number whole.
    function hidesDigits(item, text) {
        if (item === null || !/[0-9]/.test(text) || text.indexOf("/") >= 0)
            return false;
        return numberOf(text) !== item.value;
    }

    // `value` and its uncertainty `error` rounded by the open project's rule: the `value`, `su` and `bracket`
    // texts, or null without a project or a usable uncertainty. Reading the rule redraws the cells it changes.
    function ruled(value, error) {
        return ApplicationInfo.numberPresentation(ApplicationInfo.NumberRuled, value, error, undefined, undefined);
    }

    // `value` rounded by its uncertainty `error` and to the cell, as the comment at the top says.
    function rounded(value, error, width, digits) {
        return ApplicationInfo.numberPresentation(ApplicationInfo.NumberRounded, value, error, width, digits);
    }

    // An uncertainty as the error column shows it, beside its `parameterValue`, by the rule above.
    // How many significant digits a written number has (0.00450485: 6; 12.30: 4; 1.5e-3: 2).
    function significantDigitsOf(text) {
        const mantissa = String(text).trim().replace(/^[-+−]/, "").split(/[eE×(]/)[0].replace(".", "");
        const digits = mantissa.replace(/^0+/, "");
        return digits.length;
    }

    function error(value, width, parameterValue) {
        return ApplicationInfo.numberPresentation(ApplicationInfo.NumberError, value, width, parameterValue, undefined);
    }

    // A positive `value` written in units of 10^power with three decimals, from its decimal digits: for an
    // uncertainty so far from its value that scaling the number overflows (1e-288 beside 1e-309) or writes
    // itself with an exponent (1e30 beside 1e6), which would leave or garble the value's exponent.
    function sharedExponent(value, power) {
        return ApplicationInfo.numberPresentation(ApplicationInfo.NumberSharedExponent, value, power, undefined, undefined);
    }

    // A number with no uncertainty (a range end, a reflection's position), rounded as a parameter without the
    // scientific notation.
    function plain(value, width) {
        return ApplicationInfo.numberPresentation(ApplicationInfo.NumberPlain, value, width, undefined, undefined);
    }

    // How an axis writes its ticks: all plainly, or all with a power of ten when that makes the longest label shorter
    // (25000 to 100000, 1×10⁸ to 3×10⁸), trailing zeros dropped, with the fewest digits that write every tick exactly, or
    // else tell neighbours apart. `shared` is not used.
    function axisFormat(ticks, shared) {
        return ApplicationInfo.numberPresentation(ApplicationInfo.NumberAxisFormat, ticks, shared, undefined, undefined);
    }

    // One tick of an axis written by `format` (axisFormat).
    function axisTick(value, format) {
        return ApplicationInfo.numberPresentation(ApplicationInfo.NumberAxisTick, value, format, undefined, undefined);
    }

    // The round tick step for an axis from `low` to `high`, `pixels` long, whose labels in `font` leave a gap between
    // neighbours (their widths along a horizontal axis, their height along a vertical one), nearest `count` ticks.
    function axisStep(low, high, count, pixels, font, horizontal) {
        return ApplicationInfo.numberPresentation(ApplicationInfo.NumberAxisStep, [low, high, count], pixels, font, horizontal);
    }

    // A plain decimal text as its sign, its digits from the first significant one and that digit's power of ten, and
    // whether it is a whole number; null for a zero or a text that is not a plain decimal number.
    function decimal(text) {
        return ApplicationInfo.numberPresentation(ApplicationInfo.NumberDecimal, text, undefined, undefined, undefined);
    }

    // A number's text by the rule for numbers, without an uncertainty (`4680`, `8.4×10⁻⁶`). A text that is not a number is
    // returned as it is. With `fixedDecimals`, for a statistic or an axis tick, it keeps the zeros it ends with.
    function compact(text, fixedDecimals) {
        return ApplicationInfo.numberPresentation(ApplicationInfo.NumberCompact, text, fixedDecimals === true, undefined, undefined);
    }

    // The written value/SU pair, retaining its meaningful last digit and all
    // explicit exact digits when a control needs a scientific spelling.
    function writtenNarrow(text, su) {
        return ApplicationInfo.numberPresentation(ApplicationInfo.NumberWrittenNarrow, text, su, undefined, undefined);
    }

    // How many significant digits an s.u. the project's rule wrote has: two under iucr_99, and under iucr_19 from 10
    // to 19 (a first digit 1); one otherwise. A whole number's text alone cannot say (`200000` is 2e5 or 2.0e5).
    function suDigits(su) {
        return ApplicationInfo.numberPresentation(ApplicationInfo.NumberSuDigits, su, undefined, undefined, undefined);
    }

    // How many significant digits a value the rule rounded beside its s.u. has (both texts from ruled): down to the
    // s.u.'s last digit, or the s.u.'s own count for a value too small to reach that digit, which keeps as many of its
    // own.
    function ruledDigits(value, su) {
        return ApplicationInfo.numberPresentation(ApplicationInfo.NumberRuledDigits, value, su, undefined, undefined);
    }

    // The same text as parameter: a cell's width never changes how a number is written.
    function narrowParameter(value, error, digits) {
        return ApplicationInfo.numberPresentation(ApplicationInfo.NumberNarrowParameter, value, error, digits, undefined);
    }

    // An uncertainty's own exponent can provide a shorter fitting hint than its value's exponent.
    function ownUncertainty(value, parameterValue) {
        return ApplicationInfo.numberPresentation(ApplicationInfo.NumberOwnUncertainty, value, parameterValue, undefined, undefined);
    }

    // `value` in exponent form with `digits` significant digits, without trailing zeros in its mantissa.
    function exponent(value, digits) {
        return ApplicationInfo.numberPresentation(ApplicationInfo.NumberExponent, value, digits, undefined, undefined);
    }
}
