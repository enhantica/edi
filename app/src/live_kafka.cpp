// SPDX-License-Identifier: BSD-3-Clause
#include "live_kafka.hpp"

#include <QDir>
#include <QFileInfo>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QUuid>

#include "experiment_view_model.hpp"
#include "scan_session.hpp"

#if defined(EDI_APP_KAFKA)
#include <librdkafka/rdkafka.h>
#endif

namespace edi_app {

struct ProjectViewModel::LiveKafka::Client {
#if defined(EDI_APP_KAFKA)
    rd_kafka_t* handle = nullptr;
    ~Client() {
        if (handle) rd_kafka_destroy_flags(handle, RD_KAFKA_DESTROY_F_NO_CONSUMER_CLOSE);
    }
#endif
};

ProjectViewModel::LiveKafka::LiveKafka(ProjectViewModel& owner) : owner_(owner) {
    // librdkafka does network I/O on its own threads. Polling its local queue with timeout zero
    // never waits.
    timer_.setInterval(100);
    QObject::connect(&timer_, &QTimer::timeout, &owner_, [this] { poll(); });
}

ProjectViewModel::LiveKafka::~LiveKafka() = default;

bool ProjectViewModel::liveKafkaSupported() const {
#if defined(EDI_APP_KAFKA)
    return true;
#else
    return false;
#endif
}

bool ProjectViewModel::liveKafkaActive() const { return live_kafka_ && live_kafka_->active(); }

QString ProjectViewModel::liveKafkaStatus() const {
    return live_kafka_ ? live_kafka_->status() : QString();
}

bool ProjectViewModel::startLiveKafka(ExperimentViewModel* experiment, const QString& brokers,
                                      const QString& topic) {
    if (!liveKafkaSupported() || retired_) return false;
    if (!live_kafka_) live_kafka_ = std::make_unique<LiveKafka>(*this);
    return live_kafka_->start(experiment, brokers.trimmed(), topic.trimmed());
}

void ProjectViewModel::stopLiveKafka() {
    if (live_kafka_) live_kafka_->stop();
}

bool ProjectViewModel::LiveKafka::start([[maybe_unused]] ExperimentViewModel* experiment,
                                        [[maybe_unused]] const QString& brokers,
                                        [[maybe_unused]] const QString& topic) {
#if defined(EDI_APP_KAFKA)
    if (active()) return false;
    if (owner_.experiment_models_.size() != 1 || owner_.experiment_models_.front() != experiment ||
        experiment->sampleForm() != ExperimentViewModel::Powder) {
        fail(tr("Open a project with one powder experiment to receive Kafka data"));
        return false;
    }
    if (owner_.fit_->running() || owner_.fit_->waitingForData() || owner_.pending_load_) {
        fail(tr("Wait for the current load or fit before connecting to Kafka"));
        return false;
    }
    if (const QString refusal = owner_.editReadinessRefusal(false); !refusal.isEmpty()) {
        fail(refusal);
        return false;
    }
    if (brokers.isEmpty() || topic.isEmpty()) {
        fail(tr("Enter a Kafka server and topic"));
        return false;
    }
    if (!owner_.project_->anything_to_fit()) {
        fail(tr("Select a free parameter before connecting to Kafka"));
        return false;
    }
    char error[512] = {};
    std::unique_ptr<rd_kafka_conf_t, decltype(&rd_kafka_conf_destroy)> config(
        rd_kafka_conf_new(), rd_kafka_conf_destroy);
    const auto set = [&](const char* key, const QByteArray& value) {
        return rd_kafka_conf_set(config.get(), key, value.constData(), error, sizeof(error)) ==
               RD_KAFKA_CONF_OK;
    };
    if (!set("bootstrap.servers", brokers.toUtf8()) ||
        !set("group.id",
             ("edi-live-" + QUuid::createUuid().toString(QUuid::WithoutBraces)).toUtf8()) ||
        !set("auto.offset.reset", "earliest") || !set("enable.auto.commit", "false") ||
        !set("allow.auto.create.topics", "false")) {
        fail(QString::fromUtf8(error));
        return false;
    }
    auto client = std::make_unique<Client>();
    client->handle = rd_kafka_new(RD_KAFKA_CONSUMER, config.get(), error, sizeof(error));
    if (!client->handle) {
        fail(QString::fromUtf8(error));
        return false;
    }
    config.release();
    rd_kafka_poll_set_consumer(client->handle);
    std::unique_ptr<rd_kafka_topic_partition_list_t,
                    decltype(&rd_kafka_topic_partition_list_destroy)>
        subscription(rd_kafka_topic_partition_list_new(1), rd_kafka_topic_partition_list_destroy);
    rd_kafka_topic_partition_list_add(subscription.get(), topic.toUtf8().constData(),
                                      RD_KAFKA_PARTITION_UA);
    if (const auto result = rd_kafka_subscribe(client->handle, subscription.get());
        result != RD_KAFKA_RESP_ERR_NO_ERROR) {
        fail(QString::fromUtf8(rd_kafka_err2str(result)));
        return false;
    }
    client_ = std::move(client);
    experiment_ = experiment;
    topic_ = topic;
    scan_declaration_ = ProjectViewModel::scanDeclaration(*owner_.project_);
    last_offset_ = -1;
    timer_.start();
    setStatus(tr("Connecting to Kafka…"), true);
    return true;
#else
    return false;
#endif
}

void ProjectViewModel::LiveKafka::close() noexcept {
    timer_.stop();
    client_.reset();
}

void ProjectViewModel::LiveKafka::stop() {
    if (!active()) return;
    close();
    setStatus({}, true);
}

void ProjectViewModel::LiveKafka::setStatus(const QString& status, bool activeChanged) {
    const bool statusChanged = status_ != status;
    status_ = status;
    const QPointer<ProjectViewModel> alive(&owner_);
    if (activeChanged) emit owner_.liveKafkaActiveChanged();
    if (alive && statusChanged) emit owner_.liveKafkaStatusChanged();
}

void ProjectViewModel::LiveKafka::fail(const QString& reason) {
    const bool wasActive = active();
    close();
    setStatus(tr("Kafka stopped: %1").arg(reason), wasActive);
}

void ProjectViewModel::LiveKafka::poll() {
#if defined(EDI_APP_KAFKA)
    if (!active() || owner_.fit_->running() || owner_.fit_->waitingForData() ||
        owner_.fit_->finishing() || owner_.pending_load_ ||
        !owner_.criticalEditRefusal().isEmpty())
        return;

    if (ProjectViewModel::scanDeclaration(*owner_.project_) != scan_declaration_ ||
        (last_offset_ < 0 && (!experiment_ || owner_.experiment_models_.size() != 1 ||
                              owner_.experiment_models_.front() != experiment_ ||
                              experiment_->sampleForm() != ExperimentViewModel::Powder)) ||
        (last_offset_ >= 0 && (!owner_.scan_ || owner_.project_->fitting_mode != "sequential"))) {
        fail(tr("The project's scan or experiment changed"));
        return;
    }
    if (last_offset_ < 0 && !owner_.editReadinessRefusal(false).isEmpty()) return;
    std::unique_ptr<rd_kafka_message_t, decltype(&rd_kafka_message_destroy)> message(
        rd_kafka_consumer_poll(client_->handle, 0), rd_kafka_message_destroy);
    rd_kafka_topic_partition_list_t* assigned = nullptr;
    rd_kafka_assignment(client_->handle, &assigned);
    std::unique_ptr<rd_kafka_topic_partition_list_t,
                    decltype(&rd_kafka_topic_partition_list_destroy)>
        partitions(assigned, rd_kafka_topic_partition_list_destroy);
    if (partitions && partitions->cnt > 1) {
        fail(tr("Choose a Kafka topic with one partition"));
        return;
    }
    if (!message) {
        if (last_offset_ < 0 && partitions && partitions->cnt == 1)
            setStatus(tr("Waiting for patterns on %1").arg(topic_));
        return;
    }
    if (message->err != RD_KAFKA_RESP_ERR_NO_ERROR) {
        const QString reason = QString::fromUtf8(rd_kafka_message_errstr(message.get()));
        if (message->err == RD_KAFKA_RESP_ERR__FATAL ||
            message->err == RD_KAFKA_RESP_ERR_TOPIC_AUTHORIZATION_FAILED)
            fail(reason);
        else
            setStatus(tr("Kafka: %1").arg(reason));
        return;
    }
    if (message->partition != 0) {
        fail(tr("Choose a Kafka topic with one partition"));
        return;
    }
    const qint64 offset = message->offset;
    if (offset <= last_offset_) return;
    if (!message->payload || message->len == 0) {
        fail(tr("Kafka sent an empty diffraction pattern"));
        return;
    }
    const QString name = QStringLiteral("frame-%1.dat").arg(offset, 20, 10, QLatin1Char('0'));
    const QByteArray data(static_cast<const char*>(message->payload),
                          static_cast<qsizetype>(message->len));
    message.reset();
    const QPointer<ProjectViewModel> alive(&owner_);
    try {
        fitPattern(name, data);
    } catch (const std::exception& error) {
        if (alive && active()) fail(QString::fromUtf8(error.what()));
        return;
    }
    if (!alive || !active()) return;
    last_offset_ = offset;
    setStatus(tr("Live from Kafka · %1").arg(topic_));
#endif
}

bool ProjectViewModel::LiveKafka::writePattern(const QString& path, const QByteArray& data) {
    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit())
        return true;
    fail(tr("Could not save %1: %2").arg(QFileInfo(path).fileName(), file.errorString()));
    return false;
}

