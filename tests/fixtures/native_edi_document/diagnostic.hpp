#pragma once

#include <cstdint>
#include <functional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Structured, surface-renderable validation diagnostics. The engine
// owns validation; surfaces (edi / CLI / app) *render* these, never re-validate. A Diagnostic
// carries a stable catalogue `code`, a `severity`, a `path` (a dictionary uid, or "" when not
// bound to one parameter — never a raw tag), a rendered English `message`, the structured `params`
// a surface can re-render/localize from, and a `source` provenance ("<file>:<line>" or a logical
// origin).

namespace crysta {

// Version of the diagnostic-code catalogue. Append-only: a code is never renumbered or removed
// (deprecate, don't reuse); bump when codes are added. Exposed so a surface can pin the contract.
inline constexpr int DIAGNOSTIC_CATALOGUE_VERSION = 25;

enum class Severity : std::uint8_t { Error, Warning, Info };

// Lowercase name of a severity ("error" | "warning" | "info").
std::string_view severity_name(Severity severity);

struct Diagnostic {
    std::string code;                     // stable dotted mnemonic
    Severity severity = Severity::Error;  // from the catalogue
    std::string path;                     // dictionary uid, or "" (never a raw tag)
    std::string message;                  // English, rendered from template + params
    std::vector<std::pair<std::string, std::string>> params;  // structured substitutions (i18n)
    std::string source;  // "<file>:<line>" or a logical origin
};

// Build a diagnostic from a catalogue `code`: looks up its severity + message template and renders
// the message from `params`. The single factory the tier validators use, so severity and message
// text are never duplicated at call sites. Throws std::logic_error on an unknown code (internal
// bug).
Diagnostic make_diagnostic(const std::string& code, std::string path,
                           std::vector<std::pair<std::string, std::string>> params,
                           std::string source = "");

// The full set of catalogue codes (stable; for the stability gate + surface enumeration).
std::vector<std::string> diagnostic_codes();

// One catalogue entry exposed to surfaces: the stable code, its severity, and its tier (1 syntax /
// 2 schema / 3 domain).
struct DiagnosticCatalogueEntry {
    std::string code;
    Severity severity = Severity::Error;
    int tier = 0;
    std::string message_template;  // the brace-templated English message ({key} placeholders)
};

// The full diagnostic-code catalogue (stable; append-only). The versioned contract a surface pins.
std::vector<DiagnosticCatalogueEntry> diagnostic_catalogue();

// The tier of a catalogue code (1 syntax / 2 schema / 3 domain), or 0 for an unknown code. Total
// and non-throwing (unlike make_diagnostic's lookup), so an exception translator can classify a
// collect-all diagnostic's family without risking a throw.
int diagnostic_tier(const std::string& code);

// A non-fatal diagnostic raised by a strict loader itself, outside a collect-all validation run
// (a migration the load performs and must say it performed). It goes to the installed
// sink; the default sink writes "<severity> <code>: <message>" to stderr, and the Python module
// installs one that issues a Python warning carrying the code.
using DiagnosticSink = std::function<void(const Diagnostic&)>;
void set_diagnostic_sink(DiagnosticSink sink);
void emit_diagnostic(const Diagnostic& diagnostic);

// While one lives, this thread emits no diagnostic: a save reading its own staged project back
// must not report again what the project's load reported.
class SilencedDiagnostics {
   public:
    SilencedDiagnostics();
    ~SilencedDiagnostics();
    SilencedDiagnostics(const SilencedDiagnostics&) = delete;
    SilencedDiagnostics& operator=(const SilencedDiagnostics&) = delete;
    SilencedDiagnostics(SilencedDiagnostics&&) = delete;
    SilencedDiagnostics& operator=(SilencedDiagnostics&&) = delete;
};

// While one lives, this thread emits each diagnostic of the given codes once: a repeat with the
// same code and message is dropped. A scan fits file after file, and each fit would otherwise
// report the same zero start again. One inside another keeps to both: the inner one
// does not bring back what the outer one has already seen.
class DiagnosticsOnce {
   public:
    explicit DiagnosticsOnce(std::vector<std::string> codes);
    ~DiagnosticsOnce();
    DiagnosticsOnce(const DiagnosticsOnce&) = delete;
    DiagnosticsOnce& operator=(const DiagnosticsOnce&) = delete;
    DiagnosticsOnce(DiagnosticsOnce&&) = delete;
    DiagnosticsOnce& operator=(DiagnosticsOnce&&) = delete;

    // Whether `diagnostic` is to be emitted, recording it when it is one of the codes.
    bool admit(const Diagnostic& diagnostic);

   private:
    std::vector<std::string> codes_;
    std::vector<std::pair<std::string, std::string>> seen_;
    DiagnosticsOnce* outer_;
};

// The warnings a calculation gives about its own state. A fit calculates several times (its start,
// its descents, the final pattern, a save), and says each of them once.
std::vector<std::string> calculation_warnings();
// What such a warning is about: its code, experiment, kind and the reflections it names, without
// the values it quotes. Two calculations whose values differ by rounding alone warn of the same.
std::string calculation_warning_subject(const Diagnostic& warning);

// While one lives, this thread works on the named point of a scan. A diagnostic whose template has
// `{point}` says so, since every point of a scan has the same experiment name.
class DiagnosticPoint {
   public:
    explicit DiagnosticPoint(const std::string& point);
    ~DiagnosticPoint();
    DiagnosticPoint(const DiagnosticPoint&) = delete;
    DiagnosticPoint& operator=(const DiagnosticPoint&) = delete;
    DiagnosticPoint(DiagnosticPoint&&) = delete;
    DiagnosticPoint& operator=(DiagnosticPoint&&) = delete;

   private:
    std::string outer_;
};
// ", scan point '<name>'" inside a DiagnosticPoint, empty outside.
std::string diagnostic_point();

// While one lives, this thread's diagnostics are kept instead of emitted, for its owner to emit on
// another thread in a known order (a parallel scan reports each file's in file order).
class CapturedDiagnostics {
   public:
    CapturedDiagnostics();
    ~CapturedDiagnostics();
    CapturedDiagnostics(const CapturedDiagnostics&) = delete;
    CapturedDiagnostics& operator=(const CapturedDiagnostics&) = delete;
    CapturedDiagnostics(CapturedDiagnostics&&) = delete;
    CapturedDiagnostics& operator=(CapturedDiagnostics&&) = delete;

    std::vector<Diagnostic> take() { return std::move(kept_); }

   private:
    friend void emit_diagnostic(const Diagnostic& diagnostic);
    std::vector<Diagnostic> kept_;
    CapturedDiagnostics* outer_;
};

// A strict-load failure carrying the collect-all diagnostics. IS-A std::invalid_argument so it
// maps to Python ValueError (back-compat: existing bad-input callers keep catching ValueError),
// while carrying the structured diagnostics via diagnostics().
class validation_error : public std::invalid_argument {
   public:
    explicit validation_error(std::vector<Diagnostic> diagnostics);
    // The same diagnostics under a caller's message that says where they came from.
    validation_error(std::vector<Diagnostic> diagnostics, const std::string& message);
    const std::vector<Diagnostic>& diagnostics() const noexcept { return diagnostics_; }

   private:
    std::vector<Diagnostic> diagnostics_;
};

// Throws `error` again under `message`, a caller's text that places it (a file, block or
// declaration). It keeps its type: a validation_error keeps its diagnostics, an ExpressionError
// its token and column, and any other std::invalid_argument stays a plain one.
[[noreturn]] void rethrow_placed(const std::invalid_argument& error, const std::string& message);

}  // namespace crysta
