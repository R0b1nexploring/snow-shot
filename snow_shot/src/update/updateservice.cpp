#include "snow_shot/update/updateservice.h"

#include <QCoreApplication>
#include <QEvent>

namespace snow_shot::update {
namespace {
QString offlineDisabledMessage() {
    return QCoreApplication::translate(
        "UpdateErrors", "Automatic updates are disabled by corporate offline policy");
}
} // namespace

struct UpdateService::Impl {
    UpdateStatus status;

    Impl() {
        status.state = UpdateState::Unavailable;
        status.error = offlineDisabledMessage();
    }
};

UpdateService::UpdateService(Options options, QObject* parent)
    : QObject(parent), m_impl(std::make_unique<Impl>()) {
    Q_UNUSED(options);
    setObjectName(QStringLiteral("snowShotUpdateService"));
}

UpdateService::~UpdateService() {
    QObject::disconnect(this, nullptr, nullptr, nullptr);
    m_impl.reset();
}

bool UpdateService::event(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        m_impl->status.error = offlineDisabledMessage();
        emit statusChanged();
    }
    return QObject::event(event);
}

const UpdateStatus& UpdateService::status() const {
    return m_impl->status;
}

UpdateCapabilities UpdateService::capabilities() const {
    return {false, false, false};
}

void UpdateService::setHandoffApproval(QObject* context, std::function<bool()> approval) {
    Q_UNUSED(context);
    Q_UNUSED(approval);
}

void UpdateService::setHandoffValidation(QObject* context, std::function<bool()> validation) {
    Q_UNUSED(context);
    Q_UNUSED(validation);
}

bool UpdateService::managedByStore() const {
    return false;
}

bool UpdateService::busy() const {
    return false;
}

bool UpdateService::canCheck() const {
    return false;
}

bool UpdateService::canCancel() const {
    return false;
}

bool UpdateService::installsOnQuit() const {
    return false;
}

bool UpdateService::handoffPending() const {
    return false;
}

void UpdateService::start() {}

void UpdateService::setMode(const QString& mode) {
    Q_UNUSED(mode);
}

void UpdateService::setSystemProxy(bool enabled) {
    Q_UNUSED(enabled);
}

void UpdateService::setProxyConfiguration(const QString& mode, const QString& address) {
    Q_UNUSED(mode);
    Q_UNUSED(address);
}

void UpdateService::setProgressAppearance(const QJsonObject& appearance) {
    Q_UNUSED(appearance);
}

void UpdateService::check(bool manual) {
    Q_UNUSED(manual);
    emit operationFinished(QStringLiteral("check"), QStringLiteral("unsupported"));
}

void UpdateService::download() {
    emit operationFinished(QStringLiteral("download"), QStringLiteral("unsupported"));
}

void UpdateService::cancel() {}

void UpdateService::requestRestart() {}

void UpdateService::beginApply() {
    emit operationFinished(QStringLiteral("apply"), QStringLiteral("unsupported"));
}

void UpdateService::applyAtStartup() {
    emit operationFinished(QStringLiteral("apply"), QStringLiteral("unsupported"));
}

bool UpdateService::acceptsRelaunchArguments(const QStringList& arguments) const {
    Q_UNUSED(arguments);
    return false;
}

bool UpdateService::setRelaunchArguments(const QStringList& arguments) {
    Q_UNUSED(arguments);
    return false;
}

void UpdateService::clearRelaunchArguments() {}

void UpdateService::reportBlocked(const QString& reason) {
    m_impl->status.error = reason;
    emit statusChanged();
}

} // namespace snow_shot::update
