#include "snow_shot/app/edition.h"
#include "snow_shot/platform/windows/autostartregistration.h"

#include <QCoreApplication>
#include <QDir>

#if defined(Q_OS_WIN) || defined(_WIN32)
#include <QFile>
#include <QFileInfo>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <qt_windows.h>
#include <objbase.h>
#include <shlobj.h>
#include <wrl/client.h>

#include <string>
#include <vector>
#endif

namespace snow_shot::platform::windows {
namespace {
#if defined(Q_OS_WIN) || defined(_WIN32)
constexpr wchar_t kAutoStartArguments[] = L"--autostart --skip-startup-update";

struct ComInitializer final {
    HRESULT hr = E_FAIL;
    bool shouldUninitialize = false;

    ComInitializer() {
        hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        if (SUCCEEDED(hr)) {
            shouldUninitialize = true;
        } else if (hr == RPC_E_CHANGED_MODE) {
            // Thread already initialized COM in another apartment model; COM calls are valid,
            // and CoUninitialize() must not be paired with an RPC_E_CHANGED_MODE result.
            hr = S_OK;
        }
    }

    ~ComInitializer() {
        if (shouldUninitialize) {
            CoUninitialize();
        }
    }

    ComInitializer(const ComInitializer&) = delete;
    ComInitializer& operator=(const ComInitializer&) = delete;
};

struct ShortcutTarget {
    bool valid = false;
    QString targetPath;
    QString arguments;
};

QString normalizedFilePath(const QString& path) {
    return QDir::cleanPath(QDir::fromNativeSeparators(path));
}

QString hresultErrorMessage(const QString& operation, HRESULT hr) {
    return QStringLiteral("%1 failed with Windows HRESULT 0x%2")
        .arg(operation)
        .arg(static_cast<quint32>(hr), 8, 16, QLatin1Char('0'));
}

QString startupFolderPath() {
    wchar_t buffer[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_STARTUP, nullptr, SHGFP_TYPE_CURRENT, buffer)) &&
        buffer[0] != L'\0') {
        return normalizedFilePath(QString::fromWCharArray(buffer));
    }
    const QString appData = qEnvironmentVariable("APPDATA");
    if (!appData.isEmpty()) {
        return normalizedFilePath(
            QDir(appData).filePath(QStringLiteral("Microsoft/Windows/Start Menu/Programs/Startup")));
    }
    return {};
}

QString shortcutFilePath() {
    const QString folder = startupFolderPath();
    if (folder.isEmpty()) {
        return {};
    }
    return QDir(folder).filePath(app::edition::registryName() + QStringLiteral(".lnk"));
}

bool shortcutFileExists(const QString& lnkPath) {
    const std::wstring nativeLnk = QDir::toNativeSeparators(lnkPath).toStdWString();
    const DWORD attrs = GetFileAttributesW(nativeLnk.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

ShortcutTarget readShortcut(const QString& lnkPath) {
    ShortcutTarget result;
    ComInitializer com;
    if (FAILED(com.hr)) {
        return result;
    }

    Microsoft::WRL::ComPtr<IShellLinkW> shellLink;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&shellLink)))) {
        return result;
    }

    Microsoft::WRL::ComPtr<IPersistFile> persistFile;
    if (FAILED(shellLink.As(&persistFile))) {
        return result;
    }

    const std::wstring nativeLnk = QDir::toNativeSeparators(lnkPath).toStdWString();
    if (FAILED(persistFile->Load(nativeLnk.c_str(), STGM_READ))) {
        return result;
    }

    std::vector<wchar_t> targetBuffer(32768, L'\0');
    HRESULT pathHr = shellLink->GetPath(
        targetBuffer.data(), static_cast<int>(targetBuffer.size()), nullptr, SLGP_RAWPATH);
    if (FAILED(pathHr) || targetBuffer[0] == L'\0') {
        targetBuffer.assign(targetBuffer.size(), L'\0');
        pathHr = shellLink->GetPath(targetBuffer.data(), static_cast<int>(targetBuffer.size()),
                                    nullptr, 0);
    }
    targetBuffer.back() = L'\0';

    if (SUCCEEDED(pathHr) && targetBuffer[0] != L'\0') {
        std::vector<wchar_t> argsBuffer(4096, L'\0');
        if (SUCCEEDED(shellLink->GetArguments(argsBuffer.data(),
                                              static_cast<int>(argsBuffer.size())))) {
            argsBuffer.back() = L'\0';
            result.arguments = QString::fromWCharArray(argsBuffer.data()).trimmed();
        }
        result.targetPath = QString::fromWCharArray(targetBuffer.data());
        result.valid = true;
    }

    persistFile.Reset();
    shellLink.Reset();
    return result;
}

