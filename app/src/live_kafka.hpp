// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_LIVE_KAFKA_HPP
#define EDI_APP_LIVE_KAFKA_HPP

#include <QPointer>
#include <QString>
#include <QTimer>
#include <memory>

#include "project_view_model.hpp"

namespace edi_app {

class ProjectViewModel::LiveKafka {
   public:
    explicit LiveKafka(ProjectViewModel& owner);
    ~LiveKafka();

    bool active() const { return timer_.isActive(); }
    const QString& status() const { return status_; }
    bool start(ExperimentViewModel* experiment, const QString& brokers, const QString& topic);
    void stop();
    void close() noexcept;

   private:
    void poll();
    void setStatus(const QString& status, bool activeChanged = false);
    void fail(const QString& reason);
    bool writePattern(const QString& path, const QByteArray& data);
    void fitPattern(const QString& name, const QByteArray& data);

    struct Client;
    std::unique_ptr<Client> client_;
    ProjectViewModel& owner_;
    QTimer timer_;
    QPointer<ExperimentViewModel> experiment_;
    QString topic_;
    QString status_;
    std::string scan_declaration_;
    qint64 last_offset_ = -1;
};

}  // namespace edi_app

#endif  // EDI_APP_LIVE_KAFKA_HPP
