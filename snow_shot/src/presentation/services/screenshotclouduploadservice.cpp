#include "snow_shot/presentation/screenshotclouduploadservice.h"
#include "snow_shot/presentation/screenshotencodingsettings.h"
#include "snow_shot/runtime/runtimeactivitytracker.h"
#include "snow_shot/storage/settingsadapters.h"

#include <QTimer>

#include <utility>

struct ScreenshotCloudUploadJob::Impl {
    snow_shot::runtime::RuntimeActivityLease activity =
        snow_shot::runtime::RuntimeActivityTracker::shared().acquire();
    std::shared_ptr<ScreenshotExportArtifact> artifact;
    bool terminal = false;
    bool cancelSourceOnAbort = true;
};

ScreenshotCloudUploadJob::ScreenshotCloudUploadJob(
    std::shared_ptr<ScreenshotExportArtifact> artifact, snow_shot::CloudUploadConfiguration config,
    ScreenshotCloudUploadOptions options, QObject* parent)
    : QObject(parent), m_impl(std::make_unique<Impl>()) {
    Q_UNUSED(config);
    Q_UNUSED(options);
    m_impl->artifact = std::move(artifact);
    QTimer::singleShot(0, this, &ScreenshotCloudUploadJob::prepare);
}

ScreenshotCloudUploadJob::~ScreenshotCloudUploadJob() {
    m_impl->terminal = true;
    if (m_impl->artifact && m_impl->cancelSourceOnAbort) {
        m_impl->artifact->cancel();
    }
}

QString ScreenshotCloudUploadJob::preparedPath() const {
    return {};
}

void ScreenshotCloudUploadJob::cancel() {
    if (m_impl->terminal) {
        return;
    }
    if (m_impl->artifact && m_impl->cancelSourceOnAbort) {
        m_impl->artifact->cancel();
    }
    complete({ScreenshotCloudUploadResult::Status::Cancelled, {}, {}});
}

void ScreenshotCloudUploadJob::complete(ScreenshotCloudUploadResult result) {
    if (std::exchange(m_impl->terminal, true)) {
        return;
    }
    const auto activity = std::move(m_impl->activity);
    m_impl->artifact.reset();
    const QPointer<ScreenshotCloudUploadJob> guard(this);
    emit finished(result);
    if (guard) {
        guard->deleteLater();
    }
}

void ScreenshotCloudUploadJob::prepare() {
    if (m_impl->terminal) {
        return;
    }
    complete({ScreenshotCloudUploadResult::Status::Failed,
              {},
              tr("Cloud upload is disabled by corporate offline policy")});
}

void ScreenshotCloudUploadJob::readyToUpload() {
    if (m_impl->terminal) {
        return;
    }
    complete({ScreenshotCloudUploadResult::Status::Failed,
              {},
              tr("Cloud upload is disabled by corporate offline policy")});
}

void ScreenshotCloudUploadJob::upload(const QByteArray& hash) {
    Q_UNUSED(hash);
    if (m_impl->terminal) {
        return;
    }
    complete({ScreenshotCloudUploadResult::Status::Failed,
              {},
              tr("Cloud upload is disabled by corporate offline policy")});
}

ScreenshotCloudUploadJob*
ScreenshotCloudUploadService::upload(std::shared_ptr<ScreenshotExportArtifact> artifact,
                                     snow_shot::CloudUploadConfiguration config,
                                     ScreenshotCloudUploadOptions options, QObject* receiver,
                                     Completion completion, bool cancelSourceOnAbort) {
    if (!receiver) {
        return nullptr;
    }
    auto* job = new ScreenshotCloudUploadJob(std::move(artifact), std::move(config),
                                             std::move(options), receiver);
    job->m_impl->cancelSourceOnAbort = cancelSourceOnAbort;
    if (completion) {
        QObject::connect(job, &ScreenshotCloudUploadJob::finished, receiver, std::move(completion));
    }
    return job;
}

ScreenshotCloudUploadJob* ScreenshotCloudUploadService::uploadEncoded(
    ScreenshotEncodedExport file, snow_shot::CloudUploadConfiguration config,
    ScreenshotCloudUploadOptions options, QObject* receiver) {
    if (!receiver || !file.available()) {
        return nullptr;
    }
    return new ScreenshotCloudUploadJob({}, std::move(config), std::move(options), receiver);
}

ScreenshotCloudUploadOptions ScreenshotCloudUploadService::currentOptions() {
    const snow_shot::storage::ScreenshotSettings settings;
    return {ScreenshotImageFileService::formatForKey(settings.imageFormat()),
            snow_shot::presentation::screenshotEncodingOptions(settings),
            ScreenshotPdfOptions{screenshot_pdf::pageSizeForKey(settings.pdfPageSize())},
            settings.autoSaveFilenameFormat()};
}

std::optional<snow_shot::CloudUploadConfiguration> ScreenshotCloudUploadService::configuration() {
    return std::nullopt;
}