bool writeShortcut(const QString& lnkPath, QString* error) {
    const QFileInfo lnkInfo(lnkPath);
    if (!QDir().mkpath(lnkInfo.absolutePath())) {
        if (error != nullptr) {
            *error = QStringLiteral("Creating the Windows Startup folder failed");
        }
        return false;
    }

    ComInitializer com;
    if (FAILED(com.hr)) {
        if (error != nullptr) {
            *error = hresultErrorMessage(QStringLiteral("Initializing COM"), com.hr);
        }
        return false;
    }

    Microsoft::WRL::ComPtr<IShellLinkW> shellLink;
    HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&shellLink));
    if (FAILED(hr)) {
        if (error != nullptr) {
            *error = hresultErrorMessage(QStringLiteral("Creating the startup shortcut"), hr);
        }
        return false;
    }

    const std::wstring nativeExe =
        QDir::toNativeSeparators(QCoreApplication::applicationFilePath()).toStdWString();
    const std::wstring nativeDir =
        QDir::toNativeSeparators(QCoreApplication::applicationDirPath()).toStdWString();
    const std::wstring description = app::edition::productName().toStdWString();

    hr = shellLink->SetPath(nativeExe.c_str());
    if (SUCCEEDED(hr)) {
        hr = shellLink->SetArguments(kAutoStartArguments);
    }
    if (SUCCEEDED(hr)) {
        hr = shellLink->SetWorkingDirectory(nativeDir.c_str());
    }
    if (SUCCEEDED(hr)) {
        hr = shellLink->SetDescription(description.c_str());
    }
    if (FAILED(hr)) {
        if (error != nullptr) {
            *error = hresultErrorMessage(QStringLiteral("Configuring the startup shortcut"), hr);
        }
        return false;
    }

    Microsoft::WRL::ComPtr<IPersistFile> persistFile;
    hr = shellLink.As(&persistFile);
    if (FAILED(hr)) {
        if (error != nullptr) {
            *error = hresultErrorMessage(QStringLiteral("Accessing IPersistFile"), hr);
        }
        return false;
    }

    const std::wstring nativeLnk = QDir::toNativeSeparators(lnkPath).toStdWString();
    hr = persistFile->Save(nativeLnk.c_str(), TRUE);
    persistFile.Reset();
    shellLink.Reset();
    if (FAILED(hr)) {
        if (error != nullptr) {
            *error = hresultErrorMessage(QStringLiteral("Saving the startup shortcut"), hr);
        }
        return false;
    }
    return true;
}

bool removeShortcut(const QString& lnkPath, QString* error) {
    if (!shortcutFileExists(lnkPath)) {
        return true;
    }
    const std::wstring nativeLnk = QDir::toNativeSeparators(lnkPath).toStdWString();
    if (DeleteFileW(nativeLnk.c_str()) != FALSE) {
        return true;
    }
    const DWORD winError = GetLastError();
    if (winError == ERROR_FILE_NOT_FOUND || winError == ERROR_PATH_NOT_FOUND) {
        return true;
    }
    if (error != nullptr) {
        *error = QStringLiteral("Removing the startup shortcut failed with Windows error %1")
                     .arg(winError);
    }
    return false;
}

bool restoreShortcut(const QString& lnkPath, const QByteArray& data, QString* error) {
    if (data.isEmpty()) {
        return writeShortcut(lnkPath, error);
    }
    const QFileInfo lnkInfo(lnkPath);
    if (!QDir().mkpath(lnkInfo.absolutePath())) {
        if (error != nullptr) {
            *error = QStringLiteral("Creating the Windows Startup folder failed");
        }
        return false;
    }
    QFile file(lnkPath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
        file.write(data) != data.size()) {
        if (error != nullptr) {
            *error =
                QStringLiteral("Restoring the startup shortcut failed: %1").arg(file.errorString());
        }
        return false;
    }
    return true;
}
#endif
} // namespace

