// SPDX-License-Identifier: BSD-3-Clause
#include "option_list_model.hpp"

#include <QPointer>
#include <cstddef>
#include <stdexcept>

#include "edi/display.hpp"
#include "label_registry.hpp"

namespace edi_app {

OptionListModel::OptionListModel(QObject* parent) : QAbstractListModel(parent) {}

void OptionListModel::setOptions(const std::vector<std::string>& tokens, const std::string& default_token,
                                 const std::vector<std::string>& labels, const std::vector<std::string>& short_forms) {
    QStringList next;
    QStringList next_labels;
    QStringList next_short_forms;
    for (std::size_t index = 0; index < tokens.size(); ++index) {
        next.append(QString::fromStdString(tokens[index]));
        next_labels.append(QString::fromStdString(index < labels.size() ? labels[index] : tokens[index]));
        next_short_forms.append(index < short_forms.size() ? QString::fromStdString(short_forms[index]) : QString());
    }
    const QString next_default = default_token.empty() ? next.value(0) : QString::fromStdString(default_token);
    if (next == tokens_ && next_labels == labels_ && next_short_forms == short_forms_ &&
        next_default == default_token_) {
        return;
    }
    const bool count_changed = next.size() != tokens_.size();
    const QPointer<OptionListModel> self(this);
    beginResetModel();  // an option set changes only when the block's type does
    if (!self) return;
    tokens_ = next;
    labels_ = next_labels;
    short_forms_ = next_short_forms;
    default_token_ = next_default;
    endResetModel();
    if (!self) return;
    ++revision_;
    emit revisionChanged();
    if (!self) return;
    if (count_changed) {
        emit countChanged();
    }
}

void OptionListModel::setItemOptions(const std::string& uid, const std::vector<std::string>& tokens,
                                     const std::string& default_token) {
    std::vector<std::string> labels;
    std::vector<std::string> short_forms;
    labels.reserve(tokens.size());
    short_forms.reserve(tokens.size());
    const QString key_prefix = QString::fromStdString(uid + "=");
    for (const std::string& token : tokens) {
        try {
            labels.push_back(edi::shown_option_label(uid, token));
        } catch (const std::invalid_argument&) {
            labels.push_back(token);
        }
        const LabelForms* forms = find_label_forms(key_prefix + QString::fromStdString(token));
        short_forms.push_back(forms != nullptr ? forms->short_text.toStdString() : std::string());
    }
    setOptions(tokens, default_token, labels, short_forms);
}

void OptionListModel::setDisabledTokens(const QStringList& tokens) {
    if (tokens == disabled_) {
        return;
    }
    const QPointer<OptionListModel> self(this);
    disabled_ = tokens;
    if (!tokens_.isEmpty()) {
        emit dataChanged(index(0), index(static_cast<int>(tokens_.size()) - 1), {EnabledRole});
        if (!self) return;
    }
    ++revision_;
    emit revisionChanged();
}

int OptionListModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(tokens_.size());
}

QVariant OptionListModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() >= tokens_.size()) {
        return {};
    }
    const QString& token = tokens_.at(index.row());
    switch (role) {
        case TokenRole: return token;
        case LabelRole:
        case Qt::DisplayRole: return labels_.value(index.row(), token);
        case IsDefaultRole: return token == default_token_;
        case EnabledRole: return !disabled_.contains(token);
        default: return {};
    }
}

QHash<int, QByteArray> OptionListModel::roleNames() const {
    return {{TokenRole, "token"}, {LabelRole, "label"}, {IsDefaultRole, "isDefault"}, {EnabledRole, "enabled"}};
}

}  // namespace edi_app
