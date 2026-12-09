// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_BLOCK_TEXT_HPP
#define EDI_APP_BLOCK_TEXT_HPP

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace edi_app {

// A block's `.edi` text: what a save writes, from the core's block_edi_text. Computed on the first
// read, so a Text tab nobody opened costs nothing; a writer refusal is shown as `error`, never as
// an empty or stale text.
class BlockText : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("A BlockText belongs to a block")
    Q_PROPERTY(QString text READ text NOTIFY textChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    // The project file the text is, relative to the project folder, which a Text tab's apply replaces
    // (ProjectViewModel::applyText); empty for a text no apply writes. A rename changes it with the text.
    Q_PROPERTY(QString file READ file NOTIFY fileChanged)
    // The text with only its input categories (the Text tab's Editable).
    Q_PROPERTY(QString inputText READ inputText NOTIFY inputTextChanged)

   public:
    using Source = std::function<std::string()>;  // throws the writer's refusal
    using File = std::function<std::string()>;
    // A block's input categories the user may not edit now (edi::fixed_categories), shown as its outputs are: for the
    // block named, each block of a file of several by its own (ADR-0129); an empty name is a one-block file's.
    using Fixed = std::function<std::vector<std::string>(const std::string& block)>;
    // `discovery` is the file as a save writes it without calculating (discoveryText).
    BlockText(Source source, QObject* parent, File file = {}, Fixed fixed = {}, Source discovery = {});

    QString text() const;
    QString error() const;
    QString file() const;
    QString inputText() const;
    // What finds the block's generated groups: the text when it is made already, else the file as a save writes it
    // without calculating, so finding them never runs a calculation (what only a calculation writes joins once the
    // text is made). Empty when the save refuses.
    QString discoveryText() const;
    // An edit of inputText with the text's output categories after it: what an apply writes. In a file of several
    // datasets each block keeps its own outputs and fixed categories.
    Q_INVOKABLE QString withOutputs(const QString& edited) const;
    // A dataset saved with others in one file (ADR-0129): its block's name. The Text tab still shows and applies the
    // whole file; finding and editing the generated categories reads and writes this block only.
    void setBlock(File block) { block_ = std::move(block); }
    // The block's own part of the text (the whole text for a file of one block).
    std::string blockText() const;
    // The whole text with the block's part replaced by `section`.
    std::string withBlockText(const std::string& section) const;
    // The project changed. Nobody shows the text: the next read computes it. A Text tab shows it:
    // recompute now and signal only the value that changed, so an edit in another block leaves
    // this one's readers alone.
    void invalidate();

   signals:
    void textChanged();
    void errorChanged();
    void fileChanged();
    void inputTextChanged();

   private:
    void compute() const;

    Source source_;
    File file_;
    Fixed fixed_;
    std::vector<std::string> fixedOf(const std::string& block) const;
    std::string inputCategories(const std::string& text) const;
    Source discovery_;
    File block_;
    mutable std::optional<QString> observed_file_;
    mutable std::optional<QString> observed_input_;
    quint64 notification_publication_ = 0;
    mutable bool valid_ = false;
    mutable QString text_;
    mutable QString error_;
};

}  // namespace edi_app

#endif  // EDI_APP_BLOCK_TEXT_HPP