bool AutoStartRegistration::isSupported() {
#if defined(Q_OS_WIN) || defined(_WIN32)
    return true;
#else
    return false;
#endif
}

QString AutoStartRegistration::hint() {
    return {};
}

QString AutoStartRegistration::expectedCommand() {
    const QString executable = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
    return QStringLiteral("\"%1\" --autostart --skip-startup-update").arg(executable);
}

AutoStartRegistrationSnapshot AutoStartRegistration::snapshot() {
    AutoStartRegistrationSnapshot result;
#if defined(Q_OS_WIN) || defined(_WIN32)
    const QString lnkPath = shortcutFilePath();
    if (lnkPath.isEmpty()) {
        result.error = QStringLiteral("Could not locate the Windows Startup folder");
        return result;
    }
    result.valid = true;
    if (!shortcutFileExists(lnkPath)) {
        result.exists = false;
        result.state = AutoStartState::Disabled;
        return result;
    }
    const ShortcutTarget shortcut = readShortcut(lnkPath);
    const QString expectedExe = normalizedFilePath(QCoreApplication::applicationFilePath());
    if (shortcut.valid &&
        normalizedFilePath(shortcut.targetPath).compare(expectedExe, Qt::CaseInsensitive) == 0) {
        result.exists = true;
        result.state = AutoStartState::Enabled;
        QFile file(lnkPath);
        if (file.open(QIODevice::ReadOnly)) {
            result.nativeData = file.readAll();
        }
    } else {
        result.exists = false;
        result.state = AutoStartState::Disabled;
    }
#else
    result.error = QStringLiteral("Auto-start registration is only supported on Windows");
#endif
    return result;
}

bool AutoStartRegistration::matchesExpectedCommand() {
#if defined(Q_OS_WIN) || defined(_WIN32)
    const QString lnkPath = shortcutFilePath();
    if (lnkPath.isEmpty() || !shortcutFileExists(lnkPath)) {
        return false;
    }
    const ShortcutTarget shortcut = readShortcut(lnkPath);
    if (!shortcut.valid) {
        return false;
    }
    const QString expectedExe = normalizedFilePath(QCoreApplication::applicationFilePath());
    return normalizedFilePath(shortcut.targetPath).compare(expectedExe, Qt::CaseInsensitive) ==
               0 &&
           shortcut.arguments == QStringLiteral("--autostart --skip-startup-update");
#else
    return false;
#endif
}

bool AutoStartRegistration::setEnabled(bool enabled, QString* error) {
#if defined(Q_OS_WIN) || defined(_WIN32)
    const QString lnkPath = shortcutFilePath();
    if (lnkPath.isEmpty()) {
        if (error != nullptr) {
            *error = QStringLiteral("Could not locate the Windows Startup folder");
        }
        return false;
    }
    return enabled ? writeShortcut(lnkPath, error) : removeShortcut(lnkPath, error);
#else
    if (error != nullptr) {
        *error = QStringLiteral("Auto-start registration is only supported on Windows");
    }
    Q_UNUSED(enabled)
    return false;
#endif
}

bool AutoStartRegistration::restore(const AutoStartRegistrationSnapshot& previous, QString* error) {
    if (!previous.valid) {
        if (error != nullptr) {
            *error = QStringLiteral("The previous auto-start registration could not be read");
        }
        return false;
    }
#if defined(Q_OS_WIN) || defined(_WIN32)
    const QString lnkPath = shortcutFilePath();
    if (lnkPath.isEmpty()) {
        if (error != nullptr) {
            *error = QStringLiteral("Could not locate the Windows Startup folder");
        }
        return false;
    }
    return previous.exists ? restoreShortcut(lnkPath, previous.nativeData, error)
                           : removeShortcut(lnkPath, error);
#else
    if (error != nullptr) {
        *error = QStringLiteral("Auto-start registration is only supported on Windows");
    }
    return false;
#endif
}

} // namespace snow_shot::platform::windows