void ProjectViewModel::LiveKafka::fitPattern(const QString& name, const QByteArray& data) {
    const QPointer<ProjectViewModel> alive(&owner_);
    const QTemporaryDir staging;
    if (!staging.isValid()) {
        fail(staging.errorString());
        return;
    }
    const QString staged = staging.filePath(name);
    if (!writePattern(staged, data)) return;

    try {
        edi::read_scan_dataset(staging.path().toStdString(), name.toStdString(),
                               owner_.project_->experiment().effective_beam_mode());
    } catch (const std::exception& error) {
        fail(tr("%1 could not be read: %2").arg(name, QString::fromUtf8(error.what())));
        return;
    }
    if (last_offset_ < 0) {
        const bool loaded = owner_.loadDatasetsNow(experiment_, {QUrl::fromLocalFile(staged)},
                                                   true, true, {}, true);
        if (!alive || !active()) return;
        if (!loaded || !owner_.scan_) {
            fail(owner_.lastError().isEmpty() ? tr("Could not start the scan")
                                              : owner_.lastError());
            return;
        }
        scan_declaration_ = ProjectViewModel::scanDeclaration(*owner_.project_);
    } else {
        const ProjectViewModel::PublicationScope publication(owner_);
        const QDir folder(QString::fromStdString(owner_.scan_session_->datasets().directory));
        const QString path = folder.filePath(name);
        if (QFileInfo::exists(path)) {
            fail(tr("%1 already exists in the scan").arg(name));
            return;
        }
        if (!writePattern(path, data)) return;
        owner_.followScanDeclaration(true);
        if (!alive || !active()) return;
        owner_.setModified(true);
        if (!alive || !active()) return;
    }
    owner_.fit_->sync();
    if (!alive || !active()) return;
    owner_.fit_->startWithResults(false);
    if (alive && active() && !owner_.fit_->running())
        fail(owner_.fit_->unavailableReason().isEmpty() ? tr("Could not start the fit")
                                                        : owner_.fit_->unavailableReason());
}

}  // namespace edi_app
