// SPDX-License-Identifier: BSD-3-Clause
#include "block_text.hpp"

#include <QMetaMethod>
#include <QPointer>

#include <exception>

#include "edi/display.hpp"
#include "edi/io.hpp"

namespace edi_app {

BlockText::BlockText(Source source, QObject* parent, File file, Fixed fixed, Source discovery)
    : QObject(parent),
      source_(std::move(source)),
      file_(std::move(file)),
      fixed_(std::move(fixed)),
      discovery_(std::move(discovery)) {}

QString BlockText::file() const {
    const QPointer<const BlockText> receiver(this);
    const auto publication = notification_publication_;
    const QString value = file_ ? QString::fromStdString(file_()) : QString();
    if (receiver && notification_publication_ == publication && !observed_file_) observed_file_ = value;
    return value;
}

QString BlockText::inputText() const {
    const QPointer<const BlockText> receiver(this);
    const auto publication = notification_publication_;
    compute();
    const QString value = error_.isEmpty() ? QString::fromStdString(inputCategories(text_.toStdString())) : QString();
    if (receiver && notification_publication_ == publication && !observed_input_) observed_input_ = value;
    return value;
}

std::vector<std::string> BlockText::fixedOf(const std::string& block) const {
    return fixed_ ? fixed_(block) : std::vector<std::string>{};
}

std::string BlockText::inputCategories(const std::string& text) const {
    // Each block of a file of several by itself, with its own fixed categories, cut where the reader cuts it.
    const std::vector<std::string> sections = edi::data_block_sections(text);
    if (sections.size() < 2) return edi::input_categories_text(text, fixedOf({}));
    std::string joined;
    for (const std::string& section : sections) {
        const std::vector<std::string> names = edi::data_block_names(section);
        joined += edi::input_categories_text(section, fixedOf(names.empty() ? std::string() : names.front()));
    }
    return joined;
}

QString BlockText::withOutputs(const QString& edited) const {
    compute();
    const std::string text = edited.toStdString();
    const std::string held = text_.toStdString();
    // The held file decides: a file of several blocks gets each block's outputs back in that block, whatever the edit
    // left of the others.
    if (edi::data_block_sections(held).size() < 2)
        return QString::fromStdString(edi::with_output_categories(text, held, fixedOf({})));
    std::string joined;
    for (const std::string& section : edi::data_block_sections(text)) {
        const std::vector<std::string> names = edi::data_block_names(section);
        const std::string block = names.empty() ? std::string() : names.front();
        joined += edi::with_output_categories(section, block.empty() ? std::string() : edi::block_section(held, block),
                                              fixedOf(block));
    }
    return QString::fromStdString(joined);
}

std::string BlockText::blockText() const {
    std::string text = this->text().toStdString();
    if (!block_ || edi::data_block_names(text).size() < 2) return text;
    return edi::block_section(text, block_());
}

std::string BlockText::withBlockText(const std::string& section) const {
    const std::string text = this->text().toStdString();
    if (!block_ || edi::data_block_names(text).size() < 2) return section;
    return edi::with_block_section(text, block_(), section);
}

QString BlockText::discoveryText() const {
    if ((valid_ && error_.isEmpty()) || !discovery_) {
        return QString::fromStdString(blockText());
    }
    try {
        return QString::fromStdString(discovery_());
    } catch (const std::exception&) {
        return {};
    }
}

QString BlockText::text() const {
    compute();
    return text_;
}

QString BlockText::error() const {
    compute();
    return error_;
}

void BlockText::invalidate() {
    const QPointer<BlockText> receiver(this);
    quint64 publication = ++notification_publication_;
    const auto current = [&] { return receiver && receiver->notification_publication_ == publication; };
    const bool watchFile = isSignalConnected(QMetaMethod::fromSignal(&BlockText::fileChanged));
    const bool watchInput = isSignalConnected(QMetaMethod::fromSignal(&BlockText::inputTextChanged));
    valid_ = false;
    const bool watchText = isSignalConnected(QMetaMethod::fromSignal(&BlockText::textChanged));
    const bool watchError = isSignalConnected(QMetaMethod::fromSignal(&BlockText::errorChanged));
    if (!watchFile && !watchInput && !watchText && !watchError) return;
    const QString text = text_;
    const QString error = error_;
    if (watchText || watchError || watchInput) {
        compute();
        if (!receiver) return;
        // The original computation may itself reenter before committing its result.
        publication = ++notification_publication_;
    }
    if (text_ != text) emit textChanged();
    if (!current()) return;
    if (error_ != error) emit errorChanged();
    if (!current()) return;
    if (watchInput) {
        const auto previous = observed_input_;
        const QString next = inputText();
        if (!current()) return;
        if (!previous || *previous != next) {
            observed_input_ = next;
            emit inputTextChanged();
        }
    }
    if (!current()) return;
    if (watchFile) {
        const auto previous = observed_file_;
        const QString next = file();
        if (!current()) return;
        if (!previous || next != *previous) {
            observed_file_ = next;
            emit fileChanged();
        }
    }
}

void BlockText::compute() const {
    if (valid_) {
        return;
    }
    valid_ = true;
    try {
        // The CIF 2.0 heading a save writes first is not shown (the owner, 2026-12-18); an apply puts it back.
        text_ = QString::fromStdString(edi::without_cif2_heading(source_()));
        error_.clear();
    } catch (const std::exception& refusal) {
        text_.clear();
        error_ = QString::fromUtf8(refusal.what());
    }
}

}  // namespace edi_app
