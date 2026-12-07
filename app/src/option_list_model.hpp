// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_OPTION_LIST_MODEL_HPP
#define EDI_APP_OPTION_LIST_MODEL_HPP

#include <QAbstractListModel>
#include <QStringList>
#include <QtQml/qqmlregistration.h>
#include <string>
#include <vector>

namespace edi_app {

// The options one selector offers: always the core's supported set for the block's type, never a
// list written in the app. Roles `token` (the verbatim `.edi` token),
// `label` (what the combo shows: the dictionary's name for the token, else the token), `isDefault` and `enabled`
// (false for an option the other choices rule out: shown greyed and not pickable).
class OptionListModel : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Options come from the core")
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(quint64 revision READ revision NOTIFY revisionChanged)

   public:
    enum Role { TokenRole = Qt::UserRole + 1, LabelRole, IsDefaultRole, EnabledRole };

    explicit OptionListModel(QObject* parent = nullptr);

    // Replace the options; the first is the default unless `default_token` names another, and
    // `labels`, when given, is what the combo shows for each token in order, `short_forms` what a box too narrow for
    // the label shows (empty: none).
    void setOptions(const std::vector<std::string>& tokens, const std::string& default_token = {},
                    const std::vector<std::string>& labels = {}, const std::vector<std::string>& short_forms = {});
    // The same for a selector of the `.edi` item `uid` (`peak_profile.function`): each option shows its name from crysta's
    // dictionary (edi ADR-0051), the token itself where the dictionary has none, and its short form from the label
    // registry (`uid=token`).
    void setItemOptions(const std::string& uid, const std::vector<std::string>& tokens,
                        const std::string& default_token = {});
    // The options the other choices rule out; every option is enabled otherwise.
    void setDisabledTokens(const QStringList& tokens);
    Q_INVOKABLE bool isEnabled(const QString& token) const { return !disabled_.contains(token); }
    int count() const { return static_cast<int>(tokens_.size()); }
    quint64 revision() const { return revision_; }
    Q_INVOKABLE int indexOf(const QString& token) const { return static_cast<int>(tokens_.indexOf(token)); }
    Q_INVOKABLE QString tokenAt(int row) const { return row >= 0 && row < tokens_.size() ? tokens_.at(row) : QString(); }
    // The short form of `token`'s label, empty where it has none or the token is not an option. The selector reads it
    // here, so a token that is not one dictionary option (the stop rules' pair) never reaches the dictionary.
    Q_INVOKABLE QString shortForm(const QString& token) const { return short_forms_.value(indexOf(token)); }
    // What the selector shows for `token`, the token itself where it is not an option (a read-only value as text).
    Q_INVOKABLE QString labelOf(const QString& token) const {
        const int row = indexOf(token);
        return row >= 0 && row < labels_.size() && !labels_.at(row).isEmpty() ? labels_.at(row) : token;
    }

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

   signals:
    void countChanged();
    void revisionChanged();

   private:
    QStringList tokens_;
    QStringList labels_;
    QStringList short_forms_;
    QString default_token_;
    QStringList disabled_;
    quint64 revision_ = 0;
};

}  // namespace edi_app

#endif  // EDI_APP_OPTION_LIST_MODEL_HPP
