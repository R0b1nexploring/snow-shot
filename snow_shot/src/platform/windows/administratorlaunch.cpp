#include "snow_shot/platform/windows/administratorlaunch.h"
#include "snow_shot/platform/windows/autostartregistration.h"

#include <QCoreApplication>
#include <QScopedValueRollback>

#include <stdexcept>

namespace snow_shot::platform::windows {
namespace {
bool operationPending = false;

QString text(const char* source) {
    return QCoreApplication::translate("AdministratorLaunch", source);
}

AdministratorResult failure(const QString& detail) {
    return {false, false, detail};
}

QString corporateDisabledMessage() {
    return text(QT_TRANSLATE_NOOP(
        "AdministratorLaunch",
        "Administrator launch is disabled by corporate offline policy"));
}
} // namespace

QString canonicalAccountSid(const QString& accountOrSid) {
    Q_UNUSED(accountOrSid);
    return {};
}

bool sameAccountSid(const QString& left, const QString& right) {
    Q_UNUSED(left);
    Q_UNUSED(right);
    return false;
}

void reconcileStartupRunValue(const QString& usersRunKey, const QString& expectedCommand,
                              const QString& replacementCommand) {
    Q_UNUSED(usersRunKey);
    Q_UNUSED(expectedCommand);
    Q_UNUSED(replacementCommand);
}

AdministratorResult runRestartTransaction(
    const std::function<AdministratorResult(const std::function<bool()>&)>& prepare,
    const std::function<bool()>& guard, const std::function<bool()>& flush,
    const std::function<void()>& quit) {
    const auto allowed = [&guard] { return !guard || guard(); };
    if (!allowed())
        return failure(text(QT_TRANSLATE_NOOP(
            "AdministratorLaunch",
            "Finish capturing, recording, exporting, or updating before restarting")));
    const auto result = prepare([&] { return allowed() && flush() && allowed(); });
    if (result.success)
        quit();
    return result;
}

AdministratorResult runStartupTransaction(const StartupTransactionOperations& operations) {
    QString error;
    try {
        if (operations.removePrevious(&error) && operations.installRequested(&error) &&
            operations.persist(&error))
            return {true, false, {}};
    } catch (const std::exception& e) {
        error = QString::fromUtf8(e.what());
    }
    QString rollback;
    bool restored = false;
    try {
        restored = operations.restore(&rollback);
    } catch (const std::exception& e) {
        rollback = QString::fromUtf8(e.what());
    }
    if (!restored)
        error +=
            text(QT_TRANSLATE_NOOP("AdministratorLaunch", " Recovery failed: %1")).arg(rollback);
    return failure(error);
}

AdministratorPresentation administratorPresentation(AdministratorState state, bool autoStart,
                                                    bool pending) {
    Q_UNUSED(state);
    Q_UNUSED(autoStart);
    Q_UNUSED(pending);
    AdministratorPresentation result;
    result.launchEnabled = false;
    result.restartEnabled = false;
    result.elevated = false;
    result.restartLabel = text(QT_TRANSLATE_NOOP("AdministratorLaunch", "Restart"));
    result.launchHint = corporateDisabledMessage();
    result.restartHint = result.launchHint;
    return result;
}

AdministratorState administratorState() {
    return {};
}

std::optional<StartupMode> observedStartupMode() {
#ifdef Q_OS_WIN
    const auto current = AutoStartRegistration::snapshot();
    if (!current.valid) {
        return std::nullopt;
    }
    return current.exists ? StartupMode::Registry : StartupMode::Off;
#else
    return std::nullopt;
#endif
}

bool administratorOperationPending() {
    return operationPending;
}

void setAdministratorRestartGuard(std::function<bool()> guard) {
    Q_UNUSED(guard);
}

AdministratorResult changeStartupMode(StartupMode mode, const std::function<bool()>& persist,
                                      const std::function<bool()>& flushBeforeRestart) {
    Q_UNUSED(flushBeforeRestart);
    if (mode == StartupMode::ElevatedTask) {
        return failure(corporateDisabledMessage());
    }
    if (operationPending) {
        return failure(text(QT_TRANSLATE_NOOP("AdministratorLaunch",
                                              "Another administrator operation is in progress")));
    }
    QScopedValueRollback<bool> pending(operationPending, true);
#ifdef Q_OS_WIN
    const auto previous = AutoStartRegistration::snapshot();
    if (!previous.valid) {
        return failure(previous.error);
    }
    return runStartupTransaction(
        {[](QString* error) { return AutoStartRegistration::setEnabled(false, error); },
         [mode](QString* error) {
             return mode != StartupMode::Registry || AutoStartRegistration::setEnabled(true, error);
         },
         [&persist](QString* error) {
             if (!persist || persist()) {
                 return true;
             }
             *error = text(QT_TRANSLATE_NOOP("AdministratorLaunch", "Settings could not be saved"));
             return false;
         },
         [&previous](QString* error) {
             return AutoStartRegistration::restore(previous, error);
         }});
#else
    Q_UNUSED(persist);
    return failure(text(QT_TRANSLATE_NOOP("AdministratorLaunch",
                                          "Administrator launch is only supported on Windows")));
#endif
}

AdministratorResult restartAsAdministrator(const std::function<bool()>& flush) {
    Q_UNUSED(flush);
    return failure(corporateDisabledMessage());
}

int dispatchAdministratorHelper(const QStringList& arguments) {
    if (arguments.size() < 2 || arguments[1] != u"--administrator-helper") {
        return -1;
    }
    return 20;
}

AdministratorResult reconcileStartupMode(StartupMode mode) {
#ifdef Q_OS_WIN
    QString error;
    if (mode == StartupMode::ElevatedTask) {
        static_cast<void>(AutoStartRegistration::setEnabled(false, &error));
        return failure(corporateDisabledMessage());
    }
    if (mode == StartupMode::Registry && AutoStartRegistration::matchesExpectedCommand()) {
        return {true, false, {}};
    }
    return AutoStartRegistration::setEnabled(mode == StartupMode::Registry, &error)
               ? AdministratorResult{true, false, {}}
               : failure(error);
#else
    Q_UNUSED(mode);
    return {true, false, {}};
#endif
}

AdministratorResult removeInstallationStartup(const QString& root) {
    Q_UNUSED(root);
    return {true, false, {}};
}

AdministratorResult migrateInstallationStartup(const QString& previousRoot, const QString& root) {
    Q_UNUSED(previousRoot);
    Q_UNUSED(root);
    return {true, false, {}};
}

bool launchOnInteractiveDesktop(const QString& executable) {
    Q_UNUSED(executable);
    return false;
}

} // namespace snow_shot::platform::windows
