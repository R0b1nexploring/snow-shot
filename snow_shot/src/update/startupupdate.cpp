#include "snow_shot/update/startupupdate.h"
#include "snow_shot/app/shellimagelaunch.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

namespace snow_shot::update {
namespace {
constexpr auto kSkipStartupUpdate = "--skip-startup-update";
}

UpdateService::Options defaultUpdateServiceOptions() {
    UpdateService::Options options;
    options.applicationDirectory = QCoreApplication::applicationDirPath();
    options.root = QFileInfo(options.applicationDirectory).dir().absolutePath();
    const QString identity = QString::fromLatin1(
        QCryptographicHash::hash(options.root.toUtf8(), QCryptographicHash::Sha256)
            .toHex()
            .left(24));
    options.cacheDirectory = QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation))
                                 .filePath(QStringLiteral("updates/") + identity);
    options.githubApiUrl = QUrl();
    options.giteeApiUrl = QUrl();
    return options;
}

#ifndef Q_OS_MACOS
std::optional<bool> updateTransactionPending(const QString& helperPath, const QString& root,
                                             int timeoutMilliseconds) {
    Q_UNUSED(helperPath);
    Q_UNUSED(root);
    Q_UNUSED(timeoutMilliseconds);
    // Return false (not std::nullopt) so normal startup continues without spawning any updater.
    return false;
}

bool startUpdateRecovery(const QString& helperPath, const QStringList& arguments, qint64* pid) {
    Q_UNUSED(helperPath);
    Q_UNUSED(arguments);
    if (pid != nullptr) {
        *pid = 0;
    }
    return false;
}

QString exchangeRecoveryHandoff(QIODevice* channel) {
    Q_UNUSED(channel);
    return QStringLiteral("disabled");
}
#endif

bool isStartupUpdateRelaunch(const QStringList& arguments) {
    return arguments.contains(QString::fromLatin1(kSkipStartupUpdate));
}

bool startupUpdateMayDelayLaunch(const QStringList& arguments) {
    Q_UNUSED(arguments);
    return false;
}

QStringList normalStartupArguments(QStringList arguments) {
    arguments.removeAll(QString::fromLatin1(kSkipStartupUpdate));
    return arguments;
}

QStringList startupUpdateRelaunchArguments(bool foregroundRequested,
                                           const QStringList& imagePaths) {
    return startupUpdateShellArguments(foregroundRequested,
                                       app::shellImageLaunchArguments(imagePaths));
}

QStringList startupUpdateShellArguments(bool foregroundRequested,
                                        const QStringList& fileArguments) {
    QStringList arguments;
    if (foregroundRequested)
        arguments.append(QStringLiteral("--show-main-window"));
    else if (fileArguments.isEmpty())
        arguments.append(QStringLiteral("--autostart"));
    arguments.append(fileArguments);
    arguments.append(QString::fromLatin1(kSkipStartupUpdate));
    return arguments;
}

StartupUpdateResult runStartupUpdate(UpdateService& service, const std::function<bool()>& flush,
                                     const std::function<bool()>& foregroundRequested,
                                     std::chrono::milliseconds timeout,
                                     const std::function<QStringList()>& relaunchArguments) {
    Q_UNUSED(service);
    Q_UNUSED(flush);
    Q_UNUSED(foregroundRequested);
    Q_UNUSED(timeout);
    Q_UNUSED(relaunchArguments);
    return StartupUpdateResult::ContinueStartup;
}

} // namespace snow_shot::update
